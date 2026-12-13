/**
 * @file    fs_preset_set.c
 * @brief   EQ command -> FS2105SE tuning-set mapping.
 */
#include "fs_preset_set.h"

const fs_preset_set_t *fs_preset_for_eq(amp_eq_t eq)
{
    switch (eq)
    {
        case AMP_EQ_TREBLE_BOOST: return &fs_preset_treble;
        case AMP_EQ_VOICE:        return &fs_preset_voice;
        case AMP_EQ_BYPASS:       return &fs_preset_bypass;
        case AMP_EQ_BASS_BOOST:   /* not used by the product -> STD tuning */
        case AMP_EQ_GENTLE:       /* ditto                              */
        case AMP_EQ_STANDARD:
        default:                  return &fs_preset_std;
    }
}

uint8_t fs_preset_same(const fs_preset_set_t *a, const fs_preset_set_t *b)
{
    uint16_t i;

    if ((a == 0) || (b == 0))
    {
        return 0U;
    }
    if (a == b)
    {
        return 1U;
    }
    if ((a->reg_count != b->reg_count) || (a->ram_count != b->ram_count) ||
        (a->base_l != b->base_l) || (a->base_r != b->base_r))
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
    for (i = 0U; i < a->ram_count; i++)
    {
        if ((a->ram_l[i].ram_val_hight_16bit != b->ram_l[i].ram_val_hight_16bit) ||
            (a->ram_l[i].ram_val_low_16bit   != b->ram_l[i].ram_val_low_16bit) ||
            (a->ram_r[i].ram_val_hight_16bit != b->ram_r[i].ram_val_hight_16bit) ||
            (a->ram_r[i].ram_val_low_16bit   != b->ram_r[i].ram_val_low_16bit))
        {
            return 0U;
        }
    }
    return 1U;
}
