/**
 * @file    seq_tracker.c
 * @brief   Sequence number classification. See seq_tracker.h for rules.
 */
#include "seq_tracker.h"

#include <stddef.h>

#define SEQ_HALF_RANGE  (0x8000U)

void seq_tracker_reset(seq_tracker_t *t)
{
    if (t != NULL)
    {
        t->have_last = false;
        t->last = 0U;
    }
}

seq_class_t seq_tracker_check(seq_tracker_t *t, uint16_t seq, uint16_t *missing)
{
    uint16_t lost = 0U;
    seq_class_t c;

    if (t == NULL)
    {
        return SEQ_OUT_OF_ORDER;
    }

    if (!t->have_last)
    {
        t->have_last = true;
        t->last = seq;
        c = SEQ_FIRST;
    }
    else
    {
        /* Modulo-2^16 distance; the cast makes wrap-around (0xFFFF -> 0)
         * a delta of 1 rather than a large negative jump. */
        const uint16_t delta = (uint16_t)(seq - t->last);

        if (delta == 0U)
        {
            c = SEQ_DUPLICATE;
        }
        else if (delta >= SEQ_HALF_RANGE)
        {
            c = SEQ_OUT_OF_ORDER;
        }
        else
        {
            lost = (uint16_t)(delta - 1U);
            c = (lost == 0U) ? SEQ_IN_ORDER : SEQ_GAP;
            t->last = seq;
        }
    }

    if (missing != NULL)
    {
        *missing = lost;
    }
    return c;
}

bool seq_class_accepted(seq_class_t c)
{
    return (c == SEQ_FIRST) || (c == SEQ_IN_ORDER) || (c == SEQ_GAP);
}
