/**
 * @file    processing.c
 * @brief   Calibration, filtering and attitude estimation. See processing.h.
 *
 * All arithmetic is single precision with explicit 'f' literals: the
 * Cortex-M3 has no FPU, and an accidental double promotion would cost an
 * order of magnitude more cycles (-Wdouble-promotion catches these).
 */
#include "processing.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "app_config.h"

#define RAD_TO_DEG   (57.2957795f)
#define MS_TO_S      (0.001f)

void proc_config_default(proc_config_t *cfg)
{
    if (cfg == NULL)
    {
        return;
    }
    cfg->lpf_alpha_accel    = CFG_LPF_ALPHA_ACCEL;
    cfg->lpf_alpha_gyro     = CFG_LPF_ALPHA_GYRO;
    cfg->comp_k             = CFG_COMP_FILTER_K;
    cfg->accel_trust_min_g  = CFG_ACCEL_TRUST_MIN_G;
    cfg->accel_trust_max_g  = CFG_ACCEL_TRUST_MAX_G;
    cfg->max_dt_ms          = CFG_MAX_INTEGRATION_DT_MS;
    cfg->cal_samples        = (uint16_t)CFG_CAL_SAMPLES;
    cfg->cal_max_spread_dps = CFG_CAL_MAX_GYRO_SPREAD_DPS;
    cfg->cal_accel_tol_g    = CFG_CAL_ACCEL_TOL_G;
    cfg->cal_max_attempts   = (uint8_t)CFG_CAL_MAX_ATTEMPTS;
}

static void cal_reset_accumulators(proc_state_t *st)
{
    st->cal_count = 0U;
    for (uint8_t i = 0U; i < 3U; i++)
    {
        st->cal_sum[i] = 0.0f;
        st->cal_min[i] = 0.0f;
        st->cal_max[i] = 0.0f;
    }
}

void proc_init(proc_state_t *st, const proc_config_t *cfg)
{
    if ((st == NULL) || (cfg == NULL))
    {
        return;
    }
    (void)memset(st, 0, sizeof(*st));
    st->cfg = *cfg;
    st->cal_state = (cfg->cal_samples == 0U) ? CAL_FAILED : CAL_IN_PROGRESS;
    cal_reset_accumulators(st);
}

float proc_wrap_deg(float deg)
{
    if (!isfinite(deg))
    {
        return 0.0f;
    }
    float w = fmodf(deg, 360.0f);          /* (-360, 360) */
    if (w > 180.0f)
    {
        w -= 360.0f;
    }
    else if (w <= -180.0f)
    {
        w += 360.0f;
    }
    else
    {
        /* already in range */
    }
    return w;
}

static float accel_magnitude(const float a[3])
{
    return sqrtf((a[0] * a[0]) + (a[1] * a[1]) + (a[2] * a[2]));
}

/* Interrupted attempt: count it and give up after the configured limit. */
static void cal_interrupt(proc_state_t *st)
{
    if (st->cal_count > 0U)
    {
        st->cal_attempts++;
        if (st->cal_attempts >= st->cfg.cal_max_attempts)
        {
            st->cal_state = CAL_FAILED;
            for (uint8_t i = 0U; i < 3U; i++)
            {
                st->bias_dps[i] = 0.0f;
            }
        }
    }
    cal_reset_accumulators(st);
}

static void calibrate(proc_state_t *st, const sensor_phys_t *in)
{
    const float amag = accel_magnitude(in->accel_g);

    if (fabsf(amag - 1.0f) > st->cfg.cal_accel_tol_g)
    {
        cal_interrupt(st);
        return;
    }

    bool spread_ok = true;
    for (uint8_t i = 0U; i < 3U; i++)
    {
        const float g = in->gyro_dps[i];
        if (st->cal_count == 0U)
        {
            st->cal_min[i] = g;
            st->cal_max[i] = g;
        }
        else
        {
            st->cal_min[i] = fminf(st->cal_min[i], g);
            st->cal_max[i] = fmaxf(st->cal_max[i], g);
        }
        st->cal_sum[i] += g;
        if ((st->cal_max[i] - st->cal_min[i]) > st->cfg.cal_max_spread_dps)
        {
            spread_ok = false;
        }
    }

    if (!spread_ok)
    {
        /* This sample is part of the interrupted attempt. */
        st->cal_count++;
        cal_interrupt(st);
        return;
    }

    st->cal_count++;
    if (st->cal_count >= st->cfg.cal_samples)
    {
        for (uint8_t i = 0U; i < 3U; i++)
        {
            st->bias_dps[i] = st->cal_sum[i] / (float)st->cal_count;
        }
        st->cal_state = CAL_DONE;
    }
}

static void lowpass(float *y, float x, float alpha)
{
    *y += alpha * (x - *y);
}

