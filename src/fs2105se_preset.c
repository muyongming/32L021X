/**
 * @file    fs2105se_preset.c
 * @brief   Push an official Fs-Techno tuning-tool export into the FS2105SE.
 *
 * Three profiles are compiled in -- STD, TREBLE, VOICE -- one Fs-Techno
 * export header each (fs21xx_params_std.h / _treble.h / _voice.h) plus a
 * descriptor in fs_preset_std.c / _treble.c / _voice.c.  The EA038 EQ
 * commands select a profile through fs2105se_preset_apply_eq(); this loader
 * always works on the active descriptor, so the hardware sequence is the
 * same for every profile.  To retune one profile, regenerate only that
 * profile's header with the tool and drop it into src/.
 *
 * Hardware sequence (FS2105SE datasheet tables 30/31/34, plus the FAE
 * reference driver fs21xx_drv_20260910/fs210x.c):
 *   register table : I2C write REG, MSB, LSB in table order.  The export ends
 *                    with ACCKEY(0Bh)=0000, i.e. DSP RAM is LOCKED afterwards.
 *   before CRAM    : SYSCTRL(11h)=Hi-Z(0100h), 30 ms, ACCKEY=0091 (unlock)
 *   CRAM word      : DACEQA(46h) = addr, DACEQWL(42h) = low16,
 *                    DACEQWH(43h) = high16
 *   after CRAM     : DACEQA=0, ACCKEY=0000 (lock), SYSCTRL=POWER_DOWN, 30 ms
 *   then           : SYSCTRL=PLAY (0300h), 30 ms, by the caller
 *   ADDR bit10:9 selects the bank: 000h left, 200h right.  The LCH table
 *   covers 0x000..0x133 and the RCH table 0x200..0x333, so the destination
 *   is simply bank_base + table_index.
 *
 * The ACCKEY unlock is essential: without it the chip silently drops the
 * DACEQA/WL/WH writes and the CRAM read-back port returns all zeros.
 */
#include <stdio.h>
#include "fs2105se_preset.h"
#include "board.h"
#include "i2c.h"

/* ---- Active tuning set ---------------------------------------------------
 * Three profiles (STD / TREBLE / VOICE) each own one Fs-Techno export header
 * plus a descriptor (fs_preset_std.c / _treble.c / _voice.c).  The EA038 EQ
 * commands select one with fs2105se_preset_apply_eq(); the loader below only
 * ever works on `cur`, so the sequence never depends on which profile is
 * active.  Power-on default is STD (fs2105se_init() applies it directly). */
#include "fs_preset_set.h"
#include "amp.h"

static const fs_preset_set_t *cur = &fs_preset_std;
/* Set once a full download succeeded; a switch to an identical table can then
 * be skipped instead of re-writing 1269 registers for the same data. */
static uint8_t cur_loaded = 0U;

/* Which tuning set the chip's CRAM actually holds (0 = unknown / freshly
 * reset).  A switch to a different set only needs the words that differ --
 * see fs_cram_patch_ch(). */
static const fs_preset_set_t *chip_set = 0;

/* Incremental download tuning.
 *  - FS_PATCH_ENABLE 0 disables the diff path entirely (always full reload).
 *  - FS_PATCH_MERGE_WORDS: unchanged words tolerated inside one run.  Merging
 *    costs 2 transfers per rewritten word but saves 1 DACEQA transfer, so it
 *    only pays for gaps of one word; 0 = split at every unchanged word, which
 *    is the right choice for FS-Techno exports (a retune changes 2-word
 *    fields every 4 words).
 *  - FS_CRAM_STREAM_FAST: use i2c2_reg_write16_fast() for the DACEQWL/DACEQWH
 *    stream (skips the ~1 ms control-register pause).  Measured on this board
 *    at 400 kHz: 1 = the amp NACKs/timeouts after ~300 words and the bus
 *    stalls (err=63, state -> 0), so the default is 0.  The 1 ms pause is the
 *    amp's own write-recovery time, not just MCU overhead. */
#ifndef FS_PATCH_ENABLE
#define FS_PATCH_ENABLE        1
#endif
#ifndef FS_PATCH_MERGE_WORDS
#define FS_PATCH_MERGE_WORDS   0U
#endif
#ifndef FS_CRAM_STREAM_FAST
#define FS_CRAM_STREAM_FAST    0
#endif

/* Register addresses (FAE fs210x.h naming) */
#define FS_REG_DEVID          0x03U
#define FS_REG_ACCKEY         0x0BU   /* DSP RAM access key                  */
#define FS_REG_SYSCTRL        0x11U   /* system control / power mode         */
#define FS_REG_DACEQWL        0x42U
#define FS_REG_DACEQWH        0x43U
#define FS_REG_DACEQRL        0x44U   /* read back low 16 bits of CRAM word */
#define FS_REG_DACEQRH        0x45U   /* read back high 16 bits of CRAM word */
#define FS_REG_DACEQA         0x46U
#define FS_REG_I2SCTRL        0x17U   /* I2S control; [15:12] = sample rate */
#define FS_REG_PLLCTRL1       0xA1U
#define FS_REG_PLLCTRL2       0xA2U
#define FS_REG_PLLCTRL3       0xA3U
#define FS_REG_LVOLCTRL       0x39U   /* datasheet Table 24: default FF80h = 0 dB */
#define FS_REG_RVOLCTRL       0x3AU   /* Table 25 */
#define FS_REG_WVOLCTRL       0x3BU   /* Table 26 */

/* ---- I2S clock setup ---------------------------------------------------
 * The FAE reference keeps TWO separate tables:
 *   - BCLK  -> PLL1/PLL2/PLL3   (0xA1/0xA2/0xA3)
 *   - fs    -> I2SSR            (I2SCTRL[15:12])
 * The PLL entry is selected by BCLK, NOT by sample rate.  BCLK is what the
 * host actually drives: BCLK = fs x 2 x slot_bits.
 *   slot 32 -> 44.1k = 2.8224 MHz     (the FAE default)
 *   slot 16 -> 44.1k = 1.4112 MHz     <- PLL differs by 3x!
 *   slot 24 -> 44.1k = 2.1168 MHz
 * Getting this wrong is a silent failure: no error bit, just no sound.
 * Measured 2026-12-13: host sends 44.1 kHz while the code forced 48 kHz.
 *
 *   -DFS_I2S_SRATE_HZ=48000   48 kHz host
 *   -DFS_I2S_SLOT_BITS=16     16-bit slots
 * A BCLK with no table entry is refused loudly instead of writing a wrong
 * divider (a bad 0xA3 alone is enough to mute the part). */
#ifndef FS_I2S_SRATE_HZ
#define FS_I2S_SRATE_HZ       44100U
#endif
#ifndef FS_I2S_SLOT_BITS
#define FS_I2S_SLOT_BITS      32U
#endif

#define FS_I2S_SRATE          FS_I2S_SRATE_HZ
#define FS_I2S_BCLK           ((unsigned long)FS_I2S_SRATE_HZ * 2UL \
                               * (unsigned long)FS_I2S_SLOT_BITS)
#define FS_I2SSR_MASK         0xF000U

/* I2SCTRL bit8 AUTO (auto-detect sample rate).  Off by default: the FAE
 * driver never sets it, and with it on the I2SSR field becomes advisory.
 * Enable only for a host whose rate changes at run time. */
#ifndef FS_I2S_AUTO_DETECT
#define FS_I2S_AUTO_DETECT    0U
#endif
#define FS_I2S_AUTO_BIT       0x0100U

typedef struct
{
    uint32_t bclk;
    uint16_t pll1;
    uint16_t pll2;
    uint16_t pll3;
} fs_pll_div_t;

