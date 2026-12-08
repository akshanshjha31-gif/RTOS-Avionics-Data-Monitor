# Interface Control Document: PC ↔ MCU UART Link

| Item | Value |
|---|---|
| Document | ICD-001, revision A |
| Protocol version | `0x01` |
| Implementation | `firmware/Protocol/packet.c`, `msg_codec.c`, `messages.h` |
| Applies to | firmware v0.1.0 |

> Educational prototype. Not certified, and not for flight use.

## 1. Physical layer

| Parameter | Value |
|---|---|
| Interface | USART1, 3.3 V TTL (PA9 = MCU TX, PA10 = MCU RX) |
| Baud rate | 115 200 bit/s (`CFG_UART_BAUD`) |
| Format | 8 data bits, no parity, 1 stop bit (8N1), no flow control |
| Duplex | Full duplex. PC→MCU and MCU→PC are independent streams |

## 2. Frame format

All multi-byte fields are **little-endian**. Signed values use two's complement.

| Offset | Size | Field | Description |
|---|---|---|---|
| 0 | 1 | SYNC1 | `0xA5` |
| 1 | 1 | SYNC2 | `0x5A` |
| 2 | 1 | VERSION | `0x01`. Any other value is rejected |
| 3 | 1 | TYPE | Message type (section 4) |
| 4 | 2 | SEQ | uint16 sequence number, independent per direction |
| 6 | 1 | LEN | Payload length, 0–64 |
| 7 | LEN | PAYLOAD | Message-specific |
| 7+LEN | 2 | CRC | CRC-16 over bytes 2 … 6+LEN (VERSION through end of payload) |

* Maximum payload is 64 bytes. Maximum frame is 73 bytes.
* **CRC parameters (CRC-16/CCITT-FALSE):** poly `0x1021`, init `0xFFFF`, no input/output reflection, xorout `0x0000`. Check value for ASCII `"123456789"` is `0x29B1`.
* Example: PING with SEQ = 1 is `A5 5A 01 05 01 00 00 CRC_L CRC_H`.

## 3. Receive processing and invalid-frame behaviour (MCU side)

The MCU processes received bytes in this order. Each frame stops at the first failure.

| Step | Check | Failure action | Counter (STATUS field) |
|---|---|---|---|
| 1 | Sync pattern | Byte discarded while hunting. `A5 A5 5A` still syncs | none |
| 2 | VERSION = `0x01` | Frame dropped, hunt for sync | `uart_frame_errors` |
| 3 | LEN ≤ 64, **checked before any payload byte is stored** | Frame dropped | `uart_frame_errors` |
| 4 | Inter-byte gap ≤ 20 ms (`CFG_UART_INTERBYTE_TIMEOUT_MS`) | Partial frame dropped | `uart_frame_errors` |
| 5 | CRC | Frame dropped, no response | `uart_crc_errors` |
| 6 | Sequence number (section 5) | Duplicate or old frame dropped silently, no ACK | `uart_seq_errors` |
| 7 | Known TYPE and LEN equal to the defined length | Frame dropped, `ACK` with result 1 or 2 | `uart_frame_errors` |
| 8 | Parameter range | Command not executed, `ACK` with result 3 | none |

Byte-level UART errors (framing, noise, parity) drop the byte and are counted in `uart_frame_errors`. Every rejection from steps 2–7 feeds fault `UART_PACKET_INVALID`.

A frame that is valid on the wire can still carry an out-of-range measurement. That case is a measurement fault (`DATA_INVALID`), not a communication fault.

## 4. Message catalogue

### 4.1 PC → MCU

| TYPE | Name | LEN | ACK | Purpose |
|---|---|---|---|---|
| `0x01` | SIM_SENSOR | 14 | no | Simulated measurement (used only in SIMULATED mode) |
| `0x02` | SET_MODE | 1 | yes | Select the data source |
| `0x03` | FAULT_INJECT | 4 | yes | Trigger a test fault path (section 7) |
| `0x04` | CLEAR_HISTORY | 0 | yes | Clear fault history for faults that are *not* active |
| `0x05` | PING | 0 | yes | Liveness check. Also **resets the RX sequence tracker** (start of a session) |

