/*
 * Host unit tests for kernel/lib/string.c with ASan/UBSan.
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "kstring.h"

int main(void)
{
    char buf[32];

    /* kmemset & kmemcpy */
    assert(kmemset(buf, (struct kmem_fill){.byte = 0xAAU, .len = 10U}) == buf);
    for (size_t i = 0U; i < 10U; i++) {
        assert((unsigned char)buf[i] == 0xAAU);
    }

    const char src[] = "MyOS1234";
    assert(kmemcpy(buf, (struct kmem_cregion){.ptr = src, .len = sizeof(src)}) == buf);
    assert(strcmp(buf, "MyOS1234") == 0);

    /* kmemmove overlap: dst > src (copy backward) */
    char ov1[16] = "abcdefghij";
    assert(kmemmove(ov1 + 2, (struct kmem_cregion){.ptr = ov1, .len = 6U}) == ov1 + 2);
    assert(memcmp(ov1, "ababcdefij", 10U) == 0);

    /* kmemmove overlap: dst < src (copy forward) */
    char ov2[16] = "abcdefghij";
    assert(kmemmove(ov2, (struct kmem_cregion){.ptr = ov2 + 2, .len = 6U}) == ov2);
    assert(memcmp(ov2, "cdefghghij", 10U) == 0);

    /* kmemmove self */
    assert(kmemmove(ov2, (struct kmem_cregion){.ptr = ov2, .len = 6U}) == ov2);
    assert(memcmp(ov2, "cdefghghij", 10U) == 0);

    /* kmemcmp ordering */
    assert(kmemcmp((struct kmem_pair){.a = "abc", .b = "abc", .len = 3U}) == 0);
    assert(kmemcmp((struct kmem_pair){.a = "aba", .b = "abc", .len = 3U}) < 0);
    assert(kmemcmp((struct kmem_pair){.a = "abd", .b = "abc", .len = 3U}) > 0);
    assert(kmemcmp((struct kmem_pair){.a = "abd", .b = "abc", .len = 0U}) == 0);

    /* kstrlen & kstrnlen bound */
    assert(kstrlen(NULL) == 0U);
    assert(kstrlen("hello") == 5U);
    assert(kstrnlen(NULL, 10U) == 0U);
    assert(kstrnlen("hello", 3U) == 3U);
    assert(kstrnlen("hello", 10U) == 5U);

    const char unterminated[4] = {'a', 'b', 'c', 'd'};
    assert(kstrnlen(unterminated, sizeof(unterminated)) == 4U);

    printf("test_string: ALL PASS\n");
    return 0;
}
