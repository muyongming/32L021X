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
 * CLKCTRL is generated from the current PCLK1 frequency and the requested
 * SCL rate (I2C2_SPEED_HZ, or `i2cspeed <hz>` at run time).  The counters are
 * SCLL/SCLH = f_apb1/(2*f_scl) - (SCLD+1), with SCLD fixed at 3 (tHD;DAT of
 * 4 PCLK = 83 ns, legal for 100 kHz / 400 kHz / 1 MHz alike).
 * For timing-critical designs, verify the result with Artery's
 * I2C Timing Configuration tool and override I2C2_CLKCTRL_OVERRIDE below.
 */
#include <stdio.h>
#include "i2c.h"
#include "board.h"
#include "clock.h"

/* Uncomment to force a fixed CLKCTRL value (written while I2C2 is disabled). */
/* #define I2C2_CLKCTRL_OVERRIDE 0x00242424U */

/* Data-hold field in I2C kernel clocks: SCL falling edge -> SDA change.
 * 3 keeps tHD;DAT short enough for 1 MHz and is the value verified on the
 * FS2105SE board; do not raise it together with a fast SCL rate. */
#define I2C2_SCLD 3U

/* Print every 16-bit register R/W.  Off by default: loading a full preset
 * issues ~1900 writes, which would flood the console and slow startup. */
#define I2C2_RW_DEBUG 0

/* Print a line whenever a transfer fails (never silent on error). */
#define I2C2_ERR_DEBUG 1

/* Set to 0 to silence the I2C init console (printf goes to USART1 debug UART). */
#ifndef I2C2_DEBUG
#define I2C2_DEBUG 1
#endif

#define I2C2_TIMEOUT_DEFAULT  (200000U)

/* A NACK/timeout leaves the AT32 I2C state machine half-way through a
 * transfer.  Without a full recovery the next START never completes and
 * every following access times out.  Retry the register access a few times
 * after resetting the peripheral (the chip needs a short pause after some
 * control-register writes before it ACKs the next one). */
#define I2C2_MAX_RETRY        3U
#define I2C2_RETRY_DELAY_MS   1U

/* ---- Transfer statistics ---- */
static i2c2_stats_t i2c2_stats;

/* Effective SCL rate in Hz (I2C2_SPEED_HZ until i2c2_set_speed() changes it). */
static uint32_t i2c2_speed_hz = I2C2_SPEED_HZ;

void i2c2_stats_reset(void)
{
    uint32_t i;
    uint8_t *p = (uint8_t *)&i2c2_stats;
    for (i = 0U; i < sizeof(i2c2_stats); i++)
    {
        p[i] = 0U;
    }
}

const i2c2_stats_t *i2c2_stats_get(void)
{
    return &i2c2_stats;
}

const char *i2c2_err_str(int ret)
{
    switch (ret)
    {
        case I2C_OK:          return "OK";
        case I2C_ERR_TIMEOUT: return "TIMEOUT";
        case I2C_ERR_ACKFAIL: return "ACKFAIL";
        case I2C_ERR_STOP:    return "STOP";
        case I2C_ERR_PARAM:   return "PARAM";
        default:              return "UNKNOWN";
    }
}

void i2c2_stats_dump(void)
{
    const i2c2_stats_t *s = &i2c2_stats;
    printf("[I2C2] stats: WR=%lu RD=%lu err=%lu (ack=%lu to=%lu) last=%s\r\n",
           (unsigned long)s->writes, (unsigned long)s->reads,
           (unsigned long)s->errors, (unsigned long)s->err_ackfail,
           (unsigned long)s->err_timeout, i2c2_err_str(s->last_error));
}

static void i2c2_ctrl2_reset(void);

/* Pause between two register accesses, as a divisor of HCLK.
 * 12000 ~= 1 ms (default: 2x margin over the measured-clean 0.5 ms),
 * 4000 ~= 3 ms (original safe value), 24000 ~= 0.5 ms. */
#ifndef I2C2_SETTLE_DIV
#define I2C2_SETTLE_DIV   12000U
#endif

