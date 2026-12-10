/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/avr_spi.c
 * Purpose: AVR SPI master driver for the baby-skink runtime: implements
 *          the skink_spi_* ABI using direct register access. Both
 *          ATmega328p and ATmega2560 expose the primary SPI peripheral
 *          through the same register names (SPCR/SPSR/SPDR).
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * The driver masters the bus only — baby-skink firmware is the bus
 * owner in every realistic wiring. SS (chip select) is deliberately
 * NOT managed here: many devices need CS spanning several transfers,
 * so slave selection belongs to the application through mcu/gpio.
 * Init does configure the SS pin as an output because the AVR SPI
 * hardware drops out of master mode if SS is ever driven low while
 * configured as an input — a classic silent-hardware-failure trap.
 */
#ifdef __AVR__

#include "../../include/skink_rt.h"

#include <avr/io.h>

/* Pin assignments for the SPI hardware. Register names differ between
 * the two supported MCUs (PORTB bits differ), so use the datasheet
 * values directly. */
#if defined(__AVR_ATmega2560__)
/* Mega: SS=PB0(53) MOSI=PB2(51) MISO=PB3(50) SCK=PB1(52) */
#define SKINK_SPI_DDR   DDRB
#define SKINK_SPI_PORT  PORTB
#define SKINK_SPI_SS    0u
#define SKINK_SPI_MOSI  2u
#define SKINK_SPI_SCK   1u
#else
/* Uno/Nano: SS=PB2(10) MOSI=PB3(11) MISO=PB4(12) SCK=PB5(13) */
#define SKINK_SPI_DDR   DDRB
#define SKINK_SPI_PORT  PORTB
#define SKINK_SPI_SS    2u
#define SKINK_SPI_MOSI  3u
#define SKINK_SPI_SCK   5u
#endif

/* skink_spi_init configures the SPI peripheral as master, MSB first,
 * in the requested clock polarity/phase mode (0-3, same numbering as
 * the Arduino SPI library) at F_CPU/4 — 4 MHz at 16 MHz, fast enough
 * for displays and SD cards while safe for most peripherals. Out-of-range
 * modes clamp to mode 0 rather than programming undefined CPOL/CPHA
 * combinations. */
void skink_spi_init(int32_t mode) {
    uint8_t spcr;
    /* SS must be an output (or held high) or the hardware can drop
     * master mode; driving it is the application's job via mcu/gpio. */
    SKINK_SPI_DDR |= (uint8_t)((1u << SKINK_SPI_SS) | (1u << SKINK_SPI_MOSI) | (1u << SKINK_SPI_SCK));
    SKINK_SPI_PORT |= (uint8_t)(1u << SKINK_SPI_SS);
    spcr = (uint8_t)((1u << SPE) | (1u << MSTR));
    /* SPR1:0 = 0 -> clock/4; CPOL/CPHA encode the mode in bits 3:2 */
    if (mode >= 0 && mode <= 3) {
        spcr |= (uint8_t)(((uint8_t)mode & 0x3u) << 2);
    }
    SPCR = spcr;
}

/* skink_spi_transfer clocks one byte out while simultaneously clocking
 * one in — SPI is always full duplex. Returns the received byte. A
 * transfer at clock/4 takes 2 us at 16 MHz, so polling SPIF is the
 * correct design. */
int32_t skink_spi_transfer(int32_t b) {
    SPDR = (uint8_t)b;
    while ((SPSR & (1u << SPIF)) == 0u) {
    }
    return (int32_t)SPDR;
}

#endif /* __AVR__ */
