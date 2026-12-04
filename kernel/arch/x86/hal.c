/*
 * MyOS x86 Hardware Abstraction Layer (HAL) Implementation
 * Ref: Intel 64 and IA-32 SDM Vol. 2 (IN/OUT/CLI/HLT instructions),
 *      Vol. 3A Section 2.5 (Control Registers CR0/CR4 for x87 FPU and SSE).
 */

#include "arch/hal.h"
#include "mm.h"
#include "panic.h"
#include "serial.h"
#include "vga.h"
#include <stdbool.h>
#include <stdint.h>

#define HAL_EFLAGS_IF       0x00000200U
#define HAL_CR0_EM          (1U << 2U)  /* Emulation: x87 FPU raises #NM (vector 7) */
#define HAL_CR0_TS          (1U << 3U)  /* Task Switched: FPU/MMX raises #NM (vector 7) */
#define HAL_CR4_OSFXSR      (1U << 9U)  /* Clear so SSE/SSE2 raises #UD (vector 6) */
#define HAL_CR4_OSXMMEXCPT  (1U << 10U) /* Clear unmasked SIMD FP exception support */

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

void hal_disable_fpu_simd(uint32_t *saved_cr0_out, uint32_t *saved_cr4_out)
{
    /*
     * Intel SDM Vol. 3A Section 2.5 & Table 2-2:
     *   - CR0.EM=1 and CR0.TS=1: x87/MMX instructions raise #NM (vector 7).
     *   - CR4.OSFXSR=0 and CR4.OSXMMEXCPT=0 (with CR0.EM=1): SSE instructions
     *     raise #UD (vector 6).
     */
    uint32_t cr0 = 0U;
    uint32_t cr4 = 0U;

    __asm__ volatile("movl %%cr0, %0" : "=r"(cr0));
    if (saved_cr0_out != (void *)0) {
        *saved_cr0_out = cr0;
    }
    cr0 |= (HAL_CR0_EM | HAL_CR0_TS);
    __asm__ volatile("movl %0, %%cr0" : : "r"(cr0) : "memory");

    __asm__ volatile("movl %%cr4, %0" : "=r"(cr4));
    if (saved_cr4_out != (void *)0) {
        *saved_cr4_out = cr4;
    }
    cr4 &= ~(HAL_CR4_OSFXSR | HAL_CR4_OSXMMEXCPT);
    __asm__ volatile("movl %0, %%cr4" : : "r"(cr4) : "memory");
}

void hal_restore_fpu_simd(uint32_t saved_cr0, uint32_t saved_cr4)
{
    __asm__ volatile("movl %0, %%cr0" : : "r"(saved_cr0) : "memory");
    __asm__ volatile("movl %0, %%cr4" : : "r"(saved_cr4) : "memory");
}

uint32_t hal_read_cr0(void)
{
    uint32_t cr0 = 0U;
    __asm__ volatile("movl %%cr0, %0" : "=r"(cr0));
    return cr0;
}

uint32_t hal_read_cr3(void)
{
    uint32_t cr3 = 0U;
    __asm__ volatile("movl %%cr3, %0" : "=r"(cr3));
    return cr3;
}

void hal_write_cr3(uint32_t pd_phys)
{
    /*
     * Intel 64 and IA-32 SDM Vol. 3A, Section 2.5 & Section 4.10.4.1:
     * Loading CR3 sets the page-directory base and invalidates non-global
     * TLB entries. Requires IF=0 and a 4 KiB-aligned, non-zero physical PD.
     */
    if ((pd_phys == 0U) || ((pd_phys & PAGE_OFFSET_MASK) != 0U)) {
        PANIC("hal_write_cr3: invalid page directory 0x%08x",
              (unsigned int)pd_phys);
    }
    if (hal_irqs_enabled()) {
        PANIC("hal_write_cr3: called with interrupts enabled");
    }
    __asm__ volatile("movl %0, %%cr3" : : "r"(pd_phys) : "memory");
}

uint32_t hal_read_cr4(void)
{
    uint32_t cr4 = 0U;
    __asm__ volatile("movl %%cr4, %0" : "=r"(cr4));
    return cr4;
}

bool hal_irqs_enabled(void)
{
    uint32_t flags = 0U;
    __asm__ volatile("pushfl\n\tpopl %0" : "=r"(flags));
    return (flags & HAL_EFLAGS_IF) != 0U;
}

void hal_invlpg(uint32_t va)
{
    /*
     * Intel 64 and IA-32 SDM Vol. 2A (INVLPG) & Vol. 3A Section 4.10.4.1:
     * Invalidates any TLB entries for the page containing linear address `va`.
     */
    __asm__ volatile("invlpg (%0)" : : "r"(va) : "memory");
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
