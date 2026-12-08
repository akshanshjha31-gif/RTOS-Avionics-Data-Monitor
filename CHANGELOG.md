# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
semantic versioning.

## [Unreleased]

### Added
- `tools/simulator` (avsim): PC tool for the ICD-001 link. Monitor and
  decode, commands, 50 Hz simulated sensor stream, automated HIL-01..11
  scenarios with Markdown report and CSV frame log, and a virtual MCU for
  use without hardware. Not yet run against the board.

## [0.1.0] - 2026-12-08

Initial firmware baseline. Host-verified only; not yet run on hardware.

### Added
- STM32F103C8T6 firmware on FreeRTOS V11.2.0 with static allocation:
  health (50 ms), acquisition (50 Hz), comm RX, processing and diagnostics
  tasks.
- MPU-6050 driver with WHO_AM_I check, configuration read-back and bounded
  bus access; I2C bus recovery.
- UART protocol v1 (ICD-001): framing, CRC-16/CCITT-FALSE, sequence
  checking, ACK codes, interrupt-driven RX/TX.
- Measurement validation, gyro-bias calibration, low-pass filtering and
  complementary-filter roll/pitch.
- Fault manager with 8 faults, recovery criteria, history and event log;
  independent watchdog; crash record across reset; HSI clock fallback.
- Timing instrumentation (DWT): period, execution time, scheduling delay,
  missed deadlines, queue and stack high-water marks.
- Fault injection (5 ids), removable at compile time.
- 93 host unit tests (Unity) with ASan/UBSan; cppcheck script.
- CMake presets, VS Code tasks/launch configurations, environment check
  script.
- Requirements, traceability matrix, design document, ICD, verification
  plan, test report and defect log.
