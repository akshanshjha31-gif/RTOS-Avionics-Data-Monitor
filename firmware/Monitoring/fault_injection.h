/**
 * @file    fault_injection.h
 * @brief   Test-only hooks that let the PC simulator trigger *real* fault
 *          paths in the firmware (as opposed to simulating bad data).
 *
 * Every injected fault is reported to the PC (ACK + resulting FAULT_EVENT)
 * and the INFO message states whether injection is compiled in, so injected
 * faults can always be distinguished from faults caused by hardware.
 * Build with -DCFG_ENABLE_FAULT_INJECTION=0 to remove the feature: fi_set()
 * then rejects every request and fi_active() is constant false.
 *
 * Thread safety: one writer (comm RX task), several readers. State is held
 * in C11 atomics; the expiry is published before the enable flag
 * (release/acquire) so a reader never sees "enabled" with a stale expiry.
 */
#ifndef FAULT_INJECTION_H
#define FAULT_INJECTION_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    FI_NONE           = 0,
    FI_I2C_FAIL       = 1,  /**< sensor I2C transactions return an error   */
    FI_ACQ_STALL      = 2,  /**< acquisition task stops running its loop   */
    FI_DIAG_TX_FAIL   = 3,  /**< diagnostic frames are dropped, not sent   */
    FI_SENSOR_CORRUPT = 4,  /**< raw sensor data forced to full scale      */
    FI_PROC_STALL     = 5,  /**< processing task stops consuming samples
                                 (still alive) -> sample queue overflows   */
    FI_COUNT
} fi_id_t;

/** @return false if the id is invalid or injection is compiled out. */
bool fi_set(fi_id_t id, bool enable, uint16_t duration_ms, uint32_t now_ms);

bool fi_active(fi_id_t id, uint32_t now_ms);

/** Bitmask of currently active injections (bit n = fi_id_t n). */
uint8_t fi_active_mask(uint32_t now_ms);

void fi_reset_all(void);

bool fi_compiled_in(void);

#endif /* FAULT_INJECTION_H */
