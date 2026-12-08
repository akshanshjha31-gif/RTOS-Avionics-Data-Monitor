/**
 * @file    task_health.c
 * @brief   Highest-priority monitor: fault detection, fault manager,
 *          watchdog servicing, status LED and periodic status reports.
 *
 * Running at the highest priority guarantees that the monitor keeps running
 * when a lower-priority task hangs or hogs the CPU. Its own work per cycle is
 * short (counter reads, a few comparisons, message encoding).
 *
 * Watchdog policy: the IWDG is refreshed only if
 *   - every task heartbeat has advanced recently, and
 *   - no CRITICAL fault has been continuously active for
 *     CFG_CRITICAL_RESET_DELAY_MS.
 * If the health task itself stops, nothing refreshes the IWDG either.
 */
#include <string.h>

#include "app_config.h"
#include "app_tasks.h"
#include "bsp_board.h"
#include "bsp_watchdog.h"
#include "crash_record.h"
#include "fault_injection.h"
#include "fault_manager.h"
#include "health_eval.h"
#include "messages.h"

#define LED_SLOW_TOGGLE_CYCLES   (10U)  /* 500 ms at 50 ms -> 1 Hz blink  */
#define LED_FAST_TOGGLE_CYCLES   (2U)   /* 100 ms -> 5 Hz blink            */
#define STATUS_CYCLES            (CFG_STATUS_PERIOD_MS / CFG_HEALTH_PERIOD_MS)

static fault_manager_t      s_fm;
static health_eval_state_t  s_eval;
static health_thresholds_t  s_thr;
static hb_monitor_t         s_aux_hb[TASK_ID_COUNT];

static uint32_t saturate_u16(uint32_t v)
{
    return (v > UINT16_MAX) ? UINT16_MAX : v;
}

/* --------------------------------------------------------- reporting */
static void send_fault_event(fault_code_t code, fm_event_t evt, uint32_t now_ms)
{
    uint8_t buf[PKT_MAX_PAYLOAD];
    const msg_fault_event_t m = {
        .code        = (uint8_t)code,
        .active      = (evt == FM_EVT_SET) ? 1U : 0U,
        .severity    = (uint8_t)fm_severity(&s_fm, code),
        .tick_ms     = now_ms,
        .occurrences = (uint16_t)saturate_u16(fm_set_count(&s_fm, code)),
    };
    (void)diag_post(MSG_FAULT_EVENT, buf, msg_encode_fault_event(&m, buf));
}

static uint8_t heartbeat_mask(uint32_t now_ms)
{
    uint8_t mask = 0U;
    for (uint32_t i = 0U; i < (uint32_t)TASK_ID_COUNT; i++)
    {
        const uint32_t limit = (i == (uint32_t)TASK_ID_ACQ) ? CFG_HEARTBEAT_TIMEOUT_MS
                                                            : CFG_AUX_HEARTBEAT_TIMEOUT_MS;
        const uint32_t age = hb_monitor_update(&s_aux_hb[i], ctr_get(&g_sys.heartbeat[i]), now_ms);
        if (age <= limit)
        {
            mask |= (uint8_t)(1U << i);
        }
    }
    return mask;
}

static void send_status(uint32_t now_ms, uint8_t hb_mask)
{
    uint8_t buf[PKT_MAX_PAYLOAD];
    msg_status_t st;
    (void)memset(&st, 0, sizeof(st));

    st.uptime_ms         = now_ms;
    st.system_state      = (uint8_t)fm_system_state(&s_fm);
    st.source            = (uint8_t)ctr_get(&g_sys.data_source);
    st.active_faults     = fm_active_mask(&s_fm);
    st.history_faults    = fm_history_mask(&s_fm);
    st.heartbeat_ok_mask = hb_mask;
    st.fi_active_mask    = fi_active_mask(now_ms);
    st.queue_overflows   = ctr_get(&g_sys.queue_drops);
    st.uart_crc_errors   = ctr_get(&g_sys.uart_crc_err);
    st.uart_frame_errors = ctr_get(&g_sys.uart_frame_err) + ctr_get(&g_sys.uart_line_err) +
                           ctr_get(&g_sys.uart_cmd_err);
    st.uart_seq_errors   = ctr_get(&g_sys.uart_seq_err);
    st.uart_rx_ok        = ctr_get(&g_sys.uart_rx_ok);
    st.i2c_errors        = ctr_get(&g_sys.i2c_errors);
    st.invalid_samples   = ctr_get(&g_sys.invalid_samples);
    st.diag_drops        = ctr_get(&g_sys.diag_queue_drops) + ctr_get(&g_sys.diag_tx_fail);
    st.seq_missing       = ctr_get(&g_sys.seq_missing);
    (void)diag_post(MSG_STATUS, buf, msg_encode_status(&st, buf));

    msg_fault_counters_t fc;
    for (uint32_t i = 0U; i < (uint32_t)FAULT_COUNT; i++)
    {
        fc.count[i] = (uint16_t)saturate_u16(fm_set_count(&s_fm, (fault_code_t)i));
    }
    (void)diag_post(MSG_FAULT_COUNTERS, buf, msg_encode_fault_counters(&fc, buf));
}

