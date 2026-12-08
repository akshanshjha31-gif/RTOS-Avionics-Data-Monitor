"""Hardware-in-the-loop scenarios HIL-01 .. HIL-11 (docs/verification/verification_plan.md §3).

Each scenario drives the board through a Link, checks the expected result and
records what it measured. Steps that need a person (unplugging the sensor,
power-cycling, looking at the LED) go through an Operator.

Labelling (verification plan §3): bad frames sent by the PC are *simulated*
faults; FAULT_INJECT faults are *injected* faults. Neither is a physical
hardware failure, and the report says which was used.
"""
from __future__ import annotations

import math
import statistics
import time
from dataclasses import dataclass, field
from typing import Callable, Optional

from .link import Link, Rx
from .protocol import (
    FLAG_CALIBRATING, FLAG_MEAS_INVALID, Ack, AckResult, FaultCode, FaultEvent,
    Info, Injection, MsgType, ResetCause, SensorData, Source, Status, Timing,
    encode_frame, enum_name,
)
from .sensor_model import SensorModel
from .streamer import SimStreamer


# ------------------------------------------------------------------ results
@dataclass
class Check:
    name: str
    passed: Optional[bool]          # None = not judged automatically
    detail: str = ""


@dataclass
class Result:
    id: str
    title: str
    stimulus: str = ""              # "simulated", "injected", "physical", ...
    checks: list = field(default_factory=list)
    notes: list = field(default_factory=list)
    skipped: Optional[str] = None
    duration_s: float = 0.0

    def check(self, name: str, passed: Optional[bool], detail: str = "") -> bool:
        self.checks.append(Check(name, passed, detail))
        return bool(passed)

    def note(self, text: str) -> None:
        self.notes.append(text)

    @property
    def verdict(self) -> str:
        if self.skipped:
            return "SKIPPED"
        if any(c.passed is False for c in self.checks):
            return "FAIL"
        if any(c.passed is None for c in self.checks) or not self.checks:
            return "INCOMPLETE"
        return "PASS"


# ----------------------------------------------------------------- operator
class Operator:
    """Things only a person at the bench can do."""

    def step(self, instruction: str, action: str) -> None:
        raise NotImplementedError

    def confirm(self, question: str) -> Optional[bool]:
        raise NotImplementedError


class ConsoleOperator(Operator):
    def step(self, instruction: str, action: str) -> None:
        print(f"\n  >>> OPERATOR: {instruction}")
        input("  >>> Press Enter when done... ")

    def confirm(self, question: str) -> Optional[bool]:
        while True:
            ans = input(f"\n  >>> OPERATOR: {question} [y/n/s=skip] ").strip().lower()
            if ans in ("y", "yes"):
                return True
            if ans in ("n", "no"):
                return False
            if ans in ("s", "skip", ""):
                return None


class VirtualOperator(Operator):
    """Performs bench actions on a VirtualMcu; visual checks cannot be answered."""

    def __init__(self, vm):
        self.vm = vm

    def step(self, instruction: str, action: str) -> None:
        print(f"  [virtual operator] {instruction}")
        if action in ("power_cycle", "disconnect_power_cycle"):
            if action == "disconnect_power_cycle":
                self.vm.disconnect_sensor()
            self.vm.power_cycle()
        elif action == "connect":
            self.vm.connect_sensor()

    def confirm(self, question: str) -> Optional[bool]:
        print(f"  [virtual operator] cannot observe: {question}")
        return None


