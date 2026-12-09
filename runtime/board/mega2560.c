/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/board/mega2560.c
 * Purpose: Arduino Mega 2560 (ATmega2560) board support: provides
 *          skink_board_init() for the Mega 2560. The logical pin map
 *          differs substantially from the 328p boards (D0..D53 +
 *          A0..A15 across ports A..L); that mapping is selected
 *          automatically inside runtime/arch/avr/avr_gpio.c by the
 *          compiler-defined __AVR_ATmega2560__ macro, so this file
 *          stays tiny — startup sequencing only.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Compile with -mmcu=atmega2560 -DF_CPU=16000000UL.
 */
#ifdef __AVR__

#include "../include/skink_rt.h"
#include "../arch/avr/skink_avr_internal.h"

#include <avr/interrupt.h>

#define SKINK_MEGA_LED_PIN 13        /* logical pin of the status LED  */
#define SKINK_MEGA_UART_BAUD 115200  /* console UART0 baud rate        */

/* Board startup: timing base, console UART, LED pin low, interrupts on. */
void skink_board_init(void) {
    skink_avr_timer0_init();
    skink_uart_init(SKINK_MEGA_UART_BAUD);
    skink_pin_mode(SKINK_MEGA_LED_PIN, 1); /* output */
    skink_pin_write(SKINK_MEGA_LED_PIN, 0);
    sei();
}

#endif /* __AVR__ */
