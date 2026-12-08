/**
 * @file    task_acquisition.c
 * @brief   50 Hz MPU-6050 acquisition task.
 *
 * Responsibilities: periodic read, timestamp + sequence number, publish to
 * the sample queue, sensor (re)initialisation and I2C bus recovery, and
 * timing instrumentation. No logging, validation or maths beyond unit
 * conversion is done here, keeping the high-priority path short.
 */
#include <string.h>

#include "app_config.h"
#include "app_tasks.h"
#include "bsp_i2c.h"
#include "bsp_timing.h"
#include "fault_injection.h"
#include "mpu6050.h"
#include "sensor_convert.h"

static mpu6050_t s_mpu;

/* ---- I2C bus adapter: the place where I2C fault injection is applied ---- */
static i2c_status_t acq_read_regs(void *ctx, uint8_t addr7, uint8_t reg,
                                  uint8_t *data, uint16_t len)
{
    (void)ctx;
    i2c_status_t st;
    if (fi_active(FI_I2C_FAIL, app_now_ms()))
    {
        st = I2C_ERR_TIMEOUT;   /* injected: bus not touched */
    }
    else
    {
        st = bsp_i2c_read_regs(addr7, reg, data, len, CFG_I2C_TIMEOUT_MS);
    }
    if (st != I2C_OK)
    {
        ctr_inc(&g_sys.i2c_errors);
    }
    return st;
}

static i2c_status_t acq_write_reg(void *ctx, uint8_t addr7, uint8_t reg, uint8_t value)
{
    (void)ctx;
    i2c_status_t st;
    if (fi_active(FI_I2C_FAIL, app_now_ms()))
    {
        st = I2C_ERR_TIMEOUT;
    }
    else
    {
        st = bsp_i2c_write_reg(addr7, reg, value, CFG_I2C_TIMEOUT_MS);
    }
    if (st != I2C_OK)
    {
        ctr_inc(&g_sys.i2c_errors);
    }
    return st;
}

static void acq_delay_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static const i2c_bus_t s_bus = { acq_read_regs, acq_write_reg, acq_delay_ms, NULL };

/* ---- helpers ------------------------------------------------------------ */
static void try_sensor_init(void)
{
    mpu6050_config_t cfg;
    mpu6050_config_default(&cfg);

    const mpu_status_t st = mpu6050_init(&s_mpu, &s_bus, &cfg);
    ctr_set(&g_sys.mpu_who_am_i, s_mpu.who_am_i);
    ctr_set(&g_sys.sensor_ready, (st == MPU_OK) ? 1U : 0U);
    ctr_set(&g_sys.sensor_init_failed, (st == MPU_OK) ? 0U : 1U);
    if (st == MPU_OK)
    {
        ctr_set(&g_sys.i2c_consec_fail, 0U);
    }
}

static void handle_read_failure(void)
{
    ctr_inc(&g_sys.i2c_consec_fail);
    if (ctr_get(&g_sys.i2c_consec_fail) == CFG_I2C_FAIL_THRESHOLD)
    {
        /* Recovery action for I2C_READ_FAIL: free the bus and force a full
         * sensor re-initialisation on the next re-init slot. */
        (void)bsp_i2c_bus_recover();
        ctr_inc(&g_sys.i2c_recoveries);
        mpu6050_mark_not_ready(&s_mpu);
        ctr_set(&g_sys.sensor_ready, 0U);
    }
}

static void publish(const int16_t raw[RAW_COUNT], uint32_t now_ms, uint16_t seq)
{
    sensor_sample_t s;
    (void)memset(&s, 0, sizeof(s));

    s.tick_ms = now_ms;
    s.seq     = seq;
    s.source  = (uint8_t)SRC_PHYSICAL;
    s.has_raw = true;
    (void)memcpy(s.raw, raw, sizeof(s.raw));
    s.raw_saturated = conv_raw_saturated(raw);
    (void)conv_raw_to_phys(raw, s_mpu.cfg.accel_afs_sel, s_mpu.cfg.gyro_fs_sel, &s.phys);

    /* Non-blocking: the acquisition period must never depend on the
     * consumer. Policy on a full queue: drop the NEWEST sample and count it
     * (QUEUE_OVERFLOW); older queued samples are kept in order. */
    if (xQueueSend(app_sample_queue(), &s, 0U) != pdTRUE)
    {
        ctr_inc(&g_sys.queue_drops);
    }
    ctr_max(&g_sys.queue_hwm, (uint32_t)uxQueueMessagesWaiting(app_sample_queue()));
}

