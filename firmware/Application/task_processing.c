/**
 * @file    task_processing.c
 * @brief   Consumes samples: validation, processing, freshness tracking and
 *          decimated SENSOR_DATA output.
 */
#include <string.h>

#include "app_config.h"
#include "app_tasks.h"
#include "bsp_timing.h"
#include "fault_injection.h"
#include "fault_manager.h"
#include "messages.h"
#include "processing.h"
#include "sensor_convert.h"
#include "validation.h"

#define MG_PER_G     (1000.0f)
#define CDPS_PER_DPS (100.0f)
#define CC_PER_C     (100.0f)
#define CDEG_PER_DEG (100.0f)

static proc_state_t        s_proc;
static proc_config_t       s_proc_cfg;
static validation_limits_t s_limits;
static validation_state_t  s_val_state;

static uint16_t map_flags(uint16_t val_flags, uint16_t proc_flags)
{
    uint16_t f = 0U;
    if (val_flags != 0U)                              { f |= SDF_MEAS_INVALID; }
    if ((proc_flags & PROC_F_ATTITUDE_VALID) != 0U)    { f |= SDF_ATTITUDE_VALID; }
    if ((proc_flags & PROC_F_CALIBRATING) != 0U)       { f |= SDF_CALIBRATING; }
    if ((proc_flags & PROC_F_BIAS_UNCALIBRATED) != 0U) { f |= SDF_BIAS_UNCALIBRATED; }
    if ((proc_flags & PROC_F_ACCEL_REJECTED) != 0U)    { f |= SDF_ACCEL_REJECTED; }
    if ((ctr_get(&g_sys.active_faults) & (1U << (uint32_t)FAULT_SAMPLE_STALE)) != 0U)
    {
        f |= SDF_STALE;
    }
    return f;
}

static void report(const sensor_sample_t *s, const proc_output_t *out,
                   uint16_t val_flags)
{
    msg_sensor_data_t m;
    uint8_t buf[PKT_MAX_PAYLOAD];

    m.sample_seq = s->seq;
    m.tick_ms    = s->tick_ms;
    for (uint32_t i = 0U; i < 3U; i++)
    {
        /* Report the measured (unfiltered) value for an invalid sample so the
         * PC can see what was rejected; filtered values otherwise. */
        const float a = (val_flags != 0U) ? s->phys.accel_g[i]  : out->accel_g[i];
        const float g = (val_flags != 0U) ? s->phys.gyro_dps[i] : out->gyro_dps[i];
        m.accel_mg[i]  = conv_to_i16_sat(a, MG_PER_G);
        m.gyro_cdps[i] = conv_to_i16_sat(g, CDPS_PER_DPS);
    }
    m.temp_cc    = conv_to_i16_sat(s->phys.temp_c, CC_PER_C);
    m.roll_cdeg  = conv_to_i16_sat(out->roll_deg, CDEG_PER_DEG);
    m.pitch_cdeg = conv_to_i16_sat(out->pitch_deg, CDEG_PER_DEG);
    m.source     = s->source;
    m.flags      = map_flags(val_flags, out->flags);

    const uint8_t len = msg_encode_sensor_data(&m, buf);
    (void)diag_post(MSG_SENSOR_DATA, buf, len);
}

void task_processing(void *arg)
{
    (void)arg;
    sensor_sample_t s;
    proc_output_t   out;
    uint32_t        decimation = 0U;
    uint8_t         last_source = 0xFFU;

    proc_config_default(&s_proc_cfg);
    validation_limits_default(&s_limits);
    (void)memset(&out, 0, sizeof(out));

    for (;;)
    {
        /* Injected consumer stall: keep the heartbeat alive but stop reading
         * the queue, so producers fill it and QUEUE_OVERFLOW is exercised. */
        while (fi_active(FI_PROC_STALL, app_now_ms()))
        {
            ctr_inc(&g_sys.heartbeat[TASK_ID_PROC]);
            vTaskDelay(pdMS_TO_TICKS(10U));
        }

        const BaseType_t got = xQueueReceive(app_sample_queue(), &s,
                                             pdMS_TO_TICKS(CFG_TASK_LOOP_MAX_BLOCK_MS));
        ctr_inc(&g_sys.heartbeat[TASK_ID_PROC]);
        if (got != pdTRUE)
        {
            continue;
        }

        const uint32_t start_cyc = bsp_cycles_now();

        /* Samples queued before a mode switch belong to the old source. */
        if ((uint32_t)s.source != ctr_get(&g_sys.data_source))
        {
            continue;
        }
        if (s.source != last_source)
        {
            /* New source: restart calibration, filters and stuck detector. */
            proc_init(&s_proc, &s_proc_cfg);
            validation_state_init(&s_val_state);
            last_source = s.source;
        }

        ctr_inc(&g_sys.samples_processed);
        const uint16_t val_flags = validation_check(&s, &s_limits, &s_val_state);

        if (val_flags != 0U)
        {
            ctr_inc(&g_sys.invalid_samples);
            ctr_inc(&g_sys.data_invalid_consec);
            proc_mark_invalid(&s_proc, &out);
        }
        else
        {
            ctr_set(&g_sys.data_invalid_consec, 0U);
            ctr_set(&g_sys.last_valid_sample_ms, s.tick_ms);
            proc_step(&s_proc, &s.phys, s.tick_ms, &out);
        }

        decimation++;
        if ((decimation >= CFG_SENSOR_REPORT_DECIMATION) || (val_flags != 0U))
        {
            /* Invalid samples are always reported so none go unseen. */
            decimation = 0U;
            report(&s, &out, val_flags);
        }

        ctr_max(&g_sys.proc_exec_max_us, bsp_cycles_to_us(bsp_cycles_now() - start_cyc));
    }
}
