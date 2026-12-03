/* MyOS Kernel Entry C Setup & Self-Tests (Experiments 4b + 5a + 5b + 6 + 7) */
#include <myos/bootinfo.h>
#include <myos/errno.h>
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "arch/hal.h"
#include "arch/x86/gdt.h"
#include "arch/x86/idt.h"
#include "arch/x86/syscall_call.h"
#include "arch/x86/tss.h"
#include "config.h"
#include "core/pcb.h"
#include "core/procevent.h"
#include "core/sched.h"
#include "ipc/ipc.h"
#include "mm/paging.h"
#include "mm/pmm.h"
#include "resource/banker.h"
#include "sync/sync.h"
#include "kprintf.h"
#include "ksafe.h"
#include "kstring.h"
#include "panic.h"
#include "pic.h"
#include "pit.h"
#include "uaccess.h"
#include "user.h"
#define KIB_SHIFT               10U
#define HIGH_MEM_BASE           0x00100000ULL
#define TEST_BSS_BYTES          65536U
#define TEST_DATA_MAGIC         0xCAFEBABEU
#define TIMER_TEST_TARGET_TICKS 10U
#define TIMER_WAIT_MAX_ITERS    10000U
#define SYS_UNKNOWN_TEST_NUM    99U
#define SYS_BAD_FD              7U
#define SYS_LEN_TOO_LONG        (MAX_WRITE_LEN + 1U)
#define SYS_WRAP_ADDR           0xFFFFFFF0U
#define SYS_WRAP_LEN            0x20U
#define SYS_PATTERN_LINE_LEN    64U
static struct myos_bootinfo k_bootinfo;
extern uint8_t kernel_text_start[];
extern uint8_t kernel_text_end[];
extern uint8_t kernel_rodata_start[];
extern uint8_t kernel_rodata_end[];
extern uint8_t kernel_data_start[];
extern uint8_t kernel_end_sym[];
/* Volatile probes prove .bss zeroing and .data preservation across boot. */
static volatile uint8_t s_bss_probe[TEST_BSS_BYTES];
static volatile uint32_t s_data_probe = TEST_DATA_MAGIC;

_Static_assert(sizeof(struct myos_bootinfo) == 1616, "myos_bootinfo size mismatch");
_Static_assert(offsetof(struct myos_bootinfo, e820_entry_sizes) == 1552,
               "myos_bootinfo.e820_entry_sizes offset mismatch");

static const char *e820_type_name(uint32_t type)
{
    switch (type) {
    case MYOS_E820_TYPE_USABLE:
        return "usable";
    case MYOS_E820_TYPE_RESV:
        return "reserved";
    case MYOS_E820_TYPE_ACPI:
        return "ACPI reclaim";
    case MYOS_E820_TYPE_NVS:
        return "ACPI NVS";
    case MYOS_E820_TYPE_BAD:
        return "bad memory";
    default:
        return "unknown";
    }
}

static uint64_t compute_usable_ram_above_1m_kib(const struct myos_bootinfo *bi)
{
    uint64_t total_bytes = 0ULL;

    for (uint32_t i = 0U; (i < bi->e820_count) && (i < MYOS_E820_MAX_ENTRIES); i++) {
        const struct myos_e820_entry *e = &bi->entries[i];
        const uint8_t sz = bi->e820_entry_sizes[i];
        uint64_t end = 0ULL;
        uint64_t contrib = 0ULL;

        if ((sz < MYOS_E820_MIN_SIZE) || (sz > MYOS_E820_MAX_SIZE)) {
            continue;
        }
        if ((sz == MYOS_E820_MAX_SIZE) && ((e->acpi_ext & 1U) == 0U)) {
            continue;
        }
        if (e->type != MYOS_E820_TYPE_USABLE) {
            continue;
        }
        if (ksafe_add_u64(e->base, e->length, &end)) {
            continue;
        }
        if (end <= HIGH_MEM_BASE) {
            continue;
        }
        if (e->base >= HIGH_MEM_BASE) {
            contrib = e->length;
        } else {
            (void)ksafe_sub_u64(end, HIGH_MEM_BASE, &contrib);
        }
        if (ksafe_add_u64(total_bytes, contrib, &total_bytes)) {
            PANIC("RAM sum overflow");
        }
    }
    return total_bytes >> KIB_SHIFT;
}

static void wait_for_timer_ticks(uint32_t target)
{
    for (uint32_t iter = 0U; iter < TIMER_WAIT_MAX_ITERS; iter++) {
        if (pit_ticks() >= target) {
            return;
        }
        hal_wait_for_interrupt();
    }
    PANIC("timer not ticking");
}

#if CONFIG_BOOT_SELFTESTS
static void run_kernel_selftests(void)
{
    uint32_t sum_out = 0U;
    uint8_t buf[8];
    const uint8_t src[4] = {1U, 2U, 3U, 4U};

    for (size_t i = 0U; i < sizeof(s_bss_probe); i++) {
        KASSERT(s_bss_probe[i] == 0U);
    }
    KASSERT(s_data_probe == TEST_DATA_MAGIC);
    kprintf("bss/data OK\n");

    KASSERT(!ksafe_add_u32(10U, 20U, &sum_out));
    KASSERT(sum_out == 30U);
    KASSERT(ksafe_add_u32(0xFFFFFFFFU, 1U, &sum_out));
    KASSERT(kmemcpy_checked(buf, sizeof(buf), src, sizeof(src)) == KSAFE_OK);
    KASSERT(kmemcpy_checked(buf, 2U, src, sizeof(src)) != KSAFE_OK);
    KASSERT(kstrlen("MyOS") == 4U);
    KASSERT(kmemcmp((struct kmem_pair){.a = buf, .b = src, .len = sizeof(src)}) == 0);
}

