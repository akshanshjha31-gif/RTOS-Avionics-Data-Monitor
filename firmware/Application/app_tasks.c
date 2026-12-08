/**
 * @file    app_tasks.c
 * @brief   Static creation of every RTOS object and task.
 *
 * All memory is statically allocated (configSUPPORT_DYNAMIC_ALLOCATION = 0),
 * so the complete RAM budget is visible in the linker map. Creation cannot
 * fail at run time when static buffers are supplied, but every handle is
 * still checked with configASSERT.
 */
#include "app_tasks.h"

#include "app_config.h"

/* ------------------------------------------------------------- queues */
static StaticQueue_t   s_sample_queue_cb;
static uint8_t         s_sample_queue_storage[CFG_SAMPLE_QUEUE_LEN * sizeof(sensor_sample_t)];
static QueueHandle_t   s_sample_queue;

static StaticQueue_t   s_diag_queue_cb;
static uint8_t         s_diag_queue_storage[CFG_DIAG_QUEUE_LEN * sizeof(diag_msg_t)];
static QueueHandle_t   s_diag_queue;

/* ------------------------------------------------------ stream buffer */
static StaticStreamBuffer_t s_rx_stream_cb;
/* +1: a stream buffer of N usable bytes needs N+1 bytes of storage. */
static uint8_t              s_rx_stream_storage[CFG_UART_RX_STREAM_BYTES + 1U];
static StreamBufferHandle_t s_rx_stream;

/* -------------------------------------------------------------- tasks */
typedef struct
{
    TaskFunction_t fn;
    const char    *name;
    uint32_t       stack_words;
    UBaseType_t    priority;
    StackType_t   *stack;
    StaticTask_t  *tcb;
} task_def_t;

static StackType_t  s_stack_health[CFG_STACK_HEALTH_WORDS];
static StackType_t  s_stack_acq[CFG_STACK_ACQ_WORDS];
static StackType_t  s_stack_rx[CFG_STACK_COMM_RX_WORDS];
static StackType_t  s_stack_proc[CFG_STACK_PROC_WORDS];
static StackType_t  s_stack_diag[CFG_STACK_DIAG_WORDS];
static StaticTask_t s_tcb[TASK_ID_COUNT];
static TaskHandle_t s_task[TASK_ID_COUNT];

static const task_def_t s_task_defs[TASK_ID_COUNT] = {
    [TASK_ID_HEALTH]  = { task_health,      "health", CFG_STACK_HEALTH_WORDS,  CFG_PRIO_HEALTH,  s_stack_health, &s_tcb[TASK_ID_HEALTH]  },
    [TASK_ID_ACQ]     = { task_acquisition, "acq",    CFG_STACK_ACQ_WORDS,     CFG_PRIO_ACQ,     s_stack_acq,    &s_tcb[TASK_ID_ACQ]     },
    [TASK_ID_COMM_RX] = { task_comm_rx,     "comm_rx",CFG_STACK_COMM_RX_WORDS, CFG_PRIO_COMM_RX, s_stack_rx,     &s_tcb[TASK_ID_COMM_RX] },
    [TASK_ID_PROC]    = { task_processing,  "proc",   CFG_STACK_PROC_WORDS,    CFG_PRIO_PROC,    s_stack_proc,   &s_tcb[TASK_ID_PROC]    },
    [TASK_ID_DIAG]    = { task_diagnostics, "diag",   CFG_STACK_DIAG_WORDS,    CFG_PRIO_DIAG,    s_stack_diag,   &s_tcb[TASK_ID_DIAG]    },
};

static clock_source_t s_clock_source;

void app_start(clock_source_t clock_source)
{
    s_clock_source = clock_source;

    s_sample_queue = xQueueCreateStatic(CFG_SAMPLE_QUEUE_LEN, sizeof(sensor_sample_t),
                                        s_sample_queue_storage, &s_sample_queue_cb);
    s_diag_queue   = xQueueCreateStatic(CFG_DIAG_QUEUE_LEN, sizeof(diag_msg_t),
                                        s_diag_queue_storage, &s_diag_queue_cb);
    /* Trigger level 1: wake the RX task as soon as any byte arrives. */
    s_rx_stream    = xStreamBufferCreateStatic(sizeof(s_rx_stream_storage), 1U,
                                               s_rx_stream_storage, &s_rx_stream_cb);
    configASSERT(s_sample_queue != NULL);
    configASSERT(s_diag_queue != NULL);
    configASSERT(s_rx_stream != NULL);

    vQueueAddToRegistry(s_sample_queue, "samples");
    vQueueAddToRegistry(s_diag_queue, "diag");

    for (uint32_t i = 0U; i < (uint32_t)TASK_ID_COUNT; i++)
    {
        const task_def_t *d = &s_task_defs[i];
        s_task[i] = xTaskCreateStatic(d->fn, d->name, d->stack_words, NULL,
                                      d->priority, d->stack, d->tcb);
        configASSERT(s_task[i] != NULL);
    }

    vTaskStartScheduler();

    /* Only reached if the scheduler could not start (impossible with static
     * idle-task memory, but never fall off the end of a noreturn function). */
    configASSERT(0);
    for (;;)
    {
    }
}

QueueHandle_t app_sample_queue(void)
{
    return s_sample_queue;
}

QueueHandle_t app_diag_queue(void)
{
    return s_diag_queue;
}

StreamBufferHandle_t app_rx_stream(void)
{
    return s_rx_stream;
}

TaskHandle_t app_task_handle(task_id_t id)
{
    return ((uint32_t)id < (uint32_t)TASK_ID_COUNT) ? s_task[id] : NULL;
}

clock_source_t app_clock_source(void)
{
    return s_clock_source;
}

bool diag_post(uint8_t type, const uint8_t *payload, uint8_t len)
{
    diag_msg_t m;

    if ((len > PKT_MAX_PAYLOAD) || ((len > 0U) && (payload == NULL)))
    {
        ctr_inc(&g_sys.diag_queue_drops);
        return false;
    }
    m.type = type;
    m.len  = len;
    for (uint8_t i = 0U; i < len; i++)
    {
        m.payload[i] = payload[i];
    }

    /* Timeout 0: a producer (including the 50 Hz path) must never wait for
     * the UART. A full queue is a counted, reported fault, not a stall. */
    if (xQueueSend(s_diag_queue, &m, 0U) != pdTRUE)
    {
        ctr_inc(&g_sys.diag_queue_drops);
        return false;
    }
    return true;
}
