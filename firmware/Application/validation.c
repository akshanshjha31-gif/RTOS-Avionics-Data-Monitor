/**
 * @file    validation.c
 * @brief   Measurement validity checks. See validation.h.
 */
#include "validation.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "app_config.h"

void validation_limits_default(validation_limits_t *lim)
{
    if (lim == NULL)
    {
        return;
    }
    lim->accel_range_g  = CFG_ACCEL_RANGE_G;
    lim->gyro_range_dps = CFG_GYRO_RANGE_DPS;
    lim->temp_min_c     = CFG_TEMP_MIN_C;
    lim->temp_max_c     = CFG_TEMP_MAX_C;
    lim->stuck_count    = (uint16_t)CFG_STUCK_SAMPLE_COUNT;
}

void validation_state_init(validation_state_t *st)
{
    if (st != NULL)
    {
        (void)memset(st, 0, sizeof(*st));
    }
}

static uint16_t check_raw(const sensor_sample_t *s,
                          const validation_limits_t *lim,
                          validation_state_t *st)
{
    uint16_t flags = 0U;

    if (s->raw_saturated)
    {
        flags |= VAL_SATURATED;
    }

    if ((s->raw[RAW_AX] == 0) && (s->raw[RAW_AY] == 0) && (s->raw[RAW_AZ] == 0) &&
        (s->raw[RAW_GX] == 0) && (s->raw[RAW_GY] == 0) && (s->raw[RAW_GZ] == 0))
    {
        /* A powered-up MPU-6050 always reads ~1 g on some axis; exact zeros
         * on every axis indicate sleep mode or a bus returning 0x00. */
        flags |= VAL_ALL_ZERO;
    }

    if (st != NULL)
    {
        if (st->have_prev && (memcmp(st->prev, s->raw, sizeof(st->prev)) == 0))
        {
            if (st->repeat_count < UINT16_MAX)
            {
                st->repeat_count++;
            }
        }
        else
        {
            st->repeat_count = 0U;
        }
        (void)memcpy(st->prev, s->raw, sizeof(st->prev));
        st->have_prev = true;

        /* repeat_count counts repeats after the first occurrence */
        if ((lim->stuck_count > 0U) &&
            ((uint32_t)st->repeat_count + 1U >= (uint32_t)lim->stuck_count))
        {
            flags |= VAL_STUCK;
        }
    }
    return flags;
}

uint16_t validation_check(const sensor_sample_t *s,
                          const validation_limits_t *lim,
                          validation_state_t *st)
{
    uint16_t flags = 0U;

    if ((s == NULL) || (lim == NULL))
    {
        return VAL_NOT_FINITE;
    }

    for (uint8_t i = 0U; i < 3U; i++)
    {
        const float a = s->phys.accel_g[i];
        const float g = s->phys.gyro_dps[i];

        if (!isfinite(a) || !isfinite(g))
        {
            flags |= VAL_NOT_FINITE;
            continue;
        }
        if (fabsf(a) > lim->accel_range_g)
        {
            flags |= VAL_ACCEL_RANGE;
        }
        if (fabsf(g) > lim->gyro_range_dps)
        {
            flags |= VAL_GYRO_RANGE;
        }
    }

    if (!isfinite(s->phys.temp_c))
    {
        flags |= VAL_NOT_FINITE;
    }
    else if ((s->phys.temp_c < lim->temp_min_c) || (s->phys.temp_c > lim->temp_max_c))
    {
        flags |= VAL_TEMP_RANGE;
    }
    else
    {
        /* temperature in range */
    }

    /* Raw-domain checks only make sense for the physical sensor. Simulated
     * data from the PC is often deliberately constant, so the stuck check
     * would produce false positives there. */
    if (s->has_raw)
    {
        flags |= check_raw(s, lim, st);
    }

    return flags;
}
