# Test Report

| Item | Value |
|---|---|
| Document | STR-001, revision A |
| Firmware | v0.1.0 (initial baseline) |
| Date | 2026-12-08 |

## 1. Summary

| Level | Status |
|---|---|
| Firmware cross-build (Debug, Release, Release without fault injection) | **Pass**: 0 warnings with `-Werror` |
| Static analysis (cppcheck) | **Pass**: 0 findings (1 inline suppression, justified in the code) |
| Host unit tests | **Pass**: 11 suites, 93 cases, 0 failures, under ASan + UBSan |
| Test sensitivity check (mutation) | **Pass**: 5 of 5 seeded defects detected |
| Hardware-in-the-loop (HIL-01…11) | **Not run**: needs target hardware and the Python simulator |
| Timing and stack measurements on target | **Not available**: no values are claimed |

## 2. Environment

The build and unit-test runs below were executed in a Linux build environment, **not** on the developer's Windows PC and **not** on the STM32. Re-run them on your machine and record the results here.

| Tool | Version |
|---|---|
| arm-none-eabi-gcc | 13.2.1 20231009 |
| Host gcc | 13.3.0 |
| CMake / Ninja | 3.28.3 / system |
| cppcheck | 2.13.0 |
| FreeRTOS-Kernel | V11.2.0 (commit `0adc196`) |
| stm32f1xx-hal-driver | v1.1.10 (commit `77fbb30`) |
| cmsis-device-f1 | v4.3.5 (commit `8a76309`) |
| cmsis-core | v5.9.0_20250520 (commit `b7487de`) |
| Unity | v2.6.1 (commit `cbcd08f`) |

## 3. Build results (from the linker `--print-memory-usage` output)

| Preset | Flash used | RAM used (incl. 1 KB main-stack reservation) |
|---|---|---|
| fw-debug (-Og) | 34 436 B / 64 KB (52.6 %) | 11 448 B / 20 KB (55.9 %) |
| fw-release (-O2) | 31 360 B (47.9 %) | 11 448 B (55.9 %) |
| fw-release-nofi | 31 140 B (47.5 %) | 11 400 B (55.7 %) |

Image checks (symbol table of `firmware.elf`):
* No `malloc`, `free`, `_sbrk` or `printf` is linked.
* The vector table points SVC, PendSV and SysTick at the FreeRTOS port handlers. MemManage, BusFault and UsageFault alias the HardFault handler.
* `.noinit` holds the crash record.
* C11 atomics compile to LDREX/STREX (lock-free), checked in the generated assembly.

## 4. Unit test results

Command: `ctest --preset host-tests`

| Suite | Result |
|---|---|
| test_crc16 | 5 Tests 0 Failures 0 Ignored |
| test_packet | 14 Tests 0 Failures 0 Ignored |
| test_msg_codec | 6 Tests 0 Failures 0 Ignored |
| test_seq_tracker | 8 Tests 0 Failures 0 Ignored |
| test_sensor_convert | 7 Tests 0 Failures 0 Ignored |
| test_validation | 8 Tests 0 Failures 0 Ignored |
| test_processing | 12 Tests 0 Failures 0 Ignored |
| test_fault_manager | 11 Tests 0 Failures 0 Ignored |
| test_health_eval | 8 Tests 0 Failures 0 Ignored |
| test_fault_injection | 6 Tests 0 Failures 0 Ignored |
| test_mpu6050 | 8 Tests 0 Failures 0 Ignored |

### Mutation check

Each defect was seeded on its own and the suite re-run. The source was restored afterwards.

| Seeded defect | Detected by |
|---|---|
| CRC polynomial 0x1021 → 0x1023 | test_crc16 |
| LEN bound check removed | test_packet |
| Fault recovery window ignored | test_fault_manager |
| Duplicate-sequence check broken | test_seq_tracker |
| Stale threshold `>` → `>=` | test_health_eval |

## 5. Hardware-in-the-loop results

**Not executed.** Scenarios are defined in `verification_plan.md` §3. None of the following has been observed on hardware yet:
* timing
* I2C behaviour
* watchdog reset
* UART throughput
* LED behaviour

## 6. Open items

1. Implement the Python simulator (CLI first) per ICD-001, then run HIL-01…11.
2. Record measured TIMING and stack values and adjust stack sizes.
3. Run the build and unit tests on the Windows development PC and record the tool versions.
