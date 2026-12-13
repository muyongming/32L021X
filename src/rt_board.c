/**
 * @file    rt_board.c
 * @brief   RT-Thread Nano v4.1.1 board port for AT32L021C8T7 (Cortex-M0+).
 *
 * Provides the three things Nano needs from the board:
 *   1) OS tick  : SysTick @ RT_TICK_PER_SECOND -> rt_tick_increase().
 *   2) heap     : a static 3KB array (SMALL_MEM_AS_HEAP) - no ld heap needed.
 *   3) console  : disabled in rtconfig.h; printf already uses USART1 (syscalls.c).
 *
 * Clock note: rt_hw_board_init() runs BEFORE user main(), so the MCU is still
 * at its reset clock (HICK8 = 8MHz).  main.c selects CLOCK_PROFILE_HICK8, so
 * the SysTick divisor computed here stays valid.  If you change main.c to a
 * 48MHz profile, move clock_config() into rt_hw_board_init() before SysTick.
 */
#include <rtthread.h>
#include <rthw.h>
#include "at32l021.h"
#include "uart.h"

/* 3KB static heap: the "main" thread stack (1KB) and its TCB are allocated
 * from here by rt_application_init().  AT32L021C8T7 has 9KB SRAM; .bss ends
 * around 0x2000186c, leaving ~3KB for the MSP/interrupt stack. */
#define RT_HEAP_SIZE  (3U * 1024U)
static rt_uint8_t rt_heap[RT_HEAP_SIZE];

/* Nano's port layer expects the BSP to implement this callback; the kernel
 * itself never calls it.  SysTick_Handler() below is the only caller. */
void rt_os_tick_callback(void)
{
    rt_interrupt_enter();
    rt_tick_increase();
    rt_interrupt_leave();
}

/* SysTick interrupt -> RT-Thread tick.  startup_at32l021.s declares
 * SysTick_Handler weak, so this C definition overrides the default handler. */
void SysTick_Handler(void)
{
    rt_os_tick_callback();
}

/* rt_kprintf() output -> USART1 (PA9), the same debug UART as printf().
 * rt_show_version() runs during startup BEFORE main() calls uart1_init().
 * uart1_send_char() busy-waits on TX-ready, which would hang if called before
 * the UART clock is enabled, so drop characters until uart1_init() is done. */
void rt_hw_console_output(const char *str)
{
    if (uart1_initialized == 0U)
    {
        return;
    }
    while (*str != '\0')
    {
        uart1_send_char(*str++);
    }
}

void rt_hw_board_init(void)
{
    /* SysTick: core clock / RT_TICK_PER_SECOND.  At reset SystemCoreClock is
     * 8MHz (HICK8) from system_at32l021.c -> 8000 ticks per second. */
    SysTick_Config(SystemCoreClock / RT_TICK_PER_SECOND);

    /* Static memory heap for rt_malloc / message objects. */
#ifdef RT_USING_HEAP
    rt_system_heap_init((void *)rt_heap, (void *)(rt_heap + RT_HEAP_SIZE));
#endif

#ifdef RT_USING_COMPONENTS_INIT
    rt_components_board_init();
#endif
}
