/* UT-FI: fault injection state (SW-TST-001) */
#include "unity.h"
#include "fault_injection.h"

void setUp(void) { fi_reset_all(); }
void tearDown(void) {}

/* UT-FI-001: compiled in for the default (test) configuration */
static void test_compiled_in(void)
{
    TEST_ASSERT_TRUE(fi_compiled_in());
}

/* UT-FI-002: invalid ids rejected */
static void test_invalid_ids(void)
{
    TEST_ASSERT_FALSE(fi_set(FI_NONE, true, 0, 0));
    TEST_ASSERT_FALSE(fi_set(FI_COUNT, true, 0, 0));
    TEST_ASSERT_FALSE(fi_active(FI_COUNT, 0));
}

/* UT-FI-003: indefinite injection until disabled */
static void test_forever(void)
{
    TEST_ASSERT_TRUE(fi_set(FI_I2C_FAIL, true, 0, 100));
    TEST_ASSERT_TRUE(fi_active(FI_I2C_FAIL, 1000000));
    TEST_ASSERT_FALSE(fi_active(FI_ACQ_STALL, 1000000));
    TEST_ASSERT_TRUE(fi_set(FI_I2C_FAIL, false, 0, 200));
    TEST_ASSERT_FALSE(fi_active(FI_I2C_FAIL, 300));
}

/* UT-FI-004: timed injection expires exactly at start + duration */
static void test_timed(void)
{
    fi_set(FI_DIAG_TX_FAIL, true, 500, 1000);
    TEST_ASSERT_TRUE(fi_active(FI_DIAG_TX_FAIL, 1000));
    TEST_ASSERT_TRUE(fi_active(FI_DIAG_TX_FAIL, 1499));
    TEST_ASSERT_FALSE(fi_active(FI_DIAG_TX_FAIL, 1500));
}

/* UT-FI-005: timed injection across tick wrap */
static void test_timed_wrap(void)
{
    fi_set(FI_SENSOR_CORRUPT, true, 100, 0xFFFFFFC0u);
    TEST_ASSERT_TRUE(fi_active(FI_SENSOR_CORRUPT, 0x00000010u));
    TEST_ASSERT_FALSE(fi_active(FI_SENSOR_CORRUPT, 0x00000030u));
}

/* UT-FI-006: active mask */
static void test_mask(void)
{
    fi_set(FI_I2C_FAIL, true, 0, 0);
    fi_set(FI_SENSOR_CORRUPT, true, 0, 0);
    TEST_ASSERT_EQUAL_HEX8((1u << FI_I2C_FAIL) | (1u << FI_SENSOR_CORRUPT), fi_active_mask(0));
    fi_reset_all();
    TEST_ASSERT_EQUAL_HEX8(0, fi_active_mask(0));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_compiled_in);
    RUN_TEST(test_invalid_ids);
    RUN_TEST(test_forever);
    RUN_TEST(test_timed);
    RUN_TEST(test_timed_wrap);
    RUN_TEST(test_mask);
    return UNITY_END();
}
