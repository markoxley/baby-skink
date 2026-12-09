/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/core/skink_str.c
 * Purpose: Portable, platform-independent string implementation for the
 *          baby-skink runtime: length-carrying string operations shared
 *          by every target. All flash/RAM abstraction goes through
 *          skink_str_peek() (see skink_rt.h), so this file never needs
 *          to know whether a payload is in PROGMEM. Dynamic results
 *          (concat, itoa, sub-copy) are allocated via skink_rc_alloc() —
 *          never raw malloc — so embedded targets without a heap can
 *          substitute their own allocator.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Defensive notes: negative indices are clamped to 0; out-of-range
 * substring requests are clamped rather than panicking here (the
 * compiler's bounds-check pass is responsible for trapping semantics).
 */
#include "../include/skink_rt.h"

/* Wrap a RAM-resident literal as a borrowed SkinkStr. */
SkinkStr skink_str_lit(const char *p, int32_t n) {
    SkinkStr s;
    s.p = p;
    s.n = n < 0 ? 0 : n;
    s.own = 0u;
    return s;
}

/* Wrap a flash-resident (PROGMEM) literal as a borrowed SkinkStr;
 * the negative length tag marks flash storage. */
SkinkStr skink_str_lit_pgm(const char *p, int32_t n) {
    SkinkStr s;
    s.p = p;
    /* negative length marks flash storage; zero stays zero */
    s.n = n > 0 ? -n : n;
    s.own = 0u;
    return s;
}

/* Logical byte length of a string regardless of storage. */
int32_t skink_str_len(SkinkStr s) {
    return skink_str_len_safe(s);
}

/* Concatenate two strings into a freshly allocated owned copy;
 * empty results are the shared borrowed empty string. */
SkinkStr skink_str_concat(SkinkStr a, SkinkStr b) {
    int32_t na = skink_str_len_safe(a);
    int32_t nb = skink_str_len_safe(b);
    SkinkStr r;
    if (na > INT32_MAX - nb) {
        skink_panic_cstr("skink: string concatenation length overflow");
    }
    if (na + nb <= 0) {
        r.p = "";
        r.n = 0;
        r.own = 0u;
        return r;
    }
    /* skink_rc_alloc never returns NULL: allocation failure is fatal. */
    char *buf = (char *)skink_rc_alloc((size_t)(na + nb));
    for (int32_t i = 0; i < na; i++) {
        buf[i] = (char)skink_str_peek(a, i);
    }
    for (int32_t i = 0; i < nb; i++) {
        buf[na + i] = (char)skink_str_peek(b, i);
    }
    r.p = buf;
    r.n = na + nb;
    r.own = 1u;
    return r;
}

/* Shared itoa worker: writes digits into buf (caller-sized) and returns
 * a RAM-backed SkinkStr copy. buf must hold at least `width` bytes. */
static SkinkStr skink_itoa_impl(int64_t v, int32_t width) {
    char tmp[24]; /* enough for -9223372036854775808 plus NUL-free pad */
    int32_t pos = (int32_t)sizeof(tmp);
    uint64_t mag;
    int neg = 0;

    if (v < 0) {
        neg = 1;
        /* careful: -INT64_MIN is UB, so widen through unsigned */
        mag = (uint64_t)(-(v + 1)) + 1u;
    } else {
        mag = (uint64_t)v;
    }

    if (mag == 0u) {
        tmp[--pos] = '0';
    }
    while (mag != 0u) {
        tmp[--pos] = (char)('0' + (int)(mag % 10u));
        mag /= 10u;
    }
    if (neg) {
        tmp[--pos] = '-';
    }

    int32_t len = (int32_t)sizeof(tmp) - pos;
    (void)width;
    /* skink_rc_alloc never returns NULL: allocation failure is fatal. */
    char *out = (char *)skink_rc_alloc((size_t)len);
    for (int32_t i = 0; i < len; i++) {
        out[i] = tmp[pos + i];
    }
    SkinkStr r;
    r.p = out;
    r.n = len;
    r.own = 1u;
    return r;
}

/* Decimal-format a 32-bit integer into an owned RAM string. */
SkinkStr skink_itoa(int32_t v) {
    return skink_itoa_impl((int64_t)v, 12);
}

/* Decimal-format a 64-bit integer into an owned RAM string. */
SkinkStr skink_itoa64(int64_t v) {
    return skink_itoa_impl(v, 21);
}

/* Content equality of two strings; returns 1 for equal, 0 otherwise. */
int32_t skink_str_eq(SkinkStr a, SkinkStr b) {
    int32_t na = skink_str_len_safe(a);
    int32_t nb = skink_str_len_safe(b);
    if (na != nb) {
        return 0;
    }
    for (int32_t i = 0; i < na; i++) {
        if (skink_str_peek(a, i) != skink_str_peek(b, i)) {
            return 0;
        }
    }
    return 1;
}

/* Owned substring copy of s[start:end]; indices are clamped into range.
 * A full-range substring of a RAM string aliases the source (retained)
 * instead of copying. */
SkinkStr skink_str_sub(SkinkStr s, int32_t start, int32_t end) {
    int32_t n = skink_str_len_safe(s);
    if (start < 0) {
        start = 0;
    }
    if (end > n) {
        end = n;
    }
    if (end < start) {
        end = start;
    }
    int32_t len = end - start;
    SkinkStr r;
    if (len == 0) {
        r.p = "";
        r.n = 0;
        r.own = 0u;
        return r;
    }
    /* When the source is RAM-resident and the range is the whole string,
     * we can alias; retain first because substring results follow the
     * same owned-result convention as other string-producing calls. */
    if (s.n >= 0 && start == 0 && end == n) {
        return skink_str_retain(s);
    }
    /* skink_rc_alloc never returns NULL: allocation failure is fatal. */
    char *buf = (char *)skink_rc_alloc((size_t)len);
    for (int32_t i = 0; i < len; i++) {
        buf[i] = (char)skink_str_peek(s, start + i);
    }
    r.p = buf;
    r.n = len;
    r.own = 1u;
    return r;
}

/* One-byte substring of s at index i (owned). */
SkinkStr skink_str_char(SkinkStr s, int32_t i) {
    return skink_str_sub(s, i, i + 1);
}

/* Bounds-checked byte read: panics when i is outside [0, len). */
int32_t skink_str_char_at(SkinkStr s, int32_t i) {
    int32_t n = skink_str_len_safe(s);
    if (i < 0 || i >= n) {
        skink_panic_cstr("skink: string index out of range");
    }
    return (int32_t)(uint8_t)skink_str_peek(s, i);
}

/* Retain s's owned payload (if any) and return s unchanged. */
SkinkStr skink_str_retain(SkinkStr s) {
    if (s.own != 0u && s.p != (const char *)0) {
        skink_rc_retain((void *)s.p);
    }
    return s;
}

/* Release s's owned payload (if any); borrowed strings are no-ops. */
void skink_str_release(SkinkStr s) {
    if (s.own != 0u && s.p != (const char *)0) {
        skink_rc_release((void *)s.p);
    }
}

/* Assign src into *dst with retain-before-release aliasing safety;
 * returns src for expression embedding. A NULL destination is a no-op
 * sink: since no owner receives src, the function must not retain it. */
SkinkStr skink_str_assign(SkinkStr *dst, SkinkStr src) {
    if (dst == (SkinkStr *)0) {
        return src;
    }
    src = skink_str_retain(src);
    skink_str_release(*dst);
    *dst = src;
    return src;
}

/* move_assign consumes src's existing ownership instead of retaining it.
 * It is used when the source is a freshly-produced temporary that has no
 * other owner, notably string += in expression positions. */
SkinkStr skink_str_move_assign(SkinkStr *dst, SkinkStr src) {
    if (dst != (SkinkStr *)0) {
        skink_str_release(*dst);
        *dst = src;
    }
    return src;
}
