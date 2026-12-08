/* UT-PKT: frame encoder and receive state machine (SW-COM-001..006) */
#include <string.h>

#include "unity.h"
#include "packet.h"
#include "crc16.h"

static pkt_parser_t p;
static pkt_frame_t  out;

void setUp(void)
{
    pkt_parser_init(&p);
    memset(&out, 0, sizeof(out));
}
void tearDown(void) {}

/* Feed a buffer; return the last non-NONE result and count frames. */
static pkt_result_t feed_all(const uint8_t *buf, size_t n, uint32_t t, int *frames)
{
    pkt_result_t last = PKT_RES_NONE;
    for (size_t i = 0; i < n; i++)
    {
        const pkt_result_t r = pkt_parser_feed(&p, buf[i], t, &out);
        if (r != PKT_RES_NONE) { last = r; }
        if ((r == PKT_RES_FRAME) && (frames != NULL)) { (*frames)++; }
    }
    return last;
}

/* UT-PKT-001: encode/decode round trip with payload */
static void test_round_trip(void)
{
    const uint8_t payload[] = { 1, 2, 3, 4, 5 };
    uint8_t buf[PKT_MAX_FRAME];
    const size_t n = pkt_encode(0x42, 0xBEEF, payload, sizeof(payload), buf, sizeof(buf));
    TEST_ASSERT_EQUAL_UINT(PKT_OVERHEAD + 5, n);

    int frames = 0;
    TEST_ASSERT_EQUAL(PKT_RES_FRAME, feed_all(buf, n, 0, &frames));
    TEST_ASSERT_EQUAL_INT(1, frames);
    TEST_ASSERT_EQUAL_HEX8(0x42, out.type);
    TEST_ASSERT_EQUAL_HEX16(0xBEEF, out.seq);
    TEST_ASSERT_EQUAL_UINT8(5, out.len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, out.payload, 5);
}

