/**
 * @file    protocol.h
 * @brief   EA038 UART protocol: frame format, parser and command dispatcher.
 *
 * HOST -> MCU : AA 55 | CMD | LEN | DATA[LEN] | SUM
 * MCU -> HOST : FF 55 | ID  | LEN | DATA[LEN] | SUM
 * SUM = (ID + LEN + DATA[0] + ... + DATA[LEN-1]) & 0xFF
 *
 * The V0.2 command list in sections 3.x is authoritative; the enum printed
 * in section 2.2 is from V0.1 and still lists the removed movie/music/news
 * EQ modes.  Legacy names are kept as aliases where they are unambiguous.
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>

#define PROTO_HEADER_HOST1   0xAAU
#define PROTO_HEADER_HOST2   0x55U
#define PROTO_HEADER_MCU1    0xFFU
#define PROTO_HEADER_MCU2    0x55U
#define PROTO_MAX_DATA       32U

/* HOST->MCU command IDs (V0.2) */
typedef enum
{
    CMD_NULL                = 0x00U,
    CMD_AMP_MUTE            = 0x01U,
    CMD_AMP_UMUTE           = 0x02U,
    CMD_AMP_EQ_STANDARD     = 0x03U,
    CMD_AMP_EQ_BASS_BOOST   = 0x04U,
    CMD_AMP_EQ_TREBLE_BOOST = 0x05U,
    CMD_AMP_EQ_VOICE        = 0x06U,
    CMD_AMP_EQ_GENTLE       = 0x07U,
    CMD_AMP_SLEEP           = 0x10U,
    CMD_AMP_INIT            = 0x13U,
    CMD_AMP_BYPASS          = 0x20U
} ea038_cmd_id_t;

/* MCU->HOST response IDs mirror the command IDs.  Old document names:
 *   RES_AMP_EQ_MOVICE/MUSIC/NEW -> the corresponding V0.2 EQ command ID. */
#define RES_AMP_MUTE            CMD_AMP_MUTE
#define RES_AMP_UMUTE           CMD_AMP_UMUTE
#define RES_AMP_EQ_STANDARD     CMD_AMP_EQ_STANDARD
#define RES_AMP_EQ_BASS_BOOST   CMD_AMP_EQ_BASS_BOOST
#define RES_AMP_EQ_TREBLE_BOOST CMD_AMP_EQ_TREBLE_BOOST
#define RES_AMP_EQ_VOICE        CMD_AMP_EQ_VOICE
#define RES_AMP_EQ_GENTLE       CMD_AMP_EQ_GENTLE
#define RES_AMP_SLEEP           CMD_AMP_SLEEP
#define RES_AMP_INIT            CMD_AMP_INIT
#define RES_AMP_BYPASS          CMD_AMP_BYPASS

typedef enum
{
    PROTO_OK              = 0U,
    PROTO_ERR_CHECKSUM    = 1U,
    PROTO_ERR_LENGTH      = 2U,
    PROTO_ERR_UNKNOWN_CMD = 3U,
    PROTO_ERR_HANDLER     = 4U
} proto_status_t;

/* Packet-loss evidence for the EA038 link.  err_* count frames the chip
 * rejected, ovf/ore count bytes the chip never parsed at all:
 *   ovf = software ring full (main loop was busy elsewhere)
 *   ore = USART receiver overrun (a byte arrived before the last was read)
 * Both are zero on a healthy 115200 baud link. */
typedef struct
{
    uint32_t rx_frames;    /* frames that reached the checksum byte      */
    uint32_t rx_ok;        /* frames dispatched without error            */
    uint32_t err_sum;      /* checksum mismatch (corrupted / misframed)  */
    uint32_t err_len;      /* LEN > PROTO_MAX_DATA                       */
    uint32_t err_cmd;      /* command ID not in the table                */
    uint32_t err_handler;  /* handler reported a failure                 */
    uint32_t tx_frames;    /* response frames sent                       */
    uint32_t ovf;          /* bytes dropped, software ring full          */
    uint32_t ore;          /* bytes lost, USART receiver overrun         */
} proto_stats_t;

typedef struct
{
    uint8_t id;
    uint8_t len;
    const uint8_t *data;
} proto_request_t;

typedef struct
{
    uint8_t id;                      /* response status ID; default = request ID */
    uint8_t len;
    uint8_t data[PROTO_MAX_DATA];
} proto_response_t;

/* Return PROTO_OK to send the response, anything else to suppress it. */
typedef proto_status_t (*proto_handler_t)(const proto_request_t *req,
                                          proto_response_t *rsp);

typedef struct
{
    uint8_t id;
    uint8_t min_len;
    uint8_t max_len;
    proto_handler_t handler;
} proto_command_t;

/* Use this macro to add one entry to s_commands[] in commands.c. */
#define PROTO_CMD_ENTRY(_id, _min_len, _max_len, _handler) \
    { (_id), (_min_len), (_max_len), (_handler) }

/* Defined in commands.c - adding a command is a one-line change there. */
extern const proto_command_t proto_commands[];
extern const uint8_t proto_command_count;

void proto_init(void);
void proto_poll(void);                 /* drain UART RX and feed the parser */
/* Feed one received byte.  MAIN-LOOP CONTEXT ONLY: the byte that completes a
 * frame dispatches the handler in place, and handlers print and/or block on
 * I2C.  Never call this from the UART RX ISR. */
void proto_feed(uint8_t byte);
proto_status_t proto_send(uint8_t id, const uint8_t *data, uint8_t len);
proto_status_t proto_last_error(void);
void proto_set_error_callback(void (*cb)(proto_status_t status, uint8_t id));

/* Link quality counters (frame errors + dropped bytes).  Read-only. */
const proto_stats_t *proto_stats_get(void);

/* Transport hook: override this function to move the protocol off USART2. */
void proto_transport_send(uint8_t byte);

#endif /* PROTOCOL_H */
