# Requirements Specification

| Item | Value |
|---|---|
| Document | SRS-001, revision A |
| Baseline | firmware v0.1.0 |
| Traceability | `requirements_traceability.csv` |

> Educational prototype. Requirements are written in an aerospace style for practice. No DO-178C compliance or certification is claimed.

**Verification methods:** T = test (UT = host unit test, HIL = hardware-in-the-loop), A = analysis, I = inspection.

Status values used in the traceability matrix:
* **Verified (host)**: unit tests pass on the PC.
* **Pending HIL**: needs target hardware.
* **Verified (A/I)**: verified by analysis or inspection.

## System requirements

| ID | Requirement | Rationale | Method | Pass criteria | Tests |
|---|---|---|---|---|---|
| SYS-001 | The unit shall acquire 3-axis acceleration and angular rate from an MPU-6050 at a target rate of 50 Hz. | Core sensing function | T | Measured rate 50 ± 0.5 Hz over 60 s (TIMING) | HIL-01 |
| SYS-002 | The unit shall accept simulated sensor data and test commands from a PC over UART. | Repeatable testing without motion hardware | T | Simulated samples are processed and commands ACKed | HIL-03 |
| SYS-003 | The unit shall detect, report and record the faults defined in SDD §6. | Health monitoring | T | Each fault is raised and cleared in its HIL scenario | HIL-02…10 |
| SYS-004 | The unit shall recover automatically from transient faults, per the documented recovery criteria. | Availability | T | Fault clears after its cause is removed and the recovery time elapses | HIL-05…10 |
| SYS-005 | The unit shall publish diagnostics without delaying acquisition. | Monitoring must not disturb the monitored function | T, A | No missed deadlines caused by diagnostic load | HIL-10, SDD §3 |

## Software requirements

### Sensor driver and acquisition

| ID | Requirement | Rationale | Method | Pass criteria | Tests |
|---|---|---|---|---|---|
| SW-SNS-001 | The driver shall verify WHO_AM_I = 0x68 before configuring the sensor and shall refuse other devices. | Avoid misreading a different IMU | T | Init fails with MPU_ERR_WHOAMI and performs no writes | UT-MPU-002 |
| SW-SNS-002 | The driver shall reset the sensor, write the documented configuration, and verify every configuration register by read-back. | Detect silent configuration failures | T | Register sequence matches the SDD. Mismatch returns MPU_ERR_VERIFY | UT-MPU-001, UT-MPU-004 |
| SW-SNS-003 | Every sensor bus access shall be bounded by a timeout. Failures shall be reported, with no unbounded loops. | Determinism | T, I | Bus errors return MPU_ERR_BUS. Code inspection finds no unbounded waits | UT-MPU-003, -005, -007 |
| SW-SNS-004 | Raw readings shall be converted using the datasheet scale for the configured ranges. | Physical units | T | 16384 LSB = 1 g, 131 LSB = 1 °/s, T = raw/340 + 36.53 | UT-CONV-001…005 |
| SW-ACQ-001 | Acquisition shall use absolute-time periodic scheduling (`xTaskDelayUntil`) at `CFG_ACQ_PERIOD_MS`. | No cumulative drift | I, T | Inspection. Measured period min/max within ±1 ms | HIL-01 |
| SW-ACQ-002 | Each sample shall carry a millisecond timestamp and a sequence number. | Freshness and loss detection | I, T | Fields present in SENSOR_DATA | HIL-01 |
| SW-ACQ-003 | Samples shall be published without blocking. On a full queue the newest sample shall be dropped and counted. | Acquisition period independent of the consumer | T | QUEUE_OVERFLOW raised. Acquisition period unaffected | HIL-07 |
| SW-ACQ-004 | The firmware shall measure acquisition period, execution time, scheduling delay, missed deadlines, queue high-water mark and stack high-water marks. | Timing evidence | T | TIMING fields populated on target | HIL-01 |

### Communication

