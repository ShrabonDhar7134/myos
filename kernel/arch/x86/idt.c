/*
 * MyOS x86 Interrupt Descriptor Table (IDT) Setup
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 6.10 & 6.11:
 *   - 256 8-byte gate descriptors (limit = 256 * 8 - 1 = 0x7FF).
 *   - Vectors 0..47 use 32-bit interrupt gates (type 0xE, DPL=0).
 *   - Vector 0x80 uses a 32-bit interrupt gate with DPL=3 so ring 3 user code
 *     (Exp 5b) can invoke int $0x80; DPL=3 does not weaken ring 0 traps, and
 *     an interrupt gate automatically clears EFLAGS.IF on entry so nested
 *     interrupts do not race during kernel entry.
 */

#include "arch/x86/idt.h"
#include "arch/x86/gdt.h"
#include "arch/x86/trapframe.h"
#include <myos/syscall.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(TF_KERNEL_DS == GDT_KERNEL_DS, "TF_KERNEL_DS must match GDT_KERNEL_DS");

extern const uint32_t isr_stub_table[IDT_STUB_COUNT];
extern const uint32_t isr_stub_syscall_addr;

static struct idt_entry s_idt[IDT_NUM_ENTRIES];
static struct idt_ptr s_idtr;

void idt_encode_gate(struct idt_entry *out, const struct idt_gate_desc *desc)
{
    if ((out == NULL) || (desc == NULL)) {
        return;
    }
    out->offset_low = (uint16_t)(desc->offset & 0xFFFFU);
    out->selector = desc->selector;
    out->zero = 0U;
    out->type_attr = desc->type_attr;
    out->offset_high = (uint16_t)((desc->offset >> 16U) & 0xFFFFU);
}

static void idt_load(const struct idt_ptr *idtr)
{
    __asm__ volatile("lidt (%0)" : : "r"(idtr) : "memory");
}

uint32_t idt_init(void)
{
    uint32_t present_count = 0U;

    for (uint32_t i = 0U; i < IDT_NUM_ENTRIES; i++) {
        const struct idt_gate_desc empty = {0U, 0U, 0U};
        idt_encode_gate(&s_idt[i], &empty);
    }

    for (uint32_t vec = 0U; vec < IDT_STUB_COUNT; vec++) {
        const struct idt_gate_desc gate = {
            .offset = isr_stub_table[vec],
            .selector = (uint16_t)GDT_KERNEL_CS,
            .type_attr = (uint8_t)IDT_ATTR_INT_DPL0
        };
        idt_encode_gate(&s_idt[vec], &gate);
    }

    const struct idt_gate_desc syscall_gate = {
        .offset = isr_stub_syscall_addr,
        .selector = (uint16_t)GDT_KERNEL_CS,
        .type_attr = (uint8_t)IDT_ATTR_INT_DPL3
    };
    idt_encode_gate(&s_idt[SYSCALL_VECTOR], &syscall_gate);

    for (uint32_t i = 0U; i < IDT_NUM_ENTRIES; i++) {
        if ((s_idt[i].type_attr & (uint8_t)IDT_FLAG_PRESENT) != 0U) {
            present_count++;
        }
    }

    s_idtr.limit = (uint16_t)(sizeof(s_idt) - 1U);
    s_idtr.base = (uint32_t)(uintptr_t)&s_idt[0];
    idt_load(&s_idtr);

    return present_count;
}
