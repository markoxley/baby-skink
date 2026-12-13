# Project manifests and editor integration

baby-skink uses the nearest `skink.toml` as the project toolchain declaration.
A project is a Baby-Skink project when that file contains a `[baby-skink]`
section. A nearer `skink.toml` without that section is a host Skink project
and deliberately shadows any parent Baby-Skink manifest.

```toml
[package]
name = "weather-node"
version = "0.1.0"
entry = "main.skink"

[target]
env = "bare-metal"
no_std = true
os = "none"
arch = "any"

[baby-skink]
board = "uno"
port = "/dev/ttyACM0"
baud = 115200
```

## Keys consumed by baby-skink

| key | meaning | default |
| --- | --- | --- |
| `[package].entry` | entry source file, relative to the manifest directory | `main.skink` |
| `[baby-skink].board` | board profile passed to the compiler | required in a Baby-Skink project |
| `[baby-skink].port` | serial device used by `--flash` and `--monitor` | empty; required before flash/monitor |
| `[baby-skink].baud` | serial monitor baud rate | `115200` |

Unrelated sections and unknown keys are ignored. In particular, a manifest may
also contain Scales package-manager data; baby-skink does not require the
whole file to be limited to its own small TOML subset.

## Command-line precedence

Explicit command-line arguments remain overrides for one invocation:

- `--board <name>` overrides `[baby-skink].board`;
- `--port <dev>` overrides `[baby-skink].port`;
- `--baud <n>` overrides `[baby-skink].baud`;
- `-o <out>` overrides the project output location;
- naming a source file overrides `[package].entry` for that invocation.

Inside a Baby-Skink project the normal build command is simply:

```bash
baby-skink
```

The default output stem is `.baby-skink/build/firmware` under the project
root. For current AVR boards this produces:

- `.baby-skink/build/firmware` — linked ELF;
- `.baby-skink/build/firmware.c` — generated C99;
- `.baby-skink/build/firmware.hex` — flashable Intel HEX.

`baby-skink --check` uses the same project defaults but writes no output.
`baby-skink --flash` builds and then flashes using the project port unless
`--port` is supplied.

## Serial commands

List likely serial devices:

```bash
baby-skink --list-ports
```

Linux output prefers persistent `/dev/serial/by-id/*` paths when udev provides
them and otherwise scans USB/serial device nodes. macOS uses `cu.*` USB
callout devices. The command exits successfully with empty output when no
device is attached.

Open the integrated monitor:

```bash
baby-skink --monitor
# or outside a project:
baby-skink --monitor --port /dev/ttyACM0 --baud 115200
```

The monitor is bidirectional: bytes typed in the terminal are written to the
device and bytes received from the device are written to the terminal. Ctrl-C
stops the monitor locally. Close the monitor before flashing; most serial
devices cannot be opened by two processes at once, and Arduino-style upload
also resets the board.

Linux permission errors usually mean the user is not in the `dialout` group
(or the equivalent group for the distribution). Log out and back in after
changing group membership.

## Editor-facing informational commands

These commands are stable integration points used by the VS Code extension
and language server:

- `baby-skink --list-boards` — one board name per line;
- `baby-skink --board-info <name>` — line-oriented `key: value` metadata;
- `baby-skink --list-ports` — one device path per line;
- `baby-skink --print-module-home` — absolute/relative path of the Baby-Skink
  module overlay root containing `mcu/` and the no-std `std/` overlay;
- `baby-skink --version` — `baby-skink <semantic-version>`.

The VS Code extension requires baby-skink **0.2.0 or newer**.
