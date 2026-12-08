/**
 * @file    processing.h
 * @brief   Gyro bias calibration, low-pass filtering and roll/pitch
 *          estimation with a complementary filter.
 *
 * Assumptions and limitations (also in docs/software_design.md):
 *  - Roll/pitch only. A 6-axis IMU has no magnetometer, so heading (yaw) is
 *    unobservable and is NOT estimated; integrated yaw would drift without
 *    bound. This is not an inertial navigation solution.
 *  - The accelerometer is treated as measuring gravity. During sustained
 *    linear acceleration this is wrong; samples with |a| outside
 *    [CFG_ACCEL_TRUST_MIN_G, CFG_ACCEL_TRUST_MAX_G] are excluded from the
 *    correction and the estimate coasts on the gyro.
 *  - Gyro rates are integrated directly into roll/pitch (small-angle
 *    approximation). Euler-rate coupling is ignored, so accuracy degrades for
 *    combined large roll and pitch angles.
 *  - Roll is singular near pitch = +/-90 deg (gimbal lock).
 *  - Bias calibration requires the unit to be stationary at start-up.
 *  - Temperature drift of the gyro bias is not compensated.
 *
 * Pure C, no RTOS dependency: unit-tested on the host.
 */
#ifndef PROCESSING_H
#define PROCESSING_H

#include <stdbool.h>
#include <stdint.h>

#include "sensor_types.h"

/* Output flags */
#define PROC_F_ATTITUDE_VALID    (1U << 0)
#define PROC_F_CALIBRATING       (1U << 1)
#define PROC_F_BIAS_UNCALIBRATED (1U << 2)
#define PROC_F_ACCEL_REJECTED    (1U << 3)

typedef struct
{
    float    lpf_alpha_accel;
    float    lpf_alpha_gyro;
    float    comp_k;
    float    accel_trust_min_g;
    float    accel_trust_max_g;
    uint32_t max_dt_ms;
    uint16_t cal_samples;
    float    cal_max_spread_dps;
    float    cal_accel_tol_g;
    uint8_t  cal_max_attempts;
} proc_config_t;

typedef enum
{
    CAL_IN_PROGRESS = 0,
    CAL_DONE,
    CAL_FAILED
} cal_state_t;

typedef struct
{
    proc_config_t cfg;

    /* calibration */
    cal_state_t cal_state;
    uint16_t    cal_count;
    uint8_t     cal_attempts;
    float       cal_sum[3];
    float       cal_min[3];
    float       cal_max[3];
    float       bias_dps[3];

    /* filters */
    bool        filt_init;
    float       accel_f[3];
    float       gyro_f[3];

    /* attitude */
    bool        att_init;
    float       roll_deg;
    float       pitch_deg;
    uint32_t    last_tick_ms;
} proc_state_t;

typedef struct
{
    float    accel_g[3];     /**< low-pass filtered                      */
    float    gyro_dps[3];    /**< bias-corrected, low-pass filtered      */
    float    roll_deg;
    float    pitch_deg;
    uint16_t flags;          /**< PROC_F_* */
} proc_output_t;

void proc_config_default(proc_config_t *cfg);
void proc_init(proc_state_t *st, const proc_config_t *cfg);

/** Process one *valid* sample. */
void proc_step(proc_state_t *st, const sensor_phys_t *in, uint32_t tick_ms,
               proc_output_t *out);

/** Report an invalid sample: state is not updated, output is the last
 *  estimate with PROC_F_ATTITUDE_VALID cleared. */
void proc_mark_invalid(const proc_state_t *st, proc_output_t *out);

/** Wrap an angle to (-180, 180]. Exposed for tests. */
float proc_wrap_deg(float deg);

#endif /* PROCESSING_H */
