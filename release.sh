#!/usr/bin/env bash
# Copyright 2026 Mark Oxley. All rights reserved.
#
# Project: baby-skink — MCU-targeting Skink compiler: reuses the
#          canonical Skink resolver and type checker, lowers checked
#          programs to portable C99, and links them with a modular
#          board-specific runtime through the target's vendor toolchain.
#
# File:    release.sh
# Purpose: Build, test, package, and optionally publish a baby-skink
#          release: one command bumps the version, produces a complete
#          compiler/runtime archive with a checksum, and publishes it to
#          GitHub releases through gh.
# Author:  Mark Oxley
# Created: 2026
#
# SPDX-License-Identifier: MIT
#
# See the LICENSE file in the repository root for the full license text.
#
# Usage:
#   ./release.sh                     # bump patch, test, commit, and publish
#   ./release.sh 0.2.0               # release an explicit version
#   ./release.sh --no-publish        # package without git/GitHub changes
#   ./release.sh --no-bump --no-publish --skip-tests  # quick local package
#
# The archive is self-contained for USING baby-skink: the canonical Skink
# compiler is a build-time dependency only. Board profiles, the no-std
# overlay, runtime sources, simulator sources, examples, and documentation
# are all included so an installed compiler never reaches back into the
# development checkout.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"
VERSION_FILE="${SCRIPT_DIR}/version.txt"
VERSION_MODULE="${SCRIPT_DIR}/pkg/version.skink"
OUTPUT_DIR="${SCRIPT_DIR}/dist"
PUBLISH="${PUBLISH:-1}"
RUN_TESTS=1
NO_BUMP=0

info()  { printf '\033[1;34m==>\033[0m %s\n' "$*"; }
warn()  { printf '\033[1;33mwarn:\033[0m %s\n' "$*"; }
error() { printf '\033[1;31merror:\033[0m %s\n' "$*" >&2; }
fail()  { error "$*"; exit 1; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --no-publish) PUBLISH=0; shift ;;
        --skip-tests) RUN_TESTS=0; shift ;;
        --no-bump) NO_BUMP=1; shift ;;
        --output-dir)
            [[ $# -ge 2 ]] || fail "--output-dir requires a value"
            OUTPUT_DIR="$2"
            shift 2
            ;;
        -h|--help)
            sed -n '17,32p' "${BASH_SOURCE[0]}"
            exit 0
            ;;
        -*) fail "Unknown option: $1" ;;
        *)
            [[ -n "${VERSION:-}" ]] && fail "Only one explicit version may be supplied"
            VERSION="$1"
            NO_BUMP=1
            shift
            ;;
    esac
done

OS="$(uname -s)"
ARCH="$(uname -m)"
case "$OS" in
    Linux) OS=linux ;;
    Darwin) OS=darwin ;;
    *) fail "Unsupported release host OS: $OS" ;;
esac
case "$ARCH" in
    x86_64|amd64) ARCH=x86_64 ;;
    aarch64|arm64) ARCH=arm64 ;;
    *) fail "Unsupported release host architecture: $ARCH" ;;
esac
TARGET="${OS}-${ARCH}"

