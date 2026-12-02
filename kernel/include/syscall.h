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

#endif /* MYOS_KERNEL_SYSCALL_H */
