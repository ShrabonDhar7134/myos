/*
 * MyOS VGA Text Mode Driver Interface (80x25 at 0xB8000)
 */

#ifndef MYOS_VGA_H
#define MYOS_VGA_H

#include <stdint.h>

#define VGA_COLOR_BLACK      0U
#define VGA_COLOR_RED        4U
#define VGA_COLOR_LIGHT_GRAY 7U
#define VGA_COLOR_WHITE      15U

void vga_init(void);
void vga_clear(void);
void vga_set_color(uint8_t fg, uint8_t bg);
void vga_putc(char c);
void vga_puts(const char *s);

#endif /* MYOS_VGA_H */
