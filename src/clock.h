/**
 * @file    clock.h
 * @brief   Register-level clock configuration for AT32L021 (no vendor SPL).
 *
 * Frequencies are kept in Hz.  system_core_clock follows the CMSIS convention
 * and stores the AHB (HCLK) frequency; system_sclk_clock stores the raw SCLK.
 */
#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>
#include "at32l021.h"

extern unsigned int system_core_clock;   /* AHB / HCLK */
extern uint32_t system_sclk_clock;       /* SCLK before AHB divider */
extern uint32_t system_apb1_clock;
extern uint32_t system_apb2_clock;
extern uint32_t system_adc_clock;

typedef enum
{
    CLOCK_PROFILE_HICK8 = 0,      /* HICK 8 MHz directly                         */
    CLOCK_PROFILE_HICK48,         /* HICK x6 = 48 MHz (misc2.hick_to_sclk)       */
    CLOCK_PROFILE_PLL_HICK48,     /* PLL: HICK/2 x12 = 48 MHz                    */
    CLOCK_PROFILE_HEXT8,          /* HEXT 8 MHz crystal directly                 */
    CLOCK_PROFILE_PLL_HEXT80      /* PLL: HEXT x10 = 80 MHz (needs LDO 1.2 V)    */
} clock_profile_t;

/* Recalculate all cached frequencies from CRM registers. */
void clock_update(void);

/* Apply one of the ready-made system clock profiles (also calls clock_update). */
void clock_config(clock_profile_t profile);
void clock_config_hick8(void);
void clock_config_hick48(void);
void clock_config_pll_hick48(void);
void clock_config_hext8(void);
void clock_config_pll_hext80(void);

/* Divider setters take the raw register encodings from at32l021_crm.h:
 *   AHB : CRM_AHB_DIV_1 (0x00), _2 (0x08), _4 (0x09) ... _512 (0x0F)
 *   APB : CRM_APB1_DIV_1 (0x00), _2 (0x04), _4 (0x05), _8 (0x06), _16 (0x07)
 *   ADC : CRM_ADC_DIV_2 (0x00) ... _16 (0x07)
 */
void clock_ahb_apb_set(uint32_t ahb_div, uint32_t apb1_div, uint32_t apb2_div);
void clock_adc_div_set(uint32_t adc_div);

/* Peripheral clock sources: 0 = PCLK, 1 = SCLK, 2 = HICK48, 3 = LEXT (USART only).
 * USART1 uses PCLK2 by default, USART2 uses PCLK1 by default; each can be
 * selected independently.  I2C2 has no source selector on this part: it
 * always runs from PCLK1.
 */
void clock_usart_source_set(uint32_t source); /* sets BOTH USART1 and USART2 */
void clock_usart1_source_set(uint32_t source);
void clock_usart2_source_set(uint32_t source);
uint32_t clock_usart1_freq(void);
uint32_t clock_usart2_freq(void);
void clock_i2c1_source_set(uint32_t source);
uint32_t clock_i2c2_freq(void);

/* CLKOUT: select from crm_clkout_select_type, div from crm_clkout_div_type. */
void clock_clkout_set(uint32_t select, uint32_t div);

#endif /* CLOCK_H */
