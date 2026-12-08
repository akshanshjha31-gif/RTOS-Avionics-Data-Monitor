/**
 * @file    bsp_uart.h
 * @brief   USART1 driver: interrupt-driven RX into a stream buffer and
 *          interrupt-driven TX of one frame at a time.
 *
 * Receive path
 *   USART1 RXNE ISR -> xStreamBufferSendFromISR(1 byte) -> comm RX task.
 *   A FreeRTOS stream buffer is designed for exactly one writer and one
 *   reader (here: the ISR and the comm RX task), so no extra locking is
 *   needed. Line errors (framing/noise/parity) drop the byte and are
 *   counted; overrun and stream-buffer-full events are counted. The ISR
 *   never parses, logs or blocks.
 *
 * Transmit path / buffer ownership
 *   bsp_uart_tx_start() hands a buffer to the driver. From that call until
 *   the TC (transmission complete) interrupt notifies the calling task -- or
 *   until bsp_uart_tx_abort() returns -- the ISR reads from that buffer and
 *   the caller MUST NOT modify it. Only the diagnostic task transmits, so
 *   there is a single owner and no TX mutex is required.
 */
#ifndef BSP_UART_H
#define BSP_UART_H

#include <stdbool.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "stream_buffer.h"
#include "task.h"

bool bsp_uart_init(uint32_t baud, StreamBufferHandle_t rx_stream);

/**
 * Start transmitting @p len bytes from @p buf. The task @p notify_task is
 * given a task notification (xTaskNotifyGive semantics) when the last bit
 * has left the shift register.
 * @return false if a transmission is already in progress or args invalid.
 */
bool bsp_uart_tx_start(const uint8_t *buf, uint16_t len, TaskHandle_t notify_task);

/** Abort an in-progress transmission (after a timeout). On return the ISR
 *  no longer accesses the buffer. */
void bsp_uart_tx_abort(void);

bool bsp_uart_tx_busy(void);

#endif /* BSP_UART_H */
