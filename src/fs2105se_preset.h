/**
 * @file    fs2105se_preset.h
 * @brief   Loader for official Fs-Techno tuning-tool register/RAM presets.
 *
 * A tuning set is the tool's export triple:
 *   - reg_params_tab_<tag>[]          : { reg_addr, reg_value } pairs
 *   - ram_params_tab_l_ch_<tag>[]     : left  CRAM words { high16, low16 }
 *   - ram_params_tab_r_ch_<tag>[]     : right CRAM words { high16, low16 }
 *
 * Three sets are compiled in (STD / TREBLE / VOICE), see fs_preset_set.h.
 * This module knows how to push a set into the FS2105SE over I2C:
 *   registers : i2c reg-write (REG, MSB, LSB) in table order
 *   CRAM word : write DACEQA (0x46) = target address, then
 *               DACEQWL (0x42) = low16, DACEQWH (0x43) = high16
 *
 * To change tuning: replace the profile's header (fs21xx_params_std.h etc.)
 * with a new tool export.  No C changes are needed while the export keeps
 * its default symbol names.
 */
#ifndef FS2105SE_PRESET_H
#define FS2105SE_PRESET_H

#include <stdint.h>
#include "amp.h"
#include "i2c.h"
#include "fs_preset_set.h"

/* Load the active preset (power-on: STD).  Returns I2C_OK on success. */
int fs2105se_preset_apply(void);

/* Convenience: reload the active preset and enter PLAY (used by EQ commands). */
int fs2105se_preset_reload(void);

/* Choose a tuning set without touching the chip.  Marks it as not-yet-loaded
 * when it differs from the active one. */
int fs2105se_preset_select(const fs_preset_set_t *set);

/* Drop only the "what the chip holds" shadow.  Called from fs2105se_pdn(0)
 * itself, so pulling SDZ low can never leave a stale table behind: SDZ low
 * clears the control registers AND the DSP coefficient RAM, therefore the
 * next load must be a full download, never a difference patch. */
void fs2105se_preset_invalidate(void);

/* Forget what the chip is believed to hold (after PDN low / hardware reset).
 * The next load is then a full download instead of an incremental patch.
 * Also clears the DAC-mute shadow and any armed unmute, which a reset does
 * invalidate as well. */
void fs2105se_preset_forget(void);

/* EQ command path: map amp_eq_t -> tuning set, then load it.  If the chip
 * already holds identical data the download is skipped (fast no-op). */
int fs2105se_preset_apply_eq(amp_eq_t eq);

/* Digital volume fade around a load / an unmute (registers 0x39/0x3A/0x3B).
 * capture : read the host's volume once and remember it as the fade target
 * fade_out: ramp down to -95.8 dB and keep the target armed
 * fade_in : ramp back up to the captured level, then disarm
 * fading  : non-zero while a target is armed (callers keep off the registers)
 * All three are no-ops when FS_VOL_FADE_ENABLE is 0. */
int fs2105se_volume_capture(void);
int fs2105se_volume_fade_out(void);
int fs2105se_volume_fade_in(void);

/* Write the first fade-in step while the chip is still silent, so entering
 * PLAY does not jump straight to the preset's 0 dB.  No-op unless armed. */
int fs2105se_volume_fade_seed(void);
uint8_t fs2105se_volume_fading(void);

/* Re-arm the fade WITHOUT reading the chip, using the fs_vol_saved[] value
 * captured earlier.  Needed after a reset path: fs2105se_preset_forget()
 * (run from fs2105se_pdn(0) and from the I2C soft-reset step) drops the armed
 * flag, yet the caller still wants the host level restored.  Order matters:
 * call it BEFORE the register/RAM download so fs_vol_reg_guarded() keeps the
 * preset's 0xFF80 out of 0x39/0x3A/0x3B. */
void fs2105se_volume_arm(void);

/* DACCTRL (30h) digital mute.  Mutes the DAC (LMUTE/RMUTE/WMUTE) while the
 * class-D stage stays in PLAY, and keeps the chip's own LFADE/RFADE/WFADE
 * ramp enabled.  This is what a coefficient reload uses instead of cycling
 * SYSCTRL Hi-Z / power-down, so the output stage never re-biases. */
int fs2105se_dac_mute(uint8_t on);
uint8_t fs2105se_dac_muted(void);

/* Deferred unmute.  UNMUTE only arms a countdown (FS_UNMUTE_HOLD_MS) so an EQ
 * command arriving in the same host burst is loaded first; the countdown is
 * finished either by fs2105se_unmute_poll() from the main loop or by the load
 * itself (preset_reload takes the pending flag).  All calls are no-ops when
 * nothing is pending. */
int fs2105se_unmute_defer(void);      /* arm; returns 1 when armed */
uint8_t fs2105se_unmute_pending(void);
uint8_t fs2105se_unmute_take(void);   /* clear and report */
void fs2105se_unmute_cancel(void);    /* clear, do not switch PLAY */
void fs2105se_unmute_flush(void);     /* PLAY + fade-in now */
void fs2105se_unmute_poll(void);      /* one main-loop tick */

/* Read back DEVID and a few CRAM words to verify the download succeeded.
 * Returns 0 if every sampled word matched, -1 otherwise. */
int fs2105se_preset_verify(void);

/* Metadata of the active preset (for the debug console). */
const char *fs2105se_preset_timestamp(void);
const char *fs2105se_preset_name(void);
uint16_t fs2105se_preset_reg_count(void);
uint16_t fs2105se_preset_ram_words(void);

#endif /* FS2105SE_PRESET_H */
