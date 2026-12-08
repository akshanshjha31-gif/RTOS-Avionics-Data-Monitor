/* UT-MPU: MPU-6050 driver against a mocked I2C bus (SW-SNS-001..003).
 * These tests verify driver logic only, not the physical sensor. */
#include "unity.h"
#include "mock_i2c.h"
#include "mpu6050.h"

static mock_i2c_t mock;
static i2c_bus_t bus;
static mpu6050_t dev;
static mpu6050_config_t cfg;

void setUp(void)
{
    mock_i2c_init(&mock, 0x68);
    mock.regs[MPU_REG_WHO_AM_I] = MPU_WHO_AM_I_VALUE;
    bus = mock_i2c_bus(&mock);
    mpu6050_config_default(&cfg);
}
void tearDown(void) {}

/* UT-MPU-001: successful init writes the documented register sequence */
static void test_init_sequence(void)
{
    TEST_ASSERT_EQUAL(MPU_OK, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_TRUE(dev.ready);
    TEST_ASSERT_EQUAL_HEX8(0x68, dev.who_am_i);

    const uint8_t exp_reg[] = { 0x6B, 0x6B, 0x19, 0x1A, 0x1B, 0x1C };
    const uint8_t exp_val[] = { 0x80, 0x01, cfg.smplrt_div, cfg.dlpf_cfg,
                                (uint8_t)(cfg.gyro_fs_sel << 3), (uint8_t)(cfg.accel_afs_sel << 3) };
    TEST_ASSERT_EQUAL_INT(6, mock.writes);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp_reg, mock.write_log_reg, 6);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp_val, mock.write_log_val, 6);
    TEST_ASSERT_EQUAL_UINT32(cfg.reset_delay_ms, mock.total_delay_ms);
}

/* UT-MPU-002: wrong WHO_AM_I (e.g. MPU-6500 = 0x70) rejected, no writes */
static void test_wrong_whoami(void)
{
    mock.regs[MPU_REG_WHO_AM_I] = 0x70;
    TEST_ASSERT_EQUAL(MPU_ERR_WHOAMI, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_FALSE(dev.ready);
    TEST_ASSERT_EQUAL_HEX8(0x70, dev.who_am_i);
    TEST_ASSERT_EQUAL_INT(0, mock.writes);
}

/* UT-MPU-003: missing sensor (NACK) reported as bus error */
static void test_missing_sensor(void)
{
    mock.addr7 = 0x69;   /* nobody at 0x68 */
    TEST_ASSERT_EQUAL(MPU_ERR_BUS, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_FALSE(dev.ready);
}

/* UT-MPU-004: configuration read-back mismatch detected */
static void test_verify_failure(void)
{
    mock.corrupt_enabled = true;
    mock.corrupt_reg = MPU_REG_GYRO_CONFIG;
    mock.regs[MPU_REG_GYRO_CONFIG] = 0x18;
    TEST_ASSERT_EQUAL(MPU_ERR_VERIFY, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_FALSE(dev.ready);
}

/* UT-MPU-005: bus failure part-way through init */
static void test_bus_failure_mid_init(void)
{
    mock.fail_after = 4;
    TEST_ASSERT_EQUAL(MPU_ERR_BUS, mpu6050_init(&dev, &bus, &cfg));
    TEST_ASSERT_FALSE(dev.ready);
}

/* UT-MPU-006: burst read decodes big-endian channels in register order */
static void test_read_raw(void)
{
    TEST_ASSERT_EQUAL(MPU_OK, mpu6050_init(&dev, &bus, &cfg));
    const uint8_t data[14] = { 0x40, 0x00,  0xC0, 0x00,  0x00, 0x01,   /* AX AY AZ */
                               0xF1, 0x5C,                             /* TEMP */
                               0x00, 0x83,  0xFF, 0x7D,  0x7F, 0xFF }; /* GX GY GZ */
    for (int i = 0; i < 14; i++) { mock.regs[MPU_REG_ACCEL_XOUT_H + i] = data[i]; }
    int16_t raw[RAW_COUNT];
    TEST_ASSERT_EQUAL(MPU_OK, mpu6050_read_raw(&dev, raw));
    TEST_ASSERT_EQUAL_INT16(16384,  raw[RAW_AX]);
    TEST_ASSERT_EQUAL_INT16(-16384, raw[RAW_AY]);
    TEST_ASSERT_EQUAL_INT16(1,      raw[RAW_AZ]);
    TEST_ASSERT_EQUAL_INT16(-3748,  raw[RAW_TEMP]);
    TEST_ASSERT_EQUAL_INT16(131,    raw[RAW_GX]);
    TEST_ASSERT_EQUAL_INT16(-131,   raw[RAW_GY]);
    TEST_ASSERT_EQUAL_INT16(32767,  raw[RAW_GZ]);
}

/* UT-MPU-007: read before init refused; read failure does not clear ready */
static void test_read_errors(void)
{
    int16_t raw[RAW_COUNT];
    dev.ready = false;
    dev.bus = &bus;
    TEST_ASSERT_EQUAL(MPU_ERR_NOT_READY, mpu6050_read_raw(&dev, raw));

    TEST_ASSERT_EQUAL(MPU_OK, mpu6050_init(&dev, &bus, &cfg));
    mock.force_status = I2C_ERR_TIMEOUT;
    TEST_ASSERT_EQUAL(MPU_ERR_BUS, mpu6050_read_raw(&dev, raw));
    TEST_ASSERT_TRUE(dev.ready);
    mpu6050_mark_not_ready(&dev);
    TEST_ASSERT_FALSE(dev.ready);
}

/* UT-MPU-008: parameter validation */
static void test_params(void)
{
    mpu6050_config_t bad = cfg;
    bad.gyro_fs_sel = 4;
    TEST_ASSERT_EQUAL(MPU_ERR_PARAM, mpu6050_init(&dev, &bus, &bad));
    bad = cfg;
    bad.dlpf_cfg = 7;
    TEST_ASSERT_EQUAL(MPU_ERR_PARAM, mpu6050_init(&dev, &bus, &bad));
    TEST_ASSERT_EQUAL(MPU_ERR_PARAM, mpu6050_init(&dev, NULL, &cfg));
    TEST_ASSERT_EQUAL(MPU_ERR_PARAM, mpu6050_read_raw(NULL, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_sequence);
    RUN_TEST(test_wrong_whoami);
    RUN_TEST(test_missing_sensor);
    RUN_TEST(test_verify_failure);
    RUN_TEST(test_bus_failure_mid_init);
    RUN_TEST(test_read_raw);
    RUN_TEST(test_read_errors);
    RUN_TEST(test_params);
    return UNITY_END();
}