# ------------------------------------------------------------------ helpers
class Ctx:
    def __init__(self, link: Link, operator: Operator, log: Callable[[str], None] = print,
                 seed: Optional[int] = None, long_run_s: float = 8 * 3600, nominal_s: float = 60):
        self.link = link
        self.op = operator
        self.log = log
        self.seed = seed
        self.long_run_s = long_run_s
        self.nominal_s = nominal_s

    def fault_event(self, code: int, active: bool, timeout: float, since: int) -> Optional[Rx]:
        return self.link.wait_for(
            lambda r: isinstance(r.msg, FaultEvent) and r.msg.code == code and bool(r.msg.active) == active,
            timeout, since)

    def status(self, since: Optional[int] = None, timeout: float = 2.5) -> Optional[Status]:
        return self.link.wait_status(timeout, since)

    def timing(self, since: Optional[int] = None, timeout: float = 2.5) -> Optional[Timing]:
        rx = self.link.wait_for(lambda r: isinstance(r.msg, Timing), timeout, since)
        return rx.msg if rx else None

    def info(self, since: Optional[int] = None, timeout: float = 3.0,
             pred: Callable[[Info], bool] = lambda m: True) -> Optional[Rx]:
        return self.link.wait_for(lambda r: isinstance(r.msg, Info) and pred(r.msg), timeout, since)

    def session(self, res: Result) -> bool:
        ack = self.link.ping()
        ok = ack is not None and ack.result == AckResult.OK
        if not ok:
            res.check("Link up (PING acknowledged)", False,
                      "no ACK to PING: check port, wiring (PA9/PA10), baud 115200, board powered")
        return ok

    def set_mode(self, res: Result, source: Source) -> bool:
        ack = self.link.set_mode(source)
        if ack is None or ack.result != AckResult.OK:
            res.check(f"SET_MODE {source.name} acknowledged", False, describe_ack(ack))
            return False
        return True

    def inject(self, res: Result, inj: Injection, duration_ms: int) -> Optional[float]:
        """Start an injection. Returns PC time of the ACK, or None (result updated)."""
        ack_mark = self.link.mark()
        ack = self.link.fault_inject(inj, True, duration_ms)
        if ack is not None and ack.result == AckResult.DISABLED:
            res.skipped = "fault injection is compiled out of this firmware (ACK 4, build fw-release-nofi)"
            return None
        if ack is None or ack.result != AckResult.OK:
            res.check(f"FAULT_INJECT {inj.name} acknowledged", False, describe_ack(ack))
            return None
        rx = self.link.wait_for(lambda r: isinstance(r.msg, Ack), 0.1, ack_mark)
        return rx.t if rx else time.monotonic()

    def boot_info(self, since: int, timeout: float) -> Optional[Rx]:
        """INFO sent at boot: the MCU numbers its frames from 0 after reset."""
        return self.link.wait_for(lambda r: isinstance(r.msg, Info) and r.frame.seq < 8, timeout, since)

    def settle(self, res: Result, codes: tuple, timeout: float = 5.0) -> bool:
        """Wait until none of `codes` is active, so leftovers from an earlier
        scenario cannot mask the transitions this one looks for."""
        deadline = time.monotonic() + timeout
        mark = self.link.mark()
        while time.monotonic() < deadline:
            st = self.status(mark, timeout=max(0.1, deadline - time.monotonic()))
            if st is None:
                break
            if not any(fault_bit(st.active_faults, c) for c in codes):
                return True
            mark = self.link.mark()
        res.note("Started with " + ", ".join(c.name for c in codes) + " possibly still active.")
        return False

    def events_between(self, since: int, until: Optional[int] = None) -> list:
        return [r for r in self.link.received(since, until) if isinstance(r.msg, FaultEvent)]


def describe_ack(ack: Optional[Ack]) -> str:
    return "no ACK" if ack is None else f"ACK result {ack.result} ({enum_name(AckResult, ack.result)})"


def fault_bit(mask: int, code: FaultCode) -> bool:
    return bool(mask & (1 << int(code)))


def fmt_s(dt: Optional[float]) -> str:
    return "n/a" if dt is None else f"{dt * 1000:.0f} ms"


