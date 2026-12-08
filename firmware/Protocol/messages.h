/**
 * @file    messages.h
 * @brief   Message types and payload layouts for the PC <-> MCU link.
 *
 * The authoritative description is docs/interface_control_document.md; this
 * header is its implementation. Payloads are serialised field-by-field in
 * little-endian order (never by copying C structs), so the wire format does
 * not depend on compiler padding or host endianness.
 */
#ifndef MESSAGES_H
#define MESSAGES_H

#include <stdbool.h>
#include <stdint.h>

#include "packet.h"

/* ------------------------------------------------------------------------ */
/* Message type identifiers                                                  */
/* ------------------------------------------------------------------------ */
/* PC -> MCU (0x01..0x7F) */
#define MSG_SIM_SENSOR          (0x01U)
#define MSG_SET_MODE            (0x02U)
#define MSG_FAULT_INJECT        (0x03U)
#define MSG_CLEAR_HISTORY       (0x04U)
#define MSG_PING                (0x05U)

/* MCU -> PC (0x80..0xFF) */
#define MSG_SENSOR_DATA         (0x81U)
#define MSG_STATUS              (0x82U)
#define MSG_ACK                 (0x83U)
#define MSG_FAULT_EVENT         (0x84U)
#define MSG_TIMING              (0x85U)
#define MSG_FAULT_COUNTERS      (0x86U)
#define MSG_INFO                (0x87U)

/* Payload lengths (bytes) */
#define MSG_LEN_SIM_SENSOR      (14U)
#define MSG_LEN_SET_MODE        (1U)
#define MSG_LEN_FAULT_INJECT    (4U)
#define MSG_LEN_CLEAR_HISTORY   (0U)
#define MSG_LEN_PING            (0U)

#define MSG_LEN_SENSOR_DATA     (27U)
#define MSG_LEN_STATUS          (48U)
#define MSG_LEN_ACK             (4U)
#define MSG_LEN_FAULT_EVENT     (9U)
#define MSG_LEN_TIMING          (46U)
#define MSG_LEN_FAULT_COUNTERS  (16U)
#define MSG_LEN_INFO            (17U)

/** ACK result codes */
typedef enum
{
    ACK_OK            = 0,
    ACK_UNKNOWN_TYPE  = 1,
    ACK_BAD_LENGTH    = 2,
    ACK_BAD_PARAM     = 3,
    ACK_DISABLED      = 4   /**< e.g. fault injection compiled out */
} ack_result_t;

/** SENSOR_DATA.flags bits */
#define SDF_MEAS_INVALID        (1U << 0)  /**< sample failed range checks   */
#define SDF_ATTITUDE_VALID      (1U << 1)  /**< roll/pitch are meaningful    */
#define SDF_CALIBRATING         (1U << 2)  /**< gyro bias still being found  */
#define SDF_BIAS_UNCALIBRATED   (1U << 3)  /**< calibration gave up, bias=0  */
#define SDF_ACCEL_REJECTED      (1U << 4)  /**< |a| outside trust band       */
#define SDF_STALE               (1U << 5)  /**< SAMPLE_STALE active          */

#define STACK_HWM_TASKS         (5U)

/* ------------------------------------------------------------------------ */
/* Decoded PC -> MCU payloads                                                */
/* ------------------------------------------------------------------------ */
typedef struct
{
    int16_t accel_mg[3];     /**< milli-g          */
    int16_t gyro_cdps[3];    /**< 0.01 deg/s       */
    int16_t temp_cc;         /**< 0.01 deg C       */
} msg_sim_sensor_t;

typedef struct
{
    uint8_t source;          /**< data_source_t    */
} msg_set_mode_t;

typedef struct
{
    uint8_t  id;             /**< fi_id_t          */
    uint8_t  enable;         /**< 0 = off, 1 = on  */
    uint16_t duration_ms;    /**< 0 = until disabled */
} msg_fault_inject_t;

/* ------------------------------------------------------------------------ */
/* MCU -> PC payloads                                                        */
/* ------------------------------------------------------------------------ */
typedef struct
{
    uint16_t sample_seq;
    uint32_t tick_ms;
    int16_t  accel_mg[3];
    int16_t  gyro_cdps[3];
    int16_t  temp_cc;
    int16_t  roll_cdeg;
    int16_t  pitch_cdeg;
    uint8_t  source;
    uint16_t flags;          /**< SDF_* bits */
} msg_sensor_data_t;

