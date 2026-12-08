/**
 * @file    crash_record.h
 * @brief   Post-mortem record that survives a reset, plus reset-cause
 *          decoding.
 *
 * The record lives in a .noinit RAM section (not zeroed by the startup
 * code). Fatal handlers (hard fault, stack overflow, configASSERT) fill it
 * and reset the MCU; on the next boot it is reported in the INFO message so
 * a crash in the field is visible over UART even without a debugger. A magic
 * value and checksum reject the random RAM contents seen after power-on.
 */
#ifndef CRASH_RECORD_H
#define CRASH_RECORD_H

#include <stdint.h>

typedef enum
{
    CRASH_NONE           = 0,
    CRASH_HARDFAULT      = 1,   /**< info = faulting PC          */
    CRASH_STACK_OVERFLOW = 2,   /**< task name recorded          */
    CRASH_ASSERT         = 3,   /**< info = source line          */
    CRASH_INIT_FAIL      = 4    /**< info = init step id         */
} crash_kind_t;

typedef enum
{
    RESET_UNKNOWN  = 0,
    RESET_POWER_ON = 1,
    RESET_PIN      = 2,   /**< NRST pin (incl. debugger reset)  */
    RESET_SOFTWARE = 3,   /**< NVIC_SystemReset()               */
    RESET_IWDG     = 4,   /**< independent watchdog             */
    RESET_WWDG     = 5,
    RESET_LOW_POWER = 6
} reset_cause_t;

typedef struct
{
    uint32_t kind;        /**< crash_kind_t                      */
    uint32_t info;
    uint32_t lr;
    uint32_t cfsr;        /**< SCB->CFSR at hard fault           */
    uint32_t hfsr;        /**< SCB->HFSR at hard fault           */
    char     task[12];
} crash_info_t;

/** Call once at boot before anything else: reads and clears the reset flags
 *  and the crash record. */
void crash_record_boot(void);

reset_cause_t crash_record_reset_cause(void);

/** Crash information from the previous run (kind == CRASH_NONE if none). */
const crash_info_t *crash_record_previous(void);

/** Record a fatal error and reset (or halt at a breakpoint if a debugger is
 *  attached). Never returns. */
void crash_record_fatal(crash_kind_t kind, uint32_t info, const char *task)
    __attribute__((noreturn));

/** configASSERT target (declared in FreeRTOSConfig.h). */
void crash_record_assert(const char *file, uint32_t line);

#endif /* CRASH_RECORD_H */
