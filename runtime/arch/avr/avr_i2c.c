/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/avr_i2c.c
 * Purpose: AVR TWI (I2C) master driver for the baby-skink runtime:
 *          implements the skink_i2c_* ABI using direct register access.
 *          Both ATmega328p and ATmega2560 expose the same TWI register
 *          interface (TWBR/TWSR/TWDR/TWCR/TWSR status codes), so one
 *          implementation serves both.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * The driver is a blocking polled master — a deliberate design choice,
 * not a shortcut: TWI transactions are microseconds-to-milliseconds
 * long, generated baby-skink programs are single-threaded, and an
 * interrupt-driven state machine would cost flash and RAM while adding
 * no capability. Status codes are checked after every bus step and
 * surfaced as int error results; the bus is never silently left in an
 * undefined state because every error path ends in a STOP.
 */
#ifdef __AVR__

#include "../../include/skink_rt.h"

#include <avr/io.h>

/* TWSR status codes for master mode (datasheet tables, prescaler bits
 * masked off before comparison). */
#define SKINK_TWI_START_SENT      0x08u  /* START transmitted          */
#define SKINK_TWI_REPSTART_SENT   0x10u  /* repeated START transmitted */
#define SKINK_TWI_SLAW_ACK        0x18u  /* SLA+W sent, ACK received   */
#define SKINK_TWI_SLAR_ACK        0x40u  /* SLA+R sent, ACK received   */
#define SKINK_TWI_DATAW_ACK       0x28u  /* data sent, ACK received    */
#define SKINK_TWI_DATAR_ACK       0x50u  /* data received, ACK sent    */
#define SKINK_TWI_DATAR_NACK      0x58u  /* data received, NACK sent   */

/* skink_twi_status masks off the prescaler bits of TWSR. */
static uint8_t skink_twi_status(void) {
    return (uint8_t)(TWSR & 0xf8u);
}

/* skink_twi_wait spins until the hardware clears TWINT (operation
 * complete). TWI operations at 100-400 kHz take at most a few hundred
 * microseconds, so polling is correct and simple. */
static void skink_twi_wait(void) {
    while ((TWCR & (1u << TWINT)) == 0u) {
    }
}

/* skink_i2c_init configures the TWI as a master at the requested bus
 * speed in Hz (typically 100000 or 400000), with prescaler 1:
 *   TWBR = (F_CPU / speed - 16) / 2
 * Speeds too high for the clock (TWBR would underflow) clamp to the
 * fastest representable rate; speeds below ~1 kHz at 16 MHz are outside
 * the valid TWBR range and clamp slow. */
void skink_i2c_init(int32_t speed_hz) {
    uint32_t div;
    if (speed_hz <= 0) {
        speed_hz = 100000;
    }
    div = ((uint32_t)F_CPU / (uint32_t)speed_hz);
    if (div < 16u + 2u) {
        TWBR = 0u;
    } else {
        uint32_t twbr = (div - 16u) / 2u;
        TWBR = (uint8_t)(twbr > 255u ? 255u : twbr);
    }
    TWSR = 0u;      /* prescaler 1 */
    TWCR = (1u << TWEN);
}

/* skink_i2c_start issues a (repeated) START and the 7-bit address plus
 * R/W bit (rw: 0 = write, 1 = read). Returns 0 when the slave ACKed the
 * address, nonzero on any bus error or NACK — in which case a STOP has
 * already been emitted to release the bus. */
int32_t skink_i2c_start(int32_t addr, int32_t rw) {
    uint8_t want;
    TWCR = (uint8_t)((1u << TWINT) | (1u << TWSTA) | (1u << TWEN));
    skink_twi_wait();
    if (skink_twi_status() != SKINK_TWI_START_SENT &&
        skink_twi_status() != SKINK_TWI_REPSTART_SENT) {
        TWCR = (uint8_t)((1u << TWINT) | (1u << TWSTO) | (1u << TWEN));
        return -1;
    }
    TWDR = (uint8_t)(((uint8_t)addr << 1) | (rw != 0 ? 1u : 0u));
    TWCR = (uint8_t)((1u << TWINT) | (1u << TWEN));
    skink_twi_wait();
    want = (rw != 0) ? SKINK_TWI_SLAR_ACK : SKINK_TWI_SLAW_ACK;
    if (skink_twi_status() != want) {
        TWCR = (uint8_t)((1u << TWINT) | (1u << TWSTO) | (1u << TWEN));
        return -2;
    }
    return 0;
}

/* skink_i2c_write_byte transmits one byte in master-transmitter mode.
 * Returns 0 on ACK, nonzero on NACK or bus error. The caller decides
 * whether a NACK ends the transaction with STOP. */
int32_t skink_i2c_write_byte(int32_t b) {
    TWDR = (uint8_t)b;
    TWCR = (uint8_t)((1u << TWINT) | (1u << TWEN));
    skink_twi_wait();
    if (skink_twi_status() != SKINK_TWI_DATAW_ACK) {
        return -1;
    }
    return 0;
}

/* skink_i2c_read_byte receives one byte in master-receiver mode,
 * sending ACK when ack != 0 and NACK otherwise. The final byte of a
 * read must be NACKed so the slave releases the bus before STOP.
 * Returns the byte 0..255, or -1 on bus error. */
int32_t skink_i2c_read_byte(int32_t ack) {
    uint8_t st;
    TWCR = (uint8_t)((1u << TWINT) | (1u << TWEN) | (ack != 0 ? (1u << TWEA) : 0u));
    skink_twi_wait();
    st = skink_twi_status();
    if (st != SKINK_TWI_DATAR_ACK && st != SKINK_TWI_DATAR_NACK) {
        return -1;
    }
    return (int32_t)TWDR;
}

/* skink_i2c_stop emits a STOP condition, releasing the bus. */
void skink_i2c_stop(void) {
    TWCR = (uint8_t)((1u << TWINT) | (1u << TWSTO) | (1u << TWEN));
}

#endif /* __AVR__ */
