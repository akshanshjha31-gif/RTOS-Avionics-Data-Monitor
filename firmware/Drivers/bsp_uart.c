/**
 * @file    bsp_uart.c
 * @brief   USART1 register-level driver (RM0008 section 27). See bsp_uart.h.
 */
#include "bsp_uart.h"

#include <stdatomic.h>
#include <stddef.h>

#include "bsp_board.h"
#include "stm32f1xx_hal.h"
#include "sys_counters.h"

#define USART_SR_LINE_ERR  (USART_SR_FE | USART_SR_NE | USART_SR_PE)

static StreamBufferHandle_t s_rx_stream;

/* TX state. s_tx_buf/s_tx_len are written by the task only while no
 * transmission is active, and read by the ISR only while one is. */
static const uint8_t *s_tx_buf;
static uint16_t       s_tx_len;
static uint16_t       s_tx_idx;
static TaskHandle_t   s_tx_notify;
static atomic_bool    s_tx_busy;

bool bsp_uart_init(uint32_t baud, StreamBufferHandle_t rx_stream)
{
    GPIO_InitTypeDef gpio = { 0 };

    if ((rx_stream == NULL) || (baud == 0U))
    {
        return false;
    }
    s_rx_stream = rx_stream;
    atomic_store(&s_tx_busy, false);

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();

    gpio.Pin   = BOARD_UART_TX_PIN;
    gpio.Mode  = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(BOARD_UART_PORT, &gpio);

    gpio.Pin   = BOARD_UART_RX_PIN;
    gpio.Mode  = GPIO_MODE_INPUT;
    gpio.Pull  = GPIO_PULLUP;    /* idle-high if the adapter is unplugged */
    HAL_GPIO_Init(BOARD_UART_PORT, &gpio);

    /* USART1 is on APB2. With 16x oversampling, BRR = fPCLK / baud
     * (mantissa:fraction encoding equals this integer), rounded. */
    const uint32_t pclk = HAL_RCC_GetPCLK2Freq();
    USART1->CR1 = 0U;
    USART1->CR2 = 0U;   /* 1 stop bit */
    USART1->CR3 = 0U;   /* no flow control */
    USART1->BRR = (pclk + (baud / 2U)) / baud;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;

    HAL_NVIC_SetPriority(USART1_IRQn, BOARD_IRQ_PRIO_USART1, 0U);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    return true;
}

bool bsp_uart_tx_start(const uint8_t *buf, uint16_t len, TaskHandle_t notify_task)
{
    if ((buf == NULL) || (len == 0U) || atomic_load(&s_tx_busy))
    {
        return false;
    }

    s_tx_buf    = buf;
    s_tx_len    = len;
    s_tx_idx    = 0U;
    s_tx_notify = notify_task;
    atomic_store(&s_tx_busy, true);

    /* CR1 is also modified by the ISR (TXEIE/TCIE), so the read-modify-
     * write is done with interrupts masked. */
    taskENTER_CRITICAL();
    USART1->CR1 |= USART_CR1_TXEIE;
    taskEXIT_CRITICAL();
    return true;
}

void bsp_uart_tx_abort(void)
{
    taskENTER_CRITICAL();
    USART1->CR1 &= ~(USART_CR1_TXEIE | USART_CR1_TCIE);
    atomic_store(&s_tx_busy, false);
    taskEXIT_CRITICAL();
}

bool bsp_uart_tx_busy(void)
{
    return atomic_load(&s_tx_busy);
}

void USART1_IRQHandler(void);
void USART1_IRQHandler(void)
{
    BaseType_t woken = pdFALSE;
    const uint32_t sr  = USART1->SR;
    const uint32_t cr1 = USART1->CR1;

    /* ---- receive ---- */
    if ((sr & (USART_SR_RXNE | USART_SR_ORE | USART_SR_LINE_ERR)) != 0U)
    {
        /* Reading DR after SR clears RXNE, ORE, FE, NE and PE. */
        const uint8_t byte = (uint8_t)(USART1->DR & 0xFFU);

        if ((sr & USART_SR_ORE) != 0U)
        {
            ctr_inc(&g_sys.uart_overrun);   /* a previous byte was lost */
        }
        if ((sr & USART_SR_LINE_ERR) != 0U)
        {
            ctr_inc(&g_sys.uart_line_err);  /* this byte is corrupt: drop */
        }
        else if ((sr & USART_SR_RXNE) != 0U)
        {
            if (xStreamBufferSendFromISR(s_rx_stream, &byte, 1U, &woken) != 1U)
            {
                ctr_inc(&g_sys.uart_rx_overflow);
            }
        }
        else
        {
            /* ORE without RXNE: nothing more to read */
        }
    }

    /* ---- transmit ---- */
    if (((cr1 & USART_CR1_TXEIE) != 0U) && ((sr & USART_SR_TXE) != 0U))
    {
        if (s_tx_idx < s_tx_len)
        {
            USART1->DR = s_tx_buf[s_tx_idx];
            s_tx_idx++;
        }
        else
        {
            /* Last byte is in the shift register: wait for TC. */
            USART1->CR1 = (USART1->CR1 & ~USART_CR1_TXEIE) | USART_CR1_TCIE;
        }
    }

    if (((cr1 & USART_CR1_TCIE) != 0U) && ((sr & USART_SR_TC) != 0U))
    {
        USART1->CR1 &= ~USART_CR1_TCIE;
        atomic_store(&s_tx_busy, false);
        if (s_tx_notify != NULL)
        {
            vTaskNotifyGiveFromISR(s_tx_notify, &woken);
        }
    }

    portYIELD_FROM_ISR(woken);
}