typedef struct
{
    uint32_t srate;
    uint16_t i2ssr;
} fs_i2s_srate_t;

/* Verbatim from FAE fs210x_set_i2s_params() (fae_fs21xx_drv/fs210x.c). */
static const fs_pll_div_t fs_pll_div_tab[] =
{
    /*      BCLK,      PLL1,     PLL2,     PLL3  */
    {    512000UL, 0x006CU, 0x0120U, 0x0001U },
    {    768000UL, 0x016CU, 0x00C0U, 0x0001U },
    {   1024000UL, 0x016CU, 0x0090U, 0x0001U },
    {   1536000UL, 0x016CU, 0x0060U, 0x0001U },
    {   2048000UL, 0x016CU, 0x0090U, 0x0002U },
    {   2304000UL, 0x016CU, 0x0080U, 0x0002U },
    {   3072000UL, 0x016CU, 0x0090U, 0x0003U },   /* 48k, 32-bit slot */
    {   4096000UL, 0x016CU, 0x0090U, 0x0004U },
    {   4608000UL, 0x016CU, 0x0080U, 0x0004U },
    {   6144000UL, 0x016CU, 0x0090U, 0x0006U },
    {   8192000UL, 0x016CU, 0x0090U, 0x0008U },
    {   9216000UL, 0x016CU, 0x0090U, 0x0009U },
    {  12288000UL, 0x016CU, 0x0090U, 0x000CU },
    {  16384000UL, 0x016CU, 0x0090U, 0x0010U },
    {  18432000UL, 0x016CU, 0x0090U, 0x0012U },
    {  24576000UL, 0x016CU, 0x0090U, 0x0018U },
    {   1411200UL, 0x016CU, 0x0060U, 0x0001U },   /* 44.1k, 16-bit slot */
    {   2116800UL, 0x016CU, 0x0080U, 0x0002U },   /* 44.1k, 24-bit slot */
    {   2822400UL, 0x016CU, 0x0090U, 0x0003U },   /* 44.1k, 32-bit slot */
    {   4233600UL, 0x016CU, 0x0080U, 0x0004U },
    {   5644800UL, 0x016CU, 0x0090U, 0x0006U },
    {   8467200UL, 0x016CU, 0x0090U, 0x0009U },
    {  11289600UL, 0x016CU, 0x0090U, 0x000CU },
    {  16934400UL, 0x016CU, 0x0090U, 0x0012U },
    {  22579200UL, 0x016CU, 0x0090U, 0x0018U },
    {   2000000UL, 0x017CU, 0x0093U, 0x0002U },
};

/* I2SSR values, also verbatim from the FAE driver. */
static const fs_i2s_srate_t fs_i2s_srate_tab[] =
{
    {  16000UL, 0x3U },
    {  32000UL, 0x7U },
    {  44100UL, 0x8U },
    {  48000UL, 0x9U },
    {  88200UL, 0xAU },
    {  96000UL, 0xBU },
};

/* SYSCTRL[9:8] power mode (FAE fs210x.h) */
#define FS_SYS_POWER_DOWN     0x0000U
#define FS_SYS_HIZ            0x0100U
#define FS_SYS_MUTE           0x0200U
#define FS_SYS_PLAY           0x0300U

/* ACCKEY: unlock before touching DACEQ RAM registers, lock afterwards */
#define FS_ACCKEY_OPEN        0x0091U
#define FS_ACCKEY_CLOSE       0x0000U

/* Mode-transition waits, split so each can be tuned on its own.
 * FAE fs210x.h uses one 30 ms value for all three.  Datasheet (V1.2) gives
 *   tOFF (shut down from enable) = 10 ms  -> Hi-Z / power-down entry
 *   tON  (startup from shutdown) = 36 ms  -> PLAY readiness
 * and the power-down chapter asks >=30 ms only before removing the supplies,
 * which this board never does (it stays powered, only the mode changes).
 * Defaults: 10 / 10 / 30 -- the two entry waits are spec-bound, PLAY is left
 * at the FAE value because audio is not ready sooner than tON anyway; lowering
 * it only makes the CLI reply earlier. */
#ifndef FS_HIZ_DELAY_MS
#define FS_HIZ_DELAY_MS       10U
#endif
#ifndef FS_PD_DELAY_MS
#define FS_PD_DELAY_MS        10U
#endif
#ifndef FS_PLAY_DELAY_MS
#define FS_PLAY_DELAY_MS      10U
#endif

/* Pop-free power-stage hand-over.  A load rewrites the control registers and
 * the CRAM; doing that while audio is still running into an enabled output
 * stage is what produces the click between two EQ settings.  So every load
 * goes PLAY -> MUTE first (digital mute, stage stays enabled) and climbs back
 * POWER_DOWN -> Hi-Z -> MUTE -> PLAY, letting the output stage re-bias per
 * step instead of jumping in one go.
 * Set FS_GLIDE_ENABLE to 0 to get the old hard-switch sequence back (A/B). */
#ifndef FS_GLIDE_ENABLE
#define FS_GLIDE_ENABLE       1
#endif
#ifndef FS_GLIDE_MS
#define FS_GLIDE_MS           4U
#endif

/* DACCTRL (30h, default 222Ch) carries the per-channel digital fade and the
 * digital mute of the DAC itself (datasheet Table 23):
 *   bit 13 / 9 / 5   WFADE / RFADE / LFADE   volume fade, default enabled
 *   bit 12 / 8 / 4   WMUTE / RMUTE / LMUTE   DAC mute,     default 0
 * With LFADE/RFADE/WFADE set the DAC ramps between two volume settings by
 * itself, so the step writes below need no long settle.
 *
 * Using LMUTE/RMUTE/WMUTE instead of SYSCTRL=0200(MUTE) is the reason this
 * path exists: the DAC mute leaves the class-D stage in PLAY, so a reload no
 * longer has to fall back to Hi-Z / power-down and re-bias the output stage.
 * That power-stage off/on (tOFF 10 ms + tON 36 ms) was the remaining source
 * of the click between two equalisers.
 * Set FS_DAC_MUTE_ENABLE to 0 for the SYSCTRL MUTE + power-stage cycle (A/B). */
#ifndef FS_DAC_MUTE_ENABLE
#define FS_DAC_MUTE_ENABLE    1
#endif
#ifndef FS_DAC_MUTE_MS
#define FS_DAC_MUTE_MS        4U      /* DAC mute / unmute settle */
#endif

/* Deferred unmute.  The host sends UNMUTE and then, in the same burst, the EQ
 * command (~31 ms later on the reference remote).  Switching the output stage
 * on immediately made the speaker play for a few milliseconds and then get cut
 * again by the EQ load -- audible however clean the load itself is.  So UNMUTE
 * only arms a countdown and the main loop finishes it; if an EQ command shows
 * up before the countdown expires, the load consumes the pending unmute and
 * switches PLAY on itself once the coefficients are in.
 * FS_UNMUTE_HOLD_MS is converted to main-loop iterations with FS_POLL_MS. */
#ifndef FS_UNMUTE_HOLD_MS
#define FS_UNMUTE_HOLD_MS     80U     /* > host UNMUTE->EQ gap (~31 ms) + one tick */
#endif
#ifndef FS_POLL_MS
#define FS_POLL_MS            20U     /* board_delay_ms() in the main loop */
#endif

