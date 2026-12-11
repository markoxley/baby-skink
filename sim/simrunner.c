/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    sim/simrunner.c
 * Purpose: simavr-backed simulation runner for baby-skink: loads a
 *          firmware Intel HEX image into a virtual AVR, wires the UART
 *          to stdout, executes a line-based stimulus script (pin/ADC/
 *          UART injection, quadrature waveforms, reactive echo rules),
 *          and records a timestamped event log for the compiler driver
 *          to evaluate test expectations against.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Design notes:
 *
 * - The runner is deliberately dumb. It understands a tiny line-based
 *   instruction protocol (see README in docs/simulator.md) and nothing
 *   about TOML, expectations, or Skink — baby-skink owns all of that.
 *   This keeps the C small enough to audit in one sitting.
 *
 * - All timing is virtual: avr->cycle counts CPU cycles at the
 *   configured frequency, so results are exactly reproducible. There is
 *   deliberately no wall-clock pacing; interactive use is responsive
 *   enough because simulation outruns real time by orders of magnitude.
 *
 * - UART output is written raw to stdout, unbuffered — in interactive
 *   use it behaves like a serial monitor — while the structured event
 *   log goes to a separate file (or stderr) so the two never interleave.
 *
 * - Quadrature stimuli and reactive pulse rules are expanded/registered
 *   at script load; the run loop itself only knows about timestamped
 *   events and cycle timers.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>

#include "sim_avr.h"
#include "sim_hex.h"
#include "avr_uart.h"
#include "avr_ioport.h"
#include "avr_adc.h"
#include "sim_cycle_timers.h"

/* ------------------------------------------------------------------ */
/* logical pin map: mirrors the tables in runtime/arch/avr/avr_gpio.c */
/* ------------------------------------------------------------------ */

typedef struct {
    char port;      /* avr-libc port letter: 'B', 'C', ...            */
    uint8_t bit;    /* bit within the port                            */
} PinMap;

/* ATmega328p (Uno/Nano): pins 0-7 = PD0-7, 8-13 = PB0-5, A0-A5 = PC0-5 */
static const PinMap pins_328p[] = {
    {'D',0},{'D',1},{'D',2},{'D',3},{'D',4},{'D',5},{'D',6},{'D',7},
    {'B',0},{'B',1},{'B',2},{'B',3},{'B',4},{'B',5},
    {'C',0},{'C',1},{'C',2},{'C',3},{'C',4},{'C',5},
};

/* ATmega2560 (Arduino Mega): full 70-pin map, see avr_gpio.c */
static const PinMap pins_2560[] = {
    {'E',0},{'E',1},{'E',4},{'E',5},{'G',5},{'E',3},{'H',3},{'H',4},  /* 0-7   */
    {'H',5},{'H',6},{'B',4},{'B',5},{'B',6},{'B',7},{'J',1},{'J',0},  /* 8-15  */
    {'H',1},{'H',0},{'D',3},{'D',2},{'D',1},{'D',0},{'A',0},{'A',1},  /* 16-23 */
    {'A',2},{'A',3},{'A',4},{'A',5},{'A',6},{'A',7},{'C',7},{'C',6},  /* 24-31 */
    {'C',5},{'C',4},{'C',3},{'C',2},{'C',1},{'C',0},{'D',7},{'G',2},  /* 32-39 */
    {'G',1},{'G',0},{'L',7},{'L',6},{'L',5},{'L',4},{'L',3},{'L',2},  /* 40-47 */
    {'L',1},{'L',0},{'B',3},{'B',2},{'B',1},{'B',0},                  /* 48-53 */
    {'F',0},{'F',1},{'F',2},{'F',3},{'F',4},{'F',5},{'F',6},{'F',7},  /* A0-7  */
    {'K',0},{'K',1},{'K',2},{'K',3},{'K',4},{'K',5},{'K',6},{'K',7},  /* A8-15 */
};

#define MAX_PINS 70

/* ------------------------------------------------------------------ */
/* event log + virtual clock                                          */
/* ------------------------------------------------------------------ */

static avr_t *g_avr = NULL;
static FILE *g_log = NULL;
static uint32_t g_freq = 16000000;

/* microseconds of virtual time since boot */
static uint64_t now_us(void) {
    if (!g_avr || g_freq == 0) return 0;
    return (uint64_t)((g_avr->cycle * 1000000ULL) / g_freq);
}

