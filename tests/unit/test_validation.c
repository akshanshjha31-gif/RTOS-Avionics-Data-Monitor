/* UT-VAL: measurement validity checks (SW-VAL-001..004) */
#include <math.h>
#include <string.h>

#include "unity.h"
#include "validation.h"

static validation_limits_t lim;
static validation_state_t  st;

void setUp(void)
{
    validation_limits_default(&lim);
    validation_state_init(&st);
}
void tearDown(void) {}

static sensor_sample_t level_sample(bool physical)
{
    sensor_sample_t s;
    memset(&s, 0, sizeof(s));
    s.phys.accel_g[2] = 1.0f;
    s.phys.temp_c = 25.0f;
    s.has_raw = physical;
    s.source = physical ? SRC_PHYSICAL : SRC_SIMULATED;
    s.raw[RAW_AZ] = 16384;
    s.raw[RAW_AX] = 12;
    return s;
}

/* UT-VAL-001: nominal sample valid */
static void test_nominal(void)
{
    sensor_sample_t s = level_sample(true);
    TEST_ASSERT_EQUAL_HEX16(0, validation_check(&s, &lim, &st));
}

/* UT-VAL-002: range limits are inclusive at the boundary, exclusive beyond */
static void test_ranges(void)
{
    sensor_sample_t s = level_sample(false);
    s.phys.accel_g[0] = 2.0f;
    s.phys.gyro_dps[1] = -250.0f;
    TEST_ASSERT_EQUAL_HEX16(0, validation_check(&s, &lim, &st));
    s.phys.accel_g[0] = 2.01f;
    TEST_ASSERT_EQUAL_HEX16(VAL_ACCEL_RANGE, validation_check(&s, &lim, &st));
    s.phys.accel_g[0] = 0.0f;
    s.phys.gyro_dps[1] = -250.5f;
    TEST_ASSERT_EQUAL_HEX16(VAL_GYRO_RANGE, validation_check(&s, &lim, &st));
    s.phys.gyro_dps[1] = 0.0f;
    s.phys.temp_c = 86.0f;
    TEST_ASSERT_EQUAL_HEX16(VAL_TEMP_RANGE, validation_check(&s, &lim, &st));
    s.phys.temp_c = -41.0f;
    TEST_ASSERT_EQUAL_HEX16(VAL_TEMP_RANGE, validation_check(&s, &lim, &st));
}

/* UT-VAL-003: NaN and Inf detected */
static void test_not_finite(void)
{
    sensor_sample_t s = level_sample(false);
    s.phys.gyro_dps[2] = NAN;
    TEST_ASSERT_BITS(VAL_NOT_FINITE, VAL_NOT_FINITE, validation_check(&s, &lim, &st));
    s = level_sample(false);
    s.phys.accel_g[0] = INFINITY;
    TEST_ASSERT_BITS(VAL_NOT_FINITE, VAL_NOT_FINITE, validation_check(&s, &lim, &st));
    s = level_sample(false);
    s.phys.temp_c = NAN;
    TEST_ASSERT_BITS(VAL_NOT_FINITE, VAL_NOT_FINITE, validation_check(&s, &lim, &st));
}

/* UT-VAL-004: saturated raw value flagged */
static void test_saturated(void)
{
    sensor_sample_t s = level_sample(true);
    s.raw_saturated = true;
    TEST_ASSERT_BITS(VAL_SATURATED, VAL_SATURATED, validation_check(&s, &lim, &st));
}

/* UT-VAL-005: all-zero raw axes flagged (sensor asleep / bus returns 0) */
static void test_all_zero(void)
{
    sensor_sample_t s = level_sample(true);
    memset(s.raw, 0, sizeof(s.raw));
    s.raw[RAW_TEMP] = 100;
    TEST_ASSERT_BITS(VAL_ALL_ZERO, VAL_ALL_ZERO, validation_check(&s, &lim, &st));
}

/* UT-VAL-006: stuck output detected after CFG_STUCK_SAMPLE_COUNT identical
 * samples, and cleared by the next changed sample */
static void test_stuck(void)
{
    sensor_sample_t s = level_sample(true);
    for (uint16_t i = 1; i < lim.stuck_count; i++)
    {
        TEST_ASSERT_EQUAL_HEX16(0, validation_check(&s, &lim, &st));
    }
    TEST_ASSERT_EQUAL_HEX16(VAL_STUCK, validation_check(&s, &lim, &st));
    s.raw[RAW_AX]++;
    TEST_ASSERT_EQUAL_HEX16(0, validation_check(&s, &lim, &st));
}

/* UT-VAL-007: raw checks are not applied to simulated data */
static void test_sim_skips_raw_checks(void)
{
    sensor_sample_t s = level_sample(false);
    memset(s.raw, 0, sizeof(s.raw));
    for (int i = 0; i < 100; i++)
    {
        TEST_ASSERT_EQUAL_HEX16(0, validation_check(&s, &lim, &st));
    }
}

/* UT-VAL-008: NULL arguments do not crash and report invalid */
static void test_null(void)
{
    sensor_sample_t s = level_sample(true);
    TEST_ASSERT_NOT_EQUAL(0, validation_check(NULL, &lim, &st));
    TEST_ASSERT_NOT_EQUAL(0, validation_check(&s, NULL, &st));
    TEST_ASSERT_EQUAL_HEX16(0, validation_check(&s, &lim, NULL));  /* no stuck state */
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nominal);
    RUN_TEST(test_ranges);
    RUN_TEST(test_not_finite);
    RUN_TEST(test_saturated);
    RUN_TEST(test_all_zero);
    RUN_TEST(test_stuck);
    RUN_TEST(test_sim_skips_raw_checks);
    RUN_TEST(test_null);
    return UNITY_END();
}
