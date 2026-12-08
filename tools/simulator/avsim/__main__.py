"""Command-line interface.  Run  python -m avsim --help  from tools/simulator."""
from __future__ import annotations

import argparse
import datetime
import os
import sys
import time
from pathlib import Path

from . import __version__
from .hil import SCENARIOS, ConsoleOperator, Ctx, VirtualOperator, normalise_id, run
from .link import CsvLog, Link, Rx, open_serial
from .protocol import (
    BAUD, AckResult, Info, Injection, MsgType, SensorData, Source, enum_name,
)
from .report import write_report
from .sensor_model import SensorModel
from .streamer import SimStreamer

REPO_DIR = Path(__file__).resolve().parents[3]
VIRTUAL = "virtual"


# ------------------------------------------------------------------ output
class Printer:
    """Prints received frames. SENSOR_DATA can be thinned with --sensor-every."""

    def __init__(self, sensor_every: int = 1, show=None, hide_sensor: bool = False):
        self.t0 = time.monotonic()
        self.sensor_every = max(1, sensor_every)
        self.show = show
        self.hide_sensor = hide_sensor
        self._n_sensor = 0
        self._gaps_seen = 0

    def __call__(self, rx: Rx, link: Link = None) -> None:
        ts = f"[{rx.t - self.t0:9.3f}]"
        if rx.error is not None:
            print(f"{ts} RX error: {rx.error.value}")
            return
        f = rx.frame
        if link is not None and len(link.mcu_seq_gaps) > self._gaps_seen:
            for _, last, new, missing in link.mcu_seq_gaps[self._gaps_seen:]:
                print(f"{ts} !! MCU sequence gap {last} -> {new}: {missing} frame(s) lost")
            self._gaps_seen = len(link.mcu_seq_gaps)
        if self.show and f.type not in self.show:
            return
        if isinstance(rx.msg, SensorData):
            if self.hide_sensor:
                return
            self._n_sensor += 1
            if (self._n_sensor - 1) % self.sensor_every:
                return
        body = rx.msg.describe() if rx.msg else f"undecodable payload ({len(f.payload)} bytes): {f.payload.hex(' ')}"
        print(f"{ts} {f.type_name:<14} seq={f.seq:<5} {body}")


def print_ack(what: str, ack) -> int:
    if ack is None:
        print(f"{what}: no ACK within timeout (is the board connected and running?)")
        return 2
    print(f"{what}: ACK {ack.result} {enum_name(AckResult, ack.result)}")
    return 0 if ack.result == AckResult.OK else 1


# ------------------------------------------------------------------ setup
def open_link(args, log_path=None):
    vm = None
    if args.port.lower() == VIRTUAL:
        from .virtual_mcu import VirtualMcu
        vm = VirtualMcu(seed=args.seed, fault_injection=not args.virtual_nofi)
        transport = vm.transport()
        print("Connected to the VIRTUAL MCU (a Python model, not the firmware).")
    else:
        transport = open_serial(args.port, args.baud)
        print(f"Opened {args.port} at {args.baud} baud.")
    log = CsvLog(log_path) if log_path else None
    if log:
        print(f"Logging every frame to {log_path}")
    return Link(transport, log), vm   # caller subscribes, then start()s


def parse_injection(text: str) -> int:
    t = text.strip().upper().replace("-", "_")
    if t.isdigit():
        return int(t)
    try:
        return Injection[t]
    except KeyError:
        raise argparse.ArgumentTypeError(
            f"unknown injection {text!r}; use an id or one of {', '.join(i.name for i in Injection)}")


# --------------------------------------------------------------- commands
def cmd_ports(args) -> int:
    try:
        from serial.tools import list_ports
    except ImportError:
        print("pyserial is not installed: pip install -r requirements.txt")
        return 2
    ports = list(list_ports.comports())
    if not ports:
        print("No serial ports found. Plug in the USB-TTL adapter.")
    for p in ports:
        print(f"{p.device:<10} {p.description}  [{p.hwid}]")
    print(f"{VIRTUAL:<10} built-in virtual MCU (no hardware needed)")
    return 0


def cmd_monitor(args) -> int:
    link, _ = open_link(args, args.log)
    show = {MsgType[s.upper()] for s in args.only} if args.only else None
    printer = Printer(args.sensor_every, show, args.no_sensor)
    link.subscribe(lambda rx: printer(rx, link))
    link.start()
    try:
        ack = link.ping()
        print_ack("PING", ack)
        end = time.monotonic() + args.duration if args.duration else None
        while end is None or time.monotonic() < end:
            time.sleep(0.2)
    except KeyboardInterrupt:
        pass
    finally:
        print(f"\nReceived {link.rx_frames} frames, {sum(link.rx_errors.values())} receive errors, "
              f"{link.mcu_frames_missing} MCU frames missing.")
        link.close()
    return 0


def _one_command(args, fn) -> int:
    link, _ = open_link(args, args.log)
    link.start()
    try:
        link.ping()
        return fn(link)
    finally:
        link.close()


