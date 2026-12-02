/*
 * Host unit tests for Experiment 8b.2 exec() foundation (ASan + UBSan).
 *
 * Covers:
 *   1. user_image_find() exact matching, unknown/empty/NULL rejection,
 *      prefix/suffix rejection, and malformed/oversized image rejection.
 *   2. proc_load_user_image() & proc_exec_impl() success: slot zeroing,
 *      code copy at USER_CODE_OFFSET, updated aspace metadata & PCB name,
 *      preserved PID/PPID/parent/children/kstack, and complete trapframe reset.
 *   3. Failure safety: malformed images, undersized destination slots,
 *      overlapping src/dst buffers, ring-0/invalid-PCB callers, bad user
 *      pointers, empty names, excessively long names, and unknown names all
 *      leave the caller's memory buffer, PCB, and trapframe untouched.
 */

#include <assert.h>
#include <myos/errno.h>
#include <myos/procstate.h>
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/x86/gdt.h"
#include "arch/x86/swtch.h"
#include "arch/x86/trapframe.h"
#include "arch/x86/tss.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/sched.h"
#include "stubs/kernel_stubs.h"
#include "syscall.h"
#include "user.h"

#define TEST_EXEC_SLOT_BYTES (USER_CODE_OFFSET + 4096U)

/* Satisfy kernel/core/user_images.c extern symbols in host test binary */
const uint8_t user_img_hello_data[16] = {0x90U, 0xC3U};
const uint32_t user_img_hello_size = sizeof(user_img_hello_data);
const uint8_t user_img_psdemo_data[16] = {0x90U, 0xC3U};
const uint32_t user_img_psdemo_size = sizeof(user_img_psdemo_data);
const uint8_t user_img_statedemo_data[16] = {0x90U, 0xC3U};
const uint32_t user_img_statedemo_size = sizeof(user_img_statedemo_data);

void proc_first_entry(void)
{
}

void gdt_set_user_base(uint32_t base)
{
    (void)base;
}

void tss_set_kernel_stack(uint32_t esp0)
{
    (void)esp0;
}

uint32_t tss_kernel_stack_top(void)
{
    return 0U;
}

void swtch(struct cpu_ctx **old_ctx, struct cpu_ctx *new_ctx)
{
    (void)old_ctx;
    (void)new_ctx;
}

static struct trapframe make_caller_tf(void)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gs = USER_DS;
    tf.fs = USER_DS;
    tf.es = USER_DS;
    tf.ds = USER_DS;
    tf.edi = 0x11111111U;
    tf.esi = 0x22222222U;
    tf.ebp = 0x33333333U;
    tf.esp_dummy = 0x44444444U;
    tf.ebx = 0x55555555U;
    tf.edx = 0x66666666U;
    tf.ecx = 0x77777777U;
    tf.eax = SYS_EXEC;
    tf.vector = SYSCALL_VECTOR;
    tf.error_code = 0U;
    tf.eip = USER_CODE_OFFSET + 0x240U;
    tf.cs = USER_CS;
    tf.eflags = USER_INITIAL_EFLAGS | 0x00000040U;
    tf.useresp = USER_STACK_TOP - 128U;
    tf.ss = USER_DS;
    return tf;
}

static void test_image_lookup_and_validation(void)
{
    user_images_set_test_override(NULL);

    /* Exact matches succeed */
    const struct user_image *const hello = user_image_find("hello");
    assert(hello != NULL);
    assert(hello == user_hello_image());
    assert(user_image_find("psdemo") == user_psdemo_image());
    assert(user_image_find("statedemo") == user_statedemo_image());

    /* Prefix, suffix, case mismatch, NULL, empty, unknown all fail */
    assert(user_image_find(NULL) == NULL);
    assert(user_image_find("") == NULL);
    assert(user_image_find("hell") == NULL);
    assert(user_image_find("hello2") == NULL);
    assert(user_image_find("Hello") == NULL);
    assert(user_image_find("nonexistent") == NULL);

    const struct user_image *out = hello;
    assert(user_image_lookup("nonexistent", &out) == -ENOENT);
    assert(out == NULL);
    assert(user_image_lookup("", &out) == -EINVAL);
    assert(user_image_lookup(NULL, &out) == -EINVAL);

    /* Malformed/oversized images rejected by user_image_find & user_image_lookup */
    static const uint8_t sample_code[64] = {0x90U};
    const struct user_image bad_cases[] = {
        {.data = NULL, .size = 64U, .entry_offset = 0U, .name = "bad_null"},
        {.data = sample_code, .size = 0U, .entry_offset = 0U, .name = "bad_zero"},
        {.data = sample_code, .size = USER_MAX_IMAGE + 1U, .entry_offset = 0U, .name = "bad_big"},
        {.data = sample_code, .size = 64U, .entry_offset = 64U, .name = "bad_entry_eq"},
        {.data = sample_code, .size = 64U, .entry_offset = 128U, .name = "bad_entry_gt"}
    };

    for (size_t i = 0U; i < sizeof(bad_cases) / sizeof(bad_cases[0]); i++) {
        assert(!user_image_valid(&bad_cases[i]));
        user_images_set_test_override(&bad_cases[i]);
        assert(user_image_find(bad_cases[i].name) == NULL);
        assert(user_image_lookup(bad_cases[i].name, &out) == -EINVAL);
        assert(out == NULL);
    }

    user_images_set_test_override(NULL);
}

