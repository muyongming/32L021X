/**
 * @file    fs_preset_set.h
 * @brief   One FS2105SE DSP tuning set = register table + L/R coefficient RAM.
 *
 * The EA038 spec has five EQ commands (0x03..0x07) plus BYPASS (0x20) for
 * "no processing"; the product uses four distinct sound profiles:
 *
 *   EQ command          0x03 EQ_STD   0x05 EQ_TREBLE  0x06 EQ_VOICE  0x20 BYPASS
 *   profile             STD           TREBLE          VOICE          BYPASS
 *   parameter file      fs21xx_params_std.h   _treble.h   _voice.h    _bypass.h
 *
 * BYPASS is the default / unprocessed tuning set (it used to mean "DSP off").
 * fs21xx_params_bypass.h currently holds a copy of the STD export until the
 * factory curve is exported into it.
 *
 * Each parameter file is a verbatim Fs-Techno export (same format the tool
 * writes).  To retune a profile: open that profile in FS-Techno, export
 * "Preset 0 / Dev 0", and overwrite the matching header -- no C code changes
 * are needed as long as the export keeps its default symbol names
 * (reg_params_tab_preset0_dev0 / ram_params_tab_*_preset0_dev0).  If the
 * tool is set to another preset index, update the one descriptor file of
 * that profile (fs_preset_std.c / _treble.c / _voice.c).
 *
 * BASS (0x04) and GENTLE (0x07) are defined by the protocol but not used by
 * the product; they fall back to the STD tuning.
 */
#ifndef FS_PRESET_SET_H
#define FS_PRESET_SET_H

#include <stdint.h>
#include "amp.h"

/* Every Fs-Techno export guards its struct definitions with this macro, so
 * declaring it here lets this header and an export header be included by the
 * same translation unit without a duplicate-definition error.  The layout
 * must match the export exactly (see fs21xx_params_*.h). */
#ifndef FS21XX_PARAMS_GLOBAL_DEF
#define FS21XX_PARAMS_GLOBAL_DEF
struct reg_params
{
    unsigned char  reg_add;
    unsigned short reg_val;
};

struct ram_params
{
    unsigned short ram_val_hight_16bit;
    unsigned short ram_val_low_16bit;
};
#endif

typedef struct
{
    const char              *name;       /* "STD" / "TREBLE" / "VOICE"        */
    const char              *timestamp;  /* export time, shown at load        */
    const struct reg_params *regs;       /* control-register table            */
    uint16_t                 reg_count;  /* entries in regs[] (26 incl. lock) */
    const struct ram_params *ram_l;      /* left  channel CRAM words          */
    const struct ram_params *ram_r;      /* right channel CRAM words          */
    uint16_t                 ram_count;  /* words per channel (308)           */
    uint8_t                  addr7;      /* 7-bit I2C address (0x68)          */
    uint16_t                 base_l;     /* CRAM bank base, left  = 0x000     */
    uint16_t                 base_r;     /* CRAM bank base, right = 0x200     */
} fs_preset_set_t;

extern const fs_preset_set_t fs_preset_std;
extern const fs_preset_set_t fs_preset_treble;
extern const fs_preset_set_t fs_preset_voice;
extern const fs_preset_set_t fs_preset_bypass;

/* EQ command -> tuning set.  BASS/GENTLE map to STD. */
const fs_preset_set_t *fs_preset_for_eq(amp_eq_t eq);

/* 1 when both sets carry identical data (register table + both RAM tables).
 * Used to skip a needless 1269-write reload when the same tuning is asked
 * again -- e.g. two profiles that currently hold the same export. */
uint8_t fs_preset_same(const fs_preset_set_t *a, const fs_preset_set_t *b);

#endif /* FS_PRESET_SET_H */
