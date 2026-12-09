/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    tests/runtime/test_runtime_core.c
 * Purpose: Host unit tests for the portable baby-skink runtime core.
 *          Links directly against runtime/core/skink_str.c,
 *          skink_print.c, skink_mem.c, skink_panic.c and the host
 *          platform layer host.c, and exercises the string, integer
 *          formatting, ownership, reference-counting, printing, timing,
 *          GPIO/UART shim, and panic ABI without any compiler involvement.
 *          Panicking paths run only in short-lived child processes so the
 *          parent test process never executes undefined behaviour.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Test style: a tiny CHECK framework counts failures and reports one
 * line per failure with source location; the process exits nonzero if
 * any check failed. skink_rc_live() is used as a leak oracle around
 * every owning operation, and stdout printing is verified with a pipe
 * round-trip through fd redirection.
 */
/* POSIX feature macro must precede system includes so clockid_t and
 * struct timespec are visible for the linker-wrapped clock hook below. */
#if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200809L
#undef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "../../runtime/include/skink_rt.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>

static int checks_run = 0;
static int checks_failed = 0;

/* Failure-injection switches for the host platform hooks. The test binary
 * is linked with --wrap=malloc/--wrap=clock_gettime so these wrappers are
 * used only inside this test executable; production runtime code continues
 * to call the real libc functions directly. They are volatile because the
 * panicking cases run in forked children and there is no checkpoint/reset
 * protocol across the child exit boundary. */
static volatile int fail_malloc_once = 0;
static volatile int fail_clock_once = 0;

extern void *__real_malloc(size_t n);
extern int __real_clock_gettime(clockid_t clockid, struct timespec *tp);

/* Forward malloc to libc unless a child process has enabled one-shot
 * failure injection for the runtime out-of-memory panic path. */
void *__wrap_malloc(size_t n) {
    if (fail_malloc_once != 0) {
        fail_malloc_once = 0;
        return (void *)0;
    }
    return __real_malloc(n);
}

/* Forward clock_gettime to libc unless a child process has enabled one-shot
 * failure injection for the monotonic-clock panic path. */
int __wrap_clock_gettime(clockid_t clockid, struct timespec *tp) {
    if (fail_clock_once != 0) {
        fail_clock_once = 0;
        return -1;
    }
    return __real_clock_gettime(clockid, tp);
}

