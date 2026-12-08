/**
 * @file    packet.h
 * @brief   UART frame encoder and byte-wise receive state machine.
 *
 * Frame layout (all multi-byte fields little-endian), see
 * docs/interface_control_document.md:
 *
 *   offset  size  field
 *   0       1     SYNC1   = 0xA5
 *   1       1     SYNC2   = 0x5A
 *   2       1     VERSION = PKT_PROTOCOL_VERSION
 *   3       1     TYPE
 *   4       2     SEQ     (uint16, per-direction sequence number)
 *   6       1     LEN     (payload length, 0..PKT_MAX_PAYLOAD)
 *   7       LEN   PAYLOAD
 *   7+LEN   2     CRC16   CRC-16/CCITT-FALSE over VERSION..end of PAYLOAD
 *
 * The parser validates VERSION and LEN *as soon as they arrive*, so a
 * corrupted length byte can never make it read beyond its payload buffer.
 * The parser is pure C with no RTOS dependency so it is unit-testable.
 */
#ifndef PACKET_H
#define PACKET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PKT_SYNC1               (0xA5U)
#define PKT_SYNC2               (0x5AU)
#define PKT_PROTOCOL_VERSION    (0x01U)
#define PKT_MAX_PAYLOAD         (64U)
#define PKT_HEADER_SIZE         (7U)    /* SYNC1..LEN */
#define PKT_CRC_SIZE            (2U)
#define PKT_OVERHEAD            (PKT_HEADER_SIZE + PKT_CRC_SIZE)
#define PKT_MAX_FRAME           (PKT_OVERHEAD + PKT_MAX_PAYLOAD)

/** A fully received and CRC-checked frame. */
typedef struct
{
    uint8_t  version;
    uint8_t  type;
    uint16_t seq;
    uint8_t  len;
    uint8_t  payload[PKT_MAX_PAYLOAD];
} pkt_frame_t;

typedef enum
{
    PKT_RES_NONE = 0,        /**< byte consumed, no complete frame yet     */
    PKT_RES_FRAME,           /**< valid frame copied to output             */
    PKT_RES_ERR_VERSION,     /**< unsupported protocol version             */
    PKT_RES_ERR_LENGTH,      /**< LEN exceeds PKT_MAX_PAYLOAD              */
    PKT_RES_ERR_CRC          /**< CRC mismatch                             */
} pkt_result_t;

typedef enum
{
    PKT_ST_SYNC1 = 0,
    PKT_ST_SYNC2,
    PKT_ST_HEADER,           /**< VERSION, TYPE, SEQ_L, SEQ_H, LEN */
    PKT_ST_PAYLOAD,
    PKT_ST_CRC
} pkt_state_t;

typedef struct
{
    pkt_state_t state;
    uint8_t     index;              /**< byte index within current state  */
    uint8_t     header[5];
    uint8_t     crc_bytes[PKT_CRC_SIZE];
    uint16_t    running_crc;
    uint32_t    last_byte_ms;
    pkt_frame_t frame;              /**< work area for the frame in progress */
} pkt_parser_t;

void pkt_parser_init(pkt_parser_t *p);

/**
 * Feed one received byte.
 * @param out  receives the frame when PKT_RES_FRAME is returned.
 */
pkt_result_t pkt_parser_feed(pkt_parser_t *p, uint8_t byte, uint32_t now_ms,
                             pkt_frame_t *out);

/**
 * Abandon a partially received frame if no byte arrived for
 * @p timeout_ms. Call before feeding each byte and whenever the receive
 * wait times out.
 * @return true if a partial frame was discarded.
 */
bool pkt_parser_check_timeout(pkt_parser_t *p, uint32_t now_ms,
                              uint32_t timeout_ms);

/**
 * Build a complete frame into @p out.
 * @return number of bytes written, or 0 if arguments are invalid or
 *         @p out_size is too small.
 */
size_t pkt_encode(uint8_t type, uint16_t seq, const uint8_t *payload,
                  uint8_t len, uint8_t *out, size_t out_size);

#endif /* PACKET_H */
