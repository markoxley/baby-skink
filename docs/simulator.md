# Simulation: testing firmware without hardware

baby-skink can execute compiled firmware in a simulator — the same Intel
HEX image you would flash — so most firmware logic can be developed and
regression-tested without a board on the desk. There are two modes:

- **run mode** (`--simulate`): compile and immediately execute, with the
  firmware's UART output streaming live on your terminal;
- **test mode** (`--simulate --sim-script test.toml`): execute under a
  scripted stimulus timeline and check expectations — reproducible,
  CI-friendly behavioral tests of pin-level firmware behavior.

Simulation is powered by [simavr](https://github.com/buserror/simavr), a
cycle-accurate AVR simulator, through the small bridge program
`sim/simrunner.c`. Everything is virtual-time deterministic: a passing
test passes exactly, every time — there is no flakiness budget.

## Setup

libsimavr is an **optional** dependency — everything except `--simulate`
works without it. Build the runner once:

```bash
# in a source checkout
make sim

# in a release installation
bash "$BABY_SKINK_HOME/sim/build.sh"
```

This clones simavr at a pinned commit into `sim/simavr-src/`, builds
libsimavr, and compiles `sim/simrunner`. Requirements beyond the usual
toolchain: `git`, `gcc`, `make`. If the runner is absent, `--simulate`
fails with a hint and the harness's simulation tests skip cleanly.

## Run mode

```bash
baby-skink --board uno --simulate examples/uno/serial_hello.skink
```

compiles the program and executes it in the simulator. UART output (the
same stream your Raspberry Pi would see over USB) prints live. Bytes you
type are injected into the firmware's UART RX, so simple interactive
firmware is usable. `--sim-runfor <ms>` bounds the virtual execution time
(default 10000 ms); Ctrl-C stops sooner.

What to expect, honestly: GPIO, UART, timers, external interrupts, and the
ADC are modeled well. I2C and SPI peripherals are modeled at the bus level
by simavr but there are no peripheral *devices* attached to them — testing
an I2C sensor meaningfully requires either hardware or a device model,
which is out of scope.

## Test mode

Test mode is where the lasting value is: behavioral regression tests for
firmware logic, runtime drivers, and timing-sensitive code — the layer
that cross-compilation checks cannot reach. A test is a TOML script:

```toml
# tests/sim/bump_sensor.sim.toml
[meta]
firmware = "examples/uno/bump_sensor.skink"   # harness convention
timeout_ms = 2000                              # optional virtual-time budget

[[input]]                # drive pin 2 low at 100 ms (bump press)
at_ms = 100
pin = 2
value = 0

[[input]]                # release at 130 ms
at_ms = 130
pin = 2
value = 1

[[expect]]
uart_contains = "bumps: 1"
```

Run it directly:

```bash
baby-skink --board uno --simulate --sim-script tests/sim/bump_sensor.sim.toml \
    examples/uno/bump_sensor.skink
```

prints `sim: PASS (1 expectations)` and exits zero, or prints
`sim: FAIL — <what mismatched>` and exits nonzero. The harness runs every
`tests/sim/*.sim.toml` automatically, using each script's `meta.firmware`.

### Stimulus kinds (`[[input]]`)

Every input entry has `at_ms` — when in virtual time it happens — plus one
stimulus:

| keys | effect |
| --- | --- |
| `pin`, `value` | drive a digital input pin to 0/1 |
| `uart_text` | inject a string into UART RX, one byte per millisecond |
| `uart_byte` | inject one raw byte (0–255) into UART RX |
| `adc`, `millivolts` | set an ADC channel's input voltage (0–5000 mV; conversion is ratiometric to the 5 V AVcc, so 2500 mV reads as count 511) |
| `quad_a`, `quad_b`, `quad_steps`, `quad_period_us`, `quad_direction` | generate a quadrature encoder waveform on a pin pair |

Pins and ADC channels are validated against the target board's metadata at
compile time — a test written for impossible hardware fails loudly instead
of silently stimulating nothing.

### Reactive rules (`[[rule]]`)

Pure timelines cannot express sensors that respond to the firmware — an
ultrasonic rangefinder answers *whenever it is triggered*, not at a fixed
time. Reactive rules close that gap:

```toml
[[rule]]
on_pin = 5          # when pin 5...
edge = "rise"       # ...rises (the firmware's trigger pulse)...
pulse_pin = 6       # ...then drive pin 6...
pulse_level = "high"
width_us = 12000    # ...high for 12 ms...
after_us = 250      # ...starting 250 us later
```

This one primitive covers echo-style sensors generically: the firmware's
own timing becomes part of what is tested rather than being baked into the
script, so scripts survive refactoring.

### Expectations (`[[expect]]`)

| keys | passes when |
| --- | --- |
| `uart_contains` | the firmware's UART output contains the string |
| `uart_not_contains` | it does not |
| `uart_equals` | the entire byte stream equals the string exactly |
| `pin`, `count` | the firmware drove exactly `count` rising edges on the pin |

Pin-transition expectations are how step-generation firmware is verified:
step pulses are evidence in the event log even when there is nothing to
print. Matching is exact — virtual time is deterministic, so there is no
need for tolerances.

## How it fits together

```
your script.toml ──▶ baby-skink ──▶ line protocol ──▶ simrunner (simavr)
                                                        │
UART bytes + pin transitions + timestamps ◀── event log ──┘
        │
        ▼
baby-skink evaluates [[expect]] entries and reports PASS/FAIL
```

simrunner is deliberately dumb: it executes a tiny line protocol
(`at <us> pin|uart|adc|quad ...`, `on pin ... pulse ...`, `runfor`) and
records a timestamped event log. Everything user-facing — TOML, validation,
diagnostics, expectation matching — lives in the compiler where string
handling is easy and unit-tested. If you are curious, the raw protocol and
event log for any run are preserved beside the output as `<out>.simproto`
and `<out>.simlog`.

## Scope and limitations

- Simulation validates **logic and timing**, not electronics. It cannot
  tell you a pull-up is missing, a motor draws too much current, or a
  sensor is wired to the wrong pin. Hardware-in-loop testing remains
  essential for anything electromechanical.
- I2C/SPI *devices* are not simulated (the buses exist but nothing is
  attached); drivers for those buses are still verified by compile-time
  and review-level evidence plus hardware tests.
- The atmega2560 core boots and runs correctly in current testing, but
  simavr's coverage of its peripherals is thinner than the 328p's; treat
  Mega simulation results with correspondingly more suspicion.
- There is no debugger integration yet — for the small firmware this
  toolchain targets, well-instrumented tests beat breakpoint debugging
  most of the time, and the event log *is* a timestamped execution trace.
