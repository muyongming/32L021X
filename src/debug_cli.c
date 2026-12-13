/**
 * @file    debug_cli.c
 * @brief   Extensible command line on USART1 (PA9/PA10 debug console).
 *
 * Built-in commands:
 *   help                       list commands
 *   tx  AA 55 01 01 00 02      forward raw bytes to protocol UART (USART2/PA2)
 *   rxcmd AA 55 01 01 00 02    inject bytes into local EA038 parser (as if host sent)
 *   send <id> [data...]        build & send an EA038 response frame on USART2
 *   mute | unmute | sleep | init | bypass
 *   eq <std|bass|treble|voice|gentle>
 *   i2c <addr7> <reg>          read 16-bit I2C register
 *   i2cw <addr7> <reg> <val>   write 16-bit I2C register
 *   i2cstat                    print I2C transfer/error counters
 *   i2cspeed [hz]              show / set SCL rate (100k..1M)
 *   verify                     read back DEVID + sampled CRAM words
 *   status                     print clocks / amp state / ring status
 *   mirror <on|off>            enable/disable RX byte mirror on debug console
 *
 * To add a command: append one PROTO-style entry to cli_commands[], or call
 * cli_register() at runtime.  Handlers return 0 on success.
 */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "debug_cli.h"
#include "uart.h"
#include "clock.h"
#include "protocol.h"
#include "amp.h"
#include "i2c.h"
#include "fs2105se.h"
#include "fs2105se_preset.h"
#include "board.h"

#define CLI_PROMPT "> "

static char line_buf[CLI_LINE_MAX];
static uint8_t line_len;

/* Runtime-registered commands. */
static cli_command_t user_cmds[CLI_USER_COMMANDS];
static uint8_t user_count;

/* ---- small helpers ---- */
static void cli_puts(const char *s)
{
    uart1_send_string(s);
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Parse whitespace-separated hex bytes into out[].  Returns byte count, or -1. */
static int parse_hex_bytes(char *s, uint8_t *out, uint8_t max)
{
    uint8_t n = 0U;
    int high = -1;

    while (*s)
    {
        int v;
        while (*s && isspace((unsigned char)*s)) s++;
        if (!*s) break;

        v = hexval(*s++);
        if (v < 0) return -1;
        if (high < 0)
        {
            high = v;
        }
        else
        {
            if (n >= max) return -1;
            out[n++] = (uint8_t)((high << 4) | v);
            high = -1;
        }
    }
    if (high >= 0) return -1;  /* dangling nibble */
    return (int)n;
}

static char *next_token(char **cursor)
{
    char *p = *cursor;
    char *start;

    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p)
    {
        *cursor = p;
        return 0;
    }
    start = p;
    while (*p && !isspace((unsigned char)*p)) p++;
    if (*p)
    {
        *p++ = '\0';
    }
    *cursor = p;
    return start;
}

static int parse_u32(const char *s, uint32_t *out)
{
    uint32_t v = 0U;
    int digit;

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    if (!*s) return -1;
    while (*s)
    {
        digit = hexval(*s++);
        if (digit < 0) return -1;
        v = (v << 4) | (uint32_t)digit;
    }
    *out = v;
    return 0;
}

/* ---- built-in command handlers ---- */
static int cmd_help(char *line)
{
    uint8_t i;

    (void)line;
    cli_puts("\r\nCommands:\r\n");
    for (i = 0U; i < cli_command_count; i++)
    {
        printf("  %-8s %s\r\n", cli_commands[i].name, cli_commands[i].usage);
    }
    for (i = 0U; i < user_count; i++)
    {
        printf("  %-8s %s\r\n", user_cmds[i].name, user_cmds[i].usage);
    }
    return 0;
}

static int cmd_tx(char *line)
{
    uint8_t buf[32];
    int n = parse_hex_bytes(line, buf, (uint8_t)sizeof(buf));
    int i;

    if (n <= 0)
    {
        cli_puts("usage: tx AA 55 01 01 00 02\r\n");
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        uart2_send_char((char)buf[i]);  /* raw bytes out PA2 */
    }
    printf("[CLI] tx %d bytes\r\n", n);
    return 0;
}

