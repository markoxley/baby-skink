#!/usr/bin/env bash
# Copyright 2026 Mark Oxley. All rights reserved.
#
# Project: Skink — A self-hosted, statically-typed programming language
#          targeting LLVM IR, designed for systems programming with
#          modern ergonomics and a Go-inspired syntax.
#
# File:    tools/baby-skink/tests/unit.sh
# Purpose: Run baby-skink package unit tests through one generated Skink
#          test driver, with optional compiler coverage instrumentation.
# Author:  Mark Oxley
# Created: 2026
#
# SPDX-License-Identifier: MIT
#
# See the LICENSE file in the repository root for the full license text.
set -euo pipefail

cd "$(dirname "$0")/.."
root="$PWD"

# The unit tests exercise compiler packages as ordinary hosted Skink code.
# BABY_SKINK_HOME makes board/home lookup deterministic even when the runner
# is invoked from another working directory. SKINK_REPO names the canonical
# compiler checkout independently of the caller's installed SKINK_HOME.
export BABY_SKINK_HOME="$root"
SKINK_BIN="${SKINK:-/home/mark/Projects/skink-lang/skink/skink}"
SKINK_ROOT="${SKINK_REPO:-/home/mark/Projects/skink-lang/skink}"

unit_dir="$root/.baby-skink/unit"
coverage_dir="$root/.baby-skink/coverage"
driver="$unit_dir/unit_main.skink"
bin="$root/pkg/__unit_tests_bin"
mkdir -p "$unit_dir"

if [ "${SKINK_COV:-0}" = "1" ]; then
    mkdir -p "$coverage_dir"
    rm -f "$coverage_dir"/*.skinkcov "$coverage_dir"/baby-skink-lcov.info 2>/dev/null || true
fi

# Build one test driver importing every pkg/*_test.skink module. Compiling a
# single driver is substantially faster than compiling every suite separately
# because the large frontend/checker/emitter dependency graph is built once.
# The wrapper structure mirrors skink_test.sh: every Test* function runs in
# a protected testing context and failures are accumulated rather than
# stopping the remainder of the suite.
{
    echo 'module main'
    echo 'import "std/testing"'
    test_files=$(find pkg -maxdepth 1 -type f -name '*_test.skink' | sort)
    for test_file in $test_files; do
        module_name="$(basename "$test_file" .skink)"
        echo "import \"pkg/$module_name\""
    done
    echo ''
    for test_file in $test_files; do
        module_name="$(basename "$test_file" .skink)"
        fns=$(grep -oE '^pub fn (Test[A-Za-z0-9_]+)' "$test_file" | sed 's/pub fn //' || true)
        for fn in $fns; do
            echo "fn __run_${module_name}_${fn}() {"
            echo "    $module_name.$fn()"
            echo '}'
        done
    done
    echo 'fn main() -> int {'
    echo '    passed := true'
    echo '    var results []string'
    for test_file in $test_files; do
        module_name="$(basename "$test_file" .skink)"
        fns=$(grep -oE '^pub fn (Test[A-Za-z0-9_]+)' "$test_file" | sed 's/pub fn //' || true)
        for fn in $fns; do
            echo '    {'
            echo '        testing.Reset()'
            echo "        testing.RunProtected(__run_${module_name}_${fn})"
            echo '        if testing.Failed() {'
            echo '            passed = false'
            echo "            results = append(results, \"FAIL ${module_name}.${fn}\")"
            echo '        } else {'
            echo "            results = append(results, \"PASS ${module_name}.${fn}\")"
            echo '        }'
            echo '    }'
        done
    done
    echo '    for r in results {'
    echo '        println(r)'
    echo '    }'
    echo '    if passed { return 0 }'
    echo '    return 1'
    echo '}'
} > "$driver"

compile_args=()
if [ "${SKINK_COV:-0}" = "1" ]; then
    compile_args=(-cov)
fi
rm -f "$bin"
# Coverage instrumentation makes the canonical compiler much slower for the
# large checker/emitter dependency graph. Keep the non-instrumented path fast,
# but allow enough time for an instrumented build instead of mistaking the
# expected cost for a hang.
if timeout "${UNIT_COMPILE_TIMEOUT:-1800}" env SKINK_HOME="$SKINK_ROOT" "$SKINK_BIN" "${compile_args[@]}" -o "$bin" "$driver" >"$unit_dir/compile.log" 2>&1; then
    :
else
    echo 'unit driver compile failed' >&2
    cat "$unit_dir/compile.log" >&2
    exit 1
fi

run_env=("BABY_SKINK_HOME=$root")
if [ "${SKINK_COV:-0}" = "1" ]; then
    run_env+=("SKINK_COV_OUT=$coverage_dir/unit.skinkcov")
fi

if env "${run_env[@]}" timeout 300 "$bin" >"$unit_dir/run.log" 2>&1; then
    cat "$unit_dir/run.log"
    passes=$(grep -c '^PASS ' "$unit_dir/run.log" || true)
    failures=$(grep -c '^FAIL ' "$unit_dir/run.log" || true)
    printf 'unit tests: %d passed, %d failed (1 suite)\n' "$passes" "$failures"
else
    cat "$unit_dir/run.log" >&2
    echo 'unit tests: runtime failure' >&2
    rm -f "$bin"
    exit 1
fi
rm -f "$bin"

if [ "${SKINK_COV:-0}" = "1" ]; then
    skinkcov="${SKINKCOV:-/home/mark/Projects/skink-lang/tools/skinkcov/skinkcov}"
    if [ -x "$skinkcov" ] && [ -f "$coverage_dir/unit.skinkcov" ]; then
        "$skinkcov" "$coverage_dir" -lcov "$coverage_dir/baby-skink-lcov.info"
    fi
fi