static const char *errno_label(int32_t rc)
{
    if (rc >= 0) {
        return "OK";
    }
    switch (-rc) {
    case EPERM:  return "-EPERM";
    case ENOENT: return "-ENOENT";
    case EIO:    return "-EIO";
    case EBADF:  return "-EBADF";
    case ENOMEM: return "-ENOMEM";
    case EFAULT: return "-EFAULT";
    case EINVAL: return "-EINVAL";
    case ENOSYS: return "-ENOSYS";
    default:     return "-UNKNOWN";
    }
}

struct syscall_test_case {
    const char *label;
    uint32_t num;
    uint32_t arg0;
    uint32_t arg1;
    uint32_t arg2;
    int32_t expected;
};

static void fill_uaccess_pattern(size_t len)
{
    uint8_t *const win = (uint8_t *)(uintptr_t)UACCESS_LOW;

    for (size_t i = 0U; i < len; i++) {
        win[i] = (((i + 1U) % SYS_PATTERN_LINE_LEN) == 0U) ? (uint8_t)'\n' : (uint8_t)'=';
    }
}

static void run_syscall_demo_and_validation(void)
{
    const char *const hello = "Hello from the first system call!\n";
    const size_t hello_len = kstrlen(hello);
    void *const win_ptr = (void *)(uintptr_t)UACCESS_LOW;

    if (kmemcpy_checked(win_ptr, UACCESS_HIGH - UACCESS_LOW, hello, hello_len) != KSAFE_OK) {
        PANIC("copy hello to test window failed");
    }

    const int32_t wrote = syscall3(SYS_WRITE, 1U, UACCESS_LOW, (uint32_t)hello_len);
    if (wrote != (int32_t)hello_len) {
        PANIC("sys_write demo mismatch: %d", (int)wrote);
    }
    kprintf("sys_write returned %d\n", (int)wrote);

    const int32_t pid = syscall0(SYS_GETPID);
    if (pid != 0) {
        PANIC("sys_getpid expected 0, got %d", (int)pid);
    }
    kprintf("sys_getpid = %d\n", (int)pid);

    const int32_t ticks = syscall0(SYS_TICKS);
    if ((uint32_t)ticks < TIMER_TEST_TARGET_TICKS) {
        PANIC("sys_ticks expected >= 10, got %u", (unsigned int)ticks);
    }

    fill_uaccess_pattern(MAX_WRITE_LEN);

    const struct syscall_test_case cases[] = {
        {"unknown syscall 99", SYS_UNKNOWN_TEST_NUM, 0U, 0U, 0U, -ENOSYS},
        {"syscall 0", SYS_INVALID, 0U, 0U, 0U, -ENOSYS},
        {"sys_write bad fd 7", SYS_WRITE, SYS_BAD_FD, UACCESS_LOW, 4U, -EBADF},
        {"sys_write buf NULL", SYS_WRITE, 1U, 0U, 4U, -EFAULT},
        {"sys_write buf below window", SYS_WRITE, 1U, (uint32_t)HIGH_MEM_BASE, 4U, -EFAULT},
        {"sys_write buf above window", SYS_WRITE, 1U, UACCESS_HIGH + 0x10U, 4U, -EFAULT},
        {"sys_write buf+len wrap", SYS_WRITE, 1U, SYS_WRAP_ADDR, SYS_WRAP_LEN, -EFAULT},
        {"sys_write len 4097", SYS_WRITE, 1U, UACCESS_LOW, SYS_LEN_TOO_LONG, -EINVAL},
        {"sys_write len 0", SYS_WRITE, 1U, UACCESS_LOW, 0U, 0},
        {"sys_write len 4096", SYS_WRITE, 1U, UACCESS_LOW, MAX_WRITE_LEN, (int32_t)MAX_WRITE_LEN}
    };

    const size_t ncases = sizeof(cases) / sizeof(cases[0]);
    for (size_t i = 0U; i < ncases; i++) {
        const bool quiet = (cases[i].num == SYS_WRITE) && (cases[i].arg2 == MAX_WRITE_LEN);
        if (quiet) {
            console_set_quiet(true);
        }
        const int32_t rc = syscall3(cases[i].num, cases[i].arg0, cases[i].arg1, cases[i].arg2);
        if (quiet) {
            console_set_quiet(false);
        }
        if (rc != cases[i].expected) {
            PANIC("syscall validation failed: %s", cases[i].label);
        }
        if (rc < 0) {
            kprintf("%s -> %s\n", cases[i].label, errno_label(rc));
        } else {
            kprintf("%s -> %d\n", cases[i].label, (int)rc);
        }
    }

    kprintf("Syscall validation: PASS\n");
}
#endif /* CONFIG_BOOT_SELFTESTS */

void kmain(const struct myos_bootinfo *bootinfo);
void kearly_entry(const struct myos_bootinfo *raw_bootinfo);

