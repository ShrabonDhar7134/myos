/*
 * MyOS x86 Common Interrupt / Exception / Syscall Dispatcher
 *
 * Routes IDT vectors from isr_common_stub:
 *   - 0..31:  CPU exceptions -> exception_handler()
 *   - 32..47: Hardware IRQs  -> registered handler or count+EOI
 *   - 0x80:   System calls   -> syscall_dispatch()
 */

#include "arch/x86/irq.h"
#include "arch/x86/trapframe.h"
#include "core/sched.h"
#include "exception.h"
#include "panic.h"
#include "pic.h"
#include "syscall.h"
#include <myos/syscall.h>
#include <stddef.h>
#include <stdint.h>

static irq_handler_t s_irq_handlers[IRQ_COUNT];
static volatile uint32_t s_unregistered_irqs;
static volatile uint32_t s_spurious_irqs;

void irq_register(uint8_t irq, irq_handler_t handler)
{
    if (irq < IRQ_COUNT) {
        s_irq_handlers[irq] = handler;
    }
}

uint32_t irq_unregistered_count(void)
{
    return s_unregistered_irqs;
}

static void dispatch_hardware_irq(struct trapframe *tf, uint8_t irq)
{
    if (pic_handle_spurious(irq)) {
        s_spurious_irqs++;
        return;
    }

    if (s_irq_handlers[irq] != NULL) {
        s_irq_handlers[irq](tf);
    } else {
        s_unregistered_irqs++;
    }

    /* Send EOI after the handler completes (e.g., after PIT increments g_ticks) */
    pic_send_eoi(irq);
}

void isr_dispatch(struct trapframe *tf)
{
    if (tf == NULL) {
        PANIC("NULL trapframe in isr_dispatch");
    }

    if (tf->vector < EXCEPTION_COUNT) {
        exception_handler(tf);
    } else if ((tf->vector >= IRQ_BASE_VECTOR) &&
               (tf->vector < (IRQ_BASE_VECTOR + IRQ_COUNT))) {
        dispatch_hardware_irq(tf, (uint8_t)(tf->vector - IRQ_BASE_VECTOR));
    } else if (tf->vector == SYSCALL_VECTOR) {
        syscall_dispatch(tf);
    } else {
        PANIC("Unhandled interrupt vector 0x%02x", tf->vector);
    }

    /* Hardware IRQ EOI has already been sent; preempt only on Ring-3 return. */
    sched_maybe_preempt(tf);
}
