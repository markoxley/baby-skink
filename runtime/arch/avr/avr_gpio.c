/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/avr_gpio.c
 * Purpose: AVR GPIO driver for the baby-skink runtime: implements
 *          skink_pin_mode / skink_pin_write / skink_pin_read for
 *          Arduino-style logical pin numbers using direct register
 *          access.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Structure: each pin number maps to a (port index, bit) pair in a
 * per-MCU table. The ATmega2560 has more ports and a completely
 * different logical pin map than the 328p, so the tables are selected
 * at compile time; adding another AVR MCU means adding one more table,
 * no logic changes. Out-of-range pins are ignored defensively rather
 * than corrupting unrelated registers.
 *
 * Pin modes: 0 = input (high-Z), 1 = output, 2 = input with pull-up.
 */
#ifdef __AVR__

#include "../../include/skink_rt.h"

#include <avr/io.h>

/* logical pin modes (shared with the compiler's codegen constants) */
#define SKINK_PIN_MODE_INPUT        0  /* high-impedance input          */
#define SKINK_PIN_MODE_OUTPUT       1  /* push-pull output              */
#define SKINK_PIN_MODE_INPUT_PULLUP 2  /* input with internal pull-up   */

/* (port index, bit) pair describing one logical Arduino pin. */
typedef struct {
    uint8_t port;   /* index into the per-MCU port tables below */
    uint8_t bit;    /* bit number within the port, 0..7 */
} SkinkAvrPin;

#if defined(__AVR_ATmega2560__)

/* ATmega2560 ports: A B C D E F G H J K L -> indices 0..10 */
enum {
    SKINK_PA, SKINK_PB, SKINK_PC, SKINK_PD, SKINK_PE, SKINK_PF,
    SKINK_PG, SKINK_PH, SKINK_PJ, SKINK_PK, SKINK_PL
};

/* Arduino Mega 2560 logical pin map: D0..D53 then A0..A15 (54..69) */
static const SkinkAvrPin skink_pin_table[] = {
    {SKINK_PE, 0}, {SKINK_PE, 1}, {SKINK_PE, 4}, {SKINK_PE, 5},  /* 0-3   */
    {SKINK_PG, 5}, {SKINK_PE, 3}, {SKINK_PH, 3}, {SKINK_PH, 4},  /* 4-7   */
    {SKINK_PH, 5}, {SKINK_PH, 6}, {SKINK_PB, 4}, {SKINK_PB, 5},  /* 8-11  */
    {SKINK_PB, 6}, {SKINK_PB, 7}, {SKINK_PJ, 1}, {SKINK_PJ, 0},  /* 12-15 */
    {SKINK_PH, 1}, {SKINK_PH, 0}, {SKINK_PD, 3}, {SKINK_PD, 2},  /* 16-19 */
    {SKINK_PD, 1}, {SKINK_PD, 0}, {SKINK_PA, 0}, {SKINK_PA, 1},  /* 20-23 */
    {SKINK_PA, 2}, {SKINK_PA, 3}, {SKINK_PA, 4}, {SKINK_PA, 5},  /* 24-27 */
    {SKINK_PA, 6}, {SKINK_PA, 7}, {SKINK_PC, 7}, {SKINK_PC, 6},  /* 28-31 */
    {SKINK_PC, 5}, {SKINK_PC, 4}, {SKINK_PC, 3}, {SKINK_PC, 2},  /* 32-35 */
    {SKINK_PC, 1}, {SKINK_PC, 0}, {SKINK_PD, 7}, {SKINK_PG, 2},  /* 36-39 */
    {SKINK_PG, 1}, {SKINK_PG, 0}, {SKINK_PL, 7}, {SKINK_PL, 6},  /* 40-43 */
    {SKINK_PL, 5}, {SKINK_PL, 4}, {SKINK_PL, 3}, {SKINK_PL, 2},  /* 44-47 */
    {SKINK_PL, 1}, {SKINK_PL, 0}, {SKINK_PB, 3}, {SKINK_PB, 2},  /* 48-51 */
    {SKINK_PB, 1}, {SKINK_PB, 0},                                  /* 52-53 */
    {SKINK_PF, 0}, {SKINK_PF, 1}, {SKINK_PF, 2}, {SKINK_PF, 3},  /* A0-A3  */
    {SKINK_PF, 4}, {SKINK_PF, 5}, {SKINK_PF, 6}, {SKINK_PF, 7},  /* A4-A7  */
    {SKINK_PK, 0}, {SKINK_PK, 1}, {SKINK_PK, 2}, {SKINK_PK, 3},  /* A8-A11 */
    {SKINK_PK, 4}, {SKINK_PK, 5}, {SKINK_PK, 6}, {SKINK_PK, 7},  /* A12-A15*/
};

/* Number of GPIO ports in the selected MCU's tables. */
#define SKINK_NUM_PORTS 11

