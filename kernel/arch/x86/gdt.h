/*
 * MyOS x86 Global Descriptor Table (GDT) Interface
 */

#ifndef MYOS_ARCH_X86_GDT_H
#define MYOS_ARCH_X86_GDT_H

#include <stdint.h>

#define GDT_KERNEL_CS 0x08U
#define GDT_KERNEL_DS 0x10U

struct __attribute__((packed)) gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
};

struct __attribute__((packed)) gdt_ptr {
    uint16_t limit;
    uint32_t base;
};

_Static_assert(sizeof(struct gdt_entry) == 8, "gdt_entry must be 8 bytes");
_Static_assert(sizeof(struct gdt_ptr) == 6, "gdt_ptr must be 6 bytes");

struct gdt_desc {
    uint32_t base;
    uint32_t limit;
    uint8_t  access;
    uint8_t  flags;
};

void gdt_encode_entry(struct gdt_entry *out, const struct gdt_desc *desc);
void gdt_init(void);

#endif /* MYOS_ARCH_X86_GDT_H */
