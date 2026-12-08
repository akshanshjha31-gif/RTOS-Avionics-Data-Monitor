/**
 * @file    task_comm_rx.c
 * @brief   UART receive task: framing, validation and command dispatch.
 *
 * Validation order for every byte stream (ICD "Receive processing"):
 *   1. Framing state machine (sync, version, LEN bound, CRC)   -> packet.c
 *   2. Sequence number (duplicate / out-of-order rejected)     -> seq_tracker.c
 *   3. Message type known and LEN equal to the defined length  -> msg_codec.c
 *   4. Payload parameter checks inside each handler
 * A frame is counted in uart_rx_ok only after passing all four steps.
 * Communication validity is separate from measurement validity: a valid
 * SIM_SENSOR frame with out-of-range values is accepted here and rejected
 * later by the validation module (DATA_INVALID, not UART_PACKET_INVALID).
 */
#include <string.h>

#include "app_config.h"
#include "app_tasks.h"
#include "fault_injection.h"
#include "messages.h"
#include "packet.h"
#include "seq_tracker.h"

#define RX_CHUNK_BYTES      (32U)
#define RX_WAIT_MS          (10U)    /* also bounds inter-byte timeout jitter */
#define MG_TO_G             (0.001f)
#define CDPS_TO_DPS         (0.01f)
#define CC_TO_C             (0.01f)

static pkt_parser_t  s_parser;
static seq_tracker_t s_seq;
static uint16_t      s_sim_seq;

static void send_ack(const pkt_frame_t *f, ack_result_t result)
{
    uint8_t buf[PKT_MAX_PAYLOAD];
    const msg_ack_t ack = { f->seq, f->type, (uint8_t)result };
    const uint8_t len = msg_encode_ack(&ack, buf);
    (void)diag_post(MSG_ACK, buf, len);
}

static void handle_sim_sensor(const pkt_frame_t *f, uint32_t now_ms)
{
    msg_sim_sensor_t m;
    sensor_sample_t s;

    if (!msg_decode_sim_sensor(f, &m))
    {
        return;   /* length already checked; defensive only */
    }
    if (ctr_get(&g_sys.data_source) != (uint32_t)SRC_SIMULATED)
    {
        return;   /* simulated data is ignored while in physical mode */
    }

    (void)memset(&s, 0, sizeof(s));
    s.tick_ms = now_ms;
    s.seq     = s_sim_seq++;
    s.source  = (uint8_t)SRC_SIMULATED;
    s.has_raw = false;
    for (uint32_t i = 0U; i < 3U; i++)
    {
        s.phys.accel_g[i]  = (float)m.accel_mg[i] * MG_TO_G;
        s.phys.gyro_dps[i] = (float)m.gyro_cdps[i] * CDPS_TO_DPS;
    }
    s.phys.temp_c = (float)m.temp_cc * CC_TO_C;

    /* Same drop-newest policy as the acquisition task. The high-rate
     * simulator mode uses this path to exercise QUEUE_OVERFLOW. */
    if (xQueueSend(app_sample_queue(), &s, 0U) != pdTRUE)
    {
        ctr_inc(&g_sys.queue_drops);
    }
    ctr_max(&g_sys.queue_hwm, (uint32_t)uxQueueMessagesWaiting(app_sample_queue()));
}

static void handle_set_mode(const pkt_frame_t *f, uint32_t now_ms)
{
    msg_set_mode_t m;
    if (!msg_decode_set_mode(f, &m) || (m.source >= (uint8_t)SRC_COUNT))
    {
        send_ack(f, ACK_BAD_PARAM);
        return;
    }
    if (ctr_get(&g_sys.data_source) != (uint32_t)m.source)
    {
        ctr_set(&g_sys.data_source, m.source);
        /* Freshness is measured for the new source from the switch time. */
        ctr_set(&g_sys.last_valid_sample_ms, now_ms);
    }
    send_ack(f, ACK_OK);
}

