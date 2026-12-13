#!/usr/bin/env bash
# Copyright 2026 Mark Oxley. All rights reserved.
#
# Project: baby-skink — MCU-targeting Skink compiler: reuses the
#          canonical Skink resolver and type checker, lowers checked
#          programs to portable C99, and links them with a modular
#          board-specific runtime through the target's vendor toolchain.
#
# File:    install.sh
# Purpose: Install baby-skink from a verified GitHub release archive,
#          including the compiler, board profiles, overlay modules,
#          runtime/simulator sources, examples, and documentation.
# Author:  Mark Oxley
# Created: 2026
#
# SPDX-License-Identifier: MIT
#
# See the LICENSE file in the repository root for the full license text.
#
# Usage:
#   curl -fsSL https://raw.githubusercontent.com/markoxley/baby-skink/main/install.sh | bash
#   ./install.sh --version 0.1.0
#   ./install.sh --archive dist/baby-skink-0.1.0-linux-x86_64.tar.gz --no-shell-rc
#
# --archive installs a local release without network access and is also
# the packaged-install regression-test entry point. Checksums are mandatory
# unless --allow-unverified is explicitly supplied.

set -euo pipefail

BABY_SKINK_REPO="${BABY_SKINK_REPO:-markoxley/baby-skink}"
BABY_SKINK_PREFIX="${BABY_SKINK_PREFIX:-$HOME/.local/baby-skink}"
BABY_SKINK_VERSION="${BABY_SKINK_VERSION:-latest}"
BABY_SKINK_ARCH="${BABY_SKINK_ARCH:-}"
UPDATE_SHELL_RC=1
INSTALL_DEPS=1
ALLOW_UNVERIFIED=0
ARCHIVE_OVERRIDE=""

info()  { printf '\033[1;34m==>\033[0m %s\n' "$*"; }
warn()  { printf '\033[1;33mwarn:\033[0m %s\n' "$*"; }
error() { printf '\033[1;31merror:\033[0m %s\n' "$*" >&2; }
fail()  { error "$*"; exit 1; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --version)
            [[ $# -ge 2 ]] || fail "--version requires a value"
            BABY_SKINK_VERSION="$2"
            shift 2
            ;;
        --arch)
            [[ $# -ge 2 ]] || fail "--arch requires a value"
            BABY_SKINK_ARCH="$2"
            shift 2
            ;;
        --prefix)
            [[ $# -ge 2 ]] || fail "--prefix requires a value"
            BABY_SKINK_PREFIX="$2"
            shift 2
            ;;
        --repo)
            [[ $# -ge 2 ]] || fail "--repo requires a value"
            BABY_SKINK_REPO="$2"
            shift 2
            ;;
        --archive)
            [[ $# -ge 2 ]] || fail "--archive requires a value"
            ARCHIVE_OVERRIDE="$2"
            shift 2
            ;;
        --no-shell-rc) UPDATE_SHELL_RC=0; shift ;;
        --no-deps) INSTALL_DEPS=0; shift ;;
        --allow-unverified) ALLOW_UNVERIFIED=1; shift ;;
        -h|--help)
            sed -n '17,29p' "${BASH_SOURCE[0]}"
            cat <<'EOF'

Options:
  --version <ver>       Release version (default: latest)
  --arch <arch>         x86_64 or arm64 (default: detect)
  --prefix <path>       Install prefix (default: ~/.local/baby-skink)
  --repo <owner/repo>   GitHub release repository
  --archive <path>      Install a local archive instead of downloading
  --no-shell-rc         Do not update shell PATH/BABY_SKINK_HOME settings
  --no-deps             Do not try to install host/AVR build dependencies
  --allow-unverified    Permit an archive with no usable checksum
EOF
            exit 0
            ;;
        *) fail "Unknown option: $1 (use --help)" ;;
    esac
done

OS="$(uname -s)"
ARCH="$(uname -m)"
case "$OS" in
    Linux) OS=linux ;;
    Darwin) OS=darwin ;;
    *) fail "Unsupported OS: $OS (Linux and macOS are supported)" ;;
