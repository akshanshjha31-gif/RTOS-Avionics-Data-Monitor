# avsim: PC simulator and HIL test tool

`avsim` is the PC end of the UART link described in [`docs/interface_control_document.md`](../../docs/interface_control_document.md) (ICD-001 rev A). It can:

* decode and display everything the board sends: sensor data, status, timing, fault events and INFO
* send commands: PING, SET_MODE, FAULT_INJECT and CLEAR_HISTORY
* stream simulated sensor data at 50 Hz, for a chosen roll/pitch with optional motion and noise
* run the hardware-in-the-loop scenarios HIL-01 to HIL-11 from the [verification plan](../../docs/verification/verification_plan.md), and write a report plus a CSV log of every frame

It is a command-line tool and has no GUI.

## Setup (Windows, once)

```powershell
cd tools\simulator
python -m venv .venv
.venv\Scripts\python -m pip install -r requirements.txt
```

Python 3.9 or newer is required. The only dependency is pyserial, which is needed for a real serial port. In the examples below, `python` means `.venv\Scripts\python`.

## Wiring

USB-TTL adapter at **3.3 V**: adapter RX → PA9 (MCU TX), adapter TX → PA10 (MCU RX), GND → GND. The link runs at 115200 8N1.

Find the port with `python -m avsim ports`. Close the PlatformIO serial monitor first, because only one program can have the port open at a time.

## Try it without hardware

`--port virtual` connects to a built-in Python model of the board:

```powershell
python -m avsim --port virtual monitor -d 5
python -m avsim --port virtual sim --roll 15 --pitch -10 -d 5
python -m avsim --port virtual hil all --nominal-s 10
```

> The virtual MCU is **not the firmware**. It models the behaviour the ICD describes, so that the tool can be tried and tested. Results obtained against it are not evidence about the firmware. Its reports are marked VIRTUAL, and they must not go into `test_report.md`.

## Commands

Put the port before the command: `python -m avsim --port COM5 <command>`. Alternatively, set it once with `$env:AVSIM_PORT = "COM5"`.

| Command | What it does |
|---|---|
| `ports` | List serial ports |
| `monitor [-d S] [--sensor-every N] [--no-sensor] [--only status fault_event ...]` | Decode and print everything the board sends |
| `ping` | Check the link and print the round-trip time and INFO |
| `mode physical\|simulated` | Select the data source |
| `sim --roll R --pitch P [--wobble A] [--accel-x-mg 5000] [--no-noise] [-d S]` | Switch to SIMULATED mode and stream SIM_SENSOR frames. Switches back to PHYSICAL on exit |
| `inject i2c_fail\|acq_stall\|diag_tx_fail\|sensor_corrupt\|proc_stall [-t MS] [--off]` | Fault injection (test builds only). Without `-t` the injection stays on until it is turned off |
| `clear` | Clear the fault history (inactive faults only) |
| `hil 3 4 5 ...` or `hil all` | Run HIL scenarios. `all` runs HIL-01 to HIL-10. HIL-11 (8 h) must be named |

Global options:
* `--log file.csv` records every frame sent and received.
* `--seed N` makes the simulated noise repeatable.

## HIL runs

```powershell
python -m avsim --port COM5 --seed 1 hil all --board-id BP-01 --preset fw-debug
```

Each run creates `hil_logs/<date-time>/` at the repository root (ignored by git), containing:
* `report.md`: the verdict and the observed values for each check, plus the firmware git hash, simulator version, seed and INFO, as verification plan §4 requires.
* `frames.csv`: every frame sent and received, raw and decoded.

What the scenarios need:
* **Operator prompts.** HIL-01 and HIL-02 ask you to power-cycle the board or unplug the sensor. HIL-08 asks what the LED did. Press Enter when each step is done.
* **HIL-08 resets the board on purpose,** through the watchdog. Its verdict stays INCOMPLETE until you answer the LED question.
* **Fault injection.** HIL-05, -07, -08, -09 (part B) and -10 need a build with fault injection, i.e. not `fw-release-nofi`. On a build without it, they report SKIPPED.

Verdicts:
* PASS: every check passed.
* FAIL: at least one check failed.
* INCOMPLETE: a check needs a person to judge it.
* SKIPPED: the scenario does not apply to this build.

Timing checks measure on the PC, so they include USB-serial latency (typically 1–16 ms). Their tolerances allow for this. The authoritative on-target values are in the TIMING frames, and the report copies them.

### Known firmware behaviour: no ACK for DIAG_TX_FAIL

The firmware turns DIAG_TX_FAIL on before it queues the ACK. The diagnostics task then discards that ACK along with every other frame. A missing ACK for `inject diag_tx_fail` is therefore expected, and the tool says so. HIL-10 instead confirms the injection from the gap in the MCU's TX sequence numbers. This contradicts ICD §4.1, which says every FAULT_INJECT is acknowledged.

## Tests

```powershell
python -m unittest discover -s tests -v
```

* `test_protocol.py` checks the CRC, the frame layout and every payload offset against the ICD, plus the parser and sequence rules. These tests take under a second.
* `test_virtual_hil.py` runs every scenario end to end against the virtual MCU. These tests take about one minute.

## Layout

| File | Content |
|---|---|
| `avsim/protocol.py` | CRC, framing, receive state machine, all message layouts. The counterpart of `firmware/Protocol/` |
| `avsim/link.py` | Serial link: receive thread, sequence numbers, ACK matching, MCU sequence-gap detection, CSV log |
| `avsim/sensor_model.py` | Simulated IMU (attitude → accel/gyro, seeded noise) |
| `avsim/streamer.py` | 50 Hz SIM_SENSOR sender |
| `avsim/hil.py` | HIL-01 to HIL-11 |
| `avsim/report.py` | Markdown report |
| `avsim/virtual_mcu.py` | Behavioural model of the board, for use without hardware |
| `avsim/__main__.py` | Command line |

If the ICD changes, update `protocol.py` and the firmware together.
