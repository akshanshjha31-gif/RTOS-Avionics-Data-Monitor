/**
 * @file    health_eval.h
 * @brief   Fault *detection* conditions, evaluated from counter snapshots.
 *
 * The health task samples the shared counters once per cycle, passes the
 * snapshot here, and feeds the resulting boolean conditions to the fault
 * manager. Keeping this logic free of RTOS calls makes the thresholds and
 * timeout behaviour unit-testable with synthetic time.
 */
#ifndef HEALTH_EVAL_H
#define HEALTH_EVAL_H

#include <stdbool.h>
#include <stdint.h>

#include "fault_manager.h"

/** Tracks how long a monotonic counter (heartbeat) has been unchanged. */
typedef struct
{
    bool     init;
    uint32_t prev;
    uint32_t change_ms;
} hb_monitor_t;

void     hb_monitor_init(hb_monitor_t *m, uint32_t value, uint32_t now_ms);
/** @return milliseconds since @p value last changed. */
uint32_t hb_monitor_update(hb_monitor_t *m, uint32_t value, uint32_t now_ms);

typedef struct
{
    uint32_t now_ms;
    bool     sensor_ready;          /**< MPU initialised and verified       */
    uint32_t i2c_consec_fail;       /**< consecutive failed sensor reads    */
    uint32_t data_invalid_consec;   /**< consecutive invalid measurements   */
    uint32_t last_valid_sample_ms;  /**< tick of last valid sample          */
    uint32_t acq_heartbeat;         /**< incremented every acq cycle        */
    uint32_t uart_invalid_total;    /**< all rejected frames (monotonic)    */
    uint32_t queue_drops_total;     /**< samples dropped on full queue      */
    uint32_t diag_fail_total;       /**< diagnostic messages not sent       */
} health_inputs_t;

typedef struct
{
    uint32_t i2c_fail_threshold;
    uint32_t data_invalid_threshold;
    uint32_t stale_timeout_ms;
    uint32_t heartbeat_timeout_ms;
} health_thresholds_t;

typedef struct
{
    bool         init;
    hb_monitor_t acq_hb;
    uint32_t     prev_uart_invalid;
    uint32_t     prev_queue_drops;
    uint32_t     prev_diag_fail;
} health_eval_state_t;

void health_thresholds_default(health_thresholds_t *t);
void health_eval_init(health_eval_state_t *st);

/**
 * Compute the detection condition of every fault for this cycle.
 * Rate-type faults (UART, queue, diagnostic) are "present" when their
 * counter increased since the previous cycle.
 */
void health_eval(health_eval_state_t *st, const health_thresholds_t *thr,
                 const health_inputs_t *in, bool cond[FAULT_COUNT]);

/** Milliseconds since the acquisition heartbeat last changed. */
uint32_t health_eval_heartbeat_age(const health_eval_state_t *st, uint32_t now_ms);

#endif /* HEALTH_EVAL_H */
