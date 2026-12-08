"""PC <-> MCU UART protocol (ICD-001 rev A, protocol version 0x01).

Pure Python, standard library only. This module is the Python counterpart of
firmware/Protocol/packet.c, msg_codec.c and messages.h: any change to the ICD
must be made in both places.

Frame layout (little-endian):

    A5 5A | VERSION | TYPE | SEQ (u16) | LEN | PAYLOAD (LEN) | CRC16 (u16)

The CRC is CRC-16/CCITT-FALSE over VERSION .. end of PAYLOAD.
"""
from __future__ import annotations

import enum
import struct
from dataclasses import dataclass, fields
from typing import ClassVar, Optional, Union

SYNC1 = 0xA5
SYNC2 = 0x5A
PROTOCOL_VERSION = 0x01
MAX_PAYLOAD = 64
HEADER_SIZE = 7
CRC_SIZE = 2
OVERHEAD = HEADER_SIZE + CRC_SIZE
MAX_FRAME = OVERHEAD + MAX_PAYLOAD
INTERBYTE_TIMEOUT_S = 0.020          # CFG_UART_INTERBYTE_TIMEOUT_MS
BAUD = 115200                        # CFG_UART_BAUD


# --------------------------------------------------------------------- CRC
def _make_crc_table() -> list:
    table = []
    for byte in range(256):
        crc = byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if (crc & 0x8000) else (crc << 1)
        table.append(crc & 0xFFFF)
    return table


_CRC_TABLE = _make_crc_table()


def crc16(data: bytes, crc: int = 0xFFFF) -> int:
    """CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, xorout 0."""
    for b in data:
        crc = ((crc << 8) & 0xFFFF) ^ _CRC_TABLE[((crc >> 8) ^ b) & 0xFF]
    return crc


# ------------------------------------------------------------ enumerations
class MsgType(enum.IntEnum):
    # PC -> MCU
    SIM_SENSOR = 0x01
    SET_MODE = 0x02
    FAULT_INJECT = 0x03
    CLEAR_HISTORY = 0x04
    PING = 0x05
    # MCU -> PC
    SENSOR_DATA = 0x81
    STATUS = 0x82
    ACK = 0x83
    FAULT_EVENT = 0x84
    TIMING = 0x85
    FAULT_COUNTERS = 0x86
    INFO = 0x87


class AckResult(enum.IntEnum):
    OK = 0
    UNKNOWN_TYPE = 1
    BAD_LENGTH = 2
    BAD_PARAM = 3
    DISABLED = 4


class Source(enum.IntEnum):
    PHYSICAL = 0
    SIMULATED = 1


class SystemState(enum.IntEnum):
    INIT = 0
    NORMAL = 1
    DEGRADED = 2
    FAULT = 3


class FaultCode(enum.IntEnum):
    SENS_INIT_FAIL = 0
    I2C_READ_FAIL = 1
    UART_PACKET_INVALID = 2
    SAMPLE_STALE = 3
    DATA_INVALID = 4
    ACQ_HEARTBEAT_FAIL = 5
    QUEUE_OVERFLOW = 6
    DIAGNOSTIC_OUTPUT_FAIL = 7


class Severity(enum.IntEnum):
    WARNING = 1
    MAJOR = 2
    CRITICAL = 3


FAULT_SEVERITY = {
    FaultCode.SENS_INIT_FAIL: Severity.MAJOR,
    FaultCode.I2C_READ_FAIL: Severity.MAJOR,
    FaultCode.UART_PACKET_INVALID: Severity.WARNING,
    FaultCode.SAMPLE_STALE: Severity.MAJOR,
    FaultCode.DATA_INVALID: Severity.MAJOR,
    FaultCode.ACQ_HEARTBEAT_FAIL: Severity.CRITICAL,
    FaultCode.QUEUE_OVERFLOW: Severity.WARNING,
    FaultCode.DIAGNOSTIC_OUTPUT_FAIL: Severity.WARNING,
}


class Injection(enum.IntEnum):
    I2C_FAIL = 1
    ACQ_STALL = 2
    DIAG_TX_FAIL = 3
    SENSOR_CORRUPT = 4
    PROC_STALL = 5


