#!/usr/bin/env python3
# Copyright 2026 Mark Oxley. All rights reserved.
#
# Project: baby-skink — MCU-targeting Skink compiler.
#          Reuses the canonical Skink frontend, emits portable C99, and
#          links through each board's direct vendor toolchain.
#
# File:    tests/serial_test.py
# Purpose: Pseudoterminal regression test for the POSIX serial monitor
#          helper's bidirectional byte copying and clean interrupt shutdown.
# Author:  Mark Oxley
# Created: 2026
#
# SPDX-License-Identifier: MIT
#
# See the LICENSE file in the repository root for the full license text.

"""PTY round-trip test for baby-skink-serial."""

import os
import pty
import select
import signal
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
HELPER = os.environ.get("BABY_SKINK_SERIAL", os.path.join(HERE, "..", "baby-skink-serial"))


def read_until(fd, expected, timeout=3.0):
    """Read fd until expected bytes appear or the deadline expires."""
    data = b""
    deadline = time.monotonic() + timeout
    while expected not in data and time.monotonic() < deadline:
        remaining = deadline - time.monotonic()
        ready, _, _ = select.select([fd], [], [], max(0.0, remaining))
        if not ready:
            break
        chunk = os.read(fd, 512)
        if not chunk:
            break
        data += chunk
    return data


def main():
    if not os.path.isfile(HELPER) or not os.access(HELPER, os.X_OK):
        print(f"not ok serial helper missing or not executable: {HELPER}")
        return 1

    master, slave = pty.openpty()
    slave_name = os.ttyname(slave)
    proc = subprocess.Popen(
        [HELPER, slave_name, "115200"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        close_fds=True,
    )
    try:
        os.write(master, b"board-to-host\n")
        from_board = read_until(proc.stdout.fileno(), b"board-to-host\n")
        if b"board-to-host\n" not in from_board:
            print(f"not ok serial-to-stdout round trip (got {from_board!r})")
            return 1
        print("ok serial-to-stdout round trip")

        proc.stdin.write(b"host-to-board\n")
        proc.stdin.flush()
        from_host = read_until(master, b"host-to-board\n")
        if b"host-to-board\n" not in from_host:
            print(f"not ok stdin-to-serial round trip (got {from_host!r})")
            return 1
        print("ok stdin-to-serial round trip")

        proc.send_signal(signal.SIGINT)
        try:
            rc = proc.wait(timeout=3.0)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            print("not ok interrupt exits monitor cleanly")
            return 1
        if rc != 0:
            err = proc.stderr.read().decode(errors="replace")
            print(f"not ok interrupt exits monitor cleanly (status {rc}: {err})")
            return 1
        print("ok interrupt exits monitor cleanly")
        return 0
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    raise SystemExit(main())