# ---------------------------------------------------------------- scenarios
def hil01(ctx: Ctx, res: Result) -> None:
    res.stimulus = "physical sensor, no faults"
    boot_mark = ctx.link.mark()
    ctx.op.step("Connect the MPU-6050, lay the unit still, then power-cycle the Blue Pill.", "power_cycle")
    info_rx = ctx.boot_info(boot_mark, timeout=4.0)
    if info_rx is None:
        res.note("No INFO seen after power cycle; waiting up to 11 s for the periodic one.")
        info_rx = ctx.info(None, timeout=11.0)
    if not ctx.session(res) or not ctx.set_mode(res, Source.PHYSICAL):
        return
    info = info_rx.msg if info_rx else None
    res.check("INFO received", info is not None, info.describe() if info else "no INFO frame")
    if info:
        res.check("WHO_AM_I = 0x68", info.mpu_who_am_i == 0x68, f"0x{info.mpu_who_am_i:02X}")
        res.check("Clock source HSE 72 MHz", info.clock_source == 0, f"clock_source={info.clock_source}")

    ctx.log(f"  collecting for {ctx.nominal_s:.0f} s ...")
    mark = ctx.link.mark()
    gaps0 = ctx.link.mcu_frames_missing
    time.sleep(ctx.nominal_s)
    rxs = ctx.link.received(mark)

    statuses = [r.msg for r in rxs if isinstance(r.msg, Status) and r.msg.uptime_ms >= 500]
    with_faults = [s for s in statuses if s.active_faults]
    res.check("No active faults after 0.5 s grace", bool(statuses) and not with_faults,
              f"{len(statuses)} STATUS frames, {len(with_faults)} with active faults"
              + (f": first {with_faults[0].describe()}" if with_faults else ""))

    timings = [r.msg for r in rxs if isinstance(r.msg, Timing)]
    rates = [t.measured_rate_chz / 100 for t in timings[1:]]   # first period may include start-up
    if rates:
        res.check("Processed rate ~50 Hz (49.5-50.5)", all(49.5 <= r <= 50.5 for r in rates),
                  f"min {min(rates):.2f} Hz, max {max(rates):.2f} Hz over {len(rates)} reports")
    else:
        res.check("Processed rate ~50 Hz (49.5-50.5)", False, "fewer than 2 TIMING frames")
    if timings:
        t = timings[-1]
        res.note(f"TIMING (last): {t.describe()}")
        res.check("Acquisition period min/max recorded", t.period_min_us > 0 and t.period_max_us > 0,
                  f"{t.period_min_us} .. {t.period_max_us} us"
                  + ("" if t.period_min_us else " (0 = DWT not available on this MCU)"))

    samples = [r.msg for r in rxs if isinstance(r.msg, SensorData)
               and not r.msg.flags & (FLAG_MEAS_INVALID | FLAG_CALIBRATING)]
    if samples:
        mags = [math.sqrt(sum((a / 1000) ** 2 for a in s.accel_mg)) for s in samples]
        rolls = [s.roll_cdeg / 100 for s in samples]
        pitches = [s.pitch_cdeg / 100 for s in samples]
        m = statistics.fmean(mags)
        res.check("|a| ~ 1 g (0.9-1.1)", 0.9 <= m <= 1.1, f"mean {m:.3f} g over {len(samples)} samples")
        res.note(f"Static tilt: roll {statistics.fmean(rolls):+.2f} deg (sd {statistics.pstdev(rolls):.2f}), "
                 f"pitch {statistics.fmean(pitches):+.2f} deg (sd {statistics.pstdev(pitches):.2f}). "
                 "Compare with the unit's actual tilt.")
    else:
        res.check("|a| ~ 1 g (0.9-1.1)", False, "no valid SENSOR_DATA frames")
    res.note(f"MCU frames missing (TX sequence gaps) during run: {ctx.link.mcu_frames_missing - gaps0}")


def hil02(ctx: Ctx, res: Result) -> None:
    res.stimulus = "physical: sensor disconnected"
    mark = ctx.link.mark()
    ctx.op.step("Disconnect the GY-521 (MPU-6050) board, then power-cycle the Blue Pill.",
                "disconnect_power_cycle")
    if ctx.boot_info(mark, timeout=5.0) is None:
        res.note("No boot INFO seen (continuing).")
    if not ctx.session(res):
        return
    st = None
    deadline = time.monotonic() + 4.0
    while time.monotonic() < deadline:
        st = ctx.status(timeout=1.5)
        if st and fault_bit(st.active_faults, FaultCode.SENS_INIT_FAIL) and \
                fault_bit(st.active_faults, FaultCode.SAMPLE_STALE):
            break
    res.check("SENS_INIT_FAIL active", bool(st) and fault_bit(st.active_faults, FaultCode.SENS_INIT_FAIL),
              st.describe() if st else "no STATUS")
    res.check("SAMPLE_STALE active", bool(st) and fault_bit(st.active_faults, FaultCode.SAMPLE_STALE))

    mark = ctx.link.mark()
    ctx.op.step("Reconnect the GY-521 now (press Enter immediately after).", "connect")
    t_conn = time.monotonic()
    for code in (FaultCode.SENS_INIT_FAIL, FaultCode.SAMPLE_STALE):
        rx = ctx.fault_event(code, False, timeout=4.0, since=mark)
        res.check(f"{code.name} cleared after reconnect (expected <= 1.5 s)",
                  rx is not None and rx.t - t_conn <= 1.5 + 0.5,
                  f"after {fmt_s(rx.t - t_conn)} (operator timing, +-0.5 s)" if rx else "not cleared within 4 s")


