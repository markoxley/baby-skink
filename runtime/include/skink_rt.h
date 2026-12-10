/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/include/skink_rt.h
 * Purpose: C ABI contract between baby-skink emitted C99 and the
 *          modular runtime pieces under runtime/core, runtime/arch and
 *          runtime/board.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Design notes:
 *  - Strings are length-carrying (SkinkStr). A negative length means the
 *    payload resides in program flash (AVR PROGMEM); the magnitude is the
 *    length. Always access bytes through skink_str_peek() and lengths
 *    through skink_str_len_safe() so flash strings work transparently.
 *  - The ABI is intentionally extensible: slice/map/ARC types are
 *    forward-declared here but not yet implemented. New entry points
 *    must use fixed-width types and must not assume a host OS.
 *  - Platform abstraction: the portable core (runtime/core) implements
 *    strings, printing, memory and panic on top of a small set of
 *    platform hooks that each arch (host, avr, ...) must provide:
 *        void  skink_out_byte(uint8_t b);         raw output byte
 *        void *skink_platform_alloc(size_t n);    raw memory (never NULL)
 *        void  skink_platform_free(void *p);      may be a no-op
 *        void  skink_platform_halt(void);         stop the world
 */
#ifndef SKINK_RT_H
#define SKINK_RT_H

#include <stdint.h>
#include <stddef.h>

#ifdef __AVR__
#include <avr/pgmspace.h>
#endif
#ifndef PROGMEM
/* Empty PROGMEM fallback so flash attributes compile away on the host. */
#define PROGMEM
#endif
#ifndef PSTR
/* Identity PSTR fallback for non-AVR builds. */
#define PSTR(x) (x)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* strings                                                             */
/* ------------------------------------------------------------------ */

/* Length-carrying string. n < 0 => payload in flash (PROGMEM), |n| len.
 * own marks whether p references an RC allocation owned by this value;
 * literals and flash strings are borrowed and have own == 0. */
typedef struct {
    const char *p;
    int32_t     n;
    uint8_t     own;
} SkinkStr;

/* Length of a string regardless of RAM/flash residency. */
static inline int32_t skink_str_len_safe(SkinkStr s) {
    return s.n < 0 ? -s.n : s.n;
}

/* Read one byte, abstracting RAM vs flash storage. Bounds are NOT
 * checked here; use skink_str_char_at for checked access. */
static inline int8_t skink_str_peek(SkinkStr s, int32_t i) {
#ifdef __AVR__
    if (s.n < 0) {
        return (int8_t)pgm_read_byte((const uint8_t *)s.p + (uint16_t)i);
    }
#endif
    return (int8_t)s.p[i];
}

SkinkStr skink_str_lit(const char *p, int32_t n);      /* RAM literal     */
SkinkStr skink_str_lit_pgm(const char *p, int32_t n);  /* flash literal   */
/* Concatenate two strings into a freshly allocated owned copy. */
SkinkStr skink_str_concat(SkinkStr a, SkinkStr b);
/* Logical byte length of a string (RAM or flash). */
int32_t  skink_str_len(SkinkStr s);
/* Decimal-format a 32-bit integer into an owned RAM string. */
SkinkStr skink_itoa(int32_t v);
/* Decimal-format a 64-bit integer into an owned RAM string. */
SkinkStr skink_itoa64(int64_t v);
/* Content equality of two strings; returns 1 for equal, 0 otherwise. */
int32_t  skink_str_eq(SkinkStr a, SkinkStr b);
/* Owned substring copy of s[start:end]; out-of-range ends are clamped. */
SkinkStr skink_str_sub(SkinkStr s, int32_t start, int32_t end);
SkinkStr skink_str_char(SkinkStr s, int32_t i);        /* 1-byte substr   */
int32_t  skink_str_char_at(SkinkStr s, int32_t i);     /* checked byte    */

/* Ownership helpers. Borrowed values (literals/flash) are returned
 * unchanged; owned RC payloads are retained/released through the memory
 * ABI. skink_str_assign is alias-safe: it retains the new value before
 * releasing the destination's old value. */
/* Retain s's owned payload (if any) and return s unchanged. */
SkinkStr skink_str_retain(SkinkStr s);
/* Release s's owned payload (if any); borrowed strings are no-ops. */
void     skink_str_release(SkinkStr s);
/* Assign src into *dst with retain-before-release aliasing safety. */
SkinkStr skink_str_assign(SkinkStr *dst, SkinkStr src);
/* Assign src into *dst consuming src's existing ownership (no retain). */
SkinkStr skink_str_move_assign(SkinkStr *dst, SkinkStr src);

/* ------------------------------------------------------------------ */
/* printing (routed through the platform skink_out_byte hook)          */
/* ------------------------------------------------------------------ */

/* Print a string byte-wise (flash-aware). */
void skink_print_str(SkinkStr s);
/* Print a signed 32-bit integer in decimal. */
void skink_print_i32(int32_t v);
/* Print a signed 64-bit integer in decimal. */
void skink_print_i64(int64_t v);
/* Print an unsigned 32-bit integer in decimal. */
void skink_print_u32(uint32_t v);
/* Print an unsigned 64-bit integer in decimal. */
void skink_print_u64(uint64_t v);
/* Print a boolean as "true" or "false". */
void skink_print_bool(int32_t v);
/* Print a single newline byte. */
void skink_print_nl(void);

/* ------------------------------------------------------------------ */
/* memory — small header-tagged reference-counted allocator. Generated */
/* code uses the retain/release helpers rather than touching headers.  */
/* ------------------------------------------------------------------ */