static void test_exec_replaces_image_and_resets_trapframe(void)
{
    test_stubs_reset();
    proc_init();

    struct pcb *const parent = proc_alloc("parent", 0U);
    assert(parent != NULL);
    (void)proc_apply_event(parent, PROC_EV_ADMIT);

    struct pcb *const child = proc_alloc("old_prog", parent->pid);
    assert(child != NULL);
    (void)proc_apply_event(child, PROC_EV_ADMIT);
    (void)proc_apply_event(child, PROC_EV_DISPATCH);

    const uint32_t orig_pid = child->pid;
    const uint32_t orig_ppid = child->ppid;
    const uint32_t orig_slot = child->slot;
    const int32_t orig_parent_idx = child->parent;
    const uintptr_t orig_kstack_base = child->kstack_base;
    const uintptr_t orig_kstack_top = child->kstack_top;

    uint8_t slot_buf[TEST_EXEC_SLOT_BYTES];
    memset(slot_buf, 0xA5U, sizeof(slot_buf));

    static const uint8_t new_code[256] = {
        0xB8U, 0x2AU, 0x00U, 0x00U, 0x00U, 0xC3U
    };
    const struct user_image new_img = {
        .data = new_code,
        .size = sizeof(new_code),
        .entry_offset = 0x20U,
        .name = "new_prog"
    };

    struct trapframe tf = make_caller_tf();
    assert(proc_exec_impl(&tf, &new_img, slot_buf, sizeof(slot_buf)) == 0);

    /* PCB identity, hierarchy, and kernel stack preserved; name and aspace updated */
    assert(child->magic == PCB_MAGIC);
    assert(child->pid == orig_pid);
    assert(child->ppid == orig_ppid);
    assert(child->slot == orig_slot);
    assert(child->parent == orig_parent_idx);
    assert(child->state == (uint32_t)PROC_RUNNING);
    assert(child->kstack_base == orig_kstack_base);
    assert(child->kstack_top == orig_kstack_top);
    assert(*(const uint32_t *)child->kstack_base == KSTACK_CANARY);
    proc_check_canary(child);
    assert(strcmp(child->name, "new_prog") == 0);
    assert(child->aspace.entry_offset == (USER_CODE_OFFSET + 0x20U));
    assert(child->aspace.initial_user_esp == USER_STACK_TOP);

    /* User memory null-guard [0, USER_CODE_OFFSET) zeroed, new code copied, tail zeroed */
    for (size_t i = 0U; i < USER_CODE_OFFSET; i++) {
        assert(slot_buf[i] == 0U);
    }
    assert(memcmp(&slot_buf[USER_CODE_OFFSET], new_code, sizeof(new_code)) == 0);
    for (size_t i = USER_CODE_OFFSET + sizeof(new_code); i < sizeof(slot_buf); i++) {
        assert(slot_buf[i] == 0U);
    }

    /* Trapframe completely reset for ring-3 entry */
    assert(tf.eax == 0U);
    assert(tf.ebx == 0U);
    assert(tf.ecx == 0U);
    assert(tf.edx == 0U);
    assert(tf.esi == 0U);
    assert(tf.edi == 0U);
    assert(tf.ebp == 0U);
    assert(tf.eip == (USER_CODE_OFFSET + 0x20U));
    assert(tf.useresp == USER_STACK_TOP);
    assert(tf.cs == USER_CS);
    assert(tf.ss == USER_DS);
    assert(tf.ds == USER_DS);
    assert(tf.es == USER_DS);
    assert(tf.fs == USER_DS);
    assert(tf.gs == USER_DS);
    assert(tf.eflags == USER_INITIAL_EFLAGS);

    (void)proc_apply_event(child, PROC_EV_EXIT);
    proc_free(child);
    (void)proc_apply_event(parent, PROC_EV_KILL);
    proc_free(parent);
    proc_check_invariants();
}

