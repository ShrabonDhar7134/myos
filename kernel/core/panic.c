/*
 * MyOS Kernel Panic Handler
 *
 * Interrupts are disabled (IF=0) and only a single CPU is active in Exp 4b,
 * so no spinlock/mutex is required around console output during kpanic.
 */

#include "panic.h"
#include "arch/hal.h"
#include "kprintf.h"
#include "vga.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#define PANIC_MSG_BUF_SIZE 256U

static void panic_puts(const char *s)
{
    if (s == NULL) {
        return;
    }
    for (size_t i = 0U; s[i] != '\0'; i++) {
        hal_vga_putc(s[i]);
        hal_serial_putc(s[i]);
    }
}

__attribute__((noreturn)) void kpanic(const char *file, int line,
                                      const char *fmt, ...)
{
    char msg[PANIC_MSG_BUF_SIZE];
    va_list ap;

    console_set_quiet(false);
    hal_vga_set_color((uint8_t)VGA_COLOR_WHITE, (uint8_t)VGA_COLOR_RED);
    panic_puts("*** KERNEL PANIC ***\n");

    va_start(ap, fmt);
    (void)kvsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    panic_puts(msg);
    panic_puts("\n");
    kprintf("Location: %s:%d\n", (file != NULL) ? file : "<unknown>", line);
    panic_puts("System halted.\n");

#ifdef TEST_BUILD
    ktest_exit((uint8_t)KTEST_EXIT_FAIL);
#endif
    hal_halt();
}
