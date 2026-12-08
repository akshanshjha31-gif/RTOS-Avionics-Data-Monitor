/* UT-CONV: raw/physical/wire conversion (SW-SNS-004) */
#include <math.h>

#include "unity.h"
#include "sensor_convert.h"

void setUp(void) {}
void tearDown(void) {}

/* UT-CONV-001: scale tables match the datasheet */
static void test_scale_tables(void)
{
    TEST_ASSERT_EQUAL_FLOAT(16384.0f, conv_accel_lsb_per_g(0));
    TEST_ASSERT_EQUAL_FLOAT(2048.0f,  conv_accel_lsb_per_g(3));
    TEST_ASSERT_EQUAL_FLOAT(0.0f,     conv_accel_lsb_per_g(4));
    TEST_ASSERT_EQUAL_FLOAT(131.0f,   conv_gyro_lsb_per_dps(0));
    TEST_ASSERT_EQUAL_FLOAT(16.4f,    conv_gyro_lsb_per_dps(3));
    TEST_ASSERT_EQUAL_FLOAT(0.0f,     conv_gyro_lsb_per_dps(9));
}

/* UT-CONV-002: known raw values to physical units at +/-2 g, +/-250 dps */
static void test_raw_to_phys(void)
{
    const int16_t raw[RAW_COUNT] = { 16384, -8192, 0, 0, 131, -262, 13100 };
    sensor_phys_t p;
    TEST_ASSERT_TRUE(conv_raw_to_phys(raw, 0, 0, &p));
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, 1.0f,  p.accel_g[0]);
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, -0.5f, p.accel_g[1]);
    TEST_ASSERT_FLOAT_WITHIN(1e-6f, 0.0f,  p.accel_g[2]);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, 1.0f,  p.gyro_dps[0]);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, -2.0f, p.gyro_dps[1]);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 100.0f, p.gyro_dps[2]);
    /* temp: raw 0 -> 36.53 C */
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 36.53f, p.temp_c);
}

/* UT-CONV-003: temperature formula T = raw/340 + 36.53 */
static void test_temperature(void)
{
    int16_t raw[RAW_COUNT] = { 0 };
    sensor_phys_t p;
    raw[RAW_TEMP] = -4260;   /* -4260 / 340 + 36.53 = 24.00 C */
    TEST_ASSERT_TRUE(conv_raw_to_phys(raw, 0, 0, &p));
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 24.0f, p.temp_c);
}

/* UT-CONV-004: invalid range settings rejected, output untouched */
static void test_invalid_range(void)
{
    const int16_t raw[RAW_COUNT] = { 1, 1, 1, 1, 1, 1, 1 };
    sensor_phys_t p = { { 7.0f, 7.0f, 7.0f }, { 7.0f, 7.0f, 7.0f }, 7.0f };
    TEST_ASSERT_FALSE(conv_raw_to_phys(raw, 4, 0, &p));
    TEST_ASSERT_FALSE(conv_raw_to_phys(raw, 0, 4, &p));
    TEST_ASSERT_EQUAL_FLOAT(7.0f, p.accel_g[0]);
}

/* UT-CONV-005: big-endian combine covers sign boundary */
static void test_be16(void)
{
    TEST_ASSERT_EQUAL_INT16(0,      conv_be16_to_i16(0x00, 0x00));
    TEST_ASSERT_EQUAL_INT16(32767,  conv_be16_to_i16(0x7F, 0xFF));
    TEST_ASSERT_EQUAL_INT16(-32768, conv_be16_to_i16(0x80, 0x00));
    TEST_ASSERT_EQUAL_INT16(-1,     conv_be16_to_i16(0xFF, 0xFF));
    TEST_ASSERT_EQUAL_INT16(0x1234, conv_be16_to_i16(0x12, 0x34));
}

/* UT-CONV-006: saturation detection on accel/gyro channels only */
static void test_saturation(void)
{
    int16_t raw[RAW_COUNT] = { 0 };
    TEST_ASSERT_FALSE(conv_raw_saturated(raw));
    raw[RAW_TEMP] = 32767;                 /* temperature is not checked */
    TEST_ASSERT_FALSE(conv_raw_saturated(raw));
    raw[RAW_GZ] = -32768;
    TEST_ASSERT_TRUE(conv_raw_saturated(raw));
    raw[RAW_GZ] = 0;
    raw[RAW_AX] = 32767;
    TEST_ASSERT_TRUE(conv_raw_saturated(raw));
}

/* UT-CONV-007: wire conversion saturates and handles NaN/Inf */
static void test_to_i16_sat(void)
{
    TEST_ASSERT_EQUAL_INT16(1000,   conv_to_i16_sat(1.0f, 1000.0f));
    TEST_ASSERT_EQUAL_INT16(-1235,  conv_to_i16_sat(-1.2345f, 1000.0f));  /* rounds */
    TEST_ASSERT_EQUAL_INT16(32767,  conv_to_i16_sat(40.0f, 1000.0f));
    TEST_ASSERT_EQUAL_INT16(-32768, conv_to_i16_sat(-40.0f, 1000.0f));
    TEST_ASSERT_EQUAL_INT16(0,      conv_to_i16_sat(NAN, 1000.0f));
    TEST_ASSERT_EQUAL_INT16(32767,  conv_to_i16_sat(INFINITY, 1.0f));
    TEST_ASSERT_EQUAL_INT16(-32768, conv_to_i16_sat(-INFINITY, 1.0f));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_scale_tables);
    RUN_TEST(test_raw_to_phys);
    RUN_TEST(test_temperature);
    RUN_TEST(test_invalid_range);
    RUN_TEST(test_be16);
    RUN_TEST(test_saturation);
    RUN_TEST(test_to_i16_sat);
    return UNITY_END();
}