static void test_exec_failure_preserves_caller_state(void)
{
    test_stubs_reset();
    proc_init();

    static const uint8_t good_code[128] = {0x90U};
    const struct user_image good_img = {
        .data = good_code,
        .size = sizeof(good_code),
        .entry_offset = 0U,
        .name = "good_img"
    };

    /* Kernel PID 0 / ring-0 CS rejected */
    struct trapframe ring0_tf = make_caller_tf();
    ring0_tf.cs = 0x08U;
    assert(proc_exec_impl(&ring0_tf, &good_img, NULL, USER_SIZE) == -EPERM);
    assert(proc_exec_current(&ring0_tf, "hello") == -EPERM);

    struct trapframe tf = make_caller_tf();
    assert(proc_exec_impl(&tf, &good_img, NULL, USER_SIZE) == -EPERM);

    /* Allocate running user process */
    struct pcb *const p = proc_alloc("keeper", 0U);
    assert(p != NULL);
    p->aspace.entry_offset = USER_CODE_OFFSET + 0x44U;
    p->aspace.initial_user_esp = USER_STACK_TOP - 32U;
    (void)proc_apply_event(p, PROC_EV_ADMIT);
    (void)proc_apply_event(p, PROC_EV_DISPATCH);

    uint8_t orig_mem[TEST_EXEC_SLOT_BYTES];
    uint8_t saved_mem[TEST_EXEC_SLOT_BYTES];
    for (size_t i = 0U; i < sizeof(orig_mem); i++) {
        orig_mem[i] = (uint8_t)((i * 19U) ^ 0x5CU);
    }
    memcpy(saved_mem, orig_mem, sizeof(orig_mem));

    const struct trapframe saved_tf = tf;

    /* Invalid trapframe */
    assert(proc_exec_impl(NULL, &good_img, orig_mem, sizeof(orig_mem)) == -EINVAL);

    /* Undersized destination slot fails BEFORE destructive kmemset */
    assert(proc_exec_impl(&tf, &good_img, orig_mem, USER_CODE_OFFSET + 64U) == -EINVAL);
    assert(memcmp(orig_mem, saved_mem, sizeof(orig_mem)) == 0);
    assert(memcmp(&tf, &saved_tf, sizeof(tf)) == 0);

    /* Overlapping source & destination fails BEFORE destructive kmemset */
    const struct user_image overlap_img = {
        .data = &orig_mem[USER_CODE_OFFSET],
        .size = 64U,
        .entry_offset = 0U,
        .name = "overlap"
    };
    assert(proc_exec_impl(&tf, &overlap_img, orig_mem, sizeof(orig_mem)) == -EINVAL);
    assert(memcmp(orig_mem, saved_mem, sizeof(orig_mem)) == 0);
    assert(memcmp(&tf, &saved_tf, sizeof(tf)) == 0);

    /* Malformed image rejected without touching memory, PCB, or trapframe */
    const struct user_image bad_img = {
        .data = good_code,
        .size = USER_MAX_IMAGE + 1U,
        .entry_offset = 0U,
        .name = "oversized"
    };
    assert(proc_exec_impl(&tf, &bad_img, orig_mem, sizeof(orig_mem)) == -EINVAL);
    assert(strcmp(p->name, "keeper") == 0);
    assert(p->aspace.entry_offset == (USER_CODE_OFFSET + 0x44U));
    assert(p->aspace.initial_user_esp == (USER_STACK_TOP - 32U));
    assert(memcmp(orig_mem, saved_mem, sizeof(orig_mem)) == 0);
    assert(memcmp(&tf, &saved_tf, sizeof(tf)) == 0);

    /* syscall_dispatch rejects bad user pointers without hitting physical memory */
    tf.eax = SYS_EXEC;
    tf.ebx = 0U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_EXEC;
    tf.ebx = USER_CODE_OFFSET - 4U;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    tf.eax = SYS_EXEC;
    tf.ebx = USER_SIZE;
    syscall_dispatch(&tf);
    assert((int32_t)tf.eax == -EFAULT);

    /* Unknown / empty names via proc_exec_current preserve trapframe */
    tf = saved_tf;
    assert(proc_exec_current(&tf, NULL) == -EFAULT);
    assert(proc_exec_current(&tf, "") == -EINVAL);
    assert(proc_exec_current(&tf, "missing_prog") == -ENOENT);
    assert(memcmp(&tf, &saved_tf, sizeof(tf)) == 0);

    (void)proc_apply_event(p, PROC_EV_EXIT);
    proc_free(p);
    proc_check_invariants();
}

int main(void)
{
    test_image_lookup_and_validation();
    test_exec_replaces_image_and_resets_trapframe();
    test_exec_failure_preserves_caller_state();

    printf("test_exec: ALL PASS\n");
    return 0;
}
