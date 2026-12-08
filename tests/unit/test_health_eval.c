/* UT-HLT: fault detection conditions and timeouts (SW-MON-*) */
#include <string.h>

#include "unity.h"
#include "health_eval.h"

static health_eval_state_t st;
static health_thresholds_t thr;
static health_inputs_t in;
static bool cond[FAULT_COUNT];

void setUp(void)
{
    health_eval_init(&st);
    health_thresholds_default(&thr);
    memset(&in, 0, sizeof(in));
    in.sensor_ready = true;
    memset(cond, 0, sizeof(cond));
}
void tearDown(void) {}

/* Advance time; acquisition alive and fresh samples unless told otherwise */
static void step(uint32_t now, bool hb_alive, bool fresh)
{
    in.now_ms = now;
    if (hb_alive) { in.acq_heartbeat++; }
    if (fresh) { in.last_valid_sample_ms = now; }
    health_eval(&st, &thr, &in, cond);
}

static int count_active(void)
{
    int n = 0;
    for (int i = 0; i < FAULT_COUNT; i++) { n += cond[i] ? 1 : 0; }
    return n;
}

/* UT-HLT-001: healthy inputs -> no conditions */
static void test_healthy(void)
{
    for (uint32_t t = 0; t < 2000; t += 50) { step(t, true, true); }
    TEST_ASSERT_EQUAL_INT(0, count_active());
}

/* UT-HLT-002: stale sample threshold is strict (> timeout) */
static void test_stale(void)
{
    step(0, true, true);
    step(thr.stale_timeout_ms, true, false);
    TEST_ASSERT_FALSE(cond[FAULT_SAMPLE_STALE]);
    step(thr.stale_timeout_ms + 1, true, false);
    TEST_ASSERT_TRUE(cond[FAULT_SAMPLE_STALE]);
    step(thr.stale_timeout_ms + 2, true, true);
    TEST_ASSERT_FALSE(cond[FAULT_SAMPLE_STALE]);
}

/* UT-HLT-003: heartbeat timeout */
static void test_heartbeat(void)
{
    step(1000, true, true);
    step(1000 + thr.heartbeat_timeout_ms, false, true);
    TEST_ASSERT_FALSE(cond[FAULT_ACQ_HEARTBEAT_FAIL]);
    step(1001 + thr.heartbeat_timeout_ms, false, true);
    TEST_ASSERT_TRUE(cond[FAULT_ACQ_HEARTBEAT_FAIL]);
    TEST_ASSERT_EQUAL_UINT32(thr.heartbeat_timeout_ms + 1,
                             health_eval_heartbeat_age(&st, 1001 + thr.heartbeat_timeout_ms));
    step(1100 + thr.heartbeat_timeout_ms, true, true);
    TEST_ASSERT_FALSE(cond[FAULT_ACQ_HEARTBEAT_FAIL]);
}

/* UT-HLT-004: I2C and data-invalid consecutive-count thresholds */
static void test_consecutive_thresholds(void)
{
    in.i2c_consec_fail = thr.i2c_fail_threshold - 1;
    in.data_invalid_consec = thr.data_invalid_threshold - 1;
    step(0, true, true);
    TEST_ASSERT_FALSE(cond[FAULT_I2C_READ_FAIL]);
    TEST_ASSERT_FALSE(cond[FAULT_DATA_INVALID]);
    in.i2c_consec_fail++;
    in.data_invalid_consec++;
    step(50, true, true);
    TEST_ASSERT_TRUE(cond[FAULT_I2C_READ_FAIL]);
    TEST_ASSERT_TRUE(cond[FAULT_DATA_INVALID]);
}

/* UT-HLT-005: sensor init failure */
static void test_sensor_init(void)
{
    in.sensor_ready = false;
    step(0, true, true);
    TEST_ASSERT_TRUE(cond[FAULT_SENS_INIT_FAIL]);
}

/* UT-HLT-006: rate-type faults are present only in cycles where the counter
 * increased; counts before the first cycle are baseline, not new events */
static void test_rate_faults(void)
{
    in.uart_invalid_total = 7;
    in.queue_drops_total = 3;
    in.diag_fail_total = 1;
    step(0, true, true);
    TEST_ASSERT_FALSE(cond[FAULT_UART_PACKET_INVALID]);
    TEST_ASSERT_FALSE(cond[FAULT_QUEUE_OVERFLOW]);
    TEST_ASSERT_FALSE(cond[FAULT_DIAGNOSTIC_OUTPUT_FAIL]);

    in.uart_invalid_total++;
    in.queue_drops_total += 5;
    in.diag_fail_total++;
    step(50, true, true);
    TEST_ASSERT_TRUE(cond[FAULT_UART_PACKET_INVALID]);
    TEST_ASSERT_TRUE(cond[FAULT_QUEUE_OVERFLOW]);
    TEST_ASSERT_TRUE(cond[FAULT_DIAGNOSTIC_OUTPUT_FAIL]);

    step(100, true, true);
    TEST_ASSERT_EQUAL_INT(0, count_active());
}

/* UT-HLT-007: counter wrap-around still detected (uses !=) */
static void test_counter_wrap(void)
{
    in.queue_drops_total = 0xFFFFFFFFu;
    step(0, true, true);
    in.queue_drops_total = 0;
    step(50, true, true);
    TEST_ASSERT_TRUE(cond[FAULT_QUEUE_OVERFLOW]);
}

/* UT-HLT-008: stale timing is wrap-safe across the tick */
static void test_stale_wrap(void)
{
    in.last_valid_sample_ms = 0xFFFFFFF0u;
    in.now_ms = 0x00000010u;          /* 32 ms later */
    health_eval(&st, &thr, &in, cond);
    TEST_ASSERT_FALSE(cond[FAULT_SAMPLE_STALE]);
    in.now_ms = 0xFFFFFFF0u + thr.stale_timeout_ms + 1;
    health_eval(&st, &thr, &in, cond);
    TEST_ASSERT_TRUE(cond[FAULT_SAMPLE_STALE]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_healthy);
    RUN_TEST(test_stale);
    RUN_TEST(test_heartbeat);
    RUN_TEST(test_consecutive_thresholds);
    RUN_TEST(test_sensor_init);
    RUN_TEST(test_rate_faults);
    RUN_TEST(test_counter_wrap);
    RUN_TEST(test_stale_wrap);
    return UNITY_END();
}