static void send_timing(uint32_t processed_delta, uint32_t elapsed_ms)
{
    uint8_t buf[PKT_MAX_PAYLOAD];
    msg_timing_t t;
    const uint32_t pmin = ctr_get(&g_sys.acq_period_min_us);

    t.period_min_us        = (pmin == UINT32_MAX) ? 0U : pmin;   /* 0 = not measured */
    t.period_max_us        = ctr_get(&g_sys.acq_period_max_us);
    t.acq_exec_max_us      = ctr_get(&g_sys.acq_exec_max_us);
    t.sched_delay_max_us   = ctr_get(&g_sys.acq_sched_delay_max_us);
    t.proc_exec_max_us     = ctr_get(&g_sys.proc_exec_max_us);
    t.missed_deadlines     = ctr_get(&g_sys.acq_missed_deadlines);
    t.samples_acquired     = ctr_get(&g_sys.samples_acquired);
    t.fault_latency_max_ms = ctr_get(&g_sys.fault_latency_max_ms);
    t.measured_rate_chz    = (uint16_t)saturate_u16((elapsed_ms > 0U)
                                 ? ((processed_delta * 100000U) / elapsed_ms) : 0U);
    t.queue_hwm            = (uint16_t)saturate_u16(ctr_get(&g_sys.queue_hwm));
    for (uint32_t i = 0U; i < STACK_HWM_TASKS; i++)
    {
        /* Words never used since start-up: low values mean little margin. */
        t.stack_hwm_words[i] =
            (uint16_t)saturate_u16(uxTaskGetStackHighWaterMark(app_task_handle((task_id_t)i)));
    }
    (void)diag_post(MSG_TIMING, buf, msg_encode_timing(&t, buf));
}

static void send_info(void)
{
    uint8_t buf[PKT_MAX_PAYLOAD];
    const crash_info_t *crash = crash_record_previous();
    const msg_info_t m = {
        .fw_major         = (uint8_t)CFG_FW_VERSION_MAJOR,
        .fw_minor         = (uint8_t)CFG_FW_VERSION_MINOR,
        .fw_patch         = (uint8_t)CFG_FW_VERSION_PATCH,
        .protocol_version = (uint8_t)PKT_PROTOCOL_VERSION,
        .reset_cause      = (uint8_t)crash_record_reset_cause(),
        .mpu_who_am_i     = (uint8_t)ctr_get(&g_sys.mpu_who_am_i),
        .clock_source     = (uint8_t)app_clock_source(),
        .fault_injection  = fi_compiled_in() ? 1U : 0U,
        .sysclk_hz        = SystemCoreClock,
        .last_crash_kind  = (uint8_t)crash->kind,
        .last_crash_info  = crash->info,
    };
    (void)diag_post(MSG_INFO, buf, msg_encode_info(&m, buf));
}

/* --------------------------------------------------------------- LED */
static void update_led(system_state_t state, uint32_t cycle)
{
    switch (state)
    {
        case SYS_STATE_NORMAL:
            if ((cycle % LED_SLOW_TOGGLE_CYCLES) == 0U) { bsp_led_toggle(); }
            break;
        case SYS_STATE_DEGRADED:
            if ((cycle % LED_FAST_TOGGLE_CYCLES) == 0U) { bsp_led_toggle(); }
            break;
        case SYS_STATE_FAULT:
        default:
            bsp_led_set(true);   /* solid on */
            break;
    }
}