void kearly_entry(const struct myos_bootinfo *raw_bootinfo)
{
    hal_serial_init();
    hal_vga_init();

    if (raw_bootinfo == NULL) {
        PANIC("NULL bootinfo pointer");
    }
    if (kmemcpy_checked(&k_bootinfo, sizeof(k_bootinfo),
                        raw_bootinfo, sizeof(struct myos_bootinfo)) != KSAFE_OK) {
        PANIC("Failed to copy bootinfo");
    }
    if (k_bootinfo.magic != MYOS_BOOTINFO_MAGIC) {
        PANIC("Invalid bootinfo magic: 0x%08x", k_bootinfo.magic);
    }

    kmain(&k_bootinfo);
}
void kmain(const struct myos_bootinfo *bootinfo)
{
    uint64_t usable_kib = 0ULL;
    KASSERT(bootinfo != NULL);
    KASSERT(bootinfo->magic == MYOS_BOOTINFO_MAGIC);

    kprintf("MyOS kernel v0.1\n");
#if defined(TEST_BUILD) && defined(TEST_PANIC)
    PANIC("test panic %d", 42);
#endif

    kprintf("Boot info OK (drive 0x%02x)\n", (unsigned int)(bootinfo->boot_drive & 0xFFU));

    for (uint32_t i = 0U; (i < bootinfo->e820_count) && (i < MYOS_E820_MAX_ENTRIES); i++) {
        const struct myos_e820_entry *e = &bootinfo->entries[i];
        kprintf("E820[%u]: base=0x%08x%08x len=0x%08x%08x type=%s\n",
                (unsigned int)i,
                (unsigned int)(e->base >> 32U),
                (unsigned int)(e->base & 0xFFFFFFFFU),
                (unsigned int)(e->length >> 32U),
                (unsigned int)(e->length & 0xFFFFFFFFU),
                e820_type_name(e->type));
    }

    usable_kib = compute_usable_ram_above_1m_kib(bootinfo);
    kprintf("Usable RAM above 1 MiB: %u KiB\n", (unsigned int)usable_kib);

    gdt_init();
    kprintf("GDT loaded (CS=0x08 DS=0x10)\n");

#if CONFIG_BOOT_SELFTESTS
    run_kernel_selftests();
#endif

    const uint32_t gates = idt_init();
    kprintf("IDT loaded (%u gates)\n", (unsigned int)gates);

    pic_init();
    const struct pic_masks masks = pic_read_masks();
    kprintf("PIC remapped (master=0x%02x slave=0x%02x masks=0x%02X/0x%02X)\n",
            (unsigned int)PIC1_VECTOR_BASE,
            (unsigned int)PIC2_VECTOR_BASE,
            (unsigned int)masks.master,
            (unsigned int)masks.slave);

    pmm_init(bootinfo, (paddr_t)(uintptr_t)kernel_end_sym);
    proc_init();
    ipc_init();
    sync_init();
    banker_init();
    pit_init();
    const struct paging_kernel_layout kernel_layout = {
        .text_start   = (paddr_t)(uintptr_t)kernel_text_start,
        .text_end     = (paddr_t)(uintptr_t)kernel_text_end,
        .rodata_start = (paddr_t)(uintptr_t)kernel_rodata_start,
        .rodata_end   = (paddr_t)(uintptr_t)kernel_rodata_end,
        .data_start   = (paddr_t)(uintptr_t)kernel_data_start,
        .kernel_end   = (paddr_t)(uintptr_t)kernel_end_sym
    };
    paging_init(&kernel_layout);
    hal_irq_enable();

    wait_for_timer_ticks(TIMER_TEST_TARGET_TICKS);
    kprintf("Timer OK (10 ticks)\n");

#if CONFIG_BOOT_SELFTESTS
    run_syscall_demo_and_validation();
#endif

    tss_init();
    kprintf("TSS loaded (selector 0x28)\n");

#if defined(TEST_BUILD) && defined(TEST_SCHED_YIELD)
    const struct pcb *const y1 = proc_spawn_user(user_yielder_image(), 0U);
    const struct pcb *const y2 = proc_spawn_user(user_yielder_image(), 0U);
    KASSERT((y1 != NULL) && (y2 != NULL));
    const uint32_t pid1 = y1->pid;
    const uint32_t pid2 = y2->pid;
    sched_run();
    int st1 = -1;
    int st2 = -1;
    KASSERT(sched_take_exit_status(pid1, &st1) && (st1 == 0));
    KASSERT(sched_take_exit_status(pid2, &st2) && (st2 == 0));
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_SCHED_SLEEP_YIELD)
    const struct pcb *const slp = proc_spawn_user(user_sleeper_image(), 0U);
    const struct pcb *const yld = proc_spawn_user(user_yielder_image(), 0U);
    KASSERT((slp != NULL) && (yld != NULL));
    const uint32_t slp_pid = slp->pid;
    const uint32_t yld_pid = yld->pid;
    console_set_quiet(true);
    sched_run();
    console_set_quiet(false);
    int st_slp = -1;
    int st_yld = -1;
    KASSERT(sched_take_exit_status(slp_pid, &st_slp) && (st_slp == 0));
    KASSERT(sched_take_exit_status(yld_pid, &st_yld) && (st_yld == 0));
    kprintf("State trace for pid %u:\n", (unsigned int)slp_pid);
    proc_trace_dump_pid(slp_pid);
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_FORK_DEMO)
    const int demo_st = user_run(user_forkdemo_image());
    KASSERT(demo_st == 0);
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_FORK_STRESS)
    const int stress_st = user_run(user_fork_stress_image());
    KASSERT(stress_st == 0);
    for (uint32_t cyc = 0U; cyc < 20U; cyc++) {
        console_set_quiet(true);
        const int cyc_st = user_run(user_forkdemo_image());
        console_set_quiet(false);
        KASSERT(cyc_st == 0);
    }
    kprintf("fork_stress: cycles=20 ok\n");
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_EXEC_DEMO)
    static const uint8_t s_bad_exec_stub[64] = {0x90U};
    const struct user_image bad_oversize_img = {
        .data = s_bad_exec_stub,
        .size = USER_MAX_IMAGE + 1U,
        .entry_offset = 0U,
        .name = "bad_oversize"
    };
    user_images_set_test_override(&bad_oversize_img);
    const int exec_st = user_run(user_execdemo_image());
    user_images_set_test_override(NULL);
    KASSERT(exec_st == 0);
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_WAIT_DEMO)
    const int wait_st = user_run(user_waitdemo_image());
    KASSERT(wait_st == 0);
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_PREEMPT_DEMO)
    const struct pcb *const w1 = proc_spawn_user(user_preempt_worker_image(), 0U);
    const struct pcb *const w2 = proc_spawn_user(user_preempt_worker_image(), 0U);
    KASSERT((w1 != NULL) && (w2 != NULL));
    const uint32_t w1_pid = w1->pid;
    const uint32_t w2_pid = w2->pid;
    sched_run();
    int st1 = -1;
    int st2 = -1;
    KASSERT(sched_take_exit_status(w1_pid, &st1) && (st1 == 0));
    KASSERT(sched_take_exit_status(w2_pid, &st2) && (st2 == 0));
    kprintf("State trace for pid %u:\n", (unsigned int)w1_pid);
    proc_trace_dump_pid(w1_pid);
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_PREEMPT_MIX)
    const struct pcb *const slp = proc_spawn_user(user_sleeper_image(), 0U);
    const struct pcb *const wrk = proc_spawn_user(user_preempt_worker_image(), 0U);
    KASSERT((slp != NULL) && (wrk != NULL));
    const uint32_t slp_pid = slp->pid;
    const uint32_t wrk_pid = wrk->pid;
    sched_run();
    int st_slp = -1;
    int st_wrk = -1;
    KASSERT(sched_take_exit_status(slp_pid, &st_slp) && (st_slp == 0));
    KASSERT(sched_take_exit_status(wrk_pid, &st_wrk) && (st_wrk == 0));
    kprintf("exp09_mix: sleep_plus_worker ok\n");

    const int idle_st = user_run(user_sleeper_image());
    KASSERT(idle_st == 0);
    kprintf("exp09_mix: idle_hlt ok\n");

    const int mix_st = user_run(user_preempt_mix_image());
    KASSERT(mix_st == 0);
    kprintf("exp09_mix: fork_wait_exec ok\n");

    const int hog_st = user_run(user_preempt_hog_image());
    KASSERT(hog_st == USER_STATUS_WATCHDOG);
    kprintf("exp09_mix: watchdog status=0x%x ok\n", (unsigned int)hog_st);

    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_IPC_DEMO)
    const int ipc_st = user_run(user_ipcdemo_image());
    KASSERT(ipc_st == 0);
    kprintf("exp10_ipcdemo: exit=%d ok\n", ipc_st);
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_IPC_CLEANUP)
    const struct pcb *const victim = proc_spawn_user(user_ipc_victim_image(), 0U);
    KASSERT(victim != NULL);
    const uint32_t victim_pid = victim->pid;
    const uint32_t victim_slot = victim->slot;
    sched_arm_ipc_cleanup_test();
    sched_run();
    int st_victim = -1;
    KASSERT(sched_take_exit_status(victim_pid, &st_victim) &&
            (st_victim == USER_STATUS_WATCHDOG));
    kprintf("exp10_cleanup: killed pid=%u slot=%u ok\n",
            (unsigned int)victim_pid, (unsigned int)victim_slot);

    const struct pcb *const slp = proc_spawn_user(user_sleeper_image(), 0U);
    const struct pcb *const demo = proc_spawn_user(user_ipcdemo_image(), 0U);
    KASSERT((slp != NULL) && (demo != NULL));
    const uint32_t slp_pid = slp->pid;
    const uint32_t slp_slot = slp->slot;
    const uint32_t demo_pid = demo->pid;
    KASSERT(slp_slot == victim_slot);
    sched_run();
    int st_slp = -1;
    int st_demo = -1;
    KASSERT(sched_take_exit_status(slp_pid, &st_slp) && (st_slp == 0));
    KASSERT(sched_take_exit_status(demo_pid, &st_demo) && (st_demo == 0));
    kprintf("exp10_cleanup: stale_waiter_prevented reused_slot=%u ok\n",
            (unsigned int)slp_slot);
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_SYNC_DEMO)
    const int sync_st = user_run(user_syncdemo_image());
    KASSERT(sync_st == 0);
    kprintf("exp11_syncdemo: exit=%d ok\n", sync_st);
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_SYNC_CLEANUP)
    /* Phase 1: Mutex blocked waiter killed -> queue cleaned -> slot reused safely */
    sync_test_set_counter_kernel(1U);
    sched_arm_sync_cleanup_test(SCHED_SYNC_CLEANUP_MUTEX_BLOCKED);
    const int sc_p1 = user_run(user_synccleanup_image());
    KASSERT(sc_p1 == 0);

    /* Phase 2: Sem blocked waiter killed -> slot reused -> 1 token goes to good waiter */
    sync_test_set_counter_kernel(2U);
    sched_arm_sync_cleanup_test(SCHED_SYNC_CLEANUP_SEM_BLOCKED);
    const int sc_p2 = user_run(user_synccleanup_image());
    KASSERT(sc_p2 == 0);

    /* Phase 3: Sem pending-READY waiter killed -> token redistributed once to surviving waiter */
    sync_test_set_counter_kernel(3U);
    sched_arm_sync_cleanup_test(SCHED_SYNC_CLEANUP_SEM_READY);
    const int sc_p3 = user_run(user_synccleanup_image());
    KASSERT(sc_p3 == 0);

    kprintf("exp11_synccleanup: exit=0 ok\n");
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_BANKER_DEMO)
    const int banker_st = user_run(user_bankerdemo_image());
    KASSERT(banker_st == 0);
    const struct banker_state *const bst = banker_test_state();
    KASSERT((bst->available[0] == BANKER_DEFAULT_TOTAL_R0) &&
            (bst->available[1] == BANKER_DEFAULT_TOTAL_R1) &&
            (bst->available[2] == BANKER_DEFAULT_TOTAL_R2) &&
            (bst->waiters.len == 0U));
    kprintf("exp12_bankerdemo: exit=%d ok\n", banker_st);
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_BANKER_CLEANUP)
    /* Phase 1: Fault crash while holding resources + fork/exec lifecycle */
    banker_test_set_phase_kernel(1U);
    sched_arm_banker_cleanup_test(SCHED_BANKER_CLEANUP_NONE);
    const int bc_p1 = user_run(user_bankercleanup_image());
    KASSERT(bc_p1 == 0);

    /* Phase 2: Blocked waiter killed + slot reuse + no stale wakeup/double return */
    banker_test_set_phase_kernel(2U);
    sched_arm_banker_cleanup_test(SCHED_BANKER_CLEANUP_BLOCKED);
    const int bc_p2 = user_run(user_bankercleanup_image());
    KASSERT(bc_p2 == 0);

    /* Phase 3: Pre-granted PROC_READY waiter killed before returning to Ring 3 */
    banker_test_set_phase_kernel(3U);
    sched_arm_banker_cleanup_test(SCHED_BANKER_CLEANUP_PREGRANT_READY);
    const int bc_p3 = user_run(user_bankercleanup_image());
    KASSERT(bc_p3 == 0);

    const struct banker_state *const bcst = banker_test_state();
    KASSERT((bcst->available[0] == BANKER_DEFAULT_TOTAL_R0) &&
            (bcst->available[1] == BANKER_DEFAULT_TOTAL_R1) &&
            (bcst->available[2] == BANKER_DEFAULT_TOTAL_R2) &&
            (bcst->waiters.len == 0U));
    kprintf("exp12_bankercleanup: exit=0 ok\n");
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_EXP13_PF)
    extern void run_exp13_pf_suite(void);
    run_exp13_pf_suite();
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(KTEST_EXIT_PASS);
    hal_halt();
