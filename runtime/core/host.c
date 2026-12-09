/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/core/host.c
 * Purpose: Host (Linux/POSIX) platform layer for the baby-skink runtime:
 *          implements the platform hooks (skink_out_byte,
 *          skink_platform_alloc/free, skink_platform_halt), the timing
 *          board hooks (millis/micros/delays), and harmless no-op
 *          gpio/uart shims so that generated programs can compile and
 *          run on a development machine with `cc -std=c99`. Output goes
 *          to stdout; memory is plain malloc/free; panic exits the
 *          process after flushing.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * NOTE: this file is compiled ONLY for host builds. MCU targets provide
 * their own implementations of these symbols under runtime/arch. Do not
 * add host-only assumptions to any other core file.
 */
/* POSIX feature macro must precede ALL system includes so that
 * clock_gettime/nanosleep/CLOCK_MONOTONIC are visible under -std=c99. */
#if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200809L
#undef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#if !defined(__AVR__)

#include "../include/skink_rt.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

/* ---- platform hooks ---------------------------------------------- */

/* Emit one byte to stdout. */
void skink_out_byte(uint8_t b) {
    (void)fputc((int)b, stdout);
}

/* Raw allocation hook backed by malloc. */
void *skink_platform_alloc(size_t n) {
    return malloc(n);
}

/* Raw free hook backed by free. */
void skink_platform_free(void *p) {
    free(p);
}

/* Halt hook: flush pending output, then exit the process nonzero. */
void skink_platform_halt(void) {
    fflush(stdout);
    exit(1);
}

/* ---- timing ------------------------------------------------------- */

/* Monotonic clock readout in microseconds; panics if the clock fails. */
static int64_t skink_host_now_us(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        skink_panic_cstr("skink: clock_gettime failed");
    }
    return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000L);
}

/* Sleep at least `ms` milliseconds, resuming across interruptions. */
void skink_delay_ms(uint32_t ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)((ms % 1000u) * 1000000u);
    while (nanosleep(&ts, &ts) != 0) {
        /* interrupted: resume with remaining time */
    }
}

/* Sleep at least `us` microseconds, resuming across interruptions. */
void skink_delay_us(uint32_t us) {
    struct timespec ts;
    ts.tv_sec = (time_t)(us / 1000000u);
    ts.tv_nsec = (long)((us % 1000000u) * 1000u);
    while (nanosleep(&ts, &ts) != 0) {
        /* resume */
    }
}

/* Milliseconds on the monotonic clock. */
int64_t skink_millis(void) {
    return skink_host_now_us() / 1000LL;
}

/* Microseconds on the monotonic clock. */
int64_t skink_micros(void) {
    return skink_host_now_us();
}

/* ---- board init ---------------------------------------------------- */

/* Board init hook: nothing to initialise on the host. */
void skink_board_init(void) {
    /* nothing to initialise on the host */
}

/* ---- gpio/uart host shims ------------------------------------------
 * These are deliberately no-ops rather than incorrect emulations: on
 * the host there are no pins, and UART byte I/O is approximated by
 * stdout only for writes. Programs that depend on real pin behaviour
 * must run on a target board.
 */

/* No-op pin mode shim. */
void skink_pin_mode(int32_t pin, int32_t mode) {
    (void)pin;
    (void)mode;
}

/* No-op pin write shim. */
void skink_pin_write(int32_t pin, int32_t v) {
    (void)pin;
    (void)v;
}

/* Pin read shim: always reports low. */
int32_t skink_pin_read(int32_t pin) {
    (void)pin;
    return 0;
}

/* No-op UART init shim. */
void skink_uart_init(int32_t baud) {
    (void)baud;
}

/* UART write shim: forwards the byte to stdout. */
void skink_uart_write_byte(int32_t b) {
    (void)fputc((int)(b & 0xFF), stdout);
}

/* UART read shim: never has input. */
int32_t skink_uart_read_byte(void) {
    return -1; /* no input stream wired up on the host shim */
}

/* UART availability shim: always empty. */
int32_t skink_uart_available(void) {
    return 0;
}

#endif /* !__AVR__ */
