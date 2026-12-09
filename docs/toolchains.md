# Toolchains and AVR artifacts

baby-skink invokes vendor C toolchains directly. For Arduino Uno/Nano/Mega
family boards the primary path is AVR-GCC + AVR-LibC + AVR binutils; Arduino
CLI is not required for compilation.

## Required AVR tools

- `avr-gcc` — compile and link;
- `avr-objcopy` — ELF to Intel HEX conversion;
- `avr-size` — flash/RAM limit validation;
- `avrdude` — optional hardware upload through `--flash`.

Fedora:

```bash
sudo dnf install avr-gcc avr-binutils avr-libc avrdude
```

Debian/Ubuntu package names are typically:

```bash
sudo apt install gcc-avr binutils-avr avr-libc avrdude
```

The tools must be discoverable through `PATH`. baby-skink probes them before
use and reports a targeted error when one is missing.

## Build outputs

`-o` names the linked ELF output exactly. Generated C is retained beside it as
`<output>.c`. For HEX boards the flashable image is `<output>.hex`:

```bash
./baby-skink --board uno -o firmware examples/uno/blink.skink
# firmware      ELF
# firmware.c    generated C99 translation unit
# firmware.hex  Intel HEX image
```

Treat `-o` as an output stem/path without a format extension. Passing
`-o firmware.hex` will produce the ELF at that literal path and then
`firmware.hex.hex`; this naming edge is documented behavior for now, not a
recommended workflow.

After linking, `avr-size` output is parsed and board resource limits are
enforced. A program that cannot fit in the selected board's flash or static
RAM fails before HEX conversion.

## Flashing

With a board connected and the Arduino bootloader present:

```bash
./baby-skink --board uno --flash --port /dev/ttyACM0 -o firmware examples/uno/blink.skink
```

The Uno/Nano profiles use the `arduino` programmer protocol at 115200 baud.
Mega2560 uses the `wiring` protocol at 115200 baud. Older Nano bootloaders may
require a custom copied profile with `-b 57600`.

Flash commands are profile templates. `$ARTIFACT` expands to the final HEX or
BIN image; `$PORT` expands to the selected serial device.

## Verifying without hardware

When `avr-gcc` is installed, the smoke harness performs real cross-compiles:

```bash
make test
```

Expected artifact checks include both Uno and Mega2560 blink ELF/HEX outputs.
Without AVR tools the harness still tests host compilation, compile-fail
diagnostics, and the missing-tool diagnostic, then skips AVR linking.

A simulator such as `simavr` and hardware-in-loop serial tests are planned but
are not yet part of the required local gate.

## Notes on AVR floating point

The ATmega profiles currently pass `-mdouble=64` so C `double` has the width
expected by Skink `float`/`float64`. This is deliberately explicit: silently
narrowing floating-point semantics to the traditional 32-bit AVR `double`
would be a miscompile. If a future toolchain/profile cannot support the
required representation, floating-point use must be rejected for that target
rather than narrowed silently.
