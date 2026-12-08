# RTOS-Based Avionics Data Acquisition and Monitoring Unit

An educational, avionics-style sensor acquisition and health-monitoring prototype. It runs on an **STM32F103C8T6 (Blue Pill)** with **FreeRTOS**, reads an **MPU-6050** IMU over I2C, and talks to a PC over a framed, CRC-protected UART protocol.

## Current status (v0.1.0)

| Area | Status |
|---|---|
| Firmware | Complete. Cross-compiles with 0 warnings under `-Werror` (Debug and Release) |
| Host unit tests | 93 cases in 11 suites. All pass under AddressSanitizer and UBSan |
| Static analysis | cppcheck clean |
| **On-target verification** | **Not done yet.** Nothing in this repository has run on hardware so far |
| Python PC simulator | Written (`tools/simulator`). Tested against the protocol spec and a virtual MCU, not yet against the board |

See `docs/verification/test_report.md` for exactly what has been verified and how.

## Features

* **50 Hz periodic acquisition** (`xTaskDelayUntil`) with timestamps, sequence numbers and measured period, jitter and execution time.
* **MPU-6050 driver.** Checks WHO_AM_I, verifies every configuration register by read-back, bounds every bus access with a timeout, and recovers a stuck I2C bus.
* **UART protocol.** Sync, version, type, sequence, length, payload and CRC-16. A byte-wise state machine checks the length *before* it is used, and rejects duplicate and replayed frames.
* **Validation** (range, NaN, saturation, stuck output) kept separate from communication validity.
* **Processing.** Gyro-bias calibration, low-pass filters, and a complementary-filter roll/pitch estimate, with documented limitations.
* **Health monitor and fault manager.** 8 faults, each with a detection condition, severity, counter, active/history state, recovery action and recovery criterion.
* **Watchdog, crash capture and fault injection.** The IWDG resets the board on a hang. Hard faults, stack overflows and asserts are recorded in `.noinit` RAM and reported after the reset. PC-triggered fault injection exercises the real fault paths and can be compiled out.
* **Static memory only.** No heap. Every RTOS object is allocated at link time.

## Hardware and wiring

| Blue Pill | Connects to | Notes |
|---|---|---|
| PB6 (I2C1 SCL) | GY-521 SCL | GY-521 has on-board pull-ups |
| PB7 (I2C1 SDA) | GY-521 SDA | |
| 3.3 V / GND | GY-521 VCC / GND | AD0 low or floating gives address 0x68 |
| PA9 (USART1 TX) | USB-TTL **RX** | 3.3 V adapter recommended |
| PA10 (USART1 RX) | USB-TTL **TX** | PA10 is 5 V tolerant |
| GND | USB-TTL GND | **Common ground is required** |
| SWDIO / SWCLK / GND / 3.3 V | ST-Link | 4-pin SWD header |
| PC13 | on-board LED | 1 Hz blink = NORMAL, 5 Hz = DEGRADED, solid = FAULT |

Power the board from **one** source only: the ST-Link's 3.3 V *or* USB, not both.

## Repository layout

```
firmware/
  Core/           main, clock, HAL time base (TIM4), crash record, linker script
  Core/Config/    FreeRTOSConfig.h, stm32f1xx_hal_conf.h
  Drivers/        BSP (I2C, UART, LED, IWDG, DWT) + MPU-6050 driver
  Application/    app_config.h (all thresholds), tasks, conversion, validation, processing
  Protocol/       CRC, framing, message codec, sequence tracking, RX task
  Monitoring/     fault manager, health evaluation, counters, fault injection, health task
  Diagnostics/    diagnostic output task
tests/unit/       Unity host tests + mock I2C bus
third_party/      FreeRTOS, ST HAL, CMSIS, Unity (pinned, unmodified, see its README)
cmake/            arm-none-eabi toolchain file
docs/             requirements, design, ICD, verification plan, test report, defect log
tools/            environment check, static analysis scripts
.vscode/          tasks, launch (Cortex-Debug), settings, recommended extensions
```

## Prerequisites (Windows)

| Tool | Used for | Check with |
|---|---|---|
| Arm GNU Toolchain (arm-none-eabi), or STM32CubeCLT which bundles it | Firmware compiler | `arm-none-eabi-gcc --version` |
| CMake ≥ 3.22 | Build system | `cmake --version` |
| Ninja | Build generator used by the presets | `ninja --version` |
| OpenOCD (xPack build recommended) **or** STM32CubeCLT | Flash and debug | `openocd --version` / `STM32_Programmer_CLI --version` |
| ST-Link USB driver | Probe access | ST-Link visible in Device Manager |
| MSYS2 UCRT64 gcc | Host unit tests (native compiler) | `gcc --version` |
| cppcheck (optional) | Static analysis | `cppcheck --version` |
| VS Code + C/C++, CMake Tools, Cortex-Debug | Editing, building, debugging | recommended in `.vscode/extensions.json` |

Run `tools/check_env.ps1` to list what is installed and where. No path is hard-coded in this repository. Tools must be on `PATH`, or the compiler directory can be given with the `ARM_TOOLCHAIN_DIR` environment variable or CMake variable.