/* -------------------------------------------------------------- task */
void task_health(void *arg)
{
    (void)arg;
    bool     cond[FAULT_COUNT];
    uint32_t cycle = 0U;
    uint32_t status_count = 0U;
    uint32_t critical_since = 0U;
    bool     critical_active = false;
    uint32_t last_status_ms;
    uint32_t last_processed;

    fm_init(&s_fm, fm_default_defs());
    health_eval_init(&s_eval);
    health_thresholds_default(&s_thr);

    const uint32_t start_ms = app_now_ms();
    for (uint32_t i = 0U; i < (uint32_t)TASK_ID_COUNT; i++)
    {
        hb_monitor_init(&s_aux_hb[i], ctr_get(&g_sys.heartbeat[i]), start_ms);
    }
    last_status_ms = start_ms;
    last_processed = ctr_get(&g_sys.samples_processed);

#if CFG_ENABLE_IWDG
    bsp_watchdog_start((uint8_t)CFG_IWDG_PRESCALER_DIV32, (uint16_t)CFG_IWDG_RELOAD);
#endif
    send_info();

    TickType_t last_wake = xTaskGetTickCount();

    for (;;)
    {
        (void)xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(CFG_HEALTH_PERIOD_MS));
        ctr_inc(&g_sys.heartbeat[TASK_ID_HEALTH]);
        const uint32_t now_ms = app_now_ms();
        cycle++;

        /* Commands from the comm RX task (non-blocking check). */
        uint32_t notified = 0U;
        if (xTaskNotifyWait(0U, UINT32_MAX, &notified, 0U) == pdTRUE)
        {
            if ((notified & HEALTH_NOTIFY_CLEAR_HISTORY) != 0U)
            {
                fm_clear_history(&s_fm);
            }
        }

        /* ---- start-up grace: no fault evaluation, watchdog still served ---- */
        if ((uint32_t)(now_ms - start_ms) < CFG_STARTUP_GRACE_MS)
        {
            (void)heartbeat_mask(now_ms);
#if CFG_ENABLE_IWDG
            bsp_watchdog_refresh();
#endif
            continue;
        }

        /* ---- detection ---- */
        const health_inputs_t in = {
            .now_ms               = now_ms,
            .sensor_ready         = (ctr_get(&g_sys.sensor_init_failed) == 0U),
            .i2c_consec_fail      = ctr_get(&g_sys.i2c_consec_fail),
            .data_invalid_consec  = ctr_get(&g_sys.data_invalid_consec),
            .last_valid_sample_ms = ctr_get(&g_sys.last_valid_sample_ms),
            .acq_heartbeat        = ctr_get(&g_sys.heartbeat[TASK_ID_ACQ]),
            .uart_invalid_total   = sys_uart_invalid_total(),
            .queue_drops_total    = ctr_get(&g_sys.queue_drops),
            .diag_fail_total      = ctr_get(&g_sys.diag_queue_drops) + ctr_get(&g_sys.diag_tx_fail),
        };
        health_eval(&s_eval, &s_thr, &in, cond);

        /* ---- fault manager ---- */
        for (uint32_t i = 0U; i < (uint32_t)FAULT_COUNT; i++)
        {
            const fault_code_t code = (fault_code_t)i;
            const fm_event_t evt = fm_update(&s_fm, code, cond[i], now_ms);
            if (evt == FM_EVT_NONE)
            {
                continue;
            }
            if (evt == FM_EVT_SET)
            {
                /* Detection latency: time from the last good event to the
                 * moment the fault was raised. */
                if (code == FAULT_SAMPLE_STALE)
                {
                    ctr_max(&g_sys.fault_latency_max_ms, now_ms - in.last_valid_sample_ms);
                }
                else if (code == FAULT_ACQ_HEARTBEAT_FAIL)
                {
                    ctr_max(&g_sys.fault_latency_max_ms,
                            health_eval_heartbeat_age(&s_eval, now_ms));
                }
                else
                {
                    /* latency for counter-based faults is one health period */
                }
            }
            send_fault_event(code, evt, now_ms);
        }
        ctr_set(&g_sys.active_faults, fm_active_mask(&s_fm));

        const system_state_t sys_state = fm_system_state(&s_fm);
        update_led(sys_state, cycle);

        /* ---- watchdog ---- */
        const uint8_t hb_mask = heartbeat_mask(now_ms);
        const uint8_t all_tasks = (uint8_t)((1U << (uint32_t)TASK_ID_COUNT) - 1U);
        if (sys_state == SYS_STATE_FAULT)
        {
            if (!critical_active)
            {
                critical_active = true;
                critical_since = now_ms;
            }
        }
        else
        {
            critical_active = false;
        }
        const bool critical_expired = critical_active &&
            ((uint32_t)(now_ms - critical_since) >= CFG_CRITICAL_RESET_DELAY_MS);

        /* The ACQ bit is excluded here: a stalled acquisition task is
         * handled through ACQ_HEARTBEAT_FAIL and critical_expired, which
         * gives the fault a chance to be reported before the reset. */
        const uint8_t required = (uint8_t)(all_tasks & ~(1U << (uint32_t)TASK_ID_ACQ));
        if (((hb_mask & required) == required) && !critical_expired)
        {
#if CFG_ENABLE_IWDG
            bsp_watchdog_refresh();
#endif
        }

        /* ---- periodic reports ---- */
        if ((cycle % STATUS_CYCLES) == 0U)
        {
            const uint32_t processed = ctr_get(&g_sys.samples_processed);
            send_status(now_ms, hb_mask);
            send_timing(processed - last_processed, now_ms - last_status_ms);
            last_processed = processed;
            last_status_ms = now_ms;

            status_count++;
            if ((status_count % CFG_INFO_EVERY_N_STATUS) == 0U)
            {
                send_info();
            }
        }
    }
}
