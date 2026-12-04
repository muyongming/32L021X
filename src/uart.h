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
int  uart1_receive_char(void);  /* -1 when no byte available */

void uart2_init(uint32_t baudrate);
void uart2_send_char(char ch);
void uart2_send_string(const char *str);
int  uart2_receive_char(void);  /* -1 when no byte available */

#endif /* UART_H */
