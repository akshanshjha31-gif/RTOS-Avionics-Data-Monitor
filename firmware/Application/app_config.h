/**
 * @file    app_config.h
 * @brief   Central configuration: rates, thresholds, limits and RTOS sizing.
 *
 * Every tunable number used by the application lives here so that it can be
 * reviewed in one place and traced to requirements. Values that are derived
 * from a datasheet cite the source next to the definition.
 *
 * This header must stay free of HAL / FreeRTOS includes so it can be used by
 * host-side unit tests.
 */
#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <stdint.h>

/* ------------------------------------------------------------------------ */
/* Firmware identification                                                   */
/* ------------------------------------------------------------------------ */
#define CFG_FW_VERSION_MAJOR            (0U)
#define CFG_FW_VERSION_MINOR            (1U)
#define CFG_FW_VERSION_PATCH            (0U)

/* ------------------------------------------------------------------------ */
/* Acquisition timing                                                         */
/* ------------------------------------------------------------------------ */
/** Target acquisition rate. The *measured* rate is reported separately in the
 *  TIMING diagnostic message; the two must not be confused. */
#define CFG_ACQ_RATE_HZ                 (50U)
#define CFG_ACQ_PERIOD_MS               (1000U / CFG_ACQ_RATE_HZ)

/** Processing task forwards every Nth processed sample to the diagnostic
 *  link (50 Hz / 5 = 10 Hz) to keep UART load bounded. */
#define CFG_SENSOR_REPORT_DECIMATION    (5U)

/* ------------------------------------------------------------------------ */
/* MPU-6050 configuration (MPU-6000/6050 Register Map RM-MPU-6000A-00 r4.2)  */
/* ------------------------------------------------------------------------ */
/** 7-bit I2C address with AD0 tied low (GY-521 default). 0x69 if AD0 high. */
#define CFG_MPU_I2C_ADDR_7BIT           (0x68U)
/** Gyro output rate is 1 kHz when DLPF is enabled; SMPLRT_DIV = 4 gives a
 *  200 Hz internal sample rate so a 50 Hz poll always sees fresh data
 *  (at most 5 ms old) without needing the INT pin. */
#define CFG_MPU_SMPLRT_DIV              (4U)
/** DLPF_CFG = 3: accel 44 Hz / gyro 42 Hz bandwidth (below 100 Hz Nyquist). */
#define CFG_MPU_DLPF_CFG                (3U)
/** FS_SEL = 0: +/-250 deg/s, 131 LSB/(deg/s). */
#define CFG_MPU_GYRO_FS_SEL             (0U)
/** AFS_SEL = 0: +/-2 g, 16384 LSB/g. */
#define CFG_MPU_ACCEL_AFS_SEL           (0U)
/** Delay after DEVICE_RESET before the device accepts writes. The register
 *  map gives 100 ms for the full reset sequence. */
#define CFG_MPU_RESET_DELAY_MS          (100U)

/* ------------------------------------------------------------------------ */
/* I2C                                                                       */
/* ------------------------------------------------------------------------ */
#define CFG_I2C_CLOCK_HZ                (400000U)
/** Per-transaction timeout. A 14-byte burst read at 400 kHz takes ~0.45 ms. */
#define CFG_I2C_TIMEOUT_MS              (5U)
/** Consecutive read failures before I2C_READ_FAIL is raised and the bus
 *  recovery + sensor re-initialisation sequence is run. */
#define CFG_I2C_FAIL_THRESHOLD          (3U)
/** Period between sensor (re)initialisation attempts while the sensor is
 *  not ready. */
#define CFG_SENSOR_REINIT_PERIOD_MS     (1000U)

/* ------------------------------------------------------------------------ */
/* UART link                                                                 */
/* ------------------------------------------------------------------------ */
#define CFG_UART_BAUD                   (115200U)
/** Bytes buffered between the RX ISR and the RX task (~44 ms at 115200). */
#define CFG_UART_RX_STREAM_BYTES        (512U)
/** A frame whose bytes are more than this far apart is abandoned. */
#define CFG_UART_INTERBYTE_TIMEOUT_MS   (20U)
/** Maximum time the diagnostic task waits for one frame to finish sending.
 *  A 73-byte frame takes ~6.3 ms at 115200 baud. */
#define CFG_DIAG_TX_TIMEOUT_MS          (20U)

/* ------------------------------------------------------------------------ */
/* Measurement validity limits                                               */
/* ------------------------------------------------------------------------ */
#define CFG_ACCEL_RANGE_G               (2.0f)    /* matches AFS_SEL = 0     */
#define CFG_GYRO_RANGE_DPS              (250.0f)  /* matches FS_SEL = 0      */
#define CFG_TEMP_MIN_C                  (-40.0f)  /* MPU-6050 operating range */
#define CFG_TEMP_MAX_C                  (85.0f)
/** Physical sensor only: this many bit-identical consecutive raw samples
 *  means the output is stuck (real sensor noise always changes LSBs). */
#define CFG_STUCK_SAMPLE_COUNT          (25U)
/** Consecutive invalid samples before DATA_INVALID is raised. */
#define CFG_DATA_INVALID_THRESHOLD      (3U)