/* Short bus-free pause between register accesses.  The FS2105SE needs time
 * to digest a control-register write; earlier builds got this delay for free
 * from the per-write debug printf().  Without it back-to-back transfers get
 * NACKed and can stall the bus.  The last known-good build (1873 writes,
 * err=0) got ~2.6 ms of spacing from a per-write debug printf().
 * The loop count tracks HCLK so the pause stays ~1 ms at any clock:
 * 8 MHz -> 2000, 48 MHz -> 12000. */
static void i2c2_bus_settle(void)
{
    volatile uint32_t n;
    /* Divider -> pause: 4000 ~= 3 ms, 12000 ~= 1 ms (default), 24000 ~= 0.5 ms.
     * Override with -DI2C2_SETTLE_DIV=... to trade speed for margin. */
    uint32_t loops = (system_core_clock >= 8000000U)
                   ? (system_core_clock / I2C2_SETTLE_DIV)
                   : (2000U * 4000U / I2C2_SETTLE_DIV);

    for (n = 0U; n < loops; n++)
    {
    }
}

/* ~10 us SCL half-period delay used by the manual bus-clear pulses
 * (8 MHz -> 20 loops, 48 MHz -> 120). */
static void i2c2_bit_delay(void)
{
    volatile uint32_t n;
    uint32_t loops = (system_core_clock >= 8000000U)
                   ? (system_core_clock / 400000U) : 20U;

    for (n = 0U; n < loops; n++)
    {
    }
}

/* Full bus recovery after a failed transfer.
 * A NACK / busy slave can hold SDA (or stretch SCL) low: the master then
 * cannot issue a START, BUSYF stays clear and TDIS never arrives, so every
 * later access times out with STS=0x1 (TDBE only).  Just toggling I2CEN is
 * NOT enough.  Do the standard recovery: take the pins back as open-drain
 * GPIO, clock SCL 9 times so the slave releases SDA, emit a STOP, then
 * restore the I2C mux and reset the peripheral. */
static void i2c2_bus_recover(void)
{
    uint32_t clkctrl = I2C2->clkctrl;
    uint8_t i;

    I2C2->ctrl1_bit.i2cen = FALSE;

    board_gpio_mux(GPIOA, 0, GPIO_MUX_0);
    board_gpio_mux(GPIOA, 1, GPIO_MUX_0);
    board_gpio_mode(GPIOA, 0, GPIO_MODE_OUTPUT);
    board_gpio_mode(GPIOA, 1, GPIO_MODE_OUTPUT);
    board_gpio_omode(GPIOA, 0, GPIO_OUTPUT_OPEN_DRAIN);
    board_gpio_omode(GPIOA, 1, GPIO_OUTPUT_OPEN_DRAIN);
    board_gpio_set(GPIOA, 0);       /* SCL high */
    board_gpio_set(GPIOA, 1);       /* SDA high */

    for (i = 0U; i < 9U; i++)
    {
        board_gpio_clear(GPIOA, 0);
        i2c2_bit_delay();
        board_gpio_set(GPIOA, 0);
        i2c2_bit_delay();
    }
    /* STOP: SDA low while SCL high, then SDA high */
    board_gpio_clear(GPIOA, 1);
    i2c2_bit_delay();
    board_gpio_set(GPIOA, 0);
    i2c2_bit_delay();
    board_gpio_set(GPIOA, 1);
    i2c2_bit_delay();

    /* Restore I2C2 pin mux (SCL/SDA = mux3, open drain, no pull). */
    board_gpio_mux(GPIOA, 0, GPIO_MUX_3);
    board_gpio_mux(GPIOA, 1, GPIO_MUX_3);
    board_gpio_mode(GPIOA, 0, GPIO_MODE_MUX);
    board_gpio_mode(GPIOA, 1, GPIO_MODE_MUX);
    board_gpio_omode(GPIOA, 0, GPIO_OUTPUT_OPEN_DRAIN);
    board_gpio_omode(GPIOA, 1, GPIO_OUTPUT_OPEN_DRAIN);
    board_gpio_pull(GPIOA, 0, GPIO_PULL_NONE);
    board_gpio_pull(GPIOA, 1, GPIO_PULL_NONE);
    board_gpio_drive(GPIOA, 0, GPIO_DRIVE_STRENGTH_STRONGER);
    board_gpio_drive(GPIOA, 1, GPIO_DRIVE_STRENGTH_STRONGER);

    /* Reset the peripheral state machine, restore timing, re-enable. */
    CRM->apb1rst_bit.i2c2rst = TRUE;
    CRM->apb1rst_bit.i2c2rst = FALSE;
    I2C2->clkctrl = clkctrl;
    i2c2_ctrl2_reset();
    I2C2->ctrl1_bit.i2cen = TRUE;
}