typedef struct
{
    uint32_t uptime_ms;
    uint8_t  system_state;       /**< system_state_t                     */
    uint8_t  source;             /**< active data_source_t               */
    uint16_t active_faults;      /**< bit n = fault_code_t n             */
    uint16_t history_faults;     /**< faults seen since boot / clear     */
    uint8_t  heartbeat_ok_mask;  /**< bit per task, see task_health.c    */
    uint8_t  fi_active_mask;     /**< injected faults active (fi_id_t bits) */
    uint32_t queue_overflows;
    uint32_t uart_crc_errors;
    uint32_t uart_frame_errors;  /**< version, length, timeout, line err */
    uint32_t uart_seq_errors;    /**< duplicate or out-of-order frames   */
    uint32_t uart_rx_ok;
    uint32_t i2c_errors;
    uint32_t invalid_samples;
    uint32_t diag_drops;
    uint32_t seq_missing;        /**< frames inferred lost from seq gaps */
} msg_status_t;

typedef struct
{
    uint16_t acked_seq;
    uint8_t  acked_type;
    uint8_t  result;             /**< ack_result_t */
} msg_ack_t;

typedef struct
{
    uint8_t  code;               /**< fault_code_t     */
    uint8_t  active;             /**< 1 = set, 0 = cleared */
    uint8_t  severity;           /**< fault_severity_t */
    uint32_t tick_ms;
    uint16_t occurrences;
} msg_fault_event_t;

typedef struct
{
    uint32_t period_min_us;
    uint32_t period_max_us;
    uint32_t acq_exec_max_us;
    uint32_t sched_delay_max_us;
    uint32_t proc_exec_max_us;
    uint32_t missed_deadlines;
    uint32_t samples_acquired;
    uint32_t fault_latency_max_ms;   /**< worst observed detection latency */
    uint16_t measured_rate_chz;      /**< samples/s x 100, last status period */
    uint16_t queue_hwm;              /**< sample queue high-water mark       */
    uint16_t stack_hwm_words[STACK_HWM_TASKS]; /**< health,acq,rx,proc,diag */
} msg_timing_t;

typedef struct
{
    uint16_t count[8];
} msg_fault_counters_t;

typedef struct
{
    uint8_t  fw_major;
    uint8_t  fw_minor;
    uint8_t  fw_patch;
    uint8_t  protocol_version;
    uint8_t  reset_cause;        /**< reset_cause_t                      */
    uint8_t  mpu_who_am_i;       /**< last WHO_AM_I value read (0 = none) */
    uint8_t  clock_source;       /**< 0 = HSE 72 MHz, 1 = HSI fallback    */
    uint8_t  fault_injection;    /**< 1 if compiled in                    */
    uint32_t sysclk_hz;
    uint8_t  last_crash_kind;    /**< crash_kind_t from previous run      */
    uint32_t last_crash_info;    /**< PC (hard fault) or line (assert)    */
} msg_info_t;

/* ------------------------------------------------------------------------ */
/* Codec                                                                     */
/* ------------------------------------------------------------------------ */
/** @return true if @p len is the defined payload length for PC->MCU @p type.
 *  Unknown types return false. */
bool msg_rx_length_ok(uint8_t type, uint8_t len, bool *known_type);

bool msg_decode_sim_sensor(const pkt_frame_t *f, msg_sim_sensor_t *out);
bool msg_decode_set_mode(const pkt_frame_t *f, msg_set_mode_t *out);
bool msg_decode_fault_inject(const pkt_frame_t *f, msg_fault_inject_t *out);

/* Encoders write exactly MSG_LEN_xxx bytes into @p buf (which must be at
 * least PKT_MAX_PAYLOAD bytes) and return that length. */
uint8_t msg_encode_sensor_data(const msg_sensor_data_t *m, uint8_t *buf);
uint8_t msg_encode_status(const msg_status_t *m, uint8_t *buf);
uint8_t msg_encode_ack(const msg_ack_t *m, uint8_t *buf);
uint8_t msg_encode_fault_event(const msg_fault_event_t *m, uint8_t *buf);
uint8_t msg_encode_timing(const msg_timing_t *m, uint8_t *buf);
uint8_t msg_encode_fault_counters(const msg_fault_counters_t *m, uint8_t *buf);
uint8_t msg_encode_info(const msg_info_t *m, uint8_t *buf);

/* For the simulator-compatible test of the SIM_SENSOR layout. */
uint8_t msg_encode_sim_sensor(const msg_sim_sensor_t *m, uint8_t *buf);

#endif /* MESSAGES_H */
