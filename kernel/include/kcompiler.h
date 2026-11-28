/*
 * MyOS Freestanding Compiler Runtime Symbol Declarations
 *
 * Declares the C runtime memory primitives emitted implicitly by GCC in
 * freestanding builds (implemented in kernel/lib/compiler_support.c).
 */

#ifndef MYOS_KCOMPILER_H
#define MYOS_KCOMPILER_H

#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int val, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);

#endif /* MYOS_KCOMPILER_H */
