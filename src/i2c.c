/**
 * @file    i2c.c
 * @brief   Register-level I2C2 master, polling mode.
 *
 * Transfer flow follows Artery's i2c_application.c / AT32 reference manual:
 *   wait !BUSY -> set CTRL2 (addr, dir, cnt, ASTOPEN) -> GENSTART
 *   write: wait TDIS -> TXDT;  read: wait RDBF -> RXDT
 *   wait STOPF -> clear STOPF -> reset CTRL2
 *
 * i2c2_write_read() uses a repeated START between the register address and
 * the read phase, as required by the FS2105SE datasheet (Sr, not STOP).
 *
 * CLKCTRL is generated from the current PCLK1 frequency for ~100 kHz.
 * The counters are SCLL/SCLH = f_apb1/(2*100k) - 4, with SCLD = 3.
 * For timing-critical designs, verify the result with Artery's
 * I2C Timing Configuration tool and override I2C2_CLKCTRL_OVERRIDE below.
 */
#include "i2c.h"
#include "board.h"
#include "clock.h"

/* Uncomment to force a fixed CLKCTRL value (written while I2C2 is disabled). */
/* #define I2C2_CLKCTRL_OVERRIDE 0x00242424U */

#define I2C2_TIMEOUT_DEFAULT  (200000U)

static uint32_t i2c2_clkctrl_calc(uint32_t freq)
{
    uint32_t half_cycles;
    uint32_t sc;

#ifdef I2C2_CLKCTRL_OVERRIDE
    return I2C2_CLKCTRL_OVERRIDE;
#endif

    if (freq == 0U)
    {
        return 0U;
    }

    /* I2C clocks in one half of the SCL period at 100 kHz. */
    half_cycles = (freq + 100000U) / 200000U;
    /* ~3 cycles are consumed by the data-setup field (SCLD = 3). */
    sc = (half_cycles > 4U) ? (half_cycles - 4U) : 1U;
    if (sc > 0xFEU)
    {
        sc = 0xFEU;
    }

    /* SCLD = 3, SDAD = 0, DIVH/DIVL = 0 */
    return (3U << 20) | (sc << 8) | sc;
}

static void i2c2_ctrl2_reset(void)
{
    I2C2->ctrl2_bit.saddr   = 0U;
    I2C2->ctrl2_bit.dir     = 0U;
    I2C2->ctrl2_bit.cnt     = 0U;
    I2C2->ctrl2_bit.rlden   = 0U;
    I2C2->ctrl2_bit.astopen = 0U;
}

static int i2c2_wait_bus_free(uint32_t timeout)
{
    while ((I2C2->sts & I2C_BUSYF_FLAG) != 0U)
    {
        if (timeout-- == 0U)
        {
            return I2C_ERR_TIMEOUT;
        }
    }
    return I2C_OK;
}

static int i2c2_wait_flag_set(uint32_t flag, int check_ack, uint32_t timeout)
{
    while ((I2C2->sts & flag) == 0U)
    {
        if (check_ack && ((I2C2->sts & I2C_ACKFAIL_FLAG) != 0U))
        {
            I2C2->clr = I2C_ACKFAIL_FLAG;
            i2c2_ctrl2_reset();
            return I2C_ERR_ACKFAIL;
        }

        if (timeout-- == 0U)
        {
            return I2C_ERR_TIMEOUT;
        }
    }
    return I2C_OK;
}

void i2c2_init(void)
{
    /* Clocks: GPIOA (AHB) and I2C2 (APB1) */
    CRM->ahben_bit.gpioaen = TRUE;
    CRM->apb1en_bit.i2c2en = TRUE;

    /* Peripheral reset sequence: assert then release */
    CRM->apb1rst_bit.i2c2rst = TRUE;
    CRM->apb1rst_bit.i2c2rst = FALSE;

    /* PA0 = SCL (mux3 = i2c2_scl), PA1 = SDA (mux3 = i2c2_sda) */
    board_gpio_mux(GPIOA, 0, GPIO_MUX_3);
    board_gpio_mode(GPIOA, 0, GPIO_MODE_MUX);
    board_gpio_omode(GPIOA, 0, GPIO_OUTPUT_OPEN_DRAIN);
    board_gpio_pull(GPIOA, 0, GPIO_PULL_NONE);
    board_gpio_drive(GPIOA, 0, GPIO_DRIVE_STRENGTH_STRONGER);

    board_gpio_mux(GPIOA, 1, GPIO_MUX_3);
    board_gpio_mode(GPIOA, 1, GPIO_MODE_MUX);
    board_gpio_omode(GPIOA, 1, GPIO_OUTPUT_OPEN_DRAIN);
    board_gpio_pull(GPIOA, 1, GPIO_PULL_NONE);
    board_gpio_drive(GPIOA, 1, GPIO_DRIVE_STRENGTH_STRONGER);

    /* CLKCTRL must be written while I2C is disabled */
    I2C2->ctrl1_bit.i2cen = FALSE;
    I2C2->ctrl1_bit.dflt = 0U;
    I2C2->clkctrl = i2c2_clkctrl_calc(clock_i2c2_freq());
    i2c2_ctrl2_reset();
    I2C2->ctrl1_bit.i2cen = TRUE;
}

