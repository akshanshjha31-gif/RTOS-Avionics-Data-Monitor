/**
 * @file    fault_manager.h
 * @brief   Central fault state machine, counters and history.
 *
 * Every fault follows the same lifecycle:
 *
 *      INACTIVE --(condition present)--> ACTIVE
 *      ACTIVE   --(condition absent)---> RECOVERING (recovery timer starts)
 *      RECOVERING --(condition present)--> ACTIVE   (timer restarts)
 *      RECOVERING --(absent for recovery_ms)--> INACTIVE (CLEAR event)
 *
 * A fault is never cleared directly: the only path to INACTIVE is the
 * documented recovery criterion "condition continuously absent for
 * recovery_ms". RECOVERING still counts as active for system state.
 *
 * Active state vs history:
 *  - active mask   : faults currently ACTIVE or RECOVERING
 *  - history mask  : faults that have been active since boot or since the
 *                    last CLEAR_HISTORY command (which cannot clear active
 *                    faults)
 *  - event counters: monotonic per-fault set counts, never cleared
 *  - event log     : ring buffer of the most recent set/clear transitions
 *
 * Ownership: only the health task calls fm_update(). Other tasks never
 * touch fault state directly; they publish counters (sys_counters.h).
 */
#ifndef FAULT_MANAGER_H
#define FAULT_MANAGER_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    FAULT_SENS_INIT_FAIL = 0,
    FAULT_I2C_READ_FAIL,
    FAULT_UART_PACKET_INVALID,
    FAULT_SAMPLE_STALE,
    FAULT_DATA_INVALID,
    FAULT_ACQ_HEARTBEAT_FAIL,
    FAULT_QUEUE_OVERFLOW,
    FAULT_DIAGNOSTIC_OUTPUT_FAIL,
    FAULT_COUNT
} fault_code_t;

typedef enum
{
    SEV_WARNING  = 1,   /**< degraded diagnostics, data still usable     */
    SEV_MAJOR    = 2,   /**< output data unavailable or untrustworthy    */
    SEV_CRITICAL = 3    /**< core function lost; watchdog reset follows  */
} fault_severity_t;

typedef enum
{
    FSTATE_INACTIVE = 0,
    FSTATE_ACTIVE,
    FSTATE_RECOVERING
} fault_state_t;

typedef enum
{
    SYS_STATE_INIT = 0,
    SYS_STATE_NORMAL,
    SYS_STATE_DEGRADED,   /**< any WARNING or MAJOR fault active  */
    SYS_STATE_FAULT       /**< any CRITICAL fault active          */
} system_state_t;

typedef enum
{
    FM_EVT_NONE = 0,
    FM_EVT_SET,
    FM_EVT_CLEAR
} fm_event_t;

typedef struct
{
    const char      *name;
    fault_severity_t severity;
    uint32_t         recovery_ms;
} fault_def_t;

typedef struct
{
    fault_state_t state;
    uint32_t      set_count;      /**< monotonic                         */
    uint32_t      last_set_ms;
    uint32_t      last_clear_ms;
    uint32_t      ok_since_ms;    /**< start of current recovery window  */
} fault_record_t;

#define FM_LOG_SIZE  (16U)

typedef struct
{
    uint32_t tick_ms;
    uint8_t  code;
    uint8_t  event;              /**< fm_event_t */
} fm_log_entry_t;

typedef struct
{
    const fault_def_t *defs;
    fault_record_t     rec[FAULT_COUNT];
    uint16_t           history_mask;
    fm_log_entry_t     log[FM_LOG_SIZE];
    uint8_t            log_head;     /**< next write index               */
    uint8_t            log_count;
} fault_manager_t;

/** Default definitions table (severity + recovery time per fault). */
const fault_def_t *fm_default_defs(void);

void fm_init(fault_manager_t *fm, const fault_def_t *defs);

/**
 * Evaluate one fault for the current monitoring cycle.
 * @param condition_present  true if the detection condition holds now.
 * @return the transition that occurred, if any.
 */
fm_event_t fm_update(fault_manager_t *fm, fault_code_t code,
                     bool condition_present, uint32_t now_ms);

bool           fm_is_active(const fault_manager_t *fm, fault_code_t code);
uint16_t       fm_active_mask(const fault_manager_t *fm);
uint16_t       fm_history_mask(const fault_manager_t *fm);
uint32_t       fm_set_count(const fault_manager_t *fm, fault_code_t code);
fault_state_t  fm_state(const fault_manager_t *fm, fault_code_t code);
system_state_t fm_system_state(const fault_manager_t *fm);
fault_severity_t fm_severity(const fault_manager_t *fm, fault_code_t code);

/** Clear history for faults that are not active. Active faults and event
 *  counters are left untouched. */
void fm_clear_history(fault_manager_t *fm);

/** Read log entry @p i, 0 = oldest. @return false if out of range. */
bool fm_log_get(const fault_manager_t *fm, uint8_t i, fm_log_entry_t *out);

#endif /* FAULT_MANAGER_H */