/* UT-PKT-002: wire layout is little-endian as specified in the ICD */
static void test_wire_layout(void)
{
    const uint8_t payload[] = { 0xAA };
    uint8_t buf[PKT_MAX_FRAME];
    const size_t n = pkt_encode(0x05, 0x0102, payload, 1, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_UINT(10, n);
    TEST_ASSERT_EQUAL_HEX8(0xA5, buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0x5A, buf[1]);
    TEST_ASSERT_EQUAL_HEX8(PKT_PROTOCOL_VERSION, buf[2]);
    TEST_ASSERT_EQUAL_HEX8(0x05, buf[3]);
    TEST_ASSERT_EQUAL_HEX8(0x02, buf[4]);   /* seq low byte first */
    TEST_ASSERT_EQUAL_HEX8(0x01, buf[5]);
    TEST_ASSERT_EQUAL_HEX8(0x01, buf[6]);
    TEST_ASSERT_EQUAL_HEX8(0xAA, buf[7]);
    const uint16_t crc = crc16_compute(&buf[2], 6);
    TEST_ASSERT_EQUAL_HEX8(crc & 0xFF, buf[8]);
    TEST_ASSERT_EQUAL_HEX8(crc >> 8, buf[9]);
}

/* UT-PKT-003: zero-length payload */
static void test_zero_length(void)
{
    uint8_t buf[PKT_MAX_FRAME];
    const size_t n = pkt_encode(0x05, 7, NULL, 0, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_UINT(PKT_OVERHEAD, n);
    TEST_ASSERT_EQUAL(PKT_RES_FRAME, feed_all(buf, n, 0, NULL));
    TEST_ASSERT_EQUAL_UINT8(0, out.len);
}

/* UT-PKT-004: maximum payload accepted */
static void test_max_payload(void)
{
    uint8_t payload[PKT_MAX_PAYLOAD];
    uint8_t buf[PKT_MAX_FRAME];
    for (unsigned i = 0; i < PKT_MAX_PAYLOAD; i++) { payload[i] = (uint8_t)i; }
    const size_t n = pkt_encode(1, 1, payload, PKT_MAX_PAYLOAD, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_UINT(PKT_MAX_FRAME, n);
    TEST_ASSERT_EQUAL(PKT_RES_FRAME, feed_all(buf, n, 0, NULL));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, out.payload, PKT_MAX_PAYLOAD);
}

/* UT-PKT-005: corrupted CRC rejected */
static void test_bad_crc(void)
{
    const uint8_t payload[] = { 9, 8, 7 };
    uint8_t buf[PKT_MAX_FRAME];
    const size_t n = pkt_encode(1, 1, payload, 3, buf, sizeof(buf));
    buf[n - 1] ^= 0x01;
    int frames = 0;
    TEST_ASSERT_EQUAL(PKT_RES_ERR_CRC, feed_all(buf, n, 0, &frames));
    TEST_ASSERT_EQUAL_INT(0, frames);
}

/* UT-PKT-006: corrupted payload byte detected by CRC */
static void test_payload_corruption(void)
{
    const uint8_t payload[] = { 9, 8, 7 };
    uint8_t buf[PKT_MAX_FRAME];
    const size_t n = pkt_encode(1, 1, payload, 3, buf, sizeof(buf));
    buf[8] ^= 0x80;
    TEST_ASSERT_EQUAL(PKT_RES_ERR_CRC, feed_all(buf, n, 0, NULL));
}

/* UT-PKT-007: LEN > max is rejected as soon as it arrives, before any
 * payload is stored (no buffer overrun possible) */
static void test_length_too_large(void)
{
    const uint8_t hdr[] = { 0xA5, 0x5A, PKT_PROTOCOL_VERSION, 1, 0, 0, PKT_MAX_PAYLOAD + 1 };
    pkt_result_t last = PKT_RES_NONE;
    for (size_t i = 0; i < sizeof(hdr); i++)
    {
        last = pkt_parser_feed(&p, hdr[i], 0, &out);
    }
    TEST_ASSERT_EQUAL(PKT_RES_ERR_LENGTH, last);
    TEST_ASSERT_EQUAL(PKT_ST_SYNC1, p.state);

    /* 255 is the largest representable LEN */
    pkt_parser_init(&p);
    const uint8_t hdr2[] = { 0xA5, 0x5A, PKT_PROTOCOL_VERSION, 1, 0, 0, 0xFF };
    last = feed_all(hdr2, sizeof(hdr2), 0, NULL);
    TEST_ASSERT_EQUAL(PKT_RES_ERR_LENGTH, last);
}

/* UT-PKT-008: unsupported protocol version rejected */
static void test_bad_version(void)
{
    const uint8_t bytes[] = { 0xA5, 0x5A, 0x7F };
    TEST_ASSERT_EQUAL(PKT_RES_ERR_VERSION, feed_all(bytes, 3, 0, NULL));
    TEST_ASSERT_EQUAL(PKT_ST_SYNC1, p.state);
}

/* UT-PKT-009: resynchronisation after garbage and repeated sync bytes */
static void test_resync(void)
{
    uint8_t buf[PKT_MAX_FRAME + 8];
    const uint8_t garbage[] = { 0x00, 0xA5, 0x00, 0xFF, 0xA5 };  /* ends with A5 */
    memcpy(buf, garbage, sizeof(garbage));
    const uint8_t payload[] = { 0x11 };
    const size_t n = pkt_encode(3, 3, payload, 1, buf + sizeof(garbage),
                                sizeof(buf) - sizeof(garbage));
    /* stream: ... A5 | A5 5A ... : a repeated SYNC1 must not lose the frame */
    int frames = 0;
    feed_all(buf, sizeof(garbage) + n, 0, &frames);
    TEST_ASSERT_EQUAL_INT(1, frames);
    TEST_ASSERT_EQUAL_HEX8(0x11, out.payload[0]);
}

/* UT-PKT-010: incomplete frame abandoned after inter-byte timeout, and the
 * next complete frame is still received */
static void test_interbyte_timeout(void)
{
    const uint8_t payload[] = { 1, 2, 3, 4 };
    uint8_t buf[PKT_MAX_FRAME];
    const size_t n = pkt_encode(1, 1, payload, 4, buf, sizeof(buf));

    feed_all(buf, 6, 100, NULL);                       /* partial */
    TEST_ASSERT_FALSE(pkt_parser_check_timeout(&p, 110, 20));
    TEST_ASSERT_TRUE(pkt_parser_check_timeout(&p, 121, 20));
    TEST_ASSERT_EQUAL(PKT_ST_SYNC1, p.state);
    TEST_ASSERT_FALSE(pkt_parser_check_timeout(&p, 500, 20)); /* idle: no event */

    int frames = 0;
    feed_all(buf, n, 200, &frames);
    TEST_ASSERT_EQUAL_INT(1, frames);
}

/* UT-PKT-011: timeout check is wrap-safe across the 32-bit tick */
static void test_timeout_wrap(void)
{
    const uint8_t b[] = { 0xA5, 0x5A };
    feed_all(b, 2, 0xFFFFFFF0u, NULL);
    TEST_ASSERT_FALSE(pkt_parser_check_timeout(&p, 0x00000002u, 20)); /* 18 ms */
    TEST_ASSERT_TRUE(pkt_parser_check_timeout(&p, 0x00000005u, 20));  /* 21 ms */
}

/* UT-PKT-012: encoder argument validation */
static void test_encode_rejects_bad_args(void)
{
    uint8_t buf[PKT_MAX_FRAME];
    uint8_t payload[PKT_MAX_PAYLOAD + 1] = { 0 };
    TEST_ASSERT_EQUAL_UINT(0, pkt_encode(1, 1, payload, PKT_MAX_PAYLOAD + 1, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_UINT(0, pkt_encode(1, 1, payload, 10, buf, PKT_OVERHEAD + 9));
    TEST_ASSERT_EQUAL_UINT(0, pkt_encode(1, 1, NULL, 3, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_UINT(0, pkt_encode(1, 1, payload, 3, NULL, sizeof(buf)));
}

/* UT-PKT-013: back-to-back frames all received */
static void test_back_to_back(void)
{
    uint8_t buf[3 * PKT_MAX_FRAME];
    size_t total = 0;
    for (uint16_t s = 0; s < 3; s++)
    {
        const uint8_t pl[] = { (uint8_t)s };
        total += pkt_encode(1, s, pl, 1, buf + total, sizeof(buf) - total);
    }
    int frames = 0;
    feed_all(buf, total, 0, &frames);
    TEST_ASSERT_EQUAL_INT(3, frames);
    TEST_ASSERT_EQUAL_HEX16(2, out.seq);
}

/* UT-PKT-014: random byte noise never produces an out-of-bounds write and
 * almost never a false frame (sanitizers check bounds) */
static void test_noise_robustness(void)
{
    uint32_t x = 12345u;   /* fixed seed: reproducible */
    int frames = 0;
    for (int i = 0; i < 200000; i++)
    {
        x = x * 1103515245u + 12345u;
        const uint8_t b = (uint8_t)(x >> 16);
        if (pkt_parser_feed(&p, b, (uint32_t)i, &out) == PKT_RES_FRAME) { frames++; }
        TEST_ASSERT_TRUE(p.index <= PKT_MAX_PAYLOAD);
    }
    /* A false frame needs sync + version + CRC match: expect very few. */
    TEST_ASSERT_LESS_THAN_INT(5, frames);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_round_trip);
    RUN_TEST(test_wire_layout);
    RUN_TEST(test_zero_length);
    RUN_TEST(test_max_payload);
    RUN_TEST(test_bad_crc);
    RUN_TEST(test_payload_corruption);
    RUN_TEST(test_length_too_large);
    RUN_TEST(test_bad_version);
    RUN_TEST(test_resync);
    RUN_TEST(test_interbyte_timeout);
    RUN_TEST(test_timeout_wrap);
    RUN_TEST(test_encode_rejects_bad_args);
    RUN_TEST(test_back_to_back);
    RUN_TEST(test_noise_robustness);
    return UNITY_END();
}