/* Digital volume fade (datasheet Tables 24-26 + DACCTRL Table 23).
 *   LVOLCTRL 0x39 / RVOLCTRL 0x3A / WVOLCTRL 0x3B, default FF80h = 0 dB
 *   Volume = -0.1875 dB x (0x1FF - VOL[15:7])   -> 0x0000 = -95.8 dB
 * DACCTRL keeps LFADE / RFADE / WFADE enabled (default 222Ch), so the DAC
 * ramps between two volume settings by itself; stepping the register turns
 * that into an audible fade instead of a click.
 *
 * Load path : fade out -> MUTE -> Hi-Z -> write -> PD -> Hi-Z -> MUTE -> PLAY
 *             -> fade in, back to whatever volume the host had set.
 * Unmute    : capture volume -> PLAY -> fade in.
 *
 * The captured level is kept until a fade-in completes, so back-to-back EQ
 * commands cannot ratchet the volume down (the second fade-out would
 * otherwise capture a half-raised value as the new target). */
#ifndef FS_VOL_FADE_ENABLE
#define FS_VOL_FADE_ENABLE    1
#endif
#ifndef FS_VOL_FADE_STEPS
#define FS_VOL_FADE_STEPS     8U      /* 8 steps x 12 dB = 0 dB .. -96 dB */
#endif
#ifndef FS_VOL_FADE_MS
#define FS_VOL_FADE_MS        2U      /* settle between two ramp steps */
#endif
#define FS_VOL_0DB            0xFF80U
#define FS_VOL_MASK           0xFF80U
#define FS_VOL_MIN            0x0000U  /* -95.8 dB */

/* DACCTRL (30h) fade / mute bits -- see Table 23. */
#define FS_REG_DACCTRL        0x30U
#define FS_DAC_FADE_MASK      0x2220U  /* [13][9][5] WFADE/RFADE/LFADE */
#define FS_DAC_MUTE_MASK      0x1110U  /* [12][8][4] WMUTE/RMUTE/LMUTE */

/* Progress reporting on the debug UART (PA9/PA10).  Set to 0 to silence. */
#define FS_PRESET_DEBUG       1

/* Report the exact CRAM write that failed: channel, index, target address and
 * the three values written (DACEQA / WL / WH).  Kept separate from the
 * periodic summary so a failure is pinpointed without flooding the console
 * on the ~1200 successful writes. */
static void fs_cram_fail(const char *ch, uint16_t idx, uint16_t addr,
                         uint16_t lo, uint16_t hi, int ret, const char *stage)
{
    printf("[FS] %s CRAM[%u]@%03X %s FAIL %s\r\n",
           ch, (unsigned int)idx, (unsigned int)addr, stage,
           i2c2_err_str(ret));
    (void)lo; (void)hi;
}

/* Write a control register on the preset path and report any failure. */
static int fs_preset_wr(uint8_t reg, uint16_t val, const char *what)
{
    int ret = i2c2_reg_write16(cur->addr7, reg, val, 0U);
    if (ret != I2C_OK)
    {
        printf("[FS] %s FAIL %s\r\n", what, i2c2_err_str(ret));
    }
    return ret;
}

/* True while the amp is passing audio (any PLAY-family state).  Used to decide
 * whether a load has to mute the output stage before touching it. */
static uint8_t fs_state_audible(amp_state_t st)
{
    switch (st)
    {
        case AMP_STATE_PLAYING:
        case AMP_STATE_BYPASS:
        case AMP_STATE_EQ_STANDARD:
        case AMP_STATE_EQ_BASS_BOOST:
        case AMP_STATE_EQ_TREBLE_BOOST:
        case AMP_STATE_EQ_VOICE:
        case AMP_STATE_EQ_GENTLE:
            return 1U;
        default:
            return 0U;
    }
}

/* ---- digital volume fade ------------------------------------------------ */

static const uint8_t fs_vol_regs[3] = {
    FS_REG_LVOLCTRL, FS_REG_RVOLCTRL, FS_REG_WVOLCTRL
};
static uint16_t fs_vol_saved[3] = { FS_VOL_0DB, FS_VOL_0DB, FS_VOL_0DB };
static uint8_t  fs_vol_armed;

static int fs_vol_write(uint8_t idx, uint16_t val)
{
    return i2c2_reg_write16(cur->addr7, fs_vol_regs[idx],
                            (uint16_t)(val & FS_VOL_MASK), 0U);
}

/* The preset register table also contains 0x39/0x3A/0x3B (all FF80h).  While a
 * fade is armed those entries must not be replayed, or the load would jump the
 * volume back to 0 dB right in the middle of the silent window. */
static uint8_t fs_vol_reg_guarded(uint8_t reg)
{
#if FS_VOL_FADE_ENABLE
    if ((fs_vol_armed != 0U) &&
        ((reg == FS_REG_LVOLCTRL) || (reg == FS_REG_RVOLCTRL) ||
         (reg == FS_REG_WVOLCTRL)))
    {
        return 1U;
    }
#else
    (void)reg;
#endif
    return 0U;
}

int fs2105se_volume_capture(void)
{
    uint8_t i;

    if (fs_vol_armed != 0U)
    {
        return I2C_OK;   /* keep the original target of the pending fade */
    }
    for (i = 0U; i < 3U; i++)
    {
        uint16_t v = FS_VOL_0DB;
        if (i2c2_reg_read16(cur->addr7, fs_vol_regs[i], &v, 0U) == I2C_OK)
        {
            fs_vol_saved[i] = (uint16_t)(v & FS_VOL_MASK);
        }
        else
        {
            fs_vol_saved[i] = FS_VOL_0DB;   /* unreadable -> assume 0 dB */
        }
    }
    fs_vol_armed = 1U;
    return I2C_OK;
}

int fs2105se_volume_fade_out(void)
{
    uint8_t i;
    uint8_t step;
    int ret = I2C_OK;

    (void)fs2105se_volume_capture();   /* read failure falls back to 0 dB */
#if FS_VOL_FADE_ENABLE
    /* Descend saved -> saved*(N-1)/N -> ... -> 0 (-95.8 dB).  Each write is
     * 0.1875 dB-quantised, and the chip's own fade finishes the small step. */
    for (step = FS_VOL_FADE_STEPS; step > 0U; step--)
    {
        for (i = 0U; i < 3U; i++)
        {
            uint16_t v = (uint16_t)(((uint32_t)fs_vol_saved[i] * (step - 1U)) /
                                    FS_VOL_FADE_STEPS);
            ret = fs_vol_write(i, v);
            if (ret != I2C_OK)
            {
                printf("[FS] vol fade-out FAIL %s\r\n", i2c2_err_str(ret));
                return ret;
            }
        }
        board_delay_ms(FS_VOL_FADE_MS);
    }
#else
    for (i = 0U; i < 3U; i++)
    {
        ret = fs_vol_write(i, FS_VOL_MIN);
        if (ret != I2C_OK) { return ret; }
    }
#endif
    return I2C_OK;
}

/* Pre-load the first fade-in step while no audio is flowing yet.  Used when a
 * load happens with the output stage staying on (the chip would otherwise come
 * back at whatever the preset table holds and then drop to the ramp). */
int fs2105se_volume_fade_seed(void)
{
#if FS_VOL_FADE_ENABLE
    uint8_t i;

    if (fs_vol_armed == 0U)
    {
        return I2C_OK;   /* no captured target: leave the volume alone */
    }
    for (i = 0U; i < 3U; i++)
    {
        uint16_t v = (uint16_t)((uint32_t)fs_vol_saved[i] / FS_VOL_FADE_STEPS);
        if (fs_vol_write(i, v) != I2C_OK)
        {
            return I2C_ERR_ACKFAIL;
        }
    }
    return I2C_OK;
#else
    return I2C_OK;
#endif
}

