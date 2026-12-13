// Copyright 2026 Mark Oxley. All rights reserved.
//
// Project: baby-skink — MCU-targeting Skink compiler.
//          Reuses the canonical Skink frontend, emits portable C99, and
//          links through each board's direct vendor toolchain.
//
// File:    serial/serialmon.c
// Purpose: Minimal POSIX bidirectional serial-port monitor used by the
//          baby-skink CLI; configures a serial device and copies bytes in
//          both directions without depending on external monitor programs.
// Author:  Mark Oxley
// Created: 2026
//
// SPDX-License-Identifier: MIT
//
// See the LICENSE file in the repository root for the full license text.

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

static volatile sig_atomic_t stop_requested = 0;
static struct termios saved_serial;
static int serial_saved = 0;
static struct termios saved_stdin;
static int stdin_saved = 0;

// on_signal records termination requests. The poll loop performs the real
// cleanup in normal flow, keeping the handler async-signal-safe.
static void on_signal(int sig) {
    (void)sig;
    stop_requested = 1;
}

// install_signal_handlers uses non-restarting signal handlers so poll(2)
// wakes promptly with EINTR when the user interrupts the monitor.
static void install_signal_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
}

// restore_termios returns both the serial device and stdin terminal state to
// their original settings. Both are best-effort because process exit must
// never be blocked by a disappearing USB device.
static void restore_termios(int serial_fd) {
    if (serial_saved) {
        tcsetattr(serial_fd, TCSANOW, &saved_serial);
    }
    if (stdin_saved) {
        tcsetattr(STDIN_FILENO, TCSANOW, &saved_stdin);
    }
}

// make_raw_8n1 applies the raw-mode subset needed for binary serial data.
// ISIG is deliberately preserved: Ctrl-C remains a local interrupt for the
// monitor instead of being forwarded as an opaque byte to firmware.
static void make_raw_8n1(struct termios *tio) {
    tio->c_iflag &= (tcflag_t)~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    tio->c_oflag &= (tcflag_t)~OPOST;
    tio->c_lflag &= (tcflag_t)~(ECHO | ECHONL | ICANON | IEXTEN);
    tio->c_cflag &= (tcflag_t)~(CSIZE | PARENB);
    tio->c_cflag |= CS8 | CLOCAL | CREAD;
    tio->c_cc[VMIN] = 0;
    tio->c_cc[VTIME] = 0;
}

// baud_constant maps a small set of common serial baud rates to the host's
// termios constants. Unsupported values are explicit errors rather than a
// silently wrong terminal speed.
static int baud_constant(int baud, speed_t *speed) {
    switch (baud) {
#ifdef B300
        case 300: *speed = B300; return 0;
#endif
#ifdef B1200
        case 1200: *speed = B1200; return 0;
#endif
#ifdef B2400
        case 2400: *speed = B2400; return 0;
#endif
#ifdef B4800
        case 4800: *speed = B4800; return 0;
#endif
#ifdef B9600
        case 9600: *speed = B9600; return 0;
#endif
#ifdef B19200
        case 19200: *speed = B19200; return 0;
#endif
#ifdef B38400
        case 38400: *speed = B38400; return 0;
#endif
#ifdef B57600
        case 57600: *speed = B57600; return 0;
#endif
#ifdef B115200
        case 115200: *speed = B115200; return 0;
#endif
#ifdef B230400
        case 230400: *speed = B230400; return 0;
#endif
#ifdef B460800
        case 460800: *speed = B460800; return 0;
#endif
#ifdef B921600
        case 921600: *speed = B921600; return 0;
#endif
        default: break;
    }
    return -1;
}

// write_all writes the complete buffer unless an unrecoverable error occurs.
static int write_all(int fd, const unsigned char *buf, size_t len) {
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(fd, buf + done, len - done);
        if (n > 0) {
            done += (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR) {
            if (stop_requested) {
                return -1;
            }
            continue;
        }
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: baby-skink-serial <port> <baud>\n");
        return 2;
    }
    char *end = NULL;
    long parsed = strtol(argv[2], &end, 10);
    if (end == argv[2] || *end != '\0' || parsed <= 0 || parsed > 4000000) {
        fprintf(stderr, "error: invalid baud rate '%s'\n", argv[2]);
        return 2;
    }
    speed_t speed;
    if (baud_constant((int)parsed, &speed) != 0) {
        fprintf(stderr, "error: unsupported baud rate %ld\n", parsed);
        return 2;
    }

    int serial_fd = open(argv[1], O_RDWR | O_NOCTTY);
    if (serial_fd < 0) {
        fprintf(stderr, "error: cannot open %s: %s\n", argv[1], strerror(errno));
        return 1;
    }

    if (tcgetattr(serial_fd, &saved_serial) != 0) {
        fprintf(stderr, "error: %s is not a serial terminal: %s\n", argv[1], strerror(errno));
        close(serial_fd);
        return 1;
    }
    serial_saved = 1;
    struct termios serial_raw = saved_serial;
    make_raw_8n1(&serial_raw);
    if (cfsetispeed(&serial_raw, speed) != 0 || cfsetospeed(&serial_raw, speed) != 0 ||
        tcsetattr(serial_fd, TCSANOW, &serial_raw) != 0) {
        fprintf(stderr, "error: cannot configure %s at %ld baud: %s\n", argv[1], parsed, strerror(errno));
        close(serial_fd);
        return 1;
    }

    if (isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &saved_stdin) == 0) {
        stdin_saved = 1;
        struct termios stdin_raw = saved_stdin;
        make_raw_8n1(&stdin_raw);
        if (tcsetattr(STDIN_FILENO, TCSANOW, &stdin_raw) != 0) {
            stdin_saved = 0;
        }
    }

    install_signal_handlers();

    int rc = 0;
    int stdin_open = 1;
    while (!stop_requested) {
        struct pollfd fds[2];
        fds[0].fd = stdin_open ? STDIN_FILENO : -1;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = serial_fd;
        fds[1].events = POLLIN;
        fds[1].revents = 0;
        int prc = poll(fds, 2, -1);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            fprintf(stderr, "\nerror: serial monitor poll failed: %s\n", strerror(errno));
            rc = 1;
            break;
        }

        if (stdin_open && (fds[0].revents & (POLLIN | POLLHUP)) != 0) {
            unsigned char buf[512];
            ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
            if (n == 0) {
                stdin_open = 0;
            } else if (n > 0) {
                if (write_all(serial_fd, buf, (size_t)n) != 0) {
                    fprintf(stderr, "\nerror: write to serial port failed: %s\n", strerror(errno));
                    rc = 1;
                    break;
                }
            } else if (errno != EINTR && errno != EAGAIN) {
                stdin_open = 0;
            }
        }

        if ((fds[1].revents & (POLLIN | POLLHUP | POLLERR)) != 0) {
            unsigned char buf[512];
            ssize_t n = read(serial_fd, buf, sizeof(buf));
            if (n > 0) {
                if (write_all(STDOUT_FILENO, buf, (size_t)n) != 0) {
                    rc = 1;
                    break;
                }
            } else if (n == 0) {
                fprintf(stderr, "\nserial port closed\n");
                break;
            } else if (errno != EINTR && errno != EAGAIN) {
                fprintf(stderr, "\nerror: read from serial port failed: %s\n", strerror(errno));
                rc = 1;
                break;
            }
        }
    }

    restore_termios(serial_fd);
    close(serial_fd);
    return rc;
}
