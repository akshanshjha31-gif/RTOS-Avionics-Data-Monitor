/**
 * @file    system_clock.c
 * @brief   Clock tree setup (RM0008 section 7.2).
 *
 * Some Blue Pill clones have missing or poor crystals. Rather than hanging,
 * the firmware falls back to the internal HSI oscillator and reports the
 * clock source in the INFO message. HSI accuracy (+/-1 % at 25 degC, wider
 * over temperature) is adequate for 115200 baud UART.
 */
#include "system_clock.h"

#include "crash_record.h"
#include "stm32f1xx_hal.h"

#define INIT_STEP_CLOCK  (1U)

static HAL_StatusTypeDef configure_buses(void)
{
    RCC_ClkInitTypeDef clk = { 0 };

    clk.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                         RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV2;   /* APB1 limited to 36 MHz */
    clk.APB2CLKDivider = RCC_HCLK_DIV1;

    /* 2 wait states for 48 MHz < SYSCLK <= 72 MHz (RM0008 3.3.3). */
    return HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2);
}

clock_source_t system_clock_config(void)
{
    RCC_OscInitTypeDef osc = { 0 };

    osc.OscillatorType      = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState            = RCC_HSE_ON;
    osc.HSEPredivValue      = RCC_HSE_PREDIV_DIV1;
    osc.HSIState            = RCC_HSI_ON;
    osc.PLL.PLLState        = RCC_PLL_ON;
    osc.PLL.PLLSource       = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLMUL          = RCC_PLL_MUL9;   /* 8 MHz x 9 = 72 MHz */

    if ((HAL_RCC_OscConfig(&osc) == HAL_OK) && (configure_buses() == HAL_OK))
    {
        return CLOCK_SRC_HSE_72MHZ;
    }

    /* Fallback: HSI (8 MHz) / 2 x 16 = 64 MHz. */
    osc.OscillatorType      = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_HSE;
    osc.HSEState            = RCC_HSE_OFF;
    osc.HSIState            = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLState        = RCC_PLL_ON;
    osc.PLL.PLLSource       = RCC_PLLSOURCE_HSI_DIV2;
    osc.PLL.PLLMUL          = RCC_PLL_MUL16;

    if ((HAL_RCC_OscConfig(&osc) == HAL_OK) && (configure_buses() == HAL_OK))
    {
        return CLOCK_SRC_HSI_64MHZ;
    }

    crash_record_fatal(CRASH_INIT_FAIL, INIT_STEP_CLOCK, "clock");
}