int fs2105se_volume_fade_in(void)
{
    uint8_t i;
    uint8_t step;
    int ret = I2C_OK;

    if (fs_vol_armed == 0U)
    {
        return I2C_OK;   /* nothing captured -> never touch the host's volume */
    }
#if FS_VOL_FADE_ENABLE
    for (step = 1U; step <= FS_VOL_FADE_STEPS; step++)
    {
        for (i = 0U; i < 3U; i++)
        {
            uint16_t v = (uint16_t)(((uint32_t)fs_vol_saved[i] * step) /
                                    FS_VOL_FADE_STEPS);
            ret = fs_vol_write(i, v);
            if (ret != I2C_OK)
            {
                printf("[FS] vol fade-in FAIL %s\r\n", i2c2_err_str(ret));
                fs_vol_armed = 0U;
                return ret;
            }
        }
        board_delay_ms(FS_VOL_FADE_MS);
    }
#else
    (void)step;
#endif
    /* Land exactly on the captured value (the division above rounds down). */
    for (i = 0U; i < 3U; i++)
    {
        if (fs_vol_write(i, fs_vol_saved[i]) != I2C_OK)
        {
            ret = I2C_ERR_ACKFAIL;
        }
    }
    fs_vol_armed = 0U;
#if FS_PRESET_DEBUG
    printf("[FS] vol fade-in %04X/%04X/%04X\r\n", (unsigned int)fs_vol_saved[0],
           (unsigned int)fs_vol_saved[1], (unsigned int)fs_vol_saved[2]);
#endif
    return ret;
}

uint8_t fs2105se_volume_fading(void)
{
    return fs_vol_armed;
}

/* Re-arm using the already captured target.  A reset path clears the armed
 * flag (fs2105se_preset_forget), but the host's level must survive it, so the
 * init sequence calls this again right before the download. */
void fs2105se_volume_arm(void)
{
#if FS_VOL_FADE_ENABLE
    fs_vol_armed = 1U;
#endif
}

/* ---- DACCTRL digital mute (30h) ----------------------------------------- */

static uint8_t fs_dac_muted;

/* Read-modify-write DACCTRL: keep the three FADE bits enabled (they are the
 * chip's own ramp) and drive WMUTE/RMUTE/LMUTE together, so L/R/W never mute
 * at different times.  Returns I2C status; the shadow flag only follows a
 * successful write. */
int fs2105se_dac_mute(uint8_t on)
{
    uint16_t raw = 0U;
    uint16_t next;
    int ret = i2c2_reg_read16(cur->addr7, FS_REG_DACCTRL, &raw, 0U);

    if (ret != I2C_OK)
    {
        printf("[FS] dac mute read FAIL %s\r\n", i2c2_err_str(ret));
        return ret;
    }
    /* Keep every reserved bit as read; only 13/9/5 (fade) and 12/8/4 (mute)
     * are ours.  Compared against `raw`, not the masked value, or the
     * unmute write would look like a no-op and be skipped. */
    next = (uint16_t)(raw & (uint16_t)~FS_DAC_MUTE_MASK);
    next = (uint16_t)(next | FS_DAC_FADE_MASK);
    if (on != 0U)
    {
        next = (uint16_t)(next | FS_DAC_MUTE_MASK);
    }
    if (next != raw)
    {
        ret = i2c2_reg_write16(cur->addr7, FS_REG_DACCTRL, next, 0U);
        if (ret != I2C_OK)
        {
            printf("[FS] dac mute=%u FAIL %s\r\n", (unsigned int)on,
                   i2c2_err_str(ret));
            return ret;
        }
    }
    fs_dac_muted = on;
#if FS_PRESET_DEBUG
    printf("[FS] DACCTRL %04X -> %04X (fade%u mute%u)\r\n",
           (unsigned int)raw, (unsigned int)next,
           (unsigned int)((next & FS_DAC_FADE_MASK) != 0U),
           (unsigned int)((next & FS_DAC_MUTE_MASK) != 0U));
#endif
    return I2C_OK;
}

uint8_t fs2105se_dac_muted(void)
{
    return fs_dac_muted;
}

/* ---- deferred unmute ---------------------------------------------------- */

static uint8_t fs_unmute_pending;
static uint8_t fs_unmute_ticks;

/* Arm the countdown instead of switching PLAY on right now.  The host's volume
 * is captured here so the later fade-in still knows the target. */
int fs2105se_unmute_defer(void)
{
#if FS_UNMUTE_HOLD_MS > 0
    (void)fs2105se_volume_capture();
    fs_unmute_ticks = (uint8_t)((FS_UNMUTE_HOLD_MS + FS_POLL_MS - 1U) / FS_POLL_MS);
    if (fs_unmute_ticks == 0U) { fs_unmute_ticks = 1U; }
    fs_unmute_pending = 1U;
#if FS_PRESET_DEBUG
    printf("[FS] unmute deferred: %u x %u ms\r\n",
           (unsigned int)fs_unmute_ticks, (unsigned int)FS_POLL_MS);
#endif
    return 1;
#else
    return 0;
#endif
}

uint8_t fs2105se_unmute_pending(void)
{
    return fs_unmute_pending;
}

/* Clear and report.  Callers that own the transition (a load, or a command
 * that leaves the chip in a known state) take it over instead of letting the
 * poll timer switch PLAY on behind their back. */
uint8_t fs2105se_unmute_take(void)
{
    uint8_t was = fs_unmute_pending;

    fs_unmute_pending = 0U;
    fs_unmute_ticks = 0U;
    return was;
}

void fs2105se_unmute_cancel(void)
{
    (void)fs2105se_unmute_take();
}

/* Finish a pending unmute now: PLAY, then fade the host's volume back in.
 * Used by the poll timer and by an EQ command that found the unmute pending
 * (in that case the load has already put the coefficients in). */
void fs2105se_unmute_flush(void)
{
    if (fs2105se_unmute_take() == 0U)
    {
        return;
    }
    if (fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_PLAY, "unmute PLAY") == I2C_OK)
    {
        board_delay_ms(FS_PLAY_DELAY_MS);
        (void)fs2105se_volume_fade_in();
        amp_set_state(AMP_STATE_PLAYING);
#if FS_PRESET_DEBUG
        printf("[FS] unmute -> PLAY (deferred)\r\n");
#endif
    }
}

/* One main-loop tick of the countdown. */
void fs2105se_unmute_poll(void)
{
    if (fs_unmute_pending == 0U)
    {
        return;
    }
    if (fs_unmute_ticks > 0U)
    {
        fs_unmute_ticks--;
    }
    if (fs_unmute_ticks != 0U)
    {
        return;
    }
    fs2105se_unmute_flush();
}

/* Write one CRAM data word (low then high) to the auto-incrementing port.
 * The streaming path may skip the 1 ms control-register pause. */
static int fs_cram_word_wr(uint8_t reg, uint16_t value)
{
#if FS_CRAM_STREAM_FAST
    return i2c2_reg_write16_fast(cur->addr7, reg, value, 0U);
#else
    return i2c2_reg_write16(cur->addr7, reg, value, 0U);
#endif
}

/* Download one channel of DSP coefficient RAM, exactly like FAE
 * fs210x_write_ram_ch(): write the channel base address to DACEQA ONCE, then
 * stream DACEQWL/DACEQWH; the chip auto-increments the CRAM address after
 * each high-word write.  Writing DACEQA for every word (the old code) works
 * but issues 308 extra transfers per channel.  Each export entry is
 * { high16, low16 }. */
