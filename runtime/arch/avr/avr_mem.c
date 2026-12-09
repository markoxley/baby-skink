/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/avr_mem.c
 * Purpose: AVR platform memory + halt hooks for the baby-skink runtime:
 *          implements skink_platform_alloc / skink_platform_free /
 *          skink_platform_halt. Memory comes from the avr-libc heap
 *          (malloc), which is a correct boundary-checked allocator
 *          growing up from __heap_start toward the stack; the RC layer
 *          in runtime/core adds its header on top. On a 2 KB RAM part,
 *          allocation failure is fatal — the core turns NULL into a
 *          panic.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * skink_platform_halt prints nothing itself (the core already printed
 * the panic message over UART); it disables interrupts and parks the
 * CPU in an infinite loop with the watchdog off, so a panicked board
 * sits still instead of executing random code.
 */
#ifdef __AVR__

#include "../../include/skink_rt.h"

#include <stdlib.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>

/* Raw allocation hook backed by the avr-libc heap malloc. */
void *skink_platform_alloc(size_t n) {
    return malloc(n);
}

/* Raw free hook backed by the avr-libc heap free. */
void skink_platform_free(void *p) {
    free(p);
}

/* Halt hook: disable interrupts and the watchdog, then park the CPU
 * forever; a hardware reset or power cycle is the way out. */
void skink_platform_halt(void) {
    cli();
    wdt_disable();
    for (;;) {
        /* parked. A hardware reset or power cycle is the way out. */
    }
}

#endif /* __AVR__ */
