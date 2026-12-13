/**
 * @file    uart.h
 * @brief   Register-level UART drivers for AT32L021.
 *
 *   USART1 (debug): PA9 = TX (mux1), PA10 = RX (mux1), on APB2.
 *                   stdout/stderr (printf) and stdin are routed here.
 *   USART2 (EA038) : PA2 = TX (mux1), PA3  = RX (mux1), on APB1.
 *                   Carries binary protocol frames only.
 */
#ifndef UART_H
#define UART_H

#include <stdint.h>

#define UART1_BAUDRATE 115200U  /* debug console on PA9/PA10 */
#define UART2_BAUDRATE 115200U  /* EA038 link on PA2/PA3     */

void uart1_init(uint32_t baudrate);
void uart1_send_char(char ch);
void uart1_send_string(const char *str);
/* 1 after uart1_init() completes.  RT-Thread's console output checks this so
 * early startup prints (rt_show_version) don't block on an unclocked USART1. */
extern volatile unsigned int uart1_initialized;
int  uart1_receive_char(void);  /* -1 when no byte available */

void uart2_init(uint32_t baudrate);
void uart2_send_char(char ch);
void uart2_send_string(const char *str);
int  uart2_receive_char(void);  /* -1 when no byte available */

/* USART1 interrupt-driven RX (PA10), used by the debug CLI.  printf still
 * transmits on PA9; the CLI polls uart1_receive_char() from the ring. */
#define UART1_RX_BUF_SIZE 128U
uint16_t uart1_rx_available(void);
uint16_t uart1_rx_overflow(void);

/* USART2 interrupt-driven RX (PA3).  Bytes are buffered in a ring and, when
 * UART2_RX_MIRROR is enabled, echoed to the USART1 debug console immediately
 * inside the ISR as HEX.  proto_poll() should keep calling uart2_receive_char(). */
/* 256 bytes = 22 ms of traffic at 115200, so a burst that arrives while the
 * main loop is busy with an amp preset is still buffered. */
#define UART2_RX_BUF_SIZE 256U
void uart2_rx_mirror_enable(uint8_t on);   /* 1 = echo RX bytes to debug UART */
/* Format one RX byte for the debug console.  Call from the MAIN LOOP only:
 * it blocks on USART1 TX (~1.1 ms worst case), which must never happen
 * inside the USART2 RX ISR or bytes would be lost. */
void uart2_mirror_byte(uint8_t byte);
uint16_t uart2_rx_available(void);
uint16_t uart2_rx_overflow(void);          /* bytes dropped, software ring full  */
uint16_t uart2_rx_hw_overrun(void);        /* bytes lost, USART ROERR (hardware) */

#endif /* UART_H */