static void log_event(const char *fmt, ...) {
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

/* ------------------------------------------------------------------ */
/* pin state tracking                                                 */
/* ------------------------------------------------------------------ */

static const PinMap *g_pins = pins_328p;
static int g_num_pins = 20;
static uint8_t g_pin_state[MAX_PINS];     /* last seen level          */
static uint8_t g_pin_driven[MAX_PINS];    /* script drives this pin   */
static avr_irq_t *g_pin_irq[MAX_PINS];    /* cache for raising inputs */

/* ------------------------------------------------------------------ */
/* stimulus events                                                    */
/* ------------------------------------------------------------------ */

typedef enum {
    EV_PIN, EV_UART, EV_ADC
} EvKind;

typedef struct {
    uint64_t at_us;
    EvKind kind;
    int a;          /* pin / byte / channel       */
    int b;          /* value                      */
} Event;

#define MAX_EVENTS 4096
static Event g_events[MAX_EVENTS];
static int g_num_events = 0;
static int g_next_event = 0;
static uint64_t g_runfor_us = 0;

static void add_event(uint64_t at, EvKind kind, int a, int b) {
    if (g_num_events >= MAX_EVENTS) {
        fprintf(stderr, "simrunner: too many events (max %d)\n", MAX_EVENTS);
        exit(2);
    }
    g_events[g_num_events].at_us = at;
    g_events[g_num_events].kind = kind;
    g_events[g_num_events].a = a;
    g_events[g_num_events].b = b;
    g_num_events++;
}

/* insertion sort — scripts are small, correctness beats cleverness */
static void sort_events(void) {
    int i, j;
    for (i = 1; i < g_num_events; i++) {
        Event e = g_events[i];
        for (j = i - 1; j >= 0 && g_events[j].at_us > e.at_us; j--)
            g_events[j + 1] = g_events[j];
        g_events[j + 1] = e;
    }
}

/* ------------------------------------------------------------------ */
/* reactive rules: on pin P edge, pulse Q after delay for width       */
/* ------------------------------------------------------------------ */

typedef struct {
    int trig_pin;
    int trig_edge;      /* 1 = rise, 0 = fall         */
    int out_pin;
    int pulse_level;    /* level during pulse         */
    uint64_t width_us;
    uint64_t delay_us;
} Rule;

#define MAX_RULES 64
static Rule g_rules[MAX_RULES];
static int g_num_rules = 0;

/* pending one-shot timed actions created by reactive rules */
typedef struct {
    uint64_t at_us;
    int pin;
    int value;
    int used;
} Pending;

#define MAX_PENDING 256
static Pending g_pending[MAX_PENDING];

static void drive_pin(int pin, int value);

/* ------------------------------------------------------------------ */
/* UART wiring                                                        */
/* ------------------------------------------------------------------ */

static void uart_out_hook(avr_irq_t *irq, uint32_t value, void *param) {
    (void)irq; (void)param;
    int byte = value & 0xff;
    fputc(byte, stdout);
    fflush(stdout);
    log_event("uart %lu %d", (unsigned long)now_us(), byte);
}

/* ------------------------------------------------------------------ */
/* pin monitoring                                                     */
/* ------------------------------------------------------------------ */

/* notification fired when a pin's level changes for any reason. Output
 * transitions driven by the firmware are logged as evidence; pins the
 * script itself drives are excluded (their changes are inputs, not
 * firmware behavior, and logging them would only obscure the signal). */
static void pin_watch_hook(avr_irq_t *irq, uint32_t value, void *param) {
    (void)irq;
    int pin = (int)(intptr_t)param;
    int v = value ? 1 : 0;
    if (pin < 0 || pin >= g_num_pins) return;
    if (g_pin_state[pin] == (uint8_t)v) return;
    g_pin_state[pin] = (uint8_t)v;
    if (!g_pin_driven[pin]) {
        log_event("pin %d %d %lu", pin, v, (unsigned long)now_us());
    }
    /* reactive rules trigger on both driven and firmware-driven edges */
    for (int i = 0; i < g_num_rules; i++) {
        Rule *r = &g_rules[i];
        if (r->trig_pin == pin && r->trig_edge == v) {
            uint64_t t0 = now_us() + r->delay_us;
            for (int k = 0; k < MAX_PENDING; k++) {
                if (!g_pending[k].used) {
                    g_pending[k].used = 1;
                    g_pending[k].at_us = t0;
                    g_pending[k].pin = r->out_pin;
                    g_pending[k].value = r->pulse_level;
                    break;
                }
            }
            for (int k = 0; k < MAX_PENDING; k++) {
                if (!g_pending[k].used) {
                    g_pending[k].used = 1;
                    g_pending[k].at_us = t0 + r->width_us;
                    g_pending[k].pin = r->out_pin;
                    g_pending[k].value = !r->pulse_level;
                    break;
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* stimulus application                                               */
/* ------------------------------------------------------------------ */

static void drive_pin(int pin, int value) {
    if (pin < 0 || pin >= g_num_pins) return;
    if (!g_pin_irq[pin]) {
        g_pin_irq[pin] = avr_io_getirq(g_avr,
            AVR_IOCTL_IOPORT_GETIRQ(g_pins[pin].port), g_pins[pin].bit);
    }
    if (g_pin_irq[pin]) {
        g_pin_driven[pin] = 1;
        avr_raise_irq(g_pin_irq[pin], value ? 1 : 0);
    }
}

static void inject_uart(int byte) {
    avr_irq_t *irq = avr_io_getirq(g_avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_INPUT);
    if (irq) avr_raise_irq(irq, byte & 0xff);
}

static void set_adc(int channel, int millivolts) {
    avr_irq_t *irq = avr_io_getirq(g_avr, AVR_IOCTL_ADC_GETIRQ, ADC_IRQ_ADC0 + channel);
    if (irq) avr_raise_irq(irq, millivolts);
}

static void apply_event(Event *e) {
    switch (e->kind) {
    case EV_PIN:  drive_pin(e->a, e->b); break;
    case EV_UART: inject_uart(e->a); break;
    case EV_ADC:  set_adc(e->a, e->b); break;
    }
}

/* ------------------------------------------------------------------ */
/* script parsing                                                     */
/* ------------------------------------------------------------------ */

/* expand one quadrature encoder stimulus into raw pin events. Each step
 * is a full 4-edge cycle; cw means A leads B. Times are quarter-period
 * offsets, so the waveform is correct overlapping quadrature. */
static void expand_quadrature(uint64_t at, int pinA, int pinB, int steps,
                              uint64_t period, int cw) {
    uint64_t q = period / 4;
    if (q == 0) q = 1;
    /* edges within one cycle, as (offset index, pin selector, value).
     * Encoder lines idle HIGH because the runtime attaches with pull-ups
     * enabled, so a correct cycle must START with a falling edge — a
     * leading rise would be a no-op against the already-high line and the
     * whole decode would skew. Verified against the decode table: from
     * AB=11 the sequence A-fall, B-fall, A-rise, B-rise steps the table
     * +1 four times in one direction and -1 four in the other. */
    static const struct { int off; int pin_sel; int val; } pat_cw[4] = {
        {0, 0, 0}, {1, 1, 0}, {2, 0, 1}, {3, 1, 1}
    };
    for (int s = 0; s < steps; s++) {
        for (int e = 0; e < 4; e++) {
            int sel = pat_cw[e].pin_sel;
            int pin;
            if (cw) {
                pin = sel == 0 ? pinA : pinB;
            } else {
                pin = sel == 0 ? pinB : pinA;
            }
            add_event(at + (uint64_t)s * period + (uint64_t)pat_cw[e].off * q,
                      EV_PIN, pin, pat_cw[e].val);
        }
    }
}

static void parse_script(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "simrunner: cannot open script '%s'\n", path);
        exit(2);
    }
    char line[256];
    int lineno = 0;
    while (fgets(line, sizeof(line), f)) {
        lineno++;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == '\0') continue;

        if (strncmp(p, "at ", 3) == 0) {
            unsigned long at;
            char what[32];
            if (sscanf(p, "at %lu %31s", &at, what) != 2) goto bad;
            if (strcmp(what, "pin") == 0) {
                int pin, val;
                if (sscanf(p, "at %lu pin %d %d", &at, &pin, &val) != 3) goto bad;
                add_event(at, EV_PIN, pin, val);
            } else if (strcmp(what, "uart") == 0) {
                int byte;
                if (sscanf(p, "at %lu uart %d", &at, &byte) != 2) goto bad;
                add_event(at, EV_UART, byte, 0);
            } else if (strcmp(what, "adc") == 0) {
                int ch, mv;
                if (sscanf(p, "at %lu adc %d %d", &at, &ch, &mv) != 3) goto bad;
                add_event(at, EV_ADC, ch, mv);
            } else if (strcmp(what, "quad") == 0) {
                int a, b, steps;
                unsigned long period;
                char dir[8];
                if (sscanf(p, "at %lu quad %d %d %d %lu %7s", &at, &a, &b,
                           &steps, &period, dir) != 6) goto bad;
                expand_quadrature(at, a, b, steps, period,
                                  strcmp(dir, "cw") == 0);
            } else {
                goto bad;
            }
        } else if (strncmp(p, "on ", 3) == 0) {
            int tp, op;
            unsigned long width, delay;
            char edge[8], hl[8];
            if (sscanf(p, "on pin %d %7s pulse %d %7s %lu after %lu",
                       &tp, edge, &op, hl, &width, &delay) != 6) goto bad;
            if (g_num_rules >= MAX_RULES) {
                fprintf(stderr, "simrunner: too many rules\n");
                exit(2);
            }
            Rule *r = &g_rules[g_num_rules++];
            r->trig_pin = tp;
            r->trig_edge = strcmp(edge, "rise") == 0 ? 1 : 0;
            r->out_pin = op;
            r->pulse_level = strcmp(hl, "high") == 0 ? 1 : 0;
            r->width_us = width;
            r->delay_us = delay;
        } else if (strncmp(p, "runfor ", 7) == 0) {
            unsigned long t;
            if (sscanf(p, "runfor %lu", &t) != 1) goto bad;
            g_runfor_us = t;
        } else {
            goto bad;
        }
        continue;
bad:
        fprintf(stderr, "simrunner: script error at %s:%d: %s", path, lineno, line);
        exit(2);
    }
    fclose(f);
    sort_events();
}

/* ------------------------------------------------------------------ */
/* main simulation loop                                               */
/* ------------------------------------------------------------------ */

static volatile sig_atomic_t g_interrupted = 0;
static void on_sigint(int sig) { (void)sig; g_interrupted = 1; }

static void usage(const char *prog) {
    fprintf(stderr,
        "usage: %s --mcu <name> --freq <hz> --hex <firmware.hex> [options]\n"
        "  --script <file>   stimulus script (default: none, interactive)\n"
        "  --log <file>      event log output (default: none)\n"
        "  --runfor <us>     virtual time limit when no script is given\n"
        "  --interactive     forward stdin bytes to UART RX\n"
        "  --vcc <mv>        supply/AVcc millivolts (default 5000: classic\n"
        "                    Arduino boards are 5V parts and the ADC\n"
        "                    conversion is ratiometric to AVcc)\n",
        prog);
    exit(2);
}

int main(int argc, char *argv[]) {
    const char *mcu = NULL;
    const char *hexfile = NULL;
    const char *script = NULL;
    const char *logpath = NULL;
    int interactive = 0;
    uint32_t vcc = 5000;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--mcu") && i + 1 < argc) mcu = argv[++i];
        else if (!strcmp(argv[i], "--freq") && i + 1 < argc) g_freq = (uint32_t)atol(argv[++i]);
        else if (!strcmp(argv[i], "--hex") && i + 1 < argc) hexfile = argv[++i];
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) script = argv[++i];
        else if (!strcmp(argv[i], "--log") && i + 1 < argc) logpath = argv[++i];
        else if (!strcmp(argv[i], "--runfor") && i + 1 < argc) g_runfor_us = (uint64_t)atol(argv[++i]);
        else if (!strcmp(argv[i], "--interactive")) interactive = 1;
        else if (!strcmp(argv[i], "--vcc") && i + 1 < argc) vcc = (uint32_t)atol(argv[++i]);
        else usage(argv[0]);
    }
    if (!mcu || !hexfile || g_freq == 0) usage(argv[0]);

    /* pin table by MCU */
    if (strstr(mcu, "2560")) {
        g_pins = pins_2560;
        g_num_pins = 70;
    } else {
        g_pins = pins_328p;
        g_num_pins = 20;
    }

    if (script) parse_script(script);
    if (logpath) {
        g_log = fopen(logpath, "w");
        if (!g_log) {
            fprintf(stderr, "simrunner: cannot open log '%s'\n", logpath);
            return 2;
        }
    }

    /* load firmware — Intel HEX keeps this build free of any libelf
     * dependency, and HEX is baby-skink's primary artifact anyway */
    uint32_t boot_size = 0, boot_base = 0;
    uint8_t *boot = read_ihex_file(hexfile, &boot_size, &boot_base);
    if (!boot) {
        fprintf(stderr, "simrunner: cannot load '%s'\n", hexfile);
        return 2;
    }

    g_avr = avr_make_mcu_by_name(mcu);
    if (!g_avr) {
        fprintf(stderr, "simrunner: unknown mcu '%s'\n", mcu);
        free(boot);
        return 2;
    }
    g_avr->frequency = g_freq;
    g_avr->vcc = vcc;
    g_avr->avcc = vcc;
    g_avr->aref = vcc;
    avr_init(g_avr);
    memcpy(g_avr->flash + boot_base, boot, boot_size);
    free(boot);

    /* disable simavr's built-in colored console echo (on by default in
     * the UART flags): byte-exact output is this runner's own job */
    uint32_t uflags = AVR_UART_FLAG_POLL_SLEEP;
    avr_ioctl(g_avr, AVR_IOCTL_UART_SET_FLAGS('0'), &uflags);

    /* wire UART0 TX to stdout+log */
    avr_irq_t *uout = avr_io_getirq(g_avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUTPUT);
    if (uout) avr_irq_register_notify(uout, uart_out_hook, NULL);

    /* watch every pin for output transitions and rule triggers */
    for (int pin = 0; pin < g_num_pins; pin++) {
        avr_irq_t *irq = avr_io_getirq(g_avr,
            AVR_IOCTL_IOPORT_GETIRQ(g_pins[pin].port), g_pins[pin].bit);
        if (irq) avr_irq_register_notify(irq, pin_watch_hook, (void *)(intptr_t)pin);
    }

    int saved_stdin_fl = -1;
    if (interactive) {
        /* non-blocking stdin for interactive UART injection; the original
         * flags are restored on exit because the shell shares this fd and
         * would otherwise inherit non-blocking reads */
        saved_stdin_fl = fcntl(STDIN_FILENO, F_GETFL, 0);
        fcntl(STDIN_FILENO, F_SETFL, saved_stdin_fl | O_NONBLOCK);
    }

    signal(SIGINT, on_sigint);
    /* wall-clock safety: even a pathological firmware must not hang CI;
     * simulation typically runs far faster than real time, so 60s of
     * wall time is generous for any reasonable virtual budget */
    alarm(60);

    log_event("boot 0");

    uint64_t done_us = g_runfor_us;
    int state = cpu_Running;
    while (!g_interrupted) {
        uint64_t t = now_us();
        if (done_us && t >= done_us) break;

        /* apply due script events */
        while (g_next_event < g_num_events &&
               g_events[g_next_event].at_us <= t) {
            apply_event(&g_events[g_next_event]);
            g_next_event++;
        }
        /* apply due pending reactive actions */
        for (int k = 0; k < MAX_PENDING; k++) {
            if (g_pending[k].used && g_pending[k].at_us <= t) {
                drive_pin(g_pending[k].pin, g_pending[k].value);
                g_pending[k].used = 0;
            }
        }

        if (interactive) {
            struct pollfd pfd = { STDIN_FILENO, POLLIN, 0 };
            if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
                int ch = getchar();
                if (ch != EOF) inject_uart(ch);
            }
        }

        state = avr_run(g_avr);
        if (state == cpu_Crashed) {
            log_event("crash %lu", (unsigned long)now_us());
            break;
        }
        if (state == cpu_Done) {
            /* firmware parked itself (cli+sleep exit path): a graceful
             * end of execution, not a crash */
            break;
        }
    }

    log_event("done %lu", (unsigned long)now_us());
    avr_terminate(g_avr);
    if (g_log) fclose(g_log);
    if (saved_stdin_fl >= 0)
        fcntl(STDIN_FILENO, F_SETFL, saved_stdin_fl);
    return 0;
}