esac
ARCH="${BABY_SKINK_ARCH:-$ARCH}"
case "$ARCH" in
    x86_64|amd64) ARCH=x86_64 ;;
    aarch64|arm64) ARCH=arm64 ;;
    *) fail "Unsupported architecture: $ARCH (x86_64 and arm64 are supported)" ;;
esac
TARGET="${OS}-${ARCH}"
info "Platform: $TARGET"

# Dependencies are needed only when compiling firmware, not to execute the
# installer itself. Install them best-effort when a supported package
# manager is available; otherwise print exact manual guidance.
install_dependencies() {
    local sudo_cmd=""
    if [[ "${EUID:-$(id -u)}" -ne 0 ]] && command -v sudo >/dev/null 2>&1; then
        sudo_cmd=sudo
    fi
    if [[ "$OS" == darwin ]]; then
        warn "Install build dependencies with: brew install gcc make git avr-gcc avrdude"
        return
    fi
    if command -v apt-get >/dev/null 2>&1; then
        $sudo_cmd apt-get update
        $sudo_cmd apt-get install -y build-essential git gcc-avr avr-libc binutils-avr avrdude
    elif command -v dnf >/dev/null 2>&1; then
        $sudo_cmd dnf install -y gcc make git avr-gcc avr-libc avr-binutils avrdude
    elif command -v pacman >/dev/null 2>&1; then
        $sudo_cmd pacman -Sy --needed --noconfirm base-devel git avr-gcc avr-libc avr-binutils avrdude
    elif command -v apk >/dev/null 2>&1; then
        $sudo_cmd apk add build-base git avr-gcc avr-libc avr-binutils avrdude
    else
        warn "No supported package manager found; install a C compiler, make, git, avr-gcc, and avrdude manually"
    fi
}

if [[ "$INSTALL_DEPS" -eq 1 ]]; then
    if ! command -v cc >/dev/null 2>&1 || ! command -v avr-gcc >/dev/null 2>&1; then
        info "Installing host and AVR build dependencies"
        install_dependencies
    fi
else
    info "Skipping dependency installation (--no-deps)"
fi

TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

if [[ -n "$ARCHIVE_OVERRIDE" ]]; then
    [[ -f "$ARCHIVE_OVERRIDE" ]] || fail "Archive not found: $ARCHIVE_OVERRIDE"
    ARCHIVE_DIR="$(cd "$(dirname "$ARCHIVE_OVERRIDE")" && pwd)"
    ARCHIVE_NAME="$(basename "$ARCHIVE_OVERRIDE")"
    ARCHIVE_PATH="${ARCHIVE_DIR}/${ARCHIVE_NAME}"
