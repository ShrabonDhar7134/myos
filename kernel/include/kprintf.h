/*
 * MyOS Kernel Formatted Output Interface
 */

#ifndef MYOS_KPRINTF_H
#define MYOS_KPRINTF_H

#include <stdarg.h>
#include <stddef.h>

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
void kprintf(const char *fmt, ...);

#endif /* MYOS_KPRINTF_H */