def hil03(ctx: Ctx, res: Result) -> None:
    res.stimulus = "commands from PC"
    if not ctx.session(res):
        return
    link = ctx.link
    cases = [
        ("PING", lambda: link.command(MsgType.PING), AckResult.OK),
        ("SET_MODE 1", lambda: link.set_mode(Source.SIMULATED), AckResult.OK),
        ("Unknown type 0x7E", lambda: link.command(0x7E, b""), AckResult.UNKNOWN_TYPE),
        ("Wrong length (PING with 1 byte)", lambda: link.command(MsgType.PING, b"\x00"), AckResult.BAD_LENGTH),
        ("Bad mode (SET_MODE 7)", lambda: link.command(MsgType.SET_MODE, b"\x07"), AckResult.BAD_PARAM),
    ]
    for name, fn, expected in cases:
        ack = fn()
        res.check(f"{name} -> ACK {int(expected)} {expected.name}",
                  ack is not None and ack.result == expected, describe_ack(ack))
    link.set_mode(Source.PHYSICAL)


def hil04(ctx: Ctx, res: Result) -> None:
    res.stimulus = "simulated: corrupted frames sent by the PC"
    if not ctx.session(res):
        return
    link = ctx.link
    ctx.settle(res, (FaultCode.UART_PACKET_INVALID,))
    base = ctx.status(timeout=2.5)
    if base is None:
        res.check("Baseline STATUS", False, "no STATUS frame")
        return
    mark = link.mark()
    seq = link.next_seq()       # bad frames never reach the sequence check
    for i in range(100):
        good = bytearray(encode_frame(MsgType.PING, seq))
        good[-2] ^= 0x01        # flip one CRC bit
        link.send_raw(bytes(good), f"HIL-04 CRC error {i + 1}/100")
        time.sleep(0.005)
    for i in range(10):
        hdr = bytes((0xA5, 0x5A, 0x01, MsgType.PING, seq & 0xFF, seq >> 8, 200))
        link.send_raw(hdr, f"HIL-04 LEN=200 {i + 1}/10")
        time.sleep(0.005)
    for i in range(10):
        link.send_raw(encode_frame(MsgType.SET_MODE, seq, b"\x00")[:6], f"HIL-04 truncated {i + 1}/10")
        time.sleep(0.060)       # > 20 ms inter-byte timeout
    t_last_bad = time.monotonic()

    set_rx = ctx.fault_event(FaultCode.UART_PACKET_INVALID, True, 1.5, mark)
    res.check("UART_PACKET_INVALID set", set_rx is not None)
    clr_rx = ctx.fault_event(FaultCode.UART_PACKET_INVALID, False, 3.0, mark)
    dt = clr_rx.t - t_last_bad if clr_rx else None
    res.check("UART_PACKET_INVALID cleared ~1 s after last bad frame (0.9-1.5 s)",
              dt is not None and 0.9 <= dt <= 1.5, fmt_s(dt))

    after = ctx.status(link.mark(), timeout=2.5)
    if after is None:
        res.check("STATUS after test", False, "no STATUS frame")
        return
    d_crc = after.uart_crc_errors - base.uart_crc_errors
    d_frame = after.uart_frame_errors - base.uart_frame_errors
    res.check("uart_crc_errors +100", d_crc == 100, f"+{d_crc}")
    res.check("uart_frame_errors +20 (10 LEN=200, 10 truncated)", d_frame == 20, f"+{d_frame}")


