# baby-skink language support matrix

This file is the conservative contract for what the current C99 backend
implements. If a construct is not listed as supported, assume it is rejected.
The intended failure mode is always a source-positioned compile-time
diagnostic, never silent placeholder code.

The backend is still a tracer compiler. Reuse of the canonical Skink resolver
and checker means syntax/type errors are the real Skink diagnostics, but C
lowering coverage is deliberately smaller than the hosted LLVM backend.

## Currently supported

### Declarations and types

- `module` and `import` declarations;
- ordinary non-generic functions with zero, one, or multiple return values;
- `extern` function declarations;
- payload-free enums, lowered to owner-qualified integer constants;
- non-generic structs, including empty structs (represented in C99 with one
  private dummy byte), dependency ordering for by-value nested structs, and
  ordinary instance methods with value or pointer receivers;
- integer constants and constant blocks, including exact wide negative-edge
  spellings where the canonical frontend preserves the source literal;
- type aliases to types otherwise supported by the backend;
- global variables with runtime initialization in resolved declaration order;
- cross-module constants, enum variants, mutable globals, type aliases,
  struct types, and functions through qualified module names;
- scalar built-in types:
  - signed and unsigned integer types,
  - `byte`,
  - `float`/`float32`/`float64` subject to target object format support,
  - `bool`,
  - `string`;
- pointers at the type level only in limited forms; pointer operators are not
  yet part of the supported expression subset.

### Statements

- local variable declarations, including multi-value destructuring declarations;
- single-target assignment, including compound arithmetic/bitwise assignment;
- scalar blank-target assignment (`_ = value`), which evaluates the value for
  effects without creating an owning target;
- tuple assignment/destructuring, including simultaneous swaps and `_` targets;
- `return` with zero, one, or multiple values, including bare returns in void
  functions, `nil` as `errors.Error`, and multi-return passthrough;
- expression statements;
- blocks;
- `if`/`else`, including if-init forms;
- C-style `for` loops;
- condition-only and infinite `for` loops;
- `while`;
- `until`, lowered as an inverted-condition loop;
- `break` and `continue`;
- `switch` with integer, bool, string, or payload-free-enum subjects, including
  dynamic case expressions. Skink no-fallthrough semantics are preserved with
  an explicit break-target lowering that also keeps `continue` attached to the
  enclosing loop.

### Expressions

- integer, float, string, bool, and nil literals;
- exact integer literal spelling/base handling within 64-bit ranges;
- identifiers for locals, globals, integer constants, enum variants, and
  callable names;
- parentheses;
- unary `+`, `-`, `!`, `~`;
- arithmetic, comparison, bitwise, shift, and logical operators for supported
  scalar types;
- string concatenation and string equality/inequality through runtime helpers;
- calls to supported ordinary functions and externs;
- `?` error propagation for supported multi-return callees whose final value
  is `errors.Error` (see the precise limits below);
- one-argument numeric/simple-enum conversions;
- struct literals, including empty struct literals, and struct field access;
- standalone tuple expressions and tuple destructuring;
- `errors.Error`/nil equality in either operand order;
- qualified module constants, enum variants, globals, functions, and types when
  the referenced module is itself inside the supported subset.

### Runtime-mapped operations

The emitter maps a small no-std surface directly to the runtime ABI:

- `print`/`println` for strings, booleans, and integer types, including
  multi-argument sequencing and zero-argument newline forms;
- `io.Print`, `io.PrintLine`, `io.PrintErrorLine`;
- `io.Itoa`, `io.Itoa64`;
- `str.Len`, `str.Concat`, `str.Substr`;
- `len` for strings;
- `panic` for strings;
- basic `errors.New` and `errors.None` representation, plus `Error()` access
  to the error message.

`io.PrintErrorLine` currently shares the board console with normal output;
on microcontrollers there is not yet a separate stderr stream.

### Peripheral modules

The `mcu/*` library overlay modules are ordinary Skink code calling `extern`
runtime hooks, so they are supported wherever the board metadata advertises
the peripheral — and compile-time errors everywhere else:

- `mcu/gpio`: digital I/O with Arduino logical pin numbering. Literal pins
  are validated against the board's `gpio_count` at compile time.
- `mcu/uart`: UART0 serial — polled TX, interrupt-driven RX ring,
  non-blocking `ReadByte` returning `-1` when empty.
