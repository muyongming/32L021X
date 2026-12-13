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

/* Set to 1 once PA9/PA10 USART1 is fully configured; RT-Thread console output
 * waits for this before transmitting (avoids blocking on an unclocked UART). */
volatile unsigned int uart1_initialized = 0U;

/* ---- USART1 interrupt-driven RX ring buffer (debug CLI input) ---- */
static volatile uint8_t  u1_ring[UART1_RX_BUF_SIZE];
static volatile uint16_t u1_head;
static volatile uint16_t u1_tail;
static volatile uint16_t u1_overflow;

/* ---- USART2 interrupt-driven RX ring buffer ---- */
static volatile uint8_t  u2_ring[UART2_RX_BUF_SIZE];
static volatile uint16_t u2_head;   /* write index (ISR) */
static volatile uint16_t u2_tail;   /* read index  (main loop) */
static volatile uint16_t u2_overflow;  /* bytes dropped when ring is full */
static volatile uint16_t u2_hw_ovr;    /* USART receiver overrun (ROERR)     */
static volatile uint8_t  u2_rx_mirror = 1U;  /* echo RX bytes to debug UART */
static uint8_t u2_mirror_phase;               /* 0=idle, 1=saw AA, 2=in frame */

/* Mirror one received byte to the debug UART.  Start a new line at each
 * AA 55 frame header so bytes group into readable frames. */
static void debug_hex_byte(uint8_t byte)
{
    static const char hex[] = "0123456789ABCDEF";

    if (byte == 0xAAU)
    {
        uart1_send_string("\r\n[EA038 RX]:");
        u2_mirror_phase = 1U;
    }
    else if ((u2_mirror_phase == 1U) && (byte == 0x55U))
    {
        u2_mirror_phase = 2U;  /* header complete */
    }
    else if (u2_mirror_phase == 0U)
    {
        return;  /* ignore leading noise before a frame header */
    }

    uart1_send_char(' ');
    uart1_send_char(hex[(byte >> 4) & 0x0FU]);
    uart1_send_char(hex[byte & 0x0FU]);
}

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

    /* Enable RXNE interrupt on USART1 for the debug command line. */
    u1_head = 0U;
    u1_tail = 0U;
    u1_overflow = 0U;
    USART1->ctrl1_bit.rdbfien = TRUE;
    NVIC_SetPriority(USART1_IRQn, 2U);
    NVIC_EnableIRQ(USART1_IRQn);

    uart1_initialized = 1U;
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

    /* Enable RXNE (RDBF) interrupt on USART2 with NVIC priority 1. */
    u2_head = 0U;
    u2_tail = 0U;
    u2_overflow = 0U;
    u2_hw_ovr = 0U;
    USART2->ctrl1_bit.rdbfien = TRUE;
    NVIC_SetPriority(USART2_IRQn, 1U);
    NVIC_EnableIRQ(USART2_IRQn);
}

static void uart_send_char(usart_type *usart, char ch)
{
    while (usart->sts_bit.tdbe == RESET)
    {
    }
    usart->dt = (uint32_t)(uint8_t)ch;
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

/* Read from the interrupt-filled USART1 ring buffer (debug CLI input). */
int uart1_receive_char(void)
{
    if (u1_head != u1_tail)
    {
        uint8_t byte = u1_ring[u1_tail];
        u1_tail = (uint16_t)((u1_tail + 1U) % UART1_RX_BUF_SIZE);
        return (int)byte;
    }
    return -1;
}

uint16_t uart1_rx_available(void)
{
    return (uint16_t)((u1_head + UART1_RX_BUF_SIZE - u1_tail) % UART1_RX_BUF_SIZE);
}

uint16_t uart1_rx_overflow(void)
{
    return u1_overflow;
}

/* Read from the interrupt-filled ring buffer instead of the UART register. */
int uart2_receive_char(void)
{
    if (u2_head != u2_tail)
    {
        uint8_t byte = u2_ring[u2_tail];
        u2_tail = (uint16_t)((u2_tail + 1U) % UART2_RX_BUF_SIZE);
        return (int)byte;
    }
    return -1;
}

uint16_t uart2_rx_available(void)
{
    return (uint16_t)((u2_head + UART2_RX_BUF_SIZE - u2_tail) % UART2_RX_BUF_SIZE);
}

uint16_t uart2_rx_overflow(void)
{
    return u2_overflow;
}

uint16_t uart2_rx_hw_overrun(void)
{
    return u2_hw_ovr;
}

void uart2_rx_mirror_enable(uint8_t on)
{
    u2_rx_mirror = on ? 1U : 0U;
}

void uart2_mirror_byte(uint8_t byte)
{
    if (u2_rx_mirror)
    {
        debug_hex_byte(byte);
    }
}

/* USART2 RX ISR: read the byte (clears RDBF), buffer it, and mirror it to the
 * debug console as HEX as soon as it arrives. */
void USART2_IRQHandler(void)
{
    /* ROERR means a byte was lost in hardware (it arrived while RDBF was
     * still set).  Reading DT clears ROERR together with RDBF, so sample the
     * flag first and count it -- that is the only true "UART dropped a byte"
     * evidence; u2_overflow only covers the software ring. */
    uint32_t sts = USART2->sts;

    if ((sts & (USART_ROERR_FLAG | USART_RDBF_FLAG)) != 0U)
    {
        uint8_t byte = (uint8_t)USART2->dt;  /* read clears RDBF + ROERR */
        uint16_t next = (uint16_t)((u2_head + 1U) % UART2_RX_BUF_SIZE);

        if ((sts & USART_ROERR_FLAG) != 0U)
        {
            u2_hw_ovr++;
        }

        /* No printing here: the HEX mirror used to run in this ISR and blocked
         * USART1 for up to ~1.1 ms per byte (13-char frame prefix), which is
         * 10+ byte times at 115200 -> guaranteed RX overrun on a busy link.
         * proto_poll() mirrors from the main loop instead. */
        if (next != u2_tail)
        {
            u2_ring[u2_head] = byte;
            u2_head = next;
        }
        else
        {
            u2_overflow++;
        }
    }
}

/* USART1 RX ISR: buffer command-line bytes from the PC (PA10). */
void USART1_IRQHandler(void)
{
    if (USART1->sts_bit.rdbf != RESET)
    {
        uint8_t byte = (uint8_t)USART1->dt;  /* read clears RDBF */
        uint16_t next = (uint16_t)((u1_head + 1U) % UART1_RX_BUF_SIZE);

        if (next != u1_tail)
        {
            u1_ring[u1_head] = byte;
            u1_head = next;
        }
        else
        {
            u1_overflow++;
        }
    }
}