| ID | Requirement | Rationale | Method | Pass criteria | Tests |
|---|---|---|---|---|---|
| SW-COM-001 | Frames shall follow ICD-001 §2 (sync, version, type, seq, length, payload, CRC, little-endian). | Interoperability | T | Encoded bytes match the ICD layout | UT-PKT-001…004, UT-MSG-006 |
| SW-COM-002 | Reception shall use a state machine that resynchronises after corrupted or partial data. | Robust framing | T | Frames after garbage are received. Noise never overruns buffers | UT-PKT-009, -013, -014 |
| SW-COM-003 | Frames shall be protected by CRC-16/CCITT-FALSE. Frames with a bad CRC shall be rejected. | Integrity | T | Check value 0x29B1. All single-bit errors detected | UT-CRC-001…005, UT-PKT-005/006 |
| SW-COM-004 | LEN shall be bounded (≤ 64) before any payload byte is stored, and shall equal the defined length for the message type. | Prevent buffer overrun and malformed commands | T | Oversize LEN rejected immediately. Wrong length gets ACK 2 | UT-PKT-007, UT-MSG-001/003 |
| SW-COM-005 | Duplicate and out-of-order sequence numbers shall be rejected. Gaps shall be counted. PING shall reset the tracker. | Replay protection, loss accounting | T | Classification per ICD §5, including wrap-around | UT-SEQ-001…008 |
| SW-COM-006 | A partial frame shall be discarded after a 20 ms inter-byte gap. | Recover from truncated frames | T | Timeout discards the frame. Next frame accepted | UT-PKT-010/011 |
| SW-COM-007 | Commands shall be acknowledged with a result code. Unknown types, bad lengths and bad parameters shall be rejected. | Host feedback | T | ACK codes per ICD §4.2 | HIL-03 |

### Validation and processing

| ID | Requirement | Rationale | Method | Pass criteria | Tests |
|---|---|---|---|---|---|
| SW-VAL-001 | Measurements outside ±2 g, ±250 °/s or −40…85 °C shall be flagged invalid. | Range plausibility | T | Boundary inclusive, beyond flagged | UT-VAL-002 |
| SW-VAL-002 | NaN or infinite values shall be flagged invalid. | Numeric safety | T | VAL_NOT_FINITE set | UT-VAL-003 |
| SW-VAL-003 | Raw saturation, all-zero output and stuck output (25 identical samples) shall be flagged for the physical sensor. | Detect sensor failure modes | T | Flags set as specified, not applied to simulated data | UT-VAL-004…007 |
| SW-VAL-004 | Measurement validity shall be evaluated separately from communication validity. | Distinct failure causes | I, T | Out-of-range SIM data raises DATA_INVALID, not UART_PACKET_INVALID | HIL-09 |
| SW-PRC-001 | Gyro bias shall be estimated from stationary samples at start-up. Calibration shall give up with a flag after repeated interruption. | Reduce drift | T | Bias within 0.05 °/s of truth. Failure flagged after 5 attempts | UT-PROC-001…003 |
| SW-PRC-002 | Accel and gyro shall be low-pass filtered (first-order IIR). | Noise reduction | T | Step response matches alpha | UT-PROC-011 |
| SW-PRC-003 | Roll and pitch shall be estimated with a complementary filter. Accel correction shall be excluded when \|a\| is outside 0.5–1.5 g. | Attitude estimate | T | Static tilt within 0.2°. Gyro integration within 0.5° | UT-PROC-004…007 |
| SW-PRC-004 | Invalid samples shall not update the processing state. | Fault containment | T | State unchanged, VALID flag cleared | UT-PROC-012 |
| SW-PRC-005 | Processing shall handle start-up, division by zero, large dt, tick wrap and int16 overflow without undefined behaviour. | Robustness | T | Tests pass under UBSan | UT-PROC-008…010, UT-CONV-007 |
| SW-PRC-006 | Limitations shall be documented. No heading or INS capability shall be claimed. | Honest scope | I | SDD §4 lists the limitations | inspection |

### Monitoring, faults and diagnostics