/* Allocate a zeroed-reference-count (rc=1) payload of `bytes` bytes;
 * allocation failure is fatal. */
void  *skink_rc_alloc(size_t bytes);
/* Free a payload expected to have at most one reference. */
void   skink_rc_free(void *p);
/* Increment the reference count of p (NULL-safe); returns p. */
void  *skink_rc_retain(void *p);
/* Decrement the reference count of p, freeing it at zero. */
void   skink_rc_release(void *p);
/* Live-allocation count; used by host regression tests as a leak oracle. */
int32_t skink_rc_live(void);

/* ------------------------------------------------------------------ */
/* panic                                                               */
/* ------------------------------------------------------------------ */

/* Report "panic: <msg>" for a Skink string and halt; never returns. */
void skink_panic(SkinkStr msg) __attribute__((noreturn));
/* Report "panic: <msg>" for a C string and halt; never returns. */
void skink_panic_cstr(const char *msg) __attribute__((noreturn));

/* ------------------------------------------------------------------ */
/* board hooks — implemented per-board (runtime/board) or per-arch     */
/* ------------------------------------------------------------------ */

/* One-time board startup: timing base, console UART, interrupts on. */
void     skink_board_init(void);
/* Busy-wait at least `ms` milliseconds. */
void     skink_delay_ms(uint32_t ms);
/* Busy-wait at least `us` microseconds. */
void     skink_delay_us(uint32_t us);
/* Milliseconds since board init (timer-driven on AVR). */
int64_t  skink_millis(void);
/* Microseconds since board init (timer-driven on AVR). */
int64_t  skink_micros(void);

/* gpio: pin numbering is the Arduino-style logical number; the mapping
 * to MCU ports lives in the arch/board pin tables. mode: 0=in,1=out,
 * 2=in-pullup. */
void    skink_pin_mode(int32_t pin, int32_t mode);
void    skink_pin_write(int32_t pin, int32_t v);
int32_t skink_pin_read(int32_t pin);

/* uart0 */
/* Initialise UART0 at `baud` bits/s (8N1), RX interrupt-driven. */
void    skink_uart_init(int32_t baud);
/* Blocking write of one byte to UART0 TX. */
void    skink_uart_write_byte(int32_t b);
int32_t skink_uart_read_byte(void);   /* -1 when empty */
/* Count of bytes waiting in the RX ring buffer. */
int32_t skink_uart_available(void);

/* adc — 10-bit single-ended conversions, AVcc reference */
/* Enable the ADC with a /128 prescaler (lazy on first read). */
void    skink_adc_init(void);
int32_t skink_adc_read(int32_t channel);   /* 0..1023, 0 if invalid */

/* i2c (TWI) — blocking master, byte primitives */
void    skink_i2c_init(int32_t speed_hz);
/* START + address; rw 0=write 1=read; 0 on slave ACK else negative. */
int32_t skink_i2c_start(int32_t addr, int32_t rw);
int32_t skink_i2c_write_byte(int32_t b);   /* 0 on ACK else negative  */
int32_t skink_i2c_read_byte(int32_t ack);  /* byte or -1 on bus error */
void    skink_i2c_stop(void);

/* spi — master mode, byte transfers; CS managed by the app via GPIO */
void    skink_spi_init(int32_t mode);      /* mode 0-3, clock/4       */
int32_t skink_spi_transfer(int32_t b);     /* received byte           */

/* pwm — Arduino analogWrite semantics: duty 0..255 clamped;
 * 0 drives LOW, 255 drives HIGH, in-between is 8-bit PWM */
void    skink_pwm_write(int32_t pin, int32_t duty);
void    skink_pwm_stop(int32_t pin);

/* irq — external interrupt capture. NO user code runs in interrupt
 * context: ISRs only record edge counts, microsecond timestamps, and
 * decoded quadrature positions; applications poll those records. */
int32_t skink_irq_attach(int32_t pin, int32_t mode);  /* 0 ok, -1 bad pin */
int32_t skink_irq_attach_quadrature(int32_t pin_a, int32_t pin_b);
void    skink_irq_detach(int32_t pin);
int64_t skink_irq_count(int32_t pin);        /* edges since attach      */
int64_t skink_irq_last_micros(int32_t pin);  /* last-edge timestamp     */
int64_t skink_irq_position(int32_t pin);     /* quadrature position     */

/* ------------------------------------------------------------------ */
/* platform hooks — implemented by each arch, used by the core.        */
/* Not normally called by generated code directly.                     */
/* ------------------------------------------------------------------ */

/* Emit one raw output byte (stdout on host, UART0 TX on AVR). */
void  skink_out_byte(uint8_t b);
/* Raw memory allocation backing the RC layer; never returns NULL
 * for a request the platform can satisfy (the core panics otherwise). */
void *skink_platform_alloc(size_t n);
/* Raw memory free backing the RC layer; may be a no-op. */
void  skink_platform_free(void *p);
/* Stop the world after a panic; never returns. */
void  skink_platform_halt(void) __attribute__((noreturn));

/* ------------------------------------------------------------------ */
/* forward-looking ABI (slices / maps / ARC) — declarations only,      */
/* intentionally NOT implemented yet.                                  */
/* ------------------------------------------------------------------ */

/* Length/capacity slice header for the future slice ABI. */
typedef struct {
    void   *data;
    int32_t len;
    int32_t cap;
    int32_t esz;   /* element size in bytes */
} SkinkSlice;

#endif /* SKINK_RT_H */
