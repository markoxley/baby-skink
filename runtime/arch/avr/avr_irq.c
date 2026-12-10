/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/avr_irq.c
 * Purpose: AVR external-interrupt capture driver for the baby-skink
 *          runtime: implements the skink_irq_* ABI — edge counting with
 *          microsecond timestamps plus full 4x quadrature decoding —
 *          using the INTn external interrupt lines of the ATmega328p
 *          (INT0/INT1 on pins 2/3) and ATmega2560 (INT4/INT5 on pins
 *          2/3, INT0-INT3 on pins 21/20/19/18).
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Design contract — NO user code runs in interrupt context. The ISRs
 * only record what happened (edge count, microsecond timestamp of the
 * last edge, decoded quadrature steps) and the application polls those
 * records. This is deliberate: it removes the entire class of
 * reentrancy bugs that callbacks into the reference-counted runtime
 * would create, and it covers the dominant MCU use cases — bump
 * sensors, buttons, encoders, pulse measurement — with zero loss of
 * events, because the hardware latches edges faster than any polling
 * loop can consume them. ISRs are a few dozen cycles each.
 *
 * Concurrency notes: all multi-byte state shared with the ISRs is
 * volatile and is read under a save-SREG/cli/restore critical section —
 * on AVR a plain cli/sei pair would incorrectly enable interrupts when
 * the caller itself runs with interrupts disabled. skink_micros() is
 * ISR-safe for the same reason (it preserves SREG) and never allocates.
 */
#ifdef __AVR__

#include "../../include/skink_rt.h"
#include "skink_avr_internal.h"

#include <avr/io.h>
#include <avr/interrupt.h>

/* logical pin modes shared with the GPIO driver */
#define SKINK_PIN_MODE_INPUT_PULLUP 2

/* quadrature decode table indexed by (oldAB << 2) | newAB, where the
 * state is (A << 1) | B. Entries are the signed step for that
 * transition: A-leads-B sequences decode negative one way and positive
 * the other; invalid two-bit jumps (noise/overspeed) contribute zero.
 * The sign convention is arbitrary but consistent — reversing direction
 * in an application is a matter of swapping the two pins or negating. */
static const int8_t skink_quad_table[16] = {
    0, -1, 1, 0,
    1, 0, 0, -1,
    -1, 0, 0, 1,
    0, 1, -1, 0
};

/* per-interrupt-line capture state. count/last_us are written only by
 * the ISR and read only inside critical sections. quadA/quadB are the
 * logical pins of the encoder pair when in quadrature mode, allowing
 * the shared decode to sample both channels. */
typedef struct {
    volatile uint32_t count;
    volatile uint64_t last_us;
    volatile int32_t position;
    volatile uint8_t state;     /* last quadrature AB state           */
    uint8_t mode;               /* 0 = detached, else EICRA encoding  */
    uint8_t pin;                /* logical Arduino pin, 0xff if none  */
    int8_t quad_peer;           /* logical pin of quadrature peer, -1 */
} SkinkIrqLine;

#if defined(__AVR_ATmega2560__)

#define SKINK_IRQ_NUM_LINES 8

/* ATmega2560 INTn -> Arduino Mega logical pin mapping. INT6/INT7 exist
 * on the chip (PE6/PE7) but are not broken out to header pins on the
 * Arduino Mega, so they carry no logical pin and reject attachment. */
static SkinkIrqLine skink_irq_lines[SKINK_IRQ_NUM_LINES] = {
    {0, 0, 0, 0, 0, 21, -1},  /* INT0 = pin 21 (SDA) */
    {0, 0, 0, 0, 0, 20, -1},  /* INT1 = pin 20 (SCL) */
    {0, 0, 0, 0, 0, 19, -1},  /* INT2 = pin 19 (RX1) */
    {0, 0, 0, 0, 0, 18, -1},  /* INT3 = pin 18 (TX1) */
    {0, 0, 0, 0, 0, 2,  -1},  /* INT4 = pin 2        */
    {0, 0, 0, 0, 0, 3,  -1},  /* INT5 = pin 3        */
    {0, 0, 0, 0, 0, 0xff, -1},/* INT6 = not exposed  */
    {0, 0, 0, 0, 0, 0xff, -1},/* INT7 = not exposed  */
};

