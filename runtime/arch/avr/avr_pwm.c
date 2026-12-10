/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/avr_pwm.c
 * Purpose: AVR PWM output driver for the baby-skink runtime: implements
 *          the skink_pwm_* ABI with Arduino-compatible analogWrite
 *          semantics — duty 0..255, where 0 and 255 disconnect the
 *          output compare and drive the pin constantly LOW or HIGH, so
 *          duty is a true linear scale rather than 1/256-stepped.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Timer arrangement matches the Arduino core so ported knowledge and
 * hardware expectations carry over:
 *   - timer0 runs in fast PWM mode (shared with the millis time base;
 *     the overflow period is identical in normal and fast PWM modes, so
 *     timing is undisturbed) — 976 Hz at 16 MHz;
 *   - all other timers use 8-bit phase-correct PWM, prescaler 64 —
 *     490 Hz at 16 MHz.
 * Timers other than timer0 are configured lazily on first use of one of
 * their channels, so firmware that never uses PWM pays nothing.
 *
 * Pin tables are per-MCU, mapping logical Arduino pin numbers to
 * (timer, channel) pairs. Pins not in the table are ignored rather than
 * corrupting unrelated timer registers; the compiler validates literal
 * pins against board metadata, so this fallback only covers computed
 * out-of-range values.
 */
#ifdef __AVR__

#include "../../include/skink_rt.h"

#include <avr/io.h>

/* logical output mode matching the GPIO driver */
#define SKINK_PIN_MODE_OUTPUT 1

/* (timer, channel) pair for one PWM-capable logical pin. channel is
 * 0=A, 1=B, 2=C and indexes the COM bit pairs within TCCRnA. */
typedef struct {
    uint8_t pin;
    uint8_t timer;
    uint8_t channel;
} SkinkPwmPin;

#if defined(__AVR_ATmega2560__)

/* Arduino Mega 2560 PWM pins: 2-13 plus 44-46 (15 channels total). */
static const SkinkPwmPin skink_pwm_table[] = {
    { 2u, 3u, 1u},  /* OC3B */
    { 3u, 3u, 2u},  /* OC3C */
    { 4u, 0u, 1u},  /* OC0B */
    { 5u, 3u, 0u},  /* OC3A */
    { 6u, 4u, 0u},  /* OC4A */
    { 7u, 4u, 1u},  /* OC4B */
    { 8u, 4u, 2u},  /* OC4C */
    { 9u, 2u, 1u},  /* OC2B */
    {10u, 2u, 0u},  /* OC2A */
    {11u, 1u, 0u},  /* OC1A */
    {12u, 1u, 1u},  /* OC1B */
    {13u, 0u, 0u},  /* OC0A */
    {44u, 5u, 2u},  /* OC5C */
    {45u, 5u, 1u},  /* OC5B */
    {46u, 5u, 0u},  /* OC5A */
};

#define SKINK_PWM_NUM_TIMERS 6

#else /* default: ATmega328p (Uno/Nano) */

/* Arduino Uno/Nano PWM pins: 3, 5, 6, 9, 10, 11. */
static const SkinkPwmPin skink_pwm_table[] = {
    { 3u, 2u, 1u},  /* OC2B */
    { 5u, 0u, 1u},  /* OC0B */
    { 6u, 0u, 0u},  /* OC0A */
    { 9u, 1u, 0u},  /* OC1A */
    {10u, 1u, 1u},  /* OC1B */
    {11u, 2u, 0u},  /* OC2A */
};

#define SKINK_PWM_NUM_TIMERS 3

#endif

#define SKINK_PWM_TABLE_LEN (sizeof(skink_pwm_table) / sizeof(skink_pwm_table[0]))

/* bitmask of timers already configured for PWM (other than timer0,
 * which the time base owns) */
static uint8_t skink_pwm_timers_ready = 0u;

/* TCCRnA registers by timer index — uniform across both MCUs because
 * the COM bit layout is identical on every timer. */
static volatile uint8_t *const skink_tccra[SKINK_PWM_NUM_TIMERS] = {
    &TCCR0A, &TCCR1A, &TCCR2A,
#if SKINK_PWM_NUM_TIMERS > 3
    &TCCR3A, &TCCR4A, &TCCR5A,
#endif
};

/* skink_pwm_timer_init configures a non-zero timer for 8-bit
 * phase-correct PWM with prescaler 64 (490 Hz at 16 MHz). Timer0 is
 * never configured here: the runtime time base owns it and already runs
 * it in fast PWM mode with the same prescaler. */
