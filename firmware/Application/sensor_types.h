/**
 * @file    sensor_types.h
 * @brief   Sample representation shared by acquisition, validation and
 *          processing. No HAL / RTOS dependencies.
 */
#ifndef SENSOR_TYPES_H
#define SENSOR_TYPES_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    SRC_PHYSICAL  = 0,   /**< MPU-6050 over I2C                     */
    SRC_SIMULATED = 1,   /**< SIM_SENSOR frames from the PC         */
    SRC_COUNT
} data_source_t;

/** Index of each channel in the raw burst read (register order). */
enum
{
    RAW_AX = 0, RAW_AY, RAW_AZ, RAW_TEMP, RAW_GX, RAW_GY, RAW_GZ, RAW_COUNT
};

/** Measurement in physical units. */
typedef struct
{
    float accel_g[3];
    float gyro_dps[3];
    float temp_c;
} sensor_phys_t;

/** One sample as it travels through the sample queue. */
typedef struct
{
    uint32_t      tick_ms;        /**< RTOS tick when acquired / received   */
    uint16_t      seq;            /**< per-source sample sequence number    */
    uint8_t       source;         /**< data_source_t                        */
    bool          has_raw;        /**< raw[] valid (physical source only)   */
    bool          raw_saturated;  /**< any accel/gyro channel at full scale */
    int16_t       raw[RAW_COUNT];
    sensor_phys_t phys;
} sensor_sample_t;

#endif /* SENSOR_TYPES_H */