- `mcu/timer`: busy-wait delays and interrupt-driven `Millis`/`Micros`
  timestamps (16 MHz and 8 MHz clocks only).
- `mcu/adc`: blocking 10-bit single-ended conversions referenced to AVcc.
  Literal channels are validated against the board's `adc_channels` at
  compile time.
- `mcu/pwm`: Arduino-compatible `analogWrite` semantics (duty 0..255) on the
  board's PWM-capable pins. Literal pins are validated against the board's
  `pwm_pins` table at compile time.
- `mcu/i2c`: blocking TWI master with byte primitives — `Start`/`WriteByte`/
  `ReadByte`/`Stop` — covering arbitrary bus transactions.
- `mcu/spi`: blocking SPI master with full-duplex byte transfers; chip
  select is managed by the application through `mcu/gpio`.
- `mcu/irq`: external-interrupt capture through a polling API — edge
  counting, microsecond edge timestamps, and full 4x quadrature decoding.
  No user code runs in interrupt context; ISRs only record state. Literal
  pins are validated against the board's `external_interrupts` table at
  compile time, and identical literal quadrature pin pairs are rejected.

Buffer-oriented APIs (transferring whole strings or slices in one call) are
deliberately absent until arrays/slices land; byte-oriented loops express
the same transactions today.

### Multi-return and error-propagation limits

Structural multi-return values are emitted as C99 aggregate structs. Multiple
result types are deduplicated by shape, so a tuple returned by one function can
be passed through or destructured by another. Owned tuple elements use the same
reference-counted copy/release rules as structs.

`?` accepts callees returning two or more values as long as the final value
is `errors.Error`. For a callee returning more than two values, the `?`
expression itself is a tuple of the non-error values and can be destructured
in the usual way. The enclosing function may return either `errors.Error`
alone or a multi-value result whose final value is `errors.Error`.

## Capability-gated but not yet implemented

These constructs produce a capability diagnostic on boards without
`threads = true` (including Uno/Nano/Mega2560):

- `spawn`;
- `async`/`await`;
- channel types, channel send/receive, `close`, and `make(chan)`;
- `select`.

On a board that advertises `threads`, they still fail as unimplemented until
the backend and runtime provide a real implementation. Capability approval is
a gate, not evidence of implementation.

## Currently rejected

The following are hard compile-time errors in the C emitter:

- generics/templates and monomorphized generic declarations;
- static methods, generic methods, extern methods, method values, and indirect
  method dispatch;
- closures, function literals, indirect calls, and function values;
- bodyless non-extern function or method declarations (an empty block is a
  valid empty implementation; missing braces are not);
- the built-in `error` interface and universal `any` type;
- arrays, slices, indexing, slicing, and array literals;
- maps, sets, and their literals;
- `make` other than detecting channel construction for diagnostics;
- `match` statements/expressions;
- string `+=` (the emitter has concatenating move-assignment lowering ready,
  but the canonical checker currently restricts `+=` to numeric operands, so
  no source program can reach it);
- if expressions;
- string interpolation;
- ranges, spread, and from-end indexing;
- `sizeof` and `alignof`;
- `defer`;
- type embedding, rulesets, services, and embed declarations;
- hosted standard-library modules outside the baby-skink no-std overlay on
  `no_std` targets.

This list is not exhaustive: the dispatcher rejects unknown/unhandled AST
kinds by default.

## Memory-management status

The runtime has a tagged reference-counted string representation and the C
emitter inserts retain/release operations for the supported ownership domain:
strings, structs containing strings, and `errors.Error` values. This covers
locals, globals, parameters, returns, assignments, struct literals/copies,
nested blocks, `break`, `continue`, and `return`. Host regression tests use
`skink_rc_live()` as a leak oracle.

The implementation is deliberately conservative: owned producer temporaries are
scope-owned rather than statement-owned, so reclamation can happen later than
optimal. Ownership for future reference-containing constructs (slices, maps,
closures, and channels) must be designed with those
features rather than silently approximated. Multi-return aggregates already
participate in the same deep retain/release model.

## Strictness rule

When new constructs are added, the implementation must either:

1. preserve Skink semantics and add regression tests, or
2. remain a compile-time diagnostic.

A partial implementation that silently changes evaluation order, ownership,
integer width, control flow, or hardware behavior is worse than a diagnostic.