#else /* default: ATmega328p (Uno/Nano) */

#define SKINK_IRQ_NUM_LINES 2

/* ATmega328p INTn -> Arduino Uno/Nano logical pin mapping. */
static SkinkIrqLine skink_irq_lines[SKINK_IRQ_NUM_LINES] = {
    {0, 0, 0, 0, 0, 2, -1},   /* INT0 = pin 2 */
    {0, 0, 0, 0, 0, 3, -1},   /* INT1 = pin 3 */
};

#endif

/* skink_irq_line_for_pin finds the interrupt line index for a logical
 * pin, or -1 when the pin has no external interrupt. Computed pins are
 * validated here at runtime; literal pins are already compile-time
 * validated against board metadata. */
static int8_t skink_irq_line_for_pin(int32_t pin) {
    uint8_t i;
    for (i = 0u; i < SKINK_IRQ_NUM_LINES; i++) {
        if ((int32_t)skink_irq_lines[i].pin == pin) {
            return (int8_t)i;
        }
    }
    return -1;
}

/* skink_irq_program writes the sense-control bits and enable mask for a
 * line. EICRA holds INT0-3 (two bits each), EICRB INT4-7 where present.
 * The pending flag is cleared before enabling so edges that bounced in
 * while detached do not deliver a spurious first count. */
static void skink_irq_program(uint8_t line, uint8_t mode) {
#if defined(EICRB)
    if (line >= 4u) {
        uint8_t shift = (uint8_t)((line - 4u) * 2u);
        EICRB = (uint8_t)((EICRB & ~(0x3u << shift)) | ((mode & 0x3u) << shift));
    } else
#endif
    {
        uint8_t shift = (uint8_t)(line * 2u);
        EICRA = (uint8_t)((EICRA & ~(0x3u << shift)) | ((mode & 0x3u) << shift));
    }
    EIFR = (uint8_t)(1u << line);   /* clear pending flag (write 1) */
    if (mode != 0u) {
        EIMSK |= (uint8_t)(1u << line);
    } else {
        EIMSK &= (uint8_t)~(1u << line);
    }
}

/* skink_irq_attach enables edge capture on a pin in the given mode
 * (EICRA encoding: 1=any change, 2=falling, 3=rising). Mode 0 — the
 * level-triggered configuration — is deliberately not offered: a level
 * interrupt refires continuously while the line is held, so "edge
 * counts" and "last edge timestamps" would be meaningless, and the
 * interrupt storm would starve the main program. The pin is configured
 * as an input with its pull-up enabled — the common case for bump
 * sensors and open-collector encoder outputs — and the capture counters
 * reset. Re-attaching reconfigures in place. Returns 0 on success,
 * negative when the pin has no external interrupt or the mode is
 * invalid. */
int32_t skink_irq_attach(int32_t pin, int32_t mode) {
    int8_t line = skink_irq_line_for_pin(pin);
    uint8_t sreg;
    if (line < 0 || mode < 1 || mode > 3) {
        return -1;
    }
    skink_pin_mode(pin, SKINK_PIN_MODE_INPUT_PULLUP);
    sreg = SREG;
    cli();
    skink_irq_lines[line].count = 0u;
    skink_irq_lines[line].last_us = 0u;
    skink_irq_lines[line].position = 0;
    skink_irq_lines[line].quad_peer = -1;
    skink_irq_lines[line].mode = (uint8_t)mode;
    skink_irq_program((uint8_t)line, (uint8_t)mode);
    SREG = sreg;
    return 0;
}

/* skink_irq_attach_quadrature enables full 4x quadrature decoding on a
 * pin pair, both of which must be interrupt-capable and distinct. The
 * decoder counts every edge of both channels through the state table,
 * giving four counts per encoder cycle with correct direction. Returns
 * 0 on success, negative on invalid pins. */