def cmd_ping(args) -> int:
    def go(link):
        t = time.monotonic()
        ack = link.ping()
        rc = print_ack("PING", ack)
        if ack:
            print(f"round trip {1000 * (time.monotonic() - t):.1f} ms")
            info = link.latest.get(MsgType.INFO)
            if info:
                print(f"INFO: {info.describe()}")
        return rc
    return _one_command(args, go)


def cmd_mode(args) -> int:
    src = Source.SIMULATED if args.source.startswith("sim") else Source.PHYSICAL
    return _one_command(args, lambda link: print_ack(f"SET_MODE {src.name}", link.set_mode(src)))


def cmd_inject(args) -> int:
    inj = args.injection
    on = not args.off
    what = f"FAULT_INJECT {enum_name(Injection, inj)} {'on' if on else 'off'}" + \
           (f" for {args.duration} ms" if on and args.duration else (" until disabled" if on else ""))
    def go(link):
        ack = link.fault_inject(inj, on, args.duration)
        if ack is None and on and inj == Injection.DIAG_TX_FAIL:
            print(f"{what}: no ACK, as expected: this injection drops every outgoing frame, its own ACK included.")
            return 0
        return print_ack(what, ack)
    return _one_command(args, go)


def cmd_clear(args) -> int:
    return _one_command(args, lambda link: print_ack("CLEAR_HISTORY", link.clear_history()))


def cmd_sim(args) -> int:
    link, _ = open_link(args, args.log)
    printer = Printer(args.sensor_every)
    link.subscribe(lambda rx: printer(rx, link))
    link.start()
    override = {}
    for axis, v in zip("xyz", (args.accel_x_mg, args.accel_y_mg, args.accel_z_mg)):
        if v is not None:
            override["xyz".index(axis)] = v
    model = SensorModel(roll_deg=args.roll, pitch_deg=args.pitch, wobble_deg=args.wobble,
                        wobble_hz=args.wobble_hz, temp_c=args.temp, seed=args.seed,
                        accel_override_mg=override,
                        accel_noise_mg=0 if args.no_noise else 4.0,
                        gyro_noise_dps=0 if args.no_noise else 0.05,
                        temp_noise_c=0 if args.no_noise else 0.02)
    streamer = SimStreamer(link, model, args.rate)
    try:
        if print_ack("PING", link.ping()) == 2:
            return 2
        if print_ack("SET_MODE SIMULATED", link.set_mode(Source.SIMULATED)):
            return 1
        print(f"Streaming SIM_SENSOR at {args.rate:g} Hz: roll {args.roll:+g} deg, pitch {args.pitch:+g} deg"
              + (f", wobble +-{args.wobble:g} deg at {args.wobble_hz:g} Hz" if args.wobble else "")
              + (f", accel override {override} mg" if override else "")
              + ". Ctrl+C to stop.")
        streamer.start()
        end = time.monotonic() + args.duration if args.duration else None
        while end is None or time.monotonic() < end:
            time.sleep(0.2)
    except KeyboardInterrupt:
        pass
    finally:
        streamer.stop()
        print(f"\nSent {streamer.sent} SIM_SENSOR frames.")
        if not args.stay_simulated:
            print_ack("SET_MODE PHYSICAL", link.set_mode(Source.PHYSICAL))
        link.close()
    return 0


def cmd_hil(args) -> int:
    if any(s.lower() == "all" for s in args.scenarios):
        ids = [s for s in SCENARIOS if s != "HIL-11"]
    else:
        try:
            ids = [normalise_id(s) for s in args.scenarios]
        except ValueError as exc:
            print(exc)
            return 2
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    out_dir = Path(args.out) / f"{stamp}{'-virtual' if args.port.lower() == VIRTUAL else ''}"
    out_dir.mkdir(parents=True, exist_ok=True)
    csv_path = str(out_dir / "frames.csv")
    report_path = str(out_dir / "report.md")

    print(f"Scenarios: {', '.join(ids)}")
    if "HIL-08" in ids:
        print("Note: HIL-08 stalls the acquisition task on purpose; the board will reset by watchdog.")
    if "HIL-11" in ids:
        print(f"Note: HIL-11 runs for {args.long_run_s / 3600:.2f} h.")
    link, vm = open_link(args, csv_path)
    link.start()
    if link.ping() is None and vm is None:
        print("Warning: no ACK to the first PING. Check the port, wiring and that the board is running.")
    operator = VirtualOperator(vm) if vm else ConsoleOperator()
    ctx = Ctx(link, operator, seed=args.seed, long_run_s=args.long_run_s, nominal_s=args.nominal_s)
    results = []
    try:
        results = run(ctx, ids)
    except KeyboardInterrupt:
        print("\nInterrupted; writing the report for the scenarios run so far.")
    finally:
        info = link.latest.get(MsgType.INFO)
        link.close()
        write_report(report_path, results, port=args.port, virtual=vm is not None, seed=args.seed,
                     info=info, board_id=args.board_id, preset=args.preset, csv_path=csv_path,
                     repo_dir=str(REPO_DIR))
    print("\nSummary:")
    for r in results:
        print(f"  {r.id:<7} {r.verdict:<10} {r.title}")
    print(f"\nReport:    {report_path}\nFrame log: {csv_path}")
    if vm is not None:
        print("(Virtual MCU run: not evidence about the firmware.)")
    return 1 if any(r.verdict == "FAIL" for r in results) else 0


