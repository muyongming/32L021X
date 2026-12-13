/**
 * @file    fs2105se.h
 * @brief   FS2105SE (FourSemi) digital input Class-D amplifier backend.
 *
 * I2C: I2C2 on PA0(SCL)/PA1(SDA), 7-bit slave address 0x68 by default
 *      (ADS pin pulled up to DVDD through 4.7 kohm).  Each FS2105SE
 *      register is 16-bit wide and is written MSB first.
 * PDN: FS2105SE SDZ pin, driven by MCU PA5.  1 = normal, 0 = shutdown.
 */
#ifndef FS2105SE_H
#define FS2105SE_H

#include <stdint.h>
#include "board.h"
#include "amp.h"

/* Default ADS resistor: 4.7 kohm pull-up to DVDD.  Other options:
 * 15 kohm -> 0x69, 47 kohm -> 0x6A, 120 kohm -> 0x6B. */
#define FS2105SE_ADDR7          0x68U

#define FS2105SE_PDN_PORT       GPIOA
#define FS2105SE_PDN_PIN        5U

/* 2 x 15-band EQ, 5 coefficients per biquad band (b0,b1,b2,a1,a2). */
#define FS2105SE_EQ_BANDS       15U
#define FS2105SE_EQ_COEFFS_PER_BAND 5U
#define FS2105SE_EQ_COEFF_COUNT (FS2105SE_EQ_BANDS * FS2105SE_EQ_COEFFS_PER_BAND)

/* Weak tables: override any of them in board code to use real tuning data. */
extern const uint32_t fs2105se_eq_standard[FS2105SE_EQ_COEFF_COUNT];
extern const uint32_t fs2105se_eq_bass[FS2105SE_EQ_COEFF_COUNT];
extern const uint32_t fs2105se_eq_treble[FS2105SE_EQ_COEFF_COUNT];
extern const uint32_t fs2105se_eq_voice[FS2105SE_EQ_COEFF_COUNT];
extern const uint32_t fs2105se_eq_gentle[FS2105SE_EQ_COEFF_COUNT];

/* DEVID read from register 0x03 during init (datasheet default: 0x2019). */
extern uint16_t fs2105se_devid;

/* Install FS2105SE as the active amp backend and initialize the hardware. */
void fs2105se_init(void);

/* Host "init" command: pull PDN/SDZ low, release it, then download the full
 * register map + coefficient RAM again (rises to PLAY).  Also restores the
 * host volume captured before the toggle. */
void fs2105se_reinit(void);
const amp_ops_t *fs2105se_ops_get(void);

/* Direct 16-bit register access (mainly for diagnostics/custom tuning). */
int fs2105se_reg_write16(uint8_t reg, uint16_t value);
int fs2105se_reg_read16(uint8_t reg, uint16_t *value);

/* PA5 / SDZ control: high = normal operation, low = shutdown/reset. */
void fs2105se_pdn(uint8_t high);

#endif /* FS2105SE_H */