else
    if [[ "$BABY_SKINK_VERSION" == latest ]]; then
        info "Resolving latest release"
        if command -v gh >/dev/null 2>&1; then
            BABY_SKINK_VERSION="$(gh release view --repo "$BABY_SKINK_REPO" --json tagName --jq .tagName 2>/dev/null || true)"
        fi
        if [[ -z "$BABY_SKINK_VERSION" ]]; then
            latest_url="$(curl -fsSI "https://github.com/${BABY_SKINK_REPO}/releases/latest" 2>/dev/null \
                | tr -d '\r' | awk 'tolower($1) == "location:" {print $2}' | tail -1)"
            BABY_SKINK_VERSION="${latest_url##*/}"
        fi
        [[ -n "$BABY_SKINK_VERSION" ]] || fail "Could not determine the latest release"
    fi
    BABY_SKINK_VERSION="${BABY_SKINK_VERSION#v}"
    [[ "$BABY_SKINK_VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || fail "Invalid release version: $BABY_SKINK_VERSION"
    ARCHIVE_NAME="baby-skink-${BABY_SKINK_VERSION}-${TARGET}.tar.gz"
    DOWNLOAD_URL="https://github.com/${BABY_SKINK_REPO}/releases/download/v${BABY_SKINK_VERSION}/${ARCHIVE_NAME}"
    ARCHIVE_PATH="${TMPDIR}/${ARCHIVE_NAME}"
    info "Downloading $DOWNLOAD_URL"
    curl -fsSL -o "$ARCHIVE_PATH" "$DOWNLOAD_URL" || fail "Release download failed"
fi

# Verify against the checksum published beside the archive. Local --archive
# installs use the adjacent .sha256 file in exactly the same way.
CHECKSUM_PATH="${ARCHIVE_PATH}.sha256"
if [[ -z "$ARCHIVE_OVERRIDE" ]]; then
    curl -fsSL -o "$CHECKSUM_PATH" "${DOWNLOAD_URL}.sha256" || rm -f "$CHECKSUM_PATH"
fi
if [[ -f "$CHECKSUM_PATH" ]]; then
    info "Verifying archive checksum"
    # `sha256sum -c` can succeed when any listed file verifies, so a naive
    # check does not prove that the archive itself was hashed. Select the
    # entry for this exact archive name and compare the digest explicitly.
    expected=""
    while read -r hash name _; do
        name="${name#\*}"
        if [[ "$name" == "$ARCHIVE_NAME" ]]; then
            expected="$hash"
            break
        fi
    done < "$CHECKSUM_PATH"
    [[ "$expected" =~ ^[0-9a-fA-F]{64}$ ]] || \
        fail "Checksum file has no SHA-256 entry for $ARCHIVE_NAME"
    if command -v sha256sum >/dev/null 2>&1; then
        actual="$(sha256sum "$ARCHIVE_PATH" | awk '{print $1}')"
    elif command -v shasum >/dev/null 2>&1; then
        actual="$(shasum -a 256 "$ARCHIVE_PATH" | awk '{print $1}')"
    elif [[ "$ALLOW_UNVERIFIED" -eq 1 ]]; then
        actual="$expected"
        warn "No SHA-256 tool available; continuing unverified"
    else
        fail "No SHA-256 tool available (use --allow-unverified to override)"
    fi
    expected="$(printf '%s' "$expected" | tr 'A-F' 'a-f')"
    actual="$(printf '%s' "$actual" | tr 'A-F' 'a-f')"
    [[ "$actual" == "$expected" ]] || fail "Archive checksum does not match $ARCHIVE_NAME"
elif [[ "$ALLOW_UNVERIFIED" -eq 1 ]]; then
    warn "No checksum file; continuing unverified"
else
    fail "No checksum file found (use --allow-unverified to override)"
fi

# Reject absolute paths, traversal, and link members before extraction:
# releases contain only regular files and directories below their root.
# The member type list and pathname list are read as two independent streams
# because `tar -tv` column layout differs between GNU tar and BSD/macOS tar.
validate_archive_members() {
    local archive="$1" type path status=0
    local types_file="${TMPDIR}/archive-types" names_file="${TMPDIR}/archive-names"
    if ! tar -tvzf "$archive" 2>/dev/null | sed 's/^\(.\).*$/\1/' > "$types_file"; then
        return 2
    fi
    if ! tar -tzf "$archive" 2>/dev/null > "$names_file"; then
        return 2
    fi
    if [[ "$(sed '/^$/d' "$types_file" | wc -l)" != "$(sed '/^$/d' "$names_file" | wc -l)" ]]; then
        return 3
    fi

    exec 3<"$types_file" 4<"$names_file"
    while IFS= read -r type <&3 && IFS= read -r path <&4; do
        case "$type" in d|-) ;; *)
            status=2
            break
            ;;
        esac
        path="${path#./}"
        [[ -z "$path" || "$path" == . ]] && continue
        case "$path" in /*|..|../*|*/..|*/../*|*//*|*:*)
            status=4
            break
            ;;
        esac
    done
    exec 3<&- 4<&-
    return "$status"
}

STAGING="${TMPDIR}/staging"
mkdir -p "$STAGING"
validate_archive_members "$ARCHIVE_PATH" || fail "Archive contains unsafe or unsupported members"
if ! tar -xzf "$ARCHIVE_PATH" -C "$STAGING" --no-same-owner --no-same-permissions 2>/dev/null; then
    # BSD/macOS tar does not accept both GNU ownership flags. Do not layer
    # the fallback over a partial extraction; restart the dedicated staging
    # directory so failure modes remain deterministic.
    rm -rf "$STAGING"
    mkdir -p "$STAGING"
    tar -xzf "$ARCHIVE_PATH" -C "$STAGING" || fail "Archive extraction failed"
fi

[[ -f "${STAGING}/baby-skink" ]] || fail "Archive has no baby-skink executable"
[[ -f "${STAGING}/baby-skink-serial" ]] || fail "Archive has no baby-skink-serial executable"
for dir in boards home runtime sim; do
    [[ -d "${STAGING}/${dir}" ]] || fail "Archive is incomplete: missing ${dir}/"
done

# Normalize redundant trailing slashes before the safety comparison: without
# this, `//` or `$HOME/` would bypass the exact root/home checks and the
# wholesale resource replacement below could delete the wrong directories.
while [[ "$BABY_SKINK_PREFIX" == */ && "$BABY_SKINK_PREFIX" != / ]]; do
    BABY_SKINK_PREFIX="${BABY_SKINK_PREFIX%/}"
