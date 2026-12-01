/*
 * MyOS x86 Task State Segment (TSS) Setup
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 7.2.1 (Task-State Segment)
 * and Vol. 3A, Section 19.5.2 (I/O Permission Bit Map):
 *   - On any privilege-changing trap/interrupt/syscall (ring 3 -> ring 0),
 *     the CPU loads SS:ESP from TSS.ss0:TSS.esp0 before pushing the user
 *     SS/ESP/EFLAGS/CS/EIP hardware frame.
 *   - Setting iomap_base = sizeof(struct tss) (104, beyond the 103-byte
 *     TSS segment limit) denies ring-3 code access to all I/O ports
 *     (in/out instructions at CPL=3 > IOPL=0 trigger #GP(0)).
 */

#include "arch/x86/tss.h"
#include "arch/x86/gdt.h"
#include "kstring.h"
#include <myos/usermode.h>
#include <stdint.h>

_Static_assert((sizeof(struct tss) - 1U) == GDT_TSS_LIMIT, "GDT_TSS_LIMIT must match struct tss");

uint8_t tss_kernel_stack[TSS_KERNEL_STACK_SIZE] __attribute__((aligned(16)));
static struct tss s_tss __attribute__((aligned(16)));

static void tss_load_tr(uint16_t selector)
{
    __asm__ volatile("ltr %0" : : "r"(selector) : "memory");
}

uint32_t tss_kernel_stack_top(void)
{
    return (uint32_t)(uintptr_t)&tss_kernel_stack[TSS_KERNEL_STACK_SIZE];
}

void tss_set_kernel_stack(uint32_t esp0)
{
    s_tss.esp0 = esp0;
}

void tss_init(void)
{
    (void)kmemset(&s_tss, (struct kmem_fill){.byte = 0U, .len = sizeof(s_tss)});

    s_tss.ss0 = (uint32_t)GDT_KERNEL_DS;
    s_tss.esp0 = tss_kernel_stack_top();
    s_tss.iomap_base = (uint16_t)sizeof(struct tss);

    gdt_set_tss((uint32_t)(uintptr_t)&s_tss, (uint32_t)(sizeof(struct tss) - 1U));
    tss_load_tr((uint16_t)TSS_SELECTOR);
}
