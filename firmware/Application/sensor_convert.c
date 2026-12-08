/**
 * @file    sensor_convert.c
 * @brief   Raw / physical / wire conversions. See sensor_convert.h.
 */
#include "sensor_convert.h"

#include <math.h>
#include <stddef.h>

#define TEMP_LSB_PER_C   (340.0f)
#define TEMP_OFFSET_C    (36.53f)
#define RAW_MAX          (32767)
#define RAW_MIN          (-32768)

float conv_accel_lsb_per_g(uint8_t afs_sel)
{
    static const float table[4] = { 16384.0f, 8192.0f, 4096.0f, 2048.0f };
    return (afs_sel < 4U) ? table[afs_sel] : 0.0f;
}

float conv_gyro_lsb_per_dps(uint8_t fs_sel)
{
    static const float table[4] = { 131.0f, 65.5f, 32.8f, 16.4f };
    return (fs_sel < 4U) ? table[fs_sel] : 0.0f;
}

bool conv_raw_to_phys(const int16_t raw[RAW_COUNT], uint8_t afs_sel,
                      uint8_t fs_sel, sensor_phys_t *out)
{
    const float a_lsb = conv_accel_lsb_per_g(afs_sel);
    const float g_lsb = conv_gyro_lsb_per_dps(fs_sel);

    if ((raw == NULL) || (out == NULL) || (a_lsb <= 0.0f) || (g_lsb <= 0.0f))
    {
        return false;
    }

    out->accel_g[0]  = (float)raw[RAW_AX] / a_lsb;
    out->accel_g[1]  = (float)raw[RAW_AY] / a_lsb;
    out->accel_g[2]  = (float)raw[RAW_AZ] / a_lsb;
    out->gyro_dps[0] = (float)raw[RAW_GX] / g_lsb;
    out->gyro_dps[1] = (float)raw[RAW_GY] / g_lsb;
    out->gyro_dps[2] = (float)raw[RAW_GZ] / g_lsb;
    out->temp_c      = ((float)raw[RAW_TEMP] / TEMP_LSB_PER_C) + TEMP_OFFSET_C;
    return true;
}

bool conv_raw_saturated(const int16_t raw[RAW_COUNT])
{
    static const uint8_t channels[6] = { RAW_AX, RAW_AY, RAW_AZ, RAW_GX, RAW_GY, RAW_GZ };

    if (raw == NULL)
    {
        return false;
    }
    for (uint8_t i = 0U; i < 6U; i++)
    {
        const int16_t v = raw[channels[i]];
        if ((v == RAW_MAX) || (v == RAW_MIN))
        {
            return true;
        }
    }
    return false;
}

int16_t conv_be16_to_i16(uint8_t hi, uint8_t lo)
{
    const uint16_t u = (uint16_t)((uint16_t)((uint16_t)hi << 8) | (uint16_t)lo);
    return (u >= 0x8000U) ? (int16_t)((int32_t)u - 65536) : (int16_t)u;
}

int16_t conv_to_i16_sat(float value, float scale)
{
    const float scaled = value * scale;

    if (isnan(scaled))
    {
        return 0;
    }
    if (scaled >= (float)RAW_MAX)
    {
        return (int16_t)RAW_MAX;
    }
    if (scaled <= (float)RAW_MIN)
    {
        return (int16_t)RAW_MIN;
    }
    return (int16_t)lroundf(scaled);
}
