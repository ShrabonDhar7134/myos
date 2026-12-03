/*
 * MyOS x86 CPU Exception Handler & Register Dump
 *
 * Ref: Intel 64 and IA-32 Architectures Software Developer's Manual, Vol. 3A:
 *   - Table 6-1: Protected-Mode Exceptions and Interrupts (vectors 0..31)
 *   - Figure 6-7: Error Code format (#GP/#TS/#NP/#SS selector decoding)
 *   - Section 4.7 / Figure 4-12: Page-Fault Error Code (#PF) & CR2
 *
 * Known limitation (Experiment 5a):
 *   #DF (vector 8, Double Fault) executes on the current kernel stack. A
 *   kernel stack overflow will therefore triple-fault. This will be addressed
 *   in the hardening phase with guard pages and a task gate / separate TSS.
 */

#include "exception.h"
#include "arch/hal.h"
#include "arch/x86/trapframe.h"
#include "core/pcb.h"
#include "kprintf.h"
#include "vga.h"
#include <myos/usermode.h>
#ifdef TEST_BUILD
#include <stdbool.h>
#include <stddef.h>
#endif
#include <stdint.h>

#define EXCEPTION_VECTOR_COUNT 32U
#define VECTOR_NMI             2U
#define VECTOR_GP              13U
#define VECTOR_PF              14U

#define GP_ERR_EXT_MASK        0x0001U
#define GP_ERR_IDT_MASK        0x0002U
#define GP_ERR_TI_MASK         0x0004U
#define GP_ERR_INDEX_SHIFT     3U
#define GP_ERR_INDEX_MASK      0x1FFFU

#define PF_ERR_PRESENT         0x0001U
#define PF_ERR_WRITE           0x0002U
#define PF_ERR_USER            0x0004U
#define PF_ERR_RSVD            0x0008U
#define PF_ERR_FETCH           0x0010U

static const char *const s_exception_names[EXCEPTION_VECTOR_COUNT] = {
    "#DE Divide Error",
    "#DB Debug Exception",
    "NMI Interrupt",
    "#BP Breakpoint",
    "#OF Overflow",
    "#BR BOUND Range Exceeded",
    "#UD Invalid Opcode",
    "#NM Device Not Available",
    "#DF Double Fault",
    "Coprocessor Segment Overrun",
    "#TS Invalid TSS",
    "#NP Segment Not Present",
    "#SS Stack-Segment Fault",
    "#GP General Protection",
    "#PF Page Fault",
    "Reserved",
    "#MF x87 FPU Floating-Point Error",
    "#AC Alignment Check",
    "#MC Machine Check",
    "#XM SIMD Floating-Point Exception",
    "#VE Virtualization Exception",
    "#CP Control Protection Exception",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "#SX Security Exception",
    "Reserved"
};

static uint32_t read_cr0(void)
{
    uint32_t val = 0U;
    __asm__ volatile("movl %%cr0, %0" : "=r"(val));
    return val;
}

static uint32_t read_cr2(void)
{
    uint32_t val = 0U;
    __asm__ volatile("movl %%cr2, %0" : "=r"(val));
    return val;
}

static uint32_t read_cr3(void)
{
    uint32_t val = 0U;
    __asm__ volatile("movl %%cr3, %0" : "=r"(val));
    return val;
}

static uint32_t read_cr4(void)
{
    uint32_t val = 0U;
    __asm__ volatile("movl %%cr4, %0" : "=r"(val));
    return val;
}

static void print_gp_decode(uint32_t err)
{
    const uint32_t index = (err >> GP_ERR_INDEX_SHIFT) & GP_ERR_INDEX_MASK;
    const uint32_t ext = err & GP_ERR_EXT_MASK;
    const char *table = "GDT";

    if ((err & GP_ERR_IDT_MASK) != 0U) {
        table = "IDT";
    } else if ((err & GP_ERR_TI_MASK) != 0U) {
        table = "LDT";
    }

    kprintf("#GP decode: index=0x%04x table=%s ext=%u\n",
            (unsigned int)index, table, (unsigned int)ext);
}

static void print_pf_decode(const struct trapframe *tf, uint32_t cr2)
{
    const uint32_t err = tf->error_code;
    const unsigned int present = ((err & PF_ERR_PRESENT) != 0U) ? 1U : 0U;
    const unsigned int write = ((err & PF_ERR_WRITE) != 0U) ? 1U : 0U;
    const unsigned int user = ((err & PF_ERR_USER) != 0U) ? 1U : 0U;
    const unsigned int rsvd = ((err & PF_ERR_RSVD) != 0U) ? 1U : 0U;
    const unsigned int fetch = ((err & PF_ERR_FETCH) != 0U) ? 1U : 0U;

    kprintf("#PF decode: cr2=0x%08x present=%u write=%u user=%u reserved=%u fetch=%u\n",
            (unsigned int)cr2, present, write, user, rsvd, fetch);
}

static void print_registers(const struct trapframe *tf, uint32_t cr2)
{
    kprintf("EAX=0x%08x EBX=0x%08x ECX=0x%08x EDX=0x%08x\n",
            (unsigned int)tf->eax, (unsigned int)tf->ebx,
            (unsigned int)tf->ecx, (unsigned int)tf->edx);
    kprintf("ESI=0x%08x EDI=0x%08x EBP=0x%08x ESP=0x%08x\n",
            (unsigned int)tf->esi, (unsigned int)tf->edi,
            (unsigned int)tf->ebp, (unsigned int)tf->esp_dummy);
    kprintf("EIP=0x%08x CS=0x%08x EFLAGS=0x%08x\n",
            (unsigned int)tf->eip, (unsigned int)(tf->cs & 0xFFFFU),
            (unsigned int)tf->eflags);
    kprintf("DS=0x%08x ES=0x%08x FS=0x%08x GS=0x%08x\n",
            (unsigned int)(tf->ds & 0xFFFFU), (unsigned int)(tf->es & 0xFFFFU),
            (unsigned int)(tf->fs & 0xFFFFU), (unsigned int)(tf->gs & 0xFFFFU));
    kprintf("CR0=0x%08x CR2=0x%08x CR3=0x%08x CR4=0x%08x\n",
            (unsigned int)read_cr0(), (unsigned int)cr2,
            (unsigned int)read_cr3(), (unsigned int)read_cr4());
}

