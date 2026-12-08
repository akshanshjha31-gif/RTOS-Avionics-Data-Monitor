"""A behavioural stand-in for the MCU, for trying the simulator without hardware.

    python -m avsim --port virtual monitor

THIS IS NOT THE FIRMWARE. It is a small Python model of the externally
visible behaviour described in the ICD and the software design (framing,
sequence rules, ACKs, periodic reports, fault detection and recovery
timings, fault injection effects). It exists so that the PC tool, its HIL
scenario scripts and its tests can be exercised end to end. Results obtained
against it are not evidence about the real firmware and must never be
recorded in docs/verification/test_report.md.
"""
from __future__ import annotations

import collections
import threading
import time
from typing import Optional

from .protocol import (
    COMMAND_LENGTHS, FAULT_SEVERITY, FLAG_ATTITUDE_VALID, FLAG_CALIBRATING,
    FLAG_MEAS_INVALID, FLAG_STALE, INTERBYTE_TIMEOUT_S, Ack, AckResult,
    FaultCode, FaultCounters, FaultEvent, FaultInject, Frame, FrameParser,
    Info, Injection, MsgType, ParseError, ResetCause, SeqTracker, SensorData,
    SetMode, SimSensor, Source, Status, SystemState, Timing, encode_frame, sat16,
)
from .sensor_model import SensorModel, attitude_from_accel

# Mirrors firmware/Application/app_config.h
ACQ_PERIOD_MS = 20
REPORT_DECIMATION = 5
I2C_FAIL_THRESHOLD = 3
REINIT_PERIOD_MS = 1000
ACCEL_RANGE_MG = 2000
GYRO_RANGE_CDPS = 25000
TEMP_RANGE_CC = (-4000, 8500)
DATA_INVALID_THRESHOLD = 3
CAL_SAMPLES = 100
HEALTH_PERIOD_MS = 50
STARTUP_GRACE_MS = 500
STALE_TIMEOUT_MS = 5 * ACQ_PERIOD_MS
HEARTBEAT_TIMEOUT_MS = 10 * ACQ_PERIOD_MS
CRITICAL_RESET_DELAY_MS = 1000
WATCHDOG_MS = 1300            # stall -> reset, within HIL-08's 1.3-1.7 s window
SAMPLE_QUEUE_LEN = 8
STATUS_PERIOD_MS = 1000
INFO_EVERY_N_STATUS = 10
RECOVERY_MS = {
    FaultCode.SENS_INIT_FAIL: 500,
    FaultCode.I2C_READ_FAIL: 500,
    FaultCode.UART_PACKET_INVALID: 1000,
    FaultCode.SAMPLE_STALE: 500,
    FaultCode.DATA_INVALID: 500,
    FaultCode.ACQ_HEARTBEAT_FAIL: 500,
    FaultCode.QUEUE_OVERFLOW: 1000,
    FaultCode.DIAGNOSTIC_OUTPUT_FAIL: 1000,
}
TICK_S = 0.005


class _Pipe:
    """Thread-safe byte FIFO with a blocking, time-limited read."""

    def __init__(self):
        self._buf = bytearray()
        self._cond = threading.Condition()

    def write(self, data: bytes) -> None:
        with self._cond:
            self._buf += data
            self._cond.notify_all()

    def read(self, n: int, timeout: float) -> bytes:
        with self._cond:
            if not self._buf:
                self._cond.wait(timeout)
            out = bytes(self._buf[:n])
            del self._buf[:n]
            return out


class VirtualTransport:
    """PC end of the virtual serial line (same read/write/close as pyserial)."""

    def __init__(self, mcu: "VirtualMcu", timeout: float = 0.02):
        self._mcu = mcu
        self.timeout = timeout

    def read(self, n: int = 1) -> bytes:
        return self._mcu._tx_pipe.read(n, self.timeout)

    def write(self, data: bytes) -> int:
        self._mcu._receive(bytes(data))
        return len(data)

    def close(self) -> None:
        self._mcu.stop()


