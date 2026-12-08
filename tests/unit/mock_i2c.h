/**
 * @file    mock_i2c.h
 * @brief   Register-file mock of an I2C device for host tests of drivers.
 *
 * Emulates a 256-register device: reads return the register file, writes
 * store into it. Failures, address mismatch and read-back corruption can be
 * scripted to exercise driver error paths reproducibly.
 */
#ifndef MOCK_I2C_H
#define MOCK_I2C_H

#include <stdbool.h>
#include <stdint.h>

#include "i2c_bus.h"

typedef struct
{
    uint8_t      addr7;            /**< address the device answers on      */
    uint8_t      regs[256];
    i2c_status_t force_status;     /**< != I2C_OK: every access fails      */
    int          fail_after;       /**< fail accesses after this many (-1 off) */
    int          access_count;
    uint8_t      corrupt_reg;      /**< register whose writes are ignored  */
    bool         corrupt_enabled;
    uint32_t     total_delay_ms;
    int          writes;
    uint8_t      last_write_reg;
    uint8_t      last_write_val;
    uint8_t      write_log_reg[32];
    uint8_t      write_log_val[32];
} mock_i2c_t;

void      mock_i2c_init(mock_i2c_t *m, uint8_t addr7);
i2c_bus_t mock_i2c_bus(mock_i2c_t *m);

#endif /* MOCK_I2C_H */
