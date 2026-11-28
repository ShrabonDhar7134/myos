/*
 * MyOS Freestanding String and Memory Primitives
 */

#ifndef MYOS_KSTRING_H
#define MYOS_KSTRING_H

#include <stddef.h>
#include <stdint.h>

struct kmem_cregion {
    const void *ptr;
    size_t len;
};

struct kmem_fill {
    uint8_t byte;
    size_t len;
};

struct kmem_pair {
    const void *a;
    const void *b;
    size_t len;
};

void *kmemcpy(void *dst, struct kmem_cregion src);
void *kmemset(void *dst, struct kmem_fill fill);
void *kmemmove(void *dst, struct kmem_cregion src);
int kmemcmp(struct kmem_pair pair);
size_t kstrlen(const char *s);
size_t kstrnlen(const char *s, size_t maxlen);

#endif /* MYOS_KSTRING_H */