class ResetCause(enum.IntEnum):
    UNKNOWN = 0
    POWER_ON = 1
    PIN = 2
    SOFTWARE = 3
    IWDG = 4
    WWDG = 5
    LOW_POWER = 6


class CrashKind(enum.IntEnum):
    NONE = 0
    HARD_FAULT = 1
    STACK_OVERFLOW = 2
    ASSERT = 3
    INIT_FAILURE = 4


# SENSOR_DATA.flags
FLAG_MEAS_INVALID = 1 << 0
FLAG_ATTITUDE_VALID = 1 << 1
FLAG_CALIBRATING = 1 << 2
FLAG_BIAS_UNCALIBRATED = 1 << 3
FLAG_ACCEL_REJECTED = 1 << 4
FLAG_STALE = 1 << 5
SENSOR_FLAG_NAMES = {
    FLAG_MEAS_INVALID: "MEAS_INVALID",
    FLAG_ATTITUDE_VALID: "ATTITUDE_VALID",
    FLAG_CALIBRATING: "CALIBRATING",
    FLAG_BIAS_UNCALIBRATED: "BIAS_UNCALIBRATED",
    FLAG_ACCEL_REJECTED: "ACCEL_REJECTED",
    FLAG_STALE: "STALE",
}

HEARTBEAT_TASKS = ("health", "acq", "comm_rx", "proc", "diag")


def enum_name(enum_cls, value: int) -> str:
    try:
        return enum_cls(value).name
    except ValueError:
        return f"0x{value:02X}?"


def mask_names(mask: int, enum_cls) -> list:
    return [enum_name(enum_cls, bit) for bit in range(16) if mask & (1 << bit)]


def flag_names(flags: int) -> list:
    return [name for bit, name in SENSOR_FLAG_NAMES.items() if flags & bit]


def sat16(value: float) -> int:
    """Round and saturate to int16, as the firmware does for reported values."""
    v = int(round(value))
    return max(-32768, min(32767, v))


# ---------------------------------------------------------------- messages
class Message:
    """Base class: a fixed-layout payload described by a struct format.

    Tuple fields (accel, gyro, ...) are flattened in field order.
    """
    TYPE: ClassVar[int]
    FMT: ClassVar[str]

    @classmethod
    def size(cls) -> int:
        return struct.calcsize(cls.FMT)

    def to_payload(self) -> bytes:
        flat = []
        for f in fields(self):
            v = getattr(self, f.name)
            if isinstance(v, (tuple, list)):
                flat.extend(int(x) for x in v)
            else:
                flat.append(int(v))
        return struct.pack(self.FMT, *flat)

    @classmethod
    def from_payload(cls, payload: bytes):
        values = list(struct.unpack(cls.FMT, payload))
        kwargs = {}
        for f in fields(cls):
            n = _TUPLE_LEN.get((cls.__name__, f.name), 0)
            if n:
                kwargs[f.name] = tuple(values[:n])
                del values[:n]
            else:
                kwargs[f.name] = values.pop(0)
        return cls(**kwargs)

    def describe(self) -> str:
        return " ".join(f"{f.name}={getattr(self, f.name)}" for f in fields(self))


# (class name, field) -> tuple length, for flattened fields
_TUPLE_LEN = {
    ("SimSensor", "accel_mg"): 3,
    ("SimSensor", "gyro_cdps"): 3,
    ("SensorData", "accel_mg"): 3,
    ("SensorData", "gyro_cdps"): 3,
    ("Timing", "stack_hwm_words"): 5,
    ("FaultCounters", "count"): 8,
}


@dataclass
class SimSensor(Message):
    TYPE: ClassVar[int] = MsgType.SIM_SENSOR
    FMT: ClassVar[str] = "<3h3hh"
    accel_mg: tuple = (0, 0, 1000)
    gyro_cdps: tuple = (0, 0, 0)
    temp_cc: int = 2500


@dataclass
class SetMode(Message):
    TYPE: ClassVar[int] = MsgType.SET_MODE
    FMT: ClassVar[str] = "<B"
    source: int = Source.PHYSICAL


@dataclass
class FaultInject(Message):
    TYPE: ClassVar[int] = MsgType.FAULT_INJECT
    FMT: ClassVar[str] = "<BBH"
    id: int = 0
    enable: int = 0
    duration_ms: int = 0