static void handle_fault_inject(const pkt_frame_t *f, uint32_t now_ms)
{
    msg_fault_inject_t m;
    if (!fi_compiled_in())
    {
        send_ack(f, ACK_DISABLED);
        return;
    }
    if (!msg_decode_fault_inject(f, &m) || (m.enable > 1U) ||
        !fi_set((fi_id_t)m.id, m.enable != 0U, m.duration_ms, now_ms))
    {
        send_ack(f, ACK_BAD_PARAM);
        return;
    }
    send_ack(f, ACK_OK);
}

static void dispatch(const pkt_frame_t *f, uint32_t now_ms)
{
    bool known = false;

    /* PING starts a new session: accept any sequence number. */
    if ((f->type == MSG_PING) && (f->len == MSG_LEN_PING))
    {
        seq_tracker_reset(&s_seq);
    }

    uint16_t missing = 0U;
    const seq_class_t sc = seq_tracker_check(&s_seq, f->seq, &missing);
    if (!seq_class_accepted(sc))
    {
        /* Replayed or stale frame: drop silently (no ACK) so a duplicate
         * command is never executed twice. */
        ctr_inc(&g_sys.uart_seq_err);
        return;
    }
    if (missing > 0U)
    {
        ctr_add(&g_sys.seq_missing, missing);
    }

    if (!msg_rx_length_ok(f->type, f->len, &known))
    {
        ctr_inc(&g_sys.uart_cmd_err);
        send_ack(f, known ? ACK_BAD_LENGTH : ACK_UNKNOWN_TYPE);
        return;
    }

    ctr_inc(&g_sys.uart_rx_ok);

    switch (f->type)
    {
        case MSG_SIM_SENSOR:
            handle_sim_sensor(f, now_ms);
            break;
        case MSG_SET_MODE:
            handle_set_mode(f, now_ms);
            break;
        case MSG_FAULT_INJECT:
            handle_fault_inject(f, now_ms);
            break;
        case MSG_CLEAR_HISTORY:
            (void)xTaskNotify(app_task_handle(TASK_ID_HEALTH),
                              HEALTH_NOTIFY_CLEAR_HISTORY, eSetBits);
            send_ack(f, ACK_OK);
            break;
        case MSG_PING:
            send_ack(f, ACK_OK);
            break;
        default:
            /* unreachable: msg_rx_length_ok() rejected unknown types */
            break;
    }
}

static void count_parse_result(pkt_result_t r)
{
    switch (r)
    {
        case PKT_RES_ERR_CRC:
            ctr_inc(&g_sys.uart_crc_err);
            break;
        case PKT_RES_ERR_VERSION:
        case PKT_RES_ERR_LENGTH:
            ctr_inc(&g_sys.uart_frame_err);
            break;
        default:
            break;
    }
}

void task_comm_rx(void *arg)
{
    (void)arg;
    uint8_t chunk[RX_CHUNK_BYTES];
    pkt_frame_t frame;

    pkt_parser_init(&s_parser);
    seq_tracker_reset(&s_seq);

    for (;;)
    {
        const size_t n = xStreamBufferReceive(app_rx_stream(), chunk, sizeof(chunk),
                                              pdMS_TO_TICKS(RX_WAIT_MS));
        ctr_inc(&g_sys.heartbeat[TASK_ID_COMM_RX]);
        const uint32_t now_ms = app_now_ms();

        if (n == 0U)
        {
            if (pkt_parser_check_timeout(&s_parser, now_ms, CFG_UART_INTERBYTE_TIMEOUT_MS))
            {
                ctr_inc(&g_sys.uart_frame_err);
            }
            continue;
        }

        for (size_t i = 0U; i < n; i++)
        {
            if (pkt_parser_check_timeout(&s_parser, now_ms, CFG_UART_INTERBYTE_TIMEOUT_MS))
            {
                ctr_inc(&g_sys.uart_frame_err);
            }
            const pkt_result_t r = pkt_parser_feed(&s_parser, chunk[i], now_ms, &frame);
            if (r == PKT_RES_FRAME)
            {
                dispatch(&frame, now_ms);
            }
            else
            {
                count_parse_result(r);
            }
        }
    }
}
