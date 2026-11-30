/*
 * Host unit tests for kernel/arch/x86/gdt.c user & TSS descriptor encoding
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

int main(void)
{
    struct gdt_entry ent;
    uint8_t bytes[8];

    /* User code: base=0x00400000, limit=0x000FFFFF, G=0, D=1, DPL=3, access=0xFA */
    const struct gdt_desc ucode_desc = {
        .base = USER_BASE,
        .limit = USER_SEG_LIMIT,
        .access = (uint8_t)GDT_ACCESS_USER_CODE,
        .flags = (uint8_t)GDT_FLAGS_32_BYTE
    };
    const uint8_t expected_ucode[8] = {
        0xFFU, 0xFFU, 0x00U, 0x00U, 0x40U, 0xFAU, 0x4FU, 0x00U
    };
    memset(&ent, 0xAA, sizeof(ent));
    gdt_encode_entry(&ent, &ucode_desc);
    memcpy(bytes, &ent, sizeof(bytes));
    assert(memcmp(bytes, expected_ucode, sizeof(bytes)) == 0);

    /* User data: base=0x00400000, limit=0x000FFFFF, G=0, D=1, DPL=3, access=0xF2 */
    const struct gdt_desc udata_desc = {
        .base = USER_BASE,
        .limit = USER_SEG_LIMIT,
        .access = (uint8_t)GDT_ACCESS_USER_DATA,
        .flags = (uint8_t)GDT_FLAGS_32_BYTE
    };
    const uint8_t expected_udata[8] = {
        0xFFU, 0xFFU, 0x00U, 0x00U, 0x40U, 0xF2U, 0x4FU, 0x00U
    };
    memset(&ent, 0xAA, sizeof(ent));
    gdt_encode_entry(&ent, &udata_desc);
    memcpy(bytes, &ent, sizeof(bytes));
    assert(memcmp(bytes, expected_udata, sizeof(bytes)) == 0);

    /* Sample TSS descriptor: base=0x00118800, limit=0x67, access=0x89, flags=0x00 */
    const struct gdt_desc tss_desc = {
        .base = 0x00118800U,
        .limit = 0x67U,
        .access = (uint8_t)GDT_ACCESS_TSS,
        .flags = (uint8_t)GDT_FLAGS_TSS
    };
    const uint8_t expected_tss[8] = {
        0x67U, 0x00U, 0x00U, 0x88U, 0x11U, 0x89U, 0x00U, 0x00U
    };
    memset(&ent, 0xAA, sizeof(ent));
    gdt_encode_entry(&ent, &tss_desc);
    memcpy(bytes, &ent, sizeof(bytes));
    assert(memcmp(bytes, expected_tss, sizeof(bytes)) == 0);

    printf("test_gdt_user: ALL PASS\n");
    return 0;
}
