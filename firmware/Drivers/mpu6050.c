/**
 * @file    mpu6050.c
 * @brief   MPU-6050 driver. See mpu6050.h for register details.
 */
#include "mpu6050.h"

#include <stddef.h>

#include "app_config.h"
#include "sensor_convert.h"

#define FS_FIELD_SHIFT   (3U)
#define FS_FIELD_MAX     (3U)
#define DLPF_MAX         (6U)

void mpu6050_config_default(mpu6050_config_t *cfg)
{
    if (cfg == NULL)
    {
        return;
    }
    cfg->addr7          = (uint8_t)CFG_MPU_I2C_ADDR_7BIT;
    cfg->smplrt_div     = (uint8_t)CFG_MPU_SMPLRT_DIV;
    cfg->dlpf_cfg       = (uint8_t)CFG_MPU_DLPF_CFG;
    cfg->gyro_fs_sel    = (uint8_t)CFG_MPU_GYRO_FS_SEL;
    cfg->accel_afs_sel  = (uint8_t)CFG_MPU_ACCEL_AFS_SEL;
    cfg->reset_delay_ms = CFG_MPU_RESET_DELAY_MS;
}

static mpu_status_t write_reg(const mpu6050_t *dev, uint8_t reg, uint8_t value)
{
    return (dev->bus->write_reg(dev->bus->ctx, dev->cfg.addr7, reg, value) == I2C_OK)
               ? MPU_OK : MPU_ERR_BUS;
}

static mpu_status_t read_reg(const mpu6050_t *dev, uint8_t reg, uint8_t *value)
{
    return (dev->bus->read_regs(dev->bus->ctx, dev->cfg.addr7, reg, value, 1U) == I2C_OK)
               ? MPU_OK : MPU_ERR_BUS;
}

static mpu_status_t write_verify(const mpu6050_t *dev, uint8_t reg, uint8_t value)
{
    uint8_t readback = 0U;
    mpu_status_t st = write_reg(dev, reg, value);
    if (st == MPU_OK)
    {
        st = read_reg(dev, reg, &readback);
    }
    if ((st == MPU_OK) && (readback != value))
    {
        st = MPU_ERR_VERIFY;
    }
    return st;
}

mpu_status_t mpu6050_init(mpu6050_t *dev, const i2c_bus_t *bus,
                          const mpu6050_config_t *cfg)
{
    if ((dev == NULL) || (bus == NULL) || (cfg == NULL) ||
        (bus->read_regs == NULL) || (bus->write_reg == NULL) || (bus->delay_ms == NULL) ||
        (cfg->gyro_fs_sel > FS_FIELD_MAX) || (cfg->accel_afs_sel > FS_FIELD_MAX) ||
        (cfg->dlpf_cfg > DLPF_MAX))
    {
        return MPU_ERR_PARAM;
    }

    dev->bus = bus;
    dev->cfg = *cfg;
    dev->ready = false;

    uint8_t who = 0U;
    mpu_status_t st = read_reg(dev, MPU_REG_WHO_AM_I, &who);
    if (st != MPU_OK)
    {
        return st;
    }
    dev->who_am_i = who;
    if (who != MPU_WHO_AM_I_VALUE)
    {
        /* Many "GY-521" boards carry an MPU-6500 (0x70) or other part with a
         * different register set. Refuse rather than misinterpret data. */
        return MPU_ERR_WHOAMI;
    }

    st = write_reg(dev, MPU_REG_PWR_MGMT_1, MPU_PWR1_DEVICE_RESET);
    if (st != MPU_OK)
    {
        return st;
    }
    bus->delay_ms(bus->ctx, cfg->reset_delay_ms);

    /* Wake from sleep (reset leaves SLEEP=1) and select the gyro PLL clock,
     * which the datasheet recommends over the internal 8 MHz oscillator. */
    st = write_verify(dev, MPU_REG_PWR_MGMT_1, MPU_PWR1_CLKSEL_PLL_X);
    if (st == MPU_OK) { st = write_verify(dev, MPU_REG_SMPLRT_DIV, cfg->smplrt_div); }
    if (st == MPU_OK) { st = write_verify(dev, MPU_REG_CONFIG, cfg->dlpf_cfg); }
    if (st == MPU_OK)
    {
        st = write_verify(dev, MPU_REG_GYRO_CONFIG,
                          (uint8_t)(cfg->gyro_fs_sel << FS_FIELD_SHIFT));
    }
    if (st == MPU_OK)
    {
        st = write_verify(dev, MPU_REG_ACCEL_CONFIG,
                          (uint8_t)(cfg->accel_afs_sel << FS_FIELD_SHIFT));
    }

    dev->ready = (st == MPU_OK);
    return st;
}

mpu_status_t mpu6050_read_raw(mpu6050_t *dev, int16_t raw[RAW_COUNT])
{
    uint8_t buf[MPU_BURST_LEN];

    if ((dev == NULL) || (raw == NULL) || (dev->bus == NULL))
    {
        return MPU_ERR_PARAM;
    }
    if (!dev->ready)
    {
        return MPU_ERR_NOT_READY;
    }
    if (dev->bus->read_regs(dev->bus->ctx, dev->cfg.addr7, MPU_REG_ACCEL_XOUT_H,
                            buf, MPU_BURST_LEN) != I2C_OK)
    {
        return MPU_ERR_BUS;
    }
    for (uint8_t i = 0U; i < RAW_COUNT; i++)
    {
        raw[i] = conv_be16_to_i16(buf[2U * i], buf[(2U * i) + 1U]);
    }
    return MPU_OK;
}

void mpu6050_mark_not_ready(mpu6050_t *dev)
{
    if (dev != NULL)
    {
        dev->ready = false;
    }
}
