#!/usr/bin/env bash
# Copyright 2026 Mark Oxley. All rights reserved.
#
# Project: baby-skink — MCU-targeting Skink compiler: reuses the
#          canonical Skink resolver and type checker, lowers checked
#          programs to portable C99, and links them with a modular
#          board-specific runtime through the target's vendor toolchain.
#
# File:    tests/harness.sh
# Purpose: baby-skink smoke/regression harness.
# Author:  Mark Oxley
# Created: 2026
#
# SPDX-License-Identifier: MIT
#
# See the LICENSE file in the repository root for the full license text.
#
# Tests board discovery, host end-to-end compilation, strict capability
# failures, generated-C mode, and AVR artifact generation when avr-gcc is
# available. The harness intentionally skips hardware/toolchain tests rather
# than treating a missing cross-compiler as a product failure.
set -euo pipefail

# Run from the baby-skink project root regardless of the caller's cwd so
# that ./baby-skink, boards/, examples/ and tests/ all resolve.
cd "$(dirname "$0")/.."
root="$PWD"
mkdir -p .baby-skink/test

pass=0
fail=0

# Record a passing test named by the first argument.
ok() {
    printf 'ok %s\n' "$1"
    pass=$((pass + 1))
}

# Record a failing test named by the first argument.
bad() {
    printf 'not ok %s\n' "$1"
    fail=$((fail + 1))
}

# sha256_file abstracts the Linux/macOS checksum-tool difference for test
# fixture generation. Arguments are files to hash.
sha256_file() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$@"
    else
        shasum -a 256 "$@"
    fi
}

# run_host_test compiles a Skink program for the host board, runs the
# resulting binary, and compares stdout byte-for-byte with the expected text.
# Arguments are: test label, source path, output basename, expected stdout.
run_host_test() {
    label="$1"
    src="$2"
    slug="$3"
    expected="$4"
    if ./baby-skink --board host -o ".baby-skink/test/$slug" "$src" >".baby-skink/test/$slug-build.log" 2>&1 && \
       ".baby-skink/test/$slug" > ".baby-skink/test/$slug.out" && \
       printf '%b' "$expected" | cmp -s - ".baby-skink/test/$slug.out"; then
        ok "$label"
    else
        bad "$label"
        cat ".baby-skink/test/$slug-build.log" >&2 || true
        cat ".baby-skink/test/$slug.out" >&2 || true
    fi
}

# expect_compile_fail verifies that a fixture fails compilation and that all
# remaining fixed-string arguments appear in the compiler's combined output.
# Arguments are: test label, board, source path, then one or more required
# diagnostic fragments.
expect_compile_fail() {
    label="$1"
    board="$2"
    src="$3"
    shift 3
    slug="$(basename "$src" .skink)"
    log=".baby-skink/test/cf-$slug.out"
    if ./baby-skink --board "$board" --check "$src" >"$log" 2>&1; then
        bad "$label"
        return
    fi
    missing=""
    for pattern in "$@"; do
        if ! grep -qF "$pattern" "$log"; then
            missing="$missing $pattern"
        fi
    done
    if [ -z "$missing" ]; then
        ok "$label"
    else
        bad "$label"
        printf 'missing diagnostic fragments:%s\n' "$missing" >&2
        cat "$log" >&2
    fi
}

# ---- package and runtime unit tests ----------------------------------
# Compiler packages are unit-tested as hosted Skink modules, while the C
# runtime ABI is tested directly with the host C compiler. Keeping these at
# the start makes low-level failures visible before slower end-to-end tests.

if bash tests/unit.sh >.baby-skink/test/unit.log 2>&1; then
    ok "compiler package unit suites pass"
else
    bad "compiler package unit suites pass"
    cat .baby-skink/test/unit.log >&2
fi

if bash tests/runtime.sh >.baby-skink/test/runtime.log 2>&1; then
    ok "host runtime ABI unit tests pass"
else
    bad "host runtime ABI unit tests pass"
    cat .baby-skink/test/runtime.log >&2
fi

# ---- board discovery ------------------------------------------------
# The TOML board database must resolve the well-known board names.

if ./baby-skink --list-boards | grep -q '^arduino/uno$'; then
    ok "list-boards includes arduino/uno"
else
    bad "list-boards includes arduino/uno"
fi

if ./baby-skink --board-info uno | grep -q '^mcu: atmega328p$'; then
    ok "uno resolves to atmega328p"
else
    bad "uno resolves to atmega328p"
fi

if ./baby-skink --list-boards >.baby-skink/test/list-boards.out && \
   printf 'arduino/mega2560\narduino/nano\narduino/uno\navr/atmega2560\navr/atmega328p\nhost\n' | cmp -s - .baby-skink/test/list-boards.out; then
    ok "board discovery is recursive and sorted"
else
    bad "board discovery is recursive and sorted"
    cat .baby-skink/test/list-boards.out >&2 || true
fi

if ./baby-skink --list-caps uno >.baby-skink/test/uno-caps.out && \
   printf 'threads=false\nfloat_fmt=false\nprogmem=true\nno_std=true\n' | cmp -s - .baby-skink/test/uno-caps.out; then
    ok "uno inherited capabilities are exact"
else
    bad "uno inherited capabilities are exact"
    cat .baby-skink/test/uno-caps.out >&2 || true
fi

if ./baby-skink --version >.baby-skink/test/version.out && \
   ./baby-skink -version >.baby-skink/test/version-single-dash.out && \
   cmp -s .baby-skink/test/version.out .baby-skink/test/version-single-dash.out && \
   printf 'baby-skink %s\n' "$(cat version.txt)" | cmp -s - .baby-skink/test/version.out; then
    ok "compiled-in version matches version.txt through both spellings"
else
    bad "compiled-in version matches version.txt through both spellings"
fi

# ---- command-line error surface --------------------------------------
# Usage, informational-command failures, and board-loading errors are part
# of the compiler ABI: scripts depend on a nonzero status plus actionable
# text rather than a panic or silent success.

if ! ./baby-skink >.baby-skink/test/usage-noargs.out 2>&1 && \
   grep -q '^usage: baby-skink' .baby-skink/test/usage-noargs.out; then
    ok "missing arguments print usage and fail"
else
    bad "missing arguments print usage and fail"
    cat .baby-skink/test/usage-noargs.out >&2 || true
fi

if ! ./baby-skink --help >.baby-skink/test/usage-help.out 2>&1 && \
   grep -q '^usage: baby-skink' .baby-skink/test/usage-help.out; then
    ok "help prints usage with nonzero scripting status"
else
    bad "help prints usage with nonzero scripting status"
    cat .baby-skink/test/usage-help.out >&2 || true
fi

if ! ./baby-skink --board definitely-missing --check examples/common/hello.skink >.baby-skink/test/unknown-board.out 2>&1 && \
   grep -q '^unknown board: definitely-missing' .baby-skink/test/unknown-board.out; then
    ok "unknown compile board is diagnosed"
else
    bad "unknown compile board is diagnosed"
    cat .baby-skink/test/unknown-board.out >&2 || true
fi

if ! ./baby-skink --board-info definitely-missing >.baby-skink/test/unknown-info.out 2>&1 && \
   grep -q '^unknown board: definitely-missing' .baby-skink/test/unknown-info.out; then
    ok "unknown board-info target is diagnosed"
else
    bad "unknown board-info target is diagnosed"
    cat .baby-skink/test/unknown-info.out >&2 || true
fi

if ! ./baby-skink --list-caps definitely-missing >.baby-skink/test/unknown-caps.out 2>&1 && \
   grep -q '^unknown board: definitely-missing' .baby-skink/test/unknown-caps.out; then
    ok "unknown capability target is diagnosed"
else
    bad "unknown capability target is diagnosed"
    cat .baby-skink/test/unknown-caps.out >&2 || true
fi

# ---- project manifest and editor-facing CLI contract -------------------
# Project mode is the extension's build contract: no source or board arguments
# are needed inside a folder whose nearest skink.toml contains [baby-skink].
projroot=".baby-skink/test/project-host"
mkdir -p "$projroot"
cat >"$projroot/skink.toml" <<'EOF_PROJECT_TOML'
[package]
name = "project-host"
entry = "main.skink"

[baby-skink]
board = "host"
port = ""
baud = 115200
EOF_PROJECT_TOML
cat >"$projroot/main.skink" <<'EOF_PROJECT_SKINK'
module main
import "std/io"
fn main() -> int {
    io.PrintLine("project harness hello")
    return 0
}
EOF_PROJECT_SKINK

if (cd "$projroot" && "$root/baby-skink" >build.log 2>&1) && \
   [ -x "$projroot/.baby-skink/build/firmware" ] && \
   "$projroot/.baby-skink/build/firmware" >"$projroot/run.out" && \
   printf 'project harness hello\n' | cmp -s - "$projroot/run.out"; then
    ok "project build uses manifest board and default output"
else
    bad "project build uses manifest board and default output"
    cat "$projroot/build.log" >&2 || true
fi

if (cd "$projroot" && ! "$root/baby-skink" --board definitely-missing >override.log 2>&1) && \
   grep -q '^unknown board: definitely-missing' "$projroot/override.log"; then
    ok "explicit board flag overrides project board"
else
    bad "explicit board flag overrides project board"
    cat "$projroot/override.log" >&2 || true
fi

