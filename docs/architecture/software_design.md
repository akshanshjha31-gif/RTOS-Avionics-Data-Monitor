# Software Architecture and Design

| Item | Value |
|---|---|
| Document | SDD-001, revision A, firmware v0.1.0 |
| Target | STM32F103C8T6 (Cortex-M3, 72 MHz, 64 KB flash, 20 KB RAM) |
| RTOS | FreeRTOS Kernel V11.2.0, port GCC/ARM_CM3 |
| HAL | STM32CubeF1 HAL driver v1.1.10, CMSIS device F1 v4.3.5 |

> Educational prototype. The practices here borrow from DO-178C-style traceability and verification. **No compliance or certification is claimed.**

## 1. Layered structure

```
+---------------------------------------------------------------------+
| Tasks (RTOS-aware)                                                  |
|  task_health   task_acquisition   task_comm_rx   task_processing    |
|  task_diagnostics                                                   |
+---------------------------------------------------------------------+
| Portable application logic (no HAL / RTOS; unit-tested on host)     |
|  Protocol: crc16, packet, msg_codec, seq_tracker                    |
|  Application: sensor_convert, validation, processing                |
|  Monitoring: fault_manager, health_eval, fault_injection            |
|  Drivers: mpu6050 (talks only to the i2c_bus_t interface)           |
+---------------------------------------------------------------------+
| Board support (HAL / registers)                                     |
|  bsp_i2c  bsp_uart  bsp_board(LED)  bsp_watchdog  bsp_timing(DWT)   |
|  system_clock  hal_timebase_tim4  crash_record                      |
+---------------------------------------------------------------------+
| Vendor: CMSIS, STM32F1 HAL, FreeRTOS kernel                         |
+---------------------------------------------------------------------+
```

Rule: code in the portable layer never includes a HAL or FreeRTOS header. The CMake target `app_logic` builds exactly these files for both the target and the host tests, so the tested code and the shipped code are the same source.

## 2. Data flow

```
 MPU-6050 --I2C--> [acq 50 Hz] --\
                                  >-- sample queue (8) --> [proc] -- SENSOR_DATA --\
 PC --UART--> ISR --stream buf--> [comm_rx] (SIM_SENSOR) /                          \
                                     |  ACK ------------------------------------------> diag queue (10)
                                     |  CLEAR_HISTORY (task notify)                    /     |
                                     v                                                /      v
 all tasks/ISRs --atomic counters--> [health 20 Hz] -- FAULT_EVENT/STATUS/TIMING ----/  [diag] --UART--> PC
                                        |-- IWDG refresh, LED
```

## 3. RTOS resources

### 3.1 Tasks

| Task | Prio | Stack (words) | Activation | Max block | Why this priority |
|---|---|---|---|---|---|
| health | 5 (highest) | 256 | `xTaskDelayUntil` 50 ms | n/a | The monitor must keep running when a lower task hangs or hogs the CPU. Its work per cycle is short |
| acq | 4 | 256 | `xTaskDelayUntil` 20 ms | n/a | Hard periodic sampling. Short body: I2C read (~0.5 ms) and enqueue |
| comm_rx | 3 | 256 | stream buffer, 10 ms timeout | 10 ms | Must drain the 512-byte RX buffer (44 ms at 115200) before it overflows |
| proc | 2 | 384 | sample queue, 100 ms timeout | 100 ms | Soft-float maths and libm. May lag briefly because the queue absorbs jitter |
| diag | 1 (lowest) | 256 | diag queue, 100 ms timeout | 100 ms + 20 ms TX | The UART is slow. Lowest priority guarantees it never delays anything else |

Stack sizes are initial estimates checked against the compiler's `-fstack-usage` output. The worst call chain is roughly 400 bytes (health → send_status → diag_post → queue). **Measured** high-water marks are reported in every TIMING message, and the sizes must be revisited after on-target measurement.

### 3.2 Inter-task objects

| Object | Primitive | Writers → Reader | Why this primitive |
|---|---|---|---|
| sample queue (8 × 36 B) | queue | acq, comm_rx → proc | Copy semantics (no shared buffer), bounded, allows several writers |
| diag queue (10 × 66 B) | queue | proc, health, comm_rx → diag | Decouples producers from the slow UART. Producers post with **zero timeout** |
| RX stream buffer (512 B) | stream buffer | USART1 ISR → comm_rx | Built for exactly one ISR writer and one task reader. Cheapest byte FIFO |
| clear-history request | task notification (bit) | comm_rx → health | One-bit command. Keeps fault-manager ownership in the health task |
| TX complete | task notification (give/take) | USART1 ISR → diag | Lighter than a binary semaphore. Wait has a 20 ms timeout |
| shared counters `g_sys` | C11 atomics | many tasks and ISRs → health | Lock-free on Cortex-M3 (LDREX/STREX), ISR-safe, nobody blocks |

