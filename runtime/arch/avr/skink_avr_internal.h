/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/skink_avr_internal.h
 * Purpose: Internal (non-ABI) helpers shared between the AVR arch
 *          implementation and the board files. Board files need to
 *          start the timing base during skink_board_init(), but
 *          skink_avr_timer0_init is not part of the public skink ABI
 *          and must never be called from generated code.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 */
#ifndef SKINK_AVR_INTERNAL_H
#define SKINK_AVR_INTERNAL_H

#ifdef __AVR__

/* start timer0 (prescaler 64) and enable its overflow interrupt;
 * required before skink_millis/skink_micros return meaningful values */
void skink_avr_timer0_init(void);

#endif /* __AVR__ */
#endif /* SKINK_AVR_INTERNAL_H */
