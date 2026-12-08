/**
 * @file    crash_record.c
 * @brief   Persistent crash record, reset cause and fatal fault handlers.
 */
#include "crash_record.h"

#include <string.h>

#include "stm32f1xx.h"

#define CRASH_MAGIC  (0xC0DEFA17UL)

typedef struct
{
    uint32_t     magic;
    crash_info_t info;
    uint32_t     check;
} crash_store_t;

/* Placed in .noinit by the linker script: survives a reset, not power loss. */
static crash_store_t s_store __attribute__((section(".noinit")));

static crash_info_t  s_previous;
static reset_cause_t s_reset_cause = RESET_UNKNOWN;

static uint32_t store_checksum(const crash_store_t *s)
{
    const uint32_t *w = (const uint32_t *)(const void *)&s->info;
    uint32_t sum = s->magic;
    for (uint32_t i = 0U; i < (uint32_t)(sizeof(s->info) / sizeof(uint32_t)); i++)
    {
        sum = (sum << 1) ^ w[i] ^ (sum >> 31);
    }
    return ~sum;
}

void crash_record_boot(void)
{
    /* Reset cause: RCC_CSR flags are sticky until RMVF is written. When
     * several are set the most specific one is reported. */
    const uint32_t csr = RCC->CSR;
    if ((csr & RCC_CSR_IWDGRSTF) != 0U)       { s_reset_cause = RESET_IWDG; }
    else if ((csr & RCC_CSR_WWDGRSTF) != 0U)  { s_reset_cause = RESET_WWDG; }
    else if ((csr & RCC_CSR_SFTRSTF) != 0U)   { s_reset_cause = RESET_SOFTWARE; }
    else if ((csr & RCC_CSR_PORRSTF) != 0U)   { s_reset_cause = RESET_POWER_ON; }
    else if ((csr & RCC_CSR_LPWRRSTF) != 0U)  { s_reset_cause = RESET_LOW_POWER; }
    else if ((csr & RCC_CSR_PINRSTF) != 0U)   { s_reset_cause = RESET_PIN; }
    else                                      { s_reset_cause = RESET_UNKNOWN; }
    RCC->CSR |= RCC_CSR_RMVF;

    if ((s_store.magic == CRASH_MAGIC) && (s_store.check == store_checksum(&s_store)))
    {
        s_previous = s_store.info;
    }
    else
    {
        (void)memset(&s_previous, 0, sizeof(s_previous));
    }
    (void)memset(&s_store, 0, sizeof(s_store));
}

reset_cause_t crash_record_reset_cause(void)
{
    return s_reset_cause;
}

const crash_info_t *crash_record_previous(void)
{
    return &s_previous;
}

static void write_record(crash_kind_t kind, uint32_t info, uint32_t lr,
                         const char *task)
{
    s_store.magic     = CRASH_MAGIC;
    s_store.info.kind = (uint32_t)kind;
    s_store.info.info = info;
    s_store.info.lr   = lr;
    s_store.info.cfsr = SCB->CFSR;
    s_store.info.hfsr = SCB->HFSR;
    (void)memset(s_store.info.task, 0, sizeof(s_store.info.task));
    if (task != NULL)
    {
        (void)strncpy(s_store.info.task, task, sizeof(s_store.info.task) - 1U);
    }
    s_store.check = store_checksum(&s_store);
}

static void halt_or_reset(void) __attribute__((noreturn));
static void halt_or_reset(void)
{
    /* With a debugger attached, stop here so the state can be inspected
     * (registers, call stack, s_store). Otherwise reset immediately. */
    if ((CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN_Msk) != 0U)
    {
        __BKPT(0);
    }
    NVIC_SystemReset();
}

void crash_record_fatal(crash_kind_t kind, uint32_t info, const char *task)
{
    __disable_irq();
    write_record(kind, info, 0U, task);
    halt_or_reset();
}

void crash_record_assert(const char *file, uint32_t line)
{
    (void)file;   /* the line plus the build's map file identify the site */
    crash_record_fatal(CRASH_ASSERT, line, NULL);
}

/* ------------------------------------------------------------------------ */
/* Fault exception handlers                                                  */
/* ------------------------------------------------------------------------ */
void hardfault_handler_c(const uint32_t *frame);
void HardFault_Handler(void);
void MemManage_Handler(void);
void BusFault_Handler(void);
void UsageFault_Handler(void);
void NMI_Handler(void);

/* Called from the naked handler with the stacked exception frame:
 * frame[5] = LR, frame[6] = PC at the time of the fault. */
__attribute__((used)) void hardfault_handler_c(const uint32_t *frame)
{
    write_record(CRASH_HARDFAULT, frame[6], frame[5], NULL);
    halt_or_reset();
}

/* Select MSP or PSP depending on which stack was active (EXC_RETURN bit 2)
 * and pass the frame to the C handler. */
__attribute__((naked)) void HardFault_Handler(void)
{
    __asm volatile(
        "tst   lr, #4            \n"
        "ite   eq                \n"
        "mrseq r0, msp           \n"
        "mrsne r0, psp           \n"
        "b     hardfault_handler_c \n");
}

/* MemManage, BusFault and UsageFault are not separately enabled, so they
 * escalate to HardFault. Aliasing them (rather than calling) preserves the
 * EXC_RETURN value in LR should they ever be enabled. */
void MemManage_Handler(void)  __attribute__((alias("HardFault_Handler")));
void BusFault_Handler(void)   __attribute__((alias("HardFault_Handler")));
void UsageFault_Handler(void) __attribute__((alias("HardFault_Handler")));

void NMI_Handler(void)
{
    /* The only NMI source on STM32F1 is the clock security system, which is
     * not enabled. Treat an unexpected NMI as fatal. */
    crash_record_fatal(CRASH_HARDFAULT, 0xFFFFFFFFUL, "NMI");
}
