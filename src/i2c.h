/**
 * @file    i2c.h
 * @brief   Minimal I2C2 master driver (polling) for AT32L021.
 *
 * Wiring: PA0 = I2C2_SCL (mux3), PA1 = I2C2_SDA (mux3).
 * External 4.7 kohm pull-ups to VDD are required on SCL and SDA.
 * I2C2 is clocked from PCLK1; CLKCTRL is derived from the current APB1 clock.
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

void    i2c2_init(void);
int     i2c2_write(uint8_t addr7, const uint8_t *data, uint16_t len, uint32_t timeout);
int     i2c2_read(uint8_t addr7, uint8_t *data, uint16_t len, uint32_t timeout);
int     i2c2_write_read(uint8_t addr7, const uint8_t *tx, uint16_t txlen,
                        uint8_t *rx, uint16_t rxlen, uint32_t timeout);

/* 8-bit register address + 16-bit register value helpers (MSB first).
 * Useful for audio codecs such as FS2105SE, whose registers are 16-bit wide. */
int     i2c2_reg_write16(uint8_t addr7, uint8_t reg, uint16_t value, uint32_t timeout);
int     i2c2_reg_read16(uint8_t addr7, uint8_t reg, uint16_t *value, uint32_t timeout);

/* Backward-compatible names from the PB8/PB9 I2C1 version. */
#define i2c1_init      i2c2_init
#define i2c1_write     i2c2_write
#define i2c1_read      i2c2_read
#define i2c1_write_read i2c2_write_read

#endif /* I2C_H */
