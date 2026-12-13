/**
 * @file    commands.c
 * @brief   EA038 V0.2 command handlers + dispatch table.
 *
 * Every response follows the document: Length = 1, Data[0] = 0x00,
 * Check_Sum = (StatusId + Length + Data[0]) & 0xFF.
 */
#include "commands.h"
#include "amp.h"

static proto_status_t reply_ok(proto_response_t *rsp, uint8_t id)
{
    rsp->id = id;
    rsp->len = 1U;
    rsp->data[0] = 0U;
    return PROTO_OK;
}

proto_status_t cmd_mute_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->set_mute(1U);
    return reply_ok(rsp, RES_AMP_MUTE);
}

proto_status_t cmd_unmute_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->set_mute(0U);
    return reply_ok(rsp, RES_AMP_UMUTE);
}

proto_status_t cmd_eq_standard_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->set_eq(AMP_EQ_STANDARD);
    return reply_ok(rsp, RES_AMP_EQ_STANDARD);
}

proto_status_t cmd_eq_bass_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->set_eq(AMP_EQ_BASS_BOOST);
    return reply_ok(rsp, RES_AMP_EQ_BASS_BOOST);
}

proto_status_t cmd_eq_treble_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->set_eq(AMP_EQ_TREBLE_BOOST);
    return reply_ok(rsp, RES_AMP_EQ_TREBLE_BOOST);
}

proto_status_t cmd_eq_voice_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->set_eq(AMP_EQ_VOICE);
    return reply_ok(rsp, RES_AMP_EQ_VOICE);
}

proto_status_t cmd_eq_gentle_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->set_eq(AMP_EQ_GENTLE);
    return reply_ok(rsp, RES_AMP_EQ_GENTLE);
}

proto_status_t cmd_sleep_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->sleep();
    return reply_ok(rsp, RES_AMP_SLEEP);
}

proto_status_t cmd_bypass_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->bypass(1U);
    return reply_ok(rsp, RES_AMP_BYPASS);
}

proto_status_t cmd_init_handler(const proto_request_t *req, proto_response_t *rsp)
{
    (void)req;
    amp_ops_get()->init();
    return reply_ok(rsp, RES_AMP_INIT);
}

/* Add one line here to add a command.  min_len/max_len describe the DATA
 * field; all current V0.2 commands carry a single 0x00 byte. */
const proto_command_t proto_commands[] =
{
    PROTO_CMD_ENTRY(CMD_AMP_MUTE,            1U, 1U, cmd_mute_handler),
    PROTO_CMD_ENTRY(CMD_AMP_UMUTE,           1U, 1U, cmd_unmute_handler),
    PROTO_CMD_ENTRY(CMD_AMP_EQ_STANDARD,     1U, 1U, cmd_eq_standard_handler),
    PROTO_CMD_ENTRY(CMD_AMP_EQ_BASS_BOOST,   1U, 1U, cmd_eq_bass_handler),
    PROTO_CMD_ENTRY(CMD_AMP_EQ_TREBLE_BOOST, 1U, 1U, cmd_eq_treble_handler),
    PROTO_CMD_ENTRY(CMD_AMP_EQ_VOICE,        1U, 1U, cmd_eq_voice_handler),
    PROTO_CMD_ENTRY(CMD_AMP_EQ_GENTLE,       1U, 1U, cmd_eq_gentle_handler),
    PROTO_CMD_ENTRY(CMD_AMP_SLEEP,           1U, 1U, cmd_sleep_handler),
    PROTO_CMD_ENTRY(CMD_AMP_INIT,            1U, 1U, cmd_init_handler),
    PROTO_CMD_ENTRY(CMD_AMP_BYPASS,          1U, 1U, cmd_bypass_handler)
};

const uint8_t proto_command_count =
    (uint8_t)(sizeof(proto_commands) / sizeof(proto_commands[0]));
