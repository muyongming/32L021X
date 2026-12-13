/**
 * @file    commands.h
 * @brief   EA038 command handlers and the dispatch table.
 *
 * To add a command: add an ID in protocol.h, write a handler here (or in a
 * new .c file), and add one PROTO_CMD_ENTRY line to s_commands[] in commands.c.
 */
#ifndef COMMANDS_H
#define COMMANDS_H

#include "protocol.h"

proto_status_t cmd_mute_handler(const proto_request_t *req, proto_response_t *rsp);
proto_status_t cmd_unmute_handler(const proto_request_t *req, proto_response_t *rsp);
proto_status_t cmd_eq_standard_handler(const proto_request_t *req, proto_response_t *rsp);
proto_status_t cmd_eq_bass_handler(const proto_request_t *req, proto_response_t *rsp);
proto_status_t cmd_eq_treble_handler(const proto_request_t *req, proto_response_t *rsp);
proto_status_t cmd_eq_voice_handler(const proto_request_t *req, proto_response_t *rsp);
proto_status_t cmd_eq_gentle_handler(const proto_request_t *req, proto_response_t *rsp);
proto_status_t cmd_sleep_handler(const proto_request_t *req, proto_response_t *rsp);
proto_status_t cmd_bypass_handler(const proto_request_t *req, proto_response_t *rsp);
proto_status_t cmd_init_handler(const proto_request_t *req, proto_response_t *rsp);

#endif /* COMMANDS_H */
