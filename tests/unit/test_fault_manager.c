/* UT-FM: fault state transitions, recovery criteria, history (SW-FLT-*) */
#include "unity.h"
#include "fault_manager.h"
#include "app_config.h"

static fault_manager_t fm;

void setUp(void) { fm_init(&fm, NULL); }
void tearDown(void) {}

/* UT-FM-001: initial state - nothing active, system NORMAL */
static void test_initial(void)
{
    TEST_ASSERT_EQUAL_HEX16(0, fm_active_mask(&fm));
    TEST_ASSERT_EQUAL_HEX16(0, fm_history_mask(&fm));
    TEST_ASSERT_EQUAL(SYS_STATE_NORMAL, fm_system_state(&fm));
}

/* UT-FM-002: condition present -> SET once, counter increments once */
static void test_set(void)
{
    TEST_ASSERT_EQUAL(FM_EVT_SET, fm_update(&fm, FAULT_QUEUE_OVERFLOW, true, 100));
    TEST_ASSERT_EQUAL(FM_EVT_NONE, fm_update(&fm, FAULT_QUEUE_OVERFLOW, true, 150));
    TEST_ASSERT_TRUE(fm_is_active(&fm, FAULT_QUEUE_OVERFLOW));
    TEST_ASSERT_EQUAL_UINT32(1, fm_set_count(&fm, FAULT_QUEUE_OVERFLOW));
    TEST_ASSERT_EQUAL(SYS_STATE_DEGRADED, fm_system_state(&fm));
}

/* UT-FM-003: fault is NOT cleared until the condition has been absent
 * continuously for recovery_ms */
static void test_recovery_requires_full_window(void)
{
    const uint32_t rec = fm_default_defs()[FAULT_SAMPLE_STALE].recovery_ms;
    fm_update(&fm, FAULT_SAMPLE_STALE, true, 1000);
    TEST_ASSERT_EQUAL(FM_EVT_NONE, fm_update(&fm, FAULT_SAMPLE_STALE, false, 1050));
    TEST_ASSERT_EQUAL(FSTATE_RECOVERING, fm_state(&fm, FAULT_SAMPLE_STALE));
    TEST_ASSERT_TRUE(fm_is_active(&fm, FAULT_SAMPLE_STALE));   /* still active */
    TEST_ASSERT_EQUAL(FM_EVT_NONE, fm_update(&fm, FAULT_SAMPLE_STALE, false, 1050 + rec - 1));
    TEST_ASSERT_EQUAL(FM_EVT_CLEAR, fm_update(&fm, FAULT_SAMPLE_STALE, false, 1050 + rec));
    TEST_ASSERT_FALSE(fm_is_active(&fm, FAULT_SAMPLE_STALE));
}

/* UT-FM-004: condition returning during recovery restarts the window and
 * is not counted as a new occurrence */
static void test_recovery_interrupted(void)
{
    const uint32_t rec = fm_default_defs()[FAULT_DATA_INVALID].recovery_ms;
    fm_update(&fm, FAULT_DATA_INVALID, true, 0);
    fm_update(&fm, FAULT_DATA_INVALID, false, 100);
    fm_update(&fm, FAULT_DATA_INVALID, true, 100 + rec - 10);    /* relapse */
    TEST_ASSERT_EQUAL(FSTATE_ACTIVE, fm_state(&fm, FAULT_DATA_INVALID));
    fm_update(&fm, FAULT_DATA_INVALID, false, 100 + rec);
    TEST_ASSERT_EQUAL(FM_EVT_NONE, fm_update(&fm, FAULT_DATA_INVALID, false, 100 + rec + rec - 1));
    TEST_ASSERT_EQUAL(FM_EVT_CLEAR, fm_update(&fm, FAULT_DATA_INVALID, false, 100 + 2 * rec));
    TEST_ASSERT_EQUAL_UINT32(1, fm_set_count(&fm, FAULT_DATA_INVALID));
}

/* UT-FM-005: second occurrence after clearing increments the counter */
static void test_reoccurrence(void)
{
    const uint32_t rec = fm_default_defs()[FAULT_I2C_READ_FAIL].recovery_ms;
    fm_update(&fm, FAULT_I2C_READ_FAIL, true, 0);
    fm_update(&fm, FAULT_I2C_READ_FAIL, false, 10);
    fm_update(&fm, FAULT_I2C_READ_FAIL, false, 10 + rec);
    TEST_ASSERT_EQUAL(FM_EVT_SET, fm_update(&fm, FAULT_I2C_READ_FAIL, true, 5000));
    TEST_ASSERT_EQUAL_UINT32(2, fm_set_count(&fm, FAULT_I2C_READ_FAIL));
}

/* UT-FM-006: a CRITICAL fault puts the system in FAULT state */
static void test_critical_state(void)
{
    fm_update(&fm, FAULT_QUEUE_OVERFLOW, true, 0);
    fm_update(&fm, FAULT_ACQ_HEARTBEAT_FAIL, true, 0);
    TEST_ASSERT_EQUAL(SYS_STATE_FAULT, fm_system_state(&fm));
    TEST_ASSERT_EQUAL(SEV_CRITICAL, fm_severity(&fm, FAULT_ACQ_HEARTBEAT_FAIL));
}

