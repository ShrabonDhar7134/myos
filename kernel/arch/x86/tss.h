/*
 * MyOS x86 Task State Segment (TSS) Interface
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 7.2.1 (Task-State Segment)
 * and Section 7.2.2 (TSS Descriptor).
 */

#ifndef MYOS_ARCH_X86_TSS_H
#define MYOS_ARCH_X86_TSS_H

#include <stddef.h>
#include <stdint.h>

#define TSS_KERNEL_STACK_SIZE 8192U

struct __attribute__((packed)) tss {
    uint32_t prev_tss;
    uint32_t esp0;
    uint32_t ss0;
    uint32_t esp1;
    uint32_t ss1;
    uint32_t esp2;
    uint32_t ss2;
    uint32_t cr3;
    uint32_t eip;
    uint32_t eflags;
    uint32_t eax;
    uint32_t ecx;
    uint32_t edx;
    uint32_t ebx;
    uint32_t esp;
    uint32_t ebp;
    uint32_t esi;
    uint32_t edi;
    uint32_t es;
    uint32_t cs;
    uint32_t ss;
    uint32_t ds;
    uint32_t fs;
    uint32_t gs;
    uint32_t ldt;
    uint16_t trap;
    uint16_t iomap_base;
};

_Static_assert(sizeof(struct tss) == 104, "struct tss must be 104 bytes");
_Static_assert(offsetof(struct tss, esp0) == 4, "tss.esp0 offset must be 4");
_Static_assert(offsetof(struct tss, ss0) == 8, "tss.ss0 offset must be 8");
_Static_assert(offsetof(struct tss, iomap_base) == 102, "tss.iomap_base offset must be 102");

extern uint8_t tss_kernel_stack[TSS_KERNEL_STACK_SIZE];

void tss_init(void);
void tss_set_kernel_stack(uint32_t esp0);
uint32_t tss_kernel_stack_top(void);

#endif /* MYOS_ARCH_X86_TSS_H */