badproj=".baby-skink/test/project-missing-board"
mkdir -p "$badproj"
cat >"$badproj/skink.toml" <<'EOF_BAD_TOML'
[baby-skink]
port = ""
EOF_BAD_TOML
cat >"$badproj/main.skink" <<'EOF_BAD_SKINK'
module main
fn main() -> int { return 0 }
EOF_BAD_SKINK
if (cd "$badproj" && ! "$root/baby-skink" --check >build.log 2>&1) && \
   grep -q '\[baby-skink\]\.board is required' "$badproj/build.log"; then
    ok "baby project without board is an actionable error"
else
    bad "baby project without board is an actionable error"
    cat "$badproj/build.log" >&2 || true
fi

if env -u BABY_SKINK_HOME ./baby-skink --print-module-home >.baby-skink/test/module-home.out && \
   printf '%s\n' "$root/home" | cmp -s - .baby-skink/test/module-home.out; then
    ok "print-module-home reports the development overlay root"
else
    bad "print-module-home reports the development overlay root"
    cat .baby-skink/test/module-home.out >&2 || true
fi

if ./baby-skink --board-info uno >.baby-skink/test/uno-info-editor.out && \
   grep -q '^vendor: Arduino$' .baby-skink/test/uno-info-editor.out && \
   grep -q '^flash_tool: avrdude$' .baby-skink/test/uno-info-editor.out && \
   grep -q '^cpu_hz: 16000000$' .baby-skink/test/uno-info-editor.out && \
   grep -q '^simulator_core: atmega328p$' .baby-skink/test/uno-info-editor.out; then
    ok "board-info exposes editor metadata"
else
    bad "board-info exposes editor metadata"
    cat .baby-skink/test/uno-info-editor.out >&2 || true
fi

if ./baby-skink --list-ports >.baby-skink/test/ports.out 2>.baby-skink/test/ports.err; then
    ok "list-ports succeeds even when no serial device is attached"
else
    bad "list-ports succeeds even when no serial device is attached"
    cat .baby-skink/test/ports.err >&2 || true
fi

if [ -x ./baby-skink-serial ]; then
    ok "serial monitor helper builds beside the compiler"
else
    bad "serial monitor helper builds beside the compiler"
fi

if command -v python3 >/dev/null 2>&1; then
    if BABY_SKINK_SERIAL="$root/baby-skink-serial" python3 tests/serial_test.py >.baby-skink/test/serial-pty.log 2>&1; then
        ok "serial monitor helper copies bytes bidirectionally over a PTY"
    else
        bad "serial monitor helper copies bytes bidirectionally over a PTY"
        cat .baby-skink/test/serial-pty.log >&2 || true
    fi
else
    echo "ok serial monitor PTY test skipped (python3 not installed)"
fi

# ---- host end-to-end compilation ------------------------------------
# Each test compiles a tests/language (or examples) program for the host
# board, runs it, and compares stdout byte-for-byte with `cmp -s` against
# the expected output; on failure the build log is echoed to stderr.

if ./baby-skink --board host -o .baby-skink/test/hello examples/common/hello.skink >.baby-skink/test/hello-build.log 2>&1 && \
   .baby-skink/test/hello > .baby-skink/test/hello.out && \
   grep -q 'hello from baby-skink' .baby-skink/test/hello.out && \
   grep -q '^42$' .baby-skink/test/hello.out; then
    ok "host hello compiles and runs"
else
    bad "host hello compiles and runs"
    cat .baby-skink/test/hello-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/control tests/language/control.skink >.baby-skink/test/control-build.log 2>&1 && \
   .baby-skink/test/control > .baby-skink/test/control.out && \
   printf 'total=7\nn=2\n' | cmp -s - .baby-skink/test/control.out; then
    ok "host control-flow program compiles and runs"
else
    bad "host control-flow program compiles and runs"
    cat .baby-skink/test/control-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/until tests/language/until.skink >.baby-skink/test/until-build.log 2>&1 && \
   .baby-skink/test/until > .baby-skink/test/until.out && \
   printf 'i=4\n' | cmp -s - .baby-skink/test/until.out; then
    ok "until loop compiles and runs"
else
    bad "until loop compiles and runs"
    cat .baby-skink/test/until-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/globals tests/language/globals_aliases_switch.skink >.baby-skink/test/globals-build.log 2>&1 && \
   .baby-skink/test/globals > .baby-skink/test/globals.out && \
   printf 'ready\nok\n' | cmp -s - .baby-skink/test/globals.out; then
    ok "globals aliases and switch compile and run"
else
    bad "globals aliases and switch compile and run"
    cat .baby-skink/test/globals-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/scalars tests/language/scalars.skink >.baby-skink/test/scalars-build.log 2>&1 && \
   .baby-skink/test/scalars > .baby-skink/test/scalars.out && \
   printf 'true\nfalse\n' | cmp -s - .baby-skink/test/scalars.out; then
    ok "boolean scalar printing compiles and runs"
else
    bad "boolean scalar printing compiles and runs"
    cat .baby-skink/test/scalars-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/switch-general tests/language/switch_general.skink >.baby-skink/test/switch-general-build.log 2>&1 && \
   .baby-skink/test/switch-general > .baby-skink/test/switch-general.out && \
   printf 'ok\n' | cmp -s - .baby-skink/test/switch-general.out; then
    ok "general switch forms compile and run"
else
    bad "general switch forms compile and run"
    cat .baby-skink/test/switch-general-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/arc-strings tests/language/arc_strings.skink >.baby-skink/test/arc-strings-build.log 2>&1 && \
   .baby-skink/test/arc-strings > .baby-skink/test/arc-strings.out && \
   printf 'hello ARC!\narc-ok\n' | cmp -s - .baby-skink/test/arc-strings.out; then
    ok "string ARC is balanced across control flow"
else
    bad "string ARC is balanced across control flow"
    cat .baby-skink/test/arc-strings-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/arc-structs tests/language/arc_structs.skink >.baby-skink/test/arc-structs-build.log 2>&1 && \
   .baby-skink/test/arc-structs > .baby-skink/test/arc-structs.out && \
   printf 'done\nstruct-arc-ok\n' | cmp -s - .baby-skink/test/arc-structs.out; then
    ok "struct ARC is balanced for strings and nesting"
else
    bad "struct ARC is balanced for strings and nesting"
    cat .baby-skink/test/arc-structs-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/arc-errors tests/language/arc_errors.skink >.baby-skink/test/arc-errors-build.log 2>&1 && \
   .baby-skink/test/arc-errors > .baby-skink/test/arc-errors.out && \
   printf 'bad!\nnext?\nerror-arc-ok\n' | cmp -s - .baby-skink/test/arc-errors.out; then
    ok "errors.Error ARC is balanced including empty assignment"
else
    bad "errors.Error ARC is balanced including empty assignment"
    cat .baby-skink/test/arc-errors-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/eval-order tests/language/eval_order.skink >.baby-skink/test/eval-order-build.log 2>&1 && \
   .baby-skink/test/eval-order > .baby-skink/test/eval-order.out && \
   printf 'order-ok\n' | cmp -s - .baby-skink/test/eval-order.out; then
    ok "nested calls evaluate in source order"
else
    bad "nested calls evaluate in source order"
    cat .baby-skink/test/eval-order-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/shortcircuit tests/language/shortcircuit.skink >.baby-skink/test/shortcircuit-build.log 2>&1 && \
   .baby-skink/test/shortcircuit > .baby-skink/test/shortcircuit.out && \
   printf 'short-ok\n' | cmp -s - .baby-skink/test/shortcircuit.out; then
    ok "short-circuit evaluation preserves ordering and ARC cleanup"
else
    bad "short-circuit evaluation preserves ordering and ARC cleanup"
    cat .baby-skink/test/shortcircuit-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/methods tests/language/methods.skink >.baby-skink/test/methods-build.log 2>&1 && \
   .baby-skink/test/methods > .baby-skink/test/methods.out && \
   printf 'method\nmethods-ok\n' | cmp -s - .baby-skink/test/methods.out; then
    ok "value and pointer receiver methods preserve behavior and ARC"
else
    bad "value and pointer receiver methods preserve behavior and ARC"
    cat .baby-skink/test/methods-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/multi-return tests/language/multi_return.skink >.baby-skink/test/multi-return-build.log 2>&1 && \
   .baby-skink/test/multi-return > .baby-skink/test/multi-return.out && \
   printf 'multi-ok\n' | cmp -s - .baby-skink/test/multi-return.out; then
    ok "multi-return declarations assignments passthrough and error propagation work"
else
    bad "multi-return declarations assignments passthrough and error propagation work"
    cat .baby-skink/test/multi-return-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/multi-arc tests/language/multi_arc.skink >.baby-skink/test/multi-arc-build.log 2>&1 && \
   .baby-skink/test/multi-arc > .baby-skink/test/multi-arc.out && \
   printf 'abcdef\nmulti-arc-ok\n' | cmp -s - .baby-skink/test/multi-arc.out; then
    ok "multi-return strings and errors preserve ARC balance"
else
    bad "multi-return strings and errors preserve ARC balance"
    cat .baby-skink/test/multi-arc-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/multi-methods tests/language/multi_methods.skink >.baby-skink/test/multi-methods-build.log 2>&1 && \
   .baby-skink/test/multi-methods > .baby-skink/test/multi-methods.out && \
   printf 'multi-methods-ok\n' | cmp -s - .baby-skink/test/multi-methods.out; then
    ok "multi-return struct methods work for value and pointer receivers"
