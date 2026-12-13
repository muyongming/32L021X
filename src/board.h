/**
 * @file    board.h
 * @brief   Tiny register-level GPIO helpers for AT32L021.
 *          No vendor HAL/SPL source files are used.
 */
#ifndef BOARD_H
#define BOARD_H

#include "at32l021.h"

/* GPIO_MODE_INPUT / OUTPUT / MUX / ANALOG come from at32l021_gpio.h */
static inline void board_gpio_mode(gpio_type *port, uint8_t pin, uint32_t mode)
{
    uint32_t shift = (uint32_t)pin * 2U;
    port->cfgr = (port->cfgr & ~(0x3U << shift)) | ((mode & 0x3U) << shift);
}

static inline void board_gpio_omode(gpio_type *port, uint8_t pin, uint32_t open_drain)
{
    uint32_t mask = (1UL << pin);
    if (open_drain)
        port->omode |= mask;
    else
        port->omode &= ~mask;
}

static inline void board_gpio_pull(gpio_type *port, uint8_t pin, uint32_t pull)
{
    uint32_t shift = (uint32_t)pin * 2U;
    port->pull = (port->pull & ~(0x3U << shift)) | ((pull & 0x3U) << shift);
}

static inline void board_gpio_drive(gpio_type *port, uint8_t pin, uint32_t drive)
{
    uint32_t shift = (uint32_t)pin * 2U;
    port->odrvr = (port->odrvr & ~(0x3U << shift)) | ((drive & 0x3U) << shift);
}

/* Same encoding as Artery's gpio_pin_mux_config(): 4 bits per pin,
   pins 0..7 in muxl, pins 8..15 in muxh. */
static inline void board_gpio_mux(gpio_type *port, uint8_t pin, uint32_t mux)
{
    uint32_t shift = ((uint32_t)pin & 0x7U) * 4U;
    uint32_t value = (mux & 0xFU) << shift;

    if (pin >= 8U)
    {
        port->muxh &= ~(0xFUL << shift);
        port->muxh |= value;
    }
    else
    {
        port->muxl &= ~(0xFUL << shift);
        port->muxl |= value;
    }
}

static inline void board_gpio_set(gpio_type *port, uint8_t pin)
{
    port->odt |= (1UL << pin);
}

static inline void board_gpio_clear(gpio_type *port, uint8_t pin)
{
    port->odt &= ~(1UL << pin);
}

static inline void board_gpio_toggle(gpio_type *port, uint8_t pin)
{
    port->odt ^= (1UL << pin);
}

static inline uint32_t board_gpio_read(gpio_type *port, uint8_t pin)
{
    return (port->idt >> pin) & 1UL;
}

/* Crude busy-loop delay; the loop count tracks the current HCLK.
 * 8 MHz HICK -> 800 iterations, 48 MHz -> 4800 iterations. */
extern unsigned int system_core_clock;

static inline void board_delay_ms(uint32_t ms)
{
    volatile uint32_t n;
    uint32_t loops = (system_core_clock >= 8000000U)
                   ? (system_core_clock / 10000U) : 800U;

    while (ms--)
    {
        for (n = 0; n < loops; n++)
        {
        }
    }
}

#endif /* BOARD_H */