int32_t skink_irq_attach_quadrature(int32_t pin_a, int32_t pin_b) {
    int8_t la = skink_irq_line_for_pin(pin_a);
    int8_t lb = skink_irq_line_for_pin(pin_b);
    uint8_t sreg;
    int32_t a;
    int32_t b;
    if (la < 0 || lb < 0 || pin_a == pin_b) {
        return -1;
    }
    skink_pin_mode(pin_a, SKINK_PIN_MODE_INPUT_PULLUP);
    skink_pin_mode(pin_b, SKINK_PIN_MODE_INPUT_PULLUP);
    /* the decode state encodes the lower-numbered pin as bit 1 and the
     * higher as bit 0, matching the ISR's fixed interpretation — the
     * direction sign is an arbitrary-but-consistent convention that
     * depends on the wiring anyway, as documented */
    if (pin_a < pin_b) {
        a = skink_pin_read(pin_a);
        b = skink_pin_read(pin_b);
    } else {
        a = skink_pin_read(pin_b);
        b = skink_pin_read(pin_a);
    }
    sreg = SREG;
    cli();
    /* the decode state and position live on the lower-numbered pin's
     * line; both lines capture edges in any-change mode and the ISRs
     * resolve the accumulation line at runtime. */
    skink_irq_lines[la].position = 0;
    skink_irq_lines[la].state = (uint8_t)(((a != 0) ? 2u : 0u) | ((b != 0) ? 1u : 0u));
    skink_irq_lines[la].count = 0u;
    skink_irq_lines[la].last_us = 0u;
    skink_irq_lines[la].quad_peer = (int8_t)pin_b;
    skink_irq_lines[la].mode = 1u;
    skink_irq_lines[lb].count = 0u;
    skink_irq_lines[lb].last_us = 0u;
    skink_irq_lines[lb].position = 0;
    skink_irq_lines[lb].state = skink_irq_lines[la].state;
    skink_irq_lines[lb].quad_peer = (int8_t)pin_a;
    skink_irq_lines[lb].mode = 1u;
    skink_irq_program((uint8_t)la, 1u);
    skink_irq_program((uint8_t)lb, 1u);
    SREG = sreg;
    return 0;
}

/* skink_irq_detach disables capture on a pin. */
void skink_irq_detach(int32_t pin) {
    int8_t line = skink_irq_line_for_pin(pin);
    uint8_t sreg;
    if (line < 0) {
        return;
    }
    sreg = SREG;
    cli();
    skink_irq_lines[line].mode = 0u;
    skink_irq_lines[line].quad_peer = -1;
    skink_irq_program((uint8_t)line, 0u);
    SREG = sreg;
}

/* skink_irq_count returns the number of captured edges since attach.
 * Overflow beyond 2^32 edges wraps — at 1 MHz that is over an hour of
 * continuous saturation, far beyond realistic MCU sensor rates. */
int64_t skink_irq_count(int32_t pin) {
    int8_t line = skink_irq_line_for_pin(pin);
    uint8_t sreg;
    uint32_t v;
    if (line < 0) {
        return 0;
    }
    sreg = SREG;
    cli();
    v = skink_irq_lines[line].count;
    SREG = sreg;
    return (int64_t)v;
}

/* skink_irq_last_micros returns the microsecond timestamp of the most
 * recent captured edge, or 0 before the first edge. Applications use it
 * for debounce windows and pulse-rate measurement. */
int64_t skink_irq_last_micros(int32_t pin) {
    int8_t line = skink_irq_line_for_pin(pin);
    uint8_t sreg;
    uint64_t v;
    if (line < 0) {
        return 0;
    }
    sreg = SREG;
    cli();
    v = skink_irq_lines[line].last_us;
    SREG = sreg;
    return (int64_t)v;
}

