/**
 * @file    amp.h
 * @brief   Amplifier control abstraction used by EA038 command handlers.
 *
 * The protocol layer does not know how the amplifier is wired.  A board
 * backend (currently FS2105SE on I2C2) installs its ops with amp_ops_install();
 * the default no-hardware backend only records the state for host tests.
 */
#ifndef AMP_H
#define AMP_H

#include <stdint.h>

typedef enum
{
    AMP_EQ_STANDARD = 0U,
    AMP_EQ_BASS_BOOST,
    AMP_EQ_TREBLE_BOOST,
    AMP_EQ_VOICE,
    AMP_EQ_GENTLE,
    AMP_EQ_BYPASS      /* default (unprocessed) EQ set, EA038 0x20 */
} amp_eq_t;

typedef enum
{
    AMP_STATE_UNKNOWN = 0U,
    AMP_STATE_INIT,
    AMP_STATE_MUTE,
    AMP_STATE_PLAYING,
    AMP_STATE_SLEEP,
    AMP_STATE_BYPASS,
    AMP_STATE_EQ_STANDARD,
    AMP_STATE_EQ_BASS_BOOST,
    AMP_STATE_EQ_TREBLE_BOOST,
    AMP_STATE_EQ_VOICE,
    AMP_STATE_EQ_GENTLE
} amp_state_t;

typedef struct
{
    void (*set_mute)(uint8_t mute);   /* 1 = mute, 0 = unmute */
    void (*set_eq)(amp_eq_t eq);
    void (*sleep)(void);
    void (*bypass)(uint8_t on);       /* 1 = BYPASS test mode */
    void (*init)(void);
    void (*poll)(void);               /* optional: called from the main loop */
} amp_ops_t;

/* Install a board-specific backend; pass 0 to restore the default one. */
void amp_ops_install(const amp_ops_t *ops);
const amp_ops_t *amp_ops_get(void);
amp_state_t amp_get_state(void);
void amp_set_state(amp_state_t state);  /* board backends keep global state in sync */

/* Pump the backend from the main loop.  The FS2105SE backend uses it to
 * finish a deferred unmute (see fs_set_mute) once the host stops sending
 * commands, so an EQ command that arrives right after UNMUTE is loaded
 * before the speaker is switched back on. */
void amp_poll(void);

#endif /* AMP_H */