**Mutexes are not used.** No resource needs mutual exclusion: I2C1 is used only by acq, and USART1 TX only by diag. Adding a second I2C user would require a mutex in `bsp_i2c`.

**Event groups are not used.** No task waits on a combination of events.

Allocation is entirely static (`configSUPPORT_DYNAMIC_ALLOCATION = 0`). There is no heap, and `_sbrk` is not linked, so any accidental `malloc` fails at link time.

### 3.3 Interrupts

| IRQ | NVIC prio | Calls FreeRTOS API | Work done in ISR |
|---|---|---|---|
| USART1 | 6 | `xStreamBufferSendFromISR`, `vTaskNotifyGiveFromISR` | Move 1 byte, update error counters. No parsing, no logging |
| TIM4 (HAL tick) | 15 | no | `HAL_IncTick()` |
| SysTick / PendSV / SVC | 15 / kernel | kernel | FreeRTOS port |

`configMAX_SYSCALL_INTERRUPT_PRIORITY` is 5. Every ISR that calls a FromISR API runs at numeric priority 5 or higher, as required. NVIC grouping 4 is set by `HAL_Init()`.

### 3.4 Timing assumptions

* 1 kHz RTOS tick. All timestamps are 32-bit milliseconds compared with unsigned subtraction, so a 49.7-day wrap is handled.
* Acquisition CPU budget: I2C burst read about 0.45 ms at 400 kHz (polling) plus conversion. **To be measured** (TIMING.acq_exec_max_us).
* UART budget at 115200 baud (11.5 kB/s): about 360 B/s sensor data plus about 170 B/s status, under 5 % of capacity. Invalid samples are always reported, which adds up to 1.8 kB/s in the worst case.
* No deadline compliance is claimed without on-target measurements (see `docs/verification/test_report.md`).

## 4. Module design notes

**Acquisition (`task_acquisition.c`).**
* Sampling: `xTaskDelayUntil` gives drift-free 20 ms periods, and a `pdFALSE` return counts a missed deadline. The MPU-6050 runs internally at 200 Hz (SMPLRT_DIV = 4, DLPF 44 Hz), so each 50 Hz poll reads data at most 5 ms old without needing the INT pin.
* Full queue: the policy is drop newest and count it.
* Read failures: after 3 consecutive failures the task runs I2C bus recovery (9 SCL clocks, STOP, peripheral SWRST) and marks the sensor for re-initialisation. Re-initialisation is retried every 1 s.

**Comm RX (`task_comm_rx.c`).** Byte-wise state machine. LEN is bounded before use, CRC is checked, then the sequence number, then type and length, then parameters. Duplicate or old frames are never executed and get no ACK.

**Validation (`validation.c`).** Range checks: accel ±2 g, gyro ±250 °/s, temperature −40…85 °C. Also NaN/Inf, raw saturation, all-zero output, and stuck output (25 identical raw samples, physical source only).

**Processing (`processing.c`).**
* Stationary gyro-bias calibration: 100 samples, gyro spread ≤ 3 °/s, |a| = 1 ± 0.1 g. After 5 interrupted attempts it gives up and flags BIAS_UNCALIBRATED.
* First-order IIR low-pass filters.
* Complementary filter with k = 0.98. Accel correction is used only when 0.5 g ≤ |a| ≤ 1.5 g.

**Processing limitations (by design):**
* No heading or yaw estimate. A 6-axis IMU has no absolute heading reference. This is not an INS.
* Small-angle rate integration: Euler coupling is ignored.
* Roll is singular near pitch ±90°.
* Bias temperature drift is not compensated.
* Calibration requires the unit to be still at start-up and after a source change.

**Numeric safety.**
* `atan2f(0,0)` returns 0, so there is no division.
* `dt = 0` is skipped, and `dt > 100 ms` re-initialises from the accelerometer.
* Angles are wrapped to (−180, 180].
* Wire conversions saturate to int16 and map NaN to 0.
* All arithmetic is single precision (`-Wdouble-promotion` enforces it, since the CPU has no FPU).

## 5. Health monitoring

The health task runs every 50 ms. Each cycle it:
1. Snapshots the atomic counters.
2. Computes the detection conditions in `health_eval()`, which is pure and unit-tested.
3. Runs `fm_update()` for each fault and sends a FAULT_EVENT on every transition.
4. Publishes the active mask.
5. Drives the LED and serves the IWDG.

Fault evaluation starts 500 ms after boot (`CFG_STARTUP_GRACE_MS`), so the sensor reset does not raise boot-time faults.

