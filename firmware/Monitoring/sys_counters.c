/**
 * @file    sys_counters.c
 * @brief   Storage and initialisation of the shared counters.
 */
#include "sys_counters.h"

sys_counters_t g_sys;

void sys_counters_init(uint32_t now_ms)
{
    /* g_sys has static storage, so the startup code has already zeroed every
     * counter. Only fields whose initial value is not zero are set here. This
     * runs before the scheduler starts. */
    ctr_set(&g_sys.acq_period_min_us, UINT32_MAX);
    ctr_set(&g_sys.last_valid_sample_ms, now_ms);
}

uint32_t sys_uart_invalid_total(void)
{
    return ctr_get(&g_sys.uart_crc_err) + ctr_get(&g_sys.uart_frame_err) +
           ctr_get(&g_sys.uart_seq_err) + ctr_get(&g_sys.uart_cmd_err) +
           ctr_get(&g_sys.uart_line_err);
}
