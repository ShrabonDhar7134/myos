/*
 * MyOS Kernel-Owned x86 GDT (6 Entries: Kernel + User Sandbox + TSS)
 *
 * Ref: Intel 64 and IA-32 SDM Vol. 3A, Section 3.4.5 (Segment Descriptors),
 * Section 7.2.2 (TSS Descriptor).
 *
 * Entry 0 (0x00): Null descriptor
 * Entry 1 (0x08): Kernel code (base=0, limit=4 GiB, G=1 D=1 DPL=0, 0x9A)
 * Entry 2 (0x10): Kernel data (base=0, limit=4 GiB, G=1 D=1 DPL=0, 0x92)
 * Entry 3 (0x18, RPL 3 -> 0x1B): User code (base=USER_BASE, limit=0xFFFFF, G=0 D=1 DPL=3, 0xFA)
 * Entry 4 (0x20, RPL 3 -> 0x23): User data (base=USER_BASE, limit=0xFFFFF, G=0 D=1 DPL=3, 0xF2)
 * Entry 5 (0x28): 32-bit Available TSS (populated by gdt_set_tss / tss_init)
 */

#include "arch/x86/gdt.h"
#include <myos/usermode.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(USER_CS == (GDT_USER_CS_BASE | 3U), "USER_CS must be GDT[3] | RPL 3");
_Static_assert(USER_DS == (GDT_USER_DS_BASE | 3U), "USER_DS must be GDT[4] | RPL 3");
_Static_assert(TSS_SELECTOR == GDT_TSS_SEL, "TSS_SELECTOR must match GDT_TSS_SEL");

static struct gdt_entry s_gdt[GDT_ENTRY_COUNT];
static struct gdt_ptr s_gdtr;

void gdt_encode_entry(struct gdt_entry *out, const struct gdt_desc *desc)
{
    if ((out == NULL) || (desc == NULL)) {
        return;
    }
    out->limit_low = (uint16_t)(desc->limit & 0xFFFFU);
    out->base_low = (uint16_t)(desc->base & 0xFFFFU);
    out->base_mid = (uint8_t)((desc->base >> 16U) & 0xFFU);
    out->access = desc->access;
    out->granularity = (uint8_t)((desc->flags & 0xF0U) | ((desc->limit >> 16U) & 0x0FU));
    out->base_high = (uint8_t)((desc->base >> 24U) & 0xFFU);
}

void gdt_set_tss(uint32_t base, uint32_t limit)
{
    const struct gdt_desc tss_desc = {
        .base = base,
        .limit = limit,
        .access = (uint8_t)GDT_ACCESS_TSS,
        .flags = (uint8_t)GDT_FLAGS_TSS
    };
    gdt_encode_entry(&s_gdt[GDT_INDEX_TSS], &tss_desc);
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
    const struct gdt_desc null_desc = {0U, 0U, 0U, 0U};
    const struct gdt_desc kcode_desc = {0U, GDT_FLAT_LIMIT, GDT_ACCESS_KERNEL_CODE, GDT_FLAGS_32_4K};
    const struct gdt_desc kdata_desc = {0U, GDT_FLAT_LIMIT, GDT_ACCESS_KERNEL_DATA, GDT_FLAGS_32_4K};
    const struct gdt_desc ucode_desc = {
        USER_BASE, USER_SEG_LIMIT, GDT_ACCESS_USER_CODE, GDT_FLAGS_32_BYTE
    };
    const struct gdt_desc udata_desc = {
        USER_BASE, USER_SEG_LIMIT, GDT_ACCESS_USER_DATA, GDT_FLAGS_32_BYTE
    };

    gdt_encode_entry(&s_gdt[GDT_INDEX_NULL], &null_desc);
    gdt_encode_entry(&s_gdt[GDT_INDEX_KERNEL_CS], &kcode_desc);
    gdt_encode_entry(&s_gdt[GDT_INDEX_KERNEL_DS], &kdata_desc);
    gdt_encode_entry(&s_gdt[GDT_INDEX_USER_CS], &ucode_desc);
    gdt_encode_entry(&s_gdt[GDT_INDEX_USER_DS], &udata_desc);
    gdt_encode_entry(&s_gdt[GDT_INDEX_TSS], &null_desc);

    s_gdtr.limit = (uint16_t)(sizeof(s_gdt) - 1U);
    s_gdtr.base = (uint32_t)(uintptr_t)&s_gdt[0];

    gdt_load_and_reload(&s_gdtr);
}
