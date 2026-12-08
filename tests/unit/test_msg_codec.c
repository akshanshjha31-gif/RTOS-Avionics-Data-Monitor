/* UT-MSG: payload codec and per-type length validation (SW-COM-004) */
#include <string.h>

#include "unity.h"
#include "messages.h"

void setUp(void) {}
void tearDown(void) {}

static pkt_frame_t make_frame(uint8_t type, const uint8_t *pl, uint8_t len)
{
    pkt_frame_t f;
    memset(&f, 0, sizeof(f));
    f.version = PKT_PROTOCOL_VERSION;
    f.type = type;
    f.len = len;
    if (len) { memcpy(f.payload, pl, len); }
    return f;
}

/* UT-MSG-001: expected lengths per PC->MCU type */
static void test_rx_length_rules(void)
{
    bool known;
    TEST_ASSERT_TRUE(msg_rx_length_ok(MSG_SIM_SENSOR, 14, &known));    TEST_ASSERT_TRUE(known);
    TEST_ASSERT_FALSE(msg_rx_length_ok(MSG_SIM_SENSOR, 13, &known));   TEST_ASSERT_TRUE(known);
    TEST_ASSERT_TRUE(msg_rx_length_ok(MSG_SET_MODE, 1, &known));
    TEST_ASSERT_TRUE(msg_rx_length_ok(MSG_FAULT_INJECT, 4, &known));
    TEST_ASSERT_TRUE(msg_rx_length_ok(MSG_CLEAR_HISTORY, 0, &known));
    TEST_ASSERT_TRUE(msg_rx_length_ok(MSG_PING, 0, &known));
    TEST_ASSERT_FALSE(msg_rx_length_ok(MSG_PING, 1, &known));
    TEST_ASSERT_FALSE(msg_rx_length_ok(0x7E, 0, &known));              TEST_ASSERT_FALSE(known);
    TEST_ASSERT_FALSE(msg_rx_length_ok(MSG_STATUS, MSG_LEN_STATUS, &known)); /* MCU->PC type */
    TEST_ASSERT_FALSE(known);
}

/* UT-MSG-002: SIM_SENSOR round trip including negative values */
static void test_sim_sensor_round_trip(void)
{
    const msg_sim_sensor_t in = { { -1000, 0, 32767 }, { -32768, 12345, -1 }, 2512 };
    uint8_t buf[PKT_MAX_PAYLOAD];
    const uint8_t len = msg_encode_sim_sensor(&in, buf);
    TEST_ASSERT_EQUAL_UINT8(MSG_LEN_SIM_SENSOR, len);
    /* -1000 = 0xFC18 little-endian */
    TEST_ASSERT_EQUAL_HEX8(0x18, buf[0]);
    TEST_ASSERT_EQUAL_HEX8(0xFC, buf[1]);

    const pkt_frame_t f = make_frame(MSG_SIM_SENSOR, buf, len);
    msg_sim_sensor_t outm;
    TEST_ASSERT_TRUE(msg_decode_sim_sensor(&f, &outm));
    TEST_ASSERT_EQUAL_INT16_ARRAY(in.accel_mg, outm.accel_mg, 3);
    TEST_ASSERT_EQUAL_INT16_ARRAY(in.gyro_cdps, outm.gyro_cdps, 3);
    TEST_ASSERT_EQUAL_INT16(in.temp_cc, outm.temp_cc);
}

/* UT-MSG-003: decoders reject wrong type or length */
static void test_decoders_reject(void)
{
    uint8_t pl[14] = { 0 };
    msg_sim_sensor_t s;
    msg_set_mode_t m;
    msg_fault_inject_t fi;
    pkt_frame_t f = make_frame(MSG_SIM_SENSOR, pl, 13);
    TEST_ASSERT_FALSE(msg_decode_sim_sensor(&f, &s));
    f = make_frame(MSG_SET_MODE, pl, 14);
    TEST_ASSERT_FALSE(msg_decode_sim_sensor(&f, &s));
    TEST_ASSERT_FALSE(msg_decode_set_mode(&f, &m));
    f = make_frame(MSG_FAULT_INJECT, pl, 3);
    TEST_ASSERT_FALSE(msg_decode_fault_inject(&f, &fi));
}