#define CHECK(cond)                                                   \
    do {                                                              \
        checks_run++;                                                 \
        if (!(cond)) {                                                \
            checks_failed++;                                          \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                             \
    } while (0)

/* Convenience: compare a SkinkStr against a C string's bytes. */
static int str_eq_cstr(SkinkStr s, const char *expect) {
    int32_t n = skink_str_len_safe(s);
    if ((size_t)n != strlen(expect)) {
        return 0;
    }
    for (int32_t i = 0; i < n; i++) {
        if ((char)skink_str_peek(s, i) != expect[i]) {
            return 0;
        }
    }
    return 1;
}

/* ---- string literals, length, peek -------------------------------- */

static void test_literals(void) {
    SkinkStr lit = skink_str_lit("hello", 5);
    CHECK(skink_str_len(lit) == 5);
    CHECK(lit.own == 0u);
    CHECK(skink_str_peek(lit, 0) == 'h');
    CHECK(skink_str_peek(lit, 4) == 'o');

    /* flash literals carry negative length but same logical length */
    SkinkStr pgm = skink_str_lit_pgm("flash!", 6);
    CHECK(pgm.n == -6);
    CHECK(skink_str_len(pgm) == 6);
    CHECK(skink_str_len_safe(pgm) == 6);
    CHECK(skink_str_peek(pgm, 0) == 'f');
    CHECK(skink_str_peek(pgm, 5) == '!');
    CHECK(pgm.own == 0u);

    /* negative length input to lit() is clamped to zero */
    SkinkStr zero = skink_str_lit("ignored", -3);
    CHECK(skink_str_len(zero) == 0);

    /* release of a borrowed string is a harmless no-op */
    int32_t live_before = skink_rc_live();
    skink_str_release(lit);
    skink_str_release(pgm);
    CHECK(skink_rc_live() == live_before);
}

/* ---- concat -------------------------------------------------------- */

static void test_concat(void) {
    SkinkStr a = skink_str_lit("foo", 3);
    SkinkStr b = skink_str_lit("bar", 3);
    int32_t live_before = skink_rc_live();

    SkinkStr c = skink_str_concat(a, b);
    CHECK(c.own == 1u);
    CHECK(skink_str_len(c) == 6);
    CHECK(str_eq_cstr(c, "foobar"));
    CHECK(skink_rc_live() == live_before + 1);

    /* concat with empty operand still yields content of the other */
    SkinkStr empty = skink_str_lit("", 0);
    SkinkStr d = skink_str_concat(c, empty);
    CHECK(str_eq_cstr(d, "foobar"));
    skink_str_release(d);

    /* empty + empty is the borrowed empty string: no allocation */
    SkinkStr ee = skink_str_concat(empty, empty);
    CHECK(skink_str_len(ee) == 0);
    CHECK(ee.own == 0u);

    skink_str_release(c);
    CHECK(skink_rc_live() == live_before);
}

/* ---- equality ------------------------------------------------------ */

static void test_equality(void) {
    SkinkStr a = skink_str_lit("same", 4);
    SkinkStr b = skink_str_lit("same", 4);
    SkinkStr c = skink_str_lit("diff", 4);
    SkinkStr d = skink_str_lit("same!", 5);
    CHECK(skink_str_eq(a, b) == 1);
    CHECK(skink_str_eq(a, c) == 0);
    CHECK(skink_str_eq(a, d) == 0);
    CHECK(skink_str_eq(a, a) == 1);

    /* equality is residency-agnostic: RAM vs flash payload compare equal */
    SkinkStr pgm = skink_str_lit_pgm("same", 4);
    CHECK(skink_str_eq(a, pgm) == 1);

    SkinkStr owned = skink_str_concat(a, skink_str_lit("", 0));
    CHECK(skink_str_eq(owned, a) == 1);
    skink_str_release(owned);
}

/* ---- itoa ---------------------------------------------------------- */

static void test_itoa(void) {
    int32_t live_before = skink_rc_live();

    SkinkStr pos = skink_itoa(12345);
    CHECK(str_eq_cstr(pos, "12345"));
    skink_str_release(pos);

    SkinkStr neg = skink_itoa(-6789);
    CHECK(str_eq_cstr(neg, "-6789"));
    skink_str_release(neg);

    SkinkStr zero = skink_itoa(0);
    CHECK(str_eq_cstr(zero, "0"));
    skink_str_release(zero);

    /* 32-bit extremes */
    SkinkStr imax = skink_itoa(2147483647);
    CHECK(str_eq_cstr(imax, "2147483647"));
    skink_str_release(imax);

    SkinkStr imin = skink_itoa((int32_t)(-2147483647 - 1));
    CHECK(str_eq_cstr(imin, "-2147483648"));
    skink_str_release(imin);

    /* 64-bit edges */
    SkinkStr big = skink_itoa64(9223372036854775807LL);
    CHECK(str_eq_cstr(big, "9223372036854775807"));
    skink_str_release(big);

    /* INT64_MIN: -(v+1)+1 widening must avoid UB; defined input only */
    SkinkStr bign = skink_itoa64((int64_t)(-9223372036854775807LL - 1LL));
    CHECK(str_eq_cstr(bign, "-9223372036854775808"));
    skink_str_release(bign);

    SkinkStr z64 = skink_itoa64(0);
    CHECK(str_eq_cstr(z64, "0"));
    skink_str_release(z64);

    SkinkStr n64 = skink_itoa64(-1);
    CHECK(str_eq_cstr(n64, "-1"));
    skink_str_release(n64);

    CHECK(skink_rc_live() == live_before);
}

/* ---- substring / char / index -------------------------------------- */

static void test_substring(void) {
    SkinkStr s = skink_str_lit("abcdef", 6);
    int32_t live_before = skink_rc_live();

    SkinkStr mid = skink_str_sub(s, 1, 4);
    CHECK(str_eq_cstr(mid, "bcd"));
    CHECK(mid.own == 1u);
    skink_str_release(mid);

    /* out-of-range end is clamped */
    SkinkStr tail = skink_str_sub(s, 4, 99);
    CHECK(str_eq_cstr(tail, "ef"));
    skink_str_release(tail);

    /* negative start is clamped to zero; whole-range borrow of a
     * borrowed source stays borrowed (retain of a literal is a no-op) */
    SkinkStr whole = skink_str_sub(s, -5, 6);
    CHECK(str_eq_cstr(whole, "abcdef"));
    CHECK(whole.own == 0u);
    skink_str_release(whole);

    /* empty range yields the borrowed empty string */
    SkinkStr none = skink_str_sub(s, 2, 2);
    CHECK(skink_str_len(none) == 0);
    CHECK(none.own == 0u);

    /* inverted range collapses to empty */
    SkinkStr inv = skink_str_sub(s, 5, 2);
    CHECK(skink_str_len(inv) == 0);

    /* substring of an owned whole-range string retains the source */
    SkinkStr owned = skink_str_concat(s, skink_str_lit("", 0));
    int32_t live_mid = skink_rc_live();
    SkinkStr alias = skink_str_sub(owned, 0, 6);
    CHECK(str_eq_cstr(alias, "abcdef"));
    CHECK(alias.own == 1u);
    CHECK(alias.p == owned.p); /* aliased, not copied */
    CHECK(skink_rc_live() == live_mid); /* retain, no new allocation */
    skink_str_release(alias);
    CHECK(skink_rc_live() == live_mid); /* still held by `owned` */
    skink_str_release(owned);

    /* A whole-range substring of flash-resident data cannot alias RAM
     * ownership semantics, so it must copy through the flash-aware peek
     * path into a fresh owned allocation. */
    SkinkStr pgm_src = skink_str_lit_pgm("flash-range", 11);
    SkinkStr pgm_copy = skink_str_sub(pgm_src, 0, 11);
    CHECK(str_eq_cstr(pgm_copy, "flash-range"));
    CHECK(pgm_copy.own == 1u);
    CHECK(pgm_copy.p != pgm_src.p);
    skink_str_release(pgm_copy);

    /* Partial-range copies from owned sources allocate rather than
     * aliasing, even though their source payload is RAM-resident. */
    SkinkStr owned_src = skink_str_concat(s, skink_str_lit("zz", 2));
    SkinkStr partial = skink_str_sub(owned_src, 2, 5);
    CHECK(str_eq_cstr(partial, "cde"));
    CHECK(partial.own == 1u);
    CHECK(partial.p != owned_src.p);
    skink_str_release(partial);

    /* A zero-start partial copy exercises the final non-alias condition in
     * the whole-range fast path: RAM source and start match, but end does
     * not. It must copy rather than retain the source allocation. */
    SkinkStr zero_partial = skink_str_sub(owned_src, 0, 5);
    CHECK(str_eq_cstr(zero_partial, "abcde"));
    CHECK(zero_partial.own == 1u);
    CHECK(zero_partial.p != owned_src.p);
    skink_str_release(zero_partial);
    skink_str_release(owned_src);

    /* char: single-byte substring */
    SkinkStr ch = skink_str_char(s, 2);
    CHECK(str_eq_cstr(ch, "c"));
    skink_str_release(ch);

    /* checked index within range */
    CHECK(skink_str_char_at(s, 0) == 'a');
    CHECK(skink_str_char_at(s, 5) == 'f');

    CHECK(skink_rc_live() == live_before);
}

/* ---- retain / release / assign / move_assign ----------------------- */

static void test_ownership(void) {
    SkinkStr lit = skink_str_lit("own", 3);
    int32_t live_before = skink_rc_live();

    /* retain of a borrowed literal is a no-op returning the value */
    SkinkStr r = skink_str_retain(lit);
    CHECK(r.p == lit.p);
    CHECK(skink_rc_live() == live_before);

    /* Defensive malformed-value path: a value marked owned but carrying no
     * payload must retain/release as a no-op instead of dereferencing NULL. */
    SkinkStr null_owned;
    null_owned.p = (const char *)0;
    null_owned.n = 0;
    null_owned.own = 1u;
    CHECK(skink_str_retain(null_owned).p == (const char *)0);
    skink_str_release(null_owned);
    CHECK(skink_rc_live() == live_before);

    /* owned string: retain increments rc, release decrements */
    SkinkStr owned = skink_str_concat(lit, skink_str_lit("ed", 2));
    CHECK(str_eq_cstr(owned, "owned"));
    CHECK(skink_rc_live() == live_before + 1);

    SkinkStr copy = skink_str_retain(owned);
    CHECK(copy.p == owned.p);
    CHECK(skink_rc_live() == live_before + 1); /* shared, not copied */
    skink_str_release(copy);
    CHECK(skink_rc_live() == live_before + 1); /* owned still alive */

    /* assign into a destination holding an older owned value */
    SkinkStr dst = skink_str_concat(lit, skink_str_lit("x", 1));
    CHECK(skink_rc_live() == live_before + 2);
    skink_str_assign(&dst, owned);
    CHECK(dst.p == owned.p);
    CHECK(str_eq_cstr(dst, "owned"));
    CHECK(skink_rc_live() == live_before + 1); /* old dst value freed */

    /* aliasing self-assign must not free the payload: retain-before-
     * release ordering keeps the object alive throughout */
    skink_str_assign(&dst, dst);
    CHECK(str_eq_cstr(dst, "owned"));
    CHECK(skink_rc_live() == live_before + 1);

    /* NULL destinations are tolerated as no-op sinks. Because no owner
     * receives the value, assign must not retain it; the caller releases
     * its original ownership exactly once. This guards the leak
     * regression in the defensive NULL-destination path. */
    SkinkStr null_src = skink_str_concat(lit, skink_str_lit("n", 1));
    CHECK(skink_rc_live() == live_before + 2);
    CHECK(skink_str_assign((SkinkStr *)0, null_src).p == null_src.p);
    skink_str_release(null_src);
    CHECK(skink_rc_live() == live_before + 1);
    SkinkStr move_null_src = skink_str_concat(lit, skink_str_lit("m", 1));
    skink_str_move_assign((SkinkStr *)0, move_null_src);
    /* A NULL move destination consumes nothing, so release the source
     * explicitly; this documents the narrow no-op contract. */
    skink_str_release(move_null_src);
    CHECK(skink_rc_live() == live_before + 1);

    /* move_assign consumes ownership without retaining */
    SkinkStr fresh = skink_str_concat(lit, lit); /* "ownown", rc=1 */
    SkinkStr slot = skink_str_lit("", 0);
    skink_str_move_assign(&slot, fresh);
    CHECK(slot.p == fresh.p);
    CHECK(str_eq_cstr(slot, "ownown"));
    CHECK(skink_rc_live() == live_before + 2);

    skink_str_release(slot);
    CHECK(skink_rc_live() == live_before + 1);
    skink_str_release(dst); /* releases one ref to `owned` */
    skink_str_release(owned);
    CHECK(skink_rc_live() == live_before);
}

/* ---- raw rc allocator ----------------------------------------------- */

static void test_rc_alloc(void) {
    int32_t live_before = skink_rc_live();

    void *p = skink_rc_alloc(16);
    CHECK(p != (void *)0);
    CHECK(skink_rc_live() == live_before + 1);

    /* retain/release balance keeps the allocation live until zero */
    CHECK(skink_rc_retain(p) == p);
    CHECK(skink_rc_retain(p) == p);
    skink_rc_release(p);
    CHECK(skink_rc_live() == live_before + 1);
    skink_rc_release(p);
    CHECK(skink_rc_live() == live_before + 1);
    skink_rc_release(p);
    CHECK(skink_rc_live() == live_before);

    /* NULL is safe for retain/release/free */
    CHECK(skink_rc_retain((void *)0) == (void *)0);
    skink_rc_release((void *)0);
    skink_rc_free((void *)0);
    CHECK(skink_rc_live() == live_before);

    /* Retain saturates at UINT32_MAX instead of wrapping back to zero.
     * The header layout is white-box knowledge shared with the release-
     * of-freed panic test below; the allocation is freed after restoring
     * the reference count to one. */
    void *sat = skink_rc_alloc(4);
    uint32_t *sat_rc = (uint32_t *)((char *)sat - 8);
    *sat_rc = 0xFFFFFFFFu;
    CHECK(skink_rc_retain(sat) == sat);
    CHECK(*sat_rc == 0xFFFFFFFFu);
    *sat_rc = 1u;
    skink_rc_free(sat);
    CHECK(skink_rc_live() == live_before);

    /* zero-size request still yields a distinct live allocation */
    void *z = skink_rc_alloc(0);
    CHECK(z != (void *)0);
    CHECK(skink_rc_live() == live_before + 1);
    skink_rc_free(z);
    CHECK(skink_rc_live() == live_before);

    /* rc_free on a singly-referenced object is legal */
    void *q = skink_rc_alloc(8);
    skink_rc_free(q);
    CHECK(skink_rc_live() == live_before);
}

/* ---- printing round-trip through stdout ---------------------------- */

static void test_printing(void) {
    /* Redirect stdout into a pipe, print through the runtime, restore,
     * and compare captured bytes. fflush ordering matters because the
     * runtime writes through stdio. */
    fflush(stdout);
    int saved = dup(1);
    int pipefd[2];
    if (saved < 0 || pipe(pipefd) != 0) {
        printf("FAIL: unable to set up stdout capture\n");
        checks_run++;
        checks_failed++;
        return;
    }
    if (dup2(pipefd[1], 1) < 0) {
        printf("FAIL: dup2 failed\n");
        checks_run++;
        checks_failed++;
        close(pipefd[0]);
        close(pipefd[1]);
        close(saved);
        return;
    }

    SkinkStr s = skink_str_lit("abc", 3);
    skink_print_str(s);
    skink_print_nl();
    skink_print_i32(-42);
    skink_print_nl();
    skink_print_i64(123456789012345LL);
    skink_print_nl();
    skink_print_i64((int64_t)(-9223372036854775807LL - 1LL));
    skink_print_nl();
    skink_print_u32(4000000000u);
    skink_print_nl();
    skink_print_u64(18446744073709551615ULL);
    skink_print_nl();
    skink_print_u64(0);
    skink_print_nl();
    skink_print_bool(1);
    skink_print_nl();
    skink_print_bool(0);
    skink_print_nl();

    fflush(stdout);
    (void)dup2(saved, 1);
    close(saved);
    close(pipefd[1]);

    char buf[256];
    ssize_t total = 0;
    ssize_t got;
    while (total < (ssize_t)sizeof(buf) - 1 &&
           (got = read(pipefd[0], buf + total, (size_t)(sizeof(buf) - 1 - (size_t)total))) > 0) {
        total += got;
    }
    close(pipefd[0]);
    buf[total] = '\0';

    const char *expect =
        "abc\n"
        "-42\n"
        "123456789012345\n"
        "-9223372036854775808\n"
        "4000000000\n"
        "18446744073709551615\n"
        "0\n"
        "true\n"
        "false\n";
    CHECK(strcmp(buf, expect) == 0);
    if (strcmp(buf, expect) != 0) {
        printf("captured stdout was: [%s]\n", buf);
    }
}

/* ---- panic paths (subprocess-isolated) ------------------------------
 * Every panicking path terminates the process through
 * skink_platform_halt(), so each case runs in a forked child whose
 * stdout is captured through a pipe. The parent checks the exit status
 * and the exact emitted bytes. Any heap corruption or use-after-free
 * implied by the panic scenario is confined to the child, keeping the
 * parent process free of undefined behaviour.
 */

typedef void (*panic_case_fn)(void);

/* Fork a child running fn with stdout redirected into a pipe; verify
 * the child exits with status 1 and emits exactly `expect` bytes. */
static void check_panic_case(const char *name, panic_case_fn fn, const char *expect) {
    fflush(stdout); /* don't duplicate the parent's buffered output */
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        checks_run++;
        checks_failed++;
        printf("FAIL: pipe() failed for %s\n", name);
        return;
    }
    pid_t pid = fork();
    if (pid < 0) {
        checks_run++;
        checks_failed++;
        printf("FAIL: fork() failed for %s\n", name);
        close(pipefd[0]);
        close(pipefd[1]);
        return;
    }
    if (pid == 0) {
        /* child: stdout goes into the pipe; run the panicking case */
        close(pipefd[0]);
        if (dup2(pipefd[1], 1) < 0) {
            _exit(98);
        }
        close(pipefd[1]);
        fn();
        /* reaching here means the panic path returned — impossible if
         * the runtime contract holds */
        _exit(99);
    }
    close(pipefd[1]);

    char buf[512];
    size_t total = 0;
    ssize_t got;
    while (total < sizeof(buf) - 1 &&
           (got = read(pipefd[0], buf + total, sizeof(buf) - 1 - total)) > 0) {
        total += (size_t)got;
    }
    close(pipefd[0]);
    buf[total] = '\0';

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        checks_run++;
        checks_failed++;
        printf("FAIL: waitpid() failed for %s\n", name);
        return;
    }
    checks_run++;
    if (!(WIFEXITED(status) && WEXITSTATUS(status) == 1)) {
        checks_failed++;
        printf("FAIL %s:%d: %s exit status (raw status %d)\n",
               __FILE__, __LINE__, name, status);
    }
    CHECK(strcmp(buf, expect) == 0);
    if (strcmp(buf, expect) != 0) {
        printf("  %s output was: [%s], expected [%s]\n", name, buf, expect);
    }
}