/* Record the outcome of one low-level transfer. */
static int i2c2_record(int ret)
{
    if (ret != I2C_OK)
    {
        i2c2_stats.errors++;
        i2c2_stats.last_error = ret;
        if (ret == I2C_ERR_ACKFAIL)      { i2c2_stats.err_ackfail++; }
        else if (ret == I2C_ERR_TIMEOUT) { i2c2_stats.err_timeout++; }
        else if (ret == I2C_ERR_PARAM)   { i2c2_stats.err_param++; }

        /* Recover BEFORE printing: printf is slow and must not run while
         * the peripheral is stuck mid-transfer. */
        {
            uint32_t sts = I2C2->sts;
            i2c2_bus_recover();
#if I2C2_ERR_DEBUG
            printf("[I2C2] ERR %s STS=%08lX\r\n",
                   i2c2_err_str(ret), (unsigned long)sts);
#endif
        }
    }
    return ret;
}

/* Build CLKCTRL for f_scl from PCLK1.
 * One SCL half period is (SCLx + SCLD + 1) kernel clocks, so
 *   SCLx = round(PCLK1 / (2 * f_scl)) - (SCLD + 1)
 * (the "+1" is the counter's own clock and SCLD the data-hold field).
 * E.g. 48 MHz / 400 kHz -> half = 60 -> SCLx = 56 -> CLKCTRL = 0x00383838. */
static uint32_t i2c2_sc_from_speed(uint32_t pclk, uint32_t scl_hz)
{
    uint32_t half_cycles;
    uint32_t sc;

    half_cycles = (pclk + scl_hz) / (2U * scl_hz);   /* rounded */
    sc = (half_cycles > (I2C2_SCLD + 1U)) ? (half_cycles - (I2C2_SCLD + 1U)) : 1U;
    if (sc > 0xFEU)
    {
        sc = 0xFEU;
    }
    return sc;
}

static uint32_t i2c2_clkctrl_from_sc(uint32_t sc)
{
    /* SCLD, SDAD = 0, DIVH/DIVL = 0 */
    return (I2C2_SCLD << 20) | (sc << 8) | sc;
}

uint32_t i2c2_get_speed(void)
{
    return i2c2_speed_hz;
}

uint32_t i2c2_clkctrl_get(void)
{
    return I2C2->clkctrl;
}