/* UT-MSG-004: FAULT_INJECT decode */
static void test_fault_inject_decode(void)
{
    const uint8_t pl[] = { 2, 1, 0xE8, 0x03 };   /* id 2, enable, 1000 ms */
    const pkt_frame_t f = make_frame(MSG_FAULT_INJECT, pl, 4);
    msg_fault_inject_t m;
    TEST_ASSERT_TRUE(msg_decode_fault_inject(&f, &m));
    TEST_ASSERT_EQUAL_UINT8(2, m.id);
    TEST_ASSERT_EQUAL_UINT8(1, m.enable);
    TEST_ASSERT_EQUAL_UINT16(1000, m.duration_ms);
}

/* UT-MSG-005: every MCU->PC encoder writes exactly its documented length
 * and fits in one frame */
static void test_encoder_lengths(void)
{
    uint8_t buf[PKT_MAX_PAYLOAD];
    msg_sensor_data_t sd = { 0 };
    msg_status_t st = { 0 };
    msg_ack_t ack = { 0 };
    msg_fault_event_t fe = { 0 };
    msg_timing_t tm = { 0 };
    msg_fault_counters_t fc = { 0 };
    msg_info_t inf = { 0 };
    TEST_ASSERT_EQUAL_UINT8(MSG_LEN_SENSOR_DATA,    msg_encode_sensor_data(&sd, buf));
    TEST_ASSERT_EQUAL_UINT8(MSG_LEN_STATUS,         msg_encode_status(&st, buf));
    TEST_ASSERT_EQUAL_UINT8(MSG_LEN_ACK,            msg_encode_ack(&ack, buf));
    TEST_ASSERT_EQUAL_UINT8(MSG_LEN_FAULT_EVENT,    msg_encode_fault_event(&fe, buf));
    TEST_ASSERT_EQUAL_UINT8(MSG_LEN_TIMING,         msg_encode_timing(&tm, buf));
    TEST_ASSERT_EQUAL_UINT8(MSG_LEN_FAULT_COUNTERS, msg_encode_fault_counters(&fc, buf));
    TEST_ASSERT_EQUAL_UINT8(MSG_LEN_INFO,           msg_encode_info(&inf, buf));
}

/* UT-MSG-006: SENSOR_DATA field order and endianness */
static void test_sensor_data_layout(void)
{
    msg_sensor_data_t sd;
    memset(&sd, 0, sizeof(sd));
    sd.sample_seq = 0x1234;
    sd.tick_ms = 0xA1B2C3D4u;
    sd.accel_mg[0] = -2;
    sd.roll_cdeg = -18000;
    sd.source = 1;
    sd.flags = 0x0102;
    uint8_t b[PKT_MAX_PAYLOAD];
    msg_encode_sensor_data(&sd, b);
    TEST_ASSERT_EQUAL_HEX8(0x34, b[0]);
    TEST_ASSERT_EQUAL_HEX8(0x12, b[1]);
    TEST_ASSERT_EQUAL_HEX8(0xD4, b[2]);
    TEST_ASSERT_EQUAL_HEX8(0xA1, b[5]);
    TEST_ASSERT_EQUAL_HEX8(0xFE, b[6]);     /* -2 low byte */
    TEST_ASSERT_EQUAL_HEX8(0xFF, b[7]);
    /* roll at offset 20: -18000 = 0xB9B0 */
    TEST_ASSERT_EQUAL_HEX8(0xB0, b[20]);
    TEST_ASSERT_EQUAL_HEX8(0xB9, b[21]);
    TEST_ASSERT_EQUAL_HEX8(1, b[24]);
    TEST_ASSERT_EQUAL_HEX8(0x02, b[25]);
    TEST_ASSERT_EQUAL_HEX8(0x01, b[26]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_rx_length_rules);
    RUN_TEST(test_sim_sensor_round_trip);
    RUN_TEST(test_decoders_reject);
    RUN_TEST(test_fault_inject_decode);
    RUN_TEST(test_encoder_lengths);
    RUN_TEST(test_sensor_data_layout);
    return UNITY_END();
}
