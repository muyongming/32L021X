/**
 * @file    main.c
 * @brief   AT32L021 bare-metal EA038 amplifier UART protocol demo.
 *
 * Wiring (AT32L021C8T7 / LQFP48):
 *   LED        : PA4 (PA1 is used by I2C2_SDA)
 *   USART1_TX  : PA9  -> DEBUG RX, 115200 8-N-1 (printf console)
 *   USART1_RX  : PA10 -> DEBUG TX
 *   USART2_TX  : PA2  -> HOST RX, 115200 8-N-1 (EA038 binary frames)
 *   USART2_RX  : PA3  -> HOST TX
 *   I2C2_SCL   : PA0 -> FS2105SE SCL
 *   I2C2_SDA   : PA1 -> FS2105SE SDA
 *   FS2105SE_PD: PA5 -> FS2105SE SDZ/PDN (1=run, 0=shutdown)
 *
 * Debug text and binary EA038 frames are on separate UARTs, so printf cannot
 * corrupt the protocol stream.  Set EA038_DEBUG to 0 to silence the console.
 */
#include <stdio.h>
#include "at32l021.h"
#include "board.h"
#include "clock.h"
#include "uart.h"
#include "i2c.h"
#include "protocol.h"
#include "fs2105se.h"
#include "fs2105se_preset.h"
#include "debug_cli.h"

/* HICK8, HICK48, PLL_HICK48, HEXT8, PLL_HEXT80
 * I2C2 is clocked from PCLK1 only (no independent I2C clock on this part),
 * so PCLK1 must be >= 10 MHz to reach 1 MHz SCL.  PLL_HICK48 gives
 * SCLK = HCLK = APB1 = 48 MHz and therefore the full 100 kHz..1 MHz range;
 * HICK8 would cap the bus at 800 kHz. */
#define CLOCK_PROFILE_SELECT  CLOCK_PROFILE_PLL_HICK48
#define EA038_DEBUG           1
#define DEMO_I2C_EEPROM       0

#define LED_PORT        GPIOA
#define LED_PIN         4U
#define EEPROM_ADDR7    0x50U
#define DUMP_LEN        4U

#if DEMO_I2C_EEPROM
static void dump_bytes(const char *tag, const uint8_t *buf, uint16_t len)
{
    uint16_t i;
    printf("%s:", tag);
    for (i = 0; i < len; i++)
    {
        printf(" %02X", buf[i]);
    }
    printf("\r\n");
}
#endif

int main(void)
{
    static const uint8_t payload[DUMP_LEN] = {0xDE, 0xAD, 0xBE, 0xEF};
    uint8_t tx[DUMP_LEN + 1];
    uint8_t rx[DUMP_LEN];
    uint16_t i;
#if DEMO_I2C_EEPROM
    int ret;
#endif

    /* Apply the selected clock profile before configuring baud rate / I2C timing */
    clock_config(CLOCK_PROFILE_SELECT);

    /* LED output */
    board_gpio_mode(LED_PORT, LED_PIN, GPIO_MODE_OUTPUT);
    board_gpio_omode(LED_PORT, LED_PIN, GPIO_OUTPUT_PUSH_PULL);
    board_gpio_drive(LED_PORT, LED_PIN, GPIO_DRIVE_STRENGTH_STRONGER);
    board_gpio_clear(LED_PORT, LED_PIN);

    uart1_init(UART1_BAUDRATE);  /* PA9/PA10: debug console for printf */

    /* Build stamp is the very first line on the debug console.  __DATE__ and
     * __TIME__ are expanded by the compiler, so this always identifies the
     * exact firmware image running on the board - even if a later init step
     * (I2C / amp preset) stalls before the normal banner is printed. */
    printf("\r\nbuild: %s %s\r\n", __DATE__, __TIME__);

    uart2_init(UART2_BAUDRATE);  /* PA2/PA3 : EA038 protocol link       */

    i2c2_init();

    board_delay_ms(500U);  /* wait for the FS2105SE to power up after reset */

    fs2105se_init();   /* PA5 PDN + FS2105SE register setup, installs amp ops */

    proto_init();

    cli_init();        /* debug command line on USART1 */

#if EA038_DEBUG
    printf("clk SCLK=%u HCLK=%u APB1=%u APB2=%u\r\n",
           (unsigned int)system_sclk_clock, (unsigned int)system_core_clock,
           (unsigned int)system_apb1_clock, (unsigned int)system_apb2_clock);
    printf("uart1 PA9/PA10=%u uart2 PA2/PA3=%u\r\n",
           UART1_BAUDRATE, UART2_BAUDRATE);
    printf("i2c2 PA0/PA1=%lukHz addr=%02X devid=%04X pdn=PA5 state=%d\r\n",
           (unsigned long)(i2c2_get_speed() / 1000U),
           (unsigned int)FS2105SE_ADDR7,
           (unsigned int)fs2105se_devid, (int)amp_get_state());
#endif

#if DEMO_I2C_EEPROM
    tx[0] = 0x00; /* EEPROM word address */
    for (i = 0; i < DUMP_LEN; i++)
    {
        tx[i + 1] = payload[i];
    }
#else
    (void)payload;
    (void)tx;
    (void)rx;
    (void)i;
#endif

    while (1)
    {
        /* Debug CLI on USART1 + EA038 parser on USART2. */
        cli_poll();
        proto_poll();
        amp_poll();   /* deferred unmute: finish once the host is idle */

        board_gpio_toggle(LED_PORT, LED_PIN);
        board_delay_ms(20U);

#if DEMO_I2C_EEPROM
        ret = i2c2_write(EEPROM_ADDR7, tx, DUMP_LEN + 1, 200000U);
        if (ret == I2C_OK)
        {
            board_delay_ms(10U);
            dump_bytes("TX", &tx[1], DUMP_LEN);
            ret = i2c2_read(EEPROM_ADDR7, rx, DUMP_LEN, 200000U);
            if (ret == I2C_OK)
            {
                dump_bytes("RX", rx, DUMP_LEN);
            }
            else
            {
                printf("I2C read failed: %d\r\n", ret);
            }
        }
#endif
    }
}