static int cmd_rxcmd(char *line)
{
    uint8_t buf[32];
    int n = parse_hex_bytes(line, buf, (uint8_t)sizeof(buf));
    int i;

    if (n <= 0)
    {
        cli_puts("usage: rxcmd AA 55 01 01 00 02\r\n");
        return -1;
    }
    for (i = 0; i < n; i++)
    {
        proto_feed(buf[i]);  /* feed local parser exactly like UART RX */
    }
    printf("[CLI] rxcmd %d bytes\r\n", n);
    return 0;
}

static int cmd_send(char *line)
{
    char *cursor = line;
    char *tok = next_token(&cursor);
    uint8_t buf[PROTO_MAX_DATA];
    uint32_t id;
    int n;
    proto_status_t st;

    if (!tok || parse_u32(tok, &id) != 0 || id > 0xFFU)
    {
        cli_puts("usage: send <id> [data bytes...]\r\n");
        return -1;
    }
    n = parse_hex_bytes(cursor, buf, PROTO_MAX_DATA);
    if (n < 0)
    {
        cli_puts("bad data bytes\r\n");
        return -1;
    }
    st = proto_send((uint8_t)id, buf, (uint8_t)n);
    printf("[CLI] send id=%02X len=%d -> %d\r\n", (unsigned int)id, n, (int)st);
    return 0;
}

static int cmd_amp(char *line)
{
    char *cursor = line;
    char *tok = next_token(&cursor);

    if (!tok)
    {
        cli_puts("usage: mute|unmute|sleep|init|bypass|eq <mode>\r\n");
        return -1;
    }

    if (!strcmp(tok, "mute"))        amp_ops_get()->set_mute(1U);
    else if (!strcmp(tok, "unmute")) amp_ops_get()->set_mute(0U);
    else if (!strcmp(tok, "sleep"))  amp_ops_get()->sleep();
    else if (!strcmp(tok, "init"))   amp_ops_get()->init();
    else if (!strcmp(tok, "bypass")) amp_ops_get()->bypass(1U);
    else if (!strcmp(tok, "eq"))
    {
        char *mode = next_token(&cursor);
        if (!mode) { cli_puts("  eq <std|bass|treble|voice|gentle|bypass>\r\n"); return -1; }
        if (!strcmp(mode, "std") || !strcmp(mode, "standard"))      amp_ops_get()->set_eq(AMP_EQ_STANDARD);
        else if (!strcmp(mode, "bass"))   amp_ops_get()->set_eq(AMP_EQ_BASS_BOOST);
        else if (!strcmp(mode, "treble")) amp_ops_get()->set_eq(AMP_EQ_TREBLE_BOOST);
        else if (!strcmp(mode, "voice"))  amp_ops_get()->set_eq(AMP_EQ_VOICE);
        else if (!strcmp(mode, "gentle")) amp_ops_get()->set_eq(AMP_EQ_GENTLE);
        else if (!strcmp(mode, "bypass")) amp_ops_get()->bypass(1U);
        else { cli_puts("  unknown EQ mode\r\n"); return -1; }
    }
    else
    {
        cli_puts("  unknown amp command\r\n");
        return -1;
    }

    printf("[CLI] amp state=%d\r\n", (int)amp_get_state());
    return 0;
}

static int cmd_i2c(char *line)
{
    char *cursor = line;
    char *a = next_token(&cursor);
    char *r = next_token(&cursor);
    char *v = next_token(&cursor);
    uint32_t addr, reg, val = 0U;
    uint16_t data;
    int ret;

    if (!a || !r || parse_u32(a, &addr) != 0 || parse_u32(r, &reg) != 0)
    {
        cli_puts("usage: i2c <addr7> <reg>   /   i2cw <addr7> <reg> <val>\r\n");
        return -1;
    }

    /* Determine write vs read from the command keyword is handled by two
     * separate table entries; 'v' presence distinguishes here for i2cw. */
    if (v && parse_u32(v, &val) == 0)
    {
        ret = i2c2_reg_write16((uint8_t)addr, (uint8_t)reg, (uint16_t)val, 0U);
        printf("[CLI] W %02X:%02X=%04X -> %d\r\n",
               (unsigned int)addr, (unsigned int)reg, (unsigned int)val, ret);
    }
    else
    {
        ret = i2c2_reg_read16((uint8_t)addr, (uint8_t)reg, &data, 0U);
        if (ret == I2C_OK)
        {
            printf("[CLI] R %02X:%02X=%04X\r\n",
                   (unsigned int)addr, (unsigned int)reg, (unsigned int)data);
        }
        else
        {
            printf("[CLI] read FAIL %d\r\n", ret);
        }
    }
    return 0;
}

