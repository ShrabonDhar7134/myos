/*
 * MyOS Kernel System Call Layer Interface
 */

#ifndef MYOS_KERNEL_SYSCALL_H
#define MYOS_KERNEL_SYSCALL_H

#include "arch/x86/trapframe.h"
#include <stdint.h>

void syscall_dispatch(struct trapframe *tf);
int32_t syscall_lookup_test(uint32_t num, const char **name_out, uint8_t *nargs_out);

#endif /* MYOS_KERNEL_SYSCALL_H */
