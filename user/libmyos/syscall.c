/*
 * MyOS Userland System Call Wrappers & Minimal Formatting Helpers (libmyos)
 *
 * i386 int $0x80 ABI: EAX=num, EBX=arg1, ECX=arg2, EDX=arg3, return in EAX.
 */

#include "myos.h"
#include <myos/syscall.h>
#include <myos/types.h>
#include <stddef.h>
#include <stdint.h>

int32_t syscall0(uint32_t num)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num) : "memory");
    return ret;
}

int32_t syscall1(uint32_t num, uint32_t a1)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a1) : "memory");
    return ret;
}

int32_t syscall2(uint32_t num, uint32_t a1, uint32_t a2)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a1), "c"(a2) : "memory");
    return ret;
}

int32_t syscall3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(num), "b"(a1), "c"(a2), "d"(a3)
                     : "memory");
    return ret;
}

ssize_t sys_write(int fd, const void *buf, size_t len)
{
    return (ssize_t)syscall3(SYS_WRITE,
                             (uint32_t)fd,
                             (uint32_t)(uintptr_t)buf,
                             (uint32_t)len);
}

pid_t sys_getpid(void)
{
    return (pid_t)syscall0(SYS_GETPID);
}

uint32_t sys_ticks(void)
{
    return (uint32_t)syscall0(SYS_TICKS);
}

__attribute__((noreturn)) void sys_exit(int status)
{
    (void)syscall1(SYS_EXIT, (uint32_t)status);
    for (;;) {
    }
}

size_t user_strlen(const char *s)
{
    size_t n = 0U;
    if (s == NULL) {
        return 0U;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

size_t user_itoa_dec(int32_t val, char *buf, size_t buf_size)
{
    char rev[16];
    size_t rev_len = 0U;
    size_t out_len = 0U;
    uint32_t mag = 0U;

    if ((buf == NULL) || (buf_size == 0U)) {
        return 0U;
    }

    if (val < 0) {
        if (out_len + 1U >= buf_size) {
            buf[0] = '\0';
            return 0U;
        }
        buf[out_len++] = '-';
        mag = (uint32_t)(-(val + 1)) + 1U;
    } else {
        mag = (uint32_t)val;
    }

    if (mag == 0U) {
        rev[rev_len++] = '0';
    } else {
        while ((mag > 0U) && (rev_len < sizeof(rev))) {
            rev[rev_len++] = (char)('0' + (mag % 10U));
            mag /= 10U;
        }
    }

    while ((rev_len > 0U) && ((out_len + 1U) < buf_size)) {
        buf[out_len++] = rev[--rev_len];
    }
    buf[out_len] = '\0';
    return out_len;
}

void user_puts(const char *s)
{
    if (s != NULL) {
        (void)sys_write(1, s, user_strlen(s));
    }
}
