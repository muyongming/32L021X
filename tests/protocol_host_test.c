/**
 * @file    protocol_host_test.c
 * @brief   Host-side test for the EA038 frame parser / dispatcher.
 *
 * Build (from the project root):
 *   gcc -std=c11 -Wall -Wextra -Isrc tests/protocol_host_test.c \
 *       src/protocol.c src/commands.c src/amp.c -o build/protocol_host_test
 *   ./build/protocol_host_test
 */
#include <stdio.h>
#include <string.h>
#include "protocol.h"
#include "uart.h"

static uint8_t tx_buf[128];
static size_t tx_len;
static int failures;
static int error_count;
static proto_status_t last_seen_error;

/* Strong override of the weak hook in protocol.c: capture outgoing frames. */
void proto_transport_send(uint8_t byte)
{
    if (tx_len < sizeof(tx_buf))
    {
        tx_buf[tx_len++] = byte;
    }
}

/* Stubs so protocol.c can link without the MCU UART driver. */
void uart2_send_char(char ch)
{
    (void)ch;
}

int uart2_receive_char(void)
{
    return -1;
}

/* protocol.c reports ring/hardware overruns and feeds the debug mirror, so
 * these three must exist too -- otherwise the host test fails to link as soon
 * as the UART driver grows a new diagnostic call. */
void uart2_mirror_byte(uint8_t byte)
{
    (void)byte;
}

uint16_t uart2_rx_overflow(void)
{
    return 0U;
}

uint16_t uart2_rx_hw_overrun(void)
{
    return 0U;
}

static void on_error(proto_status_t status, uint8_t id)
{
    (void)id;
    error_count++;
    last_seen_error = status;
}

static void reset(void)
{
    tx_len = 0U;
    error_count = 0;
    last_seen_error = PROTO_OK;
    proto_init();
}

static void feed_request(uint8_t id, const uint8_t *data, uint8_t len)
{
    uint8_t sum = (uint8_t)(id + len);
    uint8_t i;

    proto_feed(PROTO_HEADER_HOST1);
    proto_feed(PROTO_HEADER_HOST2);
    proto_feed(id);
    proto_feed(len);
    for (i = 0U; i < len; i++)
    {
        proto_feed(data[i]);
        sum = (uint8_t)(sum + data[i]);
    }
    proto_feed(sum);
}

static void expect_response(uint8_t id, const uint8_t expected[6], size_t len,
                            const char *label)
{
    (void)id;
    if (tx_len != len || memcmp(tx_buf, expected, len) != 0)
    {
        size_t i;
        printf("FAIL %s: got %u bytes:", label, (unsigned int)tx_len);
        for (i = 0U; i < tx_len; i++)
        {
            printf(" %02X", tx_buf[i]);
        }
        printf("\n");
        failures++;
    }
}

static void expect_no_response(const char *label)
{
    if (tx_len != 0U)
    {
        printf("FAIL %s: unexpected response of %u bytes\n",
               label, (unsigned int)tx_len);
        failures++;
    }
}

int main(void)
{
    static const uint8_t zero[1] = {0U};
    static const uint8_t mute_rsp[6]  = {0xFF, 0x55, 0x01, 0x01, 0x00, 0x02};
    static const uint8_t unmute_rsp[6]= {0xFF, 0x55, 0x02, 0x01, 0x00, 0x03};
    static const uint8_t gentle_rsp[6]= {0xFF, 0x55, 0x07, 0x01, 0x00, 0x08};
    static const uint8_t init_rsp[6]  = {0xFF, 0x55, 0x13, 0x01, 0x00, 0x14};
    static const uint8_t two_byte_rsp[7] =
        {0xFF, 0x55, 0x44, 0x02, 0x10, 0x20, 0x76};

    proto_set_error_callback(on_error);

    /* 3.1 MUTE */
    reset();
    feed_request(CMD_AMP_MUTE, zero, 1U);
    expect_response(CMD_AMP_MUTE, mute_rsp, sizeof(mute_rsp), "MUTE");

    /* 3.2 UNMUTE */
    reset();
    feed_request(CMD_AMP_UMUTE, zero, 1U);
    expect_response(CMD_AMP_UMUTE, unmute_rsp, sizeof(unmute_rsp), "UNMUTE");

    /* 3.5 GENTLE (V0.2 command, not in the stale V0.1 enum) */
    reset();
    feed_request(CMD_AMP_EQ_GENTLE, zero, 1U);
    expect_response(CMD_AMP_EQ_GENTLE, gentle_rsp, sizeof(gentle_rsp), "GENTLE");

    /* 3.7 INIT (0x13) */
    reset();
    feed_request(CMD_AMP_INIT, zero, 1U);
    expect_response(CMD_AMP_INIT, init_rsp, sizeof(init_rsp), "INIT");

    /* Wrong checksum: no response, error reported */
    reset();
    proto_feed(0xAA); proto_feed(0x55);
    proto_feed(0x01); proto_feed(0x01);
    proto_feed(0x00); proto_feed(0x03);
    expect_no_response("bad checksum");
    if (error_count != 1 || last_seen_error != PROTO_ERR_CHECKSUM)
    {
        printf("FAIL bad checksum error report\n");
        failures++;
    }

    /* Unknown command */
    reset();
    feed_request(0x30U, zero, 1U);
    expect_no_response("unknown command");
    if (last_seen_error != PROTO_ERR_UNKNOWN_CMD)
    {
        printf("FAIL unknown command error report\n");
        failures++;
    }

    /* Noise and AA AA 55 resynchronisation */
    reset();
    proto_feed(0x12); proto_feed(0x34);
    proto_feed(0xAA); proto_feed(0xAA); proto_feed(0x55);
    proto_feed(0x02); proto_feed(0x01); proto_feed(0x00); proto_feed(0x03);
    expect_response(CMD_AMP_UMUTE, unmute_rsp, sizeof(unmute_rsp), "resync");

    /* Over-long LEN is rejected without waiting for the payload */
    reset();
    proto_feed(0xAA); proto_feed(0x55);
    proto_feed(0x01); proto_feed(0x21);
    expect_no_response("overlong length");
    if (last_seen_error != PROTO_ERR_LENGTH)
    {
        printf("FAIL overlong length error report\n");
        failures++;
    }

    /* Direct multi-byte send: checksum = 0x44 + 0x02 + 0x10 + 0x20 */
    reset();
    {
        static const uint8_t payload[2] = {0x10U, 0x20U};
        (void)proto_send(0x44U, payload, 2U);
    }
    expect_response(0U, two_byte_rsp, sizeof(two_byte_rsp), "proto_send");

    if (failures == 0)
    {
        printf("All EA038 protocol tests passed.\n");
    }
    return failures;
}