static void skink_pwm_timer_init(uint8_t timer) {
    if (timer == 0u) {
        return;
    }
    if ((skink_pwm_timers_ready & (uint8_t)(1u << timer)) != 0u) {
        return;
    }
    skink_pwm_timers_ready |= (uint8_t)(1u << timer);
    switch (timer) {
#if defined(__AVR_ATmega2560__)
        case 1u:
            TCCR1A = (uint8_t)(1u << WGM10);
            TCCR1B = (uint8_t)((1u << CS11) | (1u << CS10));
            break;
        case 2u:
            TCCR2A = (uint8_t)(1u << WGM20);
            TCCR2B = (uint8_t)((1u << CS22));
            break;
        case 3u:
            TCCR3A = (uint8_t)(1u << WGM30);
            TCCR3B = (uint8_t)((1u << CS31) | (1u << CS30));
            break;
        case 4u:
            TCCR4A = (uint8_t)(1u << WGM40);
            TCCR4B = (uint8_t)((1u << CS41) | (1u << CS40));
            break;
        case 5u:
            TCCR5A = (uint8_t)(1u << WGM50);
            TCCR5B = (uint8_t)((1u << CS51) | (1u << CS50));
            break;
#else
        case 1u:
            TCCR1A = (uint8_t)(1u << WGM10);
            TCCR1B = (uint8_t)((1u << CS11) | (1u << CS10));
            break;
        case 2u:
            TCCR2A = (uint8_t)(1u << WGM20);
            TCCR2B = (uint8_t)((1u << CS22));
            break;
#endif
        default:
            break;
    }
}

/* skink_pwm_set_duty writes the duty byte to the output-compare register
 * for (timer, channel). 16-bit timer registers are written through their
 * avr-libc 16-bit names so the access ordering is correct. */
static void skink_pwm_set_duty(uint8_t timer, uint8_t channel, uint8_t duty) {
    switch ((uint8_t)((timer << 2) | channel)) {
        case 0x0u: OCR0A = duty; break;
        case 0x1u: OCR0B = duty; break;
        case 0x4u: OCR1A = duty; break;
        case 0x5u: OCR1B = duty; break;
        case 0x8u: OCR2A = duty; break;
        case 0x9u: OCR2B = duty; break;
#if defined(__AVR_ATmega2560__)
        case 0xcu:  OCR3A = duty; break;
        case 0xdu:  OCR3B = duty; break;
        case 0xeu:  OCR3C = duty; break;
        case 0x10u: OCR4A = duty; break;
        case 0x11u: OCR4B = duty; break;
        case 0x12u: OCR4C = duty; break;
        case 0x14u: OCR5A = duty; break;
        case 0x15u: OCR5B = duty; break;
        case 0x16u: OCR5C = duty; break;
#endif
        default: break;
    }
}

/* skink_pwm_connect connects (non-inverting compare output) or
 * disconnects (normal GPIO operation) the compare channel. The COM
 * pairs live at bits 7:6 (A), 5:4 (B) and 3:2 (C) of every TCCRnA. */
static void skink_pwm_connect(uint8_t timer, uint8_t channel, int connect) {
    volatile uint8_t *tccra = skink_tccra[timer];
    uint8_t shift = (uint8_t)(6u - channel * 2u);
    uint8_t mask = (uint8_t)(0x3u << shift);
    if (connect) {
        /* COMx1:0 = 10 — clear/set on compare match, non-inverting */
        *tccra = (uint8_t)((*tccra & ~mask) | (uint8_t)(0x2u << shift));
    } else {
        *tccra = (uint8_t)(*tccra & ~mask);
    }
}

/* skink_pwm_lookup finds the (timer, channel) for a logical pin,
 * returning the table length (an invalid index) when the pin is not
 * PWM-capable. */
static uint8_t skink_pwm_lookup(int32_t pin) {
    uint8_t i;
    for (i = 0u; i < SKINK_PWM_TABLE_LEN; i++) {
        if ((int32_t)skink_pwm_table[i].pin == pin) {
            return i;
        }
    }
    return (uint8_t)SKINK_PWM_TABLE_LEN;
}

/* skink_pwm_write sets a PWM-capable pin to the given duty (0..255).
 * Duty is clamped rather than wrapped — a passed 300 meaning 44 would
 * be silent nonsense. Non-PWM pins are ignored; literal pins are
 * validated at compile time, so this can only occur for computed pins. */
void skink_pwm_write(int32_t pin, int32_t duty) {
    uint8_t idx = skink_pwm_lookup(pin);
    uint8_t timer;
    uint8_t channel;
    if (idx >= (uint8_t)SKINK_PWM_TABLE_LEN) {
        return;
    }
    timer = skink_pwm_table[idx].timer;
    channel = skink_pwm_table[idx].channel;
    skink_pin_mode(pin, SKINK_PIN_MODE_OUTPUT);
    if (duty < 0) {
        duty = 0;
    }
    if (duty > 255) {
        duty = 255;
    }
    if (duty == 0) {
        skink_pwm_connect(timer, channel, 0);
        skink_pin_write(pin, 0);
        return;
    }
    if (duty == 255) {
        skink_pwm_connect(timer, channel, 0);
        skink_pin_write(pin, 1);
        return;
    }
    skink_pwm_timer_init(timer);
    skink_pwm_set_duty(timer, channel, (uint8_t)duty);
    skink_pwm_connect(timer, channel, 1);
}

/* skink_pwm_stop disconnects the PWM output compare and leaves the pin
 * as a normal output driven LOW. */
void skink_pwm_stop(int32_t pin) {
    uint8_t idx = skink_pwm_lookup(pin);
    if (idx >= (uint8_t)SKINK_PWM_TABLE_LEN) {
        return;
    }
    skink_pwm_connect(skink_pwm_table[idx].timer, skink_pwm_table[idx].channel, 0);
    skink_pin_write(pin, 0);
}

#endif /* __AVR__ */
