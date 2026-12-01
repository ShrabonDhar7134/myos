/*
 * MyOS x86 Hardware Abstraction Layer (HAL) Implementation
 * Ref: Intel 64 and IA-32 SDM Vol. 2 (IN/OUT/CLI/HLT instructions)
 */

#include "arch/hal.h"
#include "serial.h"
#include "vga.h"
#include <stdbool.h>
#include <stdint.h>

#define HAL_EFLAGS_IF 0x00000200U

static bool s_console_quiet = false;

void console_set_quiet(bool quiet)
{
    s_console_quiet = quiet;
}

void hal_outb(uint16_t port, uint8_t val)
{
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}

uint8_t hal_inb(uint16_t port)
{
    uint8_t val = 0U;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

__attribute__((noreturn)) void hal_halt(void)
{
    for (;;) {
        __asm__ volatile("cli; hlt");
    }
}

void hal_irq_enable(void)
{
    __asm__ volatile("sti" : : : "memory");
}

void hal_irq_disable(void)
{
    __asm__ volatile("cli" : : : "memory");
}

uint32_t hal_irq_save(void)
{
    uint32_t flags = 0U;
    __asm__ volatile("pushfl\n\tpopl %0\n\tcli" : "=r"(flags) : : "memory");
    return flags;
}

void hal_irq_restore(uint32_t flags)
{
    /* Restore only the IF bit state from saved EFLAGS. */
    if ((flags & HAL_EFLAGS_IF) != 0U) {
        hal_irq_enable();
    } else {
        hal_irq_disable();
    }
}

void hal_wait_for_interrupt(void)
{
    /* sti enables interrupts after the following instruction (hlt), making the
     * enable+sleep transition atomic so an IRQ cannot race before hlt. */
    __asm__ volatile("sti; hlt" : : : "memory");
}

void hal_serial_init(void)
{
    serial_init();
}

void hal_serial_putc(char c)
{
    if (!s_console_quiet) {
        serial_putc(c);
    }
}

void hal_vga_init(void)
{
    vga_init();
}

void hal_vga_clear(void)
{
    vga_clear();
}

void hal_vga_set_color(uint8_t fg, uint8_t bg)
{
    vga_set_color(fg, bg);
}

void hal_vga_putc(char c)
{
    if (!s_console_quiet) {
        vga_putc(c);
    }
}

void hal_vga_puts(const char *s)
{
    vga_puts(s);
}

#ifdef TEST_BUILD
#ifndef DEBUG_EXIT_PORT
#define DEBUG_EXIT_PORT 0xF4U
#endif

void ktest_exit(uint8_t code)
{
    hal_outb((uint16_t)DEBUG_EXIT_PORT, code);
}
#endif