/* Panic with a Skink string message. */
static void panic_str_case(void) {
    skink_panic(skink_str_lit("boom", 4));
}

/* Panic with a C string message. */
static void panic_cstr_case(void) {
    skink_panic_cstr("cstr boom");
}

/* Checked string index out of range panics. */
static void panic_index_case(void) {
    SkinkStr s = skink_str_lit("abc", 3);
    (void)skink_str_char_at(s, 3); /* valid range is [0,3) */
}

/* Freeing a still-shared object is a compiler bug: loud panic. */
static void panic_rc_free_shared_case(void) {
    void *p = skink_rc_alloc(8);
    (void)skink_rc_retain(p); /* rc now 2 */
    skink_rc_free(p);         /* must panic before touching the heap */
}

/* Releasing an object whose reference count has already dropped to
 * zero panics. Truly freeing the object first would make the second
 * release a use-after-free whose outcome depends on allocator internals
 * (glibc safe-linking writes nonzero metadata over the header), so
 * instead the child zeroes the refcount word of the still-allocated
 * header — the same logical state the release-of-freed check guards —
 * keeping every access inside live, owned memory. The header layout
 * (rc as the first uint32 immediately before the payload) is white-box
 * knowledge shared with runtime/core/skink_mem.c. The allocation leaks
 * with the child's exit, which is harmless. */
