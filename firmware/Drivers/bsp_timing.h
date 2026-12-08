/**
 * @file    bsp_timing.h
 * @brief   Microsecond timing from the Cortex-M3 DWT cycle counter.
 *
 * DWT->CYCCNT counts CPU cycles (13.9 ns at 72 MHz) and wraps every ~59.6 s
 * at 72 MHz. Differences are computed with unsigned subtraction, so any
 * interval shorter than the wrap period is measured correctly.
 *
 * Caveat: on some clone MCUs the DWT cycle counter is not implemented. In
 * that case bsp_timing_init() returns false and all measurements read 0;
 * TIMING messages will then show zeros rather than invented numbers.
 */
#ifndef BSP_TIMING_H
#define BSP_TIMING_H

#include <stdbool.h>
#include <stdint.h>

bool     bsp_timing_init(void);
bool     bsp_timing_available(void);
uint32_t bsp_cycles_now(void);
/** Microseconds elapsed since the most recent RTOS (SysTick) tick. */
uint32_t bsp_us_since_tick(void);
/** Convert a cycle difference to microseconds using SystemCoreClock. */
uint32_t bsp_cycles_to_us(uint32_t cycles);

#endif /* BSP_TIMING_H */
