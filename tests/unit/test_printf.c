/*
 * Host unit tests for kernel/lib/printf.c (kvsnprintf) with ASan/UBSan.
 */

#include <assert.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "arch/hal.h"
#include "kprintf.h"

/* Hardware output stubs so kernel/lib/printf.c links on host without #ifdefs */
static char s_kprintf_capture[512];
static size_t s_kprintf_len = 0U;

void hal_vga_putc(char c)
{
    (void)c;
}

void hal_serial_putc(char c)
{
    if (s_kprintf_len < sizeof(s_kprintf_capture) - 1U) {
        s_kprintf_capture[s_kprintf_len++] = c;
        s_kprintf_capture[s_kprintf_len] = '\0';
    }
}

static int call_kvsnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const int n = kvsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

int main(void)
{
    char buf[128];

    /* 1. Basic integers including INT_MIN, INT_MAX, UINT_MAX, 0 */
    assert(call_kvsnprintf(buf, sizeof(buf), "%d", INT_MIN) == 11);
    assert(strcmp(buf, "-2147483648") == 0);

    assert(call_kvsnprintf(buf, sizeof(buf), "%d", INT_MAX) == 10);
    assert(strcmp(buf, "2147483647") == 0);

    assert(call_kvsnprintf(buf, sizeof(buf), "%u", UINT_MAX) == 10);
    assert(strcmp(buf, "4294967295") == 0);

    assert(call_kvsnprintf(buf, sizeof(buf), "%d %u %x %X", 0, 0U, 0U, 0U) == 7);
    assert(strcmp(buf, "0 0 0 0") == 0);

    /* 2. Hex, pointer, char, %, NULL string, unknown specifier */
    assert(call_kvsnprintf(buf, sizeof(buf), "%x %X %p", 0xdeadbeefU, 0xCAFEU, (void *)0x1234) > 0);
    assert(strcmp(buf, "deadbeef CAFE 0x1234") == 0);

    assert(call_kvsnprintf(buf, sizeof(buf), "%p", (void *)0) == 3);
    assert(strcmp(buf, "0x0") == 0);

    assert(call_kvsnprintf(buf, sizeof(buf), "%s %c %% %z", (const char *)0, 'A') == 13);
    assert(strcmp(buf, "(null) A % %z") == 0);

    /* 3. Width, zero-padding, and left-justification */
    assert(call_kvsnprintf(buf, sizeof(buf), "%08x", 0x11U) == 8);
    assert(strcmp(buf, "00000011") == 0);

    assert(call_kvsnprintf(buf, sizeof(buf), "%05d", -42) == 5);
    assert(strcmp(buf, "-0042") == 0);

    assert(call_kvsnprintf(buf, sizeof(buf), "%5d|%-5d|%-6s|%6s", 7, 7, "hi", "hi") == 25);
    assert(strcmp(buf, "    7|7    |hi    |    hi") == 0);

    /* 4. Size 0, size 1, and truncation with NUL termination & full return length */
    assert(call_kvsnprintf(NULL, 0U, "hello %d", 123) == 9);

    buf[0] = 'Z';
    buf[1] = 'Q';
    assert(call_kvsnprintf(buf, 1U, "abcdef") == 6);
    assert(buf[0] == '\0');
    assert(buf[1] == 'Q');

    memset(buf, 'X', sizeof(buf));
    assert(call_kvsnprintf(buf, 6U, "hello world") == 11);
    assert(strcmp(buf, "hello") == 0);
    assert(buf[5] == '\0');
    assert(buf[6] == 'X');

    /* 5. kprintf formatting path */
    s_kprintf_len = 0U;
    kprintf("k=%d %s", 42, "ok");
    assert(strcmp(s_kprintf_capture, "k=42 ok") == 0);

    printf("test_printf: ALL PASS\n");
    return 0;
}
