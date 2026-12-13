/**
  * @file    system_at32l021.c
  * @brief   Minimal CMSIS system file for AT32L021 (no vendor SPL dependency).
  *
  * Based on Artery's official system_at32l021.c, trimmed to direct register
  * accesses so this bare-metal project does not need to link at32l021_crm.c.
  * Default clock after reset: HICK = 8 MHz, SCLK = HICK, AHB/APB dividers = 1.
  */

#include "at32l021.h"
#include "clock.h"

/** System core clock in Hz (HICK_VALUE is 8000000 in at32l021_conf.h) */
unsigned int system_core_clock = HICK_VALUE;

/** Vector table offset: keep at flash base; change together with linker script
 *  if a bootloader is used. */
#define VECT_TAB_OFFSET 0x0U

void SystemInit(void)
{
  /* Enable HICK and wait until stable */
  CRM->ctrl_bit.hicken = TRUE;
  while (CRM->ctrl_bit.hickstbl != SET)
  {
  }

  /* Select HICK as system clock */
  CRM->cfg_bit.sclksel = CRM_SCLK_HICK;
  while (CRM->cfg_bit.sclksts != CRM_SCLK_HICK)
  {
  }

  /* Reset HEXT / BYPASS / CKDEN / PLL enable bits */
  CRM->ctrl &= ~(0x010D0000U);

  /* Reset clock dividers and PLL multiply/select bits */
  CRM->cfg = 0U;

  /* Reset PLL fractional/reference configuration */
  CRM->pll = 0x00001F10U;

  /* Reset CLKOUT */
  CRM->misc1 = 0U;

  /* Disable clock interrupt sources and clear pending flags */
  CRM->clkint = 0x009F0000U;

#ifdef VECT_TAB_SRAM
  SCB->VTOR = SRAM_BASE | VECT_TAB_OFFSET;
#else
  SCB->VTOR = FLASH_BASE | VECT_TAB_OFFSET;
#endif
}

void system_core_clock_update(void)
{
  /* Derive AHB/APB frequencies from the current CRM configuration. */
  clock_update();
}