static void panic_release_freed_case(void) {
    void *p = skink_rc_alloc(8);
    uint32_t *hdr_rc = (uint32_t *)((char *)p - 8);
    *hdr_rc = 0u;             /* simulate the freed state, memory live */
    skink_rc_release(p);      /* release of "freed" object: panic */
}

/* Negative checked string indices panic before any byte is read. */
static void panic_negative_index_case(void) {
    SkinkStr s = skink_str_lit("abc", 3);
    (void)skink_str_char_at(s, -1);
}

/* Concatenating lengths whose sum exceeds int32 range panics without
 * allocating; the huge length is metadata only, so this is cheap. */
static void panic_concat_overflow_case(void) {
    SkinkStr huge = skink_str_lit("x", 2147483647);
    SkinkStr one = skink_str_lit("y", 1);
    (void)skink_str_concat(huge, one);
}

/* Allocation sizes above the runtime's 32-bit payload limit panic
 * before the platform allocator is invoked. */
static void panic_alloc_overflow_case(void) {
    (void)skink_rc_alloc((size_t)0x100000000u);
}

/* A malloc failure inside the platform allocation hook is fatal. The
 * one-shot wrapper confines the failure to this allocation in this child. */
static void panic_out_of_memory_case(void) {
    fail_malloc_once = 1;
    (void)skink_rc_alloc(8);
}