| ID | Requirement | Rationale | Method | Pass criteria | Tests |
|---|---|---|---|---|---|
| SW-MON-001 | SAMPLE_STALE shall be detected when no valid sample has arrived for more than `CFG_STALE_TIMEOUT_MS`. | Freshness | T | Raised at threshold + 1 ms, not at threshold | UT-HLT-002/008, HIL-06 |
| SW-MON-002 | ACQ_HEARTBEAT_FAIL shall be detected when the acquisition heartbeat is unchanged for more than `CFG_HEARTBEAT_TIMEOUT_MS`. | Task liveness | T | As specified | UT-HLT-003, HIL-08 |
| SW-MON-003 | I2C_READ_FAIL and DATA_INVALID shall be detected from consecutive-failure thresholds. | Avoid single-glitch faults | T | Raised at threshold, not before | UT-HLT-004 |
| SW-MON-004 | UART, queue and diagnostic faults shall be detected from counter increases, robust to counter wrap. | Event detection | T | Raised only in cycles with new events | UT-HLT-006/007 |
| SW-MON-005 | All thresholds shall be defined in one configuration header. | Reviewability | I | `app_config.h` | inspection |
| SW-MON-006 | Data shared between tasks or ISRs shall be synchronised (atomics, queues, notifications). There shall be no unprotected shared variables. | Correct concurrency | I, A | Inspection. Atomics compile to LDREX/STREX | inspection |
| SW-FLT-001 | Faults shall become active when their detection condition is present, incrementing a per-fault counter once per occurrence. | Fault recording | T | One SET event and count +1 | UT-FM-002, -005 |
| SW-FLT-002 | A fault shall clear only after its condition has been absent continuously for its recovery time. | No premature clearing | T | Not cleared at recovery − 1 ms. Relapse restarts the timer | UT-FM-003, -004, -010 |
| SW-FLT-003 | Active faults shall be distinguished from historical records. CLEAR_HISTORY shall not clear active faults or counters. | Field diagnosis | T | History persists. Active faults kept | UT-FM-007, -008 |
| SW-FLT-004 | Each fault shall have a defined severity. System state shall be derived from active severities. | Status reporting | T | CRITICAL gives FAULT, others give DEGRADED | UT-FM-006, -011 |
| SW-FLT-005 | A persistent CRITICAL fault shall cause a watchdog reset. The reset cause and any crash record shall be reported after reboot. | Recovery from hangs | T | Reset about 1.5 s after stall. INFO reports IWDG | HIL-08 |
| SW-DIA-001 | The firmware shall send SENSOR_DATA, STATUS, FAULT_EVENT, FAULT_COUNTERS, TIMING and INFO per ICD-001. | Observability | T | Messages decoded by the PC tool | HIL-01 |
| SW-DIA-002 | Diagnostic producers shall never block. A full diagnostic queue shall be counted as a drop. | SYS-005 | I, T | `diag_post` uses a zero timeout | HIL-10 |
| SW-DIA-003 | Each diagnostic transmission shall be bounded by `CFG_DIAG_TX_TIMEOUT_MS`. | No hang on a stuck UART | I | Inspection | inspection |
| SW-RTOS-001 | All RTOS objects shall be statically allocated. No heap shall be used. | Deterministic memory | I, A | `configSUPPORT_DYNAMIC_ALLOCATION = 0`. No malloc or _sbrk in the image | build analysis |
| SW-RTOS-002 | Every blocking RTOS call shall have a finite timeout. | No unbounded waits | I | Inspection | inspection |
| SW-RTOS-003 | ISRs shall do minimal work: no logging, no parsing, no long calculations. | Latency | I | Inspection of `USART1_IRQHandler` | inspection |
| SW-TST-001 | Fault injection shall exercise real fault paths, shall be distinguishable from hardware faults, and shall be removable at compile time. | Test without masking real faults | T, I | ACK and STATUS injection mask. The `nofi` build returns ACK 4 | UT-FI-001…006, HIL-05/08 |
