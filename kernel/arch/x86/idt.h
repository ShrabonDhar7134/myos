/*
 * MyOS x86 Interrupt Descriptor Table (IDT) Interface
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 6.11 (IDT Descriptors).
 */

#ifndef MYOS_ARCH_X86_IDT_H
#define MYOS_ARCH_X86_IDT_H

#include <stdint.h>

#define IDT_NUM_ENTRIES     256U
#define IDT_STUB_COUNT      48U

/* Gate type_attr byte = (P << 7) | (DPL << 5) | (0 << 4) | GateType */
#define IDT_GATE_INT32      0x0EU   /* 32-bit interrupt gate (clears IF on entry) */
#define IDT_ATTR_INT_DPL0   0x8EU   /* P=1, DPL=0, S=0, Type=0xE */
#define IDT_ATTR_INT_DPL3   0xEEU   /* P=1, DPL=3, S=0, Type=0xE */
#define IDT_FLAG_PRESENT    0x80U

struct __attribute__((packed)) idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  zero;
    uint8_t  type_attr;
    uint16_t offset_high;
};

struct __attribute__((packed)) idt_ptr {
    uint16_t limit;
    uint32_t base;
};

_Static_assert(sizeof(struct idt_entry) == 8, "idt_entry must be 8 bytes");
_Static_assert(sizeof(struct idt_ptr) == 6, "idt_ptr must be 6 bytes");

struct idt_gate_desc {
    uint32_t offset;
    uint16_t selector;
    uint8_t  type_attr;
};

void idt_encode_gate(struct idt_entry *out, const struct idt_gate_desc *desc);
uint32_t idt_init(void);

#endif /* MYOS_ARCH_X86_IDT_H */