/* A monotonic-clock failure is fatal because timing-dependent firmware
 * cannot continue with silently zero or non-monotonic time. */
static void panic_clock_failure_case(void) {
    fail_clock_once = 1;
    (void)skink_millis();
}

static void test_panics(void) {
    check_panic_case("skink_panic", panic_str_case, "panic: boom\n");
    check_panic_case("skink_panic_cstr", panic_cstr_case, "panic: cstr boom\n");
    check_panic_case("string-index", panic_index_case,
                     "panic: skink: string index out of range\n");
    check_panic_case("string-negative-index", panic_negative_index_case,
                     "panic: skink: string index out of range\n");
    check_panic_case("concat-overflow", panic_concat_overflow_case,
                     "panic: skink: string concatenation length overflow\n");
    check_panic_case("alloc-overflow", panic_alloc_overflow_case,
                     "panic: skink: allocation size overflow\n");
    check_panic_case("out-of-memory", panic_out_of_memory_case,
                     "panic: skink: out of memory\n");
    check_panic_case("clock-failure", panic_clock_failure_case,
                     "panic: skink: clock_gettime failed\n");
    check_panic_case("rc-free-shared", panic_rc_free_shared_case,
                     "panic: skink: rc_free on shared object\n");
    check_panic_case("release-freed", panic_release_freed_case,
                     "panic: skink: release of freed object\n");
}

