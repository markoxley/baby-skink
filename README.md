# baby-skink

**Skink firmware for microcontrollers.** baby-skink compiles programs written
in the [Skink programming language](../../skink) into bare-metal MCU firmware. It
reuses the canonical Skink resolver and type checker, lowers checked programs
to portable, warning-free C99, and links that C with modular board-specific
runtime code through the target's direct vendor toolchain — `avr-gcc` for
Arduino AVR boards, with no Arduino IDE or Arduino CLI in the loop.

```skink
module main

import "mcu/gpio"
import "mcu/timer"

fn main() -> int {
    gpio.Mode(13, gpio.PIN_OUTPUT)
    for {
        gpio.Toggle(13)
        timer.DelayMs(500)
    }
    return 0
}
```

## Why baby-skink

- **The real language, honestly gated.** Programs are parsed and type-checked
  by the canonical Skink frontend — real Skink diagnostics, real semantics.
  When a construct cannot work on the selected board, compilation fails with
  a precise, source-positioned error. Nothing is ever silently compiled to a
  placeholder or a wrong approximation.
- **Boards are data, not code.** Every board is a user-editable TOML profile
  with inheritance, capabilities, resource budgets, peripheral metadata, and
  flash commands. Dropping a file into `boards/` adds a board; no compiler
  changes required.
- **Capabilities are compile-time contracts.** Threading syntax on an
  Arduino Uno fails with a structured `error[B102]` capability diagnostic —
  and the same program can compile on a future board that advertises
  `threads = true`. Capability approval is a gate, never a pretense of
  implementation.
- **Real memory safety.** Skink's ownership/ARC semantics are implemented
  over a reference-counted string representation — no manual frees, no leaks
  (proven by a live-allocation oracle in the test suite), and string literals
  live in flash rather than the Uno's 2 KiB of RAM.
- **Simulation without hardware.** `--simulate` executes the compiled
  firmware — the same HEX image you would flash — in a simavr-backed
  virtual AVR: live UART in run mode, or fully scripted
  stimulus/expectation tests (`--sim-script`) covering pin timing, UART
  protocol, interrupt capture, quadrature decoding, ADC conversion, and
  reactive sensor patterns, all exactly reproducible in virtual time. See
  `docs/simulator.md`.
- **Resource limits are enforced.** After linking, `avr-size` output is
  checked against the board's flash and RAM budgets, so you can never flash
  an image that cannot fit.

## Install a release

On Linux or macOS, install the latest release and its host/AVR build
dependencies:

```bash
curl -fsSL https://raw.githubusercontent.com/markoxley/baby-skink/main/install.sh | bash
```

Restart your shell, then verify:

```bash
baby-skink --version
baby-skink --list-boards
```

The default prefix is `~/.local/baby-skink`; override it with `--prefix`.
The prefix must be a dedicated installation directory: the filesystem root,
your home directory, and `.`/`..` are rejected before any files are replaced.
The installer verifies the archive SHA-256, installs the compiler plus all
board/runtime/overlay resources, and compiles and runs a host smoke program.
Use `--no-deps` to skip package-manager changes or `--no-shell-rc` to leave
shell configuration untouched. To install a downloaded archive offline:

```bash
./install.sh --archive baby-skink-<version>-<os>-<arch>.tar.gz
```

## Build from source

The canonical Skink compiler is required only for building baby-skink
itself, not for using a released binary:

```bash
make                                                # build the compiler

# develop and test logic on the host target
./baby-skink --board host -o hello examples/common/hello.skink
./hello

# cross-compile for Arduino Uno (requires avr-gcc toolchain)
./baby-skink --board uno -o blink examples/uno/blink.skink

# flash a connected board
./baby-skink --board uno --flash --port /dev/ttyACM0 -o blink examples/uno/blink.skink
```

AVR builds produce the ELF at the output path, the generated C beside it
(`<out>.c`), and the flashable Intel HEX at `<out>.hex`.

For the AVR toolchain install commands, the full command-line reference, the
MCU library API (GPIO, UART, timing, ADC, PWM, I2C, SPI), and memory/flashing guidance, read the
**[user guide](docs/user-guide.md)**.

## Supported boards

| board | MCU | notes |
| --- | --- | --- |
| `host` | — | development/semantic smoke target using the system C compiler |
| `arduino/uno` | ATmega328P | primary reference target |
| `arduino/nano` | ATmega328P | including clones (57600-baud bootloaders via cloned profile) |
| `arduino/mega2560` | ATmega2560 | extended pin map |
| `avr/atmega328p`, `avr/atmega2560` | — | base MCU profiles used through inheritance |

