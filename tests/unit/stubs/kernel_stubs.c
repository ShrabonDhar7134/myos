/*
 * Host Unit Test Stubs for kpanic, kprintf, HAL, PIT, and entry stack symbols.
 */

#include "kernel_stubs.h"
#include "arch/hal.h"
#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/sched.h"
#include "ipc/ipc.h"
#include "mm.h"
#include "mm/paging.h"
#include "resource/banker.h"
#include "sync/sync.h"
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
uint32_t g_test_cr0 = 0x00000011U;
uint32_t g_test_cr3 = 0U;
uint32_t g_test_cr4 = 0U;
bool g_test_irqs_enabled = false;
int g_test_paging_asm_ret = 0;
uint32_t g_test_paging_asm_calls = 0U;
bool g_test_paging_asm_skip_hw_update = false;
uint32_t g_test_paging_post_cr0_mask_clear = 0U;
uint32_t g_test_paging_post_cr3_xor = 0U;
uint32_t g_test_paging_post_cr4_or = 0U;
uint32_t g_test_invlpg_calls = 0U;
uint32_t g_test_last_invlpg_va = 0U;

#ifdef TEST_BUILD
uint8_t wp_probe_page[PAGE_SIZE] __attribute__((aligned(PAGE_SIZE)));
#endif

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
    g_test_cr0 = 0x00000011U;
    g_test_cr3 = 0U;
    g_test_cr4 = 0U;
    g_test_irqs_enabled = false;
    g_test_paging_asm_ret = 0;
    g_test_paging_asm_calls = 0U;
    g_test_paging_asm_skip_hw_update = false;
    g_test_paging_post_cr0_mask_clear = 0U;
    g_test_paging_post_cr3_xor = 0U;
    g_test_paging_post_cr4_or = 0U;
    g_test_invlpg_calls = 0U;
    g_test_last_invlpg_va = 0U;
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

#define TEST_EFLAGS_IF (1U << 9)

uint32_t hal_irq_save(void)
{
    const uint32_t flags = g_test_irqs_enabled ? TEST_EFLAGS_IF : 0U;
    g_test_irqs_enabled = false;
    return flags;
}

void hal_irq_restore(uint32_t flags)
{
    g_test_irqs_enabled = ((flags & TEST_EFLAGS_IF) != 0U);
}

void hal_irq_enable(void)
{
    g_test_irqs_enabled = true;
}

