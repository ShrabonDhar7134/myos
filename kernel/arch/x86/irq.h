/*
 * MyOS x86 Interrupt & IRQ Dispatcher Interface
 */

#ifndef MYOS_ARCH_X86_IRQ_H
#define MYOS_ARCH_X86_IRQ_H

#include "arch/x86/trapframe.h"
#include <stdint.h>

#define IRQ_BASE_VECTOR     32U
#define IRQ_COUNT           16U
#define EXCEPTION_COUNT     32U

typedef void (*irq_handler_t)(const struct trapframe *tf);

void irq_register(uint8_t irq, irq_handler_t handler);
uint32_t irq_unregistered_count(void);
void isr_dispatch(struct trapframe *tf);

#endif /* MYOS_ARCH_X86_IRQ_H */