@dataclass
class SensorData(Message):
    TYPE: ClassVar[int] = MsgType.SENSOR_DATA
    FMT: ClassVar[str] = "<HI3h3hhhhBH"
    sample_seq: int = 0
    tick_ms: int = 0
    accel_mg: tuple = (0, 0, 0)
    gyro_cdps: tuple = (0, 0, 0)
    temp_cc: int = 0
    roll_cdeg: int = 0
    pitch_cdeg: int = 0
    source: int = 0
    flags: int = 0

    def describe(self) -> str:
        a = "/".join(f"{x / 1000:+.3f}" for x in self.accel_mg)
        g = "/".join(f"{x / 100:+.2f}" for x in self.gyro_cdps)
        fl = ",".join(flag_names(self.flags)) or "-"
        return (f"#{self.sample_seq} t={self.tick_ms}ms src={enum_name(Source, self.source)} "
                f"acc[g]={a} gyro[dps]={g} T={self.temp_cc / 100:.2f}C "
                f"roll={self.roll_cdeg / 100:+.2f} pitch={self.pitch_cdeg / 100:+.2f} flags={fl}")


@dataclass
class Status(Message):
    TYPE: ClassVar[int] = MsgType.STATUS
    FMT: ClassVar[str] = "<IBBHHBB9I"
    uptime_ms: int = 0
    system_state: int = 0
    source: int = 0
    active_faults: int = 0
    history_faults: int = 0
    heartbeat_ok_mask: int = 0
    fi_active_mask: int = 0
    queue_overflows: int = 0
    uart_crc_errors: int = 0
    uart_frame_errors: int = 0
    uart_seq_errors: int = 0
    uart_rx_ok: int = 0
    i2c_errors: int = 0
    invalid_samples: int = 0
    diag_drops: int = 0
    seq_missing: int = 0

    def describe(self) -> str:
        act = ",".join(mask_names(self.active_faults, FaultCode)) or "none"
        hist = ",".join(mask_names(self.history_faults, FaultCode)) or "none"
        hb_bad = [t for i, t in enumerate(HEARTBEAT_TASKS) if not self.heartbeat_ok_mask & (1 << i)]
        fi = ",".join(mask_names(self.fi_active_mask, Injection)) or "none"
        return (f"up={self.uptime_ms / 1000:.1f}s state={enum_name(SystemState, self.system_state)} "
                f"src={enum_name(Source, self.source)} active=[{act}] history=[{hist}] "
                f"hb_bad=[{','.join(hb_bad) or 'none'}] inject=[{fi}] "
                f"qovf={self.queue_overflows} crc={self.uart_crc_errors} frame={self.uart_frame_errors} "
                f"seqerr={self.uart_seq_errors} rx_ok={self.uart_rx_ok} i2c={self.i2c_errors} "
                f"invalid={self.invalid_samples} diag_drops={self.diag_drops} seq_missing={self.seq_missing}")


@dataclass
class Ack(Message):
    TYPE: ClassVar[int] = MsgType.ACK
    FMT: ClassVar[str] = "<HBB"
    acked_seq: int = 0
    acked_type: int = 0
    result: int = 0

    def describe(self) -> str:
        return (f"seq={self.acked_seq} type={enum_name(MsgType, self.acked_type)} "
                f"result={enum_name(AckResult, self.result)}")


@dataclass
class FaultEvent(Message):
    TYPE: ClassVar[int] = MsgType.FAULT_EVENT
    FMT: ClassVar[str] = "<BBBIH"
    code: int = 0
    active: int = 0
    severity: int = 0
    tick_ms: int = 0
    occurrences: int = 0

    def describe(self) -> str:
        return (f"{enum_name(FaultCode, self.code)} {'SET' if self.active else 'CLEARED'} "
                f"severity={enum_name(Severity, self.severity)} t={self.tick_ms}ms "
                f"occurrences={self.occurrences}")