# ------------------------------------------------------------------ parser
def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="python -m avsim",
        description="PC simulator and HIL test tool for the RTOS avionics data monitor (ICD-001 rev A).")
    p.add_argument("--version", action="version", version=f"avsim {__version__}")
    p.add_argument("-p", "--port", default=os.environ.get("AVSIM_PORT"),
                   help="serial port (e.g. COM5) or 'virtual'. Default: $AVSIM_PORT")
    p.add_argument("-b", "--baud", type=int, default=BAUD, help=f"baud rate (default {BAUD})")
    p.add_argument("--log", metavar="CSV", help="log every frame sent and received to this CSV file")
    p.add_argument("--seed", type=int, help="random seed for simulated sensor noise (repeatable runs)")
    p.add_argument("--virtual-nofi", action="store_true",
                   help="virtual MCU behaves like a build with fault injection compiled out")
    sub = p.add_subparsers(dest="command", required=True, metavar="COMMAND")

    sub.add_parser("ports", help="list serial ports").set_defaults(fn=cmd_ports, needs_port=False)

    m = sub.add_parser("monitor", help="decode and print everything the board sends")
    m.add_argument("-d", "--duration", type=float, help="stop after this many seconds")
    m.add_argument("--sensor-every", type=int, default=1, metavar="N", help="print every Nth SENSOR_DATA")
    m.add_argument("--no-sensor", action="store_true", help="hide SENSOR_DATA")
    m.add_argument("--only", nargs="+", metavar="TYPE",
                   choices=[t.name.lower() for t in MsgType if t >= 0x80],
                   help="show only these message types (e.g. status fault_event)")
    m.set_defaults(fn=cmd_monitor)

    sub.add_parser("ping", help="check the link (PING -> ACK)").set_defaults(fn=cmd_ping)

    md = sub.add_parser("mode", help="select the data source")
    md.add_argument("source", choices=["physical", "simulated", "sim"])
    md.set_defaults(fn=cmd_mode)

    inj = sub.add_parser("inject", help="start or stop a fault injection (test builds only)")
    inj.add_argument("injection", type=parse_injection,
                     help="id 1-5 or name: " + ", ".join(i.name.lower() for i in Injection))
    inj.add_argument("-t", "--duration", type=int, default=0, metavar="MS",
                     help="duration in ms (0 = until disabled, the default)")
    inj.add_argument("--off", action="store_true", help="stop the injection")
    inj.set_defaults(fn=cmd_inject)

    sub.add_parser("clear", help="clear fault history (inactive faults only)").set_defaults(fn=cmd_clear)

    s = sub.add_parser("sim", help="switch to SIMULATED mode and stream simulated sensor data")
    s.add_argument("--roll", type=float, default=0.0, help="roll angle, deg")
    s.add_argument("--pitch", type=float, default=0.0, help="pitch angle, deg")
    s.add_argument("--wobble", type=float, default=0.0, help="sinusoidal roll amplitude, deg")
    s.add_argument("--wobble-hz", type=float, default=0.2, help="wobble frequency, Hz")
    s.add_argument("--temp", type=float, default=25.0, help="temperature, deg C")
    s.add_argument("--rate", type=float, default=50.0, help="frames per second (default 50)")
    s.add_argument("--accel-x-mg", type=int, help="force accel X to this value (milli-g), e.g. 5000")
    s.add_argument("--accel-y-mg", type=int, help="force accel Y (milli-g)")
    s.add_argument("--accel-z-mg", type=int, help="force accel Z (milli-g)")
    s.add_argument("--no-noise", action="store_true", help="send exact values without noise")
    s.add_argument("-d", "--duration", type=float, help="stop after this many seconds")
    s.add_argument("--sensor-every", type=int, default=1, metavar="N", help="print every Nth SENSOR_DATA")
    s.add_argument("--stay-simulated", action="store_true", help="do not switch back to PHYSICAL on exit")
    s.set_defaults(fn=cmd_sim)

    h = sub.add_parser("hil", help="run hardware-in-the-loop scenarios and write a report")
    h.add_argument("scenarios", nargs="+",
                   help="IDs such as HIL-03 or 3, or 'all' (HIL-01..10; HIL-11 must be named)")
    h.add_argument("--out", default=str(REPO_DIR / "hil_logs"), help="output folder (default <repo>/hil_logs)")
    h.add_argument("--board-id", default="", help="board identifier for the report")
    h.add_argument("--preset", default="", help="firmware build preset or PlatformIO env, for the report")
    h.add_argument("--nominal-s", type=float, default=60.0, help="HIL-01 duration, s (default 60)")
    h.add_argument("--long-run-s", type=float, default=8 * 3600, help="HIL-11 duration, s (default 8 h)")
    h.set_defaults(fn=cmd_hil)
    return p


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)
    if getattr(args, "needs_port", True) and not args.port:
        print("No port given. Use --port COM5 (see 'python -m avsim ports') or --port virtual.")
        return 2
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
