# baby-skink board profiles

baby-skink board support is data-driven. A board is a TOML file under
`boards/`; dropping a valid file into that tree makes it visible to
`baby-skink --list-boards` without changing the compiler.

Board IDs are path names relative to `boards/` without `.toml`, for example
`arduino/uno`. Bare basenames such as `uno` are accepted as a convenience when
unambiguous, but new scripts should use the canonical path form.

## Profile sections

```toml
[identity]
name = "uno"                  # required display/name key
extends = "avr/atmega328p"   # optional parent profile
mcu = "atmega328p"
arch = "avr"
family = "arduino"
vendor = "Arduino"

[resources]
flash_bytes = 32256
ram_bytes = 2048
eeprom_bytes = 1024
cpu_hz = 16000000

[capabilities]
threads = false
float_fmt = false
progmem = true
no_std = true
# Additional keys are allowed and can be read as capabilities.key.

[memory]
pool_bytes = 1536
heap_bytes = 0
stack_bytes = 256

[peripherals]
gpio_count = 20
digital_pin_count = 14
analog_pin_count = 6
onboard_led_pin = 13
adc_channels = 6
spi_count = 1
i2c_count = 1
pwm_pins = [3, 5, 6, 9, 10, 11]

[toolchain]
cc = "avr-gcc"
cflags = ["-mmcu=atmega328p", "-DF_CPU=16000000UL", "-Os"]
ldflags = ["-mmcu=atmega328p", "-Wl,--gc-sections"]

[artifact]
format = "hex"              # elf, hex, or bin
entry = "main"              # main or app_main
runtime_sources = [
    "runtime/core/skink_str.c",
    "runtime/core/skink_print.c",
    "runtime/core/skink_mem.c",
    "runtime/core/skink_panic.c",
    "runtime/arch/avr/avr_uart.c",
    "runtime/arch/avr/avr_gpio.c",
    "runtime/arch/avr/avr_time.c",
    "runtime/arch/avr/avr_mem.c",
    "runtime/board/uno.c",
]

[flash]
tool = "avrdude"
command = "avrdude -c arduino -p atmega328p -P $PORT -b 115200 -U flash:w:$ARTIFACT:i"
port = ""
```

## Inheritance

`identity.extends` names another board profile. The parent is loaded first and
the child is merged over it. Scalar keys and arrays are replaced as units;
there is currently no append/remove operation for arrays. In particular, a
child that changes one runtime source must provide the complete replacement
`artifact.runtime_sources` array, as `boards/arduino/nano.toml` does.

Inheritance depth is capped and cycles/self-inheritance are errors.

## Validation

Loading a board fails when required keys are absent or inconsistent:

- `identity.name` and `identity.arch` must be non-empty;
- `toolchain.cc` must be non-empty;
- `artifact.format` must be `elf`, `hex`, or `bin`;
- `artifact.entry` must be `main` or `app_main`;
- `artifact.runtime_sources` must not be empty;
- positive resource sizes must be positive integers.

Before compiling, the driver also verifies that every runtime source exists.
After linking, constrained boards are checked with the target size tool:
`text + data` must fit in `resources.flash_bytes`, and `data + bss` must fit
in `resources.ram_bytes`. Stack and heap budgets are profile metadata for now;
they are not yet subtracted from the RAM result.

## Peripheral metadata

The `[peripherals]` table is the compile-time contract for hardware access.
Each `mcu/*` module import is gated on the matching metadata: a board that
does not advertise a peripheral rejects the import with a compile-time
error, so firmware can never be miscompiled for hardware that is not there.

Keys consumed by the compiler today:

- `gpio_count`: number of logical GPIO pins, indexing `mcu/gpio` validation.
  Literal pins outside `0..gpio_count-1` are compile errors.
- `uart_count`: nonzero enables `mcu/uart`.
- `adc_channels`: number of ADC mux channels, indexing `mcu/adc` validation.
  Literal channels outside `0..adc_channels-1` are compile errors. Note this
  is genuinely board-specific: the Uno exposes 6 channels while the Nano —
  the same MCU — exposes all 8.
- `i2c_count`, `spi_count`: nonzero enable `mcu/i2c` / `mcu/spi`.
- `pwm_pins`: array of PWM-capable logical pin numbers. A non-empty array
  enables `mcu/pwm`, and literal pins are validated against the table rather
  than a range, because PWM pins are non-contiguous (Uno: 3, 5, 6, 9, 10,
  11; Mega2560: 2-13 plus 44-46).
- `external_interrupts`: array of logical pin numbers wired to the MCU's
  INTn external-interrupt lines. A non-empty array enables `mcu/irq`, and
  literal pins are validated against the table. Note this is a board-level
  wiring fact, not just an MCU fact: the ATmega2560 has eight INT lines but
  the Arduino Mega only exposes six of them on header pins.
- `onboard_led_pin`: logical pin of the board LED, configured as an output
  during board initialization.

Additional keys (e.g. `digital_pins`, `analog_pins`) may be present for
documentation and future use; unknown keys are not errors.

### `[simulator]`

- `core`: the simavr core name (e.g. `atmega328p`) used when executing the
  board's firmware under `--simulate`. Without this section the board
  cannot be simulated and `--simulate` fails with a clear diagnostic. The
  simulation clock is taken from `resources.cpu_hz` — the two must agree
  or all timing evidence is meaningless.
Peripheral metadata declares presence only — the runtime drivers must exist
for the board's architecture, which is why the AVR runtime sources list the
driver translation units explicitly.

## Capabilities

Capabilities are compile-time contracts. A feature must not compile merely
because the syntax is valid when the selected board cannot implement it.

Current core keys:

- `threads`: allows threading syntax to reach implementation-specific lowering.
  It does not mean threading is already implemented by the backend.
- `progmem`: string literals should be placed in flash using the AVR-style
  program-memory representation.
- `no_std`: hosted standard-library modules are rejected unless explicitly
  available in the baby-skink no-std overlay.
- `float_fmt`: floating-point formatting support exists.

New keys can be added without changing the TOML parser. Prefer precise names
such as `wifi`, `ble`, `i2c`, `spi`, `adc`, or `threads` over broad feature
flags. A board must not advertise a capability until the runtime/backend
implementation exists.

## Flash commands

Flash templates are whitespace-split today, so paths/arguments containing
spaces are not supported yet. Substitutions:

- `$PORT`: `--port` value or `[flash].port` default;
- `$OUT`: linked ELF path;
- `$ELF`: linked ELF path;
- `$ARTIFACT`: final artifact path (`.hex` or `.bin` when converted, ELF
  otherwise).

New profiles should use `$ARTIFACT` for the image passed to the flashing tool.
