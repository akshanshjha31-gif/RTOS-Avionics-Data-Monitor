/**
 * @file    seq_tracker.h
 * @brief   Classification of received 16-bit sequence numbers.
 *
 * Rules (ICD section "Sequence numbers"):
 *  - The first frame after reset (or after seq_tracker_reset()) is accepted.
 *  - delta = (seq - last) mod 2^16
 *      delta == 0            -> DUPLICATE   (rejected)
 *      1 <= delta < 0x8000   -> ACCEPTED; delta-1 frames are counted missing
 *      delta >= 0x8000       -> OUT_OF_ORDER (older than last, rejected)
 *  - A PING frame resets the tracker so a restarted PC simulator whose
 *    numbering starts again at 0 is not rejected forever.
 */
#ifndef SEQ_TRACKER_H
#define SEQ_TRACKER_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    SEQ_FIRST = 0,
    SEQ_IN_ORDER,
    SEQ_GAP,           /**< accepted, but frames were missed */
    SEQ_DUPLICATE,
    SEQ_OUT_OF_ORDER
} seq_class_t;

typedef struct
{
    bool     have_last;
    uint16_t last;
} seq_tracker_t;

void seq_tracker_reset(seq_tracker_t *t);

/**
 * Classify @p seq and, if it is accepted, make it the new reference.
 * @param missing  set to the number of frames skipped (0 if none).
 */
seq_class_t seq_tracker_check(seq_tracker_t *t, uint16_t seq, uint16_t *missing);

/** @return true if the class means the frame must be processed. */
bool seq_class_accepted(seq_class_t c);

#endif /* SEQ_TRACKER_H */