/* ---- host gpio/uart shims ------------------------------------------ */

static void test_host_shims(void) {
    /* The host board-init hook is intentionally a no-op, but generated
     * programs call it unconditionally, so exercise that ABI path. */
    skink_board_init();

    /* gpio shims are deterministic no-ops / constant reads */
    skink_pin_mode(13, 1);
    skink_pin_write(13, 1);
    skink_pin_write(13, 0);
    CHECK(skink_pin_read(13) == 0);
    CHECK(skink_pin_read(0) == 0);
    CHECK(skink_pin_read(-1) == 0);

    /* uart input shims report a permanently empty RX stream */
    skink_uart_init(115200);
    CHECK(skink_uart_available() == 0);
    CHECK(skink_uart_read_byte() == -1);

    /* uart write shim forwards only the low byte to stdout */
    fflush(stdout);
    int saved = dup(1);
    int pipefd[2];
    if (saved < 0 || pipe(pipefd) != 0) {
        printf("FAIL: unable to set up stdout capture\n");
        checks_run++;
        checks_failed++;
        return;
    }
    if (dup2(pipefd[1], 1) < 0) {
        printf("FAIL: dup2 failed\n");
        checks_run++;
        checks_failed++;
        close(pipefd[0]);
        close(pipefd[1]);
        close(saved);
        return;
    }

    skink_uart_write_byte(0x100 + 'A'); /* high bits masked off */
    skink_uart_write_byte(0x300 + 'B');
    skink_uart_write_byte('C');

    fflush(stdout);
    (void)dup2(saved, 1);
    close(saved);
    close(pipefd[1]);

    char buf[8];
    ssize_t total = 0;
    ssize_t got;
    while (total < (ssize_t)sizeof(buf) - 1 &&
           (got = read(pipefd[0], buf + total, (size_t)(sizeof(buf) - 1 - (size_t)total))) > 0) {
        total += got;
    }
    close(pipefd[0]);
    buf[total] = '\0';

    CHECK(strcmp(buf, "ABC") == 0);
    if (strcmp(buf, "ABC") != 0) {
        printf("uart capture was: [%s]\n", buf);
    }
}

