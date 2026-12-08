/**
 * @file    app_tasks.h
 * @brief   RTOS object ownership and task entry points.
 *
 * Task / object map (details and rationale: docs/software_design.md)
 *
 *   Task        Prio  Period / trigger            Produces            Consumes
 *   ----------  ----  --------------------------  ------------------  -----------------
 *   health      5     50 ms (xTaskDelayUntil)     FAULT_EVENT, STATUS counters, notify
 *   acq         4     20 ms (xTaskDelayUntil)     sample queue        I2C1
 *   comm_rx     3     RX stream buffer (10 ms to) sample queue (sim)  stream buffer
 *                                                 ACK
 *   proc        2     sample queue (100 ms to)    SENSOR_DATA         sample queue
 *   diag        1     diag queue (100 ms to)      UART TX             diag queue
 *
 *   Object           Type           Writer(s)            Reader     Why this primitive
 *   ---------------  -------------  -------------------  ---------  -------------------------------
 *   s_sample_queue   queue (8)      acq, comm_rx         proc       copy semantics, bounded, multi-writer
 *   s_diag_queue     queue (10)     proc, health, rx     diag       decouples slow UART from producers
 *   s_rx_stream      stream buffer  USART1 ISR           comm_rx    designed for 1 ISR writer, 1 reader
 *   health notify    task notif.    comm_rx              health     lightweight 1-bit command (clear hist.)
 *   diag notify      task notif.    USART1 ISR (TC)      diag       TX-complete signal, no semaphore needed
 *   g_sys counters   C11 atomics    many                 health     lock-free, ISR-safe, never blocks
 *
 * No mutexes are used: no resource is shared that needs mutual exclusion
 * (I2C1 is used only by acq, USART1 TX only by diag).
 * Every blocking call has a finite timeout so every task loop (and its
 * heartbeat) runs at least every CFG_TASK_LOOP_MAX_BLOCK_MS.
 */
#ifndef APP_TASKS_H
#define APP_TASKS_H

#include <stdbool.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "queue.h"
#include "stream_buffer.h"
#include "task.h"

#include "packet.h"
#include "sensor_types.h"
#include "sys_counters.h"
#include "system_clock.h"

/** Message as queued for the diagnostic task: already-encoded payload. */
typedef struct
{
    uint8_t type;
    uint8_t len;
    uint8_t payload[PKT_MAX_PAYLOAD];
} diag_msg_t;

/** Health task notification bits */
#define HEALTH_NOTIFY_CLEAR_HISTORY  (1UL << 0)

/** Create all RTOS objects and tasks, then start the scheduler. */
void app_start(clock_source_t clock_source) __attribute__((noreturn));

/* Accessors for objects owned by app_tasks.c */
QueueHandle_t        app_sample_queue(void);
QueueHandle_t        app_diag_queue(void);
StreamBufferHandle_t app_rx_stream(void);
TaskHandle_t         app_task_handle(task_id_t id);
clock_source_t       app_clock_source(void);

/** Millisecond timestamp shared by all tasks (1 kHz RTOS tick). */
static inline uint32_t app_now_ms(void)
{
    return (uint32_t)xTaskGetTickCount();
}

/**
 * Queue an encoded message for transmission without blocking.
 * @return false (and counts a diagnostic drop) if the queue is full.
 */
bool diag_post(uint8_t type, const uint8_t *payload, uint8_t len);

/* Task entry points */
void task_health(void *arg);
void task_acquisition(void *arg);
void task_comm_rx(void *arg);
void task_processing(void *arg);
void task_diagnostics(void *arg);

#endif /* APP_TASKS_H */