static int fs_cram_write_ch(const char *ch, uint16_t base,
                            const struct ram_params *tab)
{
    uint16_t i;
    int ret = fs_preset_wr(FS_REG_DACEQA, base, "CRAM base");
    if (ret != I2C_OK)
    {
        return ret;
    }

    for (i = 0U; i < cur->ram_count; i++)
    {
        uint16_t addr = (uint16_t)(base + i);
        uint16_t lo = tab[i].ram_val_low_16bit;
        uint16_t hi = tab[i].ram_val_hight_16bit;
        ret = fs_cram_word_wr(FS_REG_DACEQWL, lo);
        if (ret != I2C_OK) { fs_cram_fail(ch, i, addr, lo, hi, ret, "DACEQWL"); return ret; }
        ret = fs_cram_word_wr(FS_REG_DACEQWH, hi);
        if (ret != I2C_OK) { fs_cram_fail(ch, i, addr, lo, hi, ret, "DACEQWH"); return ret; }
    }
    return I2C_OK;
}

/* --- incremental download -------------------------------------------------
 * A new export usually differs from the previous tuning in a few dozen words
 * (one or two filter blocks); everything else is identical.  Streaming all
 * 616 words per switch costs ~1269 I2C transfers and several seconds, so when
 * the chip's current content is known we push only the differing runs:
 *
 *   for each run of differing words:  DACEQA = base + run_start
 *                                     DACEQWL/DACEQWH for run_start..run_end
 *
 * The chip auto-increments after every DACEQWH, so one run needs one address
 * write plus two transfers per word.  Unchanged words are simply not written
 * (CRAM keeps its content).  First load after reset takes the full path. */
static uint8_t fs_regs_identical(const fs_preset_set_t *a, const fs_preset_set_t *b)
{
    uint16_t i;

    if ((a == 0) || (b == 0) || (a->reg_count != b->reg_count))
    {
        return 0U;
    }
    for (i = 0U; i < a->reg_count; i++)
    {
        if ((a->regs[i].reg_add != b->regs[i].reg_add) ||
            (a->regs[i].reg_val != b->regs[i].reg_val))
        {
            return 0U;
        }
    }
    return 1U;
}

/* 1 when `to` can be reached from `from` by patching (same device, same CRAM
 * layout, same word count). */
static uint8_t fs_can_patch(const fs_preset_set_t *from, const fs_preset_set_t *to)
{
    return (uint8_t)((from != 0) && (to != 0) &&
                     (from->addr7 == to->addr7) &&
                     (from->base_l == to->base_l) &&
                     (from->base_r == to->base_r) &&
                     (from->ram_count == to->ram_count));
}

static uint8_t fs_word_differs(const struct ram_params *a, const struct ram_params *b)
{
    return (uint8_t)((a->ram_val_hight_16bit != b->ram_val_hight_16bit) ||
                     (a->ram_val_low_16bit != b->ram_val_low_16bit));
}

/* Push only the words that differ between `from` and `to` for one channel.
 * Returns I2C_OK and reports the number of runs/words pushed. */
static int fs_cram_patch_ch(const char *ch, uint16_t base,
                            const struct ram_params *from,
                            const struct ram_params *to, uint16_t count,
                            uint16_t *runs, uint16_t *words)
{
    uint16_t i = 0U;

    while (i < count)
    {
        uint16_t start, end, j;
        int ret;

        if (fs_word_differs(&from[i], &to[i]) == 0U)
        {
            i++;
            continue;
        }

        start = i;
        end = i;
        j = (uint16_t)(i + 1U);
        while (j < count)
        {
            if (fs_word_differs(&from[j], &to[j]) != 0U)
            {
                end = j;
                j++;
                continue;
            }
            /* Look past unchanged words: merge the two runs when the gap is
             * short enough that one extra DACEQA costs less than skipping. */
#if FS_PATCH_MERGE_WORDS > 0
            {
                uint16_t k = j;
                while ((k < count) &&
                       ((uint16_t)(k - j) < (uint16_t)FS_PATCH_MERGE_WORDS) &&
                       (fs_word_differs(&from[k], &to[k]) == 0U))
                {
                    k++;
                }
                if ((k < count) &&
                    ((uint16_t)(k - j) <= (uint16_t)FS_PATCH_MERGE_WORDS) &&
                    (fs_word_differs(&from[k], &to[k]) != 0U))
                {
                    j = k;
                    continue;
                }
            }
#endif
            break;
        }

        ret = fs_preset_wr(FS_REG_DACEQA, (uint16_t)(base + start), "patch base");
        if (ret != I2C_OK)
        {
            return ret;
        }
        for (i = start; i <= end; i++)
        {
            uint16_t lo = to[i].ram_val_low_16bit;
            uint16_t hi = to[i].ram_val_hight_16bit;
            ret = fs_cram_word_wr(FS_REG_DACEQWL, lo);
            if (ret != I2C_OK)
            {
                fs_cram_fail(ch, i, (uint16_t)(base + i), lo, hi, ret, "patch WL");
                return ret;
            }
            ret = fs_cram_word_wr(FS_REG_DACEQWH, hi);
            if (ret != I2C_OK)
            {
                fs_cram_fail(ch, i, (uint16_t)(base + i), lo, hi, ret, "patch WH");
                return ret;
            }
        }
        *runs = (uint16_t)(*runs + 1U);
        *words = (uint16_t)(*words + (uint16_t)(end - start + 1U));
        i = (uint16_t)(end + 1U);
    }
    return I2C_OK;
}

/* FAE fs210x_set_i2s_params(): re-apply PLL dividers + sample-rate bits.
 * The FAE driver does this AFTER the DSP-RAM download (the RAM sequence
 * leaves the chip in power-down and can reset the clock setup), so it must
 * run before the caller enters PLAY. */
/* Look up the FAE tables.  Returns NULL when the compile-time BCLK / fs has
 * no entry - the caller then refuses to touch the chip rather than writing a
 * divider that silently mutes it. */
static const fs_pll_div_t *fs_pll_lookup(uint32_t bclk)
{
    unsigned int i;
    for (i = 0U; i < (unsigned int)(sizeof(fs_pll_div_tab) / sizeof(fs_pll_div_tab[0])); i++)
    {
        if (fs_pll_div_tab[i].bclk == bclk) { return &fs_pll_div_tab[i]; }
    }
    return 0;
}

static const fs_i2s_srate_t *fs_srate_lookup(uint32_t srate)
{
    unsigned int i;
    for (i = 0U; i < (unsigned int)(sizeof(fs_i2s_srate_tab) / sizeof(fs_i2s_srate_tab[0])); i++)
    {
        if (fs_i2s_srate_tab[i].srate == srate) { return &fs_i2s_srate_tab[i]; }
    }
    return 0;
}

static int fs_i2s_setup(void)
{
    const fs_pll_div_t *pll;
    const fs_i2s_srate_t *sr;
    uint16_t v = 0U;
    int ret;

    pll = fs_pll_lookup((uint32_t)FS_I2S_BCLK);
    sr  = fs_srate_lookup((uint32_t)FS_I2S_SRATE);
    if ((pll == 0) || (sr == 0))
    {
        printf("[FS] I2S: no FAE table entry for %luHz / BCLK %luHz (slot %u bit)\r\n",
               (unsigned long)FS_I2S_SRATE, (unsigned long)FS_I2S_BCLK,
               (unsigned int)FS_I2S_SLOT_BITS);
        return I2C_ERR_PARAM;
    }

    ret = fs_preset_wr(FS_REG_PLLCTRL1, pll->pll1, "PLL1");
    if (ret != I2C_OK) { return ret; }
    ret = fs_preset_wr(FS_REG_PLLCTRL2, pll->pll2, "PLL2");
    if (ret != I2C_OK) { return ret; }
    ret = fs_preset_wr(FS_REG_PLLCTRL3, pll->pll3, "PLL3");
    if (ret != I2C_OK) { return ret; }

    /* Read-modify-write I2SCTRL: I2SSR[15:12] = sample rate, bit8 = AUTO.
     * bit11 (I2SDOE) and bit2:0 (I2SF) are preserved as the table left them. */
    ret = i2c2_reg_read16(cur->addr7, FS_REG_I2SCTRL, &v, 0U);
    if (ret != I2C_OK)
    {
        printf("[FS] I2SCTRL read FAIL %s\r\n", i2c2_err_str(ret));
        return ret;
    }
    v = (uint16_t)((v & (uint16_t)~FS_I2SSR_MASK) | (uint16_t)(sr->i2ssr << 12));
#if FS_I2S_AUTO_DETECT
    v = (uint16_t)(v | FS_I2S_AUTO_BIT);
#else
    v = (uint16_t)(v & (uint16_t)~FS_I2S_AUTO_BIT);
#endif
    ret = fs_preset_wr(FS_REG_I2SCTRL, v, "I2SCTRL");
#if FS_PRESET_DEBUG
    if (ret == I2C_OK)
    {
        printf("[FS] I2S %luHz slot%u BCLK=%luHz%s PLL=%04X/%04X/%04X I2SCTRL=%04X\r\n",
               (unsigned long)FS_I2S_SRATE, (unsigned int)FS_I2S_SLOT_BITS,
               (unsigned long)FS_I2S_BCLK,
               (FS_I2S_AUTO_DETECT != 0U) ? " auto" : "",
               (unsigned int)pll->pll1, (unsigned int)pll->pll2,
               (unsigned int)pll->pll3, (unsigned int)v);
    }
#endif
    return ret;
}

