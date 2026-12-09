# baby-skink user guide: Skink on microcontrollers

This guide explains how to write, build, flash, and debug microcontroller
firmware in Skink using baby-skink. It is **not** a language tutorial — for
Skink syntax and semantics see the canonical Skink documentation. Everything
here is specific to running Skink on bare-metal MCU boards such as the
Arduino Uno.

Contents:

1. [Getting set up](#1-getting-set-up)
2. [Your first firmware](#2-your-first-firmware)
3. [Command-line reference](#3-command-line-reference)
4. [How a baby-skink program is structured](#4-how-a-baby-skink-program-is-structured)
5. [The MCU library overlay](#5-the-mcu-library-overlay)
6. [GPIO](#6-gpio)
7. [UART serial](#7-uart-serial)
8. [Timing](#8-timing)
9. [Console output and formatting](#9-console-output-and-formatting)
10. [Errors and the `?` operator](#10-errors-and-the--operator)
11. [Memory: ARC, strings, and the RAM budget](#11-memory-arc-strings-and-the-ram-budget)
12. [Flash/RAM limits and `avr-size`](#12-flashram-limits-and-avr-size)
13. [Flashing hardware](#13-flashing-hardware)
14. [Capabilities and compile-time errors](#14-capabilities-and-compile-time-errors)
15. [Using a custom or cloned board profile](#15-using-a-custom-or-cloned-board-profile)
16. [Inspecting the generated C](#16-inspecting-the-generated-c)
17. [What is not supported yet](#17-what-is-not-supported-yet)
18. [Troubleshooting](#18-troubleshooting)

## 1. Getting set up

### Build the compiler

baby-skink is self-hosted: you need the canonical Skink compiler to build it.
From the `tools/baby-skink` directory:

```bash
make
```

This produces `./baby-skink`. The Makefile uses the canonical Skink checkout
in `SKINK_ROOT` (default `/home/mark/Projects/skink-lang/skink`); override it
when your checkout lives elsewhere:

```bash
make SKINK_ROOT=/path/to/skink
```

### Install the AVR toolchain

baby-skink does **not** use the Arduino IDE or Arduino CLI. It drives the
vendor toolchain directly:

- `avr-gcc` — cross-compiler and linker;
- `avr-objcopy` — converts the ELF to a flashable Intel HEX image;
- `avr-size` — enforces the board's flash/RAM budgets;
- `avrdude` — optional, used only for `--flash` uploads.

Fedora:

```bash
sudo dnf install avr-gcc avr-binutils avr-libc avrdude
```

Debian/Ubuntu:

```bash
sudo apt install gcc-avr binutils-avr avr-libc avrdude
```

You can use baby-skink without these tools for host-target development, but
`--board uno` and the other AVR boards require them.

## 2. Your first firmware

Build and run a host smoke program first — the `host` board compiles your
code with the system C compiler so you can test program logic without
hardware:

```bash
./baby-skink --board host -o hello examples/common/hello.skink
./hello
```

Then cross-compile the blink example for an Arduino Uno:

```bash
./baby-skink --board uno -o blink examples/uno/blink.skink
```

This produces three files:

| file | contents |
| --- | --- |
| `blink` | the linked AVR ELF |
| `blink.c` | the generated C99 translation unit (kept for inspection) |
| `blink.hex` | the Intel HEX image you flash |

With an Uno connected:

```bash
./baby-skink --board uno --flash --port /dev/ttyACM0 -o blink examples/uno/blink.skink
```

The onboard LED should blink at 1 Hz. Open a serial monitor at **115200 baud**
(for example `avrdude`'s companion tools, `minicom`, or the Arduino IDE
monitor) when trying the serial examples.

## 3. Command-line reference

```text
baby-skink [--board <name>] [-o <out>] [--check] [--emit-c] [--flash] [--port <dev>] <file.skink>
baby-skink --list-boards
baby-skink --board-info <name>
baby-skink --list-caps <name>
```

- `--board <name>` — target board. Use the canonical path form
  (`arduino/uno`) in scripts; bare names like `uno` are accepted when
  unambiguous. Defaults to `host` when omitted.
- `-o <out>` — output path/stem for the linked binary. Generated C is written
  to `<out>.c` and HEX/BIN artifacts to `<out>.hex` / `<out>.bin`. Treat it
  as a stem: `-o firmware.hex` literally produces `firmware.hex.hex`.
- `--check` — resolve, type-check, and validate the program without writing
  output. This is the fast edit-loop command: it still applies every
  compile-time board/capability rule.
- `--emit-c` — print the generated C99 to stdout instead of compiling it.
  Useful for inspecting lowering or feeding the code to a different build
  system.
- `--flash` — after a successful build, run the board profile's flash
  command (avrdude for Arduino boards).
- `--port <dev>` — serial device for `--flash`, overriding the profile's
  default port.
- `--list-boards` — list every discovered board profile.
- `--board-info <name>` — show key facts about one board.
- `--list-caps <name>` — show the board's capability flags, which decide
  which language features are available.

## 4. How a baby-skink program is structured

A firmware program is ordinary Skink with one entry function:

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

Rules specific to MCU programs:

- The entry must be `fn main()` or `fn main() -> int` with **no parameters**.
  Any other shape is a compile-time error.
- Firmware normally never returns — use `for {}` for the main loop. If
  `main` does return, the program simply ends; there is no operating system
  to return to.
- Before your `main` runs, the board runtime has already:
  1. started the timing base (timer0 on AVR),
  2. initialized UART0 at **115200 baud** as the system console,
  3. configured the onboard LED pin as a low output,
  4. enabled interrupts,
  5. initialized all global variables in declaration order.
- Programs are compiled with a **no-std overlay**: `std/io`, `std/str`, and
  `std/errors` exist in reduced MCU form, and `mcu/gpio`, `mcu/uart`, and
  `mcu/timer` provide hardware access. Hosted modules such as `std/fs` or
  `std/net` do not exist on MCU boards and fail at import resolution.
- You can split firmware across multiple modules of your own: put a second
  `.skink` file beside your program with its own `module` declaration and
  import it by its module path (for example `import "crossmod_helper"` for a
  sibling `crossmod_helper.skink`). Cross-module functions, constants, enum
  variants, mutable globals, type aliases, and struct types all work, with
  collision-free qualified names in the generated C.

## 5. The MCU library overlay

Everything available to firmware, in one place.

### `std/io` — console output and integer formatting

| function | behavior |
| --- | --- |
| `io.Print(s)` | write a string to the console, no newline |
| `io.PrintLine(s)` | write a string plus newline |
| `io.PrintErrorLine(s)` | same as `PrintLine` on MCUs (there is no separate stderr) |
| `io.Itoa(v)` | format an `int` as a decimal string |
| `io.Itoa64(v)` | format an `int64` as a decimal string |

The builtins `print(...)` and `println(...)` also work and accept multiple
arguments of different types (`string`, `bool`, and any integer width
including `int64`/`uint64`), evaluated strictly left-to-right. Arguments are
printed **concatenated with no separators** — matching canonical Skink — so
write `println("x=" + io.Itoa(x))` or include explicit spaces rather than
relying on argument boundaries. Payload-free enum variants print as their
integer ordinals, and other types (floats, structs) are compile-time errors.
Floating-point formatting is **not** available on AVR (`float_fmt = false`);
format scaled integers instead — see
[§9](#9-console-output-and-formatting).

### `std/str` — strings

| function | behavior |
| --- | --- |
| `str.Len(s)` / `len(s)` | byte length (not character count) |
| `str.Concat(a, b)` | concatenation; the `+` operator does the same |
| `str.Substr(s, start, end)` | byte-range substring |

Strings may contain embedded NUL bytes; the length is explicit. Note that
string indexing (`s[i]`), iteration, and slicing are not implemented yet —
`Substr` is the available tool.

### `std/errors` — error values

| function | behavior |
| --- | --- |
| `errors.New(msg)` | construct an error carrying `msg` |
| `errors.None()` | construct the empty (nil-equivalent) error |
| `err.Error()` | the message text |
| `err == nil` / `err != nil` | true when the message is empty |

`errors.Error` is a small struct, not the hosted `error` interface. The `?`
operator works with it — see [§10](#10-errors-and-the--operator).

### `mcu/gpio`, `mcu/uart`, `mcu/timer`

See the next three sections.

## 6. GPIO

```skink
import "mcu/gpio"
```

| item | meaning |
| --- | --- |
| `gpio.PIN_INPUT`, `gpio.PIN_OUTPUT`, `gpio.PIN_PULLUP` | pin modes |
| `gpio.LOW`, `gpio.HIGH` | pin levels (0/1) |
| `gpio.Mode(pin, mode)` | set pin direction |
| `gpio.Write(pin, level)` | digital write |
| `gpio.Read(pin) -> int` | digital read |
| `gpio.Toggle(pin)` | invert the pin level |

Pins use **Arduino logical pin numbers**, not port/bit numbers: on the Uno,
`0`–`13` are the digital pins and `14`–`19` are `A0`–`A5`. The same numbering
is mapped correctly on the Mega2560 (which has many more pins).

**Compile-time pin checking:** when the pin argument is an integer literal,
the compiler validates it against the board's pin count:

```text
blinker.skink:23:15: error: GPIO pin 20 is outside board 'uno' range 0..19
```

This only applies to literals — computed pins are your responsibility, exactly
like indexing raw hardware in C.

The onboard LED is pin 13 on Uno/Nano/Mega2560 and is already configured as
an output by board initialization.

There is no ADC/PWM/I2C/SPI support yet; those peripherals will arrive as
separate `mcu/*` modules gated by board capability metadata.

## 7. UART serial

```skink
import "mcu/uart"
```

| function | behavior |
| --- | --- |
| `uart.Init(baud)` | (re)initialize UART0 at a new baud rate |
| `uart.WriteByte(b)` | blocking write of one byte |
| `uart.ReadByte() -> int` | pop one received byte, or `-1` when the ring is empty |
| `uart.Available() -> int` | number of bytes waiting in the RX ring |

Reception is interrupt-driven into a ring buffer, so bytes arriving while
your code is busy are not lost. `ReadByte` is non-blocking and returns `-1`
on an empty buffer, so guard reads with `Available` or check for `-1` — a
complete serial echo loop is just:

```skink
for {
    if uart.Available() > 0 {
        b := uart.ReadByte()
        if b != -1 {
            uart.WriteByte(b)
        }
    }
}
```

Transmission is polled (blocking). You rarely need `uart.Init` because the
console is already running at 115200 baud from board startup — but it is
there when you want a different rate.

Console output (`print`, `io.PrintLine`) also goes to UART0, and newline
output is automatically transmitted as CR+LF so plain serial monitors render
line breaks correctly. Mixing `println` and raw `uart.WriteByte` output is
safe (they share the TX path) but interleaves byte-wise, as usual on
bare-metal.

## 8. Timing

```skink
import "mcu/timer"
```

| function | behavior |
| --- | --- |
| `timer.DelayMs(ms)` | busy-wait milliseconds |
| `timer.DelayUs(us)` | busy-wait microseconds |
| `timer.Millis() -> int64` | milliseconds since boot |
| `timer.Micros() -> int64` | microseconds since boot |

Delays are busy-waits: nothing else runs during them (there is no threading
on AVR). `Millis`/`Micros` are driven by the timer0 overflow interrupt, so
they keep counting during delays but require interrupts to stay enabled —
do not clear the global interrupt flag.

The timer exactness currently supports **16 MHz and 8 MHz** boards only. A
board profile with any other clock fails at compile time rather than
producing inaccurate delays.

`int64` timestamps mean no practical rollover concerns (the 32-bit Arduino
`millis()` rollover bug does not apply), but remember `io.Itoa` takes `int`;
use `io.Itoa64` for timestamps.

## 9. Console output and formatting

Because `float_fmt` is unavailable on AVR, print scaled integers:

```skink
// print temperature in hundredths of a degree as "23.45"
tempTimes100 := 2345
io.Print(io.Itoa(tempTimes100 / 100))
io.Print(".")
fraction := tempTimes100 % 100
if fraction < 10 {
    io.Print("0")
}
io.PrintLine(io.Itoa(fraction))
```

Building messages uses ordinary string concatenation:

```skink
println("tick " + io.Itoa64(timer.Millis()))
```

Every concatenation allocates — on a 2 KiB RAM machine, prefer printing
pieces separately in hot loops instead of building long strings (see the
next section). String interpolation (`"x=\(x)"`) is not implemented yet.

## 10. Errors and the `?` operator

Firmware code can use Skink's error-propagation idiom with `errors.Error`:

```skink
import "std/errors"

fn readChannel(pin: int) -> (int, errors.Error) {
    if pin < 14 || pin > 19 {
        return 0, errors.New("not an analog channel pin")
    }
    return gpio.Read(pin), errors.None()
}

fn main() -> int {
    reading, err := readChannel(14)
    if err != nil {
        io.PrintLine("failed: " + err.Error())
        return 1
    }
    println(io.Itoa(reading))
    return 0
}
```

Rules and semantics:

- `errors.Error` values compare with `nil` by empty-message convention:
  `errors.None()` and `errors.New("")` are both `== nil`. This matches the
  hosted compiler's null-or-empty semantics.
- `?` propagates the error return upward when the callee's last return value
  is an `errors.Error`, and your function must itself return `errors.Error`
  as its last value. Multi-value results (including three-or-more-wide
  tuples) are supported.
- `panic(...)` prints its message and halts the CPU. It is for
  unrecoverable firmware bugs, not control flow.
- The hosted `error` interface type and the universal `any` type are not
  implemented; `errors.Error` is the concrete error representation.

## 11. Memory: ARC, strings, and the RAM budget

baby-skink implements real Skink ownership semantics over a reference-counted
string representation:

- string literals live in **flash** (program memory) on AVR, not RAM;
- concatenation, `io.Itoa`, and `str.Substr` allocate RAM and are
  reference-counted — the compiler inserts retain/release automatically for
  locals, globals, parameters, returns, assignments, struct fields, and
  multi-return tuples;
- you never free anything manually, and there are no leaks when ownership is
  balanced (the host test-suite proves balance with a live-allocation oracle
  after every program).

Practical consequences on a 2 KiB Uno:

- Prefer printing pieces over building one long concatenated message in a
  loop — each concatenation is a fresh allocation.
- Strings captured in long-lived globals stay alive for the whole program.
- Temporary strings in a loop body are released at the end of their lexical
  scope; the current implementation releases at scope end rather than the
  earliest possible point, so tight-memory loops should keep owned values
  small and short-lived.
- Allocation failure panics and halts rather than corrupting memory.

## 12. Flash/RAM limits and `avr-size`

After linking, baby-skink parses `avr-size` output and enforces the board's
declared budgets:

- `text + data` must fit in `resources.flash_bytes` (32256 on the Uno — the
  Arduino bootloader reserve is already accounted for);
- `data + bss` must fit in `resources.ram_bytes` (2048 on the Uno).

A program that does not fit fails at compile time with the measured sizes —
you never flash an image that cannot work. Stack and heap budgets exist in
the profile metadata but are not yet subtracted automatically; keep the RAM
headroom guidance of §11 in mind.

## 13. Flashing hardware

```bash
./baby-skink --board uno --flash --port /dev/ttyACM0 -o firmware yourprogram.skink
```

- Uno/Nano use the `arduino` programmer protocol at 115200 baud; Mega2560
  uses `wiring` at 115200 baud — both through `avrdude`.
- The board must carry the Arduino bootloader. baby-skink does not currently
  drive ISP programmers, but the flash command is part of the editable board
  profile, so you can clone a profile and substitute any avrdude invocation
  (see §15).
- The port is per-invocation (`--port /dev/ttyUSB0` for cheap Nano clones);
  there is no auto-detection.
- Flashing only runs after a fully successful compile, link, size check, and
  HEX conversion. A failed flash command exits nonzero with the avrdude
  output intact.

## 14. Capabilities and compile-time errors

baby-skink's central contract: **if a board cannot support a feature, using
it is a compile-time error** — never silent misbehavior. Two families of
diagnostics exist:

**Capability failures** — the feature is meaningful in principle, but the
selected board cannot do it. These carry a structured `error[B102]` code:

```text
blink2.skink:24:5: error[B102]: spawn requires capability `threads` (not provided by board `uno`)
```

**Not-yet-implemented failures** — the feature is fine for the board, but
the backend does not implement it yet:

```text
sketch.skink:3:13: error: spawn is not yet implemented in the C emitter
```

You can probe a board's contract without compiling:

```bash
./baby-skink --list-caps arduino/uno
# threads=false float_fmt=false progmem=true no_std=true
```

The distinction matters for forward compatibility: when threading support
lands (e.g. for ESP32-class boards), `threads = true` boards will compile
`spawn` while Uno keeps failing fast at compile time.

## 15. Using a custom or cloned board profile

Boards are plain TOML files under `boards/` — copying one makes a new board
without touching the compiler. Example: an older Nano whose bootloader needs
57600 baud:

```bash
cp boards/arduino/nano.toml boards/arduino/nano57600.toml
```

then edit the identity name and the flash command:

```toml
[identity]
name = "nano57600"
extends = "avr/atmega328p"
...

[flash]
tool = "avrdude"
command = "avrdude -c arduino -p atmega328p -P $PORT -b 57600 -U flash:w:$ARTIFACT:i"
```

It immediately appears in `--list-boards` as `arduino/nano57600`. The full
schema — resources, capabilities, memory budgets, peripheral counts,
toolchain flags, runtime source lists, artifact formats, inheritance rules —
is documented in `docs/boards.md`. The same mechanism is how genuinely new
families (ESP32, RP2040) are intended to arrive: profile plus runtime sources,
with capabilities advertising only what the runtime actually implements.

## 16. Inspecting the generated C

Two ways to see exactly what the compiler produced:

```bash
./baby-skink --board uno --emit-c examples/uno/blink.skink    # to stdout
./baby-skink --board uno -o blink examples/uno/blink.skink    # blink.c on disk
```

The output is strict, warning-free C99 (`-Wall -Wextra -Werror` clean under
avr-gcc) with readable, collision-free symbol names — `main` becomes
`main_skink`, methods become `Type_Method`, globals become
`_skink_g_module_name`, and ownership helpers are explicit inline functions.
When something behaves unexpectedly on hardware, reading the generated C is
the first debugging step, and `--check` is the fastest way to iterate on
compile-time errors.

## 17. What is not supported yet

The compiler rejects all of these at compile time rather than miscompiling
them — the exact list with rationale is `docs/language-support.md`:

- arrays, slices, indexing, and `for … in` iteration;
- maps and sets;
- generics/templates, closures, function values, static methods;
- `match`, `defer`, string interpolation, if-expressions;
- threading, channels, `select`, `async`/`await` (even on capable boards —
  the runtime does not exist yet);
- ADC/PWM/I2C/SPI and other peripherals beyond GPIO/UART/timing;
- floating-point printing on AVR;
- hosted stdlib modules (filesystem, networking, etc.) on MCU boards.

If a project needs one of these today, the honest answer is that baby-skink
cannot do it yet — check `docs/language-support.md` for the current state,
because this file is updated with every feature that lands.

## 18. Troubleshooting

**`error: entry function 'main' was not found in local declarations`** —
your file needs `fn main()` or `fn main() -> int` in `module main`, or you
passed a library file as the program entry.

**`cannot resolve import "std/fs"`** — you imported a hosted-only module.
MCU boards use the no-std overlay; only `std/io`, `std/str`, `std/errors`,
and `mcu/*` exist.

**`import "mcu/gpio" is not supported on board 'host'`** — hardware modules
require a board with the matching peripheral metadata. Test logic on `host`,
drive pins on a real board profile.

**`GPIO pin N is outside board ... range`** — literal pin numbers are
validated per board; Uno pins are 0–19.

**`error[B102]: ... requires capability ...`** — see §14. Pick a board that
provides the capability, or remove the feature.

**avrdude cannot open the port / permission denied** — check `dmesg` for the
device name (`/dev/ttyACM*` vs `/dev/ttyUSB*`), add yourself to the
`dialout` group, and close any serial monitor holding the port.

**Nano clone will not flash** — older bootloaders use 57600 baud; clone the
profile as in §15.

**Program compiles but nothing appears on the serial monitor** — baud must
be 115200, and remember output is CRLF-terminated. If you re-initialized the
UART with `uart.Init`, use that rate instead.

**Flash or RAM overflow at link time** — the `avr-size` enforcement is doing
its job; reduce string/data footprint per §11, or re-check that you are not
accidentally compiling hosted-library-style code.

**`make check` complains about missing AST fields or stdlib symbols** —
your global `SKINK_HOME` points at an older installed stdlib. The Makefile
already pins `SKINK_ROOT` to the canonical checkout; use `make` targets
rather than invoking `skink` manually, or export `SKINK_HOME` pointing at
the canonical repo.
