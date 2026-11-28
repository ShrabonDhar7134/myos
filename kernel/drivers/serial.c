/*
 * MyOS COM1 Serial Console Driver (16550 UART at I/O base 0x3F8)
 *
 * Ref: National Semiconductor PC16550D UART Datasheet:
 *   - LCR bit 7 (DLAB): selects DLL (offset 0) and DLH (offset 1)
 *   - Divisor = 1843200 / (16 * 115200) = 1
 *   - LCR = 0x03: 8 data bits, no parity, 1 stop bit (8N1), DLAB=0
 *   - FCR = 0x07: enable FIFO, clear RX/TX FIFOs, 1-byte/default trigger
 *   - LSR (offset 5) bit 5 (THRE): Transmitter Holding Register Empty
 */

#include "serial.h"
#include "arch/hal.h"
#include <stdint.h>

#define COM1_BASE            0x3F8U
#define COM1_REG_THR         (COM1_BASE + 0U)
#define COM1_REG_IER         (COM1_BASE + 1U)
#define COM1_REG_FCR         (COM1_BASE + 2U)
#define COM1_REG_LCR         (COM1_BASE + 3U)
#define COM1_REG_LSR         (COM1_BASE + 5U)

#define COM1_DIV_115200_LO   0x01U
#define COM1_DIV_115200_HI   0x00U
#define COM1_LCR_DLAB        0x80U
#define COM1_LCR_8N1         0x03U
#define COM1_IER_DISABLE     0x00U
#define COM1_FCR_ENABLE_CLR  0x07U
#define COM1_LSR_THRE        0x20U
#define COM1_TX_TIMEOUT      65535U

void serial_init(void)
{
    hal_outb((uint16_t)COM1_REG_IER, (uint8_t)COM1_IER_DISABLE);
    hal_outb((uint16_t)COM1_REG_LCR, (uint8_t)COM1_LCR_DLAB);
    hal_outb((uint16_t)COM1_REG_THR, (uint8_t)COM1_DIV_115200_LO);
    hal_outb((uint16_t)COM1_REG_IER, (uint8_t)COM1_DIV_115200_HI);
    hal_outb((uint16_t)COM1_REG_LCR, (uint8_t)COM1_LCR_8N1);
    hal_outb((uint16_t)COM1_REG_FCR, (uint8_t)COM1_FCR_ENABLE_CLR);
}

static void serial_putc_raw(char c)
{
    for (uint32_t tries = 0U; tries < COM1_TX_TIMEOUT; tries++) {
        if ((hal_inb((uint16_t)COM1_REG_LSR) & (uint8_t)COM1_LSR_THRE) != 0U) {
            break;
        }
    }
    hal_outb((uint16_t)COM1_REG_THR, (uint8_t)c);
}

void serial_putc(char c)
{
    if (c == '\n') {
        serial_putc_raw('\r');
    }
    serial_putc_raw(c);
}
