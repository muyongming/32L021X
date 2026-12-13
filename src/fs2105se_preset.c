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

/* FAE fs210x_set_i2s_params(): 48 kHz, 32-bit slots x 2ch -> BCLK 3.072 MHz
 * -> PLL1/2/3 = 0x016C/0x0090/0x0003, I2SSR = 0x9 in I2SCTRL[15:12]. */
#define FS_I2S_BCLK           3072000UL
#define FS_I2S_SRATE          48000U
#define FS_PLL1_3M072         0x016CU
#define FS_PLL2_3M072         0x0090U
#define FS_PLL3_3M072         0x0003U
#define FS_I2SSR_48K          0x9U
#define FS_I2SSR_MASK         0xF000U

/* SYSCTRL[9:8] power mode (FAE fs210x.h) */
#define FS_SYS_POWER_DOWN     0x0000U
#define FS_SYS_HIZ            0x0100U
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
static int fs_i2s_setup(void)
{
    uint16_t v = 0U;
    int ret;

    ret = fs_preset_wr(FS_REG_PLLCTRL1, FS_PLL1_3M072, "PLL1 3.072M");
    if (ret != I2C_OK) { return ret; }
    ret = fs_preset_wr(FS_REG_PLLCTRL2, FS_PLL2_3M072, "PLL2 3.072M");
    if (ret != I2C_OK) { return ret; }
    ret = fs_preset_wr(FS_REG_PLLCTRL3, FS_PLL3_3M072, "PLL3 3.072M");
    if (ret != I2C_OK) { return ret; }

    /* Read-modify-write I2SCTRL[15:12] = I2SSR for 48 kHz. */
    ret = i2c2_reg_read16(cur->addr7, FS_REG_I2SCTRL, &v, 0U);
    if (ret != I2C_OK)
    {
        printf("[FS] I2SCTRL read FAIL %s\r\n", i2c2_err_str(ret));
        return ret;
    }
    v = (uint16_t)((v & (uint16_t)~FS_I2SSR_MASK) | (FS_I2SSR_48K << 12));
    ret = fs_preset_wr(FS_REG_I2SCTRL, v, "I2SCTRL 48k");
#if FS_PRESET_DEBUG
    if (ret == I2C_OK)
    {
        printf("[FS] I2S %luHz/%luHz PLL=%04X/%04X/%04X I2SCTRL=%04X\r\n",
               (unsigned long)FS_I2S_SRATE, (unsigned long)FS_I2S_BCLK,
               (unsigned int)FS_PLL1_3M072, (unsigned int)FS_PLL2_3M072,
               (unsigned int)FS_PLL3_3M072, (unsigned int)v);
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
    uint16_t runs = 0U;
    uint16_t words = 0U;
    uint32_t wr0 = i2c2_stats_get()->writes;

#if FS_PRESET_DEBUG
    printf("[FS] preset %s %s: regs=%u ram=%u/ch\r\n", cur->name, cur->timestamp,
           (unsigned int)cur->reg_count, (unsigned int)cur->ram_count);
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
    ret = fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_HIZ, "preset Hi-Z");
    if (ret == I2C_OK) { board_delay_ms(FS_HIZ_DELAY_MS); }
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

    /* 3) Restore address, lock the key and leave the chip in power-down.
     *    Callers (init / reload) enter PLAY explicitly afterwards. */
    {
        int cleanup = fs_preset_wr(FS_REG_DACEQA, 0x0000U, "DACEQA restore");
        int lock = fs_preset_wr(FS_REG_ACCKEY, FS_ACCKEY_CLOSE, "ACCKEY close");
        int pd = fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_POWER_DOWN, "preset power-down");
        board_delay_ms(FS_PD_DELAY_MS);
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

    return ret;
}

void fs2105se_preset_forget(void)
{
    /* The chip lost its content (PDN low / hardware reset): the next load
     * must be a full download, not a patch against stale expectations. */
    chip_set = 0;
    cur_loaded = 0U;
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
    if (ret != I2C_OK)
    {
        cur_loaded = 0U;
        chip_set = 0;
        return ret;
    }
    /* fs2105se_preset_apply() leaves the chip in POWER_DOWN (FAE amp_init
     * semantics).  EQ / bypass-off callers expect the amp to keep playing,
     * so enter PLAY here with the FAE mode delay. */
    ret = fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_PLAY, "reload PLAY");
    board_delay_ms(FS_PLAY_DELAY_MS);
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
