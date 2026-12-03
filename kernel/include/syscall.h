/*
 * MyOS Kernel System Call Layer Interface
 */

#ifndef MYOS_KERNEL_SYSCALL_H
#define MYOS_KERNEL_SYSCALL_H

#include "arch/x86/trapframe.h"
#include <stdbool.h>
#include <stdint.h>

struct syscall_ctx {
    bool from_user;
    struct trapframe *tf;
};

void syscall_dispatch(struct trapframe *tf);
int32_t syscall_lookup_test(uint32_t num, const char **name_out, uint8_t *nargs_out);
#ifdef TEST_BUILD
void syscall_test_set_uspace_base(uintptr_t base);
void syscall_test_fail_next_sync_copyout(bool fail);
int32_t syscall_dispatch_ctx_test(uint32_t num, const struct syscall_ctx *ctx,
                                  const uint32_t raw_args[6]);
#endif

#endif /* MYOS_KERNEL_SYSCALL_H */
