/* UT-CRC: CRC-16/CCITT-FALSE (traces to SW-COM-003) */
#include "unity.h"
#include "crc16.h"

void setUp(void) {}
void tearDown(void) {}

/* UT-CRC-001: standard check value for "123456789" */
static void test_check_value(void)
{
    const uint8_t data[] = "123456789";
    TEST_ASSERT_EQUAL_HEX16(0x29B1, crc16_compute(data, 9));
}

/* UT-CRC-002: empty input returns the initial value */
static void test_empty(void)
{
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, crc16_compute((const uint8_t *)"", 0));
}

/* UT-CRC-003: incremental update equals one-shot computation */
static void test_incremental(void)
{
    const uint8_t data[] = "123456789";
    uint16_t crc = CRC16_INIT;
    crc = crc16_update(crc, data, 4);
    crc = crc16_update(crc, data + 4, 5);
    TEST_ASSERT_EQUAL_HEX16(crc16_compute(data, 9), crc);
}

/* UT-CRC-004: NULL data is rejected without crashing */
static void test_null(void)
{
    TEST_ASSERT_EQUAL_HEX16(0x1234, crc16_update(0x1234, NULL, 10));
}

/* UT-CRC-005: every single-bit error in a frame changes the CRC */
static void test_single_bit_errors_detected(void)
{
    uint8_t data[16];
    for (int i = 0; i < 16; i++) { data[i] = (uint8_t)(i * 37); }
    const uint16_t good = crc16_compute(data, sizeof(data));
    for (int byte = 0; byte < 16; byte++)
    {
        for (int bit = 0; bit < 8; bit++)
        {
            data[byte] ^= (uint8_t)(1u << bit);
            TEST_ASSERT_NOT_EQUAL(good, crc16_compute(data, sizeof(data)));
            data[byte] ^= (uint8_t)(1u << bit);
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_check_value);
    RUN_TEST(test_empty);
    RUN_TEST(test_incremental);
    RUN_TEST(test_null);
    RUN_TEST(test_single_bit_errors_detected);
    return UNITY_END();
}