def hil05(ctx: Ctx, res: Result) -> None:
    res.stimulus = "injected: FAULT_INJECT I2C_FAIL 2000 ms"
    if not ctx.session(res) or not ctx.set_mode(res, Source.PHYSICAL):
        return
    ctx.settle(res, (FaultCode.I2C_READ_FAIL, FaultCode.SENS_INIT_FAIL))
    mark = ctx.link.mark()
    t0 = ctx.inject(res, Injection.I2C_FAIL, 2000)
    if t0 is None:
        return
    i2c = ctx.fault_event(FaultCode.I2C_READ_FAIL, True, 1.0, mark)
    res.check("I2C_READ_FAIL set (after 3 failed reads)", i2c is not None,
              f"{fmt_s(i2c.t - t0)} after ACK" if i2c else "not raised within 1 s")
    init = ctx.fault_event(FaultCode.SENS_INIT_FAIL, True, 2.5, mark)
    res.check("SENS_INIT_FAIL set (re-init fails)", init is not None,
              f"{fmt_s(init.t - t0)} after ACK" if init else "not raised within 2.5 s")
    # Injection ends at 2.0 s; re-init <= 1 s later; clear 500 ms after that.
    for code in (FaultCode.I2C_READ_FAIL, FaultCode.SENS_INIT_FAIL):
        clr = ctx.fault_event(code, False, max(0.1, t0 + 5.0 - time.monotonic()), mark)
        dt = clr.t - t0 if clr else None
        res.check(f"{code.name} cleared after injection end + re-init + 500 ms (2.5-4.0 s)",
                  dt is not None and 2.4 <= dt <= 4.0, f"{fmt_s(dt)} after ACK")


def hil06(ctx: Ctx, res: Result) -> None:
    res.stimulus = "simulated: SIM_SENSOR stream paused for 1 s"
    if not ctx.session(res) or not ctx.set_mode(res, Source.SIMULATED):
        return
    streamer = SimStreamer(ctx.link, SensorModel(seed=ctx.seed)).start()
    try:
        time.sleep(1.0)
        ctx.settle(res, (FaultCode.SAMPLE_STALE,))
        st = ctx.status(timeout=2.5)
        res.check("No SAMPLE_STALE while streaming at 50 Hz",
                  st is not None and not fault_bit(st.active_faults, FaultCode.SAMPLE_STALE),
                  st.describe() if st else "no STATUS")
        mark = ctx.link.mark()
        streamer.stop()
        t_stop = streamer.last_send_t
        set_rx = ctx.fault_event(FaultCode.SAMPLE_STALE, True, 1.0, mark)
        lat = set_rx.t - t_stop if set_rx else None
        res.check("SAMPLE_STALE raised ~100-150 ms after last sample (PC-side <= 250 ms)",
                  lat is not None and lat <= 0.25,
                  f"{fmt_s(lat)} from last frame sent to event received (includes UART/USB latency)")
        time.sleep(max(0.0, t_stop + 1.0 - time.monotonic()))
        mark = ctx.link.mark()
        streamer = SimStreamer(ctx.link, SensorModel(seed=ctx.seed)).start()
        t_resume = time.monotonic()
        clr = ctx.fault_event(FaultCode.SAMPLE_STALE, False, 2.0, mark)
        dt = clr.t - t_resume if clr else None
        res.check("SAMPLE_STALE clears ~500 ms after resuming (0.4-0.9 s)",
                  dt is not None and 0.4 <= dt <= 0.9, fmt_s(dt))
        tm = ctx.timing(ctx.link.mark())
        res.note(f"TIMING worst detection latency: {tm.fault_latency_max_ms} ms" if tm else "no TIMING frame")
    finally:
        streamer.stop()
        ctx.link.set_mode(Source.PHYSICAL)


def hil07(ctx: Ctx, res: Result) -> None:
    res.stimulus = "injected: FAULT_INJECT PROC_STALL 500 ms"
    if not ctx.session(res) or not ctx.set_mode(res, Source.PHYSICAL):
        return
    ctx.settle(res, (FaultCode.QUEUE_OVERFLOW,))
    base_st = ctx.status(timeout=2.5)
    base_tm = ctx.timing(timeout=2.5)
    mark = ctx.link.mark()
    t0 = ctx.inject(res, Injection.PROC_STALL, 500)
    if t0 is None:
        return
    set_rx = ctx.fault_event(FaultCode.QUEUE_OVERFLOW, True, 1.5, mark)
    res.check("QUEUE_OVERFLOW set", set_rx is not None)
    clr = ctx.fault_event(FaultCode.QUEUE_OVERFLOW, False, 3.5, mark)
    dt = clr.t - (t0 + 0.5) if clr else None
    res.check("QUEUE_OVERFLOW clears ~1 s after stall ends (0.8-1.6 s)",
              dt is not None and 0.8 <= dt <= 1.6, fmt_s(dt))
    st = ctx.status(ctx.link.mark())
    tm = ctx.timing(ctx.link.mark())
    if base_st and st:
        d = st.queue_overflows - base_st.queue_overflows
        res.check("queue_overflows increased", d > 0, f"+{d}")
    if tm:
        res.check("Queue high-water mark = 8", tm.queue_hwm == 8, str(tm.queue_hwm))
    if base_tm and tm:
        d = tm.missed_deadlines - base_tm.missed_deadlines
        res.check("No missed acquisition deadlines", d == 0, f"+{d}")


