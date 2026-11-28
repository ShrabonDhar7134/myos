/*
 * MyOS Freestanding Compiler Support Wrappers
 *
 * GCC in freestanding mode may still emit implicit calls to memcpy, memset,
 * memmove, and memcmp (e.g., for struct assignment or zero-initialization).
 * Compiled with -fno-tree-loop-distribute-patterns so GCC cannot optimize
 * the underlying k* loops or wrappers back into recursive calls to themselves.
 */

#include "kstring.h"
#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int val, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);

void *memcpy(void *dst, const void *src, size_t n)
{
    return kmemcpy(dst, src, n);
}

void *memset(void *dst, int val, size_t n)
{
    return kmemset(dst, val, n);
}

void *memmove(void *dst, const void *src, size_t n)
{
    return kmemmove(dst, src, n);
}

int memcmp(const void *a, const void *b, size_t n)
{
    return kmemcmp(a, b, n);
}