#else
    kprintf("User mode: entering ring 3\n");
    const int hello_status = user_run(user_hello_image());
    kprintf("User program exited with status %d\n", hello_status);
    KASSERT(hello_status == 0);

    const int psdemo_status = user_run(user_psdemo_image());
    kprintf("User program exited with status %d\n", psdemo_status);
    KASSERT(psdemo_status == 0);

    const int statedemo_status = user_run(user_statedemo_image());
    kprintf("User program exited with status %d\n", statedemo_status);
    KASSERT(statedemo_status == 0);

    kprintf("State trace for pid 3:\n");
    proc_trace_dump_pid(3U);

    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());

#if CONFIG_BOOT_SELFTESTS
    kprintf("Self-tests: PASS\n");
#endif

#if defined(TEST_BUILD) && defined(TEST_USER_SUITE)
    extern void run_user_isolation_suite(void);
    run_user_isolation_suite();
    ktest_exit(0x10U);
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_TRIGGER_DIVZERO)
    extern void trigger_divzero_test(void);
    trigger_divzero_test();
#elif defined(TEST_BUILD) && defined(TEST_TRIGGER_GP)
    extern void trigger_gp_test(void);
    trigger_gp_test();
#elif defined(TEST_BUILD) && defined(TEST_KSTACK_SMASH)
    extern void trigger_kstack_smash_test(void);
    trigger_kstack_smash_test();