@dataclass
class Timing(Message):
    TYPE: ClassVar[int] = MsgType.TIMING
    FMT: ClassVar[str] = "<8IHH5H"
    period_min_us: int = 0
    period_max_us: int = 0
    acq_exec_max_us: int = 0
    sched_delay_max_us: int = 0
    proc_exec_max_us: int = 0
    missed_deadlines: int = 0
    samples_acquired: int = 0
    fault_latency_max_ms: int = 0
    measured_rate_chz: int = 0
    queue_hwm: int = 0
    stack_hwm_words: tuple = (0, 0, 0, 0, 0)

    def describe(self) -> str:
        stacks = " ".join(f"{t}={w}" for t, w in zip(HEARTBEAT_TASKS, self.stack_hwm_words))
        return (f"period={self.period_min_us}..{self.period_max_us}us acq_exec={self.acq_exec_max_us}us "
                f"sched_delay={self.sched_delay_max_us}us proc_exec={self.proc_exec_max_us}us "
                f"missed={self.missed_deadlines} samples={self.samples_acquired} "
                f"fault_latency={self.fault_latency_max_ms}ms rate={self.measured_rate_chz / 100:.2f}Hz "
                f"queue_hwm={self.queue_hwm} stack_free_words[{stacks}]")


@dataclass
class FaultCounters(Message):
    TYPE: ClassVar[int] = MsgType.FAULT_COUNTERS
    FMT: ClassVar[str] = "<8H"
    count: tuple = (0,) * 8

    def describe(self) -> str:
        return " ".join(f"{FaultCode(i).name}={c}" for i, c in enumerate(self.count) if c) or "all zero"


@dataclass
class Info(Message):
    TYPE: ClassVar[int] = MsgType.INFO
    FMT: ClassVar[str] = "<BBBBBBBBIBI"
    fw_major: int = 0
    fw_minor: int = 0
    fw_patch: int = 0
    protocol_version: int = 0
    reset_cause: int = 0
    mpu_who_am_i: int = 0
    clock_source: int = 0
    fault_injection: int = 0
    sysclk_hz: int = 0
    last_crash_kind: int = 0
    last_crash_info: int = 0

    def describe(self) -> str:
        return (f"fw={self.fw_major}.{self.fw_minor}.{self.fw_patch} proto={self.protocol_version} "
                f"reset={enum_name(ResetCause, self.reset_cause)} who_am_i=0x{self.mpu_who_am_i:02X} "
                f"clock={'HSE 72MHz' if self.clock_source == 0 else 'HSI 64MHz fallback'} "
                f"fault_injection={'yes' if self.fault_injection else 'no'} sysclk={self.sysclk_hz}Hz "
                f"last_crash={enum_name(CrashKind, self.last_crash_kind)} "
                f"crash_info=0x{self.last_crash_info:08X}")


MESSAGE_CLASSES = {cls.TYPE: cls for cls in (
    SimSensor, SetMode, FaultInject, SensorData, Status, Ack, FaultEvent,
    Timing, FaultCounters, Info)}

# PC -> MCU payload lengths (msg_rx_length_ok)
COMMAND_LENGTHS = {
    MsgType.SIM_SENSOR: 14,
    MsgType.SET_MODE: 1,
    MsgType.FAULT_INJECT: 4,
    MsgType.CLEAR_HISTORY: 0,
    MsgType.PING: 0,
}


# ------------------------------------------------------------------ frames
@dataclass
class Frame:
    type: int
    seq: int
    payload: bytes = b""
    version: int = PROTOCOL_VERSION

    def decode(self) -> Optional[Message]:
        """Decode the payload, or return None for an unknown type or a wrong length."""
        cls = MESSAGE_CLASSES.get(self.type)
        if cls is None or len(self.payload) != cls.size():
            return None
        return cls.from_payload(self.payload)

    @property
    def type_name(self) -> str:
        return enum_name(MsgType, self.type)


def encode_frame(msg_type: int, seq: int, payload: bytes = b"") -> bytes:
    if len(payload) > MAX_PAYLOAD:
        raise ValueError(f"payload too long: {len(payload)} > {MAX_PAYLOAD}")
    if not 0 <= msg_type <= 0xFF:
        raise ValueError("type must fit in one byte")
    body = struct.pack("<BBHB", PROTOCOL_VERSION, msg_type, seq & 0xFFFF, len(payload)) + bytes(payload)
    return bytes((SYNC1, SYNC2)) + body + struct.pack("<H", crc16(body))


def encode_message(msg: Message, seq: int) -> bytes:
    return encode_frame(msg.TYPE, seq, msg.to_payload())


