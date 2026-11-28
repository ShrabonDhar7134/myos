/*
 * MyOS Freestanding String and Memory Primitives
 */

#ifndef MYOS_KSTRING_H
#define MYOS_KSTRING_H

#include <stddef.h>

void *kmemcpy(void *dst, const void *src, size_t n);
void *kmemset(void *dst, int val, size_t n);
void *kmemmove(void *dst, const void *src, size_t n);
int kmemcmp(const void *a, const void *b, size_t n);
size_t kstrlen(const char *s);
size_t kstrnlen(const char *s, size_t maxlen);

#endif /* MYOS_KSTRING_H */