CURRENT_VERSION="$(cat "$VERSION_FILE" 2>/dev/null || echo 0.0.0)"
VERSION="${VERSION:-$CURRENT_VERSION}"
VERSION="${VERSION#v}"
if [[ "$NO_BUMP" -eq 0 ]]; then
    [[ "$CURRENT_VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || \
        fail "Cannot bump malformed version in version.txt: $CURRENT_VERSION"
    VERSION="$(awk -F. '{print $1"."$2"."$3+1}' "$VERSION_FILE")"
fi
[[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || fail "Invalid semantic version: $VERSION"

if [[ "$PUBLISH" -eq 1 ]]; then
    command -v git >/dev/null 2>&1 || fail "git is required to publish a release"
    command -v gh >/dev/null 2>&1 || fail "gh is required to publish; install it or use --no-publish"
    [[ "$(git -C "$SCRIPT_DIR" rev-parse --show-toplevel)" == "$SCRIPT_DIR" ]] || \
        fail "release.sh must run from the baby-skink repository root"
    # Untracked source files are release input too: resource directories are
    # copied wholesale, so an uncommitted board, document, or installer would
    # otherwise be published without existing in the tagged tree. Ignored
    # build outputs do not appear in this status and remain allowed.
    [[ -z "$(git -C "$SCRIPT_DIR" status --porcelain --untracked-files=normal)" ]] || \
        fail "Working-tree changes would be mixed into the release; commit or stash them first"
    if git -C "$SCRIPT_DIR" rev-parse --verify '@{upstream}' >/dev/null 2>&1; then
        git -C "$SCRIPT_DIR" fetch --quiet origin
        BEHIND="$(git -C "$SCRIPT_DIR" rev-list --count HEAD..@{upstream})"
        [[ "$BEHIND" -eq 0 ]] || fail "Current branch is $BEHIND commit(s) behind upstream; pull before releasing"
    fi
    gh auth status >/dev/null 2>&1 || fail "gh is not authenticated; run 'gh auth login' or use --no-publish"
fi

# Keep the text file and compiled-in constant synchronized. The Makefile
# depends on the version module, so the binary is rebuilt when this changes.
write_version() {
    printf '%s\n' "$VERSION" > "$VERSION_FILE"
    sed -E "s/pub const Version = \"[^\"]+\"/pub const Version = \"${VERSION}\"/" \
        "$VERSION_MODULE" > "${VERSION_MODULE}.tmp"
    mv "${VERSION_MODULE}.tmp" "$VERSION_MODULE"
}
write_version
info "Version: $VERSION ($TARGET)"

info "Building compiler"
make -C "$SCRIPT_DIR" baby-skink baby-skink-serial
if [[ "$RUN_TESTS" -eq 1 ]]; then
    info "Type-checking and running the complete harness"
    make -C "$SCRIPT_DIR" check
    bash "${SCRIPT_DIR}/tests/harness.sh"
else
    info "Tests skipped"
fi

"${SCRIPT_DIR}/baby-skink" --version | grep -Fx "baby-skink $VERSION" >/dev/null || \
    fail "Built compiler reports the wrong version"

STAGING="$(mktemp -d)"
trap 'rm -rf "$STAGING"' EXIT

info "Staging complete installation image"
cp "${SCRIPT_DIR}/baby-skink" "$STAGING/"
cp "${SCRIPT_DIR}/baby-skink-serial" "$STAGING/"
chmod 755 "${STAGING}/baby-skink" "${STAGING}/baby-skink-serial"
for dir in boards home runtime docs examples serial; do
    cp -R "${SCRIPT_DIR}/${dir}" "${STAGING}/${dir}"
done
mkdir "${STAGING}/sim"
cp "${SCRIPT_DIR}/sim/build.sh" "${SCRIPT_DIR}/sim/simrunner.c" "${STAGING}/sim/"
chmod 755 "${STAGING}/sim/build.sh"
cp "${SCRIPT_DIR}/README.md" "${SCRIPT_DIR}/install.sh" "${SCRIPT_DIR}/version.txt" "$STAGING/"
if [[ -f "${SCRIPT_DIR}/LICENSE" ]]; then
    cp "${SCRIPT_DIR}/LICENSE" "$STAGING/"
fi

# Exercise the staged root layout before creating an archive. The installed
# <prefix>/bin layout is tested separately by tests/harness.sh.
env -u BABY_SKINK_HOME "${STAGING}/baby-skink" --version | grep -Fx "baby-skink $VERSION" >/dev/null || \
    fail "Staged compiler cannot report its version"
env -u BABY_SKINK_HOME "${STAGING}/baby-skink" --board-info uno | grep -Fx 'mcu: atmega328p' >/dev/null || \
    fail "Staged compiler cannot locate its board profiles"
[[ -x "${STAGING}/baby-skink-serial" ]] || fail "Staged serial monitor helper is missing"
[[ "$(env -u BABY_SKINK_HOME "${STAGING}/baby-skink" --print-module-home)" == "${STAGING}/home" ]] || \
    fail "Staged compiler cannot locate its module overlay"

mkdir -p "$OUTPUT_DIR"
ARCHIVE_NAME="baby-skink-${VERSION}-${TARGET}.tar.gz"
ARCHIVE_PATH="${OUTPUT_DIR}/${ARCHIVE_NAME}"
info "Packaging $ARCHIVE_NAME"
COPYFILE_DISABLE=1 tar -czf "$ARCHIVE_PATH" -C "$STAGING" .

if command -v sha256sum >/dev/null 2>&1; then
    (cd "$OUTPUT_DIR" && sha256sum "$ARCHIVE_NAME" > "${ARCHIVE_NAME}.sha256")
elif command -v shasum >/dev/null 2>&1; then
    (cd "$OUTPUT_DIR" && shasum -a 256 "$ARCHIVE_NAME" > "${ARCHIVE_NAME}.sha256")
else
    fail "Neither sha256sum nor shasum is available; refusing an unverifiable release"
fi

info "Created: $ARCHIVE_PATH"
info "Checksum: ${ARCHIVE_PATH}.sha256"

if [[ "$PUBLISH" -eq 0 ]]; then
    info "Local package only; no commit, tag, push, or release was created"
    exit 0
fi

info "Committing release version and compiler binary"
git -C "$SCRIPT_DIR" add -- version.txt pkg/version.skink baby-skink
if ! git -C "$SCRIPT_DIR" diff --cached --quiet; then
    git -C "$SCRIPT_DIR" commit -m "Release baby-skink v${VERSION}"
fi
# A no-op version commit must not leave the release target unpushed, and the
# GitHub tag must name the exact commit used for the archive rather than the
# default branch head at whatever time gh happens to create it.
git -C "$SCRIPT_DIR" push origin HEAD
RELEASE_COMMIT="$(git -C "$SCRIPT_DIR" rev-parse HEAD)"

ARCHIVE_PATH="$(cd "$OUTPUT_DIR" && pwd)/${ARCHIVE_NAME}"
CHECKSUM_PATH="${ARCHIVE_PATH}.sha256"
if gh release view "v${VERSION}" >/dev/null 2>&1; then
    info "Uploading assets to existing release v${VERSION}"
    gh release upload "v${VERSION}" "$ARCHIVE_PATH" "$CHECKSUM_PATH" --clobber
else
    info "Creating GitHub release v${VERSION}"
    gh release create "v${VERSION}" "$ARCHIVE_PATH" "$CHECKSUM_PATH" \
        --target "$RELEASE_COMMIT" \
        --title "baby-skink v${VERSION}" \
        --notes "baby-skink ${VERSION} for ${TARGET}. Install with install.sh from the repository or download this archive and run './install.sh --archive ${ARCHIVE_NAME}'."
fi
info "Release v${VERSION} published"
