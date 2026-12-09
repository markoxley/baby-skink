/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/core/skink_panic.c
 * Purpose: Portable panic reporting for the baby-skink runtime: prints
 *          "panic: <msg>" through the byte-oriented platform output hook
 *          (so panic messages are visible even on a bare UART with no
 *          stdio), then delegates the actual halt/abort to the platform
 *          via skink_platform_halt(). Panic never returns.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Keeping this in the portable core means every target reports panics
 * in the same format with zero duplicated logic.
 */
#include "../include/skink_rt.h"

/* Emit a NUL-terminated C string byte-wise through the output hook. */
static void skink_panic_print_cstr(const char *p) {
    while (*p != '\0') {
        skink_out_byte((uint8_t)*p);
        p++;
    }
}

/* Report "panic: <msg>" for a Skink string, then halt the platform. */
void skink_panic(SkinkStr msg) {
    static const char prefix[] = "panic: ";
    skink_panic_print_cstr(prefix);
    int32_t n = skink_str_len_safe(msg);
    for (int32_t i = 0; i < n; i++) {
        skink_out_byte((uint8_t)skink_str_peek(msg, i));
    }
    skink_out_byte((uint8_t)'\n');
    skink_platform_halt();
}

/* Report "panic: <msg>" for a C string, then halt the platform. */
void skink_panic_cstr(const char *msg) {
    static const char prefix[] = "panic: ";
    skink_panic_print_cstr(prefix);
    skink_panic_print_cstr(msg);
    skink_out_byte((uint8_t)'\n');
    skink_platform_halt();
}
