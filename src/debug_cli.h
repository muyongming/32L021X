/**
 * @file    debug_cli.h
 * @brief   Extensible command line on the USART1 debug console (PA9/PA10).
 *
 * Type commands from a PC terminal on the debug UART.  Commands can forward
 * raw bytes to the EA038 protocol UART, inject frames into the local parser,
 * control the amplifier, poke I2C, or do anything else via new handlers.
 */
#ifndef DEBUG_CLI_H
#define DEBUG_CLI_H

#include <stdint.h>

/* Max command line length (including arguments). */
#define CLI_LINE_MAX 80U

/* Handler signature: receives the full command line; returns 0 on success. */
typedef int (*cli_handler_t)(char *line);

typedef struct
{
    const char *name;    /* command keyword (case-insensitive) */
    const char *usage;   /* one-line help text */
    cli_handler_t func;
} cli_command_t;

void cli_init(void);
void cli_poll(void);     /* call once per main-loop iteration */

/* Register a custom command at runtime (max CLI_USER_COMMANDS slots).
 * Returns 0 on success, -1 if the table is full. */
#define CLI_USER_COMMANDS 8
int cli_register(const cli_command_t *cmd);

/* Built-in command table (external so callers can inspect it). */
extern const cli_command_t cli_commands[];
extern const uint8_t cli_command_count;

#endif /* DEBUG_CLI_H */
