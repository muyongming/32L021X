/**
 * @file    amp.c
 * @brief   Default (no-hardware) amplifier backend.
 *
 * A real board backend (src/fs2105se.c) calls amp_ops_install() with its own
 * ops.  This file stays hardware-free so the host protocol test can link it.
 */
#include "amp.h"

/* Define AMP_DEBUG=1 in the build to print actions on stdout (USART2). */
#if defined(AMP_DEBUG) && AMP_DEBUG
#include <stdio.h>
#define AMP_TRACE(...) printf(__VA_ARGS__)
#else
#define AMP_TRACE(...) ((void)0)
#endif

static amp_state_t current_state = AMP_STATE_UNKNOWN;

static void default_set_mute(uint8_t mute)
{
    /* TODO(board): write board amplifier mute register over I2C2. */
    current_state = mute ? AMP_STATE_MUTE : AMP_STATE_PLAYING;
    AMP_TRACE("[AMP] %s\r\n", mute ? "MUTE" : "UNMUTE");
}

static void default_set_eq(amp_eq_t eq)
{
    /* TODO(board): write the selected EQ coefficient bank over I2C2. */
    switch (eq)
    {
        case AMP_EQ_BASS_BOOST:   current_state = AMP_STATE_EQ_BASS_BOOST;   break;
        case AMP_EQ_TREBLE_BOOST: current_state = AMP_STATE_EQ_TREBLE_BOOST; break;
        case AMP_EQ_VOICE:        current_state = AMP_STATE_EQ_VOICE;        break;
        case AMP_EQ_GENTLE:       current_state = AMP_STATE_EQ_GENTLE;       break;
        case AMP_EQ_STANDARD:
        default:                  current_state = AMP_STATE_EQ_STANDARD;     break;
    }
    AMP_TRACE("[AMP] EQ=%d\r\n", (int)eq);
}

static void default_sleep(void)
{
    /* TODO(board): write board amplifier sleep register over I2C2. */
    current_state = AMP_STATE_SLEEP;
    AMP_TRACE("[AMP] SLEEP\r\n");
}

static void default_bypass(uint8_t on)
{
    /* TODO(board): route analog input directly to output for production test. */
    current_state = on ? AMP_STATE_BYPASS : AMP_STATE_PLAYING;
    AMP_TRACE("[AMP] BYPASS=%d\r\n", (int)on);
}

static void default_init(void)
{
    /* TODO(board): load board amplifier configuration and release reset. */
    current_state = AMP_STATE_INIT;
    AMP_TRACE("[AMP] INIT\r\n");
}

static const amp_ops_t default_ops =
{
    default_set_mute,
    default_set_eq,
    default_sleep,
    default_bypass,
    default_init,
    0                      /* poll */
};

static const amp_ops_t *active_ops = &default_ops;

void amp_ops_install(const amp_ops_t *ops)
{
    active_ops = (ops != 0) ? ops : &default_ops;
}

const amp_ops_t *amp_ops_get(void)
{
    return active_ops;
}

amp_state_t amp_get_state(void)
{
    return current_state;
}

void amp_set_state(amp_state_t state)
{
    current_state = state;
}

void amp_poll(void)
{
    if ((active_ops != 0) && (active_ops->poll != 0))
    {
        active_ops->poll();
    }
}