else
    bad "multi-return struct methods work for value and pointer receivers"
    cat .baby-skink/test/multi-methods-build.log >&2 || true
fi

if ./baby-skink --board host -o .baby-skink/test/wide-prop tests/language/multi_errorprop_wide.skink >.baby-skink/test/wide-prop-build.log 2>&1 && \
   .baby-skink/test/wide-prop > .baby-skink/test/wide-prop.out && \
   printf 'wide-prop-ok\n' | cmp -s - .baby-skink/test/wide-prop.out; then
    ok "error propagation supports wide multi-return tuples and ARC"
else
    bad "error propagation supports wide multi-return tuples and ARC"
    cat .baby-skink/test/wide-prop-build.log >&2 || true
fi

run_host_test "nested early returns preserve ARC cleanup" tests/language/arc_early_return.skink arc-early-return 'arc-early-return-ok
'
run_host_test "owned globals initialize and reassign without leaks" tests/language/arc_globals.skink arc-globals 'arc-globals-ok
'
run_host_test "owned tuple elements preserve ARC semantics" tests/language/tuple_owned.skink tuple-owned 'tuple-owned-ok
'
run_host_test "temporary and chained method receivers compile and run" tests/language/method_temporaries.skink method-temporaries 'method-temporaries-ok
'
run_host_test "scalar arithmetic bitwise conversion and escapes work" tests/language/scalar_ops.skink scalar-ops 'scalar-ops-ok
'
run_host_test "wide literals if-init aliases and zero-arg print work" tests/language/wide_if_print.skink wide-if-print 'edge-ok

'
run_host_test "struct pointer and error tuples work" tests/language/tuple_struct_error.skink tuple-struct-error 'tuple-ptr-ok
'
run_host_test "constants enums while loops blocks and break work" tests/language/const_enum_while.skink const-enum-while 'const-while-ok
'
run_host_test "mapped stdlib calls and multi-arg print work" tests/language/std_mapped.skink std-mapped 'mapped7true
tail0
mapped-ok
'
run_host_test "return nil blank assignment empty structs and tuple values work" tests/language/return_edge_cases.skink return-edge-cases 'edge-ok
'
run_host_test "cross-module constants enums globals and functions work" tests/language/cross_module/main.skink cross-module 'cross-module-ok
'

# ---- generated-C mode ------------------------------------------------
# --emit-c must emit a self-contained C translation unit including the
# runtime header reference.

if ./baby-skink --board host --emit-c examples/common/hello.skink > .baby-skink/test/hello-emitted.c 2>.baby-skink/test/emit-c.err && \
   grep -q 'main_skink' .baby-skink/test/hello-emitted.c && \
   grep -q '#include "skink_rt.h"' .baby-skink/test/hello-emitted.c; then
    ok "--emit-c emits a C translation unit"
else
    bad "--emit-c emits a C translation unit"
    cat .baby-skink/test/emit-c.err >&2 || true
fi

if ! grep -q 'PROGMEM' .baby-skink/test/hello-emitted.c; then
    ok "host generated C keeps literals in RAM"
else
    bad "host generated C keeps literals in RAM"
fi

if ./baby-skink --board uno --emit-c examples/common/hello.skink > .baby-skink/test/hello-uno-emitted.c 2>.baby-skink/test/emit-uno-c.err && \
   grep -q 'PROGMEM' .baby-skink/test/hello-uno-emitted.c && \
   grep -q 'skink_str_lit_pgm' .baby-skink/test/hello-uno-emitted.c; then
    ok "uno generated C places string literals in PROGMEM"
else
    bad "uno generated C places string literals in PROGMEM"
    cat .baby-skink/test/emit-uno-c.err >&2 || true
fi

# ---- working-directory independence ----------------------------------
# Compilation must work when invoked from outside the project directory.

if (cd /tmp && "$root/baby-skink" --board host -o "$root/.baby-skink/test/outside" "$root/examples/common/hello.skink" >"$root/.baby-skink/test/outside.log" 2>&1) && \
   "$root/.baby-skink/test/outside" | grep -q 'hello from baby-skink'; then
    ok "host compilation works outside the project directory"
else
    bad "host compilation works outside the project directory"
    cat .baby-skink/test/outside.log >&2 || true
fi

if ./baby-skink --board-info uno >.baby-skink/test/uno-info.out && \
   grep -q '^name: uno$' .baby-skink/test/uno-info.out && \
   grep -q '^mcu: atmega328p$' .baby-skink/test/uno-info.out && \
   grep -q '^arch: avr$' .baby-skink/test/uno-info.out && \
   grep -q '^family: arduino$' .baby-skink/test/uno-info.out && \
   grep -q '^cc: avr-gcc$' .baby-skink/test/uno-info.out && \
   grep -q '^entry: main$' .baby-skink/test/uno-info.out && \
   grep -q '^artifact: hex$' .baby-skink/test/uno-info.out && \
   grep -q "^profile: $root/boards/arduino/uno.toml$" .baby-skink/test/uno-info.out; then
    ok "board-info reports the complete inherited uno profile"
else
    bad "board-info reports the complete inherited uno profile"
    cat .baby-skink/test/uno-info.out >&2 || true
fi

rm -f .baby-skink/test/check-only .baby-skink/test/check-only.c
if ./baby-skink --board host --check -o .baby-skink/test/check-only examples/common/hello.skink >.baby-skink/test/check-only.log 2>&1 && \
   test ! -e .baby-skink/test/check-only && test ! -e .baby-skink/test/check-only.c; then
    ok "--check bypasses toolchain and artifact creation"
else
    bad "--check bypasses toolchain and artifact creation"
    cat .baby-skink/test/check-only.log >&2 || true
fi

rm -f .baby-skink/test/emit-only .baby-skink/test/emit-only.c
if ./baby-skink --board host --emit-c -o .baby-skink/test/emit-only examples/common/hello.skink >.baby-skink/test/emit-only.log 2>&1 && \
   grep -q 'main_skink' .baby-skink/test/emit-only.log && \
   test ! -e .baby-skink/test/emit-only && test ! -e .baby-skink/test/emit-only.c; then
    ok "--emit-c bypasses toolchain and artifact creation"
else
    bad "--emit-c bypasses toolchain and artifact creation"
    cat .baby-skink/test/emit-only.log >&2 || true
fi

# ---- strict capability/compile-failure diagnostics -------------------
# Each compilefail test must FAIL to compile for the given board, and the
# diagnostic must name the specific capability or restriction involved.
# A successful compile where a failure is expected is itself a failure.

if ./baby-skink --board uno --check tests/compilefail/uno_spawn.skink >.baby-skink/test/spawn.out 2>&1; then
    bad "uno spawn is rejected"
else
    if grep -q 'requires capability `threads`' .baby-skink/test/spawn.out; then
        ok "uno spawn is rejected with a threads diagnostic"
    else
        bad "uno spawn diagnostic mentions threads"
        cat .baby-skink/test/spawn.out >&2
    fi
fi

if ./baby-skink --board uno --check tests/compilefail/uno_channel.skink >.baby-skink/test/channel.out 2>&1; then
    bad "uno channel is rejected"
else
    if grep -q 'chan.*requires capability `threads`' .baby-skink/test/channel.out; then
        ok "uno channel is rejected with a threads diagnostic"
    else
        bad "uno channel diagnostic mentions threads"
        cat .baby-skink/test/channel.out >&2
    fi
fi

if ./baby-skink --board uno --check tests/compilefail/uno_fs.skink >.baby-skink/test/fs.out 2>&1; then
    bad "uno std/fs import is rejected"
else
    if grep -q 'std/fs' .baby-skink/test/fs.out; then
        ok "uno std/fs import is rejected"
    else
        bad "uno std/fs diagnostic names the import"
        cat .baby-skink/test/fs.out >&2
    fi
fi

if ./baby-skink --board uno --check tests/compilefail/uno_bad_pin.skink >.baby-skink/test/bad-pin.out 2>&1; then
    bad "uno invalid literal GPIO pin is rejected"
else
    if grep -q 'GPIO pin 20' .baby-skink/test/bad-pin.out; then
        ok "uno invalid literal GPIO pin is rejected"
    else
        bad "uno invalid GPIO diagnostic names the pin"
        cat .baby-skink/test/bad-pin.out >&2
    fi
fi

if ./baby-skink --board host --check tests/compilefail/host_gpio.skink >.baby-skink/test/host-gpio.out 2>&1; then
    bad "host GPIO import is rejected"
else
    if grep -q 'mcu/gpio' .baby-skink/test/host-gpio.out; then
        ok "host GPIO import is rejected"
    else
        bad "host GPIO diagnostic names mcu/gpio"
        cat .baby-skink/test/host-gpio.out >&2
    fi
fi

if ./baby-skink --board host --check tests/compilefail/host_uart.skink >.baby-skink/test/host-uart.out 2>&1; then
    bad "host UART import is rejected"
else
    if grep -q 'mcu/uart' .baby-skink/test/host-uart.out; then
        ok "host UART import is rejected"
    else
        bad "host UART diagnostic names mcu/uart"
        cat .baby-skink/test/host-uart.out >&2
    fi
fi