#elif defined(TEST_BUILD) && defined(TEST_ILLEGAL_TRANSITION)
    extern void trigger_illegal_transition_test(void);
    trigger_illegal_transition_test();
#elif defined(TEST_BUILD) && defined(TEST_BREAK_INVARIANT)
    extern void trigger_break_invariant_test(void);
    trigger_break_invariant_test();
#elif defined(TEST_BUILD) && defined(TEST_REAP_RUNNING)
    extern void trigger_reap_running_test(void);
    trigger_reap_running_test();
#elif defined(TEST_BUILD) && defined(TEST_SCHED_SMASH)
    const struct pcb *const slp = proc_spawn_user(user_sleeper_image(), 0U);
    KASSERT(slp != NULL);
    sched_arm_smash_test();
    sched_run();
    hal_halt();
#elif defined(TEST_BUILD) && defined(TEST_EXP13_PF)
    extern void run_exp13_pf_suite(void);
    run_exp13_pf_suite();
    proc_check_invariants();
    proc_dump();
    kprintf("Processes created: %u (next pid %u)\n",
            (unsigned int)proc_created_count(),
            (unsigned int)proc_next_pid());
    kprintf("Kernel halted.\n");
    ktest_exit(KTEST_EXIT_PASS);
    hal_halt();
#else
#if defined(TEST_BUILD) && defined(TEST_TRIGGER_NMI)
    __asm__ volatile("int $2");
#endif
    kprintf("Kernel halted.\n");

#ifdef TEST_BUILD
    ktest_exit(0x10U);
#endif
    hal_halt();
#endif
#endif /* TEST_SCHED_YIELD / TEST_SCHED_SLEEP_YIELD */
}

#if defined(TEST_BUILD) && defined(TEST_USER_SUITE)
#define CANARY_PHYS_ADDR        0x00300000U
#define CANARY_BYTES            4096U
#define CANARY_SEED             0xA5U

static uint8_t canary_expected_byte(size_t idx)
{
    return (uint8_t)(CANARY_SEED ^ (idx & 0xFFU));
}

static void init_kernel_canary(void)
{
    volatile uint8_t *const canary = (volatile uint8_t *)(uintptr_t)CANARY_PHYS_ADDR;
    for (size_t i = 0U; i < CANARY_BYTES; i++) {
        canary[i] = canary_expected_byte(i);
    }
}

static void verify_kernel_canary(void)
{
    const volatile uint8_t *const canary = (const volatile uint8_t *)(uintptr_t)CANARY_PHYS_ADDR;
    for (size_t i = 0U; i < CANARY_BYTES; i++) {
        if (canary[i] != canary_expected_byte(i)) {
            PANIC("Kernel canary corrupted at offset %u", (unsigned int)i);
        }
    }
    kprintf("Kernel memory intact\n");
}

static void zero_and_verify_user_sandbox(void)
{
    volatile uint8_t *const sandbox = (volatile uint8_t *)(uintptr_t)USER_BASE;
    for (size_t i = 0U; i < USER_SIZE; i++) {
        sandbox[i] = 0U;
    }
    for (size_t i = 0U; i < USER_SIZE; i++) {
        if (sandbox[i] != 0U) {
            PANIC("User sandbox not clean at offset 0x%x", (unsigned int)i);
        }
    }
}

#ifdef TEST_STATE_TRACE
static bool name_equals(const char *a, const char *b)
{
    const size_t la = kstrlen(a);
    const size_t lb = kstrlen(b);
    if (la != lb) {
        return false;
    }
    return kmemcmp((struct kmem_pair){.a = a, .b = b, .len = la}) == 0;
}
#endif

