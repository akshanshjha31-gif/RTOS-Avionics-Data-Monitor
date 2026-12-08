#include "mock_i2c.h"

#include <string.h>

static bool should_fail(mock_i2c_t *m, i2c_status_t *st)
{
    m->access_count++;
    if (m->force_status != I2C_OK)
    {
        *st = m->force_status;
        return true;
    }
    if ((m->fail_after >= 0) && (m->access_count > m->fail_after))
    {
        *st = I2C_ERR_TIMEOUT;
        return true;
    }
    return false;
}

static i2c_status_t mock_read(void *ctx, uint8_t addr7, uint8_t reg, uint8_t *data, uint16_t len)
{
    mock_i2c_t *m = (mock_i2c_t *)ctx;
    i2c_status_t st;
    if (should_fail(m, &st)) { return st; }
    if (addr7 != m->addr7) { return I2C_ERR_NACK; }
    for (uint16_t i = 0; i < len; i++)
    {
        data[i] = m->regs[(uint8_t)(reg + i)];   /* auto-increment */
    }
    return I2C_OK;
}

static i2c_status_t mock_write(void *ctx, uint8_t addr7, uint8_t reg, uint8_t value)
{
    mock_i2c_t *m = (mock_i2c_t *)ctx;
    i2c_status_t st;
    if (should_fail(m, &st)) { return st; }
    if (addr7 != m->addr7) { return I2C_ERR_NACK; }
    if (m->writes < 32)
    {
        m->write_log_reg[m->writes] = reg;
        m->write_log_val[m->writes] = value;
    }
    m->writes++;
    m->last_write_reg = reg;
    m->last_write_val = value;
    if (m->corrupt_enabled && (reg == m->corrupt_reg))
    {
        return I2C_OK;   /* ACKed but not stored: read-back will differ */
    }
    m->regs[reg] = value;
    /* emulate DEVICE_RESET clearing itself and setting SLEEP */
    if ((reg == 0x6B) && ((value & 0x80u) != 0u))
    {
        m->regs[0x6B] = 0x40;
    }
    return I2C_OK;
}

static void mock_delay(void *ctx, uint32_t ms)
{
    ((mock_i2c_t *)ctx)->total_delay_ms += ms;
}

void mock_i2c_init(mock_i2c_t *m, uint8_t addr7)
{
    memset(m, 0, sizeof(*m));
    m->addr7 = addr7;
    m->fail_after = -1;
    m->force_status = I2C_OK;
}

i2c_bus_t mock_i2c_bus(mock_i2c_t *m)
{
    i2c_bus_t b = { mock_read, mock_write, mock_delay, m };
    return b;
}
