/*
 * MyOS Kernel Self-Test System Call Wrappers (int $0x80)
 *
 * Used ONLY by kernel self-tests in Experiment 5a to exercise the real int 0x80
 * trap path from ring 0. Experiment 5b moves these wrappers to user/libmyos/.
 */

#ifndef MYOS_ARCH_X86_SYSCALL_CALL_H
#define MYOS_ARCH_X86_SYSCALL_CALL_H

#include <stdint.h>

static inline int32_t syscall0(uint32_t num)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num) : "memory");
    return ret;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- i386 syscall ABI positional registers (eax, ebx)
static inline int32_t syscall1(uint32_t num, uint32_t a1)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a1) : "memory");
    return ret;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- i386 syscall ABI positional registers (eax, ebx, ecx)
static inline int32_t syscall2(uint32_t num, uint32_t a1, uint32_t a2)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a1), "c"(a2) : "memory");
    return ret;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- i386 syscall ABI positional registers (eax, ebx, ecx, edx)
static inline int32_t syscall3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(num), "b"(a1), "c"(a2), "d"(a3)
                     : "memory");
    return ret;
}

#endif /* MYOS_ARCH_X86_SYSCALL_CALL_H */