int i2c2_set_speed(uint32_t scl_hz)
{
    uint32_t pclk;
    uint32_t lowest;
    uint32_t sc;
    uint32_t clkctrl;

    pclk = clock_i2c2_freq();
    if (pclk == 0U)
    {
        return I2C_ERR_PARAM;
    }

    /* Lowest rate the 8-bit SCLL/SCLH counter can reach at this PCLK1. */
    lowest = pclk / (2U * (0xFEU + I2C2_SCLD + 1U));
    if (lowest < I2C2_SPEED_MIN_HZ)
    {
        lowest = I2C2_SPEED_MIN_HZ;
    }
    if (scl_hz > I2C2_SPEED_MAX_HZ)
    {
        scl_hz = I2C2_SPEED_MAX_HZ;
    }
    if (scl_hz < lowest)
    {
        scl_hz = lowest;
    }

#ifdef I2C2_CLKCTRL_OVERRIDE
    clkctrl = I2C2_CLKCTRL_OVERRIDE;
    i2c2_speed_hz = scl_hz;          /* fixed timing: keep the request */
#else
    sc = i2c2_sc_from_speed(pclk, scl_hz);
    clkctrl = i2c2_clkctrl_from_sc(sc);
    /* Report the rate the divider really produces: at PCLK1 = 8 MHz a
     * request for 1 MHz lands on 800 kHz, and the caller sees that. */
    i2c2_speed_hz = pclk / (2U * (sc + I2C2_SCLD + 1U));
#endif

    /* CLKCTRL is only writable with the peripheral disabled; a transfer in
     * flight would be corrupted, so callers must be between transfers. */
    I2C2->ctrl1_bit.i2cen = FALSE;
    I2C2->clkctrl = clkctrl;
    I2C2->ctrl1_bit.i2cen = TRUE;

    return I2C_OK;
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
    uint32_t pclk1;
    uint32_t clkctrl;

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

    /* CLKCTRL must be written while I2C is disabled; i2c2_set_speed() also
     * clamps the requested rate to what PCLK1 can actually divide down to. */
    pclk1 = clock_i2c2_freq();

    I2C2->ctrl1_bit.i2cen = FALSE;
    I2C2->ctrl1_bit.dflt = 0U;
    i2c2_ctrl2_reset();
    (void)i2c2_set_speed(I2C2_SPEED_HZ);
    clkctrl = I2C2->clkctrl;
#if I2C2_DEBUG
    printf("[I2C2] PA0=SCL PA1=SDA %lukHz PCLK=%u CLKCTRL=%08lX\r\n",
           (unsigned long)(i2c2_speed_hz / 1000U),
           (unsigned int)pclk1, (unsigned long)clkctrl);
#endif
}

int i2c2_write(uint8_t addr7, const uint8_t *data, uint16_t len, uint32_t timeout)
{
    uint16_t i;
    int ret;

    i2c2_stats.writes++;
    if ((len == 0U) || (len > 255U) || (data == 0))
    {
        return i2c2_record(I2C_ERR_PARAM);
    }
    if (timeout == 0U)
    {
        timeout = I2C2_TIMEOUT_DEFAULT;
    }

    ret = i2c2_wait_bus_free(timeout);
    if (ret != I2C_OK)
    {
        return i2c2_record(ret);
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
            return i2c2_record(ret);
        }
        I2C2->txdt = data[i];
        i2c2_stats.bytes_tx++;
    }

    ret = i2c2_wait_flag_set(I2C_STOPF_FLAG, 1, timeout);
    if (ret == I2C_OK)
    {
        I2C2->clr = I2C_STOPF_FLAG;
        i2c2_ctrl2_reset();
    }
    return i2c2_record(ret);
}

int i2c2_read(uint8_t addr7, uint8_t *data, uint16_t len, uint32_t timeout)
{
    uint16_t i;
    int ret;

    if ((len == 0U) || (len > 255U) || (data == 0))
    {
        return i2c2_record(I2C_ERR_PARAM);
    }
    i2c2_stats.reads++;
    if (timeout == 0U)
    {
        timeout = I2C2_TIMEOUT_DEFAULT;
    }

    ret = i2c2_wait_bus_free(timeout);
    if (ret != I2C_OK)
    {
        return i2c2_record(ret);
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
            return i2c2_record(ret);
        }
        data[i] = (uint8_t)I2C2->rxdt;
        i2c2_stats.bytes_rx++;
    }

    ret = i2c2_wait_flag_set(I2C_STOPF_FLAG, 1, timeout);
    if (ret == I2C_OK)
    {
        I2C2->clr = I2C_STOPF_FLAG;
        i2c2_ctrl2_reset();
    }
    return i2c2_record(ret);
}

