# baby-skink runtime architecture

The runtime is split so board support can be added without rewriting the
portable core:

```text
runtime/include/skink_rt.h   C ABI contract used by generated code
runtime/core/                portable strings, printing, panic, RC allocation
runtime/arch/avr/            AVR GPIO, UART, timing, ADC, PWM, I2C, SPI,
                           external interrupts, platform memory/halt
runtime/board/               per-board initialization for Uno/Nano/Mega2560
```

Generated C includes only `skink_rt.h`. Board profiles select the runtime C
files explicitly, so unsupported runtime services are not linked by accident.

## Strings

`SkinkStr` is a length-carrying value:

```c
typedef struct {
    const char *p;
    int32_t n;
    uint8_t own;
} SkinkStr;
```

A negative length means the payload resides in AVR program memory; the length
magnitude is `-n`. All access must go through `skink_str_peek`, which performs
the RAM/program-memory distinction. Do not dereference `p` directly in portable
runtime code. `own` is the ownership tag: it is nonzero only when `p` refers to
an RC allocation owned by this `SkinkStr` value. Literals and flash strings are
borrowed (`own == 0`), so generic retain/release helpers can safely be applied
to every string value without a host-style pointer registry.

The representation supports embedded NUL bytes because the length is explicit.

## Platform hooks

Portable core code is written above four hooks implemented by an architecture
or host runtime:

```c
void  skink_out_byte(uint8_t b);
void *skink_platform_alloc(size_t n);
void  skink_platform_free(void *p);
void  skink_platform_halt(void);
```

The host implementation writes to stdout and uses malloc/free. The AVR
implementation writes to UART0 and currently uses the avr-libc heap. Panic
output is byte-oriented so it does not depend on stdio or floating-point
printf support.

## Board initialization

Generated entry code performs this order:

1. `skink_board_init()`;
2. `skink_init_globals()`;
3. the Skink entry function (`main_skink`).

Board initialization currently starts timer0, initializes UART0 at 115200 baud,
configures the onboard LED pin, and enables interrupts on Arduino AVR boards.

## Memory/reference-counting state

Every dynamic allocation goes through `skink_rc_alloc`. The allocation has a
small header containing a reference count and size. Generated code now inserts
retain/release operations for the supported ownership domain: strings, structs
containing strings, and `errors.Error` values. Hoisted producer temporaries are
currently scope-owned rather than statement-owned, so memory may be reclaimed
later than the hosted compiler's finest possible lifetime, but ownership should
remain balanced across nested blocks, returns, `break`, and `continue`.

The remaining memory limitations are tied to unsupported language features
rather than deliberately missing ARC operations: slices, maps, closures,
threads/channels are not part of the emitter yet. Multi-return values are
represented as synthesized C99 structs and use the same deep ownership helpers
as user structs.
Loop headers are lowered as explicit per-iteration condition/post blocks so
owned producers there follow normal iteration semantics. `skink_rc_live` is a
host-test leak oracle used by the regression harness.

## AVR drivers

- GPIO uses Arduino-style logical pin numbers with per-MCU port tables for
  ATmega328P and ATmega2560.
- UART0 uses polled TX and an interrupt-driven static RX ring. Newline output
  is transmitted as CR/LF.
- Timing uses timer0 with prescaler 64 in fast PWM mode — the overflow period
  is identical to normal mode, so the time base is undisturbed while the
  OC0A/OC0B compare outputs remain available for PWM, matching the Arduino
  core's arrangement. Supported exact clocks are currently 16 MHz and 8 MHz;
  other clocks fail at compile time.
- ADC performs blocking single-ended 10-bit conversions referenced to AVcc.
  Initialization is lazy on first read so firmware that never samples pays
  nothing; the /128 prescaler keeps the ADC clock inside the accuracy range
  at both supported CPU speeds. On the ATmega2560 channels 8-15 are selected
  through the MUX5 bit in ADCSRB.
- PWM implements Arduino analogWrite semantics (duty 0..255, where 0 is a
  constant LOW and 255 a constant HIGH) using per-MCU pin tables mapping
  logical pins to (timer, channel) pairs. Timer0 stays owned by the time
  base; other timers are configured lazily on first use in 8-bit
  phase-correct mode with prescaler 64 (~490 Hz at 16 MHz), matching Arduino
  frequencies. Duty values outside the range clamp rather than wrap, and
  non-PWM pins are ignored rather than corrupting unrelated timer registers.
- I2C (TWI) is a blocking polled master with byte primitives. Hardware
  status codes are checked after every bus step and surfaced as negative
  int results; a failed START releases the bus with STOP before reporting,
  so the bus is never silently left in an undefined state. Both supported
  MCUs share the same TWI register interface, so one implementation serves
  both.
- SPI is a blocking master at clock/4 in the requested clock mode. The
  hardware SS pin is configured as an output at init — an AVR master
  silently drops out of master mode if SS is low while configured as an
  input — but slave selection itself is deliberately left to the
  application through the GPIO driver, because many devices need CS held
  across several transfers.
- External interrupts use the INTn lines (INT0/INT1 on the 328P; INT0-5
  exposed on the Mega) under a strict capture-only design: no user code
  runs in interrupt context. The ISRs increment per-line edge counters,
  record microsecond timestamps through the ISR-safe `skink_micros`, and
  decode quadrature transitions through a 16-entry state table — all a few
  dozen cycles. Shared multi-byte state is volatile and read under
  save-SREG/cli/restore critical sections, correct even when the caller
  itself runs with interrupts disabled. Quadrature pairs share exactly one
  decode state and position counter on the lower-numbered pin's line, so
  both channel ISRs advance a single consistent decode; `position` accepts
  either pin of the pair and resolves the accumulation line itself.
- Allocation failure and malformed internal RC operations panic and halt the
  CPU rather than continuing with corrupt state.

The AVR runtime has been warning-checked with `-Wall -Wextra -Werror` for both
ATmega328P and ATmega2560 in the development environment, but it still needs
simulator and hardware-in-loop tests.

## Host runtime

The host target is a semantic smoke-test target, not a full hosted-Skink
replacement. It implements output, timing, allocation, and panic. Although it
contains small GPIO/UART stub translation units for linker experiments, the
host board profile advertises no GPIO or UART peripherals, so `mcu/gpio` and
`mcu/uart` imports are compile-time errors on host. It does not currently
implement threading even though the profile uses `threads = true` as a
language-capability development gate.
