#!/usr/bin/env bash
# Copyright 2026 Mark Oxley. All rights reserved.
#
# Project: baby-skink — MCU-targeting Skink compiler: reuses the
#          canonical Skink resolver and type checker, lowers checked
#          programs to portable C99, and links them with a modular
#          board-specific runtime through the target's vendor toolchain.
#
# File:    tests/runtime.sh
# Purpose: Build and run strict-C99 host unit tests for the portable
#          runtime core and host platform layer. When RT_COV=1 is set,
#          compile the same tests with gcov instrumentation and write
#          coverage artifacts/summaries under .baby-skink/coverage/runtime.
# Author:  Mark Oxley
# Created: 2026
#
# SPDX-License-Identifier: MIT
#
# See the LICENSE file in the repository root for the full license text.
set -euo pipefail

cd "$(dirname "$0")/.."
root="$PWD"
mkdir -p .baby-skink/test

bin=.baby-skink/test/runtime-core-test
sources=(
    tests/runtime/test_runtime_core.c
    runtime/core/skink_str.c
    runtime/core/skink_print.c
    runtime/core/skink_mem.c
    runtime/core/skink_panic.c
    runtime/core/host.c
)

if [ "${RT_COV:-0}" = "1" ]; then
    # gcov notes/data must be per-object files in a stable directory. Compile
    # each translation unit separately so rerunning the test overwrites only
    # disposable instrumentation artifacts rather than project source files.
    covdir="$root/.baby-skink/coverage/runtime"
    objdir="$covdir/obj"
    mkdir -p "$objdir"
    rm -f "$objdir"/*.o "$objdir"/*.gcno "$objdir"/*.gcda "$covdir"/*.gcov "$covdir"/gcov-summary.txt 2>/dev/null || true
    objects=()
    for src in "${sources[@]}"; do
        obj="$objdir/$(basename "${src%.c}").o"
        cc -std=c99 -Wall -Wextra -Werror --coverage -fprofile-abs-path \
            -Iruntime/include -c "$src" -o "$obj"
        objects+=("$obj")
    done
    cc --coverage -Wl,--wrap=malloc -Wl,--wrap=clock_gettime -o "$bin" "${objects[@]}"
else
    cc -std=c99 -Wall -Wextra -Werror -Iruntime/include \
        -Wl,--wrap=malloc -Wl,--wrap=clock_gettime \
        -o "$bin" \
        "${sources[@]}"
fi

if "$bin"; then
    echo "pass runtime-core"
else
    echo "FAIL runtime-core" >&2
    exit 1
fi

if [ "${RT_COV:-0}" = "1" ]; then
    # gcov writes .gcov files in its working directory; run inside the
    # disposable report directory and keep absolute source paths in the notes.
    (
        cd "$covdir"
        : > gcov-summary.txt
        for src in "${sources[@]}"; do
            abs="$root/$src"
            gcov -b -o "$objdir" "$abs" >"$covdir/.gcov-one.out" 2>/dev/null || true
            cat "$covdir/.gcov-one.out" >> gcov-summary.txt
        done
        rm -f "$covdir/.gcov-one.out"
    )
    echo "runtime coverage written to .baby-skink/coverage/runtime/gcov-summary.txt"
fi