# Each host peripheral import must be rejected with a diagnostic naming
# the module: the host smoke target has no physical buses.
for mod in adc i2c spi pwm irq; do
    if ./baby-skink --board host --check "tests/compilefail/host_$mod.skink" >".baby-skink/test/host-$mod.out" 2>&1; then
        bad "host mcu/$mod import is rejected"
    else
        if grep -q "mcu/$mod" ".baby-skink/test/host-$mod.out"; then
            ok "host mcu/$mod import is rejected"
        else
            bad "host mcu/$mod diagnostic names the module"
            cat ".baby-skink/test/host-$mod.out" >&2
        fi
    fi
done

# Literal peripheral arguments outside board metadata are compile errors.
expect_compile_fail "uno out-of-range ADC channel is rejected" uno tests/compilefail/uno_bad_adc_channel.skink \
    "ADC channel 6" "range 0..5"
expect_compile_fail "uno non-PWM pin is rejected" uno tests/compilefail/uno_bad_pwm_pin.skink \
    "pin 4 is not PWM-capable" "3, 5, 6, 9, 10, 11"
expect_compile_fail "mega2560 non-PWM pin is rejected" mega2560 tests/compilefail/mega_bad_pwm_pin.skink \
    "pin 14 is not PWM-capable"
expect_compile_fail "uno non-interrupt pin is rejected" uno tests/compilefail/uno_bad_irq_pin.skink \
    "pin 4 has no external interrupt" "interrupt pins: 2, 3"
expect_compile_fail "identical quadrature pins are rejected" uno tests/compilefail/uno_same_quad_pins.skink \
    "quadrature channels must be two distinct pins"

# The same fixtures must be ACCEPTED on boards whose metadata permits them:
# the Nano exposes 8 ADC channels and the Mega drives PWM on pin 4. These
# positive controls prove the rejections are board-data-driven rather than
# hard-coded.
if ./baby-skink --board nano --check tests/compilefail/uno_bad_adc_channel.skink >/dev/null 2>&1; then
    ok "nano accepts ADC channel 6 (board-data-driven validation)"
else
    bad "nano accepts ADC channel 6 (board-data-driven validation)"
fi
if ./baby-skink --board mega2560 --check tests/compilefail/uno_bad_pwm_pin.skink >/dev/null 2>&1; then
    ok "mega2560 accepts PWM on pin 4 (board-data-driven validation)"
else
    bad "mega2560 accepts PWM on pin 4 (board-data-driven validation)"
fi
if ./baby-skink --board mega2560 --check tests/compilefail/uno_bad_irq_pin.skink >/dev/null 2>&1; then
    bad "mega2560 rejects interrupt on pin 4 (interrupt pins differ from PWM)"
else
    ok "mega2560 rejects interrupt on pin 4 (interrupt pins differ from PWM)"
fi

if ./baby-skink --board host --check tests/compilefail/errorprop_no_error_return.skink >.baby-skink/test/errorprop-no-error.out 2>&1; then
    bad "error propagation without an error return is rejected"
else
    if grep -q 'requires the enclosing function to return an error' .baby-skink/test/errorprop-no-error.out; then
        ok "invalid error propagation is rejected by the checker"
    else
        bad "invalid error propagation diagnostic names the requirement"
        cat .baby-skink/test/errorprop-no-error.out >&2
    fi
fi

if ./baby-skink --board host --check tests/compilefail/static_method.skink >.baby-skink/test/static-method.out 2>&1; then
    bad "static methods are rejected"
else
    if grep -q 'static method' .baby-skink/test/static-method.out; then
        ok "static methods are rejected with a diagnostic"
    else
        bad "static method diagnostic names the restriction"
        cat .baby-skink/test/static-method.out >&2
    fi
fi

expect_compile_fail "entry main with parameters is rejected" host tests/compilefail/entry_bad_param.skink \
    "entry function 'main' must not have parameters"
expect_compile_fail "entry main with string return is rejected" host tests/compilefail/entry_bad_return.skink \
    "entry function must return int or nothing"
expect_compile_fail "entry main with multiple returns is rejected" host tests/compilefail/entry_multi_return.skink \
    "entry function must return int or nothing"
expect_compile_fail "extern multi-return functions are rejected" host tests/compilefail/extern_multi_return.skink \
    "extern functions with multiple return values are not supported by the C emitter"
expect_compile_fail "defer is rejected explicitly" host tests/compilefail/defer.skink \
    "defer is not yet implemented in the C emitter"
expect_compile_fail "host select is rejected explicitly" host tests/compilefail/host_select.skink \
    "select is not yet implemented in the C emitter"
expect_compile_fail "indexing is rejected explicitly" host tests/compilefail/indexing.skink \
    "indexing is not yet implemented in the C emitter"
expect_compile_fail "slicing is rejected explicitly" host tests/compilefail/slicing.skink \
    "slicing is not yet implemented in the C emitter"
expect_compile_fail "array literals are rejected explicitly" host tests/compilefail/array_literal.skink \
    "array/slice literals is not yet implemented in the C emitter"
expect_compile_fail "map literal parser failure is preserved" host tests/compilefail/map_literal.skink \
    "unexpected token in expression"
expect_compile_fail "exponentiation is rejected explicitly" host tests/compilefail/exponentiation.skink \
    "exponentiation is not yet implemented in the C emitter"
expect_compile_fail "error propagation requires multi-return callee" host tests/compilefail/errorprop_callee_single_return.skink \
    "? requires a function that returns multiple values with error as the last"
expect_compile_fail "error propagation requires trailing error" host tests/compilefail/errorprop_callee_error_not_last.skink \
    "? requires the callee to return an error as the last value"
expect_compile_fail "mixed-sign comparisons require explicit conversion" host tests/compilefail/mixed_sign_narrow_comparison.skink \
    "cannot compare signed and unsigned integer operands without explicit cast"
expect_compile_fail "match statements are rejected explicitly" host tests/compilefail/match_statement.skink \
    "match statements are not yet implemented in the C emitter"
expect_compile_fail "function literals are rejected explicitly" host tests/compilefail/function_literal_closure.skink \
    "function literals/closures is not yet implemented in the C emitter"
expect_compile_fail "set literals are rejected explicitly" host tests/compilefail/set_literal.skink \
    "set literals is not yet implemented in the C emitter"
expect_compile_fail "set membership is rejected explicitly" host tests/compilefail/set_membership.skink \
    "set membership is not yet implemented in the C emitter"
expect_compile_fail "sizeof is rejected explicitly" host tests/compilefail/sizeof.skink \
    "sizeof is not yet implemented in the C emitter"
expect_compile_fail "alignof is rejected explicitly" host tests/compilefail/alignof.skink \
    "alignof is not yet implemented in the C emitter"
expect_compile_fail "interpolated strings are rejected explicitly" host tests/compilefail/interpolated_string.skink \
    "interpolated strings is not yet implemented in the C emitter"
expect_compile_fail "tensor matrix multiplication is rejected explicitly" host tests/compilefail/tensor_matmul.skink \
    "tensor matrix multiplication is not yet implemented in the C emitter"
expect_compile_fail "for-in loops are rejected explicitly" host tests/compilefail/for_in.skink \
    "for-in loops are not yet implemented in the C emitter"
expect_compile_fail "non-null assertions are rejected explicitly" host tests/compilefail/nonnull_assert.skink \
    "non-null assertions is not yet implemented in the C emitter"
expect_compile_fail "make for slices is rejected explicitly" host tests/compilefail/make_slice.skink \
    "make is not yet implemented in the C emitter"
expect_compile_fail "async calls are rejected explicitly" host tests/compilefail/async_call.skink \
    "async is not yet implemented in the C emitter"
expect_compile_fail "await expressions are rejected explicitly" host tests/compilefail/await_expression.skink \
    "await is not yet implemented in the C emitter"
expect_compile_fail "call spreads are rejected explicitly" host tests/compilefail/call_spread.skink \
    "spread expressions is not yet implemented in the C emitter"
expect_compile_fail "close(chan) is rejected explicitly" host tests/compilefail/close_chan.skink \
    "close(chan) is not yet implemented in the C emitter"
expect_compile_fail "string constants in blocks are rejected explicitly" host tests/compilefail/const_block_string.skink \
    "constant 'Greeting' is not a payload-free integer literal"
expect_compile_fail "string constants are rejected explicitly" host tests/compilefail/const_string.skink \
    "constant 'Greeting' is not a payload-free integer literal"
expect_compile_fail "embed declarations are rejected explicitly" host tests/compilefail/embed_declaration.skink \
    "embed declarations are not yet implemented in the C emitter"
expect_compile_fail "enum payload variants are rejected explicitly" host tests/compilefail/enum_payload_variant.skink \
    "tagged unions are not yet implemented in the C emitter"
expect_compile_fail "from-end indexing is rejected explicitly" host tests/compilefail/from_end_index.skink \
    "from-end indexing is not yet implemented in the C emitter"
expect_compile_fail "function-typed parameters are rejected explicitly" host tests/compilefail/function_typed_parameter.skink \
    "function values are not yet implemented in the C emitter"
expect_compile_fail "function-typed variables are rejected explicitly" host tests/compilefail/function_typed_variable.skink \
    "function values are not yet implemented in the C emitter"
expect_compile_fail "generic enums are rejected explicitly" host tests/compilefail/generic_enum.skink \
    "generic enums are not yet implemented in the C emitter"
expect_compile_fail "generic functions are rejected explicitly" host tests/compilefail/generic_function.skink \
    "generic functions and monomorphized instantiations are not yet implemented in the C emitter"
