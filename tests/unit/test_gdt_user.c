/*
 * Host unit tests for kernel/arch/x86/gdt.c table builder and encoding
 * with ASan/UBSan.
 */

#include <assert.h>
#include <myos/usermode.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/x86/gdt.h"

void gdt_flush(const struct gdt_ptr *gdtr)
{
    (void)gdtr;
}

uint32_t hal_irq_save(void)
{
    return 0U;
}

void hal_irq_restore(uint32_t flags)
{
    (void)flags;
}

int main(void)
{
    struct gdt_desc table[GDT_ENTRIES];
    struct gdt_entry ent;
    uint8_t bytes[8];

    memset(table, 0xAA, sizeof(table));
    gdt_build_table(table, 0x00118800U);

    /* Entry 0: Null */
    assert(table[GDT_INDEX_NULL].base == 0U);
    assert(table[GDT_INDEX_NULL].limit == 0U);
    assert(table[GDT_INDEX_NULL].access == 0U);
    assert(table[GDT_INDEX_NULL].flags == 0U);

    /* Entry 1: Kernel code */
    assert(table[GDT_INDEX_KERNEL_CS].base == 0U);
    assert(table[GDT_INDEX_KERNEL_CS].limit == GDT_FLAT_LIMIT);
    assert(table[GDT_INDEX_KERNEL_CS].access == GDT_ACCESS_KERNEL_CODE);
    assert(table[GDT_INDEX_KERNEL_CS].flags == GDT_FLAGS_32_4K);
    const uint8_t expected_kcode[8] = {
        0xFFU, 0xFFU, 0x00U, 0x00U, 0x00U, 0x9AU, 0xCFU, 0x00U
    };
    gdt_encode_entry(&ent, &table[GDT_INDEX_KERNEL_CS]);
    memcpy(bytes, &ent, sizeof(bytes));
    assert(memcmp(bytes, expected_kcode, sizeof(bytes)) == 0);

    /* Entry 2: Kernel data */
    assert(table[GDT_INDEX_KERNEL_DS].base == 0U);
    assert(table[GDT_INDEX_KERNEL_DS].limit == GDT_FLAT_LIMIT);
    assert(table[GDT_INDEX_KERNEL_DS].access == GDT_ACCESS_KERNEL_DATA);
    assert(table[GDT_INDEX_KERNEL_DS].flags == GDT_FLAGS_32_4K);
    const uint8_t expected_kdata[8] = {
        0xFFU, 0xFFU, 0x00U, 0x00U, 0x00U, 0x92U, 0xCFU, 0x00U
    };
    gdt_encode_entry(&ent, &table[GDT_INDEX_KERNEL_DS]);
    memcpy(bytes, &ent, sizeof(bytes));
    assert(memcmp(bytes, expected_kdata, sizeof(bytes)) == 0);

    /* Entry 3: User code (base=0x00400000, limit=0x000FFFFF, G=0, D=1, DPL=3, access=0xFA) */
    assert(table[GDT_INDEX_USER_CS].base == USER_BASE);
    assert(table[GDT_INDEX_USER_CS].limit == USER_SEG_LIMIT);
    assert(table[GDT_INDEX_USER_CS].access == GDT_ACCESS_USER_CODE);
    assert(table[GDT_INDEX_USER_CS].flags == GDT_FLAGS_32_BYTE);
    const uint8_t expected_ucode[8] = {
        0xFFU, 0xFFU, 0x00U, 0x00U, 0x40U, 0xFAU, 0x4FU, 0x00U
    };
    memset(&ent, 0xAA, sizeof(ent));
    gdt_encode_entry(&ent, &table[GDT_INDEX_USER_CS]);
    memcpy(bytes, &ent, sizeof(bytes));
    assert(memcmp(bytes, expected_ucode, sizeof(bytes)) == 0);

    /* Entry 4: User data (base=0x00400000, limit=0x000FFFFF, G=0, D=1, DPL=3, access=0xF2) */
    assert(table[GDT_INDEX_USER_DS].base == USER_BASE);
    assert(table[GDT_INDEX_USER_DS].limit == USER_SEG_LIMIT);
    assert(table[GDT_INDEX_USER_DS].access == GDT_ACCESS_USER_DATA);
    assert(table[GDT_INDEX_USER_DS].flags == GDT_FLAGS_32_BYTE);
    const uint8_t expected_udata[8] = {
        0xFFU, 0xFFU, 0x00U, 0x00U, 0x40U, 0xF2U, 0x4FU, 0x00U
    };
    memset(&ent, 0xAA, sizeof(ent));
    gdt_encode_entry(&ent, &table[GDT_INDEX_USER_DS]);
    memcpy(bytes, &ent, sizeof(bytes));
    assert(memcmp(bytes, expected_udata, sizeof(bytes)) == 0);

    /* Entry 5: TSS descriptor (base=0x00118800, limit=0x67, access=0x89, flags=0x00) */
    assert(table[GDT_INDEX_TSS].base == 0x00118800U);
    assert(table[GDT_INDEX_TSS].limit == GDT_TSS_LIMIT);
    assert(table[GDT_INDEX_TSS].access == GDT_ACCESS_TSS);
    assert(table[GDT_INDEX_TSS].flags == GDT_FLAGS_TSS);
    const uint8_t expected_tss[8] = {
        0x67U, 0x00U, 0x00U, 0x88U, 0x11U, 0x89U, 0x00U, 0x00U
    };
    memset(&ent, 0xAA, sizeof(ent));
    gdt_encode_entry(&ent, &table[GDT_INDEX_TSS]);
    memcpy(bytes, &ent, sizeof(bytes));
    assert(memcmp(bytes, expected_tss, sizeof(bytes)) == 0);

    /* tss_base == 0 produces a null TSS slot until tss_init() runs */
    gdt_build_table(table, 0U);
    assert(table[GDT_INDEX_TSS].base == 0U);
    assert(table[GDT_INDEX_TSS].limit == 0U);
    assert(table[GDT_INDEX_TSS].access == 0U);
    assert(table[GDT_INDEX_TSS].flags == 0U);

    printf("test_gdt_user: ALL PASS\n");
    return 0;
}