class VirtualMcu:
    def __init__(self, seed: Optional[int] = None, fault_injection: bool = True,
                 sensor_connected: bool = True, roll_deg: float = 3.0, pitch_deg: float = -2.0):
        self.fault_injection = fault_injection
        self.sensor_connected = sensor_connected
        self._sensor = SensorModel(roll_deg=roll_deg, pitch_deg=pitch_deg, seed=seed)
        self._tx_pipe = _Pipe()
        self._rx_lock = threading.Lock()
        self._rx_queue: collections.deque = collections.deque()
        self._stop = threading.Event()
        self._pending_reset: Optional[ResetCause] = None
        self._boot(ResetCause.POWER_ON)
        self._thread = threading.Thread(target=self._run, name="virtual-mcu", daemon=True)
        self._thread.start()

    def transport(self) -> VirtualTransport:
        return VirtualTransport(self)

    # ---------------------------------------------------- operator actions
    def disconnect_sensor(self) -> None:
        self.sensor_connected = False

    def connect_sensor(self) -> None:
        self.sensor_connected = True

    def power_cycle(self) -> None:
        self._pending_reset = ResetCause.POWER_ON

    def stop(self) -> None:
        self._stop.set()

    # ------------------------------------------------------------- state
    def _boot(self, cause: ResetCause) -> None:
        self.t0 = time.monotonic()
        self.reset_cause = cause
        self.tx_seq = 0
        self.parser = FrameParser(INTERBYTE_TIMEOUT_S)
        self.seq = SeqTracker()
        self.source = Source.PHYSICAL
        self.active: set = set()
        self.history: set = set()
        self.set_counts = [0] * 8
        self.recover_since: dict = {}
        self.c = collections.Counter()            # STATUS counters
        self.injections: dict = {}                # id -> end ms (None = until disabled)
        self.queue: collections.deque = collections.deque()
        self.queue_hwm = 0
        self.last_valid_ms = 0
        self.next_acq_ms = ACQ_PERIOD_MS
        self.acq_heartbeat_ms = 0
        self.sensor_ready = False
        self.next_reinit_ms = 0
        self.i2c_consec_fail = 0
        self.who_am_i = 0
        self.invalid_consec = 0
        self.sample_seq = {Source.PHYSICAL: 0, Source.SIMULATED: 0}
        self.cal_left = CAL_SAMPLES
        self.decimation = 0
        self.processed_in_period = 0
        self.samples_acquired = 0
        self.fault_latency_max = 0
        self.next_health_ms = HEALTH_PERIOD_MS
        self.next_status_ms = STATUS_PERIOD_MS
        self.status_count = 0
        self.prev = {"uart": 0, "queue": 0, "diag": 0}
        self.critical_since: Optional[int] = None
        self.stall_since: Optional[int] = None
        self._try_sensor_init(0)
        self._emit_info()

    def _now_ms(self) -> int:
        return int((time.monotonic() - self.t0) * 1000)

    # --------------------------------------------------------------- I/O
    def _receive(self, data: bytes) -> None:
        with self._rx_lock:
            self._rx_queue.append((time.monotonic(), data))

    def _emit(self, msg) -> None:
        seq = self.tx_seq
        self.tx_seq = (self.tx_seq + 1) & 0xFFFF
        if Injection.DIAG_TX_FAIL in self.injections:
            self.c["diag_drops"] += 1
            return
        self._tx_pipe.write(encode_frame(msg.TYPE, seq, msg.to_payload()))

    def _emit_info(self) -> None:
        self._emit(Info(fw_major=0, fw_minor=1, fw_patch=0, protocol_version=1,
                        reset_cause=self.reset_cause, mpu_who_am_i=self.who_am_i,
                        clock_source=0, fault_injection=int(self.fault_injection),
                        sysclk_hz=72_000_000, last_crash_kind=0, last_crash_info=0))

    # -------------------------------------------------------------- loop
    def _run(self) -> None:
        while not self._stop.is_set():
            if self._pending_reset is not None:
                cause, self._pending_reset = self._pending_reset, None
                with self._rx_lock:
                    self._rx_queue.clear()
                self._boot(cause)
            self._step()
            time.sleep(TICK_S)

    def _step(self) -> None:
        now = self._now_ms()
        self._comm_rx(now)
        self._expire_injections(now)
        while now >= self.next_acq_ms:
            self._acquire(self.next_acq_ms)
            self.next_acq_ms += ACQ_PERIOD_MS
        self._process()
        if now >= self.next_health_ms:
            self.next_health_ms += HEALTH_PERIOD_MS
            self._health(now)
        if now >= self.next_status_ms:
            self.next_status_ms += STATUS_PERIOD_MS
            self._periodic_reports(now)

    # ----------------------------------------------------------- comm rx
    def _comm_rx(self, now: int) -> None:
        with self._rx_lock:
            chunks = list(self._rx_queue)
            self._rx_queue.clear()
        for t, data in chunks:
            for item in self.parser.feed(data, now=t):
                self._on_parse(item, now)
        if self.parser.check_timeout(time.monotonic()):
            self._on_parse(ParseError.TIMEOUT, now)

    def _on_parse(self, item, now: int) -> None:
        if isinstance(item, Frame):
            self._dispatch(item, now)
        elif item == ParseError.CRC:
            self.c["uart_crc_errors"] += 1
            self.c["uart_invalid"] += 1
        else:  # version, length, timeout
            self.c["uart_frame_errors"] += 1
            self.c["uart_invalid"] += 1

    def _ack(self, f: Frame, result: AckResult) -> None:
        self._emit(Ack(acked_seq=f.seq, acked_type=f.type, result=result))

    def _dispatch(self, f: Frame, now: int) -> None:
        if f.type == MsgType.PING and not f.payload:
            self.seq.reset()
        cls, missing = self.seq.check(f.seq)
        if not SeqTracker.accepted(cls):
            self.c["uart_seq_errors"] += 1
            self.c["uart_invalid"] += 1
            return
        self.c["seq_missing"] += missing
        expected = COMMAND_LENGTHS.get(f.type)
        if expected is None or len(f.payload) != expected:
            self.c["uart_frame_errors"] += 1
            self.c["uart_invalid"] += 1
            self._ack(f, AckResult.UNKNOWN_TYPE if expected is None else AckResult.BAD_LENGTH)
            return
        self.c["uart_rx_ok"] += 1
        msg = f.decode()
        if isinstance(msg, SimSensor):
            if self.source == Source.SIMULATED:
                self._enqueue({"tick": now, "source": Source.SIMULATED,
                               "accel": msg.accel_mg, "gyro": msg.gyro_cdps,
                               "temp": msg.temp_cc, "saturated": False})
        elif isinstance(msg, SetMode):
            if msg.source not in (0, 1):
                self._ack(f, AckResult.BAD_PARAM)
                return
            if msg.source != self.source:
                self.source = Source(msg.source)
                self.last_valid_ms = now
                self.cal_left = CAL_SAMPLES
            self._ack(f, AckResult.OK)
        elif isinstance(msg, FaultInject):
            if not self.fault_injection:
                self._ack(f, AckResult.DISABLED)
            elif msg.enable > 1 or msg.id not in Injection._value2member_map_:
                self._ack(f, AckResult.BAD_PARAM)
            else:
                if msg.enable:
                    self.injections[Injection(msg.id)] = (now + msg.duration_ms) if msg.duration_ms else None
                else:
                    self.injections.pop(Injection(msg.id), None)
                self._ack(f, AckResult.OK)
        elif f.type == MsgType.CLEAR_HISTORY:
            self.history = set(self.active)
            self._ack(f, AckResult.OK)
        elif f.type == MsgType.PING:
            self._ack(f, AckResult.OK)

    def _expire_injections(self, now: int) -> None:
        for inj, end in list(self.injections.items()):
            if end is not None and now >= end:
                del self.injections[inj]

    # ------------------------------------------------------ acquisition
    def _try_sensor_init(self, now: int) -> None:
        ok = self.sensor_connected and Injection.I2C_FAIL not in self.injections
        self.sensor_ready = ok
        self.next_reinit_ms = now + REINIT_PERIOD_MS
        if ok:
            self.who_am_i = 0x68
            self.i2c_consec_fail = 0

    def _acquire(self, tick: int) -> None:
        if Injection.ACQ_STALL in self.injections:
            if self.stall_since is None:
                self.stall_since = tick
            return                          # no heartbeat, no samples
        self.acq_heartbeat_ms = tick
        if self.source != Source.PHYSICAL:
            return
        if not self.sensor_ready:
            if tick >= self.next_reinit_ms:
                self._try_sensor_init(tick)
            return
        if not self.sensor_connected or Injection.I2C_FAIL in self.injections:
            self.c["i2c_errors"] += 1
            self.i2c_consec_fail += 1
            if self.i2c_consec_fail >= I2C_FAIL_THRESHOLD:
                self.sensor_ready = False
                self.next_reinit_ms = tick + REINIT_PERIOD_MS
            return
        self.i2c_consec_fail = 0
        self.samples_acquired += 1
        m = self._sensor.sample(tick / 1000.0)
        saturated = Injection.SENSOR_CORRUPT in self.injections
        accel = (ACCEL_RANGE_MG,) * 3 if saturated else m.accel_mg
        self._enqueue({"tick": tick, "source": Source.PHYSICAL, "accel": accel,
                       "gyro": m.gyro_cdps, "temp": m.temp_cc, "saturated": saturated})

    def _enqueue(self, sample: dict) -> None:
        if len(self.queue) >= SAMPLE_QUEUE_LEN:
            self.c["queue_overflows"] += 1      # drop newest, like the firmware
            return
        self.queue.append(sample)
        self.queue_hwm = max(self.queue_hwm, len(self.queue))

    # ------------------------------------------------------- processing
    def _process(self) -> None:
        if Injection.PROC_STALL in self.injections:
            return
        while self.queue:
            s = self.queue.popleft()
            self.processed_in_period += 1
            ax, ay, az = s["accel"]
            invalid = (s["saturated"]
                       or any(abs(a) > ACCEL_RANGE_MG for a in s["accel"])
                       or any(abs(g) > GYRO_RANGE_CDPS for g in s["gyro"])
                       or not TEMP_RANGE_CC[0] <= s["temp"] <= TEMP_RANGE_CC[1])
            flags = 0
            roll = pitch = 0.0
            if invalid:
                self.c["invalid_samples"] += 1
                self.invalid_consec += 1
                flags |= FLAG_MEAS_INVALID
            else:
                self.invalid_consec = 0
                self.last_valid_ms = s["tick"]
                if self.cal_left > 0:
                    self.cal_left -= 1
                    flags |= FLAG_CALIBRATING
                roll, pitch = attitude_from_accel(ax, ay, az)
                flags |= FLAG_ATTITUDE_VALID
            if FaultCode.SAMPLE_STALE in self.active:
                flags |= FLAG_STALE
            src = s["source"]
            self.sample_seq[src] = (self.sample_seq[src] + 1) & 0xFFFF
            self.decimation += 1
            if self.decimation >= REPORT_DECIMATION or invalid:
                self.decimation = 0
                self._emit(SensorData(sample_seq=self.sample_seq[src], tick_ms=s["tick"],
                                      accel_mg=tuple(s["accel"]), gyro_cdps=tuple(s["gyro"]),
                                      temp_cc=s["temp"], roll_cdeg=sat16(roll * 100),
                                      pitch_cdeg=sat16(pitch * 100), source=src, flags=flags))

    # ----------------------------------------------------------- health
    def _health(self, now: int) -> None:
        totals = {"uart": self.c["uart_invalid"], "queue": self.c["queue_overflows"],
                  "diag": self.c["diag_drops"]}
        changed = {k: totals[k] != self.prev[k] for k in totals}
        self.prev = totals
        if now < STARTUP_GRACE_MS:
            return
        stale_age = now - self.last_valid_ms
        hb_age = now - self.acq_heartbeat_ms
        cond = {
            FaultCode.SENS_INIT_FAIL: self.source == Source.PHYSICAL and not self.sensor_ready,
            FaultCode.I2C_READ_FAIL: self.i2c_consec_fail >= I2C_FAIL_THRESHOLD,
            FaultCode.UART_PACKET_INVALID: changed["uart"],
            FaultCode.SAMPLE_STALE: stale_age > STALE_TIMEOUT_MS,
            FaultCode.DATA_INVALID: self.invalid_consec >= DATA_INVALID_THRESHOLD,
            FaultCode.ACQ_HEARTBEAT_FAIL: hb_age > HEARTBEAT_TIMEOUT_MS,
            FaultCode.QUEUE_OVERFLOW: changed["queue"],
            FaultCode.DIAGNOSTIC_OUTPUT_FAIL: changed["diag"],
        }
        for code, bad in cond.items():
            if bad:
                self.recover_since.pop(code, None)
                if code not in self.active:
                    if code == FaultCode.SAMPLE_STALE:
                        self.fault_latency_max = max(self.fault_latency_max, stale_age)
                    self._set_fault(code, True, now)
            elif code in self.active:
                since = self.recover_since.setdefault(code, now)
                if now - since >= RECOVERY_MS[code]:
                    self.recover_since.pop(code, None)
                    self._set_fault(code, False, now)
        # Watchdog: a stalled acquisition task stops kicking the IWDG.
        if self.stall_since is not None and now - self.stall_since >= WATCHDOG_MS:
            self._pending_reset = ResetCause.IWDG

    def _set_fault(self, code: FaultCode, active: bool, now: int) -> None:
        if active:
            self.active.add(code)
            self.history.add(code)
            self.set_counts[code] = min(0xFFFF, self.set_counts[code] + 1)
        else:
            self.active.discard(code)
        self._emit(FaultEvent(code=code, active=int(active), severity=FAULT_SEVERITY[code],
                              tick_ms=now, occurrences=self.set_counts[code]))

    # ---------------------------------------------------------- reports
    def _system_state(self, now: int) -> SystemState:
        if now < STARTUP_GRACE_MS:
            return SystemState.INIT
        sev = [FAULT_SEVERITY[c] for c in self.active]
        if any(s == 3 for s in sev):
            return SystemState.FAULT
        return SystemState.DEGRADED if sev else SystemState.NORMAL

    def _periodic_reports(self, now: int) -> None:
        mask = lambda codes: sum(1 << int(c) for c in codes)
        hb = 0b11111 & ~(0b10 if Injection.ACQ_STALL in self.injections else 0)
        self._emit(Status(
            uptime_ms=now, system_state=self._system_state(now), source=self.source,
            active_faults=mask(self.active), history_faults=mask(self.history),
            heartbeat_ok_mask=hb, fi_active_mask=mask(self.injections),
            queue_overflows=self.c["queue_overflows"], uart_crc_errors=self.c["uart_crc_errors"],
            uart_frame_errors=self.c["uart_frame_errors"], uart_seq_errors=self.c["uart_seq_errors"],
            uart_rx_ok=self.c["uart_rx_ok"], i2c_errors=self.c["i2c_errors"],
            invalid_samples=self.c["invalid_samples"], diag_drops=self.c["diag_drops"],
            seq_missing=self.c["seq_missing"]))
        rate = self.processed_in_period * 100 * 1000 // STATUS_PERIOD_MS
        self.processed_in_period = 0
        self._emit(Timing(
            period_min_us=19_985, period_max_us=20_015, acq_exec_max_us=850,
            sched_delay_max_us=12, proc_exec_max_us=410, missed_deadlines=0,
            samples_acquired=self.samples_acquired, fault_latency_max_ms=self.fault_latency_max,
            measured_rate_chz=min(0xFFFF, rate), queue_hwm=self.queue_hwm,
            stack_hwm_words=(140, 150, 160, 210, 130)))
        self._emit(FaultCounters(count=tuple(self.set_counts)))
        self.status_count += 1
        if self.status_count % INFO_EVERY_N_STATUS == 0:
            self._emit_info()
