/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/avr_time.c
 * Purpose: AVR timing services for the baby-skink runtime: implements
 *          skink_millis / skink_micros / skink_delay_ms / skink_delay_us
 *          for ATmega328p/2560 using timer0 in the same overall
 *          arrangement as the Arduino core (fast PWM mode, prescaler
 *          64, overflow interrupt — the fast PWM period is identical
 *          to normal mode while allowing OC0A/OC0B PWM output), but implemented directly against registers with
 *          exact integer math.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * At F_CPU = 16 MHz one timer0 count is exactly 4 us and the overflow
 * period is exactly 1024 us; at 8 MHz they are 8 us / 2048 us. Other
 * clock speeds fail at compile time rather than running with wrong
 * timing — mis-scaled delays are incorrect behavior.
 *
 * skink_avr_timer0_init() is called by the board files during
 * skink_board_init(); delays work even before init because they are
 * pure busy-wait, but millis/micros require the timer to be running
 * and interrupts enabled.
 */
#ifdef __AVR__

#include "../../include/skink_rt.h"

#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/delay_basic.h>

/* microseconds per timer0 count, exact for the supported clocks */
#if F_CPU == 16000000UL
#define SKINK_US_PER_TICK 4u
#elif F_CPU == 8000000UL
#define SKINK_US_PER_TICK 8u
#else
#error "avr_time.c: unsupported F_CPU (add exact prescaler math for it)"
#endif

/* Microseconds per full timer0 overflow period (256 counts). */
#define SKINK_US_PER_OVERFLOW (256u * SKINK_US_PER_TICK)

/* overflow count since boot; ~49 days at 16 MHz before wrap (uint32).
 * The low byte of the hardware counter contributes sub-overflow
 * resolution in skink_micros(). */
static volatile uint32_t skink_timer0_overflows = 0u;

/* Timer0 overflow interrupt: advances the software overflow counter. */
ISR(TIMER0_OVF_vect) {
    skink_timer0_overflows++;
}

/* Start timer0 with prescaler 64 and enable its overflow interrupt.
 * Called once from skink_board_init(). Not part of the skink ABI. */
void skink_avr_timer0_init(void) {
    /* fast PWM mode (WGM01:0 = 1,1), prescaler 64 (CS01:0 = 1,1).
     * Fast PWM counts 0..255 exactly like normal mode, so the overflow
     * period and interrupt timing are unchanged — but the mode lets the
     * OC0A/OC0B compare outputs generate PWM (analogWrite on the pins
     * wired to them) without disturbing the time base, matching the
     * Arduino core's arrangement. */
    TCCR0A = (uint8_t)((1u << WGM01) | (1u << WGM00));
    TCCR0B = (uint8_t)((1u << CS01) | (1u << CS00));
    TIMSK0 = (uint8_t)(1u << TOIE0);
}

/* Microseconds since timer0 start, combining the overflow counter with
 * the hardware counter's low byte for sub-overflow resolution. */
int64_t skink_micros(void) {
    /* read overflow count and hardware counter atomically; if an
     * overflow interrupt is pending (TOV0 set) and the counter read
     * small, account for the not-yet-incremented overflow */
    uint8_t sreg = SREG;
    cli();
    uint32_t ovf = skink_timer0_overflows;
    uint8_t cnt = TCNT0;
    if ((TIFR0 & (1u << TOV0)) != 0u && cnt < 255u) {
        ovf++;
    }
    SREG = sreg;
    uint64_t us = (uint64_t)ovf * SKINK_US_PER_OVERFLOW
                + (uint64_t)cnt * SKINK_US_PER_TICK;
    return (int64_t)us;
}

/* Milliseconds since timer0 start. */
int64_t skink_millis(void) {
    return skink_micros() / 1000;
}

/* Busy-wait at least `us` microseconds using cycle-exact delay loops. */
void skink_delay_us(uint32_t us) {
    /* _delay_loop_2 consumes exactly 4 cycles per count. Chunked so the
     * uint16 count never overflows; per-chunk overhead adds a few
     * percent to long delays, which is acceptable for a busy-wait. */
#if F_CPU == 16000000UL
#define SKINK_LOOP2_PER_US 4u      /* 16 MHz / 4 cycles = 4 counts/us */
#elif F_CPU == 8000000UL
#define SKINK_LOOP2_PER_US 2u
#endif
    while (us > 0u) {
        uint32_t chunk = us > 8000u ? 8000u : us;
        uint16_t counts = (uint16_t)(chunk * SKINK_LOOP2_PER_US);
        if (counts == 0u) {
            counts = 1u;
        }
        _delay_loop_2(counts);
        us -= chunk;
    }
}

/* Busy-wait at least `ms` milliseconds. */
void skink_delay_ms(uint32_t ms) {
    while (ms-- > 0u) {
        skink_delay_us(1000u);
    }
}

#endif /* __AVR__ */
