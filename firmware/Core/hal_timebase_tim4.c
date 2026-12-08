/**
 * @file    hal_timebase_tim4.c
 * @brief   HAL 1 ms time base on TIM4 instead of SysTick.
 *
 * FreeRTOS owns SysTick. The HAL still needs a millisecond tick for its
 * timeouts (e.g. HAL_I2C_Mem_Read's timeout), so TIM4 provides it. These
 * functions override the weak defaults in stm32f1xx_hal.c. HAL_InitTick() is
 * called by HAL_Init() and again by HAL_RCC_ClockConfig() after every clock
 * change, so the prescaler is recomputed from the current PCLK1.
 */
#include "stm32f1xx_hal.h"

#define TIMEBASE_COUNTER_HZ   (1000000U)   /* 1 MHz counter            */
#define TIMEBASE_RELOAD       (999U)       /* 1000 counts -> 1 kHz     */

HAL_StatusTypeDef HAL_InitTick(uint32_t TickPriority)
{
    if (TickPriority >= (1UL << __NVIC_PRIO_BITS))
    {
        return HAL_ERROR;
    }

    __HAL_RCC_TIM4_CLK_ENABLE();

    /* RM0008 7.2: timer clock = PCLK1 if APB1 prescaler is 1, else 2xPCLK1. */
    uint32_t tim_clk = HAL_RCC_GetPCLK1Freq();
    if ((RCC->CFGR & RCC_CFGR_PPRE1) != RCC_CFGR_PPRE1_DIV1)
    {
        tim_clk *= 2U;
    }
    const uint32_t prescaler = (tim_clk / TIMEBASE_COUNTER_HZ) - 1U;
    if (prescaler > 0xFFFFU)
    {
        return HAL_ERROR;
    }

    TIM4->CR1  = 0U;
    TIM4->PSC  = prescaler;
    TIM4->ARR  = TIMEBASE_RELOAD;
    TIM4->EGR  = TIM_EGR_UG;           /* load PSC/ARR now */
    TIM4->SR   = 0U;
    TIM4->DIER = TIM_DIER_UIE;
    TIM4->CR1  = TIM_CR1_CEN;

    HAL_NVIC_SetPriority(TIM4_IRQn, TickPriority, 0U);
    HAL_NVIC_EnableIRQ(TIM4_IRQn);
    uwTickPrio = TickPriority;
    return HAL_OK;
}

void HAL_SuspendTick(void)
{
    TIM4->DIER &= ~TIM_DIER_UIE;
}

void HAL_ResumeTick(void)
{
    TIM4->DIER |= TIM_DIER_UIE;
}

void TIM4_IRQHandler(void);
void TIM4_IRQHandler(void)
{
    if ((TIM4->SR & TIM_SR_UIF) != 0U)
    {
        TIM4->SR = ~TIM_SR_UIF;        /* rc_w0: write 0 to clear */
        HAL_IncTick();
    }
}
