/**
 * @file    bsp_board.h
 * @brief   Board pin assignment (STM32F103C8T6 "Blue Pill").
 *
 *   Function        Pin    Notes
 *   --------------  -----  -------------------------------------------------
 *   Status LED      PC13   on-board LED, active LOW, sink only (3 mA max)
 *   I2C1 SCL        PB6    to GY-521 SCL (module has on-board pull-ups)
 *   I2C1 SDA        PB7    to GY-521 SDA
 *   USART1 TX       PA9    to USB-TTL adapter RX
 *   USART1 RX       PA10   to USB-TTL adapter TX
 *   SWDIO / SWCLK   PA13 / PA14  ST-Link (left in SWD mode - never remapped)
 *
 * GY-521 power: VCC to 3.3 V (or 5 V: the module has a 3.3 V regulator),
 * GND to GND, AD0 floating/low -> address 0x68.
 * Use a 3.3 V USB-TTL adapter, or confirm that PA10 is 5 V tolerant (it is
 * FT on STM32F103, DS5319 table 5) before using a 5 V adapter.
 */
#ifndef BSP_BOARD_H
#define BSP_BOARD_H

#include <stdbool.h>

#include "stm32f1xx_hal.h"

#define BOARD_LED_PORT      GPIOC
#define BOARD_LED_PIN       GPIO_PIN_13

#define BOARD_I2C_PORT      GPIOB
#define BOARD_I2C_SCL_PIN   GPIO_PIN_6
#define BOARD_I2C_SDA_PIN   GPIO_PIN_7

#define BOARD_UART_PORT     GPIOA
#define BOARD_UART_TX_PIN   GPIO_PIN_9
#define BOARD_UART_RX_PIN   GPIO_PIN_10

/* NVIC priorities (0 = highest). ISRs calling FreeRTOS ...FromISR() APIs
 * must be numerically >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY (5). */
#define BOARD_IRQ_PRIO_USART1   (6U)

void bsp_led_init(void);
void bsp_led_set(bool on);
void bsp_led_toggle(void);

/** Disable JTAG but keep SWD (frees PB3/PB4/PA15, keeps debugging). */
void bsp_debug_pins_swd_only(void);

#endif /* BSP_BOARD_H */