static int cmd_i2cstat(char *line)
{
    (void)line;
    i2c2_stats_dump();
    return 0;
}

/* i2cspeed           -> show current SCL rate + CLKCTRL
 * i2cspeed <rate>    -> reprogram CLKCTRL.  Accepts decimal with an optional
 *                       k/M suffix ("400k", "1000000") or 0x hex ("0x61A80"),
 *                       which is friendlier than the hex-only register args. */
static int parse_rate(const char *s, uint32_t *out)
{
    uint32_t v = 0U;
    uint32_t mul = 1U;
    int any = 0;
    int digit;

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
    {
        s += 2;
        while (*s)
        {
            digit = hexval(*s++);
            if (digit < 0) { return -1; }
            v = (v << 4) | (uint32_t)digit;
            any = 1;
        }
        *out = v;
        return any ? 0 : -1;
    }

    while (*s >= '0' && *s <= '9')
    {
        v = (v * 10U) + (uint32_t)(*s++ - '0');
        any = 1;
    }
    if (*s == 'k' || *s == 'K')      { mul = 1000U;    s++; }
    else if (*s == 'm' || *s == 'M') { mul = 1000000U; s++; }
    if ((*s != '\0') || !any) { return -1; }

    *out = v * mul;
    return 0;
}

static int cmd_i2cspeed(char *line)
{
    char *cursor = line;
    char *tok = next_token(&cursor);
    uint32_t hz;

    if (tok)
    {
        if ((parse_rate(tok, &hz) != 0) || (i2c2_set_speed(hz) != I2C_OK))
        {
            cli_puts("usage: i2cspeed <100k..1M>  (e.g. 400k, 1000000)\r\n");
            return -1;
        }
    }

    printf("[CLI] i2c2 %lukHz CLKCTRL=%08lX\r\n",
           (unsigned long)(i2c2_get_speed() / 1000U),
           (unsigned long)i2c2_clkctrl_get());
    return 0;
}

static int cmd_verify(char *line)
{
    (void)line;
    (void)fs2105se_preset_verify();
    return 0;
}

/* EA038 link quality: frame errors and dropped bytes since proto_init(). */
static int cmd_proto(char *line)
{
    const proto_stats_t *s = proto_stats_get();
    (void)line;

    printf("[PROTO] rx=%lu ok=%lu tx=%lu\r\n",
           (unsigned long)s->rx_frames, (unsigned long)s->rx_ok,
           (unsigned long)s->tx_frames);
    printf("[PROTO] err sum=%lu len=%lu cmd=%lu hdl=%lu\r\n",
           (unsigned long)s->err_sum, (unsigned long)s->err_len,
           (unsigned long)s->err_cmd, (unsigned long)s->err_handler);
    printf("[PROTO] drop ovf=%lu ore=%lu\r\n",
           (unsigned long)s->ovf, (unsigned long)s->ore);
    return 0;
}

/* Shortcut: "mute" == "amp mute", etc. */
static int cmd_mute(char *line)     { (void)line; return cmd_amp("mute"); }
static int cmd_unmute(char *line)   { (void)line; return cmd_amp("unmute"); }
static int cmd_sleep(char *line)    { (void)line; return cmd_amp("sleep"); }
static int cmd_init(char *line)     { (void)line; return cmd_amp("init"); }
static int cmd_bypass(char *line)   { (void)line; return cmd_amp("bypass"); }

static int cmd_status(char *line)
{
    (void)line;
    printf("[CLI] clk %u/%u/%u state=%d devid=%04X i2c=%lukHz eq=%s\r\n",
           (unsigned int)system_sclk_clock,
           (unsigned int)system_apb1_clock, (unsigned int)system_apb2_clock,
           (int)amp_get_state(), (unsigned int)fs2105se_devid,
           (unsigned long)(i2c2_get_speed() / 1000U), fs2105se_preset_name());
    printf("[CLI] uart1 rx=%u ovf=%u uart2 rx=%u ovf=%u\r\n",
           (unsigned int)uart1_rx_available(), (unsigned int)uart1_rx_overflow(),
           (unsigned int)uart2_rx_available(), (unsigned int)uart2_rx_overflow());
    return 0;
}

