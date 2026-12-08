/**
 * @file    i2c_bus.h
 * @brief   Minimal I2C register-access interface used by sensor drivers.
 *
 * The MPU-6050 driver talks only to this interface, never to the HAL, so it
 * can be unit-tested on the host with a mock bus (tests/unit/mock_i2c.c) and
 * the acquisition task can insert fault injection between driver and bus.
 */
#ifndef I2C_BUS_H
#define I2C_BUS_H

#include <stdint.h>

typedef enum
{
    I2C_OK = 0,
    I2C_ERR_NACK,       /**< address or data not acknowledged           */
    I2C_ERR_TIMEOUT,    /**< transaction exceeded its timeout           */
    I2C_ERR_BUS,        /**< bus error / arbitration lost / busy        */
    I2C_ERR_PARAM       /**< invalid argument                           */
} i2c_status_t;

typedef struct
{
    i2c_status_t (*read_regs)(void *ctx, uint8_t addr7, uint8_t reg,
                              uint8_t *data, uint16_t len);
    i2c_status_t (*write_reg)(void *ctx, uint8_t addr7, uint8_t reg,
                              uint8_t value);
    void         (*delay_ms)(void *ctx, uint32_t ms);
    void         *ctx;
} i2c_bus_t;

#endif /* I2C_BUS_H */
