#!/bin/bash
# Copyright 2026 Mark Oxley. All rights reserved.
#
# Project: baby-skink — MCU-targeting Skink compiler: reuses the
#          canonical Skink resolver and type checker, lowers checked
#          programs to portable C99, and links them with a modular
#          board-specific runtime through the target's vendor toolchain.
#
# File:    sim/build.sh
# Purpose: Build sim/simrunner, the simavr-backed simulation runner:
#          fetch and build libsimavr at a pinned upstream commit when
#          absent, then compile the runner against it.
# Author:  Mark Oxley
# Created: 2026
#
# SPDX-License-Identifier: MIT
#
# See the LICENSE file in the repository root for the full license text.
#
# libsimavr is an OPTIONAL dependency of baby-skink as a whole: everything
# except --simulate works without it, and the harness skips simulation
# tests when the runner is absent. The upstream project has no disciplined
# release cadence, so the clone is pinned to a known-good commit rather
# than floating on master.

set -e
cd "$(dirname "$0")"

SIMAVR_URL="https://github.com/buserror/simavr.git"
# Pinned 2026-12-10: master at the time of the initial integration,
# verified against both atmega328p and atmega2560 firmware.
SIMAVR_COMMIT="13d4ed32433ad7a37bb757b7e0f7dbb5373396c0"
SRC="simavr-src"

if [ ! -d "$SRC" ]; then
    echo "sim: cloning simavr (pinned commit ${SIMAVR_COMMIT:0:8})"
    git clone --depth 50 "$SIMAVR_URL" "$SRC"
    (cd "$SRC" && git checkout -q "$SIMAVR_COMMIT" 2>/dev/null || \
        echo "sim: warning: pinned commit not reachable in shallow clone; using fetched head")
fi

# build libsimavr once; the object directory layout is host-tagged
LIB="$SRC/simavr/obj-$(gcc -dumpmachine)/libsimavr.a"
if [ ! -f "$LIB" ]; then
    echo "sim: building libsimavr"
    make -C "$SRC" build-simavr -j"$(nproc 2>/dev/null || echo 2)" >/dev/null
fi
if [ ! -f "$LIB" ]; then
    echo "sim: error: libsimavr build failed ($LIB missing)" >&2
    exit 1
fi

echo "sim: building simrunner"
gcc -O2 -Wall -Wextra -Werror \
    -I "$SRC/simavr/sim" \
    -o simrunner simrunner.c "$LIB" -lm
echo "sim: built sim/simrunner"