expect_compile_fail "generic structs are rejected explicitly" host tests/compilefail/generic_struct.skink \
    "generic structs are not yet implemented in the C emitter"
expect_compile_fail "if expressions are rejected explicitly" host tests/compilefail/if_expression.skink \
    "if expressions is not yet implemented in the C emitter"
expect_compile_fail "make for maps is rejected explicitly" host tests/compilefail/make_map.skink \
    "make is not yet implemented in the C emitter"
expect_compile_fail "map type annotations are rejected explicitly" host tests/compilefail/map_type_annotation.skink \
    "maps are not yet implemented in the C emitter"
expect_compile_fail "module-scope multi-value parser failure is preserved" host tests/compilefail/module_multivalue.skink \
    "unexpected token in declaration"
expect_compile_fail "slice type annotations are rejected explicitly" host tests/compilefail/slice_type_annotation.skink \
    "slices/arrays are not yet implemented in the C emitter"
expect_compile_fail "static method calls are rejected explicitly" host tests/compilefail/static_method_call.skink \
    "static method 'Make' is not yet implemented"
expect_compile_fail "struct switch subjects are rejected explicitly" host tests/compilefail/switch_struct_subject.skink \
    "switch subject type 'Pair' is not yet implemented in the C emitter"
expect_compile_fail "ternary expressions are rejected explicitly" host tests/compilefail/ternary_expression.skink \
    "if expressions is not yet implemented in the C emitter"
expect_compile_fail "bodyless functions are rejected explicitly" host tests/compilefail/bodyless_function.skink \
    "function 'missing' has no body"
expect_compile_fail "bodyless methods are rejected explicitly" host tests/compilefail/bodyless_method.skink \
    "method 'Raw' has no body"
expect_compile_fail "pointer operators are rejected explicitly" host tests/compilefail/pointer_operators.skink \
    "pointer operator '&' is not yet implemented" "pointer operator '*' is not yet implemented"
expect_compile_fail "function values are rejected explicitly" host tests/compilefail/function_value_use.skink \
    "function values is not yet implemented in the C emitter"
expect_compile_fail "channel receives are rejected explicitly" host tests/compilefail/channel_receive.skink \
    "channel receive is not yet implemented in the C emitter"
expect_compile_fail "error interface types are rejected explicitly" host tests/compilefail/error_interface_type.skink \
    "unsupported or unknown type 'error'"
expect_compile_fail "any types are rejected explicitly" host tests/compilefail/any_type.skink \
    "unsupported or unknown type 'any'"
expect_compile_fail "generic methods are rejected explicitly" host tests/compilefail/generic_method.skink \
    "generic methods are not yet implemented in the C emitter"
expect_compile_fail "host spawn is rejected as unimplemented" host tests/compilefail/host_spawn.skink \
    "spawn is not yet implemented in the C emitter"
expect_compile_fail "match expressions are rejected explicitly" host tests/compilefail/match_expression.skink \
    "match expressions is not yet implemented in the C emitter"
expect_compile_fail "range expressions are rejected explicitly" host tests/compilefail/range_expression.skink \
    "range expressions outside for-in loops is not yet implemented in the C emitter"
expect_compile_fail "expression for-initializers are rejected explicitly" host tests/compilefail/for_init_expression.skink \
    "only variable declarations and assignments are supported as for-loop initializers"
expect_compile_fail "generic calls are rejected explicitly" host tests/compilefail/generic_function.skink \
    "generic calls is not yet implemented in the C emitter"
expect_compile_fail "template declarations are rejected explicitly" host tests/compilefail/template_declaration.skink \
    "template declarations are not yet implemented in the C emitter"
expect_compile_fail "ruleset declarations are rejected explicitly" host tests/compilefail/ruleset_declaration.skink \
    "ruleset declarations are not yet implemented in the C emitter"
expect_compile_fail "service declarations are rejected explicitly" host tests/compilefail/service_declaration.skink \
    "service declarations are not yet implemented in the C emitter"

# ---- board resource limits -------------------------------------------
# Build a minimal "tinyhost" board profile (10 bytes of flash) in a
# synthetic root and verify that an oversized program is rejected with a
# flash-limit diagnostic rather than silently producing an unbootable image.

tinyroot=.baby-skink/test/tinyroot
rm -rf "$tinyroot"
mkdir -p "$tinyroot"
cp baby-skink "$tinyroot/baby-skink"
cp -r boards "$tinyroot/boards"
ln -s "$root/home" "$tinyroot/home"
ln -s "$root/runtime" "$tinyroot/runtime"
cat > "$tinyroot/boards/tinyhost.toml" <<'EOF'
[identity]
name = "tinyhost"
extends = "host"
arch = "host"
family = "host"

[resources]
flash_bytes = 10
ram_bytes = 10
EOF
if (cd /tmp && "$root/$tinyroot/baby-skink" --board tinyhost -o "$root/.baby-skink/test/tinytest" "$root/examples/common/hello.skink" >"$root/.baby-skink/test/tinyhost.log" 2>&1); then
    bad "board flash size limit is enforced"
elif grep -q 'bytes of flash (limit 10)' "$root/.baby-skink/test/tinyhost.log"; then
    ok "board flash size limit is enforced"
else
    bad "board flash size limit is enforced"
    cat "$root/.baby-skink/test/tinyhost.log" >&2
fi

# ---- driver/toolchain failure and flash orchestration -----------------
# Fake executables make these driver paths deterministic: no dependency on
# the host cc, size, objcopy, avrdude, or a particular failure status of a
# vendor tool. The fake compiler records argv and creates the requested ELF;
# the fake size tool emits controlled Berkeley-format output.

cliroot=.baby-skink/test/cliroot
fakebin="$root/.baby-skink/test/fakebin"
rm -rf "$cliroot" "$fakebin"
mkdir -p "$cliroot" "$fakebin"
cp baby-skink "$cliroot/baby-skink"
cp -r boards "$cliroot/boards"
ln -s "$root/home" "$cliroot/home"
ln -s "$root/runtime" "$cliroot/runtime"

cat > "$fakebin/fakecc" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "--version" ]; then
    echo 'fakecc 1.0'
    exit 0
fi
printf '%s\n' "$*" >> "${FAKECC_LOG:-/dev/null}"
out=''
while [ "$#" -gt 0 ]; do
    if [ "$1" = '-o' ]; then
        shift
        out="$1"
    fi
    shift
done
if [ "${FAKECC_STATUS:-0}" != '0' ]; then
    exit "${FAKECC_STATUS:-1}"
fi
: > "$out"
EOF
chmod +x "$fakebin/fakecc"

cat > "$fakebin/failcc" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "--version" ]; then
    echo 'failcc 1.0'
    exit 0
fi
exit 7
EOF
chmod +x "$fakebin/failcc"

cat > "$fakebin/size" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "--version" ]; then
    echo 'fake size 1.0'
    exit 0
fi
if [ "${FAKE_SIZE_MODE:-numbers}" = 'bad' ]; then
    printf 'not a berkeley size report\n'
else
    printf '   text    data     bss     dec     hex filename\n      0      20      30      50      32 out\n'
fi
EOF
chmod +x "$fakebin/size"

cat > "$fakebin/fakeflash" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "--version" ]; then
    echo 'fakeflash 1.0'
    exit 0
fi
printf '%s\n' "$*" >> "${FAKEFLASH_LOG:-/dev/null}"
EOF
chmod +x "$fakebin/fakeflash"

cat > "$fakebin/objcopy" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "--version" ]; then
    echo 'fake objcopy 1.0'
    exit 0
fi
printf '%s\n' "$*" >> "${FAKEOBJCOPY_LOG:-/dev/null}"
if [ "${FAKE_OBJCOPY_STATUS:-0}" != '0' ]; then
    exit "${FAKE_OBJCOPY_STATUS:-1}"
fi
out=''
last=''
for arg in "$@"; do
    last="$arg"
done
out="$last"
: > "$out"
EOF
chmod +x "$fakebin/objcopy"

cat > "$cliroot/boards/missingcc.toml" <<EOF
[identity]
name = "missingcc"
extends = "host"
arch = "host"

[toolchain]
cc = "/definitely/missing-baby-skink-cc"
EOF

cat > "$cliroot/boards/badrt.toml" <<EOF
[identity]
name = "badrt"
extends = "host"
arch = "host"

[artifact]
runtime_sources = ["runtime/does-not-exist.c"]
EOF

cat > "$cliroot/boards/failcc.toml" <<EOF
[identity]
name = "failcc"
extends = "host"
arch = "host"

[toolchain]
cc = "$fakebin/failcc"
EOF

cat > "$cliroot/boards/ramfake.toml" <<EOF
[identity]
name = "ramfake"
extends = "host"
arch = "host"

[resources]
ram_bytes = 10

[toolchain]
cc = "$fakebin/fakecc"
EOF

cat > "$cliroot/boards/flashfake.toml" <<EOF
[identity]
name = "flashfake"
extends = "host"
arch = "host"

[toolchain]
cc = "$fakebin/fakecc"

[flash]
tool = "$fakebin/fakeflash"
command = "$fakebin/fakeflash --port \$PORT --elf \$ELF --artifact \$ARTIFACT --out \$OUT"
port = ""
EOF

cat > "$cliroot/boards/flashtoolmissing.toml" <<EOF
[identity]
name = "flashtoolmissing"
extends = "flashfake"
arch = "host"

