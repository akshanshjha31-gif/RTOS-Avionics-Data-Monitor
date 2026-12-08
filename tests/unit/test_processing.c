/* UT-PROC: calibration, filtering, attitude (SW-PRC-001..006) */
#include <math.h>
#include <string.h>

#include "unity.h"
#include "processing.h"

static proc_config_t cfg;
static proc_state_t  st;
static proc_output_t out;

void setUp(void)
{
    proc_config_default(&cfg);
    proc_init(&st, &cfg);
    memset(&out, 0, sizeof(out));
}
void tearDown(void) {}

static sensor_phys_t make(float ax, float ay, float az, float gx, float gy, float gz)
{
    sensor_phys_t p = { { ax, ay, az }, { gx, gy, gz }, 25.0f };
    return p;
}

/* Deterministic small noise, +/- amp (fixed seed for reproducibility). */
static uint32_t rng = 1u;
static float noise(float amp)
{
    rng = rng * 1664525u + 1013904223u;
    return amp * (((float)(rng >> 8) / 8388608.0f) - 1.0f);
}

static void run_stationary(uint32_t n, uint32_t *t, float bias_x)
{
    for (uint32_t i = 0; i < n; i++)
    {
        sensor_phys_t p = make(noise(0.005f), noise(0.005f), 1.0f + noise(0.005f),
                               bias_x + noise(0.1f), -0.5f + noise(0.1f), 0.25f + noise(0.1f));
        proc_step(&st, &p, *t, &out);
        *t += 20;
    }
}

/* UT-PROC-001: gyro bias estimated from stationary samples */
static void test_bias_calibration(void)
{
    uint32_t t = 0;
    run_stationary(cfg.cal_samples - 1, &t, 1.5f);
    TEST_ASSERT_EQUAL(CAL_IN_PROGRESS, st.cal_state);
    TEST_ASSERT_BITS(PROC_F_CALIBRATING, PROC_F_CALIBRATING, out.flags);
    run_stationary(1, &t, 1.5f);
    TEST_ASSERT_EQUAL(CAL_DONE, st.cal_state);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 1.5f,   st.bias_dps[0]);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, -0.5f,  st.bias_dps[1]);
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 0.25f,  st.bias_dps[2]);
    run_stationary(1, &t, 1.5f);
    TEST_ASSERT_BITS(PROC_F_CALIBRATING, 0, out.flags);
}

/* UT-PROC-002: movement restarts calibration; repeated interruption gives
 * up with bias = 0 and the BIAS_UNCALIBRATED flag */
static void test_calibration_interrupted(void)
{
    uint32_t t = 0;
    for (uint8_t a = 0; a < cfg.cal_max_attempts; a++)
    {
        run_stationary(10, &t, 0.0f);
        sensor_phys_t moving = make(0.0f, 0.0f, 1.0f, 30.0f, 0.0f, 0.0f);
        proc_step(&st, &moving, t, &out);
        t += 20;
    }
    TEST_ASSERT_EQUAL(CAL_FAILED, st.cal_state);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, st.bias_dps[0]);
    TEST_ASSERT_BITS(PROC_F_BIAS_UNCALIBRATED, PROC_F_BIAS_UNCALIBRATED, out.flags);
}

/* UT-PROC-003: accel not ~1 g (e.g. being carried) does not count as an
 * attempt when no samples have been collected yet */
static void test_calibration_waits_for_stillness(void)
{
    uint32_t t = 0;
    for (int i = 0; i < 50; i++)
    {
        sensor_phys_t p = make(0.0f, 0.0f, 1.4f, 0.0f, 0.0f, 0.0f);
        proc_step(&st, &p, t, &out);
        t += 20;
    }
    TEST_ASSERT_EQUAL(CAL_IN_PROGRESS, st.cal_state);
    TEST_ASSERT_EQUAL_UINT8(0, st.cal_attempts);
}

/* UT-PROC-004: level sensor -> roll = pitch = 0 */
static void test_level_attitude(void)
{
    uint32_t t = 0;
    run_stationary(cfg.cal_samples + 50, &t, 0.0f);
    TEST_ASSERT_BITS(PROC_F_ATTITUDE_VALID, PROC_F_ATTITUDE_VALID, out.flags);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 0.0f, out.roll_deg);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 0.0f, out.pitch_deg);
}

/* UT-PROC-005: static tilt from accelerometer: roll 30 deg, pitch -20 deg */
static void test_static_tilt(void)
{
    const float r = 30.0f * 3.14159265f / 180.0f;
    const float pch = -20.0f * 3.14159265f / 180.0f;
    /* gravity in body frame for roll r, pitch p */
    const float ax = -sinf(pch);
    const float ay = cosf(pch) * sinf(r);
    const float az = cosf(pch) * cosf(r);
    uint32_t t = 0;
    for (int i = 0; i < 400; i++)
    {
        sensor_phys_t p = make(ax, ay, az, 0.0f, 0.0f, 0.0f);
        proc_step(&st, &p, t, &out);
        t += 20;
    }
    TEST_ASSERT_FLOAT_WITHIN(0.2f, 30.0f, out.roll_deg);
    TEST_ASSERT_FLOAT_WITHIN(0.2f, -20.0f, out.pitch_deg);
}

