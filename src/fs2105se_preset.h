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

/* Forget what the chip is believed to hold (after PDN low / hardware reset).
 * The next load is then a full download instead of an incremental patch. */
void fs2105se_preset_forget(void);

/* EQ command path: map amp_eq_t -> tuning set, then load it.  If the chip
 * already holds identical data the download is skipped (fast no-op). */
int fs2105se_preset_apply_eq(amp_eq_t eq);

/* Read back DEVID and a few CRAM words to verify the download succeeded.
 * Returns 0 if every sampled word matched, -1 otherwise. */
int fs2105se_preset_verify(void);

/* Metadata of the active preset (for the debug console). */
const char *fs2105se_preset_timestamp(void);
const char *fs2105se_preset_name(void);
uint16_t fs2105se_preset_reg_count(void);
uint16_t fs2105se_preset_ram_words(void);

#endif /* FS2105SE_PRESET_H */
