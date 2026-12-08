/**
 * @file    task_diagnostics.c
 * @brief   Lowest-priority task: frames queued messages and sends them over
 *          USART1 using interrupt-driven TX.
 *
 * Because this task has the lowest priority and every producer posts with a
 * zero timeout (diag_post), a slow or blocked UART can never delay the
 * acquisition or health tasks. Each frame waits at most
 * CFG_DIAG_TX_TIMEOUT_MS for TX completion; on timeout the transfer is
 * aborted and counted (DIAGNOSTIC_OUTPUT_FAIL).
 */
#include "app_config.h"
#include "app_tasks.h"
#include "bsp_uart.h"
#include "fault_injection.h"
#include "packet.h"

/* Owned by this task. Lent to the UART ISR between tx_start and the TX
 * complete notification (or abort). */
static uint8_t s_tx_frame[PKT_MAX_FRAME];

void task_diagnostics(void *arg)
{
    (void)arg;
    diag_msg_t m;
    uint16_t   tx_seq = 0U;

    (void)bsp_uart_init(CFG_UART_BAUD, app_rx_stream());

    for (;;)
    {
        const BaseType_t got = xQueueReceive(app_diag_queue(), &m,
                                             pdMS_TO_TICKS(CFG_TASK_LOOP_MAX_BLOCK_MS));
        ctr_inc(&g_sys.heartbeat[TASK_ID_DIAG]);
        if (got != pdTRUE)
        {
            continue;
        }

        const size_t len = pkt_encode(m.type, tx_seq, m.payload, m.len,
                                      s_tx_frame, sizeof(s_tx_frame));
        tx_seq++;   /* incremented even on failure: the PC sees the gap */
        if (len == 0U)
        {
            ctr_inc(&g_sys.diag_tx_fail);
            continue;
        }

        if (fi_active(FI_DIAG_TX_FAIL, app_now_ms()))
        {
            ctr_inc(&g_sys.diag_tx_fail);   /* injected: frame not sent */
            continue;
        }

        (void)ulTaskNotifyTake(pdTRUE, 0U);  /* discard any stale signal */
        if (!bsp_uart_tx_start(s_tx_frame, (uint16_t)len, xTaskGetCurrentTaskHandle()))
        {
            ctr_inc(&g_sys.diag_tx_fail);
            continue;
        }
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(CFG_DIAG_TX_TIMEOUT_MS)) == 0U)
        {
            bsp_uart_tx_abort();
            ctr_inc(&g_sys.diag_tx_fail);
        }
    }
}