/* ---- task --------------------------------------------------------------- */
void task_acquisition(void *arg)
{
    (void)arg;
    const TickType_t period = pdMS_TO_TICKS(CFG_ACQ_PERIOD_MS);
    uint16_t   seq = 0U;
    uint32_t   last_init_ms;
    uint32_t   prev_start_cyc = 0U;
    bool       have_prev = false;
    int16_t    raw[RAW_COUNT];

    (void)bsp_i2c_init(CFG_I2C_CLOCK_HZ);
    try_sensor_init();
    last_init_ms = app_now_ms();

    TickType_t last_wake = xTaskGetTickCount();

    for (;;)
    {
        if (xTaskDelayUntil(&last_wake, period) == pdFALSE)
        {
            /* The wake time had already passed: a deadline was missed. */
            ctr_inc(&g_sys.acq_missed_deadlines);
        }

        const uint32_t start_cyc = bsp_cycles_now();
        const uint32_t now_ms = app_now_ms();
        ctr_max(&g_sys.acq_sched_delay_max_us,
                (uint32_t)((now_ms - (uint32_t)last_wake) * 1000U) + bsp_us_since_tick());
        if (have_prev && bsp_timing_available())
        {
            const uint32_t period_us = bsp_cycles_to_us(start_cyc - prev_start_cyc);
            ctr_min(&g_sys.acq_period_min_us, period_us);
            ctr_max(&g_sys.acq_period_max_us, period_us);
        }
        prev_start_cyc = start_cyc;
        have_prev = true;

        ctr_inc(&g_sys.heartbeat[TASK_ID_ACQ]);

        /* Injected stall: emulate a hung task (no heartbeat, no samples). */
        if (fi_active(FI_ACQ_STALL, now_ms))
        {
            while (fi_active(FI_ACQ_STALL, app_now_ms()))
            {
                vTaskDelay(pdMS_TO_TICKS(10U));
            }
            last_wake = xTaskGetTickCount();
            have_prev = false;
            continue;
        }

        if (!s_mpu.ready)
        {
            if ((uint32_t)(now_ms - last_init_ms) >= CFG_SENSOR_REINIT_PERIOD_MS)
            {
                try_sensor_init();
                ctr_inc(&g_sys.heartbeat[TASK_ID_ACQ]);   /* init blocks ~100 ms */
                last_init_ms = app_now_ms();
                /* Init blocks ~100 ms; restart the period instead of
                 * firing a burst of catch-up cycles. */
                last_wake = xTaskGetTickCount();
                have_prev = false;
            }
            continue;
        }

        if (mpu6050_read_raw(&s_mpu, raw) != MPU_OK)
        {
            handle_read_failure();
            if (!s_mpu.ready)
            {
                last_init_ms = app_now_ms();
                last_wake = xTaskGetTickCount();
                have_prev = false;
            }
            continue;
        }
        ctr_set(&g_sys.i2c_consec_fail, 0U);
        ctr_inc(&g_sys.samples_acquired);

        if (fi_active(FI_SENSOR_CORRUPT, now_ms))
        {
            for (uint32_t i = 0U; i < RAW_COUNT; i++)
            {
                raw[i] = INT16_MAX;
            }
        }

        if (ctr_get(&g_sys.data_source) == (uint32_t)SRC_PHYSICAL)
        {
            publish(raw, now_ms, seq);
        }
        seq++;

        ctr_max(&g_sys.acq_exec_max_us, bsp_cycles_to_us(bsp_cycles_now() - start_cyc));
    }
}