int fs2105se_preset_apply(void)
{
    uint16_t i;
    int ret;
    uint8_t write_regs = 1U;
    uint8_t use_patch = 0U;
    uint8_t dac_path = 0U;
    uint16_t runs = 0U;
    uint16_t words = 0U;
    uint32_t wr0 = i2c2_stats_get()->writes;

#if FS_PRESET_DEBUG
    printf("[FS] preset %s %s: regs=%u ram=%u/ch\r\n", cur->name, cur->timestamp,
           (unsigned int)cur->reg_count, (unsigned int)cur->ram_count);
#endif

#if FS_VOL_FADE_ENABLE || FS_GLIDE_ENABLE || FS_DAC_MUTE_ENABLE
    /* Stop the audio before touching the chip.  The register table (DSPCFG /
     * DSPCTRL / I2SCTRL / PLL) and the CRAM are rewritten below, and a
     * half-updated DSP with audio flowing is the click heard between two
     * settings.  Two ways to get silence, best first:
     *   DACCTRL mute  -- DAC off, class-D stage stays in PLAY (no re-bias)
     *   SYSCTRL MUTE  -- stage muted, used when the DAC mute is disabled or
     *                    fails; the Hi-Z / power-down cycle then still runs. */
    if (fs_state_audible(amp_get_state()) != 0U)
    {
#if FS_VOL_FADE_ENABLE
        /* Ramp the DAC down to -95.8 dB first: muting alone cuts a signal that
         * may still be at full scale, which is audible as a tick. */
        (void)fs2105se_volume_fade_out();
#endif
#if FS_DAC_MUTE_ENABLE
        if (fs2105se_dac_mute(1U) == I2C_OK)
        {
            dac_path = 1U;
            board_delay_ms(FS_DAC_MUTE_MS);
        }
#endif
#if FS_GLIDE_ENABLE
        if (dac_path == 0U)
        {
            (void)fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_MUTE, "glide MUTE");
            board_delay_ms(FS_GLIDE_MS);
        }
#endif
    }
#endif

    /* Patch path: the chip already holds a profile with the same layout, so
     * only the words that actually differ have to travel.  The control
     * register table is usually byte-identical across exports and can be
     * skipped as well (the chip keeps its control state). */
#if FS_PATCH_ENABLE
    if ((chip_set != 0) && (fs_can_patch(chip_set, cur) != 0U))
    {
        use_patch = 1U;
        write_regs = (uint8_t)((fs_regs_identical(chip_set, cur) != 0U) ? 0U : 1U);
    }
#endif

    /* 1) Register table -- write in the tool's order (reg 0x0b appears
     *    twice: 0x0091 unlocks, 0x0000 locks again; order is significant).
     *    The table therefore leaves the DSP-RAM registers LOCKED. */
    ret = I2C_OK;
    if (write_regs != 0U)
    {
        for (i = 0U; i < cur->reg_count; i++)
        {
            /* A pending volume fade owns 0x39/0x3A/0x3B; replaying the table
             * would snap the volume back to 0 dB inside the silent window. */
            if (fs_vol_reg_guarded(cur->regs[i].reg_add) != 0U)
            {
                continue;
            }
            /* The chip needs a pause after each control register write (the FAE
             * HAL driver has this implicitly).  1 ms x 26 = 26 ms, negligible. */
            board_delay_ms(1U);
            ret = i2c2_reg_write16(cur->addr7,
                                   cur->regs[i].reg_add,
                                   cur->regs[i].reg_val, 0U);
            if (ret != I2C_OK)
            {
                printf("[FS] reg[%u]=%02X FAIL %s\r\n",
                       (unsigned int)i,
                       (unsigned int)cur->regs[i].reg_add,
                       i2c2_err_str(ret));
                chip_set = 0;
                return ret;
            }
        }
#if FS_PRESET_DEBUG
        printf("[FS] registers done (%u)\r\n", (unsigned int)cur->reg_count);
#endif
    }
#if FS_PRESET_DEBUG
    else
    {
        printf("[FS] registers unchanged (%u), skipped\r\n",
               (unsigned int)cur->reg_count);
    }
#endif

    /* 2) FAE fs210x_write_ram() sequence:
     *      SYSCTRL=Hi-Z -> FS_HIZ_DELAY_MS -> ACCKEY=0x0091 (unlock) -> L/R CRAM
     *      -> DACEQA=0 -> ACCKEY=0x0000 (lock)
     *      -> SYSCTRL=POWER_DOWN -> FS_PD_DELAY_MS
     *    Without the unlock the chip ignores DACEQA/WL/WH writes, which is
     *    why the CRAM read-back used to return all zeros.  Always run the
     *    cleanup (lock + power-down) even when a write fails. */
    ret = I2C_OK;
    if (dac_path != 0U)
    {
        /* DAC muted, output stage still in PLAY: the CRAM can be rewritten
         * without the Hi-Z / power-down round trip.  Gain is -95.8 dB and the
         * DAC is off, so the DSP sees no audible signal while its program
         * memory changes. */
        board_delay_ms(FS_DAC_MUTE_MS);
    }
    else
    {
        ret = fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_HIZ, "preset Hi-Z");
        if (ret == I2C_OK) { board_delay_ms(FS_HIZ_DELAY_MS); }
    }
    if (ret == I2C_OK) { ret = fs_preset_wr(FS_REG_ACCKEY, FS_ACCKEY_OPEN, "ACCKEY open"); }

    if (ret == I2C_OK)
    {
        if (use_patch != 0U)
        {
            ret = fs_cram_patch_ch("L", cur->base_l, chip_set->ram_l, cur->ram_l,
                                   cur->ram_count, &runs, &words);
        }
        else
        {
            ret = fs_cram_write_ch("L", cur->base_l, cur->ram_l);
        }
#if FS_PRESET_DEBUG
        if (ret == I2C_OK)
            printf("[FS] left CRAM done (%u)\r\n",
                   (unsigned int)((use_patch != 0U) ? words : cur->ram_count));
#endif
    }
    if (ret == I2C_OK)
    {
        if (use_patch != 0U)
        {
            ret = fs_cram_patch_ch("R", cur->base_r, chip_set->ram_r, cur->ram_r,
                                   cur->ram_count, &runs, &words);
        }
        else
        {
            ret = fs_cram_write_ch("R", cur->base_r, cur->ram_r);
        }
#if FS_PRESET_DEBUG
        if (ret == I2C_OK)
            printf("[FS] right CRAM done (%u)\r\n",
                   (unsigned int)((use_patch != 0U) ? words : cur->ram_count));
#endif
    }

    /* 3) Restore address, lock the key and (SYSCTRL path only) leave the chip
     *    in power-down.  Callers (init / reload) enter PLAY explicitly
     *    afterwards.  On the DACCTRL path the stage must stay in PLAY, so the
     *    power-down write is skipped and only the CRAM settle remains. */
    {
        int cleanup = fs_preset_wr(FS_REG_DACEQA, 0x0000U, "DACEQA restore");
        int lock = fs_preset_wr(FS_REG_ACCKEY, FS_ACCKEY_CLOSE, "ACCKEY close");
        int pd = I2C_OK;
        if (dac_path == 0U)
        {
            pd = fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_POWER_DOWN, "preset power-down");
            board_delay_ms(FS_PD_DELAY_MS);
        }
        else
        {
            board_delay_ms(FS_DAC_MUTE_MS);
        }
        if (ret == I2C_OK)
        {
            ret = (cleanup != I2C_OK) ? cleanup : ((lock != I2C_OK) ? lock : pd);
        }
    }

    /* 4) FAE fs210x_amp_init() order: after the RAM download (chip in
     *    power-down) re-apply PLL + I2S sample-rate setup.  The caller then
     *    switches to PLAY. */
    if (ret == I2C_OK)
    {
        ret = fs_i2s_setup();
    }

    /* The table in `cur` is now what the chip holds (PLAY is entered by the
     * caller).  Tracked so a switch to an identical table can be skipped and
     * the next switch only patches the difference. */
    cur_loaded = (ret == I2C_OK) ? 1U : 0U;
    chip_set   = (ret == I2C_OK) ? cur : 0;

