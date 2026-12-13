# Copyright 2026 Mark Oxley. All rights reserved.
#
# Project: baby-skink — MCU-targeting Skink compiler: reuses the
#          canonical Skink resolver and type checker, lowers checked
#          programs to portable C99, and links them with a modular
#          board-specific runtime through the target's vendor toolchain.
#
# File:    Makefile
# Purpose: Build, check, test, and clean the baby-skink compiler binary
#          using the self-hosted canonical Skink compiler.
# Author:  Mark Oxley
# Created: 2026
#
# SPDX-License-Identifier: MIT
#
# See the LICENSE file in the repository root for the full license text.

# Path to the canonical Skink compiler binary used for the build.
SKINK ?= /home/mark/Projects/skink-lang/skink/skink
# Canonical checkout whose stdlib sources baby-skink imports. This must not
# default to the caller's SKINK_HOME installation: baby-skink tracks the
# canonical compiler checkout, including additive AST metadata, rather than
# whichever older stdlib happens to be installed globally.
SKINK_ROOT ?= /home/mark/Projects/skink-lang/skink

# Production package sources. Unit-test modules intentionally do not trigger
# relinking of the compiler binary because they are not imported by it.
PKG_SRC := $(filter-out pkg/%_test.skink,$(wildcard pkg/*.skink))

# The canonical frontend is compiled into baby-skink, not linked as a
# runtime dependency. Track its non-test sources as inputs too: otherwise a
# canonical checker/resolver fix can leave a stale baby-skink binary looking
# up-to-date merely because no local pkg/*.skink file changed.
CANONICAL_STD_SRC := $(shell find $(SKINK_ROOT)/std -name '*.skink' ! -name '*_test*.skink' 2>/dev/null)

.PHONY: all check test unit coverage sim package release clean

# Default target: build the baby-skink compiler binary.
all: baby-skink baby-skink-serial

# Compile baby_skink.skink (and its pkg/ modules) into ./baby-skink.
baby-skink: baby_skink.skink $(PKG_SRC) $(CANONICAL_STD_SRC)
	SKINK_HOME="$(SKINK_ROOT)" $(SKINK) -o baby-skink baby_skink.skink

# Compile the small POSIX serial-monitor helper. It is intentionally a
# separate executable: the compiler driver locates it in either the
# development root or the installed <prefix>/bin layout.
baby-skink-serial: serial/serialmon.c
	cc -std=c99 -Wall -Wextra -Werror -O2 -o $@ $<

# Type-check the compiler sources without emitting a binary.
check:
	SKINK_HOME="$(SKINK_ROOT)" $(SKINK) -check baby_skink.skink

# Run only the compiler-package unit suites. The end-to-end harness also
# invokes these suites, but this target is faster when changing pkg/ code.
unit:
	bash tests/unit.sh

# Build the simavr-backed simulation runner. libsimavr is fetched at a
# pinned commit on first use; everything else in baby-skink works without
# it, so this target is strictly opt-in.
sim:
	bash sim/build.sh

# Package the current version locally without bumping or publishing it.
package:
	bash release.sh --no-publish --no-bump

# Bump the patch version, run the full suite, and publish a GitHub release.
release:
	bash release.sh

# Run compiler-package unit suites with Skink coverage instrumentation and
# runtime ABI tests with gcov instrumentation, writing reports under
# .baby-skink/coverage/.
coverage:
	SKINK_COV=1 bash tests/unit.sh
	RT_COV=1 bash tests/runtime.sh

# Build the compiler, then run the smoke/regression harness.
test: baby-skink baby-skink-serial
	bash tests/harness.sh

# Remove the built binary and cached build artifacts.
clean:
	rm -f baby-skink baby-skink-serial
	rm -rf .baby-skink/build