[flash]
tool = "/definitely/missing-baby-skink-flash"
port = "/dev/default0"
EOF

cat > "$cliroot/boards/flashwhite.toml" <<EOF
[identity]
name = "flashwhite"
extends = "flashfake"
arch = "host"

[flash]
command = "   "
port = "/dev/default0"
EOF

cat > "$cliroot/boards/binfake.toml" <<EOF
[identity]
name = "binfake"
extends = "host"
arch = "host"

[toolchain]
cc = "$fakebin/fakecc"

[artifact]
format = "bin"
EOF

cat > "$cliroot/boards/hexfake.toml" <<EOF
[identity]
name = "hexfake"
extends = "host"
arch = "host"

[toolchain]
cc = "$fakebin/fakecc"

[artifact]
format = "hex"
EOF

if "$cliroot/baby-skink" --board missingcc -o .baby-skink/test/missingcc-prog examples/common/hello.skink >.baby-skink/test/missingcc.log 2>&1; then
    bad "missing target compiler is diagnosed deterministically"
elif grep -qF "error: target C compiler '/definitely/missing-baby-skink-cc' was not found in PATH for board 'missingcc'" .baby-skink/test/missingcc.log && \
     grep -qF 'generated C is still available with --emit-c' .baby-skink/test/missingcc.log; then
    ok "missing target compiler is diagnosed deterministically"
else
    bad "missing target compiler is diagnosed deterministically"
    cat .baby-skink/test/missingcc.log >&2
fi

if "$cliroot/baby-skink" --board badrt -o .baby-skink/test/badrt-prog examples/common/hello.skink >.baby-skink/test/badrt.log 2>&1; then
    bad "missing runtime source is diagnosed before compilation"
elif grep -qF "error: board 'badrt' references missing runtime source: runtime/does-not-exist.c" .baby-skink/test/badrt.log; then
    ok "missing runtime source is diagnosed before compilation"
else
    bad "missing runtime source is diagnosed before compilation"
    cat .baby-skink/test/badrt.log >&2
fi

if "$cliroot/baby-skink" --board failcc -o .baby-skink/test/failcc-prog examples/common/hello.skink >.baby-skink/test/failcc.log 2>&1; then
    bad "compiler exit status is propagated"
elif grep -qF 'error: target C compiler failed with status 7' .baby-skink/test/failcc.log; then
    ok "compiler exit status is propagated"
else
    bad "compiler exit status is propagated"
    cat .baby-skink/test/failcc.log >&2
fi

if PATH="$fakebin:/usr/bin:/bin" "$cliroot/baby-skink" --board ramfake -o "$root/.baby-skink/test/ramfake-prog" examples/common/hello.skink >.baby-skink/test/ramfake.log 2>&1; then
    bad "board static RAM limit is enforced"
elif grep -qF 'error: program uses 50 bytes of static RAM (limit 10)' .baby-skink/test/ramfake.log; then
    ok "board static RAM limit is enforced"
else
    bad "board static RAM limit is enforced"
    cat .baby-skink/test/ramfake.log >&2
fi

if FAKE_SIZE_MODE=bad PATH="$fakebin:/usr/bin:/bin" "$cliroot/baby-skink" --board ramfake -o "$root/.baby-skink/test/badsize-prog" examples/common/hello.skink >.baby-skink/test/badsize.log 2>&1; then
    bad "malformed size output is diagnosed"
elif grep -qF "error: could not parse 'size' output; cannot validate board memory limits" .baby-skink/test/badsize.log; then
    ok "malformed size output is diagnosed"
else
    bad "malformed size output is diagnosed"
    cat .baby-skink/test/badsize.log >&2
fi

if PATH="/definitely-empty-baby-skink-path" "$cliroot/baby-skink" --board ramfake -o "$root/.baby-skink/test/nosize-prog" examples/common/hello.skink >.baby-skink/test/nosize.log 2>&1; then
    bad "missing size tool is diagnosed"
elif grep -qF "error: size tool 'size' was not found in PATH; cannot validate board memory limits" .baby-skink/test/nosize.log; then
    ok "missing size tool is diagnosed"
else
    bad "missing size tool is diagnosed"
    cat .baby-skink/test/nosize.log >&2
fi

if PATH="/definitely-empty-baby-skink-path" "$cliroot/baby-skink" --board hexfake -o "$root/.baby-skink/test/noobjcopy-prog" examples/common/hello.skink >.baby-skink/test/noobjcopy.log 2>&1; then
    bad "missing objcopy tool is diagnosed"
elif grep -qF "error: object-copy tool 'objcopy' was not found in PATH for artifact format 'hex'" .baby-skink/test/noobjcopy.log; then
    ok "missing objcopy tool is diagnosed"
else
    bad "missing objcopy tool is diagnosed"
    cat .baby-skink/test/noobjcopy.log >&2
fi

rm -f .baby-skink/test/fakeobjcopy.args .baby-skink/test/binfake-prog .baby-skink/test/binfake-prog.bin
if FAKEOBJCOPY_LOG="$root/.baby-skink/test/fakeobjcopy.args" PATH="$fakebin" "$cliroot/baby-skink" --board binfake -o "$root/.baby-skink/test/binfake-prog" examples/common/hello.skink >.baby-skink/test/binfake.log 2>&1 && \
   test -f .baby-skink/test/binfake-prog.bin && \
   printf '%s\n' "-O binary -R .eeprom $root/.baby-skink/test/binfake-prog $root/.baby-skink/test/binfake-prog.bin" | cmp -s - .baby-skink/test/fakeobjcopy.args; then
    ok "bin artifact generation invokes objcopy binary mode"
else
    bad "bin artifact generation invokes objcopy binary mode"
    cat .baby-skink/test/binfake.log >&2 || true
    cat .baby-skink/test/fakeobjcopy.args >&2 || true
fi

if FAKE_OBJCOPY_STATUS=9 PATH="$fakebin" "$cliroot/baby-skink" --board hexfake -o "$root/.baby-skink/test/failobjcopy-prog" examples/common/hello.skink >.baby-skink/test/failobjcopy.log 2>&1; then
    bad "objcopy exit status is propagated"
elif grep -qF 'error: objcopy failed with status 9' .baby-skink/test/failobjcopy.log; then
    ok "objcopy exit status is propagated"
else
    bad "objcopy exit status is propagated"
    cat .baby-skink/test/failobjcopy.log >&2
fi

if ./baby-skink --board host --flash -o .baby-skink/test/host-flash-prog examples/common/hello.skink >.baby-skink/test/host-flash.log 2>&1; then
    bad "host without flash command is diagnosed"
elif grep -qF "error: board 'host' does not define a flash command" .baby-skink/test/host-flash.log; then
    ok "host without flash command is diagnosed"
else
    bad "host without flash command is diagnosed"
    cat .baby-skink/test/host-flash.log >&2
fi

if PATH="$fakebin" "$cliroot/baby-skink" --board flashfake --flash -o "$root/.baby-skink/test/noport-prog" examples/common/hello.skink >.baby-skink/test/noport.log 2>&1; then
    bad "flash without a port is diagnosed"
elif grep -qF 'error: no flash port supplied; use --port <dev>' .baby-skink/test/noport.log; then
    ok "flash without a port is diagnosed"
else
    bad "flash without a port is diagnosed"
    cat .baby-skink/test/noport.log >&2
fi

if PATH="$fakebin" "$cliroot/baby-skink" --board flashtoolmissing --flash -o "$root/.baby-skink/test/noflashtool-prog" examples/common/hello.skink >.baby-skink/test/noflashtool.log 2>&1; then
    bad "missing flash tool is diagnosed"
elif grep -qF "error: flash tool '/definitely/missing-baby-skink-flash' was not found in PATH" .baby-skink/test/noflashtool.log; then
    ok "missing flash tool is diagnosed"
else
    bad "missing flash tool is diagnosed"
    cat .baby-skink/test/noflashtool.log >&2
fi

if PATH="$fakebin" "$cliroot/baby-skink" --board flashwhite --flash -o "$root/.baby-skink/test/flashwhite-prog" examples/common/hello.skink >.baby-skink/test/flashwhite.log 2>&1; then
    bad "whitespace-only flash command is diagnosed"
elif grep -qF 'error: board has an empty flash command' .baby-skink/test/flashwhite.log; then
    ok "whitespace-only flash command is diagnosed"
else
    bad "whitespace-only flash command is diagnosed"
    cat .baby-skink/test/flashwhite.log >&2
fi

rm -f .baby-skink/test/fakeflash.args .baby-skink/test/flashfake-prog
if FAKEFLASH_LOG="$root/.baby-skink/test/fakeflash.args" PATH="$fakebin:/usr/bin:/bin" "$cliroot/baby-skink" --board flashfake --flash --port /dev/test0 -o "$root/.baby-skink/test/flashfake-prog" examples/common/hello.skink >.baby-skink/test/flashfake.log 2>&1 && \
   printf '%s\n' "--port /dev/test0 --elf $root/.baby-skink/test/flashfake-prog --artifact $root/.baby-skink/test/flashfake-prog --out $root/.baby-skink/test/flashfake-prog" | cmp -s - .baby-skink/test/fakeflash.args; then
    ok "flash command expands port and artifact placeholders"
else
    bad "flash command expands port and artifact placeholders"
    cat .baby-skink/test/flashfake.log >&2 || true
    cat .baby-skink/test/fakeflash.args >&2 || true
