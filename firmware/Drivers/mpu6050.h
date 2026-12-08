/**
 * @file    mpu6050.h
 * @brief   InvenSense MPU-6050 6-axis IMU driver (accelerometer + gyroscope).
 *
 * References:
 *   [RM] MPU-6000/MPU-6050 Register Map and Descriptions, RM-MPU-6000A-00 r4.2
 *   [PS] MPU-6000/MPU-6050 Product Specification, PS-MPU-6000A-00 r3.4
 *
 * I2C address: 0b110100X, X = AD0 pin -> 0x68 (AD0 low, GY-521 default) or
 * 0x69. WHO_AM_I (0x75) returns 0x68 regardless of AD0 [RM 4.32].
 *
 * Register configuration written by mpu6050_init():
 *   PWR_MGMT_1   0x6B <- 0x80  DEVICE_RESET, then wait CFG_MPU_RESET_DELAY_MS
 *   PWR_MGMT_1   0x6B <- 0x01  SLEEP=0, CLKSEL=1 (PLL, X gyro ref) [RM 4.28]
 *   SMPLRT_DIV   0x19 <- div   rate = 1 kHz / (1 + div) with DLPF on [RM 4.2]
 *   CONFIG       0x1A <- dlpf  DLPF_CFG bits 2:0 [RM 4.3]
 *   GYRO_CONFIG  0x1B <- fs<<3 FS_SEL bits 4:3 [RM 4.4]
 *   ACCEL_CONFIG 0x1C <- afs<<3 AFS_SEL bits 4:3 [RM 4.5]
 * Every configuration register is read back and compared after writing.
 *
 * Data: one 14-byte burst read from ACCEL_XOUT_H (0x3B) returns accel X/Y/Z,
 * temperature and gyro X/Y/Z as big-endian int16 [RM 4.17-4.19]. A burst
 * read keeps all channels from the same internal sample.
 *
 * The driver never loops unboundedly: every bus access has the bus layer's
 * timeout and the only wait is the fixed reset delay.
 */
#ifndef MPU6050_H
#define MPU6050_H

#include <stdbool.h>
#include <stdint.h>

#include "i2c_bus.h"
#include "sensor_types.h"

#define MPU_REG_SMPLRT_DIV     (0x19U)
#define MPU_REG_CONFIG         (0x1AU)
#define MPU_REG_GYRO_CONFIG    (0x1BU)
#define MPU_REG_ACCEL_CONFIG   (0x1CU)
#define MPU_REG_ACCEL_XOUT_H   (0x3BU)
#define MPU_REG_PWR_MGMT_1     (0x6BU)
#define MPU_REG_WHO_AM_I       (0x75U)

#define MPU_WHO_AM_I_VALUE     (0x68U)
#define MPU_PWR1_DEVICE_RESET  (0x80U)
#define MPU_PWR1_CLKSEL_PLL_X  (0x01U)
#define MPU_BURST_LEN          (14U)

typedef enum
{
    MPU_OK = 0,
    MPU_ERR_BUS,        /**< I2C transaction failed                   */
    MPU_ERR_WHOAMI,     /**< device answered but is not an MPU-6050   */
    MPU_ERR_VERIFY,     /**< configuration read-back mismatch         */
    MPU_ERR_NOT_READY,  /**< read attempted before successful init    */
    MPU_ERR_PARAM
} mpu_status_t;

typedef struct
{
    uint8_t  addr7;
    uint8_t  smplrt_div;
    uint8_t  dlpf_cfg;      /* 0..6 */
    uint8_t  gyro_fs_sel;   /* 0..3 */
    uint8_t  accel_afs_sel; /* 0..3 */
    uint32_t reset_delay_ms;
} mpu6050_config_t;

typedef struct
{
    const i2c_bus_t *bus;
    mpu6050_config_t cfg;
    bool             ready;
    uint8_t          who_am_i;   /**< last value read, 0 if never read */
} mpu6050_t;

void mpu6050_config_default(mpu6050_config_t *cfg);

/** Reset, configure and verify the sensor. Sets dev->ready on success. */
mpu_status_t mpu6050_init(mpu6050_t *dev, const i2c_bus_t *bus,
                          const mpu6050_config_t *cfg);

/** Burst-read all seven channels in register order (AX AY AZ T GX GY GZ).
 *  A failed read does not clear dev->ready: readiness is only cleared by
 *  mpu6050_mark_not_ready(), so a single bus glitch does not force a full
 *  re-initialisation. */
mpu_status_t mpu6050_read_raw(mpu6050_t *dev, int16_t raw[RAW_COUNT]);

/** Force re-initialisation on the next attempt (used after bus recovery). */
void mpu6050_mark_not_ready(mpu6050_t *dev);

#endif /* MPU6050_H */
