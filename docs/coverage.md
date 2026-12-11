# baby-skink test coverage

This document describes how coverage is measured, what the current numbers
mean, and — most importantly — which uncovered lines are intentional. The
goal is "as close to 100% as possible" for code that can execute, not a
cosmetic 100% that requires deleting defensive diagnostics.

## Measuring

```bash
make coverage
```

This performs two instrumented runs:

- `SKINK_COV=1 bash tests/unit.sh` compiles every `pkg/*_test.skink` suite
  into one coverage-instrumented driver using the canonical compiler's
  `-cov` mode. The LCOV report is written to
  `.baby-skink/coverage/baby-skink-lcov.info`. Instrumentation is slow
  (many minutes) because the canonical compiler currently instruments the
  complete checker/emitter dependency graph.
- `RT_COV=1 bash tests/runtime.sh` compiles the host C runtime tests with
  gcov flags and writes `.gcov` files plus `gcov-summary.txt` under
  `.baby-skink/coverage/runtime/`.

## How to read the numbers

The compiler LCOV report covers production `pkg/*.skink` files, the test
files themselves, and the canonical frontend dependencies in
`../../skink/std/`. Only the production files are meaningful quality gates.

Current production-file line coverage (2026-12-11 measurement):

| file | line coverage |
| --- | --- |
| `pkg/board.skink` | 100% (154/154) |
| `pkg/boardtoml.skink` | 99.7% (314/315) |
| `pkg/diagnostics.skink` | 100% (8/8) |
| `pkg/frontend.skink` | 100% (10/10) |
| `pkg/simrun.skink` | 100% (177/177) |
| `pkg/toolchain.skink` | 100% (48/48) |
| `pkg/emit_c.skink` | 99.8% (2177/2181) |
| `pkg/babyhome.skink` | 93.8% (30/32) |

`pkg/version.skink` is also production code, but it contains only one
compile-time constant declaration and therefore produces no executable lines
in the LCOV report; it is not meaningful as a coverage percentage.

Test files may show under 100% because negative-path test helpers contain
branches that only execute when a test itself is broken (for example the
failure-reporting paths of `loadOrFail`). That is expected and correct.
Canonical `std/` dependencies appear in the aggregate report but are covered
by the canonical Skink suite, not by baby-skink; their partial numbers here
are an artifact of sharing one instrumentation run.

The runtime gcov report shows 100% line coverage for the production core
(`skink_str.c`, `skink_print.c`, `skink_mem.c`, `skink_panic.c`, `host.c`).
Branch coverage below 100% in those files is dominated by defensive
impossibilities (e.g. allocation failure inside `realloc` growth) and in the
test harness itself, neither of which is a product gap.

The AVR drivers (`avr_gpio.c`, `avr_uart.c`, `avr_time.c`, `avr_adc.c`,
`avr_pwm.c`, `avr_i2c.c`, `avr_spi.c`, `avr_irq.c`) cannot execute on the host and so
carry no gcov-style line-coverage measurement. Their test evidence is now
three-layered:

1. warning-free `-Wall -Wextra -Werror` cross-compilation for both
   ATmega328P and ATmega2560 in the harness — every driver linked into
   one image — plus register-level review against the datasheets;
2. behavioral execution evidence through the simavr-backed simulator
   (`docs/simulator.md`): the `tests/sim/` scripted tests execute real
   compiled firmware and verify UART protocol bytes, external-interrupt
   capture and debounce timing, quadrature decode direction and count
   (on BOTH the 328P and the 2560, exercising their different interrupt
   pin mappings), ADC conversion against the 5V reference, PWM waveform
   period/start/stop, reactive trigger/echo patterns, and digital pin
   timing — all exact, because virtual time is deterministic;
3. for the I2C/SPI bus drivers, compile-time and review evidence only:
   simavr models the buses but no peripheral devices are attached, so
   meaningful behavioral testing of `avr_i2c.c`/`avr_spi.c` still
   requires hardware-in-loop.

## The seven intentional uncovered lines

Exactly seven production lines are uncovered (four in the emitter, the
two readlink-cleanup lines, and one unreachable trailing return), and
each is intentional:

1. `pkg/babyhome.skink:54-55` — the `readlink("/proc/self/exe")` failure
   cleanup. There is no portable way to make readlink of the process's own
   exe symlink fail on a Linux test host, and the non-Linux fallback policy
   is tested separately through `rootFrom`.
2. `pkg/emit_c.skink:1891` and `:1922` — the qualified-name constant/global
   fallbacks in `emitField`. A field access always flattens to a dotted
   name, and `localQualifiedName` never rewrites an already-dotted name to a
   different key, so the qualified fallback cannot differ from the primary
   lookup that just ran. The lines remain as defensive ordering only.
3. `pkg/emit_c.skink:2024` — the empty-tuple `fields = "0"` initializer.
   Tuple types require at least two elements, so a tuple expression with a
   valid type never reaches the empty-fields branch; invalid types are
   diagnosed before it.
4. `pkg/emit_c.skink:2550` — the empty-element-type skip in multi-value
   declarations. A tuple element whose type fails lowering is diagnosed by
   `tupleCTypeFromChecker` before destructuring begins; the skip only
   prevents cascade output if corrupted metadata ever reaches the emitter.
5. `pkg/boardtoml.skink:553` — the trailing `return n` in `ArrayCount`
   after the unbounded `for` loop. The loop can only exit through the
   inner `return n` once entries stop appearing, so the trailing return
   exists purely because Skink requires a return on every path.

## Intentional uncovered paths in pkg/emit_c.skink

The emitter's remaining uncovered lines fall into these classes. Before
adding any test, classify the target line into one of them; classes 1-2
should not be forced through artificial production behavior.

1. **Mutually exclusive fallback pairs.** Some helpers carry a final
   fallback return that is unreachable when every input kind is already
   handled, but must exist because Skink requires a return on every path.
   Example: fallthrough returns after exhaustive kind dispatch.

2. **Internal invariant violations the canonical frontend cannot produce.**
   Several malformed-AST guards fire only if the resolver/checker hands the
   emitter a corrupted tree (missing types, void tuple elements, wrong arity
   invariants). The direct internal tests in `pkg/emit_c_test.skink`
   (`TestInternal*`) construct these states deliberately; anything still
   uncovered after those tests is unreachable even by construction because
   an earlier guard diagnoses first.

3. **Feature-rejection diagnostics whose features are tested through real
   source.** Every unsupported-construct branch is covered by the
   compilefail corpus; a line remaining uncovered here is a bug in the test
   plan, not an intentional gap.

4. **Hardware/toolchain paths requiring a cross-compiler or device.** AVR
   flashing and hardware-in-loop paths are exercised only when the tools or
   `SKINK_HIL_PORT` devices exist. The harness skips rather than fails on
   hosts without them, so those lines fluctuate with the machine.

## Adding coverage

The preferred order for new coverage is:

1. a real-source positive fixture under `tests/language/` or negative
   fixture under `tests/compilefail/` (these pin user-visible behavior);
2. a harness check in `tests/harness.sh` for end-to-end behavior;
3. a direct internal test in `pkg/*_test.skink` only for states the
   frontend cannot produce (malformed ASTs, corrupted metadata, defensive
   fallbacks).

Do not weaken a diagnostic, delete a defensive branch, or contort production
code purely to raise the percentage.
