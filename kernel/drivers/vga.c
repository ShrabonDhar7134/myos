/*
 * MyOS VGA Text Mode Driver (80x25 color text at physical 0xB8000)
 *
 * Ref: IBM VGA Technical Reference, CRT Controller (ports 0x3D4/0x3D5,
 *      registers 0x0E cursor high, 0x0F cursor low); text buffer cells
 *      are 16-bit little-endian words [attribute:8 | ASCII:8].
 */

#include "vga.h"
#include "arch/hal.h"
#include <stddef.h>
#include <stdint.h>

#define VGA_TEXT_PHYS        0x000B8000U
#define VGA_COLS             80U
#define VGA_ROWS             25U
#define VGA_TAB_STOP         8U
#define VGA_CRTC_INDEX       0x3D4U
#define VGA_CRTC_DATA        0x3D5U
#define VGA_CRTC_CURSOR_HIGH 0x0EU
#define VGA_CRTC_CURSOR_LOW  0x0FU

static volatile uint16_t *const s_vga_buf =
    (volatile uint16_t *)(uintptr_t)VGA_TEXT_PHYS;
static uint8_t s_vga_row = 0U;
static uint8_t s_vga_col = 0U;
static uint8_t s_vga_attr = (uint8_t)((VGA_COLOR_BLACK << 4U) | VGA_COLOR_LIGHT_GRAY);

struct vga_pos {
    uint8_t row;
    uint8_t col;
};

static uint16_t vga_make_cell(char c)
{
    return (uint16_t)(((uint16_t)s_vga_attr << 8U) | (uint8_t)c);
}

static void vga_write_cell(struct vga_pos pos, char c)
{
    if ((pos.row < VGA_ROWS) && (pos.col < VGA_COLS)) {
        const size_t idx = ((size_t)pos.row * VGA_COLS) + (size_t)pos.col;
        s_vga_buf[idx] = vga_make_cell(c);
    }
}

static void vga_update_cursor(void)
{
    const uint16_t pos = (uint16_t)(((uint16_t)s_vga_row * VGA_COLS) + s_vga_col);
    hal_outb((uint16_t)VGA_CRTC_INDEX, (uint8_t)VGA_CRTC_CURSOR_HIGH);
    hal_outb((uint16_t)VGA_CRTC_DATA, (uint8_t)(pos >> 8U));
    hal_outb((uint16_t)VGA_CRTC_INDEX, (uint8_t)VGA_CRTC_CURSOR_LOW);
    hal_outb((uint16_t)VGA_CRTC_DATA, (uint8_t)(pos & 0xFFU));
}

static void vga_scroll(void)
{
    for (uint8_t r = 1U; r < VGA_ROWS; r++) {
        for (uint8_t c = 0U; c < VGA_COLS; c++) {
            const size_t dst = ((size_t)(r - 1U) * VGA_COLS) + (size_t)c;
            const size_t src = ((size_t)r * VGA_COLS) + (size_t)c;
            s_vga_buf[dst] = s_vga_buf[src];
        }
    }
    for (uint8_t c = 0U; c < VGA_COLS; c++) {
        const struct vga_pos pos = {(uint8_t)(VGA_ROWS - 1U), c};
        vga_write_cell(pos, ' ');
    }
    s_vga_row = (uint8_t)(VGA_ROWS - 1U);
}

void vga_set_color(uint8_t fg, uint8_t bg)
{
    s_vga_attr = (uint8_t)(((bg & 0x0FU) << 4U) | (fg & 0x0FU));
}

void vga_clear(void)
{
    for (uint8_t r = 0U; r < VGA_ROWS; r++) {
        for (uint8_t c = 0U; c < VGA_COLS; c++) {
            const struct vga_pos pos = {r, c};
            vga_write_cell(pos, ' ');
        }
    }
    s_vga_row = 0U;
    s_vga_col = 0U;
    vga_update_cursor();
}

void vga_init(void)
{
    vga_set_color((uint8_t)VGA_COLOR_LIGHT_GRAY, (uint8_t)VGA_COLOR_BLACK);
    vga_clear();
}

void vga_putc(char c)
{
    if (c == '\n') {
        s_vga_col = 0U;
        s_vga_row++;
    } else if (c == '\r') {
        s_vga_col = 0U;
    } else if (c == '\b') {
        if (s_vga_col > 0U) {
            s_vga_col--;
            const struct vga_pos pos = {s_vga_row, s_vga_col};
            vga_write_cell(pos, ' ');
        }
    } else if (c == '\t') {
        uint8_t next = (uint8_t)((s_vga_col + VGA_TAB_STOP) & ~(VGA_TAB_STOP - 1U));
        if (next >= VGA_COLS) {
            s_vga_col = 0U;
            s_vga_row++;
        } else {
            while (s_vga_col < next) {
                const struct vga_pos pos = {s_vga_row, s_vga_col};
                vga_write_cell(pos, ' ');
                s_vga_col++;
            }
        }
    } else {
        const struct vga_pos pos = {s_vga_row, s_vga_col};
        vga_write_cell(pos, c);
        s_vga_col++;
        if (s_vga_col >= VGA_COLS) {
            s_vga_col = 0U;
            s_vga_row++;
        }
    }

    if (s_vga_row >= VGA_ROWS) {
        vga_scroll();
    }
    vga_update_cursor();
}

void vga_puts(const char *s)
{
    if (s == NULL) {
        return;
    }
    for (size_t i = 0U; s[i] != '\0'; i++) {
        vga_putc(s[i]);
    }
}
