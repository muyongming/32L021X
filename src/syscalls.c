/**
 * @file    syscalls.c
 * @brief   newlib glue: route stdout/stderr/stdin to USART1 debug UART (PA9/PA10).
 */
#include <stddef.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include "uart.h"

/* Provided by the linker script (see linker/AT32L021x*_FLASH.ld) */
extern char _end;
extern char _estack;

caddr_t _sbrk(int incr)
{
    static char *heap_end = 0;
    char *prev;
    char *limit;

    if (heap_end == 0)
    {
        heap_end = &_end;
    }
    prev = heap_end;
    limit = (char *)&_estack - 0x400; /* leave room for the stack */

    if (prev + incr > limit)
    {
        errno = ENOMEM;
        return (caddr_t)-1;
    }
    heap_end = prev + incr;
    return (caddr_t)prev;
}

int _write(int fd, const void *buffer, size_t count)
{
    const char *p = (const char *)buffer;
    size_t i;

    (void)fd;
    for (i = 0; i < count; i++)
    {
        uart1_send_char(*p++);
    }
    return (int)count;
}

int _read(int fd, void *buffer, size_t count)
{
    char *p = (char *)buffer;
    size_t i = 0;

    (void)fd;
    while (i < count)
    {
        int c = uart1_receive_char();
        if (c < 0)
        {
            break;
        }
        *p++ = (char)c;
        i++;
    }
    return (int)i;
}

int _close(int fd)
{
    (void)fd;
    return -1;
}

int _lseek(int fd, off_t offset, int whence)
{
    (void)fd;
    (void)offset;
    (void)whence;
    return -1;
}

int _fstat(int fd, struct stat *st)
{
    (void)fd;
    st->st_mode = S_IFCHR;
    return 0;
}

int _isatty(int fd)
{
    (void)fd;
    return 1;
}

void _exit(int status)
{
    (void)status;
    while (1)
    {
    }
}