static void fill_output(const proc_state_t *st, proc_output_t *out, uint16_t flags)
{
    for (uint8_t i = 0U; i < 3U; i++)
    {
        out->accel_g[i]  = st->accel_f[i];
        out->gyro_dps[i] = st->gyro_f[i];
    }
    out->roll_deg  = st->roll_deg;
    out->pitch_deg = st->pitch_deg;

    if (st->cal_state == CAL_IN_PROGRESS)
    {
        flags |= PROC_F_CALIBRATING;
    }
    else if (st->cal_state == CAL_FAILED)
    {
        flags |= PROC_F_BIAS_UNCALIBRATED;
    }
    else
    {
        /* calibrated */
    }
    out->flags = flags;
}

void proc_step(proc_state_t *st, const sensor_phys_t *in, uint32_t tick_ms,
               proc_output_t *out)
{
    uint16_t flags = 0U;

    if ((st == NULL) || (in == NULL) || (out == NULL))
    {
        return;
    }

    if (st->cal_state == CAL_IN_PROGRESS)
    {
        calibrate(st, in);
    }

    /* Bias-corrected gyro (bias is 0 until calibration completes). */
    float gyro_c[3];
    for (uint8_t i = 0U; i < 3U; i++)
    {
        gyro_c[i] = in->gyro_dps[i] - st->bias_dps[i];
    }

    /* Low-pass filters; seed with the first sample to avoid a start-up
     * transient from zero. */
    if (!st->filt_init)
    {
        for (uint8_t i = 0U; i < 3U; i++)
        {
            st->accel_f[i] = in->accel_g[i];
            st->gyro_f[i]  = gyro_c[i];
        }
        st->filt_init = true;
    }
    else
    {
        for (uint8_t i = 0U; i < 3U; i++)
        {
            lowpass(&st->accel_f[i], in->accel_g[i], st->cfg.lpf_alpha_accel);
            lowpass(&st->gyro_f[i],  gyro_c[i],      st->cfg.lpf_alpha_gyro);
        }
    }

    /* Accelerometer attitude (gravity reference). atan2f(0,0) is defined
     * as 0 by C99 so there is no division by zero here. */
    const float ax = st->accel_f[0];
    const float ay = st->accel_f[1];
    const float az = st->accel_f[2];
    const float amag = accel_magnitude(st->accel_f);
    const bool  accel_trusted = (amag >= st->cfg.accel_trust_min_g) &&
                                (amag <= st->cfg.accel_trust_max_g);
    const float acc_roll  = atan2f(ay, az) * RAD_TO_DEG;
    const float acc_pitch = atan2f(-ax, sqrtf((ay * ay) + (az * az))) * RAD_TO_DEG;

    if (!accel_trusted)
    {
        flags |= PROC_F_ACCEL_REJECTED;
    }

    const uint32_t dt_ms = (uint32_t)(tick_ms - st->last_tick_ms);  /* wrap-safe */
    const bool need_init = (!st->att_init) || (dt_ms > st->cfg.max_dt_ms);

    if (need_init)
    {
        if (accel_trusted)
        {
            st->roll_deg  = acc_roll;
            st->pitch_deg = acc_pitch;
            st->att_init  = true;
        }
        else
        {
            /* Cannot initialise without a gravity reference. */
            st->att_init = false;
        }
    }
    else if (dt_ms > 0U)
    {
        /* Integrate unfiltered (bias-corrected) rates: the LPF would add lag
         * to the propagation step. */
        const float dt_s = (float)dt_ms * MS_TO_S;
        const float pred_roll  = st->roll_deg  + (gyro_c[0] * dt_s);
        const float pred_pitch = st->pitch_deg + (gyro_c[1] * dt_s);

        if (accel_trusted)
        {
            const float w = 1.0f - st->cfg.comp_k;
            /* Correct along the shortest arc so +179 / -179 do not fight. */
            st->roll_deg  = pred_roll  + (w * proc_wrap_deg(acc_roll - pred_roll));
            st->pitch_deg = pred_pitch + (w * (acc_pitch - pred_pitch));
        }
        else
        {
            st->roll_deg  = pred_roll;
            st->pitch_deg = pred_pitch;
        }
        st->roll_deg  = proc_wrap_deg(st->roll_deg);
        st->pitch_deg = fmaxf(-90.0f, fminf(90.0f, st->pitch_deg));
    }
    else
    {
        /* dt == 0: two samples in the same tick (possible with a fast
         * simulated stream). Nothing to integrate; keep the estimate. */
    }

    st->last_tick_ms = tick_ms;

    if (st->att_init && isfinite(st->roll_deg) && isfinite(st->pitch_deg))
    {
        flags |= PROC_F_ATTITUDE_VALID;
    }
    fill_output(st, out, flags);
}

void proc_mark_invalid(const proc_state_t *st, proc_output_t *out)
{
    if ((st == NULL) || (out == NULL))
    {
        return;
    }
    fill_output(st, out, 0U);
}