class ParseError(enum.Enum):
    VERSION = "version"
    LENGTH = "length"
    CRC = "crc"
    TIMEOUT = "timeout"


ParseResult = Union[Frame, ParseError]


class FrameParser:
    """Byte-wise receive state machine, equivalent to firmware/Protocol/packet.c.

    feed() returns the frames and errors completed by the given bytes. If
    interbyte_timeout is set, a partial frame is abandoned when the gap
    between two bytes exceeds it (times in seconds, caller-supplied).
    """
    _SYNC1, _SYNC2, _HEADER, _PAYLOAD, _CRC = range(5)

    def __init__(self, interbyte_timeout: Optional[float] = None):
        self.interbyte_timeout = interbyte_timeout
        self._last_byte_t: Optional[float] = None
        self._reset()

    def _reset(self) -> None:
        self._state = self._SYNC1
        self._buf = bytearray()      # VERSION .. payload (CRC input)
        self._crc_bytes = bytearray()
        self._len = 0

    @property
    def idle(self) -> bool:
        return self._state == self._SYNC1

    def check_timeout(self, now: float) -> bool:
        """Abandon a partial frame after an inter-byte gap. True if one was dropped."""
        if (self.interbyte_timeout is None or self._state == self._SYNC1
                or self._last_byte_t is None):
            return False
        if now - self._last_byte_t > self.interbyte_timeout:
            self._reset()
            return True
        return False

    def feed(self, data: bytes, now: Optional[float] = None) -> list:
        out = []
        for b in data:
            if now is not None:
                if self.check_timeout(now):
                    out.append(ParseError.TIMEOUT)
                self._last_byte_t = now
            r = self._feed_byte(b)
            if r is not None:
                out.append(r)
        return out

    def _feed_byte(self, b: int) -> Optional[ParseResult]:
        st = self._state
        if st == self._SYNC1:
            if b == SYNC1:
                self._state = self._SYNC2
        elif st == self._SYNC2:
            if b == SYNC2:
                self._state = self._HEADER
                self._buf = bytearray()
            elif b != SYNC1:      # "A5 A5 5A" still synchronises
                self._reset()
        elif st == self._HEADER:
            self._buf.append(b)
            if len(self._buf) == 1 and b != PROTOCOL_VERSION:
                self._reset()
                return ParseError.VERSION
            if len(self._buf) == 5:
                self._len = self._buf[4]
                if self._len > MAX_PAYLOAD:
                    self._reset()
                    return ParseError.LENGTH
                self._crc_bytes = bytearray()
                self._state = self._PAYLOAD if self._len else self._CRC
        elif st == self._PAYLOAD:
            self._buf.append(b)
            if len(self._buf) == 5 + self._len:
                self._state = self._CRC
        elif st == self._CRC:
            self._crc_bytes.append(b)
            if len(self._crc_bytes) == 2:
                rx_crc = self._crc_bytes[0] | (self._crc_bytes[1] << 8)
                buf = bytes(self._buf)
                self._reset()
                if rx_crc != crc16(buf):
                    return ParseError.CRC
                version, mtype, seq, length = struct.unpack("<BBHB", buf[:5])
                return Frame(type=mtype, seq=seq, payload=buf[5:5 + length], version=version)
        return None


class SeqTracker:
    """Receiver sequence rules of ICD section 5 (firmware/Protocol/seq_tracker.c)."""
    FIRST, IN_ORDER, GAP, DUPLICATE, OUT_OF_ORDER = "first", "in_order", "gap", "duplicate", "out_of_order"

    def __init__(self):
        self.last: Optional[int] = None

    def reset(self) -> None:
        self.last = None

    def check(self, seq: int) -> tuple:
        """Return (classification, frames missing)."""
        if self.last is None:
            self.last = seq
            return self.FIRST, 0
        delta = (seq - self.last) & 0xFFFF
        if delta == 0:
            return self.DUPLICATE, 0
        if delta >= 0x8000:
            return self.OUT_OF_ORDER, 0
        self.last = seq
        return (self.IN_ORDER if delta == 1 else self.GAP), delta - 1

    @staticmethod
    def accepted(cls: str) -> bool:
        return cls in (SeqTracker.FIRST, SeqTracker.IN_ORDER, SeqTracker.GAP)
