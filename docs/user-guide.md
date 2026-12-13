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
9. [ADC — analog input](#9-adc--analog-input)
10. [PWM output](#10-pwm-output)
11. [I2C (TWI)](#11-i2c-twi)
12. [SPI](#12-spi)
13. [Interrupts](#13-interrupts)
14. [Console output and formatting](#14-console-output-and-formatting)
15. [Errors and the `?` operator](#15-errors-and-the--operator)
16. [Memory: ARC, strings, and the RAM budget](#16-memory-arc-strings-and-the-ram-budget)
17. [Flash/RAM limits and `avr-size`](#17-flashram-limits-and-avr-size)
18. [Flashing hardware](#18-flashing-hardware)
19. [Capabilities and compile-time errors](#19-capabilities-and-compile-time-errors)
20. [Using a custom or cloned board profile](#20-using-a-custom-or-cloned-board-profile)
21. [Inspecting the generated C](#21-inspecting-the-generated-c)
22. [What is not supported yet](#22-what-is-not-supported-yet)
23. [Testing in simulation](#23-testing-in-simulation)
24. [Troubleshooting](#24-troubleshooting)

## 1. Getting set up

### Install a released compiler

The easiest installation is the release installer on Linux or macOS:

```bash
curl -fsSL https://raw.githubusercontent.com/markoxley/baby-skink/main/install.sh | bash
```

It downloads the latest release for your platform, verifies its SHA-256,
and installs into `~/.local/baby-skink` with `bin/baby-skink` on your PATH
and `BABY_SKINK_HOME` pointing at the bundled resources. The compiler,
boards, overlay modules, runtime sources, simulator sources, examples, and
documentation are versioned and replaced together on upgrades. After
restarting your shell:

```bash
baby-skink --version
baby-skink --list-boards
```

Use `--prefix /other/path`, `--no-shell-rc`, or `--no-deps` to customize the
installation. Choose a dedicated prefix: the installer replaces its resource
directories wholesale and rejects the filesystem root, your home directory,
and `.`/`..` before installation. `install.sh --archive <file.tar.gz>`
performs an offline install from a downloaded release and its adjacent
`.sha256` file.

### Build the compiler from source

You only need the canonical Skink compiler when building baby-skink itself,
not when using a released binary. From the `tools/baby-skink` directory:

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

The onboard LED should blink at 1 Hz. Open the built-in serial monitor at **115200 baud**:

```bash
./baby-skink --monitor --port /dev/ttyACM0 --baud 115200
```

Close the monitor before flashing; one process normally owns a serial device
at a time. `minicom`, the Arduino IDE monitor, or another terminal program
can be used instead when preferred.

## 3. Command-line reference

```text
baby-skink [--board <name>] [-o <out>] [--check] [--emit-c] [--flash] [--port <dev>]
           [--simulate] [--sim-script <file>] [--sim-runfor <ms>] <file.skink>
baby-skink --list-boards
baby-skink --board-info <name>
baby-skink --list-caps <name>
baby-skink --list-ports
baby-skink --print-module-home
baby-skink --monitor [--port <dev>] [--baud <n>]
baby-skink --version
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
- `--port <dev>` — serial device for `--flash` or `--monitor`, overriding
  the profile's default port and the project manifest's port.
- `--baud <n>` — serial monitor baud rate (default 115200, or
  `[baby-skink].baud` in a project manifest).
- `--simulate` — after a successful build, execute the artifact in the
  simavr-backed simulator instead of flashing. See §23.
- `--sim-script <file>` — run the simulation under a TOML stimulus/
  expectation script (test mode); without it, simulation is interactive.
- `--sim-runfor <ms>` — virtual-time budget for interactive simulation
  (default 10000 ms; scripted tests derive their budget from the script).
- `--version` / `-version` / `-v` — print the release version compiled into the binary.
- `--list-boards` — list every discovered board profile.
- `--board-info <name>` — show key facts about one board in stable
  line-oriented `key: value` form.
- `--list-caps <name>` — show the board's capability flags, which decide
  which language features are available.
- `--list-ports` — list likely serial devices, one path per line. Empty
  output means no device was found and is not an error.
- `--print-module-home` — print the Baby-Skink module overlay root used by
  editor/language-server integrations.
- `--monitor` — open the bidirectional serial monitor. In a project it uses
  `[baby-skink].port` and `[baby-skink].baud`; otherwise pass `--port` and
  optionally `--baud`.

### Project mode

When the nearest ancestor `skink.toml` contains `[baby-skink]`, the manifest
supplies the board, entry file, port, baud rate, and default output location.
Inside such a project, `baby-skink` with no source argument builds
`[package].entry` (or `main.skink`) for `[baby-skink].board`, writing beneath
`.baby-skink/build/`. Explicit flags and source paths override the manifest
for one invocation. See `docs/project-manifest.md` for the complete contract.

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
  `std/errors` exist in reduced MCU form, and the `mcu/*` modules
  provide hardware access. Hosted modules such as `std/fs` or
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
[§14](#14-console-output-and-formatting).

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
operator works with it — see [§15](#15-errors-and-the--operator).

### `mcu/gpio`, `mcu/uart`, `mcu/timer`, `mcu/adc`, `mcu/pwm`, `mcu/i2c`, `mcu/spi`, `mcu/irq`

See the next eight sections.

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

## 9. ADC — analog input

```skink
import "mcu/adc"
```

| function | behavior |
| --- | --- |
| `adc.Init()` | enable the ADC explicitly (optional — first `Read` initializes it) |
| `adc.Read(channel) -> int` | one blocking conversion, result `0`–`1023` |

Channels are **ADC mux channel numbers**, which correspond to the analog
inputs in order: channel `0` is `A0`, channel `1` is `A1`, and so on. The
conversion is 10-bit, single-ended, referenced to the board's `AVcc` — the
same arrangement as Arduino `analogRead`, so `0` is ground and `1023` is
the supply voltage.

Literal channel numbers are validated against the board's channel count at
compile time — and the count is genuinely board-specific:

```text
meter.skink:9:19: error: ADC channel 6 is outside board 'uno' range 0..5
```

The Uno exposes 6 channels (A0–A5) while the Nano exposes all 8 and the
Mega2560 exposes 16, so the same source can be valid firmware on one board
and a compile error on another. Computed channel numbers cannot be checked
at compile time; out-of-range values read as `0` at runtime rather than
selecting undefined hardware mux states.

Each conversion takes microseconds (the ADC clock runs at 1/128 of the CPU
clock), so the blocking read is never a timing problem in practice.

`examples/uno/analog_read.skink` is a complete print-the-voltage demo.

## 10. PWM output

```skink
import "mcu/pwm"
```

| function | behavior |
| --- | --- |
| `pwm.Write(pin, duty)` | set duty cycle `0`–`255` on a PWM-capable pin |
| `pwm.Stop(pin)` | disconnect PWM, leaving the pin driven LOW |

The semantics match Arduino `analogWrite`: duty `0` is a constant LOW and
`255` a constant HIGH, so the scale is truly linear, and values outside
`0`–`255` are clamped rather than wrapped. Pins are Arduino logical pin
numbers, same as GPIO.

**Only PWM-capable pins work**, and the compiler knows which they are —
literal pins are validated against the board's pin table:

```text
fader.skink:7:15: error: pin 4 is not PWM-capable on board 'uno' (PWM pins: 3, 5, 6, 9, 10, 11)
```

On the Mega2560 the table is pins 2–13 plus 44–46, so validation is
genuinely board-data-driven rather than a hard-coded range check. Computed
pins cannot be validated; a computed non-PWM pin is ignored at runtime
rather than corrupting unrelated timer registers.

The PWM frequency is fixed by the hardware timers — approximately **490 Hz**
on most pins and **976 Hz** on the pins wired to timer0 (pins 5 and 6 on the
Uno/Nano, pins 4 and 13 on the Mega2560). This matches the Arduino core, so
LED fading, servo-style pulses and motor drivers behave as Arduino users
expect. Timer0 is shared with the `mcu/timer` time base, but the two
coexist exactly as they do in Arduino — PWM on those pins does not disturb
`Millis`/`Micros`.

The `examples/uno/pwm_fade.skink` example is a complete LED fader.

## 11. I2C (TWI)

```skink
import "mcu/i2c"
```

| item | behavior |
| --- | --- |
| `i2c.Init()` | master mode at 100 kHz |
| `i2c.InitSpeed(hz)` | master mode at a custom speed (e.g. `i2c.SPEED_FAST` = 400 kHz) |
| `i2c.WRITE`, `i2c.READ` | direction constants for `Start` |
| `i2c.Start(addr, dir) -> int` | START + 7-bit address; `0` when the slave ACKed, negative on error/NACK |
| `i2c.WriteByte(b) -> int` | transmit one byte; `0` on ACK, negative on NACK/error |
| `i2c.ReadByte(ack) -> int` | receive one byte (`0`–`255`), negative on bus error |
| `i2c.Stop()` | end the transaction, releasing the bus |

The API is byte-oriented by design: transactions are built from primitives,
which can express every bus sequence without needing slice types (not yet
implemented in the tracer). A typical register write-then-read, against a
24xx EEPROM at bus address `0x50`:

```skink
i2c.Init()
if i2c.Start(0x50, i2c.WRITE) == 0 {
    i2c.WriteByte(0)            // memory address inside the device
    if i2c.Start(0x50, i2c.READ) == 0 {
        v := i2c.ReadByte(false)   // final byte: NACK so the slave releases the bus
        i2c.Stop()
        println(io.Itoa(v))
    }
}
```

Two rules matter for correct transactions:

- **The last byte of a read must be NACKed** — pass `false` to `ReadByte`
  for the final byte so the slave knows the transfer is over; pass `true`
  for all preceding bytes.
- **Check `Start` for 0** — a negative result means the slave did not
  answer, and the driver has already released the bus with STOP; continuing
  to write or read after that is meaningless.

All operations are blocking and polled. Transactions are microseconds to
milliseconds long and there is no threading on AVR, so this costs nothing.
On the Uno/Nano the bus is on pins `A4` (SDA) and `A5` (SCL); on the
Mega2560 pins `20` (SDA) and `21` (SCL). External pull-up resistors are
required, exactly as with any other I2C master — most breakout boards
include them.

`examples/uno/i2c_eeprom.skink` is a complete write-then-read demo.

## 12. SPI

```skink
import "mcu/spi"
```

| item | behavior |
| --- | --- |
| `spi.Init()` | master, mode 0, MSB first, CPU clock/4 (4 MHz at 16 MHz) |
| `spi.InitMode(mode)` | master in mode 0–3 (`spi.MODE0`–`spi.MODE3`) |
| `spi.Transfer(b) -> int` | clock one byte out while clocking one in; returns the received byte |

SPI is always full duplex: every `Transfer` simultaneously sends and
receives a byte. Multi-byte exchanges are loops over `Transfer` (buffer
APIs arrive with slice support).

**Chip select is your job.** Slave selection is deliberately not managed by
the module because many devices need CS held low across several transfers —
drive the CS pin through `mcu/gpio` around your transfer sequence:

```skink
gpio.Write(10, gpio.LOW)       // assert CS (example: pin 10 on the Uno)
hi := spi.Transfer(0x03)       // send READ command, receive garbage
lo := spi.Transfer(0)          // send nothing, receive the response byte
gpio.Write(10, gpio.HIGH)      // release CS
```

The hardware pins are fixed: on the Uno/Nano MOSI is pin `11`, MISO `12`,
SCK `13` (and the hardware SS is pin `10`); on the Mega2560 MOSI `51`,
MISO `50`, SCK `52` (SS `53`). Note the driver configures the hardware SS
pin as an output even though it does not drive it — an AVR SPI master
silently drops out of master mode if SS is ever low while configured as an
input, a classic hardware trap this design avoids.

## 13. Interrupts

```skink
import "mcu/irq"
```

Interrupt capture in baby-skink follows a strict design contract: **no user
code ever runs in interrupt context**. The runtime ISRs only record what
happened — edge counts, microsecond timestamps of the last edge, and decoded
quadrature positions — and your program polls those records. Nothing is lost
to slow polling because the hardware latches every edge; what this removes
is the entire class of reentrancy bugs that callbacks into the
reference-counted runtime would create. It covers the dominant MCU use
cases: bump sensors, buttons, encoders, and pulse measurement.

| item | behavior |
| --- | --- |
| `irq.EDGE_CHANGE`, `irq.EDGE_FALLING`, `irq.EDGE_RISING` | edge modes |
| `irq.Attach(pin, mode) -> int` | enable capture, resetting counters; `0` on success, negative if the pin has no interrupt |
| `irq.AttachQuadrature(pinA, pinB) -> int` | enable 4x quadrature decoding on a pin pair |
| `irq.Detach(pin)` | disable capture |
| `irq.Count(pin) -> int64` | edges since attach |
| `irq.LastMicros(pin) -> int64` | timestamp of the last edge, `0` before the first |
| `irq.Position(pin) -> int64` | quadrature position — either pin of the pair may be passed |

**Only external-interrupt pins work**: on the Uno/Nano pins `2` and `3`; on
the Mega2560 pins `2`, `3`, `18`, `19`, `20`, `21`. Literal pins are
validated at compile time:

```text
bot.skink:9:16: error: pin 4 has no external interrupt on board 'uno' (interrupt pins: 2, 3)
```

Two hardware conflicts to know on the Mega2560: pins `20`/`21` are also the
I2C bus, and pins `18`/`19` are UART1 — using a pin for interrupts and a bus
at the same time is your responsibility to avoid.

Attaching configures the pin as an input **with the pull-up enabled**, which
suits the common cases: bump sensors and buttons wired pin-to-ground, and
open-collector encoder outputs. For push-pull signal sources the pull-up is
harmless.

There is deliberately no level-triggered mode: a level interrupt refires
continuously for as long as the line is held, which is meaningless in an
edge-counting model and would starve the main program.

### Bump sensors and buttons

Mechanical contacts bounce for a few milliseconds per press, producing a
cluster of edges. Because every edge carries a timestamp, debounce is a
settled-count comparison — report only when the count has been stable for a
window:

```skink
irq.Attach(2, irq.EDGE_FALLING)
reported := int64(0)
for {
    raw := irq.Count(2)
    now := timer.Micros()
    if raw != reported && now - irq.LastMicros(2) > int64(30000) {
        reported = raw
        io.PrintLine("bumps: " + io.Itoa64(reported))
    }
    timer.DelayMs(20)
}
```

`examples/uno/bump_sensor.skink` is the complete program. Note that edges
are never lost while the loop prints or delays — the hardware and ISR count
them regardless; polling only decides when to *look*.

### Quadrature encoders

```skink
if irq.AttachQuadrature(2, 3) == 0 {
    for {
        pos := irq.Position(2)
        io.PrintLine(io.Itoa64(pos))
        timer.DelayMs(100)
    }
}
```

The decoder counts **every edge of both channels** in interrupt context —
four counts per encoder cycle, with direction encoded in the sign — so
positions stay correct at any speed the hardware can electrically sustain,
regardless of what the main loop is doing. If the sign reads backwards for
your wiring, swap the two pins or negate the value. Attaching the same
literal pin twice is a compile-time error.

On the Uno/Nano one encoder consumes both interrupt pins, so the practical
limit is **one encoder**; the Mega2560 supports up to **three** on pins
2/3, 18/19, 20/21. `examples/uno/encoder.skink` prints position and speed
once per second.

`irq.Count` also keeps counting edges on quadrature pins, so raw edge rates
remain available for speed measurement alongside the decoded position.

One final rule: do not mix `Attach` and `AttachQuadrature` on the same pin.
`Attach` resets the pin's capture state, silently breaking the encoder pair
— pick one mode per pin at a time, or `Detach` first.

## 14. Console output and formatting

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

## 15. Errors and the `?` operator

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

## 16. Memory: ARC, strings, and the RAM budget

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

## 17. Flash/RAM limits and `avr-size`

After linking, baby-skink parses `avr-size` output and enforces the board's
declared budgets:

- `text + data` must fit in `resources.flash_bytes` (32256 on the Uno — the
  Arduino bootloader reserve is already accounted for);
- `data + bss` must fit in `resources.ram_bytes` (2048 on the Uno).

A program that does not fit fails at compile time with the measured sizes —
you never flash an image that cannot work. Stack and heap budgets exist in
the profile metadata but are not yet subtracted automatically; keep the RAM
headroom guidance of §16 in mind.

## 18. Flashing hardware

```bash
./baby-skink --board uno --flash --port /dev/ttyACM0 -o firmware yourprogram.skink
```

- Uno/Nano use the `arduino` programmer protocol at 115200 baud; Mega2560
  uses `wiring` at 115200 baud — both through `avrdude`.
- The board must carry the Arduino bootloader. baby-skink does not currently
  drive ISP programmers, but the flash command is part of the editable board
  profile, so you can clone a profile and substitute any avrdude invocation
  (see §20).
- The port is per-invocation (`--port /dev/ttyUSB0` for cheap Nano clones);
  there is no auto-detection.
- Flashing only runs after a fully successful compile, link, size check, and
  HEX conversion. A failed flash command exits nonzero with the avrdude
  output intact.

## 19. Capabilities and compile-time errors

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

**Peripheral-metadata failures** — hardware access is gated on the board's
peripheral table, so an import or literal pin/channel that the board does
not provide is an error naming exactly what is missing:

```text
sketch.skink:1:1: error: import "mcu/adc" is not supported on board 'host' (no ADC peripheral metadata)
meter.skink:9:19: error: ADC channel 6 is outside board 'uno' range 0..5
fader.skink:7:15: error: pin 4 is not PWM-capable on board 'uno' (PWM pins: 3, 5, 6, 9, 10, 11)
```

The last two are board-data-driven, not hard-coded: the same source compiles
on the Nano (8 ADC channels) or Mega2560 (PWM on pin 4) where the metadata
permits it.

You can probe a board's contract without compiling:

```bash
./baby-skink --list-caps arduino/uno
# threads=false float_fmt=false progmem=true no_std=true
```

The distinction matters for forward compatibility: when threading support
lands (e.g. for ESP32-class boards), `threads = true` boards will compile
`spawn` while Uno keeps failing fast at compile time.

## 20. Using a custom or cloned board profile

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

## 21. Inspecting the generated C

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

## 22. What is not supported yet

The compiler rejects all of these at compile time rather than miscompiling
them — the exact list with rationale is `docs/language-support.md`:

- arrays, slices, indexing, and `for … in` iteration;
- maps and sets;
- generics/templates, closures, function values, static methods;
- `match`, `defer`, string interpolation, if-expressions;
- threading, channels, `select`, `async`/`await` (even on capable boards —
  the runtime does not exist yet);
- floating-point printing on AVR;
- hosted stdlib modules (filesystem, networking, etc.) on MCU boards.

If a project needs one of these today, the honest answer is that baby-skink
cannot do it yet — check `docs/language-support.md` for the current state,
because this file is updated with every feature that lands.

## 23. Testing in simulation

`--simulate` executes the compiled firmware — the same HEX image you would
flash — in a simavr-backed virtual AVR, no hardware needed:

```bash
baby-skink --board uno --simulate examples/uno/serial_hello.skink
```

UART output streams live on your terminal and keystrokes are injected into
the firmware's UART RX. `--sim-runfor <ms>` bounds the virtual execution
time (default 10000). One-time setup is `make sim` in a source checkout or
`bash "$BABY_SKINK_HOME/sim/build.sh"` in a release installation; both fetch
and build simavr at a pinned commit. Everything else in baby-skink works
without it.

Test mode adds scripted hardware stimulation and expectations:

```bash
baby-skink --board uno --simulate --sim-script tests/sim/bump_sensor.sim.toml     examples/uno/bump_sensor.skink
# sim: PASS (2 expectations)
```

Scripts are TOML: timed pin/ADC/UART/encoder stimuli, reactive echo rules
for trigger-response sensors, and expectations over the UART output and
pin transitions. Because simulation time is virtual, results are exactly
reproducible — there is no flaky-test budget anywhere in this design.
This is the behavioral verification layer for the runtime drivers:
interrupt capture, debounce timing, quadrature decoding, and UART protocol
are all regression-tested this way in `tests/sim/`, and your own firmware
logic can be too. The full script format and the honest scope limits (no
I2C/SPI device models, no electromechanics) are in `docs/simulator.md`.

## 24. Troubleshooting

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

**`ADC channel N is outside board ... range`** — literal channels are
validated per board: the Uno exposes 0–5, the Nano 0–7, the Mega2560 0–15.
If the channel is right for your wiring but wrong for the profile, you are
compiling for the wrong board.

**`pin N is not PWM-capable on board ...`** — only the pins listed in the
message can generate PWM. Pick one of them, or move the signal in hardware.

**`pin N has no external interrupt on board ...`** — interrupt capture only
works on the pins listed in the message (2 and 3 on the Uno/Nano). Other
pins cannot generate external interrupts in hardware — no board profile
change can fix that, because the metadata describes physical wiring.

**Encoder position stays zero** — check that the encoder channels are on
the two pins passed to `AttachQuadrature`, that the encoder outputs are
open-collector or push-pull compatible with the 5 V logic, and that you are
reading `Position` with either of those same pins. Common ground between
encoder and board is required.

**`error[B102]: ... requires capability ...`** — see §19. Pick a board that
provides the capability, or remove the feature.

**avrdude cannot open the port / permission denied** — check `dmesg` for the
device name (`/dev/ttyACM*` vs `/dev/ttyUSB*`), add yourself to the
`dialout` group, and close any serial monitor holding the port.

**Nano clone will not flash** — older bootloaders use 57600 baud; clone the
profile as in §20.

**Program compiles but nothing appears on the serial monitor** — baud must
be 115200 (or the value passed to `uart.Init`/`--baud`), and remember output is CRLF-terminated. If you re-initialized the
UART with `uart.Init`, use that rate instead.

**Flash or RAM overflow at link time** — the `avr-size` enforcement is doing
its job; reduce string/data footprint per §16, or re-check that you are not
accidentally compiling hosted-library-style code.

**`make check` complains about missing AST fields or stdlib symbols** —
your global `SKINK_HOME` points at an older installed stdlib. The Makefile
already pins `SKINK_ROOT` to the canonical checkout; use `make` targets
rather than invoking `skink` manually, or export `SKINK_HOME` pointing at
the canonical repo.
