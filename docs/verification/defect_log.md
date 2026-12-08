# Defect Log

| ID | Date | Found by | Phase | Description | Resolution | Status |
|---|---|---|---|---|---|---|
| DEF-001 | 2026-12-08 | Compiler `-Wcast-qual` | Implementation | `ctr_get()` cast away `const` on the atomic pointer | Pass the const pointer directly to `atomic_load_explicit` | Closed |
| DEF-002 | 2026-12-08 | Compiler `-Wmissing-prototypes` | Implementation | Exception handlers defined without prototypes | Prototypes added in `crash_record.c` | Closed |
| DEF-003 | 2026-12-08 | Review | Design | Vendor config headers in `Core/` were included as SYSTEM headers, which silently suppressed warnings in project headers in the same folder | Moved `FreeRTOSConfig.h` and `stm32f1xx_hal_conf.h` to `Core/Config/` | Closed |
| DEF-004 | 2026-12-08 | Review | Design | MemManage/BusFault/UsageFault handlers *called* the naked HardFault handler, which would have corrupted the EXC_RETURN in LR | Replaced with symbol aliases | Closed |
| DEF-005 | 2026-12-08 | Review | Design | SAMPLE_STALE would be raised at every boot during the ~100 ms sensor reset | Added a 500 ms start-up grace period (`CFG_STARTUP_GRACE_MS`) | Closed |
| DEF-006 | 2026-12-08 | Review | Design | Sensor re-init (~100 ms) left about 70 ms margin to the 200 ms heartbeat timeout | Heartbeat incremented after each init attempt | Closed |
| DEF-007 | 2026-12-08 | Review | Verification | QUEUE_OVERFLOW might not be reachable on target, because the consumer may be faster than any producer | Added fault injection id 5 (PROC_STALL) | Closed |
| DEF-008 | 2026-12-08 | cppcheck | Static analysis | `constParameterPointer` on `vApplicationStackOverflowHook` | Signature mandated by FreeRTOS. Inline suppression with justification | Closed (accepted) |
