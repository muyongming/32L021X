/**
 * @file    clock.c
 * @brief   Register-level clock setup for AT32L021.
 *
 * The profiles follow Artery's at32l021_clock.c / at32l021_crm.c semantics:
 *   - reset CRM to the safe HICK 8 MHz clock first
 *   - raise FLASH wait states and LDO voltage before increasing SCLK
 *   - configure PLL (simple mode) while it is disabled, then enable and wait
 *   - set AHB/APB dividers, switch SCLK, then wait for sclksts to confirm
 *
 * External-crystal profiles require HEXT to be populated on the board.
 */
#include "clock.h"
#include "at32l021_flash.h"
#include "at32l021_pwc.h"

uint32_t system_sclk_clock = HICK_VALUE;
uint32_t system_apb1_clock = HICK_VALUE;
uint32_t system_apb2_clock = HICK_VALUE;
uint32_t system_adc_clock  = HICK_VALUE / 2U;

/* Same tables as Artery's system_at32l021.c / at32l021_crm.c */
static const uint8_t ahb_shift_tbl[16] = {
    0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U, 2U, 3U, 4U, 6U, 7U, 8U, 9U
};
static const uint8_t apb_div_tbl[8] = { 1U, 1U, 1U, 1U, 2U, 4U, 8U, 16U };
static const uint8_t adc_div_tbl[8] = { 2U, 4U, 6U, 8U, 2U, 12U, 8U, 16U };

static uint32_t ahb_divider(uint32_t raw)
{
    return 1UL << ahb_shift_tbl[raw & 0x0FU];
}

static uint32_t apb_divider(uint32_t raw)
{
    return apb_div_tbl[raw & 0x07U];
}

static void flash_wait_set(uint32_t sclk)
{
    uint32_t wtcyc;

    if (sclk > 64000000U)
    {
        wtcyc = (uint32_t)FLASH_WAIT_CYCLE_2;      /* 65~96 MHz */
    }
    else if (sclk > 32000000U)
    {
        wtcyc = (uint32_t)FLASH_WAIT_CYCLE_1;      /* 33~64 MHz */
    }
    else
    {
        wtcyc = (uint32_t)FLASH_WAIT_CYCLE_0;      /* 1~32 MHz */
    }
    FLASH->psr = 0x150U | wtcyc;
}

/* 1.2 V LDO is mandatory above 32 MHz on this part. */
static void ldo_1v2_enable(void)
{
    CRM->apb1en_bit.pwcen = TRUE;
    PWC->ctrl_bit.ldoovsel = PWC_LDO_OUTPUT_1V2;
}

/* PLL reference frequency selection, identical to crm_pll_config(). */
static void pll_config(crm_pll_clock_source_type source, crm_pll_mult_type mult)
{
    uint32_t ref;
    uint32_t fref = (uint32_t)CRM_PLL_FREF_4M;

    CRM->pll_bit.pllcfgen = FALSE;   /* simple integer-multiply mode */

    if (source == CRM_PLL_SOURCE_HICK)
    {
        CRM->cfg_bit.pllrcs = FALSE;
        ref = HICK_VALUE / 2U;
    }
    else
    {
        CRM->cfg_bit.pllrcs = TRUE;
        if (source == CRM_PLL_SOURCE_HEXT)
        {
            CRM->cfg_bit.pllhextdiv = FALSE;
            ref = HEXT_VALUE;
        }
        else
        {
            CRM->cfg_bit.pllhextdiv = TRUE;
            ref = HEXT_VALUE / 2U;
        }
    }

    if ((ref > 3900000U) && (ref < 5000000U))
    {
        fref = (uint32_t)CRM_PLL_FREF_4M;
    }
    else if ((ref > 5200000U) && (ref < 6250000U))
    {
        fref = (uint32_t)CRM_PLL_FREF_6M;
    }
    else if ((ref > 7812500U) && (ref < 8330000U))
    {
        fref = (uint32_t)CRM_PLL_FREF_8M;
    }
    else if ((ref > 8330000U) && (ref < 12500000U))
    {
        fref = (uint32_t)CRM_PLL_FREF_12M;
    }
    else if ((ref > 15625000U) && (ref < 20830000U))
    {
        fref = (uint32_t)CRM_PLL_FREF_16M;
    }
    else if ((ref > 20830000U) && (ref < 31255000U))
    {
        fref = (uint32_t)CRM_PLL_FREF_25M;
    }

    CRM->cfg_bit.pllmult_l = (uint32_t)mult & 0x0FU;
    CRM->cfg_bit.pllmult_h = ((uint32_t)mult & 0x30U) >> 4;
    CRM->pll_bit.pllfref = fref;
}

