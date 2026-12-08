/**
 * @file    bsp_timing.c
 * @brief   DWT cycle counter access. See bsp_timing.h.
 */
#include "bsp_timing.h"

#include "stm32f1xx.h"

static bool s_available;

bool bsp_timing_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;   /* enable DWT/ITM  */
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    /* Verify the counter actually runs (absent on some clones). */
    const uint32_t start = DWT->CYCCNT;
    for (volatile uint32_t i = 0U; i < 100U; i++)
    {
        /* volatile loop counter: prevents the delay loop being removed */
    }
    s_available = (DWT->CYCCNT != start);
    return s_available;
}

bool bsp_timing_available(void)
{
    return s_available;
}

uint32_t bsp_cycles_now(void)
{
    return s_available ? DWT->CYCCNT : 0U;
}

uint32_t bsp_cycles_to_us(uint32_t cycles)
{
    const uint32_t cycles_per_us = SystemCoreClock / 1000000U;
    return (cycles_per_us > 0U) ? (cycles / cycles_per_us) : 0U;
}

uint32_t bsp_us_since_tick(void)
{
    /* SysTick counts down from LOAD to 0 once per RTOS tick. */
    const uint32_t load = SysTick->LOAD;
    const uint32_t val  = SysTick->VAL;
    return bsp_cycles_to_us((val <= load) ? (load - val) : 0U);
}
