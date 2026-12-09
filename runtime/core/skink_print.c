/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/core/skink_print.c
 * Purpose: Portable printing implementation for the baby-skink runtime:
 *          implements skink_print_str / skink_print_i32 / skink_print_nl
 *          on top of the single-byte platform hook skink_out_byte(). The
 *          host arch routes that hook to stdio; the AVR arch routes it
 *          to UART0. This keeps all flash-string awareness in exactly
 *          one place (the peek loop below) with zero duplication across
 *          targets.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 */
#include "../include/skink_rt.h"

/* Print a string byte-wise through the output hook (flash-aware). */
void skink_print_str(SkinkStr s) {
    int32_t n = skink_str_len_safe(s);
    for (int32_t i = 0; i < n; i++) {
        skink_out_byte((uint8_t)skink_str_peek(s, i));
    }
}

/* Print a signed 32-bit integer in decimal. */
void skink_print_i32(int32_t v) {
    /* itoa allocates a small RAM string; print byte-wise, no stdio. */
    SkinkStr s = skink_itoa(v);
    skink_print_str(s);
    skink_rc_free((void *)s.p);
}

/* Print the decimal digits of an unsigned 64-bit magnitude with no
 * allocation and no leading zeros. */
static void skink_print_u64_digits(uint64_t v) {
    char tmp[20];
    int pos = (int)sizeof(tmp);
    if (v == 0u) {
        skink_out_byte((uint8_t)'0');
        return;
    }
    while (v != 0u) {
        tmp[--pos] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    while (pos < (int)sizeof(tmp)) {
        skink_out_byte((uint8_t)tmp[pos++]);
    }
}

/* Print a signed 64-bit integer in decimal. */
void skink_print_i64(int64_t v) {
    if (v < 0) {
        uint64_t mag = (uint64_t)(-(v + 1)) + 1u;
        skink_out_byte((uint8_t)'-');
        skink_print_u64_digits(mag);
    } else {
        skink_print_u64_digits((uint64_t)v);
    }
}

/* Print an unsigned 32-bit integer in decimal. */
void skink_print_u32(uint32_t v) {
    skink_print_u64_digits((uint64_t)v);
}

/* Print an unsigned 64-bit integer in decimal. */
void skink_print_u64(uint64_t v) {
    skink_print_u64_digits(v);
}

/* Print a boolean as "true" or "false". */
void skink_print_bool(int32_t v) {
    if (v != 0) {
        skink_print_str(skink_str_lit("true", 4));
    } else {
        skink_print_str(skink_str_lit("false", 5));
    }
}

/* Print a single newline byte. */
void skink_print_nl(void) {
    skink_out_byte((uint8_t)'\n');
}
