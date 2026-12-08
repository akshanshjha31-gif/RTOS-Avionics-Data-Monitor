/**
 * @file    fault_injection.c
 * @brief   Fault injection state. See fault_injection.h.
 */
#include "fault_injection.h"

#include <stdatomic.h>

#include "app_config.h"

#if CFG_ENABLE_FAULT_INJECTION

/* mode: 0 = off, 1 = on until disabled, 2 = on until expiry */
#define FI_MODE_OFF      (0U)
#define FI_MODE_FOREVER  (1U)
#define FI_MODE_TIMED    (2U)

static atomic_uint s_mode[FI_COUNT];
static atomic_uint s_expiry[FI_COUNT];

static bool id_valid(fi_id_t id)
{
    return (id > FI_NONE) && (id < FI_COUNT);
}

bool fi_set(fi_id_t id, bool enable, uint16_t duration_ms, uint32_t now_ms)
{
    if (!id_valid(id))
    {
        return false;
    }
    if (!enable)
    {
        atomic_store_explicit(&s_mode[id], FI_MODE_OFF, memory_order_release);
    }
    else if (duration_ms == 0U)
    {
        atomic_store_explicit(&s_mode[id], FI_MODE_FOREVER, memory_order_release);
    }
    else
    {
        atomic_store_explicit(&s_expiry[id], now_ms + (uint32_t)duration_ms,
                              memory_order_relaxed);
        atomic_store_explicit(&s_mode[id], FI_MODE_TIMED, memory_order_release);
    }
    return true;
}

bool fi_active(fi_id_t id, uint32_t now_ms)
{
    if (!id_valid(id))
    {
        return false;
    }
    const unsigned mode = atomic_load_explicit(&s_mode[id], memory_order_acquire);
    if (mode == FI_MODE_FOREVER)
    {
        return true;
    }
    if (mode == FI_MODE_TIMED)
    {
        const uint32_t expiry = atomic_load_explicit(&s_expiry[id], memory_order_relaxed);
        /* Signed difference handles tick wrap for durations < 2^31 ms. */
        return (int32_t)(expiry - now_ms) > 0;
    }
    return false;
}

void fi_reset_all(void)
{
    for (unsigned i = 0U; i < (unsigned)FI_COUNT; i++)
    {
        atomic_store_explicit(&s_mode[i], FI_MODE_OFF, memory_order_release);
    }
}

bool fi_compiled_in(void)
{
    return true;
}

#else /* fault injection compiled out */

bool fi_set(fi_id_t id, bool enable, uint16_t duration_ms, uint32_t now_ms)
{
    (void)id; (void)enable; (void)duration_ms; (void)now_ms;
    return false;
}

bool fi_active(fi_id_t id, uint32_t now_ms)
{
    (void)id; (void)now_ms;
    return false;
}

void fi_reset_all(void)
{
}

bool fi_compiled_in(void)
{
    return false;
}

#endif

uint8_t fi_active_mask(uint32_t now_ms)
{
    uint8_t mask = 0U;
    for (unsigned i = 1U; i < (unsigned)FI_COUNT; i++)
    {
        if (fi_active((fi_id_t)i, now_ms))
        {
            mask |= (uint8_t)(1U << i);
        }
    }
    return mask;
}
