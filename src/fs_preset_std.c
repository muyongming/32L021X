/**
 * @file    fs_preset_std.c
 * @brief   STD profile (EA038 0x03) -- standard tuning.
 *
 * Retune: export "Preset 0 / Dev 0" from FS-Techno into fs21xx_params_std.h.
 * The tables are file-static to the export header, so each profile must live
 * in its own translation unit (they all use the same symbol names).
 */
#include "fs21xx_params_std.h"
#include "fs_preset_set.h"

const fs_preset_set_t fs_preset_std =
{
    "STD",
    FS21XX_PRESET_PRESET0_DEV0_TIME,
    reg_params_tab_preset0_dev0,
    (uint16_t)(sizeof(reg_params_tab_preset0_dev0) / sizeof(reg_params_tab_preset0_dev0[0])),
    ram_params_tab_l_ch_preset0_dev0,
    ram_params_tab_r_ch_preset0_dev0,
    (uint16_t)(sizeof(ram_params_tab_l_ch_preset0_dev0) /
              sizeof(ram_params_tab_l_ch_preset0_dev0[0])),
    (uint8_t)FS21XX_DEV_ADD_PRESET0_DEV0,
    0x000U,
    0x200U
};
