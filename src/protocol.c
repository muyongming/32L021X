/**
 * @file    protocol.c
 * @brief   EA038 frame parser, checksum and command dispatcher.
 *
 * The parser is a byte-wise state machine driven by proto_poll() from the main
 * loop.  proto_feed() itself only accumulates bytes, but the LAST byte of a
 * frame dispatches the handler synchronously -- and a handler prints to the
 * debug UART and/or blocks on I2C (an EQ load takes ~250 ms).  So proto_feed()
 * must NOT be called from an ISR; the USART2 ISR only fills the ring buffer
 * and proto_poll() feeds it later.  The debug mirror is printed from
 * proto_poll / proto_send for the same reason.
 *
 * With PROTO_DEBUG=1 every EA038 frame on USART2 (PA2/PA3) is mirrored to the
 * USART1 debug console (PA9/PA10) as a readable HEX line, e.g.
 *   [EA038 RX] MUTE      len=5 SUM_OK : AA 55 01 01 00 02
 *   [EA038 TX] MUTE      len=5 SUM_OK : FF 55 01 01 00 03
 */
#include <stdio.h>
#include "protocol.h"
#include "commands.h"
#include "uart.h"

/* Set to 0 to disable the EA038 <-> debug-console frame mirror. */
#ifndef PROTO_DEBUG
#define PROTO_DEBUG 1
#endif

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
static proto_stats_t stats;

/* Report one line per error TYPE, printed from proto_poll() so proto_feed()
 * stays non-blocking / ISR-safe.  A burst of bad frames sets the same bit
 * again, so the console shows one line per type and the running counters. */
#define ERR_PEND_SUM  0x01U
#define ERR_PEND_LEN  0x02U
#define ERR_PEND_CMD  0x04U
#define ERR_PEND_HDL  0x08U

static struct
{
    volatile uint8_t mask;
    uint8_t sum_id;
    uint8_t len_id;
    uint8_t len_val;
    uint8_t cmd_id;
    uint8_t hdl_id;
} err_line;

/* Last overflow counts already reported (so each new drop prints once). */
static uint16_t ovf_reported;
static uint16_t ore_reported;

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

/* ---- Debug mirror: EA038 frames -> USART1 console (PA9/PA10) ---- */
#if PROTO_DEBUG
static const char *cmd_name(uint8_t id)
{
    switch (id)
    {
        case CMD_AMP_MUTE:            return "MUTE";
        case CMD_AMP_UMUTE:           return "UNMUTE";
        case CMD_AMP_EQ_STANDARD:     return "EQ_STD";
        case CMD_AMP_EQ_BASS_BOOST:   return "EQ_BASS";
        case CMD_AMP_EQ_TREBLE_BOOST: return "EQ_TREBLE";
        case CMD_AMP_EQ_VOICE:        return "EQ_VOICE";
        case CMD_AMP_EQ_GENTLE:       return "EQ_GENTLE";
        case CMD_AMP_SLEEP:           return "SLEEP";
        case CMD_AMP_INIT:            return "INIT";
        case CMD_AMP_BYPASS:          return "BYPASS";
        default:                      return "UNKNOWN";
    }
}

/* Print a complete frame: header(2) + id + len + data + checksum.
 * buf points at the first header byte; len is the total frame length. */
static void debug_dump_frame(const char *dir, const uint8_t *buf, uint8_t total)
{
    uint8_t sum = (uint8_t)(buf[2] + buf[3]);
    uint8_t i;

    for (i = 0U; i < buf[3]; i++)
    {
        sum = (uint8_t)(sum + buf[4U + i]);
    }

    printf("[EA038 %s] %-9s len=%u sum=%02X %s:",
           dir, cmd_name(buf[2]), (unsigned int)buf[3], (unsigned int)buf[total - 1U],
           (buf[total - 1U] == sum) ? "OK" : "BAD");
    for (i = 0U; i < total; i++)
    {
        printf(" %02X", (unsigned int)buf[i]);
    }
    printf("\r\n");
}

/* RX frames are mirrored byte-by-byte inside the USART2 ISR (see uart.c),
 * which prints them as soon as they arrive.  Only TX frames are dumped here. */
#endif /* PROTO_DEBUG */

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

    switch (status)
    {
        case PROTO_ERR_CHECKSUM:
            stats.err_sum++;
            err_line.sum_id = id;
            err_line.mask |= ERR_PEND_SUM;
            break;
        case PROTO_ERR_LENGTH:
            stats.err_len++;
            err_line.len_id = id;
            err_line.len_val = rx.len;
            err_line.mask |= ERR_PEND_LEN;
            break;
        case PROTO_ERR_UNKNOWN_CMD:
            stats.err_cmd++;
            err_line.cmd_id = id;
            err_line.mask |= ERR_PEND_CMD;
            break;
        default:
            stats.err_handler++;
            err_line.hdl_id = id;
            err_line.mask |= ERR_PEND_HDL;
            break;
    }

    if (error_cb != 0)
    {
        error_cb(status, id);
    }
}