void run_user_isolation_suite(void)
{
    size_t count = 0U;
    const struct user_image *const images = user_evil_images(&count);

    init_kernel_canary();

    for (size_t i = 0U; i < count; i++) {
        zero_and_verify_user_sandbox();
        kprintf("== %s ==\n", images[i].name);
        const int st = user_run(&images[i]);
        kprintf("status=0x%x\n", (unsigned int)st);
#ifdef TEST_STATE_TRACE
        if (name_equals(images[i].name, "evil_cli") ||
            name_equals(images[i].name, "evil_loop")) {
            const uint32_t last_pid = proc_next_pid() - 1U;
            kprintf("State trace for pid %u:\n", (unsigned int)last_pid);
            proc_trace_dump_pid(last_pid);
        }
#endif
    }

    zero_and_verify_user_sandbox();
    verify_kernel_canary();
    kprintf("Isolation suite done\n");

#ifdef TEST_PCB_SLOTS
    /*
     * Keep process A as a ZOMBIE in slot 1 (0x00400000), write a 0xA5 pattern
     * into the unused upper half of A's 1 MiB slot, run process B (which must
     * receive lowest-free slot 2 at 0x00500000), and verify A's slot pattern is
     * untouched after B exits.
     */
    struct pcb *proc_a = NULL;
    struct pcb *proc_b = NULL;
    const int st_a = user_run_keep_zombie(user_hello_image(), &proc_a);
    KASSERT(st_a == 0);
    KASSERT(proc_a != NULL);

    const uint32_t base_a = proc_user_base(proc_a);
    volatile uint8_t *const slot_a_pat =
        (volatile uint8_t *)(uintptr_t)(base_a + USER_MAX_IMAGE);
    for (size_t i = 0U; i < CANARY_BYTES; i++) {
        slot_a_pat[i] = CANARY_SEED;
    }

    const int st_b = user_run_keep_zombie(user_hello_image(), &proc_b);
    KASSERT(st_b == 0);
    KASSERT(proc_b != NULL);

    const uint32_t base_b = proc_user_base(proc_b);
    for (size_t i = 0U; i < CANARY_BYTES; i++) {
        if (slot_a_pat[i] != CANARY_SEED) {
            PANIC("slot A pattern corrupted at offset %u", (unsigned int)i);
        }
    }

    kprintf("slot bases: 0x%08x 0x%08x\n",
            (unsigned int)base_a, (unsigned int)base_b);
    kprintf("slot isolation OK\n");

    sched_set_keep_zombie(proc_b->slot, false);
    sched_set_keep_zombie(proc_a->slot, false);
    proc_free(proc_b);
    proc_free(proc_a);
#endif /* TEST_PCB_SLOTS */
}
#endif

#if defined(TEST_BUILD) && (defined(TEST_TRIGGER_DIVZERO) || defined(TEST_TRIGGER_GP))
#define TEST_FAULT_STACK_SIZE 4096U
extern uint8_t test_fault_stack[TEST_FAULT_STACK_SIZE];
uint8_t test_fault_stack[TEST_FAULT_STACK_SIZE] __attribute__((aligned(16)));
#endif

#if defined(TEST_BUILD) && defined(TEST_TRIGGER_DIVZERO)
void trigger_divzero_test(void)
{
    const uintptr_t stack_top = (uintptr_t)&test_fault_stack[TEST_FAULT_STACK_SIZE];

    __asm__ volatile(
        "movl %0, %%esp\n\t"
        "pushl $0x00000202\n\t"
        "popfl\n\t"
        "movl $0x11111111, %%eax\n\t"
        "movl $0x22222222, %%ebx\n\t"
        "movl $0x00000000, %%ecx\n\t"
        "movl $0x44444444, %%edx\n\t"
        "movl $0x55555555, %%esi\n\t"
        "movl $0x66666666, %%edi\n\t"
        "movl $0x77777777, %%ebp\n\t"
        ".global test_fault_site_div\n\t"
        "test_fault_site_div:\n\t"
        "divl %%ecx\n\t"
        :
        : "r"(stack_top)
        : "memory");
    hal_halt();
}
#endif

#if defined(TEST_BUILD) && defined(TEST_TRIGGER_GP)
void trigger_gp_test(void)
{
    const uintptr_t stack_top = (uintptr_t)&test_fault_stack[TEST_FAULT_STACK_SIZE];

    __asm__ volatile(
        "movl %0, %%esp\n\t"
        "pushl $0x00000202\n\t"
        "popfl\n\t"
        "movl $0x00000058, %%eax\n\t"
        "movl $0x22222222, %%ebx\n\t"
        "movl $0x33333333, %%ecx\n\t"
        "movl $0x44444444, %%edx\n\t"
        "movl $0x55555555, %%esi\n\t"
        "movl $0x66666666, %%edi\n\t"
        "movl $0x77777777, %%ebp\n\t"
        ".global test_fault_site_gp\n\t"
        "test_fault_site_gp:\n\t"
        "movw %%ax, %%ds\n\t"
        :
        : "r"(stack_top)
        : "memory");
    hal_halt();
}
#endif

#if defined(TEST_BUILD) && defined(TEST_KSTACK_SMASH)
void trigger_kstack_smash_test(void)
{
    struct pcb *const victim = proc_alloc("smash", 0U);
    KASSERT(victim != NULL);
    *(volatile uint32_t *)victim->kstack_base = 0xDEADBEEFU;
    proc_free(victim);
    hal_halt();
}
#endif

#if defined(TEST_BUILD) && defined(TEST_ILLEGAL_TRANSITION)
void trigger_illegal_transition_test(void)
{
    struct pcb *const p = proc_alloc("illegal", 0U);
    KASSERT(p != NULL);
    (void)proc_apply_event(p, PROC_EV_WAKE);
    hal_halt();
}
#endif

#if defined(TEST_BUILD) && defined(TEST_BREAK_INVARIANT)
void trigger_break_invariant_test(void)
{
    struct pcb *const p1 = proc_alloc("inv1", 0U);
    struct pcb *const p2 = proc_alloc("inv2", 0U);
    KASSERT((p1 != NULL) && (p2 != NULL));
    proc_test_force_state(p1, PROC_RUNNING);
    proc_test_force_state(p2, PROC_RUNNING);
    proc_check_invariants();
    hal_halt();
}
#endif

