# baby-skink — project notes

baby-skink is the MCU-targeting Skink compiler: it reuses the canonical
Skink resolver/checker, lowers checked programs to portable C99, and links
them with each board's direct vendor toolchain. Board support is
data-driven through TOML profiles under `boards/`.

## Build & test commands

- `make` / `make check` — typecheck (`skink -check`) and build the compiler.
  The Makefile pins `SKINK_ROOT`/`SKINK_HOME` to the canonical checkout at
  `../../skink`; use the make targets rather than invoking skink manually.
- `bash tests/unit.sh` — compiler-package unit suites (Skink, `std/testing`).
- `bash tests/runtime.sh` — host C runtime ABI tests.
- `bash tests/harness.sh` — full end-to-end harness (host runs, AVR artifacts,
  compile-fail fixtures). AVR tests skip cleanly when avr-gcc is absent.
- `make package` — test and build the current version under `dist/`
  without bumping, committing, or publishing. For a fast packaging-only iteration use
  `bash release.sh --no-publish --no-bump --skip-tests`.
- `make release` — bump `version.txt`/`pkg/version.skink`, run the full
  suite, commit the version and binary, and publish the archive through
  `gh`. Publishing requires a clean tracked/untracked source tree (ignored
  build outputs excepted) because resource directories are packaged
  wholesale; never run it merely to test packaging.
- `bash install.sh --archive <archive> --prefix <tmp> --no-shell-rc --no-deps`
  installs a local package for verification. The harness exercises this
  complete offline round trip, including an installed host compilation.
- `make coverage` — instrumented coverage measurement. **Slow: the canonical
  compiler instruments the full checker/emitter dependency graph, expect
  15+ minutes.** Never run coverage concurrently with any other test/build
  invocation — `tests/unit.sh`, `tests/harness.sh` and `make coverage` all
  compile through the same `pkg/__unit_tests_bin` output path, so concurrent
  runs corrupt each other. Harness first, then coverage, strictly in
  sequence. Killing a wrapper shell does not kill its compiler children —
  check for stray `skink`/`clang` processes before restarting.
- `.baby-skink/` is generated test/coverage scratch output and is deliberately
  untracked. Do not commit it; the release workflow requires generated files
  to remain invisible to the clean-tree preflight.

## Hard rules

- **Every behavior change ships with regression tests** and documentation
  updates. New tests should fail before the fix and pass after.
- **Nothing silently degrades**: unsupported constructs are source-positioned
  compile-time errors, never placeholder code. A board capability or
  peripheral key is a gate, not proof of implementation — do not advertise
  it in a profile until the backend/runtime exists.
- Generated C and the runtime must compile **warning-free under
  `-Wall -Wextra -Werror`** with avr-gcc for both ATmega328P and ATmega2560.
- New files need the standard copyright/purpose header (copy the shape from
  any existing source file), doc comments on exported functions/types.

## Architecture map

- `baby_skink.skink` — driver/CLI; `makeTarget` translates board profiles
  into `emit_c.Target`.
- `pkg/emit_c.skink` — the C99 emitter (the bulk of the compiler).
- `pkg/board*.skink` — TOML board-profile discovery/inheritance/validation.
- `home/std`, `home/mcu` — the no-std overlay library visible to firmware.
- `runtime/core` portable runtime, `runtime/arch/avr` AVR drivers,
  `runtime/board` per-board init. `runtime/include/skink_rt.h` is the ABI
  contract generated code compiles against.
- `docs/` — user-guide, boards, language-support, runtime, toolchains,
  coverage. Keep them in sync with every feature change.

## Peripheral-support checklist (learned adding ADC/I2C/SPI/PWM)

1. AVR driver(s) in `runtime/arch/avr/` guarded by `#ifdef __AVR__`, using
   direct register access for both MCUs (watch for register/bit divergences
   such as MUX5 in ADCSRB and the 2560's extra timers).
2. Overlay module in `home/mcu/` — ordinary Skink wrapping `extern` hooks;
   no emitter mapping needed unless compile-time literal validation applies.
3. Board metadata already lives in `[peripherals]` (`adc_channels`,
   `pwm_pins`, `spi_count`, `i2c_count`); `Target` fields are populated in
   `makeTarget` and import gating happens in `scanImport`.
4. Add driver translation units to `artifact.runtime_sources` in the base
   `boards/avr/*.toml` — and remember child profiles like `nano.toml`
   override that array wholesale and need the same additions.
5. Tests: host compile-fail fixtures per module, positive AVR fixture
   cross-compiled for both MCUs, harness symbol-linkage checks, emitter
   unit tests. Examples belong in `examples/uno/` and must compile for
   mega2560 too.

## Simulation (simavr bridge)

- `make sim` builds `sim/simrunner` — fetch-on-demand simavr clone pinned
  by commit in `sim/build.sh`. Never vendor `sim/simavr-src/` (37MB,
  gitignored). Everything except `--simulate` works without it; harness
  sim tests skip when the runner is absent.
- Division of labor: simrunner (C) only executes the line protocol and
  logs timestamped events; ALL user-facing machinery (TOML parsing,
  validation, expectations) lives in `pkg/simrun.skink`. Keep it that way.
- `tests/sim/*.sim.toml` scripts declare their firmware in `meta.firmware`
  and run in the harness. TOML comment syntax is `#` — the `//` header
  style of Skink/C files does not parse in TOML.
- simavr gotchas: UART console echo with ANSI colors is ON by default
  (disable via AVR_IOCTL_UART_SET_FLAGS), ADC reference defaults to 3.3V
  (we set vcc/avcc/aref to 5000mV for 5V Arduino boards), HEX loading
  avoids the libelf dependency entirely.
- Quadrature stimuli must start with FALLING edges — encoder lines idle
  HIGH because the runtime attaches with pull-ups; a leading rise is a
  no-op and skews the whole decode.
- `avr_io_getirq` (not `avr_ioctl`) returns irq pointers; the numeric
  constants are ioctl selectors.

## Release/install layout

- Development binaries resolve resources beside the executable. Installed
  binaries in `<prefix>/bin` deliberately resolve the parent `<prefix>`;
  preserve both cases in `pkg/babyhome.skink` when changing lookup logic.
- Release archives contain the binary, `boards/`, `home/`, `runtime/`,
  simulator sources, examples, and docs. Never package `sim/simavr-src/`.
  The canonical Skink compiler is a build-time dependency, not an installed
  runtime dependency.
- `install.sh` replaces resource directories wholesale on upgrades so old
  files cannot skew against a new binary. It requires SHA-256 verification
  unless the caller explicitly passes `--allow-unverified`. Verification must
  match the checksum entry for the archive's exact basename — accepting any
  valid line in a multi-entry checksum file proves nothing about the archive.

## Gotchas

- Discarded non-void call results (and any non-call expression statement)
  must be void-cast in generated C or avr-gcc `-Werror=unused-value` fails;
  see `emitDiscardStmtExpr`.
- `grep -q` in pipelines under `pipefail` causes SIGPIPE false failures
  with large producer output (see the avr-objdump ISR check in the harness).
- Timer0 runs in fast PWM mode (not normal mode) so PWM on the timer0 pins
  coexists with the millis time base, matching the Arduino core; overflow
  period is identical either way.
- Import aliases use `import "path" as name` syntax.
