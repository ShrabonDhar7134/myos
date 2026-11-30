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

/* Freestanding runtime symbols cannot include hosted <string.h>. */
void *memcpy(void *dst, const void *src, size_t n) /* NOLINT(misc-include-cleaner) -- freestanding memcpy cannot include <string.h> */
{
    return kmemcpy(dst, (struct kmem_cregion){.ptr = src, .len = n}); /* NOLINT(misc-include-cleaner) -- clang-tidy attributes freestanding params to <string.h> */
}

void *memset(void *dst, int val, size_t n) /* NOLINT(misc-include-cleaner) -- freestanding memset cannot include <string.h> */
{
    return kmemset(dst, (struct kmem_fill){.byte = (uint8_t)(unsigned int)val, .len = n}); /* NOLINT(misc-include-cleaner) -- clang-tidy attributes freestanding params to <string.h> */
}

void *memmove(void *dst, const void *src, size_t n) /* NOLINT(misc-include-cleaner) -- freestanding memmove cannot include <string.h> */
{
    return kmemmove(dst, (struct kmem_cregion){.ptr = src, .len = n}); /* NOLINT(misc-include-cleaner) -- clang-tidy attributes freestanding params to <string.h> */
}

int memcmp(const void *a, const void *b, size_t n) /* NOLINT(misc-include-cleaner) -- freestanding memcmp cannot include <string.h> */
{
    return kmemcmp((struct kmem_pair){.a = a, .b = b, .len = n}); /* NOLINT(misc-include-cleaner) -- clang-tidy attributes freestanding params to <string.h> */
}
