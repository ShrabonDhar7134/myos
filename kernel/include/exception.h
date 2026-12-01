/*
 * MyOS CPU Exception Handler Interface
 */

#ifndef MYOS_EXCEPTION_H
#define MYOS_EXCEPTION_H

#include "arch/x86/trapframe.h"

void exception_handler(const struct trapframe *tf);

#endif /* MYOS_EXCEPTION_H */
