/**
 * @file    i2c.h
 * @brief   Minimal I2C2 master driver (polling) for AT32L021.
 *
 * Wiring: PA0 = I2C2_SCL (mux3), PA1 = I2C2_SDA (mux3).
 * External 4.7 kohm pull-ups to VDD are required on SCL and SDA.
 * I2C2 is clocked from PCLK1; CLKCTRL is derived from the current APB1 clock
 * and the requested SCL rate, so the bus speed can be changed at run time.
 */
#ifndef I2C_H
#define I2C_H

#include <stdint.h>

/* Return codes */
#define I2C_OK          0
#define I2C_ERR_TIMEOUT 1
#define I2C_ERR_ACKFAIL 2
#define I2C_ERR_STOP    3
#define I2C_ERR_PARAM   4

/* SCL bus rate.
 *   ordinary parts  : 100 kHz (standard mode)
 *   most codecs     : 400 kHz (fast mode)
 *   FS2105SE        : up to 1000 kHz - but see the timing note below
 *
 * FS2105SE datasheet Table 8 (400 kHz mode) requires tLOW >= 1.3 us,
 * tHIGH >= 0.6 us, tR/tF <= 300 ns.  At PCLK1 = 48 MHz one half period is
 * (SCLx + SCLD + 1) = 60 clocks at a 400 kHz request, i.e. only 1.25 us,
 * which misses the 1.3 us minimum.  350 kHz yields 69 clocks = 1.44 us,
 * leaving margin for the +/-1% HICK48 tolerance and for a loaded bus.
 * 1 MHz is also out of spec with the board's 4.7 kohm pull-ups: tR there
 * must be <= 120 ns, while 4.7k * 50 pF already gives ~200 ns.
 * Override with -DI2C2_SPEED_HZ=..., or at run time with `i2cspeed <hz>`. */
#ifndef I2C2_SPEED_HZ
#define I2C2_SPEED_HZ   350000U
#endif
#define I2C2_SPEED_MIN_HZ   100000U
#define I2C2_SPEED_MAX_HZ   1000000U

void    i2c2_init(void);

/* Re-program CLKCTRL for the requested SCL rate (I2C2 is briefly disabled
 * while CLKCTRL is written, so issue it between transfers, not inside one).
 * The value is clamped to [I2C2_SPEED_MIN_HZ, I2C2_SPEED_MAX_HZ] and to what
 * PCLK1 can divide down to.  Returns I2C_OK or I2C_ERR_PARAM (no PCLK1). */
int     i2c2_set_speed(uint32_t scl_hz);
uint32_t i2c2_get_speed(void);          /* effective SCL rate in Hz */
uint32_t i2c2_clkctrl_get(void);        /* CLKCTRL currently programmed */
int     i2c2_write(uint8_t addr7, const uint8_t *data, uint16_t len, uint32_t timeout);
int     i2c2_read(uint8_t addr7, uint8_t *data, uint16_t len, uint32_t timeout);
int     i2c2_write_read(uint8_t addr7, const uint8_t *tx, uint16_t txlen,
                        uint8_t *rx, uint16_t rxlen, uint32_t timeout);

/* 8-bit register address + 16-bit register value helpers (MSB first).
 * Useful for audio codecs such as FS2105SE, whose registers are 16-bit wide. */
int     i2c2_reg_write16(uint8_t addr7, uint8_t reg, uint16_t value, uint32_t timeout);
int     i2c2_reg_read16(uint8_t addr7, uint8_t reg, uint16_t *value, uint32_t timeout);

/* Same transfer without the ~1 ms post-write bus pause.  Only for streaming
 * *data* into a multi-word port (FS2105SE DACEQWL/DACEQWH): the pause exists
 * for control-register digest time, and at 350 kHz the transfer's own STOP/
 * START gap is enough for those two registers.  Never use it for control
 * registers -- back-to-back writes there get NACKed. */
int     i2c2_reg_write16_fast(uint8_t addr7, uint8_t reg, uint16_t value, uint32_t timeout);

/* Transfer counters for verifying that I2C/RAM writes actually went through.
 * Reset before an operation, then dump/get afterwards. */
typedef struct
{
    uint32_t writes;        /* i2c2_write() calls attempted */
    uint32_t reads;         /* i2c2_read() calls attempted */
    uint32_t write_reads;   /* i2c2_write_read() calls attempted */
    uint32_t bytes_tx;      /* data bytes handed to TXDT (excludes addr/reg) */
    uint32_t bytes_rx;      /* data bytes read from RXDT */
    uint32_t errors;        /* total failed calls */
    uint32_t err_ackfail;
    uint32_t err_timeout;
    uint32_t err_param;
    int      last_error;
} i2c2_stats_t;

void                i2c2_stats_reset(void);
const i2c2_stats_t *i2c2_stats_get(void);
void                i2c2_stats_dump(void);
const char         *i2c2_err_str(int ret);

/* Backward-compatible names from the PB8/PB9 I2C1 version. */
#define i2c1_init      i2c2_init
#define i2c1_write     i2c2_write
#define i2c1_read      i2c2_read
#define i2c1_write_read i2c2_write_read

#endif /* I2C_H */