fi

# ---- AVR cross-compilation -------------------------------------------
# When avr-gcc is installed, Uno and Mega2560 blinks must produce both an
# ELF and an Intel HEX artifact. When it is missing, the compiler must
# diagnose the absent cross-compiler and the artifact tests are skipped
# (a missing toolchain is not a product failure).

if command -v avr-gcc >/dev/null 2>&1; then
    if ./baby-skink --board uno -o .baby-skink/test/blink examples/uno/blink.skink >.baby-skink/test/uno-build.log 2>&1 && \
       test -f .baby-skink/test/blink && test -f .baby-skink/test/blink.hex; then
        ok "uno blink produces ELF and HEX"
    else
        bad "uno blink produces ELF and HEX"
        cat .baby-skink/test/uno-build.log >&2 || true
    fi
    if ./baby-skink --board mega2560 -o .baby-skink/test/blink-mega examples/uno/blink.skink >.baby-skink/test/mega-build.log 2>&1 && \
       test -f .baby-skink/test/blink-mega && test -f .baby-skink/test/blink-mega.hex; then
        ok "mega2560 blink produces ELF and HEX"
    else
        bad "mega2560 blink produces ELF and HEX"
        cat .baby-skink/test/mega-build.log >&2 || true
    fi

    # Static artifact checks catch wrong-target or incomplete-runtime builds
    # before simulator support exists: the ELF must be an AVR object and the
    # UART receive ISR must be linked into the runtime image.
    if avr-readelf -h .baby-skink/test/blink 2>/dev/null | grep -q 'Machine:.*AVR' && \
       avr-readelf -h .baby-skink/test/blink-mega 2>/dev/null | grep -q 'Machine:.*AVR'; then
        ok "AVR ELF artifacts have AVR machine type"
    else
        bad "AVR ELF artifacts have AVR machine type"
    fi
    # Note: grep must consume the entire objdump output here. With -q it
    # exits on the first match (the vector table appears at the very start
    # of the large disassembly), objdump dies with SIGPIPE, and pipefail
    # turns that race into a spurious failure.
    if avr-objdump -d .baby-skink/test/blink 2>/dev/null | grep '__vector_18' >/dev/null; then
        ok "uno UART receive ISR is linked into AVR runtime"
    else
        bad "uno UART receive ISR is linked into AVR runtime"
    fi

    if test -f .baby-skink/test/blink.hex && \
       head -n 1 .baby-skink/test/blink.hex | grep -q '^:' && \
       test "$(tail -n 1 .baby-skink/test/blink.hex | tr -d '\r')" = ':00000001FF' && \
       test -f .baby-skink/test/blink-mega.hex && \
       test "$(tail -n 1 .baby-skink/test/blink-mega.hex | tr -d '\r')" = ':00000001FF'; then
        ok "AVR HEX artifacts have Intel HEX structure"
    else
        bad "AVR HEX artifacts have Intel HEX structure"
    fi

    if ./baby-skink --board uno -o .baby-skink/test/serial-hello examples/uno/serial_hello.skink >.baby-skink/test/serial-build.log 2>&1 && \
       test -f .baby-skink/test/serial-hello && test -f .baby-skink/test/serial-hello.hex; then
        ok "uno UART serial example cross-compiles warning-free"
    else
        bad "uno UART serial example cross-compiles warning-free"
        cat .baby-skink/test/serial-build.log >&2 || true
    fi

    # The peripheral examples exercise the ADC, PWM and I2C drivers end
    # to end; -Werror in the board cflags makes "cross-compiles" mean
    # "cross-compiles warning-free".
    for ex in analog_read pwm_fade i2c_eeprom; do
        if ./baby-skink --board uno -o ".baby-skink/test/$ex" "examples/uno/$ex.skink" >".baby-skink/test/$ex-build.log" 2>&1 && \
           test -f ".baby-skink/test/$ex.hex"; then
            ok "uno $ex example cross-compiles warning-free"
        else
            bad "uno $ex example cross-compiles warning-free"
            cat ".baby-skink/test/$ex-build.log" >&2 || true
        fi
    done

    # The interrupt examples exercise the capture driver end to end.
    for ex in bump_sensor encoder; do
        if ./baby-skink --board uno -o ".baby-skink/test/$ex" "examples/uno/$ex.skink" >".baby-skink/test/$ex-build.log" 2>&1 && \
           test -f ".baby-skink/test/$ex.hex"; then
            ok "uno $ex example cross-compiles warning-free"
        else
            bad "uno $ex example cross-compiles warning-free"
            cat ".baby-skink/test/$ex-build.log" >&2 || true
        fi
    done

    # The interrupts fixture must link both INT line ISRs on the Uno
    # (__vector_1/__vector_2 = INT0/INT1); without them no edge would ever
    # be captured even though the driver compiled.
    if ./baby-skink --board uno -o .baby-skink/test/interrupts-uno tests/language/interrupts_all.skink >.baby-skink/test/interrupts-uno-build.log 2>&1 && \
       test -f .baby-skink/test/interrupts-uno.hex && \
       avr-objdump -d .baby-skink/test/interrupts-uno 2>/dev/null | grep '__vector_1>' >/dev/null && \
       avr-objdump -d .baby-skink/test/interrupts-uno 2>/dev/null | grep '__vector_2>' >/dev/null; then
        ok "uno interrupt fixture builds with INT0/INT1 ISRs linked"
    else
        bad "uno interrupt fixture builds with INT0/INT1 ISRs linked"
        cat .baby-skink/test/interrupts-uno-build.log >&2 || true
    fi
    if ./baby-skink --board mega2560 -o .baby-skink/test/interrupts-mega tests/language/interrupts_all.skink >.baby-skink/test/interrupts-mega-build.log 2>&1 && \
       test -f .baby-skink/test/interrupts-mega.hex; then
        ok "mega2560 interrupt fixture cross-compiles warning-free"
    else
        bad "mega2560 interrupt fixture cross-compiles warning-free"
        cat .baby-skink/test/interrupts-mega-build.log >&2 || true
    fi

    # Simulation run-mode smoke test: real firmware executes in simavr
    # and its UART output appears on stdout. This is the end-to-end proof
    # of the --simulate pipeline; behavioral test coverage is in tests/sim.
    if test -x sim/simrunner; then
        if ./baby-skink --board uno -o .baby-skink/test/simhello --simulate --sim-runfor 2000 examples/uno/serial_hello.skink >.baby-skink/test/simhello.out 2>&1 && \
           grep -q 'hello from uno' .baby-skink/test/simhello.out; then
            ok "simulated uno firmware prints over UART (--simulate run mode)"
        else
            bad "simulated uno firmware prints over UART (--simulate run mode)"
            cat .baby-skink/test/simhello.out >&2 || true
        fi
    else
        echo "ok sim tests skipped (simrunner not built; run 'make sim')"
    fi

    # The combined fixture pulls every peripheral driver into one image on
    # both AVR MCUs, catching register-name divergences between the 328P
    # and 2560 compilation paths.
    for board in uno mega2560; do
        if ./baby-skink --board "$board" -o ".baby-skink/test/peripherals-$board" tests/language/peripherals_all.skink >".baby-skink/test/peripherals-$board-build.log" 2>&1 && \
           test -f ".baby-skink/test/peripherals-$board.hex"; then
            ok "$board all-peripheral fixture cross-compiles warning-free"
        else
            bad "$board all-peripheral fixture cross-compiles warning-free"
            cat ".baby-skink/test/peripherals-$board-build.log" >&2 || true
        fi
    done

    # The ADC/TWI/SPI drivers must actually be linked into the image —
    # these symbols only exist when the driver translation units are in
    # the board's runtime source list.
    # grep must consume the entire nm output here (no -q): with -q it
    # exits on the first match, nm dies with SIGPIPE mid-write, and
    # pipefail turns that race into a spurious failure.
    if avr-nm .baby-skink/test/peripherals-uno 2>/dev/null | grep 'skink_adc_read' >/dev/null && \
       avr-nm .baby-skink/test/peripherals-uno 2>/dev/null | grep 'skink_i2c_start' >/dev/null && \
       avr-nm .baby-skink/test/peripherals-uno 2>/dev/null | grep 'skink_spi_transfer' >/dev/null && \
       avr-nm .baby-skink/test/peripherals-uno 2>/dev/null | grep 'skink_pwm_write' >/dev/null; then
        ok "ADC/I2C/SPI/PWM drivers are linked into the uno runtime image"
    else
        bad "ADC/I2C/SPI/PWM drivers are linked into the uno runtime image"
    fi
else
    if ./baby-skink --board uno -o .baby-skink/test/blink examples/uno/blink.skink >.baby-skink/test/uno-missing.log 2>&1; then
        bad "missing avr-gcc is diagnosed"
    elif grep -q "target C compiler 'avr-gcc' was not found" .baby-skink/test/uno-missing.log; then
        ok "missing avr-gcc is diagnosed"
    else
        bad "missing avr-gcc is diagnosed"
        cat .baby-skink/test/uno-missing.log >&2
    fi
    printf 'skip uno blink produces ELF and HEX (avr-gcc not installed)\n'
fi

