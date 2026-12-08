/**
 * @file    stm32f1xx_hal_conf.h
 * @brief   HAL module selection and oscillator values for this project.
 *
 * Derived from ST's stm32f1xx_hal_conf_template.h (HAL driver v1.1.10).
 * Only the modules actually used are enabled: RCC/FLASH for the clock tree,
 * GPIO, CORTEX (NVIC/SysTick helpers) and I2C. DMA is enabled because the
 * HAL I2C driver references the DMA handle API in its DMA transfer paths,
 * even though this project only uses blocking (polling) I2C.
 *
 * USART1, TIM4 (HAL time base) and the IWDG are driven at register level in
 * Drivers/ so that buffer ownership and ISR behaviour are fully explicit.
 */
#ifndef STM32F1XX_HAL_CONF_H
#define STM32F1XX_HAL_CONF_H

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------- Module selection --------------------------- */
#define HAL_MODULE_ENABLED
#define HAL_CORTEX_MODULE_ENABLED
#define HAL_DMA_MODULE_ENABLED
#define HAL_FLASH_MODULE_ENABLED
#define HAL_GPIO_MODULE_ENABLED
#define HAL_I2C_MODULE_ENABLED
#define HAL_PWR_MODULE_ENABLED
#define HAL_RCC_MODULE_ENABLED

/* ---------------------------- Oscillator values -------------------------- */
/* Blue Pill: 8 MHz crystal on HSE. Verify on your board. */
#if !defined(HSE_VALUE)
#define HSE_VALUE               8000000U
#endif
#if !defined(HSE_STARTUP_TIMEOUT)
#define HSE_STARTUP_TIMEOUT     100U     /* ms */
#endif
#if !defined(HSI_VALUE)
#define HSI_VALUE               8000000U
#endif
#if !defined(LSI_VALUE)
#define LSI_VALUE               40000U   /* typical; 30-60 kHz range */
#endif
#if !defined(LSE_VALUE)
#define LSE_VALUE               32768U
#endif
#if !defined(LSE_STARTUP_TIMEOUT)
#define LSE_STARTUP_TIMEOUT     5000U
#endif

/* ---------------------------- System configuration ----------------------- */
#define VDD_VALUE               3300U
/* HAL time base runs on TIM4 at the lowest priority; it never calls
 * FreeRTOS APIs, so its priority is unconstrained by
 * configMAX_SYSCALL_INTERRUPT_PRIORITY. */
#define TICK_INT_PRIORITY       0x0FU
#define USE_RTOS                0U
#define PREFETCH_ENABLE         1U

#define USE_HAL_I2C_REGISTER_CALLBACKS  0U

/* ---------------------------- Includes ----------------------------------- */
#include "stm32f1xx_hal_rcc.h"
#include "stm32f1xx_hal_gpio.h"
#include "stm32f1xx_hal_dma.h"
#include "stm32f1xx_hal_cortex.h"
#include "stm32f1xx_hal_flash.h"
#include "stm32f1xx_hal_i2c.h"
#include "stm32f1xx_hal_pwr.h"

/* ---------------------------- Assertions --------------------------------- */
/* USE_FULL_ASSERT is defined by CMake for Debug builds. */
#ifdef USE_FULL_ASSERT
#define assert_param(expr) ((expr) ? (void)0U : assert_failed((uint8_t *)__FILE__, __LINE__))
void assert_failed(uint8_t *file, uint32_t line);
#else
#define assert_param(expr) ((void)0U)
#endif

#ifdef __cplusplus
}
#endif

#endif /* STM32F1XX_HAL_CONF_H */