Bare names like `uno` are accepted when unambiguous. See
`docs/boards.md` for the profile schema and how to add boards.

## What works today

- Scalars, strings, structs (incl. empty), payload-free enums, type aliases,
  constants, runtime-initialized globals;
- functions with multiple return values, tuple destructuring/assignment,
  `?` error propagation over `errors.Error`;
- methods with value or pointer receivers;
- cross-module programs with collision-free symbol lowering;
- control flow: `if`/`for`/`while`/`until`/`switch` with correct Skink
  break/continue semantics;
- the `mcu/*` hardware library, all validated at compile time against board
  metadata: `mcu/gpio` (literal pin validation), `mcu/uart`
  (interrupt-driven RX), `mcu/timer` (`millis`/`micros`/delays), `mcu/adc`
  (10-bit analog input, literal channel validation), `mcu/pwm`
  (Arduino-compatible `analogWrite`, literal pin validation), `mcu/i2c`
  (TWI master), `mcu/spi` (SPI master), `mcu/irq` (interrupt capture —
  edge counting, edge timestamps, 4x quadrature decoding — through a
  polling API with no user code in interrupt context);
- console printing, integer formatting, string
  length/concatenation/substrings;
- strict C99 output, warning-free under `-Wall -Wextra -Werror` with avr-gcc.

Not yet: arrays/slices, maps/sets, generics, closures, `match`, `defer`,
and threading. All of these are compile-time errors today — see the
conservative feature matrix in `docs/language-support.md` before writing
firmware against them.

## Documentation

| document | contents |
| --- | --- |
| **[docs/user-guide.md](docs/user-guide.md)** | comprehensive guide to writing, building, flashing, and debugging MCU firmware — start here |
| [docs/language-support.md](docs/language-support.md) | exact matrix of supported vs. rejected language constructs |
| [docs/boards.md](docs/boards.md) | board profile schema, inheritance, capabilities, flash commands |
| [docs/project-manifest.md](docs/project-manifest.md) | `skink.toml` project contract, editor integration commands, serial monitor |
| [docs/simulator.md](docs/simulator.md) | simavr-backed simulation: run mode, scripted behavioral tests, script format reference |
| [docs/toolchains.md](docs/toolchains.md) | AVR toolchain setup, artifacts, flashing details |
| [docs/runtime.md](docs/runtime.md) | runtime ABI, string representation, ARC memory model |
| [docs/coverage.md](docs/coverage.md) | coverage measurement and intentional-gap analysis |

## Development

```bash
make check       # type-check the compiler itself
make unit        # compiler-package unit tests only
make coverage    # compiler + runtime coverage reports under .baby-skink/coverage
make test        # full unit, runtime, integration, and AVR harness
make sim         # build the optional simavr-backed simulation runner
make package     # test and package the current version, without publishing
make release     # bump, test, commit, tag, and publish via gh
```

`release.sh` also accepts an explicit version (`./release.sh 0.2.0`),
`--no-bump`, `--skip-tests`, and `--output-dir`. Publishing requires a clean,
up-to-date source tree (ignored build outputs excepted) and an authenticated
`gh`; `--no-publish` never commits, tags, pushes, or uploads. Archives and
checksums are written to `dist/`.
Release builds accept the same `SKINK`/`SKINK_ROOT` overrides as the
Makefile. Each archive is built for the host OS/architecture; automated
cross-build archives are not yet generated.

Current state of the test suite:

- **143 compiler unit tests**, all passing;
- **180 end-to-end harness checks**, all passing — including real
  cross-compiles of the Uno and Mega2560 blink/serial examples, ELF/HEX
  artifact inspection, simulation suites, and an offline release/install
  round trip (AVR checks skip cleanly when avr-gcc is absent);
- **533 runtime C ABI checks**, all passing;
- production line coverage of **100%** in five of eight compiler packages,
  **99.8%** in the C emitter, and **100%** lines in the C runtime core;
  the handful of uncovered lines are documented as intentional in
  `docs/coverage.md`.

The Makefile pins the canonical Skink checkout via `SKINK_ROOT` (default
`/home/mark/Projects/skink-lang/skink`) rather than the caller's global
`SKINK_HOME`; override it when the checkout lives elsewhere.

## The strictness contract

Full Skink language coverage is the explicit goal, but it is not complete
yet. The project rule is absolute:

> Any unimplemented construct must fail with a compile-time diagnostic.
> A partial implementation that silently changes evaluation order, ownership,
> integer width, control flow, or hardware behavior is worse than no
> implementation.

If the compiler ever accepts a program it cannot implement correctly, that
is a bug — please report it.

## License

MIT — see the [LICENSE](../../skink/LICENSE) file in the canonical Skink repository.
