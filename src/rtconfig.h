/* RT-Thread Nano v4.1.1 configuration for AT32L021C8T7 (Cortex-M0+, 8KB SRAM).
 *
 * Tuned for this bare-metal EA038 project:
 *   - RT_USING_USER_MAIN : the existing main() becomes the RTOS main thread,
 *     so all current initialization / CLI / protocol code is kept unchanged.
 *   - Small static heap (3KB) using SMALL_MEM_AS_HEAP; the remaining SRAM is
 *     left for the main/idle thread stacks and the existing globals.
 *   - No FinSH, no device framework, no console: printf already goes to
 *     USART1 (PA9/PA10) via syscalls.c, so no duplicate output path is needed.
 */
#ifndef __RTTHREAD_CFG_H__
#define __RTTHREAD_CFG_H__

/* ---- Basic configuration ---- */
#define RT_THREAD_PRIORITY_MAX  8
#define RT_TICK_PER_SECOND      1000U
#define RT_ALIGN_SIZE           4
#define RT_NAME_MAX             8

#define RT_USING_COMPONENTS_INIT
#define RT_USING_USER_MAIN
/* 512 bytes was too small for newlib-nano printf() inside the CLI/verify
 * paths: stack overflow corrupted .bss (I2C stats, newlib impure data) and
 * caused a hard fault while printing.  1 KB leaves comfortable headroom. */
#define RT_MAIN_THREAD_STACK_SIZE   1024

/* ---- Kernel IPC: keep it minimal but useful ---- */
#define RT_USING_SEMAPHORE
#define RT_USING_MUTEX
#define RT_USING_EVENT
#define RT_USING_MAILBOX

/* ---- Dynamic heap: small memory allocator over a static 2KB array ---- */
#define RT_USING_HEAP
#define RT_USING_SMALL_MEM
#define RT_USING_SMALL_MEM_AS_HEAP

/* ---- Soft timers off (saves a thread + stack in 8KB SRAM) ---- */
#define RT_USING_TIMER_SOFT 0

/* ---- Debug / hooks off ---- */
/* #define RT_DEBUG */
#define RT_DEBUG_INIT 0
/* #define RT_USING_OVERFLOW_CHECK */
/* #define RT_USING_HOOK */
/* #define RT_USING_IDLE_HOOK */

/* ---- Console ----
 * kservice.c's rt_show_version() calls rt_kprintf() unconditionally, so
 * RT_USING_CONSOLE must be on.  rt_hw_console_output() in rt_board.c routes
 * it to USART1, the same debug UART used by printf(). */
#define RT_USING_CONSOLE
#define RT_CONSOLEBUF_SIZE  128

/* No device framework / FinSH: printf via syscalls.c is enough, FinSH would
 * duplicate the existing debug CLI and cost extra Flash/RAM. */
/* #define RT_USING_DEVICE */
/* #include "finsh_config.h" */

#endif /* __RTTHREAD_CFG_H__ */