def hil08(ctx: Ctx, res: Result) -> None:
    res.stimulus = "injected: FAULT_INJECT ACQ_STALL indefinite (board will reset)"
    if not ctx.session(res) or not ctx.set_mode(res, Source.PHYSICAL):
        return
    ctx.settle(res, (FaultCode.ACQ_HEARTBEAT_FAIL,))
    mark = ctx.link.mark()
    t0 = ctx.inject(res, Injection.ACQ_STALL, 0)
    if t0 is None:
        return
    hb = ctx.fault_event(FaultCode.ACQ_HEARTBEAT_FAIL, True, 1.0, mark)
    dt = hb.t - t0 if hb else None
    res.check("ACQ_HEARTBEAT_FAIL (CRITICAL) ~200 ms after stall (0.15-0.40 s)",
              dt is not None and 0.15 <= dt <= 0.40, fmt_s(dt))
    if hb:
        res.check("Severity CRITICAL", hb.msg.severity == 3, str(hb.msg.severity))
    boot = ctx.info(mark, timeout=6.0, pred=lambda m: m.reset_cause == ResetCause.IWDG)
    rt = boot.t - t0 if boot else None
    res.check("Board reset by the watchdog (INFO reset cause 4 IWDG)", boot is not None,
              boot.msg.describe() if boot else "no INFO with reset cause IWDG within 6 s")
    res.check("Reset ~1.3-1.7 s after stall (boot INFO within 1.2-3.0 s)",
              rt is not None and 1.2 <= rt <= 3.0,
              f"boot INFO {fmt_s(rt)} after ACK (includes firmware start-up time)")
    led = ctx.op.confirm("Was the LED solid (not blinking) between the stall and the reset?")
    res.check("LED solid during stall (visual)", led)
    time.sleep(0.5)
    ctx.link.ping()


def hil09(ctx: Ctx, res: Result) -> None:
    res.stimulus = "simulated: SIM accel 5 g; injected: FAULT_INJECT SENSOR_CORRUPT 1000 ms"
    if not ctx.session(res):
        return

    def judge(label: str, mark: int, t_start: float, window: float) -> None:
        set_rx = ctx.fault_event(FaultCode.DATA_INVALID, True, window, mark)
        inv_before = [r for r in ctx.link.received(mark, set_rx.index if set_rx else None)
                      if isinstance(r.msg, SensorData) and r.msg.flags & FLAG_MEAS_INVALID]
        res.check(f"[{label}] DATA_INVALID set after >= 3 invalid samples",
                  set_rx is not None and len(inv_before) >= 3,
                  f"{len(inv_before)} invalid samples reported before the event" if set_rx else "not raised")
        any_flag = any(isinstance(r.msg, SensorData) and r.msg.flags & FLAG_MEAS_INVALID
                       for r in ctx.link.received(mark))
        res.check(f"[{label}] SENSOR_DATA carries MEAS_INVALID", any_flag)

    def uart_quiet(label: str, mark: int) -> None:
        rxs = ctx.link.received(mark)
        raised = any(isinstance(r.msg, FaultEvent) and r.msg.code == FaultCode.UART_PACKET_INVALID
                     and r.msg.active for r in rxs) or \
            any(isinstance(r.msg, Status) and fault_bit(r.msg.active_faults, FaultCode.UART_PACKET_INVALID)
                for r in rxs)
        res.check(f"[{label}] UART_PACKET_INVALID not raised", not raised)

    # Part A: out-of-range simulated measurement in valid frames
    if not ctx.set_mode(res, Source.SIMULATED):
        return
    streamer = SimStreamer(ctx.link, SensorModel(seed=ctx.seed)).start()
    try:
        time.sleep(1.0)
        ctx.settle(res, (FaultCode.DATA_INVALID, FaultCode.UART_PACKET_INVALID))
        mark = ctx.link.mark()
        streamer.model = SensorModel(seed=ctx.seed, accel_override_mg={0: 5000})
        t = time.monotonic()
        judge("SIM 5 g", mark, t, 1.0)
        time.sleep(max(0.0, t + 1.0 - time.monotonic()))
        streamer.model = SensorModel(seed=ctx.seed)
        clr = ctx.fault_event(FaultCode.DATA_INVALID, False, 2.0, mark)
        res.check("[SIM 5 g] DATA_INVALID clears after valid data resumes", clr is not None)
        uart_quiet("SIM 5 g", mark)
    finally:
        streamer.stop()

    # Part B: injected sensor corruption in PHYSICAL mode
    if not ctx.set_mode(res, Source.PHYSICAL):
        return
    ctx.settle(res, (FaultCode.DATA_INVALID, FaultCode.UART_PACKET_INVALID, FaultCode.SAMPLE_STALE))
    mark = ctx.link.mark()
    t0 = ctx.inject(res, Injection.SENSOR_CORRUPT, 1000)
    if t0 is None:
        res.skipped = None
        res.note("Part B skipped: fault injection compiled out.")
        return
    judge("SENSOR_CORRUPT", mark, t0, 1.0)
    clr = ctx.fault_event(FaultCode.DATA_INVALID, False, 3.0, mark)
    res.check("[SENSOR_CORRUPT] DATA_INVALID clears after injection ends", clr is not None)
    uart_quiet("SENSOR_CORRUPT", mark)


