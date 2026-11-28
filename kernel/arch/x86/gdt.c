/*
 * MyOS Kernel-Owned x86 GDT (Flat 32-bit Model)
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 3.4.5 (Segment Descriptors).
 * The kernel installs its own GDT rather than relying on Stage 2's GDT,
 * because low memory around 0x7E00 will be reclaimed later.
 */

#include "arch/x86/gdt.h"
#include <stdint.h>

#define GDT_ENTRY_COUNT   3U
#define GDT_FLAT_LIMIT    0x000FFFFFU
#define GDT_ACCESS_CODE   0x9AU  /* P=1 DPL=0 S=1 Type=1010 (exec/read) */
#define GDT_ACCESS_DATA   0x92U  /* P=1 DPL=0 S=1 Type=0010 (read/write) */
#define GDT_FLAGS_32_4K   0xC0U  /* G=1 (4 KiB), D/B=1 (32-bit), L=0, AVL=0 */

static struct gdt_entry s_gdt[GDT_ENTRY_COUNT];
static struct gdt_ptr s_gdtr;

void gdt_encode_entry(struct gdt_entry *out, uint32_t base, uint32_t limit,
                      uint8_t access, uint8_t flags)
{
    out->limit_low = (uint16_t)(limit & 0xFFFFU);
    out->base_low = (uint16_t)(base & 0xFFFFU);
    out->base_mid = (uint8_t)((base >> 16U) & 0xFFU);
    out->access = access;
    out->granularity = (uint8_t)((flags & 0xF0U) | ((limit >> 16U) & 0x0FU));
    out->base_high = (uint8_t)((base >> 24U) & 0xFFU);
}

static void gdt_load_and_reload(const struct gdt_ptr *gdtr)
{
    __asm__ volatile(
        "lgdt (%0)\n\t"
        "movw %1, %%ax\n\t"
        "movw %%ax, %%ds\n\t"
        "movw %%ax, %%es\n\t"
        "movw %%ax, %%fs\n\t"
        "movw %%ax, %%gs\n\t"
        "movw %%ax, %%ss\n\t"
        "ljmp %2, $1f\n\t"
        "1:\n\t"
        :
        : "r"(gdtr), "i"(GDT_KERNEL_DS), "i"(GDT_KERNEL_CS)
        : "eax", "memory");
}

void gdt_init(void)
{
    gdt_encode_entry(&s_gdt[0], 0U, 0U, 0U, 0U);
    gdt_encode_entry(&s_gdt[1], 0U, GDT_FLAT_LIMIT, GDT_ACCESS_CODE, GDT_FLAGS_32_4K);
    gdt_encode_entry(&s_gdt[2], 0U, GDT_FLAT_LIMIT, GDT_ACCESS_DATA, GDT_FLAGS_32_4K);

    s_gdtr.limit = (uint16_t)(sizeof(s_gdt) - 1U);
    s_gdtr.base = (uint32_t)(uintptr_t)&s_gdt[0];

    gdt_load_and_reload(&s_gdtr);
}