/* UT-FM-007: history persists after clearing; CLEAR_HISTORY removes only
 * inactive faults and never touches counters */
static void test_history(void)
{
    const uint32_t rec = fm_default_defs()[FAULT_QUEUE_OVERFLOW].recovery_ms;
    fm_update(&fm, FAULT_QUEUE_OVERFLOW, true, 0);
    fm_update(&fm, FAULT_QUEUE_OVERFLOW, false, 1);
    fm_update(&fm, FAULT_QUEUE_OVERFLOW, false, 1 + rec);          /* cleared */
    fm_update(&fm, FAULT_SAMPLE_STALE, true, 2000);                /* active  */
    const uint16_t q = (uint16_t)(1u << FAULT_QUEUE_OVERFLOW);
    const uint16_t s = (uint16_t)(1u << FAULT_SAMPLE_STALE);
    TEST_ASSERT_EQUAL_HEX16(q | s, fm_history_mask(&fm));
    TEST_ASSERT_EQUAL_HEX16(s, fm_active_mask(&fm));

    fm_clear_history(&fm);
    TEST_ASSERT_EQUAL_HEX16(s, fm_history_mask(&fm));   /* active one kept */
    TEST_ASSERT_TRUE(fm_is_active(&fm, FAULT_SAMPLE_STALE));
    TEST_ASSERT_EQUAL_UINT32(1, fm_set_count(&fm, FAULT_QUEUE_OVERFLOW));
}

/* UT-FM-008: event log keeps the most recent entries in order */
static void test_log(void)
{
    for (uint32_t i = 0; i < FM_LOG_SIZE + 4; i++)
    {
        fm_update(&fm, FAULT_UART_PACKET_INVALID, true, i * 10000);
        fm_update(&fm, FAULT_UART_PACKET_INVALID, false, i * 10000 + 1);
        fm_update(&fm, FAULT_UART_PACKET_INVALID, false, i * 10000 + 5000);
    }
    fm_log_entry_t e;
    TEST_ASSERT_TRUE(fm_log_get(&fm, 0, &e));
    TEST_ASSERT_FALSE(fm_log_get(&fm, FM_LOG_SIZE, &e));
    TEST_ASSERT_TRUE(fm_log_get(&fm, FM_LOG_SIZE - 1, &e));
    TEST_ASSERT_EQUAL_UINT8(FM_EVT_CLEAR, e.event);
    TEST_ASSERT_EQUAL_UINT32((FM_LOG_SIZE + 3) * 10000 + 5000, e.tick_ms);
}

/* UT-FM-009: invalid codes and NULL are rejected safely */
static void test_invalid_inputs(void)
{
    TEST_ASSERT_EQUAL(FM_EVT_NONE, fm_update(&fm, FAULT_COUNT, true, 0));
    TEST_ASSERT_EQUAL(FM_EVT_NONE, fm_update(NULL, FAULT_QUEUE_OVERFLOW, true, 0));
    TEST_ASSERT_FALSE(fm_is_active(&fm, (fault_code_t)99));
    TEST_ASSERT_EQUAL_HEX16(0, fm_active_mask(&fm));
}

/* UT-FM-010: recovery timing is wrap-safe across the 32-bit tick */
static void test_recovery_wrap(void)
{
    const uint32_t rec = fm_default_defs()[FAULT_SAMPLE_STALE].recovery_ms;
    fm_update(&fm, FAULT_SAMPLE_STALE, true, 0xFFFFFF00u);
    fm_update(&fm, FAULT_SAMPLE_STALE, false, 0xFFFFFF80u);
    TEST_ASSERT_EQUAL(FM_EVT_NONE, fm_update(&fm, FAULT_SAMPLE_STALE, false, 0x00000010u));
    TEST_ASSERT_EQUAL(FM_EVT_CLEAR,
                      fm_update(&fm, FAULT_SAMPLE_STALE, false, 0xFFFFFF80u + rec));
}

/* UT-FM-011: every fault has a definition with non-zero recovery time */
static void test_definitions_complete(void)
{
    const fault_def_t *d = fm_default_defs();
    for (int i = 0; i < FAULT_COUNT; i++)
    {
        TEST_ASSERT_NOT_NULL(d[i].name);
        TEST_ASSERT_TRUE(d[i].recovery_ms > 0);
        TEST_ASSERT_TRUE(d[i].severity >= SEV_WARNING && d[i].severity <= SEV_CRITICAL);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_initial);
    RUN_TEST(test_set);
    RUN_TEST(test_recovery_requires_full_window);
    RUN_TEST(test_recovery_interrupted);
    RUN_TEST(test_reoccurrence);
    RUN_TEST(test_critical_state);
    RUN_TEST(test_history);
    RUN_TEST(test_log);
    RUN_TEST(test_invalid_inputs);
    RUN_TEST(test_recovery_wrap);
    RUN_TEST(test_definitions_complete);
    return UNITY_END();
}
