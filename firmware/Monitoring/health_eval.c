/**
 * @file    health_eval.c
 * @brief   Detection conditions. See health_eval.h and the fault table in
 *          docs/software_design.md.
 */
#include "health_eval.h"

#include <stddef.h>
#include <string.h>

#include "app_config.h"

void hb_monitor_init(hb_monitor_t *m, uint32_t value, uint32_t now_ms)
{
    if (m != NULL)
    {
        m->init = true;
        m->prev = value;
        m->change_ms = now_ms;
    }
}

uint32_t hb_monitor_update(hb_monitor_t *m, uint32_t value, uint32_t now_ms)
{
    if (m == NULL)
    {
        return 0U;
    }
    if (!m->init)
    {
        hb_monitor_init(m, value, now_ms);
    }
    else if (value != m->prev)
    {
        m->prev = value;
        m->change_ms = now_ms;
    }
    else
    {
        /* unchanged */
    }
    return (uint32_t)(now_ms - m->change_ms);
}

void health_thresholds_default(health_thresholds_t *t)
{
    if (t == NULL)
    {
        return;
    }
    t->i2c_fail_threshold     = CFG_I2C_FAIL_THRESHOLD;
    t->data_invalid_threshold = CFG_DATA_INVALID_THRESHOLD;
    t->stale_timeout_ms       = CFG_STALE_TIMEOUT_MS;
    t->heartbeat_timeout_ms   = CFG_HEARTBEAT_TIMEOUT_MS;
}

void health_eval_init(health_eval_state_t *st)
{
    if (st != NULL)
    {
        (void)memset(st, 0, sizeof(*st));
    }
}

void health_eval(health_eval_state_t *st, const health_thresholds_t *thr,
                 const health_inputs_t *in, bool cond[FAULT_COUNT])
{
    if ((st == NULL) || (thr == NULL) || (in == NULL) || (cond == NULL))
    {
        return;
    }

    if (!st->init)
    {
        /* First cycle: establish baselines so counts accumulated before the
         * monitor started are not reported as new errors. */
        hb_monitor_init(&st->acq_hb, in->acq_heartbeat, in->now_ms);
        st->prev_uart_invalid = in->uart_invalid_total;
        st->prev_queue_drops  = in->queue_drops_total;
        st->prev_diag_fail    = in->diag_fail_total;
        st->init = true;
    }

    const uint32_t hb_age    = hb_monitor_update(&st->acq_hb, in->acq_heartbeat, in->now_ms);
    const uint32_t stale_age = (uint32_t)(in->now_ms - in->last_valid_sample_ms);

    cond[FAULT_SENS_INIT_FAIL]         = !in->sensor_ready;
    cond[FAULT_I2C_READ_FAIL]          = (in->i2c_consec_fail >= thr->i2c_fail_threshold);
    cond[FAULT_UART_PACKET_INVALID]    = (in->uart_invalid_total != st->prev_uart_invalid);
    cond[FAULT_SAMPLE_STALE]           = (stale_age > thr->stale_timeout_ms);
    cond[FAULT_DATA_INVALID]           = (in->data_invalid_consec >= thr->data_invalid_threshold);
    cond[FAULT_ACQ_HEARTBEAT_FAIL]     = (hb_age > thr->heartbeat_timeout_ms);
    cond[FAULT_QUEUE_OVERFLOW]         = (in->queue_drops_total != st->prev_queue_drops);
    cond[FAULT_DIAGNOSTIC_OUTPUT_FAIL] = (in->diag_fail_total != st->prev_diag_fail);

    st->prev_uart_invalid = in->uart_invalid_total;
    st->prev_queue_drops  = in->queue_drops_total;
    st->prev_diag_fail    = in->diag_fail_total;
}

uint32_t health_eval_heartbeat_age(const health_eval_state_t *st, uint32_t now_ms)
{
    if ((st == NULL) || !st->acq_hb.init)
    {
        return 0U;
    }
    return (uint32_t)(now_ms - st->acq_hb.change_ms);
}