/* ---- host timing hooks ---------------------------------------------- */

static void test_timing(void) {
    /* millis/micros are nondecreasing across a busy sample loop */
    int64_t prev_ms = skink_millis();
    int64_t prev_us = skink_micros();
    CHECK(prev_us >= prev_ms * 1000LL - 1000LL); /* sane relationship */
    for (int i = 0; i < 200; i++) {
        int64_t ms = skink_millis();
        int64_t us = skink_micros();
        CHECK(ms >= prev_ms);
        CHECK(us >= prev_us);
        prev_ms = ms;
        prev_us = us;
    }

    /* a real delay must advance the monotonic millisecond clock */
    int64_t before = skink_millis();
    skink_delay_ms(2);
    int64_t after = skink_millis();
    CHECK(after >= before + 1);

    /* microsecond delay keeps micros nondecreasing too */
    int64_t ub = skink_micros();
    skink_delay_us(500);
    int64_t ua = skink_micros();
    CHECK(ua >= ub);
}

int main(void) {
    int32_t live_at_start = skink_rc_live();

    test_literals();
    test_concat();
    test_equality();
    test_itoa();
    test_substring();
    test_ownership();
    test_rc_alloc();
    test_printing();
    test_panics();
    test_host_shims();
    test_timing();

    /* global leak oracle: everything the tests allocated is released */
    CHECK(skink_rc_live() == live_at_start);

    if (checks_failed == 0) {
        printf("runtime-core: all %d checks passed\n", checks_run);
        return 0;
    }
    printf("runtime-core: %d of %d checks FAILED\n", checks_failed, checks_run);
    return 1;
}
