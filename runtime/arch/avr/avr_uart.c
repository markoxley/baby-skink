/* Copyright 2026 Mark Oxley. All rights reserved.
 *
 * Project: baby-skink — MCU-targeting Skink compiler: reuses the
 *          canonical Skink resolver and type checker, lowers checked
 *          programs to portable C99, and links them with this modular
 *          board-specific runtime through the target's vendor toolchain.
 *
 * File:    runtime/arch/avr/avr_uart.c
 * Purpose: AVR UART0 driver for the baby-skink runtime: implements the
 *          skink_uart_* ABI plus the skink_out_byte platform hook
 *          (runtime console output == UART0 TX) using direct register
 *          access. Works for ATmega328p and ATmega2560 because both
 *          expose UART0 through the same register names
 *          (UCSR0A/UDR0/...).
 * Author:  Mark Oxley
 * Created: 2026
 *
 * SPDX-License-Identifier: MIT
 *
 * See the LICENSE file in the repository root for the full license text.
 *
 * RX is interrupt-driven into a small ring buffer so bytes are not
 * lost while generated code is busy; TX is simple blocking polling
 * (correct, if not fancy). No dynamic allocation: the ring buffer is
 * static.
 */
#ifdef __AVR__

#include "../../include/skink_rt.h"

#include <avr/io.h>
#include <avr/interrupt.h>

#ifndef SKINK_UART_RXBUF
/* RX ring buffer capacity in bytes; must be a power of two. */
#define SKINK_UART_RXBUF 64u   /* must be a power of two */
#endif

#if (SKINK_UART_RXBUF & (SKINK_UART_RXBUF - 1u)) != 0u
#error "SKINK_UART_RXBUF must be a power of two"
#endif
#if SKINK_UART_RXBUF > 256u
#error "SKINK_UART_RXBUF must be at most 256 with uint8_t ring indexes"
#endif

/* Static RX ring buffer storage. */
static volatile uint8_t skink_rx_buf[SKINK_UART_RXBUF];
static volatile uint8_t skink_rx_head = 0u;   /* written by ISR */
static volatile uint8_t skink_rx_tail = 0u;   /* read by user   */

/* RX-complete interrupt vector name differs across MCU families. */
#if defined(__AVR_ATmega2560__)
#define SKINK_UART_RX_VECT USART0_RX_vect
#else
#define SKINK_UART_RX_VECT USART_RX_vect
#endif

/* UART RX-complete interrupt: push the received byte into the ring
 * buffer, dropping it deliberately when the buffer is full. */
ISR(SKINK_UART_RX_VECT) {
    uint8_t b = UDR0;
    uint8_t next = (uint8_t)((skink_rx_head + 1u) & (SKINK_UART_RXBUF - 1u));
    if (next != skink_rx_tail) {
        /* room: store. If full, the byte is dropped deliberately —
         * corrupting the queue would be worse. */
        skink_rx_buf[skink_rx_head] = b;
        skink_rx_head = next;
    }
}

/* Initialise UART0 at `baud` bits/s with an 8N1 frame format; baud <= 0
 * selects the 115200 default. Enables RX, TX and the RX interrupt. */
void skink_uart_init(int32_t baud) {
    if (baud <= 0) {
        baud = 115200;
    }
    /* UBRR = F_CPU / (16*baud) - 1, with rounding */
    uint16_t ubrr = (uint16_t)((F_CPU / 16u + (uint32_t)baud / 2u) / (uint32_t)baud - 1u);
    UBRR0H = (uint8_t)(ubrr >> 8);
    UBRR0L = (uint8_t)(ubrr & 0xFFu);
    UCSR0A = 0u;
    /* RX/TX enable, RX complete interrupt enable; 8N1 frame format */
    UCSR0B = (uint8_t)((1u << RXEN0) | (1u << TXEN0) | (1u << RXCIE0));
    UCSR0C = (uint8_t)((1u << UCSZ01) | (1u << UCSZ00));
}

/* Blocking write of one byte to UART0 TX. */
void skink_uart_write_byte(int32_t b) {
    while ((UCSR0A & (1u << UDRE0)) == 0u) {
        /* wait for transmit buffer empty */
    }
    UDR0 = (uint8_t)(b & 0xFF);
}

/* Count of bytes waiting in the RX ring buffer. */
int32_t skink_uart_available(void) {
    return (int32_t)((skink_rx_head - skink_rx_tail) & (SKINK_UART_RXBUF - 1u));
}

/* Pop one byte from the RX ring buffer; -1 when empty. */
int32_t skink_uart_read_byte(void) {
    if (skink_rx_head == skink_rx_tail) {
        return -1;
    }
    uint8_t b = skink_rx_buf[skink_rx_tail];
    skink_rx_tail = (uint8_t)((skink_rx_tail + 1u) & (SKINK_UART_RXBUF - 1u));
    return (int32_t)b;
}

/* platform byte-output hook: console output goes to UART0 TX.
 * A '\n' is preceded by '\r' so dumb terminals render newlines. */
void skink_out_byte(uint8_t b) {
    if (b == (uint8_t)'\n') {
        skink_uart_write_byte((int32_t)'\r');
    }
    skink_uart_write_byte((int32_t)b);
}

#endif /* __AVR__ */
