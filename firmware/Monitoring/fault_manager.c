/**
 * @file    fault_manager.c
 * @brief   Fault lifecycle implementation. See fault_manager.h.
 */
#include "fault_manager.h"

#include <stddef.h>
#include <string.h>

#include "app_config.h"

/* Severity and recovery criteria for each fault; detection conditions are
 * in health_eval.c. Full table: docs/software_design.md, section "Faults". */
static const fault_def_t s_default_defs[FAULT_COUNT] = {
    [FAULT_SENS_INIT_FAIL]         = { "SENS_INIT_FAIL",         SEV_MAJOR,    CFG_RECOVERY_SENSOR_MS    },
    [FAULT_I2C_READ_FAIL]          = { "I2C_READ_FAIL",          SEV_MAJOR,    CFG_RECOVERY_SENSOR_MS    },
    [FAULT_UART_PACKET_INVALID]    = { "UART_PACKET_INVALID",    SEV_WARNING,  CFG_RECOVERY_COMM_MS      },
    [FAULT_SAMPLE_STALE]           = { "SAMPLE_STALE",           SEV_MAJOR,    CFG_RECOVERY_STALE_MS     },
    [FAULT_DATA_INVALID]           = { "DATA_INVALID",           SEV_MAJOR,    CFG_RECOVERY_DATA_MS      },
    [FAULT_ACQ_HEARTBEAT_FAIL]     = { "ACQ_HEARTBEAT_FAIL",     SEV_CRITICAL, CFG_RECOVERY_HEARTBEAT_MS },
    [FAULT_QUEUE_OVERFLOW]         = { "QUEUE_OVERFLOW",         SEV_WARNING,  CFG_RECOVERY_QUEUE_MS     },
    [FAULT_DIAGNOSTIC_OUTPUT_FAIL] = { "DIAGNOSTIC_OUTPUT_FAIL", SEV_WARNING,  CFG_RECOVERY_DIAG_MS      },
};

const fault_def_t *fm_default_defs(void)
{
    return s_default_defs;
}

static bool code_valid(fault_code_t code)
{
    return ((uint32_t)code < (uint32_t)FAULT_COUNT);
}

static void log_event(fault_manager_t *fm, fault_code_t code, fm_event_t evt,
                      uint32_t now_ms)
{
    fm->log[fm->log_head].tick_ms = now_ms;
    fm->log[fm->log_head].code    = (uint8_t)code;
    fm->log[fm->log_head].event   = (uint8_t)evt;
    fm->log_head = (uint8_t)((fm->log_head + 1U) % FM_LOG_SIZE);
    if (fm->log_count < FM_LOG_SIZE)
    {
        fm->log_count++;
    }
}

void fm_init(fault_manager_t *fm, const fault_def_t *defs)
{
    if (fm == NULL)
    {
        return;
    }
    (void)memset(fm, 0, sizeof(*fm));
    fm->defs = (defs != NULL) ? defs : s_default_defs;
}

fm_event_t fm_update(fault_manager_t *fm, fault_code_t code,
                     bool condition_present, uint32_t now_ms)
{
    fm_event_t evt = FM_EVT_NONE;

    if ((fm == NULL) || !code_valid(code))
    {
        return FM_EVT_NONE;
    }

    fault_record_t *r = &fm->rec[code];

    switch (r->state)
    {
        case FSTATE_INACTIVE:
            if (condition_present)
            {
                r->state = FSTATE_ACTIVE;
                r->set_count++;
                r->last_set_ms = now_ms;
                fm->history_mask |= (uint16_t)(1U << (uint32_t)code);
                evt = FM_EVT_SET;
            }
            break;

        case FSTATE_ACTIVE:
            if (!condition_present)
            {
                r->state = FSTATE_RECOVERING;
                r->ok_since_ms = now_ms;
            }
            break;

        case FSTATE_RECOVERING:
            if (condition_present)
            {
                /* Recovery window interrupted: back to ACTIVE. This is not a
                 * new occurrence, so set_count does not change. */
                r->state = FSTATE_ACTIVE;
            }
            else if ((uint32_t)(now_ms - r->ok_since_ms) >= fm->defs[code].recovery_ms)
            {
                r->state = FSTATE_INACTIVE;
                r->last_clear_ms = now_ms;
                evt = FM_EVT_CLEAR;
            }
            else
            {
                /* still waiting for the recovery criterion */
            }
            break;

        default:
            /* Corrupted state: treat as active so it must recover properly. */
            r->state = FSTATE_ACTIVE;
            break;
    }

    if (evt != FM_EVT_NONE)
    {
        log_event(fm, code, evt, now_ms);
    }
    return evt;
}

bool fm_is_active(const fault_manager_t *fm, fault_code_t code)
{
    if ((fm == NULL) || !code_valid(code))
    {
        return false;
    }
    return fm->rec[code].state != FSTATE_INACTIVE;
}

uint16_t fm_active_mask(const fault_manager_t *fm)
{
    uint16_t mask = 0U;
    for (uint32_t i = 0U; i < (uint32_t)FAULT_COUNT; i++)
    {
        if (fm_is_active(fm, (fault_code_t)i))
        {
            mask |= (uint16_t)(1U << i);
        }
    }
    return mask;
}

uint16_t fm_history_mask(const fault_manager_t *fm)
{
    return (fm != NULL) ? fm->history_mask : 0U;
}

uint32_t fm_set_count(const fault_manager_t *fm, fault_code_t code)
{
    if ((fm == NULL) || !code_valid(code))
    {
        return 0U;
    }
    return fm->rec[code].set_count;
}

fault_state_t fm_state(const fault_manager_t *fm, fault_code_t code)
{
    if ((fm == NULL) || !code_valid(code))
    {
        return FSTATE_INACTIVE;
    }
    return fm->rec[code].state;
}

fault_severity_t fm_severity(const fault_manager_t *fm, fault_code_t code)
{
    if ((fm == NULL) || !code_valid(code))
    {
        return SEV_WARNING;
    }
    return fm->defs[code].severity;
}

system_state_t fm_system_state(const fault_manager_t *fm)
{
    system_state_t s = SYS_STATE_NORMAL;

    if (fm == NULL)
    {
        return SYS_STATE_INIT;
    }
    for (uint32_t i = 0U; i < (uint32_t)FAULT_COUNT; i++)
    {
        if (fm->rec[i].state != FSTATE_INACTIVE)
        {
            if (fm->defs[i].severity == SEV_CRITICAL)
            {
                return SYS_STATE_FAULT;
            }
            s = SYS_STATE_DEGRADED;
        }
    }
    return s;
}

void fm_clear_history(fault_manager_t *fm)
{
    if (fm == NULL)
    {
        return;
    }
    /* Keep the history bit of anything still active: history must never
     * claim a fault is gone while it is present. */
    fm->history_mask = fm_active_mask(fm);
    fm->log_head = 0U;
    fm->log_count = 0U;
}

bool fm_log_get(const fault_manager_t *fm, uint8_t i, fm_log_entry_t *out)
{
    if ((fm == NULL) || (out == NULL) || (i >= fm->log_count))
    {
        return false;
    }
    const uint8_t oldest = (uint8_t)((fm->log_head + FM_LOG_SIZE - fm->log_count) % FM_LOG_SIZE);
    *out = fm->log[(oldest + i) % FM_LOG_SIZE];
    return true;
}