# ---- simulation: scripted behavioral tests in simavr -------------------
# Every tests/sim/*.sim.toml pairs a firmware with a stimulus/expectation
# script. These are the behavioral tests of the runtime drivers: interrupt
# capture, debounce timing, quadrature decoding, UART protocol, reactive
# sensor patterns, ADC conversion — all reproducible exactly because
# simulation time is virtual.
if test -x sim/simrunner; then
    for script in tests/sim/*.sim.toml; do
        test -f "$script" || continue
        name=$(basename "$script" .sim.toml)
        firmware=$(grep '^firmware' "$script" | head -1 | sed 's/.*= *"\(.*\)"/\1/')
        if test -z "$firmware"; then
            bad "sim $name: script declares no firmware"
            continue
        fi
        if ./baby-skink --board uno -o ".baby-skink/test/sim-$name" --simulate --sim-script "$script" "$firmware" >".baby-skink/test/sim-$name.out" 2>&1; then
            ok "sim $name"
        else
            bad "sim $name"
            cat ".baby-skink/test/sim-$name.out" >&2 || true
        fi
    done
    # a board without [simulator] metadata must refuse cleanly rather
    # than crashing or silently doing nothing
    if ./baby-skink --board host -o .baby-skink/test/simhost --simulate examples/common/hello.skink >.baby-skink/test/simhost.out 2>&1; then
        bad "host board refuses simulation with a clear diagnostic"
    elif grep -q "has no \[simulator\] section" .baby-skink/test/simhost.out; then
        ok "host board refuses simulation with a clear diagnostic"
    else
        bad "host board refuses simulation with a clear diagnostic"
    fi

    # Cross-MCU check: the encoder test also exercises the Mega2560's
    # different external-interrupt pin mapping (pins 2/3 are INT4/INT5
    # there, not INT0/INT1), so it is the highest-value sim test to run
    # on both MCUs.
    if ./baby-skink --board mega2560 -o .baby-skink/test/sim-encoder-mega --simulate --sim-script tests/sim/encoder.sim.toml examples/uno/encoder.skink >.baby-skink/test/sim-encoder-mega.out 2>&1; then
        ok "sim encoder on mega2560"
    else
        bad "sim encoder on mega2560"
        cat .baby-skink/test/sim-encoder-mega.out >&2 || true
    fi
else
    echo "ok sim scripted tests skipped (simrunner not built; run 'make sim')"
fi

# ---- release packaging and offline installation ------------------------
# Package without publishing, install from the local archive, and execute a
# host program produced by the installed compiler. This exercises the real
# release layout (<prefix>/bin plus resource directories), not the source
# tree's incidental paths.
version="$(cat version.txt)"
case "$(uname -s)" in Linux) rel_os=linux ;; Darwin) rel_os=darwin ;; *) rel_os=unknown ;; esac
case "$(uname -m)" in x86_64|amd64) rel_arch=x86_64 ;; aarch64|arm64) rel_arch=arm64 ;; *) rel_arch=unknown ;; esac
archive=".baby-skink/test/dist/baby-skink-${version}-${rel_os}-${rel_arch}.tar.gz"
if bash release.sh --no-publish --no-bump --skip-tests --output-dir .baby-skink/test/dist >.baby-skink/test/release.log 2>&1 && \
   test -f "$archive" && test -f "${archive}.sha256" && \
   tar -tzf "$archive" | grep 'sim/simrunner.c' >/dev/null && \
   ! tar -tzf "$archive" | grep 'simavr-src' >/dev/null; then
    ok "release archive contains a complete self-contained installation"
else
    bad "release archive contains a complete self-contained installation"
    cat .baby-skink/test/release.log >&2 || true
fi

install_root=".baby-skink/test/install-root"
if bash install.sh --archive "$archive" --prefix "$install_root" --no-shell-rc --no-deps >.baby-skink/test/install.log 2>&1 && \
   env -u BABY_SKINK_HOME "${install_root}/bin/baby-skink" --version | grep -Fx "baby-skink $version" >/dev/null && \
   test -f "${install_root}/runtime/core/host.c" && test -f "${install_root}/sim/build.sh"; then
    ok "offline installer produces a working bin-prefix installation"
else
    bad "offline installer produces a working bin-prefix installation"
    cat .baby-skink/test/install.log >&2 || true
fi

# Upgrades must remove files that no longer belong to the release instead
# of merging new resources over stale ones.
stale_ready=0
if test -d "${install_root}/boards"; then
    printf 'stale = true\n' > "${install_root}/boards/stale.toml"
    stale_ready=1
fi
if test "$stale_ready" -eq 1 && \
   bash install.sh --archive "$archive" --prefix "$install_root" --no-shell-rc --no-deps >.baby-skink/test/reinstall.log 2>&1 && \
   test ! -e "${install_root}/boards/stale.toml"; then
    ok "reinstall replaces resource trees without leaving stale files"
else
    bad "reinstall replaces resource trees without leaving stale files"
fi

# Options with mandatory values must fail as usage errors rather than shell
# unbound-variable crashes.
if ! bash install.sh --prefix >.baby-skink/test/missing-value-install.log 2>&1 && \
   ! bash release.sh --output-dir >.baby-skink/test/missing-value-release.log 2>&1 && \
   grep -Fq -- '--prefix requires a value' .baby-skink/test/missing-value-install.log && \
   grep -Fq -- '--output-dir requires a value' .baby-skink/test/missing-value-release.log; then
    ok "release and installer diagnose missing option values"
else
    bad "release and installer diagnose missing option values"
fi

# A modified archive must be rejected before any installation takes place.
tampered_archive="${archive%.tar.gz}-tampered.tar.gz"
if test -f "$archive" && test -f "${archive}.sha256"; then
    cp "$archive" "$tampered_archive"
    sed "s|$(basename "$archive")|$(basename "$tampered_archive")|" "${archive}.sha256" > "${tampered_archive}.sha256"
    printf 'X' | dd of="$tampered_archive" bs=1 seek=20 conv=notrunc >/dev/null 2>&1
    if bash install.sh --archive "$tampered_archive" --prefix .baby-skink/test/tampered-root --no-shell-rc --no-deps >.baby-skink/test/tampered.log 2>&1; then
        bad "installer rejects an archive whose checksum does not match"
    else
        ok "installer rejects an archive whose checksum does not match"
    fi
else
    bad "installer rejects an archive whose checksum does not match"
fi

# A checksum file that verifies some other co-located file but never names
# the archive is not evidence of archive integrity. This regression guards
# against accepting a partially valid multi-line checksum file.
foreign_archive=".baby-skink/test/foreign.tar.gz"
if test -f "$archive"; then
    cp "$archive" "$foreign_archive"
    printf 'not the archive\n' > .baby-skink/test/foreign-payload
    (cd .baby-skink/test && sha256_file foreign-payload > foreign.tar.gz.sha256)
    if bash install.sh --archive "$foreign_archive" --prefix .baby-skink/test/foreign-root --no-shell-rc --no-deps >.baby-skink/test/foreign.log 2>&1; then
        bad "installer rejects checksum files that omit the archive"
    else
        ok "installer rejects checksum files that omit the archive"
    fi
else
    bad "installer rejects checksum files that omit the archive"
fi

# A correctly checksummed archive is still untrusted structurally: link
# members could escape the installation root and must be rejected.
unsafe_root=".baby-skink/test/unsafe-archive-root"
unsafe_archive=".baby-skink/test/unsafe.tar.gz"
rm -rf "$unsafe_root"
mkdir -p "$unsafe_root"
ln -s /etc "${unsafe_root}/link"
tar -czf "$unsafe_archive" -C "$unsafe_root" .
(cd .baby-skink/test && sha256_file unsafe.tar.gz > unsafe.tar.gz.sha256)
if bash install.sh --archive "$unsafe_archive" --prefix .baby-skink/test/unsafe-root --no-shell-rc --no-deps >.baby-skink/test/unsafe.log 2>&1; then
    bad "installer rejects archives containing link members"
else
    ok "installer rejects archives containing link members"
fi

# Prefix safety is not an exact-string convenience check: a slash-suffixed
# home directory must normalize to HOME and be rejected before any resource
# replacement. The fake HOME carries a sentinel so a regression cannot damage
# the real home directory. The root-directory branch is not exercised here:
# a regression would be destructive if the harness were run as root.
fake_home="$root/.baby-skink/test/fake-home"
mkdir -p "$fake_home/boards"
printf 'sentinel\n' > "$fake_home/boards/keep.txt"
home_rejected=1
if test ! -f "$archive"; then
    bad "installer rejects slash-normalized home prefixes"
else
    if env HOME="$fake_home" bash install.sh --archive "$archive" --prefix "${fake_home}/" --no-shell-rc --no-deps >.baby-skink/test/prefix-home.log 2>&1; then
        home_rejected=0
    fi
    unsafe_rejected=1
    if bash install.sh --archive "$archive" --prefix '.baby-skink/test/bad"prefix' --no-shell-rc --no-deps >.baby-skink/test/prefix-unsafe.log 2>&1; then
        unsafe_rejected=0
    fi
    if test "$home_rejected" -eq 1 && test "$unsafe_rejected" -eq 1 && grep -Fx sentinel "$fake_home/boards/keep.txt" >/dev/null; then
        ok "installer rejects slash-normalized home and shell-unsafe prefixes"
    else
        bad "installer rejects slash-normalized home and shell-unsafe prefixes"
    fi
fi

# ---- summary -----------------------------------------------------------
# Print the tally; the harness exits nonzero when any test failed.

printf '%d passed, %d failed\n' "$pass" "$fail"
test "$fail" -eq 0
