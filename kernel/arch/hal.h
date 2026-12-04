/*
 * MyOS Hardware Abstraction Layer (HAL)
 * Isolates architecture-specific I/O and console primitives per ADR-005.
 */

#ifndef MYOS_ARCH_HAL_H
#define MYOS_ARCH_HAL_H

#include <stdbool.h>
#include <stdint.h>

#define KTEST_EXIT_PASS 0x10U
#define KTEST_EXIT_FAIL 0x11U

void hal_outb(uint16_t port, uint8_t val);
uint8_t hal_inb(uint16_t port);
__attribute__((noreturn)) void hal_halt(void);

void hal_irq_enable(void);
void hal_irq_disable(void);
uint32_t hal_irq_save(void);
void hal_irq_restore(uint32_t flags);
void hal_wait_for_interrupt(void);
void hal_disable_fpu_simd(uint32_t *saved_cr0_out, uint32_t *saved_cr4_out);
void hal_restore_fpu_simd(uint32_t saved_cr0, uint32_t saved_cr4);
uint32_t hal_read_cr0(void);
uint32_t hal_read_cr3(void);
/*
 * Load CR3 with a 4 KiB-aligned, non-zero physical page-directory address.
 * Preconditions: EFLAGS.IF == 0; if paging is already enabled (CR0.PG == 1),
 * the target page directory must map the active kernel execution context.
 */
void hal_write_cr3(uint32_t pd_phys);
uint32_t hal_read_cr4(void);
bool hal_irqs_enabled(void);
void hal_invlpg(uint32_t va);

void hal_serial_init(void);
void hal_serial_putc(char c);

void hal_vga_init(void);
void hal_vga_clear(void);
void hal_vga_set_color(uint8_t fg, uint8_t bg);
void hal_vga_putc(char c);
void hal_vga_puts(const char *s);

void console_set_quiet(bool quiet);

#ifdef TEST_BUILD
void ktest_exit(uint8_t code);
#endif

#endif /* MYOS_ARCH_HAL_H */