def hil10(ctx: Ctx, res: Result) -> None:
    res.stimulus = "injected: FAULT_INJECT DIAG_TX_FAIL 1000 ms"
    if not ctx.session(res) or not ctx.set_mode(res, Source.PHYSICAL):
        return
    ctx.settle(res, (FaultCode.DIAGNOSTIC_OUTPUT_FAIL,))
    base_tm = ctx.timing(timeout=2.5)
    missing0 = ctx.link.mcu_frames_missing
    mark = ctx.link.mark()
    # The firmware turns the injection on before it queues the ACK, and the
    # diagnostics task then discards the ACK like every other frame. So no ACK
    # is expected here; the TX sequence gap below shows the command took effect.
    ack = ctx.link.fault_inject(Injection.DIAG_TX_FAIL, True, 1000, timeout=0.3)
    if ack is not None and ack.result == AckResult.DISABLED:
        res.skipped = "fault injection is compiled out of this firmware (ACK 4, build fw-release-nofi)"
        return
    if ack is not None and ack.result != AckResult.OK:
        res.check("FAULT_INJECT DIAG_TX_FAIL accepted", False, describe_ack(ack))
        return
    res.note("No ACK is expected for FAULT_INJECT DIAG_TX_FAIL: the ACK is itself dropped by the injection."
             if ack is None else "ACK received for FAULT_INJECT DIAG_TX_FAIL.")
    time.sleep(1.5)
    lost = ctx.link.mcu_frames_missing - missing0
    res.check("Gap in MCU TX sequence numbers", lost > 0, f"{lost} frames missing")
    seen = ctx.link.wait_for(
        lambda r: (isinstance(r.msg, FaultEvent) and r.msg.code == FaultCode.DIAGNOSTIC_OUTPUT_FAIL)
        or (isinstance(r.msg, Status) and fault_bit(r.msg.active_faults, FaultCode.DIAGNOSTIC_OUTPUT_FAIL)),
        3.0, mark)
    res.check("DIAGNOSTIC_OUTPUT_FAIL reported after injection ends", seen is not None,
              (f"{seen.frame.type_name}: {seen.msg.describe()[:100]}" if seen
               else "not seen in FAULT_EVENT or STATUS active mask"))
    tm = ctx.timing(ctx.link.mark())
    if base_tm and tm:
        d = tm.missed_deadlines - base_tm.missed_deadlines
        res.check("Acquisition timing unaffected (no missed deadlines)", d == 0, f"+{d}")
        res.check("Rate still ~50 Hz", 49.5 <= tm.measured_rate_chz / 100 <= 50.5,
                  f"{tm.measured_rate_chz / 100:.2f} Hz")