int i2c2_write(uint8_t addr7, const uint8_t *data, uint16_t len, uint32_t timeout)
{
    uint16_t i;
    int ret;

    if ((len == 0U) || (len > 255U) || (data == 0))
    {
        return I2C_ERR_PARAM;
    }
    if (timeout == 0U)
    {
        timeout = I2C2_TIMEOUT_DEFAULT;
    }

    ret = i2c2_wait_bus_free(timeout);
    if (ret != I2C_OK)
    {
        return ret;
    }

    /* addr7 << 1 leaves R/W bit 0 (write). ASTOPEN generates STOP after CNT bytes. */
    I2C2->ctrl2_bit.saddr   = (uint32_t)addr7 << 1;
    I2C2->ctrl2_bit.dir     = 0U;
    I2C2->ctrl2_bit.cnt     = len;
    I2C2->ctrl2_bit.rlden   = 0U;
    I2C2->ctrl2_bit.astopen = TRUE;
    I2C2->ctrl2_bit.genstart = TRUE;

    for (i = 0; i < len; i++)
    {
        ret = i2c2_wait_flag_set(I2C_TDIS_FLAG, 1, timeout);
        if (ret != I2C_OK)
        {
            return ret;
        }
        I2C2->txdt = data[i];
    }

    ret = i2c2_wait_flag_set(I2C_STOPF_FLAG, 1, timeout);
    if (ret == I2C_OK)
    {
        I2C2->clr = I2C_STOPF_FLAG;
        i2c2_ctrl2_reset();
    }
    return ret;
}

int i2c2_read(uint8_t addr7, uint8_t *data, uint16_t len, uint32_t timeout)
{
    uint16_t i;
    int ret;

    if ((len == 0U) || (len > 255U) || (data == 0))
    {
        return I2C_ERR_PARAM;
    }
    if (timeout == 0U)
    {
        timeout = I2C2_TIMEOUT_DEFAULT;
    }

    ret = i2c2_wait_bus_free(timeout);
    if (ret != I2C_OK)
    {
        return ret;
    }

    I2C2->ctrl2_bit.saddr   = (uint32_t)addr7 << 1;
    I2C2->ctrl2_bit.dir     = TRUE;  /* master receive */
    I2C2->ctrl2_bit.cnt     = len;
    I2C2->ctrl2_bit.rlden   = 0U;
    I2C2->ctrl2_bit.astopen = TRUE;
    I2C2->ctrl2_bit.genstart = TRUE;

    for (i = 0; i < len; i++)
    {
        ret = i2c2_wait_flag_set(I2C_RDBF_FLAG, 1, timeout);
        if (ret != I2C_OK)
        {
            return ret;
        }
        data[i] = (uint8_t)I2C2->rxdt;
    }

    ret = i2c2_wait_flag_set(I2C_STOPF_FLAG, 1, timeout);
    if (ret == I2C_OK)
    {
        I2C2->clr = I2C_STOPF_FLAG;
        i2c2_ctrl2_reset();
    }
    return ret;
}

int i2c2_write_read(uint8_t addr7, const uint8_t *tx, uint16_t txlen,
                    uint8_t *rx, uint16_t rxlen, uint32_t timeout)
{
    uint16_t i;
    int ret;

    if ((txlen == 0U) || (txlen > 255U) || (tx == 0) ||
        (rxlen == 0U) || (rxlen > 255U) || (rx == 0))
    {
        return I2C_ERR_PARAM;
    }
    if (timeout == 0U)
    {
        timeout = I2C2_TIMEOUT_DEFAULT;
    }

    ret = i2c2_wait_bus_free(timeout);
    if (ret != I2C_OK)
    {
        return ret;
    }

    /* Phase 1: write register address.  SOFT_STOP_MODE: no STOP after the
     * address bytes, so a repeated START can follow. */
    I2C2->ctrl2 = ((uint32_t)addr7 << 1) |
                  ((uint32_t)txlen << 16) |
                  I2C_GEN_START_WRITE;

    for (i = 0U; i < txlen; i++)
    {
        ret = i2c2_wait_flag_set(I2C_TDIS_FLAG, 1, timeout);
        if (ret != I2C_OK)
        {
            return ret;
        }
        I2C2->txdt = tx[i];
    }

    /* Wait until the address bytes are really out before Sr. */
    ret = i2c2_wait_flag_set(I2C_TDC_FLAG, 1, timeout);
    if (ret != I2C_OK)
    {
        return ret;
    }

    /* Phase 2: repeated START + read, auto STOP after rxlen bytes. */
    I2C2->ctrl2 = ((uint32_t)addr7 << 1) |
                  ((uint32_t)rxlen << 16) |
                  I2C_GEN_START_READ |
                  I2C_AUTO_STOP_MODE;

    for (i = 0U; i < rxlen; i++)
    {
        ret = i2c2_wait_flag_set(I2C_RDBF_FLAG, 1, timeout);
        if (ret != I2C_OK)
        {
            return ret;
        }
        rx[i] = (uint8_t)I2C2->rxdt;
    }

    ret = i2c2_wait_flag_set(I2C_STOPF_FLAG, 1, timeout);
    if (ret == I2C_OK)
    {
        I2C2->clr = I2C_STOPF_FLAG;
        i2c2_ctrl2_reset();
    }
    return ret;
}

int i2c2_reg_write16(uint8_t addr7, uint8_t reg, uint16_t value, uint32_t timeout)
{
    uint8_t buf[3];

    buf[0] = reg;
    buf[1] = (uint8_t)(value >> 8);      /* MSB first */
    buf[2] = (uint8_t)value;
    return i2c2_write(addr7, buf, 3U, timeout);
}

int i2c2_reg_read16(uint8_t addr7, uint8_t reg, uint16_t *value, uint32_t timeout)
{
    uint8_t rx[2];
    int ret;

    if (value == 0)
    {
        return I2C_ERR_PARAM;
    }

    ret = i2c2_write_read(addr7, &reg, 1U, rx, 2U, timeout);
    if (ret != I2C_OK)
    {
        return ret;
    }

    *value = (uint16_t)(((uint16_t)rx[0] << 8) | rx[1]);
    return I2C_OK;
}