static void switch_to(crm_sclk_type target)
{
    CRM->cfg_bit.sclksel = (uint32_t)target;
    while (CRM->cfg_bit.sclksts != (uint32_t)target)
    {
    }
}

/* Get back to the known 8 MHz HICK state without depending on vendor SPL. */
static void clock_reset_common(void)
{
    CRM->ctrl_bit.hicken = TRUE;
    while (CRM->ctrl_bit.hickstbl != SET)
    {
    }

    CRM->misc2_bit.hick_to_sclk = 0U;
    CRM->cfg_bit.sclksel = (uint32_t)CRM_SCLK_HICK;
    while (CRM->cfg_bit.sclksts != (uint32_t)CRM_SCLK_HICK)
    {
    }

    /* Clear HEXTEN / BYPS / CKDEN / PLLEN, dividers, PLL and CLKOUT. */
    CRM->ctrl &= ~((1UL << 16) | (1UL << 18) | (1UL << 19) | (1UL << 24));
    CRM->cfg = 0U;
    CRM->pll = 0x00001F10U;
    CRM->clkint = 0x009F0000U;
    CRM->misc1 = 0U;
}

void clock_update(void)
{
    uint32_t sclk = HICK_VALUE;
    uint32_t mult;
    uint32_t ref;

    switch ((crm_sclk_type)CRM->cfg_bit.sclksts)
    {
        case CRM_SCLK_HICK:
            sclk = (CRM->misc2_bit.hick_to_sclk != RESET) ? (HICK_VALUE * 6U)
                                                          : HICK_VALUE;
            break;

        case CRM_SCLK_HEXT:
            sclk = HEXT_VALUE;
            break;

        case CRM_SCLK_PLL:
            if (CRM->pll_bit.pllcfgen == FALSE)
            {
                mult = CRM->cfg_bit.pllmult_l;
                if ((CRM->cfg_bit.pllmult_h != 0U) || (mult == 15U))
                {
                    mult += (16U * CRM->cfg_bit.pllmult_h) + 1U;
                }
                else
                {
                    mult += 2U;
                }

                ref = (CRM->cfg_bit.pllrcs == 0U)
                    ? (HICK_VALUE >> 1)
                    : ((CRM->cfg_bit.pllhextdiv != RESET) ? (HEXT_VALUE / 2U)
                                                          : HEXT_VALUE);
                sclk = ref * mult;
            }
            else
            {
                uint32_t pll_ms = CRM->pll_bit.pllms;
                uint32_t pll_ns = CRM->pll_bit.pllns;
                uint32_t pll_fr = CRM->pll_bit.pllfr;

                ref = (CRM->cfg_bit.pllrcs == 0U)
                    ? (HICK_VALUE >> 1)
                    : ((CRM->cfg_bit.pllhextdiv != RESET) ? (HEXT_VALUE / 2U)
                                                          : HEXT_VALUE);
                sclk = (uint32_t)(((uint64_t)ref * pll_ns) /
                                  (pll_ms * (1UL << pll_fr)));
            }
            break;

        default:
            break;
    }

    system_sclk_clock = sclk;
    system_core_clock = sclk / ahb_divider(CRM->cfg_bit.ahbdiv);
    system_apb1_clock = system_core_clock / apb_divider(CRM->cfg_bit.apb1div);
    system_apb2_clock = system_core_clock / apb_divider(CRM->cfg_bit.apb2div);
    system_adc_clock  = system_core_clock /
                        adc_div_tbl[(CRM->cfg_bit.adcdiv_l |
                                    (CRM->cfg_bit.adcdiv_h << 2)) & 0x07U];
}

void clock_ahb_apb_set(uint32_t ahb_div, uint32_t apb1_div, uint32_t apb2_div)
{
    CRM->cfg_bit.ahbdiv  = ahb_div & 0x0FU;
    CRM->cfg_bit.apb1div = apb1_div & 0x07U;
    CRM->cfg_bit.apb2div = apb2_div & 0x07U;
    clock_update();
}

void clock_adc_div_set(uint32_t adc_div)
{
    uint32_t raw = adc_div & 0x07U;
    CRM->cfg_bit.adcdiv_l = raw & 0x03U;
    CRM->cfg_bit.adcdiv_h = (raw >> 2) & 0x01U;
    clock_update();
}

