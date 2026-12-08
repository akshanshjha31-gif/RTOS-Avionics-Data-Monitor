/**
 * @file    sys_counters.h
 * @brief   Shared monitoring counters published by tasks and ISRs.
 *
 * Synchronisation strategy
 * ------------------------
 * Every field is a 32-bit C11 atomic. On Cortex-M3 GCC implements these
 * lock-free with LDREX/STREX, so increments are safe from any number of
 * tasks *and* ISRs, and readers can never observe a torn value. No mutex or
 * critical section is needed, and no task ever blocks on a counter.
 *
 * Counters are monotonic (never reset) so the health task can detect new
 * events by comparing with its previous snapshot; wrap-around after 2^32
 * events is handled by "!=" comparisons rather than ">".
 *
 * `volatile` is deliberately not used: atomics already provide the required
 * compiler and memory ordering guarantees.
 */
#ifndef SYS_COUNTERS_H
#define SYS_COUNTERS_H

#include <stdatomic.h>
#include <stdint.h>

typedef enum
{
    TASK_ID_HEALTH = 0,
    TASK_ID_ACQ,
    TASK_ID_COMM_RX,
    TASK_ID_PROC,
    TASK_ID_DIAG,
    TASK_ID_COUNT
} task_id_t;

typedef struct
{
    /* UART receive path (RX ISR + comm RX task) */
    atomic_uint uart_rx_ok;           /**< frames accepted                  */
    atomic_uint uart_crc_err;
    atomic_uint uart_frame_err;       /**< version, length, inter-byte timeout */
    atomic_uint uart_line_err;        /**< framing/noise/parity (ISR)       */
    atomic_uint uart_overrun;         /**< ORE flag seen (ISR)              */
    atomic_uint uart_rx_overflow;     /**< stream buffer full (ISR)         */
    atomic_uint uart_seq_err;         /**< duplicate or out-of-order        */
    atomic_uint uart_cmd_err;         /**< unknown type / wrong length      */
    atomic_uint seq_missing;          /**< frames skipped per seq gaps      */

    /* Sensor / acquisition */
    atomic_uint sensor_ready;         /**< 1 when MPU-6050 initialised      */
    atomic_uint sensor_init_failed;   /**< 1 if the last init attempt failed */
    atomic_uint mpu_who_am_i;
    atomic_uint i2c_errors;           /**< failed transactions (total)      */
    atomic_uint i2c_consec_fail;      /**< current run of failed reads      */
    atomic_uint i2c_recoveries;       /**< bus recovery sequences run       */
    atomic_uint samples_acquired;     /**< physical samples read OK         */
    atomic_uint queue_drops;          /**< samples dropped, queue full      */
    atomic_uint queue_hwm;            /**< max items seen in sample queue   */

    /* Validation / processing */
    atomic_uint invalid_samples;      /**< total invalid measurements       */
    atomic_uint data_invalid_consec;  /**< current run of invalid samples   */
    atomic_uint last_valid_sample_ms; /**< tick of last valid sample        */
    atomic_uint data_source;          /**< data_source_t currently active   */
    atomic_uint samples_processed;    /**< samples consumed by processing   */

    /* Published by the health task */
    atomic_uint active_faults;        /**< fault manager active mask        */
    atomic_uint fault_latency_max_ms; /**< worst stale/heartbeat detection  */

    /* Diagnostics */
    atomic_uint diag_queue_drops;     /**< diag queue full                  */
    atomic_uint diag_tx_fail;         /**< UART TX timeout / injected drop  */

    /* Timing (single writer each) */
    atomic_uint acq_period_min_us;
    atomic_uint acq_period_max_us;
    atomic_uint acq_exec_max_us;
    atomic_uint acq_sched_delay_max_us;
    atomic_uint acq_missed_deadlines;
    atomic_uint proc_exec_max_us;

    /* Liveness */
    atomic_uint heartbeat[TASK_ID_COUNT];
} sys_counters_t;

extern sys_counters_t g_sys;

void sys_counters_init(uint32_t now_ms);

static inline void ctr_inc(atomic_uint *c)
{
    (void)atomic_fetch_add_explicit(c, 1U, memory_order_relaxed);
}

static inline void ctr_add(atomic_uint *c, uint32_t n)
{
    (void)atomic_fetch_add_explicit(c, n, memory_order_relaxed);
}

static inline uint32_t ctr_get(const atomic_uint *c)
{
    return (uint32_t)atomic_load_explicit(c, memory_order_relaxed);
}

static inline void ctr_set(atomic_uint *c, uint32_t v)
{
    atomic_store_explicit(c, v, memory_order_relaxed);
}

/** Atomically raise @p c to @p v if v is larger. */
static inline void ctr_max(atomic_uint *c, uint32_t v)
{
    unsigned cur = atomic_load_explicit(c, memory_order_relaxed);
    while ((v > cur) &&
           !atomic_compare_exchange_weak_explicit(c, &cur, v, memory_order_relaxed,
                                                  memory_order_relaxed))
    {
        /* cur was reloaded by the failed CAS; retry */
    }
}

/** Atomically lower @p c to @p v if v is smaller. */
static inline void ctr_min(atomic_uint *c, uint32_t v)
{
    unsigned cur = atomic_load_explicit(c, memory_order_relaxed);
    while ((v < cur) &&
           !atomic_compare_exchange_weak_explicit(c, &cur, v, memory_order_relaxed,
                                                  memory_order_relaxed))
    {
    }
}

/** Total of every reason a received frame was rejected. */
uint32_t sys_uart_invalid_total(void);

#endif /* SYS_COUNTERS_H */
