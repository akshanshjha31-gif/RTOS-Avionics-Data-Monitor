"""Serial link to the MCU: framing, sequence numbers, ACK matching, logging.

A Link owns a byte transport (a pyserial Serial or the in-process
VirtualMcu transport) and a background receive thread. Received frames are
decoded and kept in a bounded history that callers can wait on:

    mark = link.mark()
    seq = link.send(SetMode(source=1))
    rx = link.wait_for(lambda r: isinstance(r.msg, Ack) and r.msg.acked_seq == seq,
                       timeout=1.0, since=mark)
"""
from __future__ import annotations

import collections
import csv
import datetime
import itertools
import threading
import time
from dataclasses import dataclass, fields
from typing import Callable, Optional

from .protocol import (
    Ack, BAUD, FaultInject, Frame, FrameParser, Info, Message, MsgType,
    ParseError, SetMode, SimSensor, Status, encode_frame, enum_name,
)

HISTORY_LEN = 50_000


@dataclass
class Rx:
    """One received frame (or receive error), with PC timestamps."""
    index: int
    t: float                    # time.monotonic()
    wall: float                 # time.time()
    frame: Optional[Frame]
    msg: Optional[Message]      # decoded payload, None if undecodable
    error: Optional[ParseError] = None

    @property
    def type(self) -> Optional[int]:
        return self.frame.type if self.frame else None


class CsvLog:
    """Every frame sent and received, one row each (verification plan §3)."""
    COLUMNS = ("pc_time", "pc_monotonic_s", "dir", "seq", "type", "type_name",
               "len", "decoded", "raw_hex")

    def __init__(self, path: str):
        self._f = open(path, "w", newline="", encoding="utf-8")
        self._w = csv.writer(self._f)
        self._w.writerow(self.COLUMNS)
        self._lock = threading.Lock()
        self.path = path

    def row(self, direction: str, frame: Optional[Frame], msg: Optional[Message],
            raw: bytes = b"", note: str = "") -> None:
        now = time.time()
        decoded = note
        if msg is not None:
            decoded = ";".join(f"{f.name}={getattr(msg, f.name)}" for f in fields(msg))
        with self._lock:
            self._w.writerow((
                datetime.datetime.fromtimestamp(now).isoformat(timespec="milliseconds"),
                f"{time.monotonic():.4f}",
                direction,
                "" if frame is None else frame.seq,
                "" if frame is None else f"0x{frame.type:02X}",
                "" if frame is None else frame.type_name,
                "" if frame is None else len(frame.payload),
                decoded,
                raw.hex(" "),
            ))
            self._f.flush()

    def close(self) -> None:
        with self._lock:
            self._f.close()


def open_serial(port: str, baud: int = BAUD):
    try:
        import serial  # pyserial
    except ImportError as exc:  # pragma: no cover - depends on environment
        raise SystemExit("pyserial is not installed: run  pip install -r requirements.txt") from exc
    try:
        return serial.Serial(port=port, baudrate=baud, bytesize=8, parity="N", stopbits=1,
                             timeout=0.02, write_timeout=1.0)
    except serial.SerialException as exc:
        raise SystemExit(f"Cannot open {port}: {exc}\n"
                         "Check the port name with  python -m avsim ports  and close any other "
                         "program using it (e.g. the PlatformIO serial monitor).") from exc


