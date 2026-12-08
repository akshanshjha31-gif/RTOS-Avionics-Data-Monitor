/**
 * @file    validation.h
 * @brief   Sensor *measurement* validity checks.
 *
 * Communication validity (CRC, length, sequence) is handled in the Protocol
 * layer and is deliberately kept separate: a frame can be perfectly valid on
 * the wire and still carry an out-of-range measurement, and vice versa.
 */
#ifndef VALIDATION_H
#define VALIDATION_H

#include <stdbool.h>
#include <stdint.h>

#include "sensor_types.h"

/* Validation result bits (0 = valid) */
#define VAL_ACCEL_RANGE   (1U << 0)  /**< |accel| > configured range        */
#define VAL_GYRO_RANGE    (1U << 1)  /**< |gyro| > configured range         */
#define VAL_TEMP_RANGE    (1U << 2)  /**< temperature outside op. range     */
#define VAL_NOT_FINITE    (1U << 3)  /**< NaN or Inf in any channel         */
#define VAL_SATURATED     (1U << 4)  /**< raw value at full-scale rail      */
#define VAL_ALL_ZERO      (1U << 5)  /**< all six raw axes exactly zero     */
#define VAL_STUCK         (1U << 6)  /**< raw output frozen (physical only) */

typedef struct
{
    float    accel_range_g;
    float    gyro_range_dps;
    float    temp_min_c;
    float    temp_max_c;
    uint16_t stuck_count;    /**< identical samples that mean "stuck"     */
} validation_limits_t;

/** Stuck-output detector state; one per physical source. */
typedef struct
{
    bool     have_prev;
    int16_t  prev[RAW_COUNT];
    uint16_t repeat_count;
} validation_state_t;

void validation_limits_default(validation_limits_t *lim);
void validation_state_init(validation_state_t *st);

/** @return bitmask of VAL_* flags; 0 means the measurement is valid. */
uint16_t validation_check(const sensor_sample_t *s,
                          const validation_limits_t *lim,
                          validation_state_t *st);

#endif /* VALIDATION_H */