#if FS_PRESET_DEBUG
    {
        uint32_t writes = i2c2_stats_get()->writes - wr0;
        if (use_patch != 0U)
        {
            printf("[FS] patch %s: %u word(s), %u run(s) L+R, %lu I2C write(s)\r\n",
                   (ret == I2C_OK) ? "OK" : "FAIL",
                   (unsigned int)words, (unsigned int)runs,
                   (unsigned long)writes);
        }
        else
        {
            printf("[FS] full load %s: %u word(s)/ch, %lu I2C write(s)\r\n",
                   (ret == I2C_OK) ? "OK" : "FAIL",
                   (unsigned int)cur->ram_count, (unsigned long)writes);
        }
    }
#endif

#if FS_DAC_MUTE_ENABLE
    /* A failed load must never leave the DAC muted: the caller returns an
     * error, the console would keep printing a valid state and the speaker
     * would stay silent.  Successful loads keep the mute until reload() has
     * faded the music back in. */
    if ((dac_path != 0U) && (ret != I2C_OK))
    {
        (void)fs2105se_dac_mute(0U);
    }
#endif

    return ret;
}

void fs2105se_preset_invalidate(void)
{
    /* SDZ low wipes the control registers and the whole coefficient RAM.
     * Forgetting the shadow here (rather than in every caller) makes a full
     * download a hard guarantee: the patch path in fs2105se_preset_apply()
     * is gated on chip_set, and chip_set is now always 0 after a power-down. */
    chip_set = 0;
    cur_loaded = 0U;
}

void fs2105se_preset_forget(void)
{
    /* The chip lost its content (PDN low / hardware reset): the next load
     * must be a full download, not a patch against stale expectations. */
    fs2105se_preset_invalidate();
    /* A reset also clears DACCTRL back to its 222Ch default, so the shadow
     * mute flag must not survive into the next session. */
    fs_dac_muted = 0U;
    /* The volume registers are back at their FF80h (0 dB) default, so a fade
     * that was still armed would later snap the level back to a target the
     * chip no longer sits at.  Disarm it; fs_vol_saved is kept because it is
     * the HOST's intent, not the chip's state, and the next init seeds from
     * it. */
    fs_vol_armed = 0U;
    fs2105se_unmute_cancel();
}

/* Read one CRAM word back.  Set DACEQA to the target address, then read the
 * low/high data registers (DACEQRL/DACEQRH).  Returns 0 on success. */
static int cram_readback(uint16_t addr, uint16_t *lo, uint16_t *hi)
{
    int ret;

    ret = i2c2_reg_write16(cur->addr7, FS_REG_DACEQA, addr, 0U);
    if (ret != I2C_OK) { return ret; }
    ret = i2c2_reg_read16(cur->addr7, FS_REG_DACEQRL, lo, 0U);
    if (ret != I2C_OK) { return ret; }
    ret = i2c2_reg_read16(cur->addr7, FS_REG_DACEQRH, hi, 0U);
    return ret;
}

int fs2105se_preset_verify(void)
{
    /* Sample indices across each channel: first, 1/4, 1/2, 3/4, last. */
    static const uint8_t frac_num[5] = { 0U, 1U, 2U, 3U, 4U };
    static const uint8_t frac_den = 4U;
    uint16_t devid = 0U;
    int ret;
    int fail = 0;
    uint8_t k;

    ret = i2c2_reg_read16(cur->addr7, FS_REG_DEVID, &devid, 0U);
    if (ret != I2C_OK)
    {
        printf("[VERIFY] DEVID read FAIL %s\r\n", i2c2_err_str(ret));
        fail++;
    }
    else
    {
        printf("[VERIFY] DEVID=0x%04X %s\r\n", (unsigned int)devid,
               (devid == 0x2019U) ? "OK" : "UNEXPECTED");
        if (devid != 0x2019U) { fail++; }
    }

    /* Sample the CRAM read-back port for information only.  The DACEQ RAM
     * registers are ACCKEY-protected: unlock while reading so the sampled
     * words reflect the real coefficients (with the key closed the port used
     * to return all zeros).  Still NOT a pass/fail criterion -- write
     * integrity is judged from the I2C transfer error counter below. */
    {
        int matched = 0;
        int read_err = 0;
        (void)fs_preset_wr(FS_REG_ACCKEY, FS_ACCKEY_OPEN, "verify ACCKEY open");
        for (k = 0U; k < 5U; k++)
        {
            uint16_t idx = (uint16_t)(((uint32_t)(cur->ram_count - 1U) * frac_num[k]) / frac_den);
            uint16_t bases[2] = { cur->base_l, cur->base_r };
            const struct ram_params *tabs[2] = { cur->ram_l, cur->ram_r };
            uint8_t ch;

            for (ch = 0U; ch < 2U; ch++)
            {
                uint16_t got_lo = 0U;
                uint16_t got_hi = 0U;
                uint16_t addr = (uint16_t)(bases[ch] + idx);
                ret = cram_readback(addr, &got_lo, &got_hi);
                if (ret != I2C_OK) { read_err++; continue; }
                if ((got_lo == tabs[ch][idx].ram_val_low_16bit) &&
                    (got_hi == tabs[ch][idx].ram_val_hight_16bit)) { matched++; }
            }
        }
        printf("[VERIFY] CRAM ref: %d/%d match, %d read err (info)\r\n",
               matched, (int)(4U * 2U + 2U), read_err);

        /* Spot-check the words the latest tool export changed (indices inside
         * one channel; the expected value comes from the table, so the check
         * stays valid when a newer export is dropped in).
         *
         * INFORMATIONAL ONLY: on this silicon the CRAM read-back port returns
         * coefficient word 0 (0000h/2019h) whatever DACEQA holds -- verified
         * on hardware with DACEQA=00CEh, with CAM burst mode, with the DSP
         * disabled and in power-down.  The tuning is therefore proven by
         *   (a) the preset timestamp printed at load, and
         *   (b) zero I2C NACK/timeout on all 1269 preset writes below. */
        if (read_err == 0)
        {
            static const uint16_t spot[] = { 0x0CEU, 0x123U, 0x124U };
            const uint8_t spot_n = (uint8_t)(sizeof(spot) / sizeof(spot[0]));
            int spot_ok = 0;
            int reg;

            for (k = 0U; k < spot_n; k++)
            {
                uint16_t bases[2] = { cur->base_l, cur->base_r };
                const struct ram_params *tabs[2] = { cur->ram_l, cur->ram_r };
                uint8_t ch;
                int word_ok = 1;

                for (ch = 0U; ch < 2U; ch++)
                {
                    uint16_t got_lo = 0U;
                    uint16_t got_hi = 0U;
                    uint16_t addr = (uint16_t)(bases[ch] + spot[k]);
                    ret = cram_readback(addr, &got_lo, &got_hi);
                    if (ret != I2C_OK)
                    {
                        word_ok = 0;
                        continue;
                    }
                    if ((got_lo != tabs[ch][spot[k]].ram_val_low_16bit) ||
                        (got_hi != tabs[ch][spot[k]].ram_val_hight_16bit))
                    {
                        word_ok = 0;
                    }
                }
                if (word_ok) { spot_ok++; }
            }

            for (reg = 0; reg < (int)spot_n; reg++)
            {
                printf("%s%03X", (reg == 0) ? "[VERIFY] spot " : "/",
                       (unsigned int)spot[reg]);
            }
            printf(": %d/%d match (info)\r\n", spot_ok * 2, (int)(spot_n * 2U));
        }
        (void)fs_preset_wr(FS_REG_ACCKEY, FS_ACCKEY_CLOSE, "verify ACCKEY close");
    }

    /* Reliable integrity check: every preset write is counted and any NACK /
     * timeout is recorded by the I2C driver.  Zero errors means all 25
     * registers and 616 CRAM words were acknowledged by the chip. */
    {
        const i2c2_stats_t *st = i2c2_stats_get();
        printf("[VERIFY] I2C WR=%lu RD=%lu err=%lu\r\n",
               (unsigned long)st->writes, (unsigned long)st->reads,
               (unsigned long)st->errors);
        if (st->errors != 0U) { fail++; }
    }

    printf("[VERIFY] result: %s (%d fail)\r\n",
           (fail == 0) ? "PASS" : "FAIL", fail);
    return (fail == 0) ? 0 : -1;
}