int i2c2_write_read(uint8_t addr7, const uint8_t *tx, uint16_t txlen,
                    uint8_t *rx, uint16_t rxlen, uint32_t timeout)
{
    uint16_t i;
    int ret;

    if ((txlen == 0U) || (txlen > 255U) || (tx == 0) ||
        (rxlen == 0U) || (rxlen > 255U) || (rx == 0))
    {
        return i2c2_record(I2C_ERR_PARAM);
    }
    i2c2_stats.write_reads++;
    if (timeout == 0U)
    {
        timeout = I2C2_TIMEOUT_DEFAULT;
    }

    ret = i2c2_wait_bus_free(timeout);
    if (ret != I2C_OK)
    {
        return i2c2_record(ret);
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
            return i2c2_record(ret);
        }
        I2C2->txdt = tx[i];
        i2c2_stats.bytes_tx++;
    }

    /* Wait until the address bytes are really out before Sr. */
    ret = i2c2_wait_flag_set(I2C_TDC_FLAG, 1, timeout);
    if (ret != I2C_OK)
    {
        return i2c2_record(ret);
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
            return i2c2_record(ret);
        }
        rx[i] = (uint8_t)I2C2->rxdt;
        i2c2_stats.bytes_rx++;
    }

    ret = i2c2_wait_flag_set(I2C_STOPF_FLAG, 1, timeout);
    if (ret == I2C_OK)
    {
        I2C2->clr = I2C_STOPF_FLAG;
        i2c2_ctrl2_reset();
    }
    return i2c2_record(ret);
}

static int i2c2_reg_write16_impl(uint8_t addr7, uint8_t reg, uint16_t value,
                                 uint32_t timeout, uint8_t settle)
{
    uint8_t buf[3];
    uint8_t attempt;
    int ret;

    buf[0] = reg;
    buf[1] = (uint8_t)(value >> 8);      /* MSB first */
    buf[2] = (uint8_t)value;
    for (attempt = 0U; attempt < I2C2_MAX_RETRY; attempt++)
    {
        ret = i2c2_write(addr7, buf, 3U, timeout);
        if (ret == I2C_OK)
        {
            if (attempt != 0U)
            {
                printf("[I2C2] reg %02X write retry %u OK\r\n",
                       (unsigned int)reg, (unsigned int)attempt);
            }
            break;
        }
        board_delay_ms(I2C2_RETRY_DELAY_MS);
    }
    if (settle != 0U)
    {
        i2c2_bus_settle();
    }
#if I2C2_RW_DEBUG
    printf("[I2C2] W %02X:%02X=%04X %s\r\n",
           (unsigned int)addr7, (unsigned int)reg, (unsigned int)value,
           i2c2_err_str(ret));
#endif
    return ret;
}

int i2c2_reg_write16(uint8_t addr7, uint8_t reg, uint16_t value, uint32_t timeout)
{
    return i2c2_reg_write16_impl(addr7, reg, value, timeout, 1U);
}

int i2c2_reg_write16_fast(uint8_t addr7, uint8_t reg, uint16_t value, uint32_t timeout)
{
    return i2c2_reg_write16_impl(addr7, reg, value, timeout, 0U);
}

int i2c2_reg_read16(uint8_t addr7, uint8_t reg, uint16_t *value, uint32_t timeout)
{
    uint8_t rx[2];
    uint8_t attempt;
    int ret;

    if (value == 0)
    {
        return i2c2_record(I2C_ERR_PARAM);
    }

    for (attempt = 0U; attempt < I2C2_MAX_RETRY; attempt++)
    {
        ret = i2c2_write_read(addr7, &reg, 1U, rx, 2U, timeout);
        if (ret == I2C_OK)
        {
            if (attempt != 0U)
            {
                printf("[I2C2] reg %02X read retry %u OK\r\n",
                       (unsigned int)reg, (unsigned int)attempt);
            }
            break;
        }
        board_delay_ms(I2C2_RETRY_DELAY_MS);
    }
    i2c2_bus_settle();
    if (ret != I2C_OK)
    {
        return ret;
    }

    *value = (uint16_t)(((uint16_t)rx[0] << 8) | rx[1]);
#if I2C2_RW_DEBUG
    printf("[I2C2] R %02X:%02X=%04X\r\n",
           (unsigned int)addr7, (unsigned int)reg, (unsigned int)*value);
#endif
    return I2C_OK;
}