/* Print (once) the pending frame error and any new dropped-byte count. */
static void report_pending(void)
{
    if (err_line.mask != 0U)
    {
        uint8_t mask = err_line.mask;
        err_line.mask = 0U;

        if ((mask & ERR_PEND_SUM) != 0U)
        {
            printf("[EA038] SUM ERR id=%02X n=%lu\r\n",
                   (unsigned int)err_line.sum_id, (unsigned long)stats.err_sum);
        }
        if ((mask & ERR_PEND_LEN) != 0U)
        {
            printf("[EA038] LEN ERR id=%02X len=%u n=%lu\r\n",
                   (unsigned int)err_line.len_id, (unsigned int)err_line.len_val,
                   (unsigned long)stats.err_len);
        }
        if ((mask & ERR_PEND_CMD) != 0U)
        {
            printf("[EA038] CMD ERR id=%02X n=%lu\r\n",
                   (unsigned int)err_line.cmd_id, (unsigned long)stats.err_cmd);
        }
        if ((mask & ERR_PEND_HDL) != 0U)
        {
            printf("[EA038] HDL ERR id=%02X n=%lu\r\n",
                   (unsigned int)err_line.hdl_id, (unsigned long)stats.err_handler);
        }
    }

    {
        uint16_t ovf = uart2_rx_overflow();
        uint16_t ore = uart2_rx_hw_overrun();

        if (ovf != ovf_reported)
        {
            stats.ovf += (uint32_t)(uint16_t)(ovf - ovf_reported);
            ovf_reported = ovf;
            printf("[EA038] RX ovf +%u n=%lu\r\n",
                   (unsigned int)stats.ovf, (unsigned long)stats.ovf);
        }
        if (ore != ore_reported)
        {
            stats.ore += (uint32_t)(uint16_t)(ore - ore_reported);
            ore_reported = ore;
            printf("[EA038] RX ore +%u n=%lu\r\n",
                   (unsigned int)stats.ore, (unsigned long)stats.ore);
        }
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

    stats.rx_ok++;
    (void)proto_send(rsp.id, rsp.data, rsp.len);
}

void proto_init(void)
{
    parser_reset();
    last_error = PROTO_OK;
    stats = (proto_stats_t){ 0 };
    err_line.mask = 0U;
    ovf_reported = uart2_rx_overflow();
    ore_reported = uart2_rx_hw_overrun();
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
            stats.rx_frames++;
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
        /* Mirror here (main loop), never in the ISR: the debug console write
         * blocks, and blocking inside the RX ISR itself drops bytes. */
        uart2_mirror_byte((uint8_t)ch);
        proto_feed((uint8_t)ch);
    }

    /* Frame errors / dropped bytes are printed here (main-loop context). */
    report_pending();
}

proto_status_t proto_send(uint8_t id, const uint8_t *data, uint8_t len)
{
    uint8_t sum;
    uint8_t i;
#if PROTO_DEBUG
    uint8_t frame[2U + 1U + 1U + PROTO_MAX_DATA + 1U];
    uint8_t index = 0U;
#endif

    if (len > PROTO_MAX_DATA)
    {
        return PROTO_ERR_LENGTH;
    }

    proto_transport_send(PROTO_HEADER_MCU1);
    proto_transport_send(PROTO_HEADER_MCU2);
    proto_transport_send(id);
    proto_transport_send(len);

#if PROTO_DEBUG
    frame[index++] = PROTO_HEADER_MCU1;
    frame[index++] = PROTO_HEADER_MCU2;
    frame[index++] = id;
    frame[index++] = len;
#endif

    sum = checksum(id, len, data);
    for (i = 0U; i < len; i++)
    {
        proto_transport_send(data[i]);
#if PROTO_DEBUG
        frame[index++] = data[i];
#endif
    }
    proto_transport_send(sum);
#if PROTO_DEBUG
    frame[index++] = sum;
    debug_dump_frame("TX", frame, index);
#endif
    stats.tx_frames++;

    return PROTO_OK;
}

const proto_stats_t *proto_stats_get(void)
{
    return &stats;
}

proto_status_t proto_last_error(void)
{
    return last_error;
}

void proto_set_error_callback(void (*cb)(proto_status_t status, uint8_t id))
{
    error_cb = cb;
}