def hil11(ctx: Ctx, res: Result) -> None:
    res.stimulus = "physical sensor, long run"
    if not ctx.session(res) or not ctx.set_mode(res, Source.PHYSICAL):
        return
    first_info = ctx.info(None, timeout=11.0)
    restarts0 = ctx.link.mcu_seq_restarts
    mark = ctx.link.mark()
    end = time.monotonic() + ctx.long_run_s
    first_stacks = None
    min_stacks = None
    last_uptime = None
    uptime_backwards = 0
    pos = mark
    next_report = time.monotonic() + 60
    while time.monotonic() < end:
        time.sleep(min(5.0, max(0.0, end - time.monotonic())))
        new = ctx.link.received(pos)
        if new:
            pos = new[-1].index + 1
        for r in new:
            if isinstance(r.msg, Timing):
                s = r.msg.stack_hwm_words
                first_stacks = first_stacks or s
                min_stacks = s if min_stacks is None else tuple(map(min, min_stacks, s))
            elif isinstance(r.msg, Status):
                if last_uptime is not None and r.msg.uptime_ms < last_uptime:
                    uptime_backwards += 1
                last_uptime = r.msg.uptime_ms
        if time.monotonic() >= next_report:
            next_report += 60
            left = end - time.monotonic()
            ctx.log(f"  HIL-11: {left / 60:.0f} min left, uptime {last_uptime and last_uptime // 1000} s")
    rxs = ctx.link.received(mark)
    sets = [r.msg for r in rxs if isinstance(r.msg, FaultEvent) and r.msg.active]
    res.check("No resets (STATUS uptime never went back, MCU sequence never restarted)",
              uptime_backwards == 0 and ctx.link.mcu_seq_restarts == restarts0,
              f"uptime jumps back: {uptime_backwards}, sequence restarts: {ctx.link.mcu_seq_restarts - restarts0}")
    new_infos = [r.msg for r in rxs if isinstance(r.msg, Info)]
    if first_info and new_infos:
        res.check("INFO reset cause unchanged",
                  all(i.reset_cause == first_info.msg.reset_cause for i in new_infos),
                  enum_name(ResetCause, first_info.msg.reset_cause))
    res.check("No unexpected faults", not sets,
              "; ".join(e.describe() for e in sets[:5]) or "none")
    if first_stacks and min_stacks:
        drop = [a - b for a, b in zip(first_stacks, min_stacks)]
        res.check("Stack high-water marks stable (drop <= 4 words)", all(d <= 4 for d in drop),
                  f"first {first_stacks}, min {min_stacks}")
    else:
        res.check("Stack high-water marks stable", False, "no TIMING frames")


SCENARIOS = {
    "HIL-01": ("Start-up and nominal acquisition", hil01),
    "HIL-02": ("Missing sensor", hil02),
    "HIL-03": ("Commands and ACKs", hil03),
    "HIL-04": ("Corrupted frames", hil04),
    "HIL-05": ("Sensor communication failure", hil05),
    "HIL-06": ("Stale samples", hil06),
    "HIL-07": ("Queue saturation", hil07),
    "HIL-08": ("Acquisition hang and watchdog", hil08),
    "HIL-09": ("Invalid sensor readings", hil09),
    "HIL-10": ("Diagnostic output failure", hil10),
    "HIL-11": ("Long-duration run", hil11),
}


def normalise_id(text: str) -> str:
    t = text.strip().upper().replace("_", "-")
    if t.isdigit():
        t = f"HIL-{int(t):02d}"
    elif t.startswith("HIL") and not t.startswith("HIL-"):
        t = "HIL-" + t[3:]
    if t.startswith("HIL-") and t[4:].isdigit():
        t = f"HIL-{int(t[4:]):02d}"
    if t not in SCENARIOS:
        raise ValueError(f"unknown scenario {text!r}; choose from {', '.join(SCENARIOS)}")
    return t


def run(ctx: Ctx, ids: list) -> list:
    results = []
    for sid in ids:
        title, fn = SCENARIOS[sid]
        ctx.log(f"\n=== {sid}: {title} ===")
        res = Result(sid, title)
        t = time.monotonic()
        try:
            fn(ctx, res)
        except KeyboardInterrupt:
            res.check("Completed", None, "interrupted by user")
            results.append(res)
            raise
        except Exception as exc:  # report and continue with the next scenario
            res.check("Completed without error", False, f"{type(exc).__name__}: {exc}")
        res.duration_s = time.monotonic() - t
        ctx.log(f"--- {sid}: {res.verdict}" + (f" ({res.skipped})" if res.skipped else ""))
        for c in res.checks:
            mark = {True: "ok  ", False: "FAIL", None: "??  "}[c.passed]
            ctx.log(f"    [{mark}] {c.name}" + (f": {c.detail}" if c.detail else ""))
        for n in res.notes:
            ctx.log(f"    note: {n}")
        results.append(res)
    return results