void hal_irq_disable(void)
{
    g_test_irqs_enabled = false;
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

uint32_t hal_read_cr0(void)
{
    return g_test_cr0;
}

uint32_t hal_read_cr3(void)
{
    return g_test_cr3;
}

void hal_write_cr3(uint32_t pd_phys)
{
    if ((pd_phys == 0U) || !paddr_is_aligned(pd_phys)) {
        PANIC("hal_write_cr3: invalid page directory 0x%08x",
              (unsigned int)pd_phys);
    }
    if (g_test_irqs_enabled) {
        PANIC("hal_write_cr3: called with interrupts enabled");
    }
    g_test_cr3 = pd_phys;
}

uint32_t hal_read_cr4(void)
{
    return g_test_cr4;
}

bool hal_irqs_enabled(void)
{
    return g_test_irqs_enabled;
}

void hal_invlpg(uint32_t va)
{
    g_test_invlpg_calls++;
    g_test_last_invlpg_va = va;
}

#ifndef TEST_PAGING_LINKED
paddr_t paging_kernel_pd_phys(void)
{
    return 0U;
}

int paging_default_ops(struct paging_ops *ops_out)
{
    if (ops_out == NULL) {
        return -EINVAL;
    }
    *ops_out = (struct paging_ops){0};
    return -EPERM;
}
#endif

#ifndef TEST_ASPACE_LINKED
int aspace_create(struct proc_aspace *as,
                  uint8_t owner_slot,
                  paddr_t kernel_pd_pa,
                  const struct paging_ops *ops)
{
    (void)as;
    (void)owner_slot;
    (void)kernel_pd_pa;
    (void)ops;
    return -EPERM;
}

int aspace_load_image(struct proc_aspace *as,
                      const struct user_image *img,
                      const struct paging_ops *ops)
{
    (void)as;
    (void)img;
    (void)ops;
    return -EPERM;
}

int aspace_destroy(struct proc_aspace *as,
                   paddr_t kernel_pd_pa,
                   const struct paging_ops *ops)
{
    (void)as;
    (void)kernel_pd_pa;
    (void)ops;
    return -EPERM;
}
#endif

int paging_enable_asm(paddr_t pd_phys)
{
    g_test_paging_asm_calls++;
    if (g_test_paging_asm_ret != 0) {
        return g_test_paging_asm_ret;
    }
    if ((pd_phys == 0U) || !paddr_is_aligned(pd_phys) ||
        (pd_phys < PAGING_KERNEL_PHYS_BASE) || (pd_phys >= PAGING_UACCESS_PHYS_START) ||
        g_test_irqs_enabled || ((g_test_cr0 & CR0_PG) != 0U)) {
        return -1;
    }
    if (!g_test_paging_asm_skip_hw_update) {
        g_test_cr4 = (g_test_cr4 & ~(CR4_PSE | CR4_PAE)) | g_test_paging_post_cr4_or;
        g_test_cr3 = pd_phys ^ g_test_paging_post_cr3_xor;
        g_test_cr0 = ((g_test_cr0 | CR0_PG | CR0_WP) & ~g_test_paging_post_cr0_mask_clear);
    }
    return 0;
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

#ifndef TEST_IPC_LINKED
void ipc_on_proc_exit(uint32_t slot, uint32_t pid)
{
    (void)slot;
    (void)pid;
}

int32_t ipc_send(uint32_t port, const struct uspace *space, uintptr_t user_data,
                 size_t len, uint32_t op_flags)
{
    (void)port;
    (void)space;
    (void)user_data;
    (void)len;
    (void)op_flags;
    return -ENOSYS;
}

int32_t ipc_recv(uint32_t port, const struct uspace *space, uintptr_t user_msg_dst,
                 size_t dst_size, uint32_t op_flags)
{
    (void)port;
    (void)space;
    (void)user_msg_dst;
    (void)dst_size;
    (void)op_flags;
    return -ENOSYS;
}
#endif

#ifndef TEST_SYNC_LINKED
void sync_on_proc_exit(uint32_t slot, uint32_t pid)
{
    (void)slot;
    (void)pid;
}

int32_t sync_mutex_create(mutex_t *handle_out)
{
    if (handle_out != NULL) {
        *handle_out = SYNC_INVALID_HANDLE;
    }
    return -ENOSYS;
}

void sync_mutex_rollback(mutex_t handle)
{
    (void)handle;
}

int32_t sync_mutex_destroy(mutex_t handle)
{
    (void)handle;
    return -ENOSYS;
}

int32_t sync_mutex_lock(mutex_t handle)
{
    (void)handle;
    return -ENOSYS;
}

int32_t sync_mutex_trylock(mutex_t handle)
{
    (void)handle;
    return -ENOSYS;
}

int32_t sync_mutex_unlock(mutex_t handle)
{
    (void)handle;
    return -ENOSYS;
}

int32_t sync_sem_create(uint32_t initial_count, sem_t *handle_out)
{
    (void)initial_count;
    if (handle_out != NULL) {
        *handle_out = SYNC_INVALID_HANDLE;
    }
    return -ENOSYS;
}

void sync_sem_rollback(sem_t handle)
{
    (void)handle;
}

int32_t sync_sem_destroy(sem_t handle)
{
    (void)handle;
    return -ENOSYS;
}

int32_t sync_sem_wait(sem_t handle)
{
    (void)handle;
    return -ENOSYS;
}

int32_t sync_sem_trywait(sem_t handle)
{
    (void)handle;
    return -ENOSYS;
}

int32_t sync_sem_post(sem_t handle)
{
    (void)handle;
    return -ENOSYS;
}

#ifdef TEST_BUILD
int32_t sync_test_op(uint32_t op, const struct uspace *space, uint32_t arg1, uint32_t arg2)
{
    (void)op;
    (void)space;
    (void)arg1;
    (void)arg2;
    return -ENOSYS;
}

void sync_test_set_counter_kernel(uint32_t val)
{
    (void)val;
}
#endif
#endif

#ifndef TEST_BANKER_LINKED
void banker_on_proc_exec(uint32_t slot, uint32_t pid)
{
    (void)slot;
    (void)pid;
}

void banker_on_proc_exit(uint32_t slot, uint32_t pid)
{
    (void)slot;
    (void)pid;
}

int32_t banker_register(const uint32_t max_vec[BANKER_NUM_RESOURCES])
{
    (void)max_vec;
    return -ENOSYS;
}

int32_t banker_request(const uint32_t req_vec[BANKER_NUM_RESOURCES], uint32_t flags)
{
    (void)req_vec;
    (void)flags;
    return -ENOSYS;
}

int32_t banker_release(const uint32_t rel_vec[BANKER_NUM_RESOURCES])
{
    (void)rel_vec;
    return -ENOSYS;
}

int32_t banker_query(struct banker_query *out)
{
    (void)out;
    return -ENOSYS;
}

#ifdef TEST_BUILD
int32_t banker_test_op(uint32_t op, const struct uspace *space,
                       uint32_t arg1, uint32_t arg2)
{
    (void)op;
    (void)space;
    (void)arg1;
    (void)arg2;
    return -ENOSYS;
}
#endif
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