static int cmd_mirror(char *line)
{
    char *cursor = line;
    char *tok = next_token(&cursor);

    if (!tok) { cli_puts("usage: mirror <on|off>\r\n"); return -1; }
    if (!strcmp(tok, "on"))      uart2_rx_mirror_enable(1U);
    else if (!strcmp(tok, "off")) uart2_rx_mirror_enable(0U);
    else { cli_puts("  use on or off\r\n"); return -1; }
    printf("[CLI] RX mirror = %s\r\n", tok);
    return 0;
}

/* ---- command table: add one line here to add a command ---- */
const cli_command_t cli_commands[] =
{
    { "help",    "list commands",                  cmd_help },
    { "tx",      "tx AA 55 ..     send to PA2",    cmd_tx },
    { "rxcmd",   "rxcmd AA 55 ..  inject frame",   cmd_rxcmd },
    { "send",    "send <id> [data]  build frame",  cmd_send },
    { "amp",     "amp mute|unmute|sleep|init|bypass|eq", cmd_amp },
    { "mute",    "mute amp",                       cmd_mute },
    { "unmute",  "unmute / wake / exit bypass",    cmd_unmute },
    { "sleep",   "amp sleep",                      cmd_sleep },
    { "init",    "amp re-init",                    cmd_init },
    { "bypass",  "amp bypass",                     cmd_bypass },
    { "i2c",     "i2c <addr> <reg>   read",        cmd_i2c },
    { "i2cw",    "i2cw <addr> <reg> <val>  write", cmd_i2c },
    { "i2cstat", "I2C counters",                   cmd_i2cstat },
    { "i2cspeed","i2cspeed [hz]  set/show SCL",    cmd_i2cspeed },
    { "verify",  "verify DEVID + CRAM",            cmd_verify },
    { "proto",   "EA038 frame/error/drop counters", cmd_proto },
    { "status",  "clocks / amp / UART",            cmd_status },
    { "mirror",  "mirror <on|off>  RX echo",       cmd_mirror }
};

const uint8_t cli_command_count =
    (uint8_t)(sizeof(cli_commands) / sizeof(cli_commands[0]));

int cli_register(const cli_command_t *cmd)
{
    if (user_count >= CLI_USER_COMMANDS) return -1;
    user_cmds[user_count++] = *cmd;
    return 0;
}

/* ---- line editor / dispatcher ---- */
static void cli_execute(void)
{
    char *cursor = line_buf;
    char *cmd = next_token(&cursor);
    uint8_t i;
    int matched = 0;

    line_buf[line_len] = '\0';
    if (!cmd || !*cmd)
    {
        return;
    }

    /* Case-insensitive keyword compare against built-in + user tables. */
    for (i = 0U; i < cli_command_count; i++)
    {
        if (strcasecmp(cmd, cli_commands[i].name) == 0)
        {
            (void)cli_commands[i].func(cursor);
            matched = 1;
            break;
        }
    }
    if (!matched)
    {
        for (i = 0U; i < user_count; i++)
        {
            if (strcasecmp(cmd, user_cmds[i].name) == 0)
            {
                (void)user_cmds[i].func(cursor);
                matched = 1;
                break;
            }
        }
    }
    if (!matched)
    {
        printf("[CLI] unknown command: %s (type help)\r\n", cmd);
    }
}

void cli_init(void)
{
    line_len = 0U;
    user_count = 0U;
    cli_puts("\r\n" CLI_PROMPT);
}

void cli_poll(void)
{
    int ch;

    while ((ch = uart1_receive_char()) >= 0)
    {
        char c = (char)ch;

        if (c == '\r' || c == '\n')
        {
            uart1_send_string("\r\n");
            cli_execute();
            line_len = 0U;
            cli_puts(CLI_PROMPT);
        }
        else if (c == '\b' || c == 0x7FU)
        {
            if (line_len > 0U)
            {
                line_len--;
                uart1_send_string("\b \b");
            }
        }
        else if (line_len < (CLI_LINE_MAX - 1U))
        {
            line_buf[line_len++] = c;
            uart1_send_char(c);  /* local echo */
        }
    }
}