/* ------------------------------------------------------------------------ */
/* Processing                                                                */
/* ------------------------------------------------------------------------ */
/** Gyro bias calibration: number of consecutive stationary samples (2 s). */
#define CFG_CAL_SAMPLES                 (100U)
/** Stationary test: per-axis gyro spread (max-min) during calibration. */
#define CFG_CAL_MAX_GYRO_SPREAD_DPS     (3.0f)
/** Stationary test: accel magnitude must stay within 1 g +/- tolerance. */
#define CFG_CAL_ACCEL_TOL_G             (0.10f)
/** Give up calibrating after this many interrupted attempts; bias = 0. */
#define CFG_CAL_MAX_ATTEMPTS            (5U)
/** First-order IIR low-pass coefficients, y += a * (x - y). */
#define CFG_LPF_ALPHA_ACCEL             (0.25f)
#define CFG_LPF_ALPHA_GYRO              (0.50f)
/** Complementary filter gyro weight (time constant ~ 1 s at 50 Hz). */
#define CFG_COMP_FILTER_K               (0.98f)
/** Accel-based correction is only applied when |a| is within this band;
 *  outside it the accelerometer is dominated by linear acceleration. */
#define CFG_ACCEL_TRUST_MIN_G           (0.5f)
#define CFG_ACCEL_TRUST_MAX_G           (1.5f)
/** A gap between valid samples larger than this re-initialises attitude
 *  from the accelerometer instead of integrating a large dt. */
#define CFG_MAX_INTEGRATION_DT_MS       (100U)

/* ------------------------------------------------------------------------ */
/* Health monitoring thresholds                                              */
/* ------------------------------------------------------------------------ */
#define CFG_HEALTH_PERIOD_MS            (50U)
/** Fault detection starts this long after the health task starts, so the
 *  sensor reset (~100 ms) and first samples do not raise boot-time faults.
 *  No fault events or STATUS messages are produced during this window. */
#define CFG_STARTUP_GRACE_MS            (500U)
/** SAMPLE_STALE: no valid sample from the active source for 5 periods. */
#define CFG_STALE_TIMEOUT_MS            (5U * CFG_ACQ_PERIOD_MS)
/** ACQ_HEARTBEAT_FAIL: acquisition heartbeat unchanged for 10 periods. */
#define CFG_HEARTBEAT_TIMEOUT_MS        (10U * CFG_ACQ_PERIOD_MS)
/** Other task heartbeats (RX, processing, diagnostics) block with this
 *  timeout and so must tick at least this often. */
#define CFG_TASK_LOOP_MAX_BLOCK_MS      (100U)
#define CFG_AUX_HEARTBEAT_TIMEOUT_MS    (500U)

/** Recovery: condition must be absent continuously for this long. */
#define CFG_RECOVERY_SENSOR_MS          (500U)
#define CFG_RECOVERY_STALE_MS           (500U)
#define CFG_RECOVERY_DATA_MS            (500U)
#define CFG_RECOVERY_HEARTBEAT_MS       (500U)
#define CFG_RECOVERY_COMM_MS            (1000U)
#define CFG_RECOVERY_QUEUE_MS           (1000U)
#define CFG_RECOVERY_DIAG_MS            (1000U)

/** How often STATUS / FAULT_COUNTERS / TIMING messages are sent. */
#define CFG_STATUS_PERIOD_MS            (1000U)
/** INFO message is sent at boot and every N status periods. */
#define CFG_INFO_EVERY_N_STATUS         (10U)

/* ------------------------------------------------------------------------ */
/* Independent watchdog                                                      */
/* ------------------------------------------------------------------------ */
/** IWDG: LSI ~40 kHz (30-60 kHz per datasheet), prescaler /32, reload 625
 *  -> nominal 500 ms (333-667 ms across the LSI tolerance). */
#define CFG_IWDG_PRESCALER_DIV32        (3U)      /* IWDG_PR value for /32 */
#define CFG_IWDG_RELOAD                 (625U)
/** Health task stops refreshing the IWDG (forcing a reset) if a critical
 *  fault has been continuously active for this long. */
#define CFG_CRITICAL_RESET_DELAY_MS     (1000U)

/* ------------------------------------------------------------------------ */
/* RTOS objects                                                              */
/* ------------------------------------------------------------------------ */
#define CFG_SAMPLE_QUEUE_LEN            (8U)
#define CFG_DIAG_QUEUE_LEN              (10U)

/* Task priorities: higher number = higher priority (configMAX_PRIORITIES=6) */
#define CFG_PRIO_HEALTH                 (5U)
#define CFG_PRIO_ACQ                    (4U)
#define CFG_PRIO_COMM_RX                (3U)
#define CFG_PRIO_PROC                   (2U)
#define CFG_PRIO_DIAG                   (1U)

/* Stack sizes in 32-bit words. These are initial estimates: the measured
 * stack high-water marks are reported in the TIMING message and these values
 * must be revisited once they have been measured on target. */
#define CFG_STACK_HEALTH_WORDS          (256U)
#define CFG_STACK_ACQ_WORDS             (256U)
#define CFG_STACK_COMM_RX_WORDS         (256U)
#define CFG_STACK_PROC_WORDS            (384U)   /* float maths, libm calls */
#define CFG_STACK_DIAG_WORDS            (256U)

/* ------------------------------------------------------------------------ */
/* Fault injection (test feature, see fault_injection.h)                     */
/* ------------------------------------------------------------------------ */
#ifndef CFG_ENABLE_FAULT_INJECTION
#define CFG_ENABLE_FAULT_INJECTION      (1)
#endif

#ifndef CFG_ENABLE_IWDG
#define CFG_ENABLE_IWDG                 (1)
#endif

#endif /* APP_CONFIG_H */
