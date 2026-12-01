/*
 * MyOS x86 Global Descriptor Table (GDT) Interface
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 3.4.5 (Segment Descriptors)
 * and Section 7.2.2 (TSS Descriptor).
 */

#ifndef MYOS_ARCH_X86_GDT_H
#define MYOS_ARCH_X86_GDT_H

#ifndef __ASSEMBLER__
#include <stdint.h>
#endif

#define GDT_ENTRIES            6U
#define GDT_ENTRY_COUNT        GDT_ENTRIES

#define GDT_KERNEL_CS          0x08U
#define GDT_KERNEL_DS          0x10U
#define GDT_USER_CS_BASE       0x18U
#define GDT_USER_DS_BASE       0x20U
#define GDT_TSS_SEL            0x28U

#define GDT_INDEX_NULL         0U
#define GDT_INDEX_KERNEL_CS    1U
#define GDT_INDEX_KERNEL_DS    2U
#define GDT_INDEX_USER_CS      3U
#define GDT_INDEX_USER_DS      4U
#define GDT_INDEX_TSS          5U

#define GDT_FLAT_LIMIT         0x000FFFFFU
#define GDT_ACCESS_KERNEL_CODE 0x9AU  /* P=1 DPL=0 S=1 Type=1010 (exec/read) */
#define GDT_ACCESS_KERNEL_DATA 0x92U  /* P=1 DPL=0 S=1 Type=0010 (read/write) */
#define GDT_ACCESS_USER_CODE   0xFAU  /* P=1 DPL=3 S=1 Type=1010 (exec/read) */
#define GDT_ACCESS_USER_DATA   0xF2U  /* P=1 DPL=3 S=1 Type=0010 (read/write) */
#define GDT_ACCESS_TSS         0x89U  /* P=1 DPL=0 S=0 Type=1001 (32-bit Available TSS) */

#define GDT_FLAGS_32_4K        0xC0U  /* G=1 (4 KiB), D/B=1 (32-bit), L=0, AVL=0 */
#define GDT_FLAGS_32_BYTE      0x40U  /* G=0 (byte),  D/B=1 (32-bit), L=0, AVL=0 */
#define GDT_FLAGS_TSS          0x00U  /* G=0 (byte),  0, 0, AVL=0 */
#define GDT_TSS_LIMIT          0x67U  /* sizeof(struct tss) - 1 = 103 */

#ifndef __ASSEMBLER__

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
void gdt_build_table(struct gdt_desc out[GDT_ENTRIES], uint32_t tss_base);
void gdt_set_tss(uint32_t base, uint32_t limit);
void gdt_set_user_base(uint32_t base);
void gdt_flush(const struct gdt_ptr *gdtr);
void gdt_init(void);

#endif /* __ASSEMBLER__ */

#endif /* MYOS_ARCH_X86_GDT_H */