int fs2105se_preset_reload(void)
{
    int ret = fs2105se_preset_apply();
    uint8_t was_pending;

    if (ret != I2C_OK)
    {
        cur_loaded = 0U;
        chip_set = 0;
        /* A failed load must not swallow a pending unmute: the host asked for
         * sound, so still switch the stage on (best effort). */
        fs2105se_unmute_flush();
#if FS_VOL_FADE_ENABLE
        /* The load ramped the volume down before touching the chip; if it
         * failed half-way the DAC would stay at -95.8 dB and the board would
         * look "silent but playing".  fade_in() is a no-op when nothing is
         * armed, so this is safe on every failure path. */
        (void)fs2105se_volume_fade_in();
#endif
        return ret;
    }
    /* An EQ command that arrived while UNMUTE was still deferred: the load is
     * done, so this reload owns the unmute now.  Anything left pending after
     * this point comes from the poll timer path. */
    was_pending = fs2105se_unmute_take();

    /* fs2105se_preset_apply() leaves the chip in POWER_DOWN (FAE amp_init
     * semantics).  EQ / bypass-off callers expect the amp to keep playing,
     * so enter PLAY here with the FAE mode delay. */
#if FS_DAC_MUTE_ENABLE
    if (fs_dac_muted != 0U)
    {
        /* DACCTRL path: the stage never left PLAY, only the DAC is muted and
         * the volume sits at -95.8 dB.  Unmute in place and let the fade-in
         * bring the level back -- no power-stage ramp, hence no click.
         * If UNMUTE was still deferred, the chip is in SYSCTRL MUTE: switch
         * PLAY on *after* the coefficients landed, which is exactly the
         * "finish the EQ, then unmute" order the host burst implies. */
        if (was_pending != 0U)
        {
            ret = fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_PLAY, "reload PLAY (deferred unmute)");
            board_delay_ms(FS_PLAY_DELAY_MS);
#if FS_PRESET_DEBUG
            printf("[FS] EQ done -> PLAY (deferred unmute)\r\n");
#endif
        }
        if (ret == I2C_OK)
        {
            ret = fs2105se_dac_mute(0U);
            board_delay_ms(FS_DAC_MUTE_MS);
        }
#if FS_VOL_FADE_ENABLE
        (void)fs2105se_volume_fade_in();
#endif
        cur_loaded = (ret == I2C_OK) ? 1U : 0U;
        if (ret != I2C_OK) { chip_set = 0; }
        return ret;
    }
#endif
#if FS_GLIDE_ENABLE
    /* Climb back up one level at a time: POWER_DOWN -> Hi-Z -> MUTE -> PLAY.
     * A direct PD -> PLAY jump re-biases the output stage in a single step,
     * which is audible as a second click right after the load. */
    if (fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_HIZ, "reload Hi-Z") == I2C_OK)
    {
        board_delay_ms(FS_GLIDE_MS);
    }
    if (fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_MUTE, "reload MUTE") == I2C_OK)
    {
        board_delay_ms(FS_GLIDE_MS);
    }
#endif
    ret = fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_PLAY, "reload PLAY");
    board_delay_ms(FS_PLAY_DELAY_MS);
#if FS_VOL_FADE_ENABLE
    /* Play is up and the output stage has settled -> bring the music back
     * gradually instead of dumping it in at the previous level. */
    (void)fs2105se_volume_fade_in();
#endif
    cur_loaded = (ret == I2C_OK) ? 1U : 0U;
    if (ret != I2C_OK) { chip_set = 0; }
    return ret;
}

int fs2105se_preset_select(const fs_preset_set_t *set)
{
    if (set == 0)
    {
        return I2C_ERR_PARAM;
    }
    if (set != cur)
    {
        cur = set;
        /* Different table -> the data in the chip is no longer this set, but
         * `chip_set` still describes what the CRAM holds, so the next load
         * can patch instead of streaming everything. */
        cur_loaded = 0U;
    }
    return I2C_OK;
}

int fs2105se_preset_apply_eq(amp_eq_t eq)
{
    const fs_preset_set_t *set = fs_preset_for_eq(eq);

    /* Two profiles may still hold the same export (until each is retuned).
     * In that case the chip already has the right coefficients: skip the
     * whole 1269-write download and just keep playing.  `cur` still follows
     * the request, so the console reports the profile the host selected. */
    if ((cur_loaded != 0U) && (cur != 0) && (fs_preset_same(cur, set) != 0U))
    {
#if FS_PRESET_DEBUG
        printf("[FS] EQ %s same as %s, no reload\r\n", set->name, cur->name);
#endif
        cur = set;
        /* No download needed, but a deferred unmute still owes the host sound:
         * nothing else will come along to finish it early. */
        fs2105se_unmute_flush();
        return I2C_OK;
    }

    cur = set;
    cur_loaded = 0U;
    return fs2105se_preset_reload();
}

const char *fs2105se_preset_timestamp(void)
{
    return cur->timestamp;
}

const char *fs2105se_preset_name(void)
{
    return cur->name;
}

uint16_t fs2105se_preset_reg_count(void)
{
    return cur->reg_count;
}

uint16_t fs2105se_preset_ram_words(void)
{
    return (uint16_t)(cur->ram_count * 2U);
}