/* forward declaration: defined beside the ISR body below */
static int8_t skink_irq_acc_line(uint8_t line);

/* skink_irq_position returns the decoded quadrature position of the
 * encoder pair the pin belongs to — either pin of the pair may be
 * passed (0 for non-quadrature pins). The position is signed: direction
 * is encoded by sign, with the sign convention fixed for a given wiring. */
int64_t skink_irq_position(int32_t pin) {
    int8_t line = skink_irq_line_for_pin(pin);
    int8_t acci;
    uint8_t sreg;
    int32_t v;
    if (line < 0) {
        return 0;
    }
    sreg = SREG;
    cli();
    acci = skink_irq_acc_line((uint8_t)line);
    if (acci >= 0) {
        v = skink_irq_lines[acci].position;
    } else {
        v = skink_irq_lines[line].position;
    }
    SREG = sreg;
    return (int64_t)v;
}

/* skink_irq_acc_line returns the index of the line that owns an encoder
 * pair's shared decode state — the line of the lower-numbered pin — or
 * -1 when the pin is not in quadrature mode. Keeping exactly one state
 * and one position counter per encoder is what makes the decode correct:
 * both channel ISRs must read and advance the same AB state. */
static int8_t skink_irq_acc_line(uint8_t line) {
    int32_t peer = (int32_t)skink_irq_lines[line].quad_peer;
    int32_t pin;
    uint8_t i;
    if (peer < 0) {
        return -1;
    }
    pin = (int32_t)skink_irq_lines[line].pin;
    if (peer < pin) {
        pin = peer;
    }
    for (i = 0u; i < SKINK_IRQ_NUM_LINES; i++) {
        if ((int32_t)skink_irq_lines[i].pin == pin) {
            return (int8_t)i;
        }
    }
    return -1;
}

/* skink_irq_handle is the shared ISR body. It always counts the edge and
 * timestamps it. In quadrature mode (quad_peer >= 0) it additionally
 * decodes the transition through the state table, operating on the
 * accumulation line's shared state so both channel ISRs contribute to a
 * single consistent decode. skink_pin_read is a pure table lookup plus
 * one port read — ISR-safe, no allocation. */
static inline void skink_irq_handle(uint8_t line) {
    SkinkIrqLine *st = &skink_irq_lines[line];
    st->count++;
    st->last_us = (uint64_t)skink_micros();
    if (st->quad_peer >= 0) {
        int8_t acci = skink_irq_acc_line(line);
        if (acci >= 0) {
            SkinkIrqLine *acc = &skink_irq_lines[acci];
            int32_t peer = (int32_t)st->quad_peer;
            int32_t a;
            int32_t b;
            uint8_t now;
            uint8_t idx;
            if ((int32_t)acc->pin == (int32_t)st->pin) {
                a = skink_pin_read((int32_t)st->pin);
                b = skink_pin_read(peer);
            } else {
                a = skink_pin_read(peer);
                b = skink_pin_read((int32_t)st->pin);
            }
            now = (uint8_t)(((a != 0) ? 2u : 0u) | ((b != 0) ? 1u : 0u));
            idx = (uint8_t)((acc->state << 2) | now);
            acc->state = now;
            acc->position += (int32_t)skink_quad_table[idx];
        }
    }
}

#if defined(__AVR_ATmega2560__)
ISR(INT0_vect) { skink_irq_handle(0u); }
ISR(INT1_vect) { skink_irq_handle(1u); }
ISR(INT2_vect) { skink_irq_handle(2u); }
ISR(INT3_vect) { skink_irq_handle(3u); }
ISR(INT4_vect) { skink_irq_handle(4u); }
ISR(INT5_vect) { skink_irq_handle(5u); }
ISR(INT6_vect) { skink_irq_handle(6u); }
ISR(INT7_vect) { skink_irq_handle(7u); }
#else
ISR(INT0_vect) { skink_irq_handle(0u); }
ISR(INT1_vect) { skink_irq_handle(1u); }
#endif

#endif /* __AVR__ */
