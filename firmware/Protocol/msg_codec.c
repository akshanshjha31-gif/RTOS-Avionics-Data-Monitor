/**
 * @file    msg_codec.c
 * @brief   Little-endian payload serialisation for messages.h.
 */
#include "messages.h"

#include <stddef.h>

/* -------- primitive writers / readers ----------------------------------- */
typedef struct
{
    uint8_t *buf;
    uint8_t  pos;
} writer_t;

static void put_u8(writer_t *w, uint8_t v)
{
    if (w->pos < PKT_MAX_PAYLOAD)
    {
        w->buf[w->pos] = v;
        w->pos++;
    }
}

static void put_u16(writer_t *w, uint16_t v)
{
    put_u8(w, (uint8_t)(v & 0xFFU));
    put_u8(w, (uint8_t)(v >> 8));
}

static void put_i16(writer_t *w, int16_t v)
{
    put_u16(w, (uint16_t)v);   /* two's complement bit pattern */
}

static void put_u32(writer_t *w, uint32_t v)
{
    put_u16(w, (uint16_t)(v & 0xFFFFU));
    put_u16(w, (uint16_t)(v >> 16));
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

static int16_t get_i16(const uint8_t *p)
{
    /* Convert without relying on implementation-defined narrowing. */
    const uint16_t u = get_u16(p);
    return (u >= 0x8000U) ? (int16_t)((int32_t)u - 65536) : (int16_t)u;
}

/* -------- PC -> MCU ------------------------------------------------------ */
bool msg_rx_length_ok(uint8_t type, uint8_t len, bool *known_type)
{
    uint8_t expected;
    bool known = true;

    switch (type)
    {
        case MSG_SIM_SENSOR:    expected = MSG_LEN_SIM_SENSOR;    break;
        case MSG_SET_MODE:      expected = MSG_LEN_SET_MODE;      break;
        case MSG_FAULT_INJECT:  expected = MSG_LEN_FAULT_INJECT;  break;
        case MSG_CLEAR_HISTORY: expected = MSG_LEN_CLEAR_HISTORY; break;
        case MSG_PING:          expected = MSG_LEN_PING;          break;
        default:
            known = false;
            expected = 0U;
            break;
    }

    if (known_type != NULL)
    {
        *known_type = known;
    }
    return known && (len == expected);
}

bool msg_decode_sim_sensor(const pkt_frame_t *f, msg_sim_sensor_t *out)
{
    if ((f == NULL) || (out == NULL) || (f->type != MSG_SIM_SENSOR) ||
        (f->len != MSG_LEN_SIM_SENSOR))
    {
        return false;
    }
    for (uint8_t i = 0U; i < 3U; i++)
    {
        out->accel_mg[i]  = get_i16(&f->payload[2U * i]);
        out->gyro_cdps[i] = get_i16(&f->payload[6U + (2U * i)]);
    }
    out->temp_cc = get_i16(&f->payload[12]);
    return true;
}

bool msg_decode_set_mode(const pkt_frame_t *f, msg_set_mode_t *out)
{
    if ((f == NULL) || (out == NULL) || (f->type != MSG_SET_MODE) ||
        (f->len != MSG_LEN_SET_MODE))
    {
        return false;
    }
    out->source = f->payload[0];
    return true;
}

bool msg_decode_fault_inject(const pkt_frame_t *f, msg_fault_inject_t *out)
{
    if ((f == NULL) || (out == NULL) || (f->type != MSG_FAULT_INJECT) ||
        (f->len != MSG_LEN_FAULT_INJECT))
    {
        return false;
    }
    out->id          = f->payload[0];
    out->enable      = f->payload[1];
    out->duration_ms = get_u16(&f->payload[2]);
    return true;
}

uint8_t msg_encode_sim_sensor(const msg_sim_sensor_t *m, uint8_t *buf)
{
    writer_t w = { buf, 0U };
    for (uint8_t i = 0U; i < 3U; i++) { put_i16(&w, m->accel_mg[i]); }
    for (uint8_t i = 0U; i < 3U; i++) { put_i16(&w, m->gyro_cdps[i]); }
    put_i16(&w, m->temp_cc);
    return w.pos;
}

/* -------- MCU -> PC ------------------------------------------------------ */
uint8_t msg_encode_sensor_data(const msg_sensor_data_t *m, uint8_t *buf)
{
    writer_t w = { buf, 0U };
    put_u16(&w, m->sample_seq);
    put_u32(&w, m->tick_ms);
    for (uint8_t i = 0U; i < 3U; i++) { put_i16(&w, m->accel_mg[i]); }
    for (uint8_t i = 0U; i < 3U; i++) { put_i16(&w, m->gyro_cdps[i]); }
    put_i16(&w, m->temp_cc);
    put_i16(&w, m->roll_cdeg);
    put_i16(&w, m->pitch_cdeg);
    put_u8(&w, m->source);
    put_u16(&w, m->flags);
    return w.pos;
}

uint8_t msg_encode_status(const msg_status_t *m, uint8_t *buf)
{
    writer_t w = { buf, 0U };
    put_u32(&w, m->uptime_ms);
    put_u8(&w, m->system_state);
    put_u8(&w, m->source);
    put_u16(&w, m->active_faults);
    put_u16(&w, m->history_faults);
    put_u8(&w, m->heartbeat_ok_mask);
    put_u8(&w, m->fi_active_mask);
    put_u32(&w, m->queue_overflows);
    put_u32(&w, m->uart_crc_errors);
    put_u32(&w, m->uart_frame_errors);
    put_u32(&w, m->uart_seq_errors);
    put_u32(&w, m->uart_rx_ok);
    put_u32(&w, m->i2c_errors);
    put_u32(&w, m->invalid_samples);
    put_u32(&w, m->diag_drops);
    put_u32(&w, m->seq_missing);
    return w.pos;
}

uint8_t msg_encode_ack(const msg_ack_t *m, uint8_t *buf)
{
    writer_t w = { buf, 0U };
    put_u16(&w, m->acked_seq);
    put_u8(&w, m->acked_type);
    put_u8(&w, m->result);
    return w.pos;
}

uint8_t msg_encode_fault_event(const msg_fault_event_t *m, uint8_t *buf)
{
    writer_t w = { buf, 0U };
    put_u8(&w, m->code);
    put_u8(&w, m->active);
    put_u8(&w, m->severity);
    put_u32(&w, m->tick_ms);
    put_u16(&w, m->occurrences);
    return w.pos;
}

uint8_t msg_encode_timing(const msg_timing_t *m, uint8_t *buf)
{
    writer_t w = { buf, 0U };
    put_u32(&w, m->period_min_us);
    put_u32(&w, m->period_max_us);
    put_u32(&w, m->acq_exec_max_us);
    put_u32(&w, m->sched_delay_max_us);
    put_u32(&w, m->proc_exec_max_us);
    put_u32(&w, m->missed_deadlines);
    put_u32(&w, m->samples_acquired);
    put_u32(&w, m->fault_latency_max_ms);
    put_u16(&w, m->measured_rate_chz);
    put_u16(&w, m->queue_hwm);
    for (uint8_t i = 0U; i < STACK_HWM_TASKS; i++)
    {
        put_u16(&w, m->stack_hwm_words[i]);
    }
    return w.pos;
}

uint8_t msg_encode_fault_counters(const msg_fault_counters_t *m, uint8_t *buf)
{
    writer_t w = { buf, 0U };
    for (uint8_t i = 0U; i < 8U; i++)
    {
        put_u16(&w, m->count[i]);
    }
    return w.pos;
}

uint8_t msg_encode_info(const msg_info_t *m, uint8_t *buf)
{
    writer_t w = { buf, 0U };
    put_u8(&w, m->fw_major);
    put_u8(&w, m->fw_minor);
    put_u8(&w, m->fw_patch);
    put_u8(&w, m->protocol_version);
    put_u8(&w, m->reset_cause);
    put_u8(&w, m->mpu_who_am_i);
    put_u8(&w, m->clock_source);
    put_u8(&w, m->fault_injection);
    put_u32(&w, m->sysclk_hz);
    put_u8(&w, m->last_crash_kind);
    put_u32(&w, m->last_crash_info);
    return w.pos;
}
