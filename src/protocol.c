/**
 * @file    protocol.c
 * @brief   EA038 frame parser, checksum and command dispatcher.
 *
 * The parser is a byte-wise state machine: it can be driven from a polling
 * loop (proto_poll) or directly from a UART RX ISR (proto_feed).  It never
 * calls printf and does not block, so it is safe to feed from an ISR.
 */
#include "protocol.h"
#include "commands.h"
#include "uart.h"

typedef enum
{
    RX_HEAD1 = 0U,
    RX_HEAD2,
    RX_ID,
    RX_LEN,
    RX_DATA,
    RX_CKSUM
} rx_state_t;

typedef struct
{
    rx_state_t state;
    uint8_t id;
    uint8_t len;
    uint8_t index;
    uint8_t sum;
    uint8_t data[PROTO_MAX_DATA];
} rx_frame_t;

static rx_frame_t rx;
static proto_status_t last_error = PROTO_OK;
static void (*error_cb)(proto_status_t status, uint8_t id) = 0;

/* Weak default: replace this function to use another UART or a DMA buffer. */
__attribute__((weak))
void proto_transport_send(uint8_t byte)
{
    uart2_send_char((char)byte);
}

static uint8_t checksum(uint8_t id, uint8_t len, const uint8_t *data)
{
    uint8_t sum = (uint8_t)(id + len);
    uint8_t i;

    for (i = 0U; i < len; i++)
    {
        sum = (uint8_t)(sum + data[i]);
    }
    return sum;
}

static void parser_reset(void)
{
    rx.state = RX_HEAD1;
    rx.id = 0U;
    rx.len = 0U;
    rx.index = 0U;
    rx.sum = 0U;
}

static void report_error(proto_status_t status, uint8_t id)
{
    last_error = status;
    if (error_cb != 0)
    {
        error_cb(status, id);
    }
}

static void dispatch(void)
{
    const proto_command_t *cmd = 0;
    proto_request_t req;
    proto_response_t rsp;
    proto_status_t status;
    uint8_t i;

    last_error = PROTO_OK;

    for (i = 0U; i < proto_command_count; i++)
    {
        if (proto_commands[i].id == rx.id)
        {
            cmd = &proto_commands[i];
            break;
        }
    }

    if (cmd == 0)
    {
        report_error(PROTO_ERR_UNKNOWN_CMD, rx.id);
        return;
    }

    if ((rx.len < cmd->min_len) || (rx.len > cmd->max_len))
    {
        report_error(PROTO_ERR_LENGTH, rx.id);
        return;
    }

    req.id = rx.id;
    req.len = rx.len;
    req.data = rx.data;

    rsp.id = rx.id;
    rsp.len = 0U;
    for (i = 0U; i < PROTO_MAX_DATA; i++)
    {
        rsp.data[i] = 0U;
    }

    status = cmd->handler(&req, &rsp);
    if (status != PROTO_OK)
    {
        report_error(status, rx.id);
        return;
    }

    (void)proto_send(rsp.id, rsp.data, rsp.len);
}

void proto_init(void)
{
    parser_reset();
    last_error = PROTO_OK;
}

void proto_feed(uint8_t byte)
{
    switch (rx.state)
    {
        case RX_HEAD1:
            if (byte == PROTO_HEADER_HOST1)
            {
                rx.state = RX_HEAD2;
            }
            /* FF 55 (MCU->HOST) and any noise are ignored while resyncing. */
            break;

        case RX_HEAD2:
            if (byte == PROTO_HEADER_HOST2)
            {
                rx.state = RX_ID;
            }
            else if (byte == PROTO_HEADER_HOST1)
            {
                rx.state = RX_HEAD2;  /* AA AA 55 is still a valid start */
            }
            else
            {
                parser_reset();
            }
            break;

        case RX_ID:
            rx.id = byte;
            rx.sum = byte;
            rx.state = RX_LEN;
            break;

        case RX_LEN:
            rx.len = byte;
            rx.sum = (uint8_t)(rx.sum + byte);
            if (byte > PROTO_MAX_DATA)
            {
                report_error(PROTO_ERR_LENGTH, rx.id);
                parser_reset();
            }
            else if (byte == 0U)
            {
                rx.state = RX_CKSUM;
            }
            else
            {
                rx.index = 0U;
                rx.state = RX_DATA;
            }
            break;

        case RX_DATA:
            rx.data[rx.index++] = byte;
            rx.sum = (uint8_t)(rx.sum + byte);
            if (rx.index >= rx.len)
            {
                rx.state = RX_CKSUM;
            }
            break;

        case RX_CKSUM:
            if (byte != rx.sum)
            {
                report_error(PROTO_ERR_CHECKSUM, rx.id);
            }
            else
            {
                dispatch();
            }
            parser_reset();
            break;

        default:
            parser_reset();
            break;
    }
}

void proto_poll(void)
{
    int ch;

    while ((ch = uart2_receive_char()) >= 0)
    {
        proto_feed((uint8_t)ch);
    }
}

proto_status_t proto_send(uint8_t id, const uint8_t *data, uint8_t len)
{
    uint8_t sum;
    uint8_t i;

    if (len > PROTO_MAX_DATA)
    {
        return PROTO_ERR_LENGTH;
    }

    proto_transport_send(PROTO_HEADER_MCU1);
    proto_transport_send(PROTO_HEADER_MCU2);
    proto_transport_send(id);
    proto_transport_send(len);

    sum = checksum(id, len, data);
    for (i = 0U; i < len; i++)
    {
        proto_transport_send(data[i]);
    }
    proto_transport_send(sum);

    return PROTO_OK;
}

proto_status_t proto_last_error(void)
{
    return last_error;
}

void proto_set_error_callback(void (*cb)(proto_status_t status, uint8_t id))
{
    error_cb = cb;
}
