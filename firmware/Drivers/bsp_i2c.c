/**
 * @file    bsp_i2c.c
 * @brief   I2C1 driver. See bsp_i2c.h.
 */
#include "bsp_i2c.h"

#include "bsp_board.h"
#include "bsp_timing.h"
#include "stm32f1xx_hal.h"

#define RECOVERY_CLOCKS       (9U)
#define RECOVERY_HALF_US      (5U)    /* ~100 kHz while bit-banging */

static I2C_HandleTypeDef s_hi2c;
static uint32_t          s_clock_hz;

static void pins_af_od(void)
{
    GPIO_InitTypeDef gpio = { 0 };
    gpio.Pin   = BOARD_I2C_SCL_PIN | BOARD_I2C_SDA_PIN;
    gpio.Mode  = GPIO_MODE_AF_OD;
    gpio.Pull  = GPIO_NOPULL;            /* external pull-ups on GY-521 */
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(BOARD_I2C_PORT, &gpio);
}

static void pins_gpio_od(void)
{
    GPIO_InitTypeDef gpio = { 0 };
    HAL_GPIO_WritePin(BOARD_I2C_PORT, BOARD_I2C_SCL_PIN | BOARD_I2C_SDA_PIN, GPIO_PIN_SET);
    gpio.Pin   = BOARD_I2C_SCL_PIN | BOARD_I2C_SDA_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_OD;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(BOARD_I2C_PORT, &gpio);
}

/* Short busy-wait used only during bus recovery (never in normal flow). */
static void delay_us(uint32_t us)
{
    const uint32_t cycles = us * (SystemCoreClock / 1000000U);
    if (!bsp_timing_available())
    {
        /* DWT unavailable: crude loop, ~4 cycles per iteration. */
        for (volatile uint32_t i = 0U; i < (cycles / 4U); i++)
        {
        }
        return;
    }
    const uint32_t start = bsp_cycles_now();
    while ((uint32_t)(bsp_cycles_now() - start) < cycles)
    {
    }
}

static bool peripheral_init(void)
{
    __HAL_RCC_I2C1_CLK_ENABLE();

    s_hi2c.Instance             = I2C1;
    s_hi2c.Init.ClockSpeed      = s_clock_hz;
    s_hi2c.Init.DutyCycle       = I2C_DUTYCYCLE_2;
    s_hi2c.Init.OwnAddress1     = 0U;
    s_hi2c.Init.AddressingMode  = I2C_ADDRESSINGMODE_7BIT;
    s_hi2c.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
    s_hi2c.Init.OwnAddress2     = 0U;
    s_hi2c.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
    s_hi2c.Init.NoStretchMode   = I2C_NOSTRETCH_DISABLE;

    return HAL_I2C_Init(&s_hi2c) == HAL_OK;
}

bool bsp_i2c_init(uint32_t clock_hz)
{
    s_clock_hz = clock_hz;
    __HAL_RCC_GPIOB_CLK_ENABLE();
    pins_af_od();
    return peripheral_init();
}

static i2c_status_t map_status(HAL_StatusTypeDef st)
{
    if (st == HAL_OK)
    {
        return I2C_OK;
    }
    if (st == HAL_TIMEOUT)
    {
        return I2C_ERR_TIMEOUT;
    }
    if ((HAL_I2C_GetError(&s_hi2c) & HAL_I2C_ERROR_AF) != 0U)
    {
        return I2C_ERR_NACK;
    }
    return I2C_ERR_BUS;
}

i2c_status_t bsp_i2c_read_regs(uint8_t addr7, uint8_t reg, uint8_t *data,
                               uint16_t len, uint32_t timeout_ms)
{
    if ((data == NULL) || (len == 0U) || (addr7 > 0x7FU))
    {
        return I2C_ERR_PARAM;
    }
    /* HAL expects the 7-bit address shifted into bits 7:1. */
    const HAL_StatusTypeDef st = HAL_I2C_Mem_Read(&s_hi2c, (uint16_t)(addr7 << 1), reg,
                                                  I2C_MEMADD_SIZE_8BIT, data, len,
                                                  timeout_ms);
    return map_status(st);
}

i2c_status_t bsp_i2c_write_reg(uint8_t addr7, uint8_t reg, uint8_t value,
                               uint32_t timeout_ms)
{
    if (addr7 > 0x7FU)
    {
        return I2C_ERR_PARAM;
    }
    const HAL_StatusTypeDef st = HAL_I2C_Mem_Write(&s_hi2c, (uint16_t)(addr7 << 1), reg,
                                                   I2C_MEMADD_SIZE_8BIT, &value, 1U,
                                                   timeout_ms);
    return map_status(st);
}

bool bsp_i2c_bus_recover(void)
{
    (void)HAL_I2C_DeInit(&s_hi2c);
    pins_gpio_od();

    /* Clock out whatever byte a slave may be in the middle of sending. */
    for (uint32_t i = 0U; i < RECOVERY_CLOCKS; i++)
    {
        if (HAL_GPIO_ReadPin(BOARD_I2C_PORT, BOARD_I2C_SDA_PIN) == GPIO_PIN_SET)
        {
            break;
        }
        HAL_GPIO_WritePin(BOARD_I2C_PORT, BOARD_I2C_SCL_PIN, GPIO_PIN_RESET);
        delay_us(RECOVERY_HALF_US);
        HAL_GPIO_WritePin(BOARD_I2C_PORT, BOARD_I2C_SCL_PIN, GPIO_PIN_SET);
        delay_us(RECOVERY_HALF_US);
    }

    /* STOP condition: SDA rises while SCL is high. */
    HAL_GPIO_WritePin(BOARD_I2C_PORT, BOARD_I2C_SDA_PIN, GPIO_PIN_RESET);
    delay_us(RECOVERY_HALF_US);
    HAL_GPIO_WritePin(BOARD_I2C_PORT, BOARD_I2C_SCL_PIN, GPIO_PIN_SET);
    delay_us(RECOVERY_HALF_US);
    HAL_GPIO_WritePin(BOARD_I2C_PORT, BOARD_I2C_SDA_PIN, GPIO_PIN_SET);
    delay_us(RECOVERY_HALF_US);

    const bool sda_released =
        (HAL_GPIO_ReadPin(BOARD_I2C_PORT, BOARD_I2C_SDA_PIN) == GPIO_PIN_SET);

    /* Software reset clears a stuck BUSY flag in the peripheral. */
    __HAL_RCC_I2C1_CLK_ENABLE();
    I2C1->CR1 |= I2C_CR1_SWRST;
    I2C1->CR1 &= ~I2C_CR1_SWRST;

    pins_af_od();
    const bool init_ok = peripheral_init();
    return sda_released && init_ok;
}
