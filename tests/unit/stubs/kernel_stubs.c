/*
 * Host Unit Test Stubs for kpanic, kprintf, HAL, PIT, and entry stack symbols.
 */

#include "kernel_stubs.h"
#include "arch/hal.h"
#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/sched.h"
#include "kprintf.h"
#include "panic.h"
#include "pit.h"
#include "user.h"
#include <myos/errno.h>
#include <myos/procstate.h>

#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

jmp_buf g_test_panic_jmp;
bool g_test_panic_armed = false;
bool g_test_panic_hit = false;
char g_test_panic_msg[256];
char g_test_kprintf_buf[2048];
static size_t s_kprintf_pos = 0U;
uint32_t g_test_ticks = 0U;

uint8_t kernel_stack_bottom[16384] __attribute__((aligned(16)));
uint8_t kernel_stack_top[1];

#ifndef TEST_PIT_LINKED
volatile uint32_t g_ticks = 0U;
#endif

void test_stubs_reset(void)
{
    g_test_panic_armed = false;
    g_test_panic_hit = false;
    g_test_panic_msg[0] = '\0';
    g_test_ticks = 0U;
    g_ticks = 0U;
    test_stubs_clear_kprintf();
}

void test_stubs_clear_kprintf(void)
{
    s_kprintf_pos = 0U;
    g_test_kprintf_buf[0] = '\0';
}

__attribute__((noreturn)) void kpanic(const char *file, int line,
                                      const char *fmt, ...)
{
    va_list ap;

    (void)file;
    (void)line;
    va_start(ap, fmt);
    (void)vsnprintf(g_test_panic_msg, sizeof(g_test_panic_msg), fmt, ap);
    va_end(ap);

    g_test_panic_hit = true;
    if (g_test_panic_armed) {
        longjmp(g_test_panic_jmp, 1);
    }
    fprintf(stderr, "Unexpected PANIC in unit test: %s\n", g_test_panic_msg);
    abort();
}

void kprintf(const char *fmt, ...)
{
    va_list ap;

    if (s_kprintf_pos >= sizeof(g_test_kprintf_buf) - 1U) {
        return;
    }
    va_start(ap, fmt);
    const int n = vsnprintf(g_test_kprintf_buf + s_kprintf_pos,
                            sizeof(g_test_kprintf_buf) - s_kprintf_pos,
                            fmt, ap);
    va_end(ap);
    if (n > 0) {
        const size_t avail = (sizeof(g_test_kprintf_buf) - 1U) - s_kprintf_pos;
        const size_t add = ((size_t)n < avail) ? (size_t)n : avail;
        s_kprintf_pos += add;
        g_test_kprintf_buf[s_kprintf_pos] = '\0';
    }
}

void hal_vga_putc(char c)
{
    (void)c;
}

void hal_serial_putc(char c)
{
    (void)c;
}

uint32_t hal_irq_save(void)
{
    return 0U;
}

void hal_irq_restore(uint32_t flags)
{
    (void)flags;
}

void hal_irq_enable(void)
{
}

void hal_irq_disable(void)
{
}

void hal_wait_for_interrupt(void)
{
}

void hal_disable_fpu_simd(uint32_t *saved_cr0_out, uint32_t *saved_cr4_out)
{
    if (saved_cr0_out != NULL) {
        *saved_cr0_out = 0U;
    }
    if (saved_cr4_out != NULL) {
        *saved_cr4_out = 0U;
    }
}

void hal_restore_fpu_simd(uint32_t saved_cr0, uint32_t saved_cr4)
{
    (void)saved_cr0;
    (void)saved_cr4;
}

#ifndef TEST_PIT_LINKED
uint32_t pit_ticks(void)
{
    return g_test_ticks;
}
#endif

__attribute__((noreturn)) void hal_halt(void)
{
    abort();
}

#ifndef TEST_SCHED_LINKED
void sched(void)
{
    for (uint32_t i = 1U; i < MAX_PROCS; i++) {
        struct pcb *const p = proc_slot(i);
        if (p->state == (uint32_t)PROC_READY) {
            (void)proc_apply_event(p, PROC_EV_DISPATCH);
            return;
        }
    }
}
#endif

#ifndef TEST_FORK_LINKED
int32_t proc_fork_current(const struct trapframe *parent_tf)
{
    (void)parent_tf;
    return -ENOSYS;
}
#endif

#if !defined(TEST_EXEC_LINKED) && !defined(TEST_FORK_LINKED)
int32_t proc_exec_current(struct trapframe *tf, const char *name)
{
    (void)tf;
    (void)name;
    return -ENOSYS;
}
#endif

#if !defined(TEST_WAIT_LINKED) && !defined(TEST_EXEC_LINKED) && !defined(TEST_FORK_LINKED)
int32_t proc_wait_impl(int32_t pid, const struct uspace *space, uintptr_t user_status,
                       int *kstatus_out, int options)
{
    (void)pid;
    (void)space;
    (void)user_status;
    (void)kstatus_out;
    (void)options;
    return -ENOSYS;
}
#endif

#ifndef TEST_EXEC_IMAGES_LINKED
int32_t user_image_lookup(const char *name, const struct user_image **img_out)
{
    (void)name;
    if (img_out != NULL) {
        *img_out = NULL;
    }
    return -ENOENT;
}

const struct user_image *user_image_find(const char *name)
{
    (void)name;
    return NULL;
}
#endif
