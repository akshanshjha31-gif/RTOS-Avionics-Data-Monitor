/**
 * @file    sensor_convert.h
 * @brief   Conversions between raw MPU-6050 counts, physical units and the
 *          fixed-point wire representation.
 *
 * Scale factors (MPU-6000/6050 Product Specification PS-MPU-6000A-00 r3.4,
 * sections 6.1/6.2, and Register Map r4.2 section 4.18):
 *   accel  AFS_SEL 0..3 : 16384, 8192, 4096, 2048 LSB/g
 *   gyro   FS_SEL  0..3 : 131, 65.5, 32.8, 16.4 LSB/(deg/s)
 *   temp   T[degC] = raw / 340 + 36.53
 */
#ifndef SENSOR_CONVERT_H
#define SENSOR_CONVERT_H

#include <stdbool.h>
#include <stdint.h>

#include "sensor_types.h"

/** @return LSB per g for AFS_SEL (0..3), or 0 for an invalid setting. */
float conv_accel_lsb_per_g(uint8_t afs_sel);

/** @return LSB per deg/s for FS_SEL (0..3), or 0 for an invalid setting. */
float conv_gyro_lsb_per_dps(uint8_t fs_sel);

/**
 * Convert one raw burst (register order AX AY AZ T GX GY GZ).
 * @return false (and leaves @p out unchanged) if a range setting is invalid.
 */
bool conv_raw_to_phys(const int16_t raw[RAW_COUNT], uint8_t afs_sel,
                      uint8_t fs_sel, sensor_phys_t *out);

/** @return true if any accel or gyro channel is at a full-scale rail. */
bool conv_raw_saturated(const int16_t raw[RAW_COUNT]);

/** Combine big-endian register bytes into a signed 16-bit value without
 *  implementation-defined narrowing. */
int16_t conv_be16_to_i16(uint8_t hi, uint8_t lo);

/** Scale and round @p value, saturating to the int16 range. NaN maps to 0
 *  (callers flag NaN separately through validation). */
int16_t conv_to_i16_sat(float value, float scale);

#endif /* SENSOR_CONVERT_H */
