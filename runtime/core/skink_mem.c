/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/core/skink_mem.c
 * Purpose: Reference-counted allocation skeleton for the baby-skink
 *          runtime. Every dynamic allocation in generated code and in
 *          the runtime core goes through skink_rc_alloc(). Each
 *          allocation carries a small header with a reference count.
 *          Today retain/release merely adjust the count (ARC insertion
 *          is a future compiler pass), but the ABI is stable: generated
 *          code never touches the header directly.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * The actual raw memory comes from the platform hooks
 * skink_platform_alloc / skink_platform_free, so this file is fully
 * portable: host uses malloc/free, and the AVR platform hook currently
 * uses the avr-libc heap allocator.
 *
 * Defensive style: allocation failure is fatal (panic) — embedded
 * targets cannot meaningfully recover from NULL returns in generated
 * code, and silent NULLs corrupt far from the cause.
 */
#include "../include/skink_rt.h"

/* Allocation header placed immediately before each RC payload. */
typedef struct {
    uint32_t rc;    /* reference count; 1 at birth                  */
    uint32_t size;  /* payload size in bytes (for future debug/RCU) */
} SkinkRcHdr;

/* Live-allocation count used by host regression tests as a leak oracle. */
static int32_t skink_rc_live_count = 0;

/* Allocate a payload of `bytes` bytes with reference count 1.
 * Panics on overflow or out-of-memory; never returns NULL. */
void *skink_rc_alloc(size_t bytes) {
    if (bytes == 0u) {
        bytes = 1u; /* never hand back a zero-size or NULL payload */
    }
    if (bytes > SIZE_MAX - sizeof(SkinkRcHdr) || bytes > (size_t)UINT32_MAX) {
        skink_panic_cstr("skink: allocation size overflow");
    }
    SkinkRcHdr *h = (SkinkRcHdr *)skink_platform_alloc(sizeof(SkinkRcHdr) + bytes);
    if (h == (SkinkRcHdr *)0) {
        skink_panic_cstr("skink: out of memory");
    }
    h->rc = 1u;
    h->size = (uint32_t)bytes;
    skink_rc_live_count++;
    return (void *)(h + 1);
}

/* Recover the header preceding payload pointer p. */
static SkinkRcHdr *skink_rc_hdr_of(void *p) {
    return ((SkinkRcHdr *)p) - 1;
}

/* Free a payload expected to be unshared; panics if the object is still
 * referenced elsewhere, since that indicates a compiler ownership bug. */
void skink_rc_free(void *p) {
    if (p == (void *)0) {
        return;
    }
    SkinkRcHdr *h = skink_rc_hdr_of(p);
    if (h->rc != 0u && h->rc != 1u) {
        /* freeing memory still referenced elsewhere is a compiler bug;
         * fail loudly rather than corrupting the heap */
        skink_panic_cstr("skink: rc_free on shared object");
    }
    h->rc = 0u;
    if (skink_rc_live_count > 0) {
        skink_rc_live_count--;
    }
    skink_platform_free((void *)h);
}

/* Increment p's reference count (saturating at UINT32_MAX); NULL-safe.
 * Returns p so calls can be embedded in expressions. */
void *skink_rc_retain(void *p) {
    if (p != (void *)0) {
        SkinkRcHdr *h = skink_rc_hdr_of(p);
        if (h->rc < 0xFFFFFFFFu) {
            h->rc++;
        }
    }
    return p;
}

/* Decrement p's reference count, freeing the payload when it reaches
 * zero. Panics on release of an already-freed object. */
void skink_rc_release(void *p) {
    if (p == (void *)0) {
        return;
    }
    SkinkRcHdr *h = skink_rc_hdr_of(p);
    if (h->rc == 0u) {
        skink_panic_cstr("skink: release of freed object");
    }
    h->rc--;
    if (h->rc == 0u) {
        if (skink_rc_live_count > 0) {
            skink_rc_live_count--;
        }
        skink_platform_free((void *)h);
    }
}

/* Number of currently live RC allocations (host leak oracle). */
int32_t skink_rc_live(void) {
    return skink_rc_live_count;
}
