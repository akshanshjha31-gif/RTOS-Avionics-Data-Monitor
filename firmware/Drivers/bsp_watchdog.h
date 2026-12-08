/**
 * @file    bsp_watchdog.h
 * @brief   Independent watchdog (IWDG), clocked from the LSI oscillator.
 *
 * Once started the IWDG cannot be stopped except by reset. It is frozen
 * while the core is halted by a debugger (DBGMCU_CR.DBG_IWDG_STOP), so
 * breakpoints do not cause watchdog resets.
 */
#ifndef BSP_WATCHDOG_H
#define BSP_WATCHDOG_H

#include <stdint.h>

void bsp_watchdog_start(uint8_t prescaler_code, uint16_t reload);
void bsp_watchdog_refresh(void);

#endif /* BSP_WATCHDOG_H */