void clock_config(clock_profile_t profile)
{
    clock_reset_common();

    switch (profile)
    {
        case CLOCK_PROFILE_HICK8:
            flash_wait_set(HICK_VALUE);
            clock_ahb_apb_set(CRM_AHB_DIV_1, CRM_APB1_DIV_1, CRM_APB2_DIV_1);
            break;

        case CLOCK_PROFILE_HICK48:
            ldo_1v2_enable();
            flash_wait_set(HICK_VALUE * 6U);
            /* APB1 = HCLK = 48 MHz: I2C2 has no independent clock source on
             * this part, and 1 MHz SCL needs PCLK1 >= 10 MHz.  CLKCTRL is
             * recalculated from this frequency by i2c2_init(). */
            clock_ahb_apb_set(CRM_AHB_DIV_1, CRM_APB1_DIV_1, CRM_APB2_DIV_1);
            CRM->misc2_bit.hick_to_sclk = 1U;
            break;

        case CLOCK_PROFILE_PLL_HICK48:
            ldo_1v2_enable();
            pll_config(CRM_PLL_SOURCE_HICK, CRM_PLL_MULT_12); /* 4 MHz x 12 */
            CRM->ctrl_bit.pllen = TRUE;
            while (CRM->ctrl_bit.pllstbl != SET)
            {
            }
            flash_wait_set(HICK_VALUE * 6U);
            clock_ahb_apb_set(CRM_AHB_DIV_1, CRM_APB1_DIV_1, CRM_APB2_DIV_1);
            switch_to(CRM_SCLK_PLL);
            break;

        case CLOCK_PROFILE_HEXT8:
            CRM->ctrl_bit.hexten = TRUE;
            while (CRM->ctrl_bit.hextstbl != SET)
            {
            }
            flash_wait_set(HEXT_VALUE);
            clock_ahb_apb_set(CRM_AHB_DIV_1, CRM_APB1_DIV_1, CRM_APB2_DIV_1);
            switch_to(CRM_SCLK_HEXT);
            break;

        case CLOCK_PROFILE_PLL_HEXT80:
            ldo_1v2_enable();
            CRM->ctrl_bit.hexten = TRUE;
            while (CRM->ctrl_bit.hextstbl != SET)
            {
            }
            pll_config(CRM_PLL_SOURCE_HEXT, CRM_PLL_MULT_10); /* 8 MHz x 10 */
            CRM->ctrl_bit.pllen = TRUE;
            while (CRM->ctrl_bit.pllstbl != SET)
            {
            }
            flash_wait_set(HEXT_VALUE * 10U);
            /* APB1 = 5 MHz; I2C2/SCL timing recalculated from this frequency. */
            clock_ahb_apb_set(CRM_AHB_DIV_1, CRM_APB1_DIV_16, CRM_APB2_DIV_1);
            switch_to(CRM_SCLK_PLL);
            break;

        default:
            break;
    }

    clock_update();
}

void clock_config_hick8(void)       { clock_config(CLOCK_PROFILE_HICK8); }
void clock_config_hick48(void)      { clock_config(CLOCK_PROFILE_HICK48); }
void clock_config_pll_hick48(void)  { clock_config(CLOCK_PROFILE_PLL_HICK48); }
void clock_config_hext8(void)       { clock_config(CLOCK_PROFILE_HEXT8); }
void clock_config_pll_hext80(void)  { clock_config(CLOCK_PROFILE_PLL_HEXT80); }

void clock_usart_source_set(uint32_t source)
{
    clock_usart1_source_set(source);
    clock_usart2_source_set(source);
}

void clock_usart1_source_set(uint32_t source)
{
    CRM->piclks_bit.usart1sel = source & 0x03U;
}

void clock_usart2_source_set(uint32_t source)
{
    CRM->piclks_bit.usart2sel = source & 0x03U;
}

uint32_t clock_usart1_freq(void)
{
    switch (CRM->piclks_bit.usart1sel)
    {
        case 1U: return system_sclk_clock;
        case 2U: return HICK_VALUE * 6U;
        case 3U: return LEXT_VALUE;
        default: return system_apb2_clock;
    }
}

uint32_t clock_usart2_freq(void)
{
    switch (CRM->piclks_bit.usart2sel)
    {
        case 1U: return system_sclk_clock;
        case 2U: return HICK_VALUE * 6U;
        case 3U: return LEXT_VALUE;
        default: return system_apb1_clock;
    }
}

void clock_i2c1_source_set(uint32_t source)
{
    CRM->piclks_bit.i2c1sel = source & 0x03U;
}

/* I2C2 has no PICLKS selector on AT32L021: it is clocked from PCLK1. */
uint32_t clock_i2c2_freq(void)
{
    return system_apb1_clock;
}

void clock_clkout_set(uint32_t select, uint32_t div)
{
    CRM->cfg_bit.clkout_sel = select & 0x07U;
    CRM->misc1_bit.clkout_sel = (select >> 3) & 0x01U;
    CRM->misc1_bit.clkoutdiv = div & 0x0FU;
}
