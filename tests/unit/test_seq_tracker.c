/* UT-SEQ: sequence-number handling (SW-COM-005) */
#include "unity.h"
#include "seq_tracker.h"

static seq_tracker_t t;
static uint16_t missing;

void setUp(void) { seq_tracker_reset(&t); missing = 0xFFFF; }
void tearDown(void) {}

/* UT-SEQ-001: first frame accepted whatever its number */
static void test_first(void)
{
    TEST_ASSERT_EQUAL(SEQ_FIRST, seq_tracker_check(&t, 4321, &missing));
    TEST_ASSERT_EQUAL_UINT16(0, missing);
}

/* UT-SEQ-002: consecutive numbers in order */
static void test_in_order(void)
{
    seq_tracker_check(&t, 10, &missing);
    TEST_ASSERT_EQUAL(SEQ_IN_ORDER, seq_tracker_check(&t, 11, &missing));
    TEST_ASSERT_EQUAL(SEQ_IN_ORDER, seq_tracker_check(&t, 12, &missing));
}

/* UT-SEQ-003: duplicate (repeated) number rejected */
static void test_duplicate(void)
{
    seq_tracker_check(&t, 10, &missing);
    TEST_ASSERT_EQUAL(SEQ_DUPLICATE, seq_tracker_check(&t, 10, &missing));
    TEST_ASSERT_FALSE(seq_class_accepted(SEQ_DUPLICATE));
    /* reference unchanged: next in-order still accepted */
    TEST_ASSERT_EQUAL(SEQ_IN_ORDER, seq_tracker_check(&t, 11, &missing));
}

/* UT-SEQ-004: gap accepted and missing count reported */
static void test_gap(void)
{
    seq_tracker_check(&t, 10, &missing);
    TEST_ASSERT_EQUAL(SEQ_GAP, seq_tracker_check(&t, 15, &missing));
    TEST_ASSERT_EQUAL_UINT16(4, missing);
    TEST_ASSERT_TRUE(seq_class_accepted(SEQ_GAP));
}

/* UT-SEQ-005: older frame rejected */
static void test_out_of_order(void)
{
    seq_tracker_check(&t, 100, &missing);
    TEST_ASSERT_EQUAL(SEQ_OUT_OF_ORDER, seq_tracker_check(&t, 99, &missing));
    TEST_ASSERT_EQUAL(SEQ_OUT_OF_ORDER, seq_tracker_check(&t, 100 - 0x7FFF, &missing));
}

/* UT-SEQ-006: wrap-around 0xFFFF -> 0x0000 is in order */
static void test_wrap(void)
{
    seq_tracker_check(&t, 0xFFFE, &missing);
    TEST_ASSERT_EQUAL(SEQ_IN_ORDER, seq_tracker_check(&t, 0xFFFF, &missing));
    TEST_ASSERT_EQUAL(SEQ_IN_ORDER, seq_tracker_check(&t, 0x0000, &missing));
    TEST_ASSERT_EQUAL(SEQ_GAP, seq_tracker_check(&t, 0x0003, &missing));
    TEST_ASSERT_EQUAL_UINT16(2, missing);
}

/* UT-SEQ-007: half-range boundary (0x7FFF ahead = gap, 0x8000 = old) */
static void test_half_range(void)
{
    seq_tracker_check(&t, 0, &missing);
    TEST_ASSERT_EQUAL(SEQ_OUT_OF_ORDER, seq_tracker_check(&t, 0x8000, &missing));
    TEST_ASSERT_EQUAL(SEQ_GAP, seq_tracker_check(&t, 0x7FFF, &missing));
    TEST_ASSERT_EQUAL_UINT16(0x7FFE, missing);
}

/* UT-SEQ-008: reset (PING) allows restarting from 0 */
static void test_reset(void)
{
    seq_tracker_check(&t, 5000, &missing);
    TEST_ASSERT_EQUAL(SEQ_OUT_OF_ORDER, seq_tracker_check(&t, 0, &missing));
    seq_tracker_reset(&t);
    TEST_ASSERT_EQUAL(SEQ_FIRST, seq_tracker_check(&t, 0, &missing));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_first);
    RUN_TEST(test_in_order);
    RUN_TEST(test_duplicate);
    RUN_TEST(test_gap);
    RUN_TEST(test_out_of_order);
    RUN_TEST(test_wrap);
    RUN_TEST(test_half_range);
    RUN_TEST(test_reset);
    return UNITY_END();
}