done
[[ -n "$BABY_SKINK_PREFIX" && "$BABY_SKINK_PREFIX" != / && \
   "$BABY_SKINK_PREFIX" != "$HOME" && "$BABY_SKINK_PREFIX" != . && \
   "$BABY_SKINK_PREFIX" != .. ]] || \
    fail "Unsafe installation prefix: $BABY_SKINK_PREFIX"
# The prefix is written into shell startup files. Reject shell-active
# characters rather than relying on ad-hoc quoting in four different rc
# syntaxes; dedicated installation directories never need them in practice.
prefix_shell_unsafe=0
case "$BABY_SKINK_PREFIX" in *\"*) prefix_shell_unsafe=1 ;; esac
case "$BABY_SKINK_PREFIX" in *\'*) prefix_shell_unsafe=1 ;; esac
case "$BABY_SKINK_PREFIX" in *\`*) prefix_shell_unsafe=1 ;; esac
case "$BABY_SKINK_PREFIX" in *\$*) prefix_shell_unsafe=1 ;; esac
case "$BABY_SKINK_PREFIX" in *\\*) prefix_shell_unsafe=1 ;; esac
case "$BABY_SKINK_PREFIX" in *$'\n'*) prefix_shell_unsafe=1 ;; esac
[[ "$prefix_shell_unsafe" -eq 0 ]] || \
    fail "Installation prefix contains shell-unsafe characters: $BABY_SKINK_PREFIX"
if [[ "$BABY_SKINK_PREFIX" != /* ]]; then
    BABY_SKINK_PREFIX="$(pwd)/${BABY_SKINK_PREFIX}"
fi
info "Installing to $BABY_SKINK_PREFIX"
mkdir -p "${BABY_SKINK_PREFIX}/bin"
cp -f "${STAGING}/baby-skink" "${BABY_SKINK_PREFIX}/bin/baby-skink"
cp -f "${STAGING}/baby-skink-serial" "${BABY_SKINK_PREFIX}/bin/baby-skink-serial"
chmod 755 "${BABY_SKINK_PREFIX}/bin/baby-skink" "${BABY_SKINK_PREFIX}/bin/baby-skink-serial"
# Replace each versioned resource tree wholesale. Leaving old runtime or
# board files behind would recreate the binary/stdlib skew class that a
# release installer is specifically supposed to prevent.
for dir in boards home runtime sim docs examples serial; do
    if [[ -d "${STAGING}/${dir}" ]]; then
        rm -rf "${BABY_SKINK_PREFIX:?}/${dir}"
        cp -R "${STAGING}/${dir}" "${BABY_SKINK_PREFIX}/${dir}"
    fi
done
for file in README.md install.sh version.txt LICENSE; do
    if [[ -f "${STAGING}/${file}" ]]; then
        cp -f "${STAGING}/${file}" "${BABY_SKINK_PREFIX}/${file}"
    fi
done

BIN="${BABY_SKINK_PREFIX}/bin/baby-skink"
[[ -x "$BIN" ]] || fail "Installed compiler is not executable"
env -u BABY_SKINK_HOME "$BIN" --version >/dev/null 2>&1 || fail "Installed compiler cannot execute"
env -u BABY_SKINK_HOME "$BIN" --board-info uno | grep -Fx 'mcu: atmega328p' >/dev/null || \
    fail "Installed compiler cannot locate the bundled board profiles"
[[ -x "${BABY_SKINK_PREFIX}/bin/baby-skink-serial" ]] || fail "Installed serial monitor helper is missing"
[[ "$(env -u BABY_SKINK_HOME "$BIN" --print-module-home)" == "${BABY_SKINK_PREFIX}/home" ]] || \
    fail "Installed compiler cannot locate the bundled module overlay"

# The smoke check is intentionally a real compilation: --version alone does
# not prove that home/, runtime/, and board profiles were installed at the
# paths the compiler actually resolves.
if command -v cc >/dev/null 2>&1 && [[ -f "${BABY_SKINK_PREFIX}/examples/common/hello.skink" ]]; then
    info "Running installed-compiler host smoke test"
    (cd "$TMPDIR" && env -u BABY_SKINK_HOME "$BIN" --board host -o "${TMPDIR}/install-hello" \
        "${BABY_SKINK_PREFIX}/examples/common/hello.skink" >/dev/null)
    "${TMPDIR}/install-hello" | grep -F 'hello from baby-skink' >/dev/null || \
        fail "Installed host smoke program produced incorrect output"
else
    warn "No host C compiler found; skipped the compile-and-run smoke test"
fi

add_to_rc() {
    local rc_file="$1"
    [[ -f "$rc_file" ]] || return 0
    if grep -q 'BABY_SKINK_HOME' "$rc_file" 2>/dev/null; then
        info "Shell config already has baby-skink paths: $rc_file"
        return 0
    fi
    info "Updating $rc_file"
    cat >> "$rc_file" <<EOF

# baby-skink compiler toolset
export BABY_SKINK_HOME="${BABY_SKINK_PREFIX}"
export PATH="${BABY_SKINK_PREFIX}/bin:\$PATH"
EOF
}

if [[ "$UPDATE_SHELL_RC" -eq 1 ]]; then
    UPDATED_ANY=0
    for rc_file in "$HOME/.bashrc" "$HOME/.bash_profile" "$HOME/.zshrc"; do
        if [[ -f "$rc_file" ]]; then
            add_to_rc "$rc_file"
            UPDATED_ANY=1
        fi
    done
    FISH_CONFIG="$HOME/.config/fish/config.fish"
    if [[ -f "$FISH_CONFIG" ]]; then
        if ! grep -q 'BABY_SKINK_HOME' "$FISH_CONFIG" 2>/dev/null; then
            info "Updating $FISH_CONFIG"
            cat >> "$FISH_CONFIG" <<EOF

# baby-skink compiler toolset
set -gx BABY_SKINK_HOME "${BABY_SKINK_PREFIX}"
set -gx PATH "${BABY_SKINK_PREFIX}/bin" \$PATH
EOF
        fi
        UPDATED_ANY=1
    fi
    if [[ "$UPDATED_ANY" -eq 0 && -f "$HOME/.profile" ]]; then
        add_to_rc "$HOME/.profile"
    fi
fi

info "baby-skink installed successfully"
echo "  Compiler: $BIN"
echo "  Resources: $BABY_SKINK_PREFIX"
echo "  Verify with: $BIN --version"
if [[ "$UPDATE_SHELL_RC" -eq 1 ]]; then
    echo "Restart your shell, then use: baby-skink --list-boards"
fi
for tool in avr-gcc avr-objcopy avrdude; do
    command -v "$tool" >/dev/null 2>&1 || warn "$tool is not installed; AVR build/flash features need it"
done
