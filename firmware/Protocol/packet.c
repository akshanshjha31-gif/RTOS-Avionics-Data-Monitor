/**
 * @file    packet.c
 * @brief   Frame encoder and receive state machine. See packet.h.
 */
#include "packet.h"

#include <string.h>

#include "crc16.h"

/* Indices into pkt_parser_t.header[] */
#define HDR_VERSION  (0U)
#define HDR_TYPE     (1U)
#define HDR_SEQ_L    (2U)
#define HDR_SEQ_H    (3U)
#define HDR_LEN      (4U)
#define HDR_COUNT    (5U)

static void reset(pkt_parser_t *p)
{
    p->state = PKT_ST_SYNC1;
    p->index = 0U;
}

void pkt_parser_init(pkt_parser_t *p)
{
    if (p == NULL)
    {
        return;
    }
    (void)memset(p, 0, sizeof(*p));
    reset(p);
}

bool pkt_parser_check_timeout(pkt_parser_t *p, uint32_t now_ms,
                              uint32_t timeout_ms)
{
    if ((p == NULL) || (p->state == PKT_ST_SYNC1))
    {
        return false;
    }
    /* Unsigned subtraction is wrap-safe for the 32-bit millisecond tick. */
    if ((uint32_t)(now_ms - p->last_byte_ms) > timeout_ms)
    {
        reset(p);
        return true;
    }
    return false;
}

pkt_result_t pkt_parser_feed(pkt_parser_t *p, uint8_t byte, uint32_t now_ms,
                             pkt_frame_t *out)
{
    pkt_result_t result = PKT_RES_NONE;

    if ((p == NULL) || (out == NULL))
    {
        return PKT_RES_NONE;
    }

    p->last_byte_ms = now_ms;

    switch (p->state)
    {
        case PKT_ST_SYNC1:
            if (byte == PKT_SYNC1)
            {
                p->state = PKT_ST_SYNC2;
            }
            break;

        case PKT_ST_SYNC2:
            if (byte == PKT_SYNC2)
            {
                p->state = PKT_ST_HEADER;
                p->index = 0U;
                p->running_crc = CRC16_INIT;
            }
            else if (byte != PKT_SYNC1)
            {
                /* "A5 A5 5A" must still synchronise, so a repeated SYNC1
                 * keeps us waiting for SYNC2; anything else restarts. */
                reset(p);
            }
            else
            {
                /* stay in SYNC2 */
            }
            break;

        case PKT_ST_HEADER:
            p->header[p->index] = byte;
            p->running_crc = crc16_update(p->running_crc, &byte, 1U);
            p->index++;

            if ((p->index == 1U) && (byte != PKT_PROTOCOL_VERSION))
            {
                reset(p);
                result = PKT_RES_ERR_VERSION;
            }
            else if (p->index == HDR_COUNT)
            {
                /* Validate LEN before it is used to index the payload. */
                if (p->header[HDR_LEN] > PKT_MAX_PAYLOAD)
                {
                    reset(p);
                    result = PKT_RES_ERR_LENGTH;
                }
                else
                {
                    p->frame.version = p->header[HDR_VERSION];
                    p->frame.type    = p->header[HDR_TYPE];
                    p->frame.seq     = (uint16_t)((uint16_t)p->header[HDR_SEQ_L] |
                                                  (uint16_t)((uint16_t)p->header[HDR_SEQ_H] << 8));
                    p->frame.len     = p->header[HDR_LEN];
                    p->index = 0U;
                    p->state = (p->frame.len == 0U) ? PKT_ST_CRC : PKT_ST_PAYLOAD;
                }
            }
            else
            {
                /* keep collecting header bytes */
            }
            break;

        case PKT_ST_PAYLOAD:
            /* index < len <= PKT_MAX_PAYLOAD is guaranteed by the LEN check */
            p->frame.payload[p->index] = byte;
            p->running_crc = crc16_update(p->running_crc, &byte, 1U);
            p->index++;
            if (p->index >= p->frame.len)
            {
                p->index = 0U;
                p->state = PKT_ST_CRC;
            }
            break;

        case PKT_ST_CRC:
            p->crc_bytes[p->index] = byte;
            p->index++;
            if (p->index >= PKT_CRC_SIZE)
            {
                const uint16_t rx_crc = (uint16_t)((uint16_t)p->crc_bytes[0] |
                                                   (uint16_t)((uint16_t)p->crc_bytes[1] << 8));
                if (rx_crc == p->running_crc)
                {
                    *out = p->frame;
                    result = PKT_RES_FRAME;
                }
                else
                {
                    result = PKT_RES_ERR_CRC;
                }
                reset(p);
            }
            break;

        default:
            /* Unreachable unless memory is corrupted: recover safely. */
            reset(p);
            break;
    }

    return result;
}

size_t pkt_encode(uint8_t type, uint16_t seq, const uint8_t *payload,
                  uint8_t len, uint8_t *out, size_t out_size)
{
    const size_t frame_len = (size_t)PKT_OVERHEAD + (size_t)len;

    if ((out == NULL) || (len > PKT_MAX_PAYLOAD) || (out_size < frame_len) ||
        ((len > 0U) && (payload == NULL)))
    {
        return 0U;
    }

    out[0] = PKT_SYNC1;
    out[1] = PKT_SYNC2;
    out[2] = PKT_PROTOCOL_VERSION;
    out[3] = type;
    out[4] = (uint8_t)(seq & 0xFFU);
    out[5] = (uint8_t)(seq >> 8);
    out[6] = len;
    if (len > 0U)
    {
        (void)memcpy(&out[PKT_HEADER_SIZE], payload, len);
    }

    /* CRC covers VERSION (offset 2) through the end of the payload. */
    const uint16_t crc = crc16_compute(&out[2], (size_t)(PKT_HEADER_SIZE - 2U) + len);
    out[PKT_HEADER_SIZE + len]      = (uint8_t)(crc & 0xFFU);
    out[PKT_HEADER_SIZE + len + 1U] = (uint8_t)(crc >> 8);

    return frame_len;
}
