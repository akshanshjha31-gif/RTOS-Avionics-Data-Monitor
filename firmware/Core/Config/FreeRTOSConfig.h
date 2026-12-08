/**
 * @file    FreeRTOSConfig.h
 * @brief   FreeRTOS V11.2.0 configuration for STM32F103 (port GCC/ARM_CM3).
 *
 * Key decisions (see docs/software_design.md, "RTOS resources"):
 *  - Static allocation only (configSUPPORT_DYNAMIC_ALLOCATION = 0): every
 *    task stack, queue and stream buffer is a statically sized object, so RAM
 *    use is fixed at link time and there is no heap to fragment or exhaust.
 *  - 1 kHz tick: millisecond timestamps for samples and fault timing.
 *  - Stack overflow checking method 2 and configASSERT are enabled; both
 *    record the failure (Core/crash_record.c) and let the IWDG reset the MCU.
 *  - Software timers, mutexes and semaphores are disabled because the design
 *    does not need them (queues, a stream buffer and task notifications are
 *    used instead).
 */
#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

#if defined(__GNUC__) && !defined(__ASSEMBLER__)
#include <stdint.h>
extern uint32_t SystemCoreClock;
void crash_record_assert(const char *file, uint32_t line);
#endif

/* ------------------------------------------------------------------ core */
#define configUSE_PREEMPTION                        1
#define configUSE_PORT_OPTIMISED_TASK_SELECTION     1   /* CLZ on Cortex-M3 */
#define configUSE_TICKLESS_IDLE                     0
#define configCPU_CLOCK_HZ                          (SystemCoreClock)
#define configTICK_RATE_HZ                          1000U
#define configMAX_PRIORITIES                        6
#define configMINIMAL_STACK_SIZE                    128U
#define configMAX_TASK_NAME_LEN                     12
#define configTICK_TYPE_WIDTH_IN_BITS               TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD                     1
#define configUSE_TIME_SLICING                      1
#define configUSE_TASK_NOTIFICATIONS                1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES       1
#define configUSE_MUTEXES                           0
#define configUSE_RECURSIVE_MUTEXES                 0
#define configUSE_COUNTING_SEMAPHORES               0
#define configUSE_QUEUE_SETS                        0
#define configUSE_STREAM_BUFFERS                    1
#define configQUEUE_REGISTRY_SIZE                   4   /* debugger awareness */
#define configUSE_NEWLIB_REENTRANT                  0
#define configENABLE_BACKWARD_COMPATIBILITY         0
#define configNUM_THREAD_LOCAL_STORAGE_POINTERS     0
#define configUSE_MINI_LIST_ITEM                    1

/* ---------------------------------------------------------------- memory */
#define configSUPPORT_STATIC_ALLOCATION             1
#define configSUPPORT_DYNAMIC_ALLOCATION            0
#define configKERNEL_PROVIDED_STATIC_MEMORY         1   /* idle task TCB/stack */

/* ----------------------------------------------------------------- hooks */
#define configUSE_IDLE_HOOK                         0
#define configUSE_TICK_HOOK                         0
#define configCHECK_FOR_STACK_OVERFLOW              2
#define configUSE_MALLOC_FAILED_HOOK                0
#define configUSE_DAEMON_TASK_STARTUP_HOOK          0

/* ------------------------------------------------------- debug and stats */
#define configUSE_TRACE_FACILITY                    1   /* RTOS-aware debug */
#define configRECORD_STACK_HIGH_ADDRESS             1
#define configGENERATE_RUN_TIME_STATS               0
#define configUSE_STATS_FORMATTING_FUNCTIONS        0

/* ---------------------------------------------------------------- timers */
#define configUSE_TIMERS                            0

/* ------------------------------------------------- interrupt priorities */
/* STM32F1 implements 4 NVIC priority bits. HAL_Init() selects
 * NVIC_PRIORITYGROUP_4 (all bits pre-emption), as FreeRTOS requires. */
#define configPRIO_BITS                             4
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY     15
/* ISRs that call ...FromISR() APIs must have a numeric priority >= 5. */
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY 5
#define configKERNEL_INTERRUPT_PRIORITY \
    (configLIBRARY_LOWEST_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY \
    (configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << (8 - configPRIO_BITS))

/* -------------------------------------------------------------- assert */
#define configASSERT(x)                                         \
    do {                                                        \
        if ((x) == 0) { crash_record_assert(__FILE__, __LINE__); } \
    } while (0)

/* ------------------------------------------------- optional functions */
#define INCLUDE_vTaskPrioritySet                    0
#define INCLUDE_uxTaskPriorityGet                   0
#define INCLUDE_vTaskDelete                         0
#define INCLUDE_vTaskSuspend                        1
#define INCLUDE_xTaskDelayUntil                     1
#define INCLUDE_vTaskDelay                          1
#define INCLUDE_xTaskGetSchedulerState              1
#define INCLUDE_xTaskGetCurrentTaskHandle           1
#define INCLUDE_uxTaskGetStackHighWaterMark         1
#define INCLUDE_xTaskGetIdleTaskHandle              0
#define INCLUDE_eTaskGetState                       0
#define INCLUDE_xTaskAbortDelay                     0
#define INCLUDE_xTaskGetHandle                      0
#define INCLUDE_xTaskResumeFromISR                  0

/* --------------------------------------- CMSIS handler name mapping */
/* The port's handlers are installed directly in the vector table. */
#define vPortSVCHandler     SVC_Handler
#define xPortPendSVHandler  PendSV_Handler
#define xPortSysTickHandler SysTick_Handler

#endif /* FREERTOS_CONFIG_H */