/* UT-PROC-006: gyro integration with accel rejected (|a| outside trust
 * band): 10 deg/s for 1 s -> +10 deg roll */
static void test_gyro_integration(void)
{
    uint32_t t = 0;
    run_stationary(cfg.cal_samples, &t, 0.0f);   /* bias ~0, attitude 0 */
    const float roll0 = out.roll_deg;
    for (int i = 0; i < 50; i++)
    {
        sensor_phys_t p = make(0.0f, 0.0f, 2.0f, 10.0f, 0.0f, 0.0f); /* 2 g: untrusted */
        proc_step(&st, &p, t, &out);
        t += 20;
    }
    TEST_ASSERT_BITS(PROC_F_ACCEL_REJECTED, PROC_F_ACCEL_REJECTED, out.flags);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, roll0 + 10.0f, out.roll_deg);
}

/* UT-PROC-007: roll correction takes the short way across +/-180 deg */
static void test_roll_wrap(void)
{
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, -170.0f, proc_wrap_deg(190.0f));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 180.0f,  proc_wrap_deg(-180.0f));
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, 10.0f,   proc_wrap_deg(730.0f));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, proc_wrap_deg(NAN));

    /* Upside down (az = -1, ay slightly +/-): roll near +/-180 must stay
     * near 180 in magnitude, never swing through 0. */
    uint32_t t = 0;
    for (int i = 0; i < 300; i++)
    {
        const float ay = (i % 2) ? 0.01f : -0.01f;
        sensor_phys_t p = make(0.0f, ay, -1.0f, 0.0f, 0.0f, 0.0f);
        proc_step(&st, &p, t, &out);
        t += 20;
        TEST_ASSERT_TRUE(fabsf(out.roll_deg) > 170.0f);
    }
}

/* UT-PROC-008: no valid output until a gravity reference exists */
static void test_needs_gravity_to_init(void)
{
    sensor_phys_t freefall = make(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
    proc_step(&st, &freefall, 0, &out);
    TEST_ASSERT_BITS(PROC_F_ATTITUDE_VALID, 0, out.flags);
    TEST_ASSERT_TRUE(isfinite(out.roll_deg));    /* atan2(0,0) handled */
}

/* UT-PROC-009: a gap > max_dt re-initialises from accel instead of
 * integrating one huge step */
static void test_large_gap_reinit(void)
{
    uint32_t t = 0;
    run_stationary(10, &t, 0.0f);
    /* 5 s gap with a large rate: integrating would add 500 deg */
    sensor_phys_t p = make(0.0f, 0.0f, 1.0f, 100.0f, 0.0f, 0.0f);
    proc_step(&st, &p, t + 5000, &out);
    TEST_ASSERT_FLOAT_WITHIN(1.0f, 0.0f, out.roll_deg);
}

/* UT-PROC-010: tick wrap-around gives the correct small dt */
static void test_tick_wrap(void)
{
    sensor_phys_t p = make(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    proc_step(&st, &p, 0xFFFFFFF0u, &out);
    sensor_phys_t p2 = make(0.0f, 0.0f, 2.0f, 50.0f, 0.0f, 0.0f);  /* untrusted accel */
    proc_step(&st, &p2, 0x00000004u, &out);  /* dt = 20 ms */
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 1.0f, out.roll_deg);  /* 50 dps * 0.02 s */
}

/* UT-PROC-011: low-pass filter converges and attenuates a step */
static void test_lowpass(void)
{
    uint32_t t = 0;
    sensor_phys_t p = make(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    proc_step(&st, &p, t, &out);
    sensor_phys_t step = make(1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    proc_step(&st, &step, t += 20, &out);
    TEST_ASSERT_FLOAT_WITHIN(1e-5f, cfg.lpf_alpha_accel, out.accel_g[0]);
    for (int i = 0; i < 100; i++) { proc_step(&st, &step, t += 20, &out); }
    TEST_ASSERT_FLOAT_WITHIN(1e-3f, 1.0f, out.accel_g[0]);
}

/* UT-PROC-012: invalid sample does not change state, clears VALID flag */
static void test_mark_invalid(void)
{
    uint32_t t = 0;
    run_stationary(10, &t, 0.0f);
    const proc_state_t before = st;
    proc_mark_invalid(&st, &out);
    TEST_ASSERT_BITS(PROC_F_ATTITUDE_VALID, 0, out.flags);
    TEST_ASSERT_EQUAL_MEMORY(&before, &st, sizeof(st));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_bias_calibration);
    RUN_TEST(test_calibration_interrupted);
    RUN_TEST(test_calibration_waits_for_stillness);
    RUN_TEST(test_level_attitude);
    RUN_TEST(test_static_tilt);
    RUN_TEST(test_gyro_integration);
    RUN_TEST(test_roll_wrap);
    RUN_TEST(test_needs_gravity_to_init);
    RUN_TEST(test_large_gap_reinit);
    RUN_TEST(test_tick_wrap);
    RUN_TEST(test_lowpass);
    RUN_TEST(test_mark_invalid);
    return UNITY_END();
}