**SIM_SENSOR payload**

| Off | Type | Field | Unit |
|---|---|---|---|
| 0 | int16 ×3 | accel X, Y, Z | milli-g |
| 6 | int16 ×3 | gyro X, Y, Z | 0.01 °/s |
| 12 | int16 | temperature | 0.01 °C |

**SET_MODE payload:** uint8 `source` (0 = PHYSICAL MPU-6050, 1 = SIMULATED). Any other value returns ACK 3. Switching mode restarts calibration and filters, and restarts the freshness timer.

**FAULT_INJECT payload**

| Off | Type | Field |
|---|---|---|
| 0 | uint8 | injection id (section 7) |
| 1 | uint8 | enable (0 or 1) |
| 2 | uint16 | duration ms (0 = until disabled) |

### 4.2 MCU → PC

| TYPE | Name | LEN | When sent |
|---|---|---|---|
| `0x81` | SENSOR_DATA | 27 | Every 5th processed sample (10 Hz), plus every invalid sample |
| `0x82` | STATUS | 48 | Every 1 s |
| `0x83` | ACK | 4 | In response to commands |
| `0x84` | FAULT_EVENT | 9 | On every fault set or clear transition |
| `0x85` | TIMING | 46 | Every 1 s |
| `0x86` | FAULT_COUNTERS | 16 | Every 1 s |
| `0x87` | INFO | 17 | At boot, then every 10 s |

**SENSOR_DATA**

| Off | Type | Field | Unit / meaning |
|---|---|---|---|
| 0 | uint16 | sample_seq | Per-source sample counter |
| 2 | uint32 | tick_ms | MCU time of acquisition |
| 6 | int16 ×3 | accel | milli-g. Filtered if valid, raw measured value if invalid |
| 12 | int16 ×3 | gyro | 0.01 °/s, bias-corrected and filtered (raw if invalid) |
| 18 | int16 | temperature | 0.01 °C |
| 20 | int16 | roll | 0.01 °, range ±18000 |
| 22 | int16 | pitch | 0.01 °, range ±9000 |
| 24 | uint8 | source | 0 = PHYSICAL, 1 = SIMULATED |
| 25 | uint16 | flags | bit 0 MEAS_INVALID, 1 ATTITUDE_VALID, 2 CALIBRATING, 3 BIAS_UNCALIBRATED, 4 ACCEL_REJECTED, 5 STALE |

Values outside the int16 range are saturated to −32768 / 32767. NaN is sent as 0 with MEAS_INVALID set.

**STATUS**

| Off | Type | Field |
|---|---|---|
| 0 | uint32 | uptime_ms |
| 4 | uint8 | system_state (0 INIT, 1 NORMAL, 2 DEGRADED, 3 FAULT) |
| 5 | uint8 | active data source |
| 6 | uint16 | active fault mask (bit n = fault code n) |
| 8 | uint16 | history fault mask |
| 10 | uint8 | heartbeat_ok mask (bit 0 health, 1 acq, 2 comm_rx, 3 proc, 4 diag) |
| 11 | uint8 | fault-injection active mask (bit n = injection id n) |
| 12 | uint32 | queue_overflows (samples dropped) |
| 16 | uint32 | uart_crc_errors |
| 20 | uint32 | uart_frame_errors (version, length, timeout, line, unknown type/length) |
| 24 | uint32 | uart_seq_errors |
| 28 | uint32 | uart_rx_ok |
| 32 | uint32 | i2c_errors |
| 36 | uint32 | invalid_samples |
| 40 | uint32 | diag_drops (queue full plus TX failures) |
| 44 | uint32 | seq_missing (PC frames inferred lost from gaps) |

**ACK:** uint16 acked_seq, uint8 acked_type, uint8 result. Result codes: 0 OK, 1 UNKNOWN_TYPE, 2 BAD_LENGTH, 3 BAD_PARAM, 4 DISABLED (fault injection compiled out).

**FAULT_EVENT:** uint8 code, uint8 active (1 = set, 0 = cleared), uint8 severity (1 WARNING, 2 MAJOR, 3 CRITICAL), uint32 tick_ms, uint16 occurrences.

