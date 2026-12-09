/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/board/nano.c
 * Purpose: Arduino Nano (ATmega328p) board support for baby-skink:
 *          provides skink_board_init() for the Nano. Electrically the
 *          Nano is a Uno-class 328p board (same logical pin map in
 *          runtime/arch/avr/avr_gpio.c, same LED on pin 13); it is kept
 *          as its own file because Nano variants expose A6/A7 as
 *          input-only analog pins and future board-specific tweaks
 *          (e.g. those extra channels once ADC support lands) belong
 *          here rather than in shared code.
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * Compile with -mmcu=atmega328p -DF_CPU=16000000UL.
 */
#ifdef __AVR__

#include "../include/skink_rt.h"
#include "../arch/avr/skink_avr_internal.h"

#include <avr/interrupt.h>

#define SKINK_NANO_LED_PIN 13        /* logical pin of the status LED  */
#define SKINK_NANO_UART_BAUD 115200  /* console UART0 baud rate        */

/* Board startup: timing base, console UART, LED pin low, interrupts on. */
void skink_board_init(void) {
    skink_avr_timer0_init();
    skink_uart_init(SKINK_NANO_UART_BAUD);
    skink_pin_mode(SKINK_NANO_LED_PIN, 1); /* output */
    skink_pin_write(SKINK_NANO_LED_PIN, 0);
    sei();
}

#endif /* __AVR__ */
