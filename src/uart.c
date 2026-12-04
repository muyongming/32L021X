/**
 * @file    uart.c
 * @brief   Register-level USART1/USART2 drivers for AT32L021.
 *
 * USART1 (debug): PA9 = TX (mux1), PA10 = RX (mux1), clocked from PCLK2.
 * USART2 (EA038) : PA2  = TX (mux1), PA3  = RX (mux1), clocked from PCLK1.
 *
 * The baud divider follows Artery's usart_baudrate_set(): round(clk / baud),
 * using the peripheral clock selected in CRM->piclks (PCLK by default).
 */
#include "uart.h"
#include "board.h"
#include "clock.h"

static void uart_config(usart_type *usart, uint32_t clk, uint32_t baudrate)
{
    uint32_t div = (clk * 10U) / baudrate;
    div = ((div % 10U) < 5U) ? (div / 10U) : (div / 10U + 1U);

    usart->ctrl1 = 0U;
    usart->ctrl2 = 0U;
    usart->ctrl3 = 0U;
    usart->baudr_bit.div = (uint16_t)div;

    usart->ctrl1_bit.ten = TRUE;
    usart->ctrl1_bit.ren = TRUE;
    usart->ctrl1_bit.uen = TRUE;
}

void uart1_init(uint32_t baudrate)
{
    /* GPIOA on AHB, USART1 on APB2 */
    CRM->ahben_bit.gpioaen = TRUE;
    CRM->apb2en_bit.usart1en = TRUE;

    CRM->apb2rst_bit.usart1rst = TRUE;
    CRM->apb2rst_bit.usart1rst = FALSE;

    /* PA9 TX: mux1 = usart1_tx, push-pull, stronger drive, no pull */
    board_gpio_mux(GPIOA, 9, GPIO_MUX_1);
    board_gpio_mode(GPIOA, 9, GPIO_MODE_MUX);
    board_gpio_omode(GPIOA, 9, GPIO_OUTPUT_PUSH_PULL);
    board_gpio_pull(GPIOA, 9, GPIO_PULL_NONE);
    board_gpio_drive(GPIOA, 9, GPIO_DRIVE_STRENGTH_STRONGER);

    /* PA10 RX: mux1 = usart1_rx, floating input */
    board_gpio_mux(GPIOA, 10, GPIO_MUX_1);
    board_gpio_mode(GPIOA, 10, GPIO_MODE_MUX);
    board_gpio_pull(GPIOA, 10, GPIO_PULL_NONE);

    uart_config(USART1, clock_usart1_freq(), baudrate);
}

void uart2_init(uint32_t baudrate)
{
    /* GPIOA on AHB, USART2 on APB1 */
    CRM->ahben_bit.gpioaen = TRUE;
    CRM->apb1en_bit.usart2en = TRUE;

    CRM->apb1rst_bit.usart2rst = TRUE;
    CRM->apb1rst_bit.usart2rst = FALSE;

    /* PA2 TX: mux1 = usart2_tx, push-pull, stronger drive, no pull */
    board_gpio_mux(GPIOA, 2, GPIO_MUX_1);
    board_gpio_mode(GPIOA, 2, GPIO_MODE_MUX);
    board_gpio_omode(GPIOA, 2, GPIO_OUTPUT_PUSH_PULL);
    board_gpio_pull(GPIOA, 2, GPIO_PULL_NONE);
    board_gpio_drive(GPIOA, 2, GPIO_DRIVE_STRENGTH_STRONGER);

    /* PA3 RX: mux1 = usart2_rx, floating input */
    board_gpio_mux(GPIOA, 3, GPIO_MUX_1);
    board_gpio_mode(GPIOA, 3, GPIO_MODE_MUX);
    board_gpio_pull(GPIOA, 3, GPIO_PULL_NONE);

    uart_config(USART2, clock_usart2_freq(), baudrate);
}

static void uart_send_char(usart_type *usart, char ch)
{
    while (usart->sts_bit.tdbe == RESET)
    {
    }
    usart->dt = (uint32_t)(uint8_t)ch;
}

static int uart_receive_char(usart_type *usart)
{
    if (usart->sts_bit.rdbf != RESET)
    {
        return (int)(usart->dt & 0xFFU);
    }
    return -1;
}

void uart1_send_char(char ch) { uart_send_char(USART1, ch); }
void uart2_send_char(char ch) { uart_send_char(USART2, ch); }

void uart1_send_string(const char *str)
{
    while (*str)
    {
        uart1_send_char(*str++);
    }
}

void uart2_send_string(const char *str)
{
    while (*str)
    {
        uart2_send_char(*str++);
    }
}

int uart1_receive_char(void) { return uart_receive_char(USART1); }
int uart2_receive_char(void) { return uart_receive_char(USART2); }