#if defined(TEST_BUILD) && defined(TEST_REAP_RUNNING)
void trigger_reap_running_test(void)
{
    struct pcb *const p = proc_alloc("runreap", 0U);
    KASSERT(p != NULL);
    (void)proc_apply_event(p, PROC_EV_ADMIT);
    (void)proc_apply_event(p, PROC_EV_DISPATCH);
    proc_free(p);
    hal_halt();
}
#endif

#if defined(TEST_BUILD) && defined(TEST_EXP13_PF)
#include "exception.h"
#define EXP13_PF_VECTOR          14U
#define EXP13_WP_SEED            0xA5A55A5AU
#define EXP13_WP_NEW_VAL         0xDEAD0001U
#define EXP13_PF_ERR_R0_WP       0x00000003U
#define EXP13_PF_ERR_R3_NP       0x00000006U
#define EXP13_PF_ERR_R3_SUP      0x00000007U

extern uint8_t wp_probe_page[];
extern void wp_probe_write(volatile uint32_t *target, uint32_t val);
extern void wp_probe_fault_site(void);

static void exp13_verify_allowlist(void)
{
    const uint32_t bad_addrs[] = {
        0x00000000U,
        PAGING_VGA_PHYS_START,
        PAGING_KERNEL_PHYS_BASE,
        PAGING_UACCESS_PHYS_START,
        USER_BASE + USER_SIZE + PAGE_SIZE
    };
    const size_t count = sizeof(bad_addrs) / sizeof(bad_addrs[0]);
    for (size_t i = 0U; i < count; i++) {
        pte_t pte = 0U;
        KASSERT(!paging_test_va_allowed(bad_addrs[i]));
        KASSERT(paging_test_read_pte(bad_addrs[i], &pte) == -EPERM);
        KASSERT(paging_test_modify_pte(bad_addrs[i], PTE_W, 0U, NULL, NULL) == -EPERM);
        KASSERT(paging_test_restore_pte(bad_addrs[i], bad_addrs[i] | PTE_P | PTE_W) == -EPERM);
    }
    kprintf("exp13_pf allowlist: ok\n");
}

static void exp13_run_ring0_wp_probe(void)
{
    volatile uint32_t *const target = (volatile uint32_t *)(uintptr_t)wp_probe_page;
    const uint32_t wp_va = (uint32_t)(uintptr_t)wp_probe_page;
    KASSERT((hal_read_cr0() & (CR0_PG | CR0_WP)) == (CR0_PG | CR0_WP));

    *target = EXP13_WP_SEED;
    pte_t orig_pte = 0U;
    pte_t ro_pte = 0U;
    KASSERT(paging_test_modify_pte(wp_va, PTE_W, 0U, &orig_pte, &ro_pte) == 0);
    KASSERT((orig_pte & (PTE_P | PTE_W)) == (PTE_P | PTE_W));
    KASSERT((ro_pte & (PTE_P | PTE_W)) == PTE_P);

    pf_test_reset_telemetry();
    pf_test_arm_ring0_wp(wp_va);
    wp_probe_write(target, EXP13_WP_NEW_VAL);
    pf_test_disarm_ring0_wp();

    struct pf_test_telemetry tel;
    KASSERT(pf_test_get_ring0_telemetry(&tel));
    KASSERT(tel.valid && !tel.is_user && tel.recovered && (tel.count == 1U));
    KASSERT(tel.cr2 == wp_va);
    KASSERT(tel.eip == (uint32_t)(uintptr_t)wp_probe_fault_site);
    KASSERT(tel.error_code == EXP13_PF_ERR_R0_WP);
    KASSERT(*target == EXP13_WP_SEED);

    pte_t rb_pte = 0U;
    KASSERT(paging_test_restore_pte(wp_va, orig_pte) == 0);
    KASSERT(paging_test_read_pte(wp_va, &rb_pte) == 0);
    KASSERT(rb_pte == orig_pte);

    wp_probe_write(target, EXP13_WP_NEW_VAL);
    KASSERT(*target == EXP13_WP_NEW_VAL);
    KASSERT(pf_test_get_ring0_telemetry(&tel) && (tel.count == 1U));

    kprintf("exp13_pf ring0_wp: cr2=0x%08x eip=0x%08x err=0x%08x recovered=1 pte=0x%08x->0x%08x->0x%08x ok\n",
            (unsigned int)tel.cr2, (unsigned int)tel.eip,
            (unsigned int)tel.error_code, (unsigned int)orig_pte,
            (unsigned int)ro_pte, (unsigned int)rb_pte);
}

