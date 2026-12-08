# Verification Plan

| Item | Value |
|---|---|
| Document | SVP-001, revision A, firmware v0.1.0 |

## 1. Levels

| Level | Where | What it can verify | What it cannot verify |
|---|---|---|---|
| Unit (UT) | PC, native gcc, ASan + UBSan | Parsing, CRC, conversions, filters, fault state machines, timeout logic, driver logic against a mock bus | Real timing, interrupts, I2C/UART electrical behaviour, RTOS scheduling |
| Build analysis | PC | Compiles with zero warnings (`-Werror`), memory fits, no heap, vector table, cppcheck clean | Run-time behaviour |
| HIL | Blue Pill + MPU-6050 + USB-TTL + ST-Link, driven by the Python simulator | End-to-end behaviour on the real MCU and sensor | Certification-grade evidence |

Host tests are **never** used as evidence of on-target behaviour.

## 2. Unit tests

Run with `cmake --preset host-tests`, `cmake --build --preset host-tests`, `ctest --preset host-tests`. There are 11 suites and 93 cases. IDs (UT-xxx-nnn) appear as comments above each test function, and requirements trace to them in `requirements_traceability.csv`.

## 3. Hardware-in-the-loop scenarios (to be run once the Python simulator exists)

All scenarios start from a power cycle, with the simulator logging every received frame to CSV. Simulated faults (bad frames sent by the PC) and injected faults (FAULT_INJECT) must be labelled as such in the report. Neither is a physical hardware failure.

| ID | Scenario | Stimulus | Expected result |
|---|---|---|---|
| HIL-01 | Start-up and nominal acquisition, 60 s | PHYSICAL mode, unit still | INFO: WHO_AM_I 0x68, clock HSE. No active faults after 0.5 s grace. TIMING: rate ≈ 50 Hz, period min/max recorded. SENSOR_DATA: \|a\| ≈ 1 g, roll/pitch ≈ static tilt |
| HIL-02 | Missing sensor | Power up with GY-521 disconnected | SENS_INIT_FAIL and SAMPLE_STALE raised. Reconnect: both clear after recovery (re-init ≤ 1 s + 500 ms) |
| HIL-03 | Commands and ACKs | PING, SET_MODE 1, unknown type, wrong length, bad mode | ACK 0, 0, 1, 2, 3 respectively |
| HIL-04 | Corrupted frames | 100 frames with a flipped CRC bit, 10 with LEN = 200, 10 truncated | `uart_crc_errors` +100, `uart_frame_errors` +20. UART_PACKET_INVALID set, then cleared 1 s after the last bad frame |
| HIL-05 | Sensor communication failure | FAULT_INJECT id 1 for 2000 ms | I2C_READ_FAIL after 3 failed reads, SENS_INIT_FAIL after re-init fails. Both clear after injection ends + re-init + 500 ms |
| HIL-06 | Stale samples | SIMULATED mode at 50 Hz, then stop sending for 1 s | SAMPLE_STALE raised within about 100–150 ms. Clears 500 ms after resuming. Latency in TIMING |
| HIL-07 | Queue saturation | FAULT_INJECT id 5 for 500 ms in PHYSICAL mode | QUEUE_OVERFLOW raised, `queue_overflows` increases, queue HWM = 8. Clears 1 s after the stall ends. No missed acquisition deadlines |
| HIL-08 | Acquisition hang and watchdog | FAULT_INJECT id 2, indefinite | ACQ_HEARTBEAT_FAIL (CRITICAL) about 200 ms after the stall, LED solid. Reset about 1.3–1.7 s after the stall. INFO after reboot: reset cause 4 (IWDG) |
| HIL-09 | Invalid sensor readings | SIM frames with accel 5 g (out of range), and FAULT_INJECT id 4 | DATA_INVALID after 3 samples. SENSOR_DATA flag MEAS_INVALID. UART_PACKET_INVALID **not** raised |
| HIL-10 | Diagnostic output failure | FAULT_INJECT id 3 for 1000 ms | Frame gap visible in MCU TX sequence. DIAGNOSTIC_OUTPUT_FAIL reported after injection ends. Acquisition timing unaffected |
| HIL-11 | Long-duration run | 8 h PHYSICAL mode | No resets (INFO reset cause unchanged). No unexpected faults. Stack HWMs stable |

## 4. Pass/fail recording

Each HIL run records: firmware git hash, build preset, board ID, test date, simulator version and seed, raw CSV log, and the observed values against the expected ones. Results go into `test_report.md`. Measured timing values are copied **only** from TIMING messages or from instrument readings.
