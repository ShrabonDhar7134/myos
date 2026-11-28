/*
 * MyOS COM1 Serial Driver Interface (16550 UART at 0x3F8)
 */

#ifndef MYOS_SERIAL_H
#define MYOS_SERIAL_H

void serial_init(void);
void serial_putc(char c);

#endif /* MYOS_SERIAL_H */