## 1. Build the firmware

```powershell
cmake --preset fw-debug
cmake --build --preset fw-debug
```

Output goes to `build/fw-debug/firmware/`: `firmware.elf`, `.hex`, `.bin` and `.map`. The build prints flash and RAM usage. In VS Code use **Terminal → Run Build Task** (Ctrl+Shift+B).

Other presets:
* `fw-release`: `-O2`
* `fw-release-nofi`: fault injection compiled out

## 2. Flash the MCU

```powershell
# OpenOCD
openocd -f interface/stlink.cfg -f target/stm32f1x.cfg -c "program build/fw-debug/firmware/firmware.elf verify reset exit"

# or STM32CubeCLT / STM32CubeProgrammer
STM32_Programmer_CLI -c port=SWD -w build/fw-debug/firmware/firmware.elf -v -rst
```

If OpenOCD reports `UNEXPECTED idcode 0x2ba01477`, the board has a clone MCU (CKS32/CS32). Add `-c "set CPUTAPID 0x2ba01477"` before the target config, or use the VS Code task "Flash firmware (OpenOCD, clone MCU)".

## 3. Debug with ST-Link (VS Code)

Pick a configuration in **Run and Debug** and press F5:
* **Debug: OpenOCD + ST-Link**: build, flash, stop at `main`, with the FreeRTOS thread view.
* **… (clone MCU)**: the same, with the clone TAP id.
* **Attach**: connect to a running board without a reset.
* **ST-LINK_gdbserver**: uses the STM32CubeCLT gdb server.

For the peripheral register view, set `svdFile` in `launch.json` to `STM32F103.svd` from your STM32CubeCLT install.

**Useful things to inspect:**
* `g_sys`: every counter, heartbeat and timing value, live.
* `s_fm` in `task_health.c`: fault states, counters and the event log (`s_fm.log`).
* `crash_record_previous()` result / `s_previous`: why the last reset happened.
* Breakpoints in the `FM_EVT_SET` branch of `task_health()`: catch the moment a fault is raised.
* On a hard fault with the debugger attached, the firmware stops at a `BKPT` with the stacked PC in `s_store.info.info`. Check `SCB->CFSR` and `SCB->HFSR` in the register view.
* Watchdog: the IWDG is frozen while the core is halted, so breakpoints do not cause resets.

## 4. Run the host unit tests

```powershell
cmake --preset host-tests
cmake --build --preset host-tests
ctest --preset host-tests
```

Or use VS Code **Run Test Task**. On Windows, ASan/UBSan are not available with MinGW and are switched off automatically. On Linux they are on.

## 5. Static analysis

```powershell
powershell -ExecutionPolicy Bypass -File tools/run_static_analysis.ps1
```

## 6. Python simulator

`tools/simulator` holds the PC tool. It decodes the binary frames the board sends on USART1 (115200 8N1), sends commands and simulated sensor data, and runs the HIL scenarios. A plain terminal shows those frames as unreadable binary.

```powershell
cd tools\simulator
python -m venv .venv
.venv\Scripts\python -m pip install -r requirements.txt
.venv\Scripts\python -m avsim ports
.venv\Scripts\python -m avsim --port COM5 monitor
.venv\Scripts\python -m avsim --port COM5 hil all
```

`--port virtual` runs the tool against a built-in model of the board, without hardware. See `tools/simulator/README.md`.

## Configuration

Every rate, threshold, timeout, stack size and priority is in `firmware/Application/app_config.h`. Build options:

| CMake option | Default | Effect |
|---|---|---|
| `FW_FAULT_INJECTION` | ON | Compile in FAULT_INJECT handling |
| `FW_IWDG` | ON | Enable the independent watchdog |
| `WARNINGS_AS_ERRORS` | ON | `-Werror` on project code |

## Documentation

| Document | Content |
|---|---|
| `docs/requirements/requirements.md` | SYS/SW requirements with rationale, method, pass criteria |
| `docs/requirements/requirements_traceability.csv` | Requirement → source module → test → status |
| `docs/architecture/software_design.md` | Architecture, RTOS resources and rationale, fault table, limitations |
| `docs/interface_control_document.md` | Byte-level UART protocol |
| `docs/verification/verification_plan.md` | Unit and HIL test levels and scenarios |
| `docs/verification/test_report.md` | Actual results, with the environment they came from |
| `docs/verification/defect_log.md` | Defects found and how they were resolved |

## Suggested Git workflow

```powershell
git init
git add .
git commit -m "Firmware baseline v0.1.0: drivers, RTOS tasks, protocol, monitoring, unit tests"
git tag -a v0.1.0 -m "Initial firmware baseline (host-verified, HIL pending)"
```

Commit after each verified step (for example "HIL-01 passed: nominal acquisition measured at 49.98 Hz") and tag releases. Record measured results in `docs/verification/test_report.md` in the same commit.

## Known limitations

See `docs/architecture/software_design.md` §8. The most important:
* No on-target verification yet.
* Roll/pitch only. There is no heading, and this is not an inertial navigation system.
* Polling I2C costs CPU time in the acquisition task.
* Clone MCUs may behave differently.
