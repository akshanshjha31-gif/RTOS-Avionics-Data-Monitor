/**
 * @file    bsp_i2c.h
 * @brief   I2C1 master on PB6/PB7 using the HAL in blocking mode.
 *
 * Blocking (polling) transfers are used deliberately: a 14-byte burst read
 * at 400 kHz takes ~0.45 ms, every call is bounded by CFG_I2C_TIMEOUT_MS,
 * and polling avoids the well-known fragility of the STM32F1 I2C interrupt
 * state machine. The cost is CPU time spent busy-waiting in the acquisition
 * task, which is measured and reported (acq_exec_max_us).
 *
 * Only the acquisition task uses I2C1, so no mutex is needed. If a second
 * task ever needs the bus, a mutex must be added here.
 */
#ifndef BSP_I2C_H
#define BSP_I2C_H

#include <stdbool.h>
#include <stdint.h>

#include "i2c_bus.h"

bool         bsp_i2c_init(uint32_t clock_hz);
i2c_status_t bsp_i2c_read_regs(uint8_t addr7, uint8_t reg, uint8_t *data,
                               uint16_t len, uint32_t timeout_ms);
i2c_status_t bsp_i2c_write_reg(uint8_t addr7, uint8_t reg, uint8_t value,
                               uint32_t timeout_ms);

/**
 * Recover a stuck bus: clock SCL up to 9 times to release a slave holding
 * SDA low, issue a STOP, software-reset the peripheral and re-initialise it.
 * Also clears the STM32F1 "BUSY flag stuck" condition described in the
 * device errata sheet (I2C section).
 * @return true if SDA was released and the peripheral re-initialised.
 */
bool bsp_i2c_bus_recover(void);

#endif /* BSP_I2C_H */