**Watchdog policy.**
* The IWDG times out nominally after 500 ms. The range is 333–667 ms, because the LSI oscillator varies from 30 to 60 kHz.
* It is refreshed only while the comm_rx, proc, diag and health heartbeats are fresh (500 ms) **and** no CRITICAL fault has been active for 1000 ms.
* A stalled acquisition task (CRITICAL `ACQ_HEARTBEAT_FAIL`) is reported first and causes a reset about 1.3–1.7 s after the stall.
* After a watchdog reset, INFO reports reset cause 4 (IWDG).
* Hard faults, stack overflows and asserts are stored in `.noinit` RAM and reported in INFO after the reset.

**LED (PC13):** 1 Hz blink = NORMAL, 5 Hz blink = DEGRADED, solid on = FAULT.

## 6. Fault table

All thresholds are in `firmware/Application/app_config.h`. "Present" means evaluated in one 50 ms health cycle. Every fault follows the same lifecycle: `INACTIVE → ACTIVE → RECOVERING → INACTIVE`. A fault clears **only** after its condition has been absent continuously for its recovery time (see `fault_manager.h`). Event counters are monotonic. History bits survive clearing until CLEAR_HISTORY, which cannot clear active faults.

| Fault | Detection condition | Severity | Recovery action (automatic) | Recovery condition | Tests |
|---|---|---|---|---|---|
| SENS_INIT_FAIL | Last MPU init attempt failed: no ACK, WHO_AM_I ≠ 0x68, or config read-back mismatch | MAJOR | Re-init attempt every 1000 ms | Init succeeded, and condition absent 500 ms | UT-MPU-002..005, UT-HLT-005, HIL-02 |
| I2C_READ_FAIL | ≥ 3 consecutive failed sensor reads | MAJOR | On the 3rd failure: bus recovery, then sensor re-init | Reads succeed (consecutive count 0) for 500 ms | UT-MPU-007, UT-HLT-004, HIL-05 (FI 1) |
| UART_PACKET_INVALID | Any frame rejected this cycle (CRC, version, length, timeout, line error, sequence, type/length) | WARNING | Frame discarded. ACK error for semantic errors | No rejected frames for 1000 ms | UT-PKT-*, UT-SEQ-*, UT-MSG-001, UT-HLT-006, HIL-03/04 |
| SAMPLE_STALE | No valid sample from the active source for > 100 ms | MAJOR | Outputs flagged STALE. Attitude re-initialises after a gap > 100 ms | Valid samples for 500 ms | UT-HLT-002/008, UT-PROC-009, HIL-06 |
| DATA_INVALID | ≥ 3 consecutive samples failing validation | MAJOR | Invalid samples excluded from processing, reported with MEAS_INVALID | Valid samples (consecutive count 0) for 500 ms | UT-VAL-*, UT-HLT-004, HIL-09 (FI 4 / out-of-range sim) |
| ACQ_HEARTBEAT_FAIL | Acquisition heartbeat unchanged for > 200 ms | CRITICAL | System state FAULT. IWDG refresh withheld after 1000 ms, forcing a reset | Heartbeat advancing for 500 ms | UT-HLT-003, HIL-08 (FI 2) |
| QUEUE_OVERFLOW | Sample dropped on a full queue this cycle | WARNING | Newest sample dropped, oldest kept | No drops for 1000 ms | UT-HLT-006/007, HIL-07 (FI 5) |
| DIAGNOSTIC_OUTPUT_FAIL | Diag message dropped (queue full) or TX failed/timed out this cycle | WARNING | Message discarded. Producers never block | No drops for 1000 ms | UT-HLT-006, HIL-10 (FI 3) |

Fault-manager transition tests: UT-FM-001…011.

## 7. Memory (measured from the link map, Debug build)

| Region | Used | Size |
|---|---|---|
| Flash | 34 436 B | 64 KB |
| RAM (incl. 1 KB main-stack reservation) | 11 448 B | 20 KB |

## 8. Known limitations

* Not verified on hardware yet. All on-target behaviour (timing, I2C, UART, watchdog) is pending HIL tests.
* Polling I2C uses CPU time in the acquisition task. Each call is bounded by a 5 ms timeout.
* STM32F1 I2C errata: recovery is implemented but has not yet been exercised on hardware.
* The DWT cycle counter may be missing on clone MCUs. Timing fields then read 0, and no values are invented.
* newlib `errno` is not task-safe (`configUSE_NEWLIB_REENTRANT = 0`). It is never read, and math domain errors are prevented by the input checks.
* Clone MCUs (CKS32/CS32) need OpenOCD's `set CPUTAPID 0x2ba01477`. Behaviour on clones may differ.