/* Data-direction registers indexed by port number. */
static volatile uint8_t *const skink_ddr[SKINK_NUM_PORTS] = {
    &DDRA, &DDRB, &DDRC, &DDRD, &DDRE, &DDRF,
    &DDRG, &DDRH, &DDRJ, &DDRK, &DDRL
};
/* Output (PORT) registers indexed by port number. */
static volatile uint8_t *const skink_portreg[SKINK_NUM_PORTS] = {
    &PORTA, &PORTB, &PORTC, &PORTD, &PORTE, &PORTF,
    &PORTG, &PORTH, &PORTJ, &PORTK, &PORTL
};
/* Input (PIN) registers indexed by port number. */
static volatile uint8_t *const skink_pinreg[SKINK_NUM_PORTS] = {
    &PINA, &PINB, &PINC, &PIND, &PINE, &PINF,
    &PING, &PINH, &PINJ, &PINK, &PINL
};

#else /* default: ATmega328p (Uno/Nano) */

/* ATmega328p ports used by Arduino pins: B C D -> indices 0..2 */
enum {
    SKINK_PB, SKINK_PC, SKINK_PD
};

/* Arduino Uno/Nano logical pin map: D0..D13 then A0..A5 (14..19) */
static const SkinkAvrPin skink_pin_table[] = {
    {SKINK_PD, 0}, {SKINK_PD, 1}, {SKINK_PD, 2}, {SKINK_PD, 3},  /* D0-D3  */
    {SKINK_PD, 4}, {SKINK_PD, 5}, {SKINK_PD, 6}, {SKINK_PD, 7},  /* D4-D7  */
    {SKINK_PB, 0}, {SKINK_PB, 1}, {SKINK_PB, 2}, {SKINK_PB, 3},  /* D8-D11 */
    {SKINK_PB, 4}, {SKINK_PB, 5},                                  /* D12-13 */
    {SKINK_PC, 0}, {SKINK_PC, 1}, {SKINK_PC, 2}, {SKINK_PC, 3},  /* A0-A3  */
    {SKINK_PC, 4}, {SKINK_PC, 5},                                  /* A4-A5  */
};

/* Number of GPIO ports in the selected MCU's tables. */
#define SKINK_NUM_PORTS 3

/* Data-direction registers indexed by port number. */
static volatile uint8_t *const skink_ddr[SKINK_NUM_PORTS] = {
    &DDRB, &DDRC, &DDRD
};
/* Output (PORT) registers indexed by port number. */
static volatile uint8_t *const skink_portreg[SKINK_NUM_PORTS] = {
    &PORTB, &PORTC, &PORTD
};
/* Input (PIN) registers indexed by port number. */
static volatile uint8_t *const skink_pinreg[SKINK_NUM_PORTS] = {
    &PINB, &PINC, &PIND
};

#endif /* MCU selection */

/* Count of logical pins in the selected MCU's pin table. */
#define SKINK_NUM_PINS ((int32_t)(sizeof(skink_pin_table) / sizeof(skink_pin_table[0])))

/* True when `pin` indexes a real entry in the logical pin table. */
static int32_t skink_pin_valid(int32_t pin) {
    return pin >= 0 && pin < SKINK_NUM_PINS;
}

/* Configure a logical pin's direction/pull-up mode; panics on an
 * out-of-range pin. mode: 0=input, 1=output, 2=input with pull-up. */
void skink_pin_mode(int32_t pin, int32_t mode) {
    if (!skink_pin_valid(pin)) {
        skink_panic_cstr("skink: invalid GPIO pin");
    }
    SkinkAvrPin p = skink_pin_table[pin];
    uint8_t mask = (uint8_t)(1u << p.bit);
    volatile uint8_t *ddr = skink_ddr[p.port];
    volatile uint8_t *out = skink_portreg[p.port];

    if (mode == SKINK_PIN_MODE_OUTPUT) {
        *ddr |= mask;
    } else if (mode == SKINK_PIN_MODE_INPUT_PULLUP) {
        *ddr &= (uint8_t)~mask;
        *out |= mask;
    } else {
        /* plain input, high impedance */
        *ddr &= (uint8_t)~mask;
        *out &= (uint8_t)~mask;
    }
}

/* Drive a logical pin high (nonzero v) or low; panics on an
 * out-of-range pin. */
void skink_pin_write(int32_t pin, int32_t v) {
    if (!skink_pin_valid(pin)) {
        skink_panic_cstr("skink: invalid GPIO pin");
    }
    SkinkAvrPin p = skink_pin_table[pin];
    uint8_t mask = (uint8_t)(1u << p.bit);
    volatile uint8_t *out = skink_portreg[p.port];
    if (v != 0) {
        *out |= mask;
    } else {
        *out &= (uint8_t)~mask;
    }
}

/* Read a logical pin's level: 1 when high, 0 when low; panics on an
 * out-of-range pin. */
int32_t skink_pin_read(int32_t pin) {
    if (!skink_pin_valid(pin)) {
        skink_panic_cstr("skink: invalid GPIO pin");
    }
    SkinkAvrPin p = skink_pin_table[pin];
    uint8_t mask = (uint8_t)(1u << p.bit);
    return (*skink_pinreg[p.port] & mask) != 0u ? 1 : 0;
}

#endif /* __AVR__ */
