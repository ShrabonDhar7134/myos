/*
 * MyOS 8254 Programmable Interval Timer (PIT) Driver
 *
 * Ref: Intel 8254 Programmable Interval Timer Datasheet:
 *   - Input clock frequency: 1,193,182 Hz (14.31818 MHz / 12)
 *   - Channel 0 (port 0x40), Mode 3 (square wave generator), 16-bit binary
 *   - Divisor math for ~100 Hz:
 *       1193182 / 100 = 11931.82 -> rounded to 11932
 *       Actual rate = 1193182 / 11932 = 99.99849 Hz (~100 Hz)
 */

#include "pit.h"
#include "arch/hal.h"
#include "arch/x86/irq.h"
#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "core/sched.h"
#include "kprintf.h"
#include "pic.h"
#include "user.h"
#include <myos/procstate.h>
#include <myos/usermode.h>
#include <stdint.h>

#define PIT_CH0_DATA        0x40U
#define PIT_MODE_CMD        0x43U
#define PIT_CMD_CH0_MODE3   0x36U   /* Channel 0 | lobyte/hibyte | mode 3 | binary */
#define PIT_DIVISOR_100HZ   11932U  /* 1193182 / 11932 = 99.998 Hz */

volatile uint32_t g_ticks = 0U;

static void pit_irq_handler(const struct trapframe *tf)
{
    const uint32_t next = g_ticks + 1U;
    g_ticks = next;

    proc_account_tick();
    proc_wake_expired();

    const struct pcb *const cur = proc_current();
    /*
     * Preemptively terminate runaway ring-3 programs (CPU-time watchdog,
     * ADR-019): charge and enforce only while RUNNING at ring 3 so BLOCKED
     * processes sleeping past USER_MAX_TICKS are not killed.
     * Send EOI BEFORE proc_exit_current() because proc_exit_current() never
     * returns to dispatch_hardware_irq() (leaving IRQ0 masked/in-service
     * would freeze ticks).
     */
    if (((tf->cs & 3U) == 3U) &&
        (cur->pid != 0U) &&
        (cur->state == (uint32_t)PROC_RUNNING) &&
        (cur->cpu_ticks > USER_MAX_TICKS)) {
        pic_send_eoi((uint8_t)PIT_IRQ);
        kprintf("USER KILLED: CPU time limit exceeded\n");
        proc_exit_current(USER_STATUS_WATCHDOG);
    }

    sched_account_quantum_tick(tf);
    /* EOI is sent by dispatch_hardware_irq(); deferred preemption runs at isr_dispatch() exit. */
}

void pit_init(void)
{
    g_ticks = 0U;
    irq_register((uint8_t)PIT_IRQ, pit_irq_handler);

    hal_outb((uint16_t)PIT_MODE_CMD, (uint8_t)PIT_CMD_CH0_MODE3);
    hal_outb((uint16_t)PIT_CH0_DATA, (uint8_t)(PIT_DIVISOR_100HZ & 0xFFU));
    hal_outb((uint16_t)PIT_CH0_DATA, (uint8_t)((PIT_DIVISOR_100HZ >> 8U) & 0xFFU));
}

uint32_t pit_ticks(void)
{
    return g_ticks;
}
