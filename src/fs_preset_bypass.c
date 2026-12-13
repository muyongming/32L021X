/**
 * @file    fs_preset_bypass.c
 * @brief   BYPASS profile -- the default (unprocessed) EQ parameter set.
 *
 * "BYPASS" used to mean DSP-off test mode.  It is now the default tuning:
 * the host sends BYPASS (EA038 0x20) to fall back to the factory / flat EQ
 * instead of switching the DSP off.
 *
 * fs21xx_params_bypass.h currently holds a verbatim copy of the STD export
 * as a placeholder; retune it the same way (export "Preset 0 / Dev 0" into
 * that header, or drop the file into src/eq_conf/ and run convert_eq.bat).
 * The tables are file-static to the export header, so each profile must live
 * in its own translation unit (they all use the same symbol names).
 */
#include "fs21xx_params_bypass.h"
#include "fs_preset_set.h"

const fs_preset_set_t fs_preset_bypass =
{
    "BYPASS",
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