**TIMING** (all values measured on target. A value of 0 means not measured, e.g. DWT unavailable)

| Off | Type | Field |
|---|---|---|
| 0 | uint32 | acquisition period min, µs (since boot) |
| 4 | uint32 | acquisition period max, µs |
| 8 | uint32 | acquisition task execution max, µs |
| 12 | uint32 | scheduling delay max, µs (wake-up vs intended tick) |
| 16 | uint32 | processing execution max, µs per sample |
| 20 | uint32 | missed acquisition deadlines |
| 24 | uint32 | physical samples acquired |
| 28 | uint32 | worst SAMPLE_STALE / ACQ_HEARTBEAT detection latency, ms |
| 32 | uint16 | measured processed-sample rate over the last status period, Hz × 100 |
| 34 | uint16 | sample queue high-water mark |
| 36 | uint16 ×5 | stack high-water mark, words free (health, acq, comm_rx, proc, diag) |

**FAULT_COUNTERS:** uint16 ×8, set count per fault code 0–7, saturating.

**INFO**

| Off | Type | Field |
|---|---|---|
| 0 | uint8 ×3 | firmware major, minor, patch |
| 3 | uint8 | protocol version |
| 4 | uint8 | reset cause (0 unknown, 1 power-on, 2 pin, 3 software, 4 IWDG, 5 WWDG, 6 low-power) |
| 5 | uint8 | MPU WHO_AM_I value last read (0x68 expected, 0 = never read) |
| 6 | uint8 | clock source (0 HSE 72 MHz, 1 HSI 64 MHz fallback) |
| 7 | uint8 | fault injection compiled in (1/0) |
| 8 | uint32 | SYSCLK, Hz |
| 12 | uint8 | previous-run crash kind (0 none, 1 hard fault, 2 stack overflow, 3 assert, 4 init failure) |
| 13 | uint32 | crash info (faulting PC, assert line, or init step) |

## 5. Sequence numbers

* Each sender numbers its own frames 0, 1, 2, … with wrap-around after 65535.
* MCU rules for PC frames, with `delta = (seq − last_accepted) mod 65536`:
  * `delta = 0`: **duplicate**, rejected.
  * `1 ≤ delta < 32768`: accepted. `delta − 1` frames are added to `seq_missing`.
  * `delta ≥ 32768`: **out of order**, rejected.
* The first frame after reset, or any **PING**, is accepted unconditionally. A PC tool should send PING when it opens the port.
* The MCU increments its TX sequence for every frame it attempts, so a gap seen by the PC means a dropped diagnostic frame.

## 6. Fault codes

| Code | Name | Severity |
|---|---|---|
| 0 | SENS_INIT_FAIL | MAJOR |
| 1 | I2C_READ_FAIL | MAJOR |
| 2 | UART_PACKET_INVALID | WARNING |
| 3 | SAMPLE_STALE | MAJOR |
| 4 | DATA_INVALID | MAJOR |
| 5 | ACQ_HEARTBEAT_FAIL | CRITICAL |
| 6 | QUEUE_OVERFLOW | WARNING |
| 7 | DIAGNOSTIC_OUTPUT_FAIL | WARNING |

Detection, recovery and test details are in `docs/architecture/software_design.md` §6.

## 7. Fault-injection ids (test builds only)

| Id | Name | Effect inside the firmware |
|---|---|---|
| 1 | I2C_FAIL | Every sensor I2C transaction returns a timeout without touching the bus |
| 2 | ACQ_STALL | Acquisition task stops running its loop (no heartbeat, no samples) |
| 3 | DIAG_TX_FAIL | Diagnostic frames are discarded instead of transmitted |
| 4 | SENSOR_CORRUPT | Raw sensor data forced to full scale (`0x7FFF`) |
| 5 | PROC_STALL | Processing task stops consuming the sample queue (stays alive) |

Injected faults travel through the real detection and recovery paths. They can be told apart from hardware faults by the matching ACK and by STATUS byte 11 (active injection mask). INFO byte 7 reports whether injection is compiled in. Build preset `fw-release-nofi` removes the feature, and the MCU then answers every FAULT_INJECT with ACK 4.