static void exp13_run_ring3_pf_case(const char *label, uint32_t clear_flags,
                                    uint32_t expected_err)
{
    struct pcb *const fault_pcb = proc_spawn_user(user_pf_probe_image(), 0U);
    KASSERT(fault_pcb != NULL);
    const uint32_t fault_pid = fault_pcb->pid;
    const uint32_t fault_slot = fault_pcb->slot;
    const uint32_t target_va = proc_user_base(fault_pcb) + PAGING_TEST_USER_FAULT_OFFSET;

    sched_set_keep_zombie(fault_slot, true);

    struct pcb *const sib_pcb = proc_spawn_user(user_hello_image(), 0U);
    if (sib_pcb == NULL) {
        if (proc_apply_event(fault_pcb, PROC_EV_KILL) == 0) {
            sched_set_keep_zombie(fault_slot, false);
            proc_free(fault_pcb);
        }
        PANIC("exp13_pf %s: sibling spawn failed", label);
    }
    const uint32_t sib_pid = sib_pcb->pid;
    const uint32_t sib_slot = sib_pcb->slot;
    KASSERT((sib_pid != fault_pid) && (sib_slot != fault_slot));
    KASSERT((fault_pcb->state == (uint32_t)PROC_READY) &&
            (sib_pcb->state == (uint32_t)PROC_READY));
    kprintf("exp13_pf %s runnable: fault=(pid=%u,slot=%u) sib=(pid=%u,slot=%u)\n",
            label, (unsigned int)fault_pid, (unsigned int)fault_slot,
            (unsigned int)sib_pid, (unsigned int)sib_slot);

    pte_t orig_pte = 0U;
    pte_t mod_pte = 0U;
    KASSERT(paging_test_modify_pte(target_va, clear_flags, 0U, &orig_pte, &mod_pte) == 0);
    KASSERT((orig_pte & PTE_P) != 0U);
    KASSERT((mod_pte & clear_flags) == 0U);

    pf_test_reset_telemetry();
    sched_run();

    /* Never query exit status or fault telemetry on a non-zombie path. */
    const volatile struct pcb *const vfault = fault_pcb;
    if ((vfault->magic != PCB_MAGIC) ||
        (vfault->pid != fault_pid) ||
        (vfault->state != (uint32_t)PROC_ZOMBIE)) {
        PANIC("exp13_pf %s: unexpected non-zombie fault state=%u pid=%u",
              label, (unsigned int)vfault->state, (unsigned int)vfault->pid);
    }

    const volatile struct pcb *const vsib = sib_pcb;
    if ((vsib->magic != 0U) || (vsib->state != (uint32_t)PROC_UNUSED)) {
        PANIC("exp13_pf %s: sibling did not complete/reap in sched_run (state=%u)",
              label, (unsigned int)vsib->state);
    }

    int fault_status = -1;
    int sib_status = -1;
    KASSERT(sched_take_exit_status(fault_pid, &fault_status));
    KASSERT(fault_status == USER_STATUS_FAULT(EXP13_PF_VECTOR));
    KASSERT(sched_take_exit_status(sib_pid, &sib_status));
    KASSERT(sib_status == 0);

    struct pf_test_telemetry tel;
    KASSERT(pf_test_get_user_telemetry(&tel));
    KASSERT(tel.valid && tel.is_user && !tel.recovered && (tel.count == 1U));
    KASSERT((tel.pid == fault_pid) && (tel.slot == fault_slot));
    KASSERT((tel.cr2 == target_va) && (tel.error_code == expected_err));

    /* Restore and verify PTE before clearing pin; retain pin on failure. */
    pte_t rb_pte = 0U;
    if ((paging_test_restore_pte(target_va, orig_pte) != 0) ||
        (paging_test_read_pte(target_va, &rb_pte) != 0) ||
        (rb_pte != orig_pte)) {
        PANIC("exp13_pf %s: PTE restore/readback failed (va=0x%08x)",
              label, (unsigned int)target_va);
    }

    sched_set_keep_zombie(fault_slot, false);
    proc_free(fault_pcb);
    KASSERT(proc_slot(fault_slot)->state == (uint32_t)PROC_UNUSED);
    KASSERT(proc_slot(sib_slot)->state == (uint32_t)PROC_UNUSED);

    kprintf("exp13_pf %s: pid=%u slot=%u cr2=0x%08x err=0x%08x status=0x%04x sib_pid=%u sib_slot=%u sib_status=%d pte=0x%08x->0x%08x->0x%08x ok\n",
            label, (unsigned int)fault_pid, (unsigned int)fault_slot,
            (unsigned int)tel.cr2, (unsigned int)tel.error_code,
            (unsigned int)fault_status, (unsigned int)sib_pid,
            (unsigned int)sib_slot, sib_status, (unsigned int)orig_pte,
            (unsigned int)mod_pte, (unsigned int)rb_pte);
}

#define EXP13_RODATA_WP_SEED   0x524F5750U
#define EXP13_RODATA_WP_POISON 0xDEAD5750U

static const volatile uint32_t s_rodata_wp_probe = EXP13_RODATA_WP_SEED;

static void exp13_run_rodata_wp_probe(void)
{
    const uint32_t rodata_va = (uint32_t)(uintptr_t)&s_rodata_wp_probe;
    const uint32_t rodata_start = (uint32_t)(uintptr_t)kernel_rodata_start;
    const uint32_t rodata_end = (uint32_t)(uintptr_t)kernel_rodata_end;
    KASSERT((hal_read_cr0() & (CR0_PG | CR0_WP)) == (CR0_PG | CR0_WP));
    KASSERT((rodata_va >= rodata_start) && (rodata_va < rodata_end));
    KASSERT(s_rodata_wp_probe == EXP13_RODATA_WP_SEED);

    pf_test_reset_telemetry();
    pf_test_arm_ring0_wp(rodata_va);
    wp_probe_write((volatile uint32_t *)(uintptr_t)&s_rodata_wp_probe,
                   EXP13_RODATA_WP_POISON);
    pf_test_disarm_ring0_wp();

    struct pf_test_telemetry tel;
    KASSERT(pf_test_get_ring0_telemetry(&tel));
    KASSERT(tel.valid && !tel.is_user && tel.recovered && (tel.count == 1U));
    KASSERT(tel.cr2 == rodata_va);
    KASSERT(tel.eip == (uint32_t)(uintptr_t)wp_probe_fault_site);
    KASSERT(tel.error_code == EXP13_PF_ERR_R0_WP);
    KASSERT(s_rodata_wp_probe == EXP13_RODATA_WP_SEED);

    kprintf("exp13_pf rodata_wp: cr2=0x%08x eip=0x%08x err=0x%08x recovered=1 val=0x%08x ok\n",
            (unsigned int)tel.cr2, (unsigned int)tel.eip,
            (unsigned int)tel.error_code, (unsigned int)s_rodata_wp_probe);
}

void run_exp13_pf_suite(void)
{
    exp13_verify_allowlist();
    exp13_run_ring0_wp_probe();
    exp13_run_rodata_wp_probe();
    exp13_run_ring3_pf_case("ring3_np", PTE_P, EXP13_PF_ERR_R3_NP);
    exp13_run_ring3_pf_case("ring3_sup", PTE_U, EXP13_PF_ERR_R3_SUP);
    kprintf("exp13_pf: ALL PASS\n");
}
#endif