#ifdef TEST_BUILD
extern void wp_probe_fault_site(void);
extern void wp_probe_resume_site(void);

static bool s_wp_armed = false;
static uint32_t s_wp_expected_cr2 = 0U;
static struct pf_test_telemetry s_ring0_pf_tel;
static struct pf_test_telemetry s_user_pf_tel;

void pf_test_reset_telemetry(void)
{
    s_wp_armed = false;
    s_wp_expected_cr2 = 0U;
    s_ring0_pf_tel = (struct pf_test_telemetry){0};
    s_user_pf_tel = (struct pf_test_telemetry){0};
}

void pf_test_arm_ring0_wp(uint32_t expected_cr2)
{
    s_wp_expected_cr2 = expected_cr2;
    s_wp_armed = true;
}

void pf_test_disarm_ring0_wp(void)
{
    s_wp_armed = false;
    s_wp_expected_cr2 = 0U;
}

bool pf_test_get_ring0_telemetry(struct pf_test_telemetry *out)
{
    if ((out == NULL) || !s_ring0_pf_tel.valid) {
        return false;
    }
    *out = s_ring0_pf_tel;
    return true;
}

bool pf_test_get_user_telemetry(struct pf_test_telemetry *out)
{
    if ((out == NULL) || !s_user_pf_tel.valid) {
        return false;
    }
    *out = s_user_pf_tel;
    return true;
}

static bool pf_test_try_recover_ring0_wp(const struct trapframe *tf, uint32_t cr2)
{
    if (!s_wp_armed) {
        return false;
    }
    if ((cr2 != s_wp_expected_cr2) ||
        (tf->eip != (uint32_t)(uintptr_t)wp_probe_fault_site) ||
        (tf->error_code != (PF_ERR_PRESENT | PF_ERR_WRITE))) {
        return false;
    }

    s_wp_armed = false;
    s_ring0_pf_tel.valid = true;
    s_ring0_pf_tel.is_user = false;
    s_ring0_pf_tel.recovered = true;
    s_ring0_pf_tel.count++;
    s_ring0_pf_tel.pid = 0U;
    s_ring0_pf_tel.slot = 0U;
    s_ring0_pf_tel.cr2 = cr2;
    s_ring0_pf_tel.error_code = tf->error_code;
    s_ring0_pf_tel.eip = tf->eip;

    ((struct trapframe *)(uintptr_t)tf)->eip = (uint32_t)(uintptr_t)wp_probe_resume_site;
    return true;
}

static void pf_test_record_user_fault(const struct trapframe *tf, uint32_t cr2)
{
    const struct pcb *const cur = proc_current();
    s_user_pf_tel.valid = true;
    s_user_pf_tel.is_user = true;
    s_user_pf_tel.recovered = false;
    s_user_pf_tel.count++;
    s_user_pf_tel.pid = (cur != NULL) ? cur->pid : 0U;
    s_user_pf_tel.slot = (cur != NULL) ? cur->slot : 0U;
    s_user_pf_tel.cr2 = cr2;
    s_user_pf_tel.error_code = tf->error_code;
    s_user_pf_tel.eip = tf->eip;
}
#endif /* TEST_BUILD */

void exception_handler(const struct trapframe *tf)
{
    const uint32_t vec = tf->vector;
    const char *name = (vec < EXCEPTION_VECTOR_COUNT) ? s_exception_names[vec] : "Unknown";

    /* NMI (vector 2) is a hardware event, never a user fault: ignore and iret from any ring. */
    if (vec == VECTOR_NMI) {
        kprintf("NMI received (ignored)\n");
        return;
    }

    if ((tf->cs & 3U) == 3U) {
#ifdef TEST_BUILD
        if (vec == VECTOR_PF) {
            pf_test_record_user_fault(tf, read_cr2());
        }
#endif
        kprintf("USER FAULT: vector %u (%s) err=0x%08x eip=0x%08x\n",
                (unsigned int)vec, name,
                (unsigned int)tf->error_code,
                (unsigned int)tf->eip);
        proc_exit_current(user_status_encode_fault(vec));
    }

    const uint32_t cr2 = read_cr2();

#ifdef TEST_BUILD
    if ((vec == VECTOR_PF) && pf_test_try_recover_ring0_wp(tf, cr2)) {
        return;
    }
#endif

    hal_vga_set_color((uint8_t)VGA_COLOR_WHITE, (uint8_t)VGA_COLOR_RED);
    kprintf("*** CPU EXCEPTION ***\n");
    kprintf("Vector: %u (%s)\n", (unsigned int)vec, name);
    kprintf("Error code: 0x%08x\n", (unsigned int)tf->error_code);

    if (vec == VECTOR_GP) {
        print_gp_decode(tf->error_code);
    } else if (vec == VECTOR_PF) {
        print_pf_decode(tf, cr2);
    }

    print_registers(tf, cr2);
    kprintf("System halted.\n");

#ifdef TEST_BUILD
    ktest_exit((uint8_t)KTEST_EXIT_FAIL);
#endif
    hal_halt();
}
