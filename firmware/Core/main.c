/**
 * @file    main.c
 * @brief   Entry point: hardware bring-up, then hand over to FreeRTOS.
 *
 * Start-up order matters:
 *   1. crash_record_boot()  - read reset cause and previous crash record
 *                             before anything can overwrite them
 *   2. HAL_Init()           - NVIC priority grouping 4 (required by
 *                             FreeRTOS), HAL time base on TIM4
 *   3. system_clock_config()- 72 MHz from HSE, or 64 MHz HSI fallback
 *   4. pins, LED, DWT
 *   5. app_start()          - create static RTOS objects, start scheduler
 * Peripherals with interrupts that call FreeRTOS APIs (USART1) are enabled
 * from inside tasks, i.e. only after the scheduler is running.
 */
#include "app_tasks.h"
#include "bsp_board.h"
#include "bsp_timing.h"
#include "crash_record.h"
#include "stm32f1xx_hal.h"
#include "sys_counters.h"
#include "system_clock.h"

int main(void)
{
    crash_record_boot();

    if (HAL_Init() != HAL_OK)
    {
        crash_record_fatal(CRASH_INIT_FAIL, 0U, "hal");
    }

    const clock_source_t clk = system_clock_config();

    bsp_debug_pins_swd_only();
    bsp_led_init();
    (void)bsp_timing_init();   /* availability reported via TIMING zeros */
    sys_counters_init(0U);     /* RTOS tick is 0 until the scheduler starts */

    app_start(clk);
}

/* ------------------------------------------------------------------ */
/* FreeRTOS hooks                                                      */
/* ------------------------------------------------------------------ */
void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name);
/* The non-const signature is mandated by FreeRTOS (task.h). */
// cppcheck-suppress constParameterPointer
void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    crash_record_fatal(CRASH_STACK_OVERFLOW, 0U, task_name);
}

#ifdef USE_FULL_ASSERT
/* HAL parameter assertions (Debug builds only). */
void assert_failed(uint8_t *file, uint32_t line)
{
    crash_record_assert((const char *)file, line);
}
#endif
