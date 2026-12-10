/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/avr_adc.c
 * Purpose: AVR ADC driver for the baby-skink runtime: implements the
 *          skink_adc_* ABI using direct register access for both
 *          ATmega328p (8 mux channels, 6 exposed on Uno) and
 *          ATmega2560 (16 channels). The reference is AVcc with the
 *          external capacitor on AREF, matching Arduino wiring.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * The ADC is initialized lazily on first use rather than in board
 * startup: an enabled ADC consumes measurable power, and most firmware
 * never samples. Initialization is two register writes, so the lazy
 * cost is a single static flag check per call.
 */
#ifdef __AVR__

#include "../../include/skink_rt.h"

#include <avr/io.h>

/* nonzero once the ADC has been enabled and prescaled */
static uint8_t skink_adc_ready = 0u;

/* skink_adc_init enables the ADC with a /128 prescaler, giving a 125 kHz
 * ADC clock at 16 MHz (62.5 kHz at 8 MHz) — inside the 50-200 kHz range
 * required for full 10-bit accuracy. The reference is AVcc (REFS0), the
 * only correct choice for Arduino-family boards whose AREF pin carries
 * the decoupling capacitor. */
void skink_adc_init(void) {
    ADMUX = (uint8_t)(1u << REFS0);
    ADCSRA = (uint8_t)((1u << ADEN) | (1u << ADPS2) | (1u << ADPS1) | (1u << ADPS0));
#if defined(ADCSRB)
    ADCSRB = 0u;
#endif
    skink_adc_ready = 1u;
}

/* skink_adc_read performs one blocking single-ended conversion on the
 * given mux channel and returns the 10-bit result (0..1023). Channels
 * outside the MCU's range return 0 rather than selecting undefined mux
 * combinations; the compiler validates literal channels against board
 * metadata, so this fallback is only for computed out-of-range values.
 *
 * The first conversion after enabling the ADC takes 25 ADC clocks
 * instead of 13 (the analog front-end must settle); the result is still
 * valid, just slower. */
int32_t skink_adc_read(int32_t channel) {
    if (skink_adc_ready == 0u) {
        skink_adc_init();
    }
    if (channel < 0 || channel > 15) {
        return 0;
    }
#if defined(__AVR_ATmega2560__)
    /* channels 8..15 use MUX5 in ADCSRB; channels 0..7 use MUX3:0 only */
    if (channel >= 8) {
        ADCSRB = (uint8_t)(1u << MUX5);
    } else {
        ADCSRB = 0u;
    }
#else
    /* ATmega328p has no MUX5; channels 8+ do not exist on-chip */
    if (channel > 7) {
        return 0;
    }
#endif
    ADMUX = (uint8_t)((1u << REFS0) | ((uint8_t)channel & 0x0fu));
    ADCSRA |= (uint8_t)(1u << ADSC);
    while ((ADCSRA & (1u << ADSC)) != 0u) {
        /* poll conversion-complete; ~13-25 ADC clocks, microseconds at
         * the /128 prescaler, so a busy wait is the right design */
    }
    return (int32_t)ADC;
}

#endif /* __AVR__ */
