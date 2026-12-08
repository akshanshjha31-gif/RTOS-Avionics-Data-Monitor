/**
 * @file    bsp_watchdog.c
 * @brief   IWDG register access (RM0008 section 19).
 */
#include "bsp_watchdog.h"

#include "stm32f1xx.h"

#define IWDG_KEY_RELOAD   (0xAAAAU)
#define IWDG_KEY_ACCESS   (0x5555U)
#define IWDG_KEY_START    (0xCCCCU)
#define IWDG_RELOAD_MAX   (0x0FFFU)
#define IWDG_PR_MAX       (6U)
#define IWDG_SYNC_SPINS   (100000U)  /* bound for the PVU/RVU wait loop */

void bsp_watchdog_start(uint8_t prescaler_code, uint16_t reload)
{
    DBGMCU->CR |= DBGMCU_CR_DBG_IWDG_STOP;

    IWDG->KR = IWDG_KEY_START;      /* also starts the LSI */
    IWDG->KR = IWDG_KEY_ACCESS;
    IWDG->PR  = (prescaler_code > IWDG_PR_MAX) ? IWDG_PR_MAX : prescaler_code;
    IWDG->RLR = (reload > IWDG_RELOAD_MAX) ? IWDG_RELOAD_MAX : reload;

    /* Wait (bounded) for the registers to be synchronised into the LSI
     * domain. If this times out the previous values remain in effect, which
     * is still a running watchdog. */
    for (uint32_t i = 0U; (i < IWDG_SYNC_SPINS) && (IWDG->SR != 0U); i++)
    {
    }
    IWDG->KR = IWDG_KEY_RELOAD;
}

void bsp_watchdog_refresh(void)
{
    IWDG->KR = IWDG_KEY_RELOAD;
}
