/**
 * @file    bsp_board.c
 * @brief   LED and debug-pin configuration.
 */
#include <stdbool.h>

#include "bsp_board.h"

void bsp_led_init(void)
{
    GPIO_InitTypeDef gpio = { 0 };

    __HAL_RCC_GPIOC_CLK_ENABLE();
    HAL_GPIO_WritePin(BOARD_LED_PORT, BOARD_LED_PIN, GPIO_PIN_SET);  /* off */

    gpio.Pin   = BOARD_LED_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(BOARD_LED_PORT, &gpio);
}

void bsp_led_set(bool on)
{
    /* Active low */
    HAL_GPIO_WritePin(BOARD_LED_PORT, BOARD_LED_PIN, on ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

void bsp_led_toggle(void)
{
    HAL_GPIO_TogglePin(BOARD_LED_PORT, BOARD_LED_PIN);
}

void bsp_debug_pins_swd_only(void)
{
    /* Note: never use __HAL_AFIO_REMAP_SWJ_DISABLE() here. Disabling SWD
     * makes the board impossible to reflash without connect-under-reset. */
    __HAL_RCC_AFIO_CLK_ENABLE();
    __HAL_AFIO_REMAP_SWJ_NOJTAG();
}