class Link:
    def __init__(self, transport, log: Optional[CsvLog] = None):
        self._io = transport
        self.log = log
        self._parser = FrameParser()
        self._tx_lock = threading.Lock()
        self._tx_seq = 0
        self._cond = threading.Condition()
        self._history: collections.deque = collections.deque(maxlen=HISTORY_LEN)
        self._next_index = 0
        self._listeners: list = []
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._rx_loop, name="avsim-rx", daemon=True)
        # MCU -> PC sequence tracking (the MCU numbers every frame it attempts)
        self._mcu_last_seq: Optional[int] = None
        self.mcu_frames_missing = 0          # inferred from forward gaps
        self.mcu_seq_gaps: list = []         # (pc time, last seq, new seq, missing)
        self.mcu_seq_restarts = 0            # backward jumps (e.g. MCU reset)
        self.rx_errors = collections.Counter()
        self.rx_frames = 0
        self.latest: dict = {}               # MsgType -> last decoded message

    # -------------------------------------------------------------- control
    def start(self) -> "Link":
        self._thread.start()
        return self

    def close(self) -> None:
        self._stop.set()
        if self._thread.is_alive():
            self._thread.join(timeout=1.0)
        try:
            self._io.close()
        finally:
            if self.log:
                self.log.close()

    def __enter__(self):
        return self.start()

    def __exit__(self, *exc):
        self.close()

    # ----------------------------------------------------------------- send
    def next_seq(self) -> int:
        return self._tx_seq

    def send(self, msg: Message) -> int:
        return self.send_frame(msg.TYPE, msg.to_payload(), msg)

    def send_frame(self, msg_type: int, payload: bytes = b"", msg: Optional[Message] = None) -> int:
        """Send a well-formed frame with the next sequence number. Returns that number."""
        with self._tx_lock:
            seq = self._tx_seq
            self._tx_seq = (self._tx_seq + 1) & 0xFFFF
            raw = encode_frame(msg_type, seq, payload)
            self._io.write(raw)
        if self.log:
            self.log.row("TX", Frame(msg_type, seq, payload), msg, raw)
        return seq

    def send_raw(self, raw: bytes, note: str = "") -> None:
        """Send arbitrary bytes (deliberately corrupted frames). Does not use a sequence number."""
        with self._tx_lock:
            self._io.write(raw)
        if self.log:
            self.log.row("TX_RAW", None, None, raw, note)

    def command(self, msg_or_type, payload: bytes = b"", timeout: float = 1.0) -> Optional[Ack]:
        """Send a command and wait for its ACK. Returns the Ack, or None on timeout."""
        mark = self.mark()
        if isinstance(msg_or_type, Message):
            seq = self.send(msg_or_type)
        else:
            seq = self.send_frame(int(msg_or_type), payload)
        rx = self.wait_for(lambda r: isinstance(r.msg, Ack) and r.msg.acked_seq == seq,
                           timeout=timeout, since=mark)
        return rx.msg if rx else None

    def ping(self, timeout: float = 1.0) -> Optional[Ack]:
        return self.command(MsgType.PING, b"", timeout)

    def set_mode(self, source: int, timeout: float = 1.0) -> Optional[Ack]:
        return self.command(SetMode(source=source), timeout=timeout)

    def fault_inject(self, inj_id: int, enable: bool, duration_ms: int = 0,
                     timeout: float = 1.0) -> Optional[Ack]:
        return self.command(FaultInject(id=inj_id, enable=int(enable), duration_ms=duration_ms),
                            timeout=timeout)

    def clear_history(self, timeout: float = 1.0) -> Optional[Ack]:
        return self.command(MsgType.CLEAR_HISTORY, b"", timeout)

    def sim_sensor(self, m: SimSensor) -> int:
        return self.send(m)

    # -------------------------------------------------------------- receive
    def subscribe(self, fn: Callable[[Rx], None]) -> Callable[[], None]:
        """Call fn for every received item, from the receive thread."""
        self._listeners.append(fn)
        return lambda: self._listeners.remove(fn)

    def mark(self) -> int:
        with self._cond:
            return self._next_index

    def wait_for(self, pred: Callable[[Rx], bool], timeout: float,
                 since: Optional[int] = None) -> Optional[Rx]:
        """First received item at or after index `since` that matches pred."""
        deadline = time.monotonic() + timeout
        pos = self.mark() if since is None else since
        with self._cond:
            while True:
                first = self._next_index - len(self._history)
                for rx in itertools.islice(self._history, max(0, pos - first), None):
                    pos = rx.index + 1
                    if pred(rx):
                        return rx
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    return None
                self._cond.wait(remaining)

    def received(self, since: int = 0, until: Optional[int] = None) -> list:
        with self._cond:
            return [r for r in self._history
                    if r.index >= since and (until is None or r.index < until)]

    def _rx_loop(self) -> None:
        while not self._stop.is_set():
            try:
                data = self._io.read(256)
            except Exception as exc:  # port unplugged etc.
                self._push(None, None, ParseError.TIMEOUT)
                self.rx_errors[f"io:{type(exc).__name__}"] += 1
                time.sleep(0.2)
                continue
            if not data:
                continue
            for item in self._parser.feed(data):
                if isinstance(item, Frame):
                    self._on_frame(item)
                else:
                    self.rx_errors[item.value] += 1
                    self._push(None, None, item)
                    if self.log:
                        self.log.row("RX_ERR", None, None, b"", f"parse error: {item.value}")

    def _on_frame(self, frame: Frame) -> None:
        self.rx_frames += 1
        msg = frame.decode()
        self._track_mcu_seq(frame, msg)
        if msg is not None:
            self.latest[frame.type] = msg
        if self.log:
            raw = encode_frame(frame.type, frame.seq, frame.payload)
            self.log.row("RX", frame, msg, raw,
                         "" if msg else f"undecodable {enum_name(MsgType, frame.type)} len={len(frame.payload)}")
        self._push(frame, msg, None)

    def _track_mcu_seq(self, frame: Frame, msg: Optional[Message]) -> None:
        last = self._mcu_last_seq
        self._mcu_last_seq = frame.seq
        if last is None:
            return
        delta = (frame.seq - last) & 0xFFFF
        if delta == 1:
            return
        if 1 < delta < 0x8000 and not (isinstance(msg, Info) and frame.seq < 4):
            self.mcu_frames_missing += delta - 1
            self.mcu_seq_gaps.append((time.monotonic(), last, frame.seq, delta - 1))
        else:
            self.mcu_seq_restarts += 1

    def _push(self, frame, msg, error) -> None:
        with self._cond:
            rx = Rx(self._next_index, time.monotonic(), time.time(), frame, msg, error)
            self._next_index += 1
            self._history.append(rx)
            self._cond.notify_all()
        for fn in list(self._listeners):
            try:
                fn(rx)
            except Exception:  # a bad listener must not kill the receiver
                pass

    # -------------------------------------------------------------- helpers
    def wait_status(self, timeout: float = 2.5, since: Optional[int] = None) -> Optional[Status]:
        rx = self.wait_for(lambda r: isinstance(r.msg, Status), timeout, since)
        return rx.msg if rx else None
