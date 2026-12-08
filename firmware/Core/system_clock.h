/**
 * @file    system_clock.h
 * @brief   System clock configuration with HSI fallback.
 */
#ifndef SYSTEM_CLOCK_H
#define SYSTEM_CLOCK_H

#include <stdint.h>

typedef enum
{
    CLOCK_SRC_HSE_72MHZ = 0,   /**< 8 MHz crystal x9 = 72 MHz (nominal) */
    CLOCK_SRC_HSI_64MHZ = 1    /**< HSI/2 x16 = 64 MHz (crystal failed) */
} clock_source_t;

/**
 * Configure SYSCLK, AHB, APB1 and APB2.
 *   HSE path: SYSCLK 72 MHz, HCLK 72, PCLK1 36 (APB1 max), PCLK2 72.
 *   HSI path: SYSCLK 64 MHz, HCLK 64, PCLK1 32, PCLK2 64.
 * Calls crash_record_fatal() if neither path can be configured.
 */
clock_source_t system_clock_config(void);

#endif /* SYSTEM_CLOCK_H */
