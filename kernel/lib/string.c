/*
 * MyOS Freestanding String & Memory Functions
 *
 * Compiled with -fno-tree-loop-distribute-patterns because GCC's loop-distribution
 * pass at -O2 recognizes byte copy/fill loops and replaces them with calls to
 * memcpy/memset, which would cause infinite recursion with compiler_support.c.
 */

#include "kstring.h"
#include <stddef.h>
#include <stdint.h>

void *kmemcpy(void *dst, struct kmem_cregion src)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src.ptr;

    if ((d == NULL) || (s == NULL)) {
        return dst;
    }
    for (size_t i = 0U; i < src.len; i++) {
        d[i] = s[i];
    }
    return dst;
}

void *kmemset(void *dst, struct kmem_fill fill)
{
    uint8_t *d = (uint8_t *)dst;

    if (d == NULL) {
        return dst;
    }
    for (size_t i = 0U; i < fill.len; i++) {
        d[i] = fill.byte;
    }
    return dst;
}

void *kmemmove(void *dst, struct kmem_cregion src)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src.ptr;

    if ((d == NULL) || (s == NULL) || (src.len == 0U)) {
        return dst;
    }
    /* Cast to uintptr_t so ordering arbitrary pointers avoids C11 UB. */
    if ((uintptr_t)d < (uintptr_t)s) {
        for (size_t i = 0U; i < src.len; i++) {
            d[i] = s[i];
        }
    } else if ((uintptr_t)d > (uintptr_t)s) {
        for (size_t i = src.len; i > 0U; i--) {
            d[i - 1U] = s[i - 1U];
        }
    } else {
        /* dst == src: nothing to copy. */
    }
    return dst;
}

int kmemcmp(struct kmem_pair pair)
{
    const uint8_t *pa = (const uint8_t *)pair.a;
    const uint8_t *pb = (const uint8_t *)pair.b;

    if (pair.len == 0U) {
        return 0;
    }
    if ((pa == NULL) || (pb == NULL)) {
        if (pa == pb) {
            return 0;
        }
        return (pa == NULL) ? -1 : 1;
    }
    for (size_t i = 0U; i < pair.len; i++) {
        if (pa[i] != pb[i]) {
            return (pa[i] < pb[i]) ? -1 : 1;
        }
    }
    return 0;
}

size_t kstrlen(const char *s)
{
    size_t len = 0U;

    if (s == NULL) {
        return 0U;
    }
    while (s[len] != '\0') {
        len++;
    }
    return len;
}

size_t kstrnlen(const char *s, size_t maxlen)
{
    size_t len = 0U;

    if (s == NULL) {
        return 0U;
    }
    while ((len < maxlen) && (s[len] != '\0')) {
        len++;
    }
    return len;
}
