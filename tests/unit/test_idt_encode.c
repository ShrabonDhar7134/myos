/*
 * Host unit tests for kernel/arch/x86/idt.c gate encoding with ASan/UBSan.
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "arch/x86/gdt.h"
#include "arch/x86/idt.h"

/* Satisfy extern symbols referenced by idt_init() in idt.c */
const uint32_t isr_stub_table[IDT_STUB_COUNT] = {0};
const uint32_t isr_stub_syscall_addr = 0U;

int main(void)
{
    struct idt_entry gate;
    uint8_t bytes[8];

    /* Sample vector 0x80 interrupt gate, DPL 3, selector 0x08, offset 0x00101234 */
    const struct idt_gate_desc syscall_desc = {
        .offset = 0x00101234U,
        .selector = (uint16_t)GDT_KERNEL_CS,
        .type_attr = (uint8_t)IDT_ATTR_INT_DPL3
    };
    const uint8_t expected_0x80[8] = {
        0x34U, 0x12U, 0x08U, 0x00U, 0x00U, 0xEEU, 0x10U, 0x00U
    };

    memset(&gate, 0xAA, sizeof(gate));
    idt_encode_gate(&gate, &syscall_desc);
    memcpy(bytes, &gate, sizeof(bytes));

    printf("vec 0x80 gate bytes: %02X %02X %02X %02X %02X %02X %02X %02X\n",
           bytes[0], bytes[1], bytes[2], bytes[3],
           bytes[4], bytes[5], bytes[6], bytes[7]);
    assert(memcmp(bytes, expected_0x80, sizeof(bytes)) == 0);

    /* DPL 0 interrupt gate check */
    const struct idt_gate_desc irq_desc = {
        .offset = 0xDEADBEEFU,
        .selector = (uint16_t)GDT_KERNEL_CS,
        .type_attr = (uint8_t)IDT_ATTR_INT_DPL0
    };
    const uint8_t expected_dpl0[8] = {
        0xEFU, 0xBEU, 0x08U, 0x00U, 0x00U, 0x8EU, 0xADU, 0xDEU
    };
    idt_encode_gate(&gate, &irq_desc);
    memcpy(bytes, &gate, sizeof(bytes));
    assert(memcmp(bytes, expected_dpl0, sizeof(bytes)) == 0);

    printf("test_idt_encode: ALL PASS\n");
    return 0;
}
