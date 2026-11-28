/*
 * MyOS Freestanding Compiler Support Wrappers
 *
 * GCC in freestanding mode may still emit implicit calls to memcpy, memset,
 * memmove, and memcmp (e.g., for struct assignment or zero-initialization).
 * Compiled with -fno-tree-loop-distribute-patterns so GCC cannot optimize
 * the underlying k* loops or wrappers back into recursive calls to themselves.
 */

#include "kcompiler.h"
#include "kstring.h"
#include <stddef.h>
#include <stdint.h>

/* NOLINT: freestanding runtime symbols cannot include hosted <string.h>. */
void *memcpy(void *dst, const void *src, size_t n) /* NOLINT(misc-include-cleaner) */
{
    return kmemcpy(dst, (struct kmem_cregion){.ptr = src, .len = n}); /* NOLINT(misc-include-cleaner) */
}

void *memset(void *dst, int val, size_t n) /* NOLINT(misc-include-cleaner) */
{
    return kmemset(dst, (struct kmem_fill){.byte = (uint8_t)(unsigned int)val, .len = n}); /* NOLINT(misc-include-cleaner) */
}

void *memmove(void *dst, const void *src, size_t n) /* NOLINT(misc-include-cleaner) */
{
    return kmemmove(dst, (struct kmem_cregion){.ptr = src, .len = n}); /* NOLINT(misc-include-cleaner) */
}

int memcmp(const void *a, const void *b, size_t n) /* NOLINT(misc-include-cleaner) */
{
    return kmemcmp((struct kmem_pair){.a = a, .b = b, .len = n}); /* NOLINT(misc-include-cleaner) */
}
