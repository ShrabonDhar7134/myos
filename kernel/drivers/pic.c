/*
 * MyOS 8259A Programmable Interrupt Controller (PIC) Driver
 *
 * Ref: Intel 8259A Programmable Interrupt Controller Datasheet:
 *   - ICW1..ICW4 initialization sequence (cascade on master IRQ2 / slave ID 2)
 *   - Remap master IRQ0..7 -> IDT vectors 0x20..0x27, slave IRQ8..15 -> 0x28..0x2F
 *     to avoid colliding with x86 CPU exceptions 0..31
 *   - OCW3 (0x0B) reads the In-Service Register (ISR) to detect spurious IRQ7/IRQ15
 *   - io_wait() writes to diagnostic port 0x80 (~1 us ISA bus cycle) so legacy
 *     8259A chips finish latching each command/data write before the next one
 */

#include "pic.h"
#include "arch/hal.h"
#include <stdbool.h>
#include <stdint.h>

#define PIC1_CMD            0x20U
#define PIC1_DATA           0x21U
#define PIC2_CMD            0xA0U
#define PIC2_DATA           0xA1U
#define PIC_IO_WAIT_PORT    0x80U

#define PIC_ICW1_INIT       0x10U
#define PIC_ICW1_ICW4       0x01U
#define PIC1_ICW3_CASCADE   0x04U   /* Bit 2: slave PIC attached on IRQ2 */
#define PIC2_ICW3_SLAVE_ID  0x02U   /* Cascade identity 2 */
#define PIC_ICW4_8086       0x01U   /* 8086/88 mode */

#define PIC_MASK_IRQ0_ONLY  0xFEU   /* Unmask IRQ0 (PIT) only, mask IRQ1..IRQ7 */
#define PIC_MASK_ALL        0xFFU   /* Mask all slave IRQs (IRQ8..IRQ15) */

#define PIC_EOI             0x20U
#define PIC_OCW3_READ_ISR   0x0BU
#define PIC_SLAVE_IRQ_BASE  8U
#define PIC_SPURIOUS_MASTER 7U
#define PIC_SPURIOUS_SLAVE  15U
#define PIC_ISR_IRQ7_BIT    0x80U

static void pic_io_wait(void)
{
    /* Port 0x80 is the BIOS POST diagnostic port; writing 0 introduces a ~1 us
     * ISA I/O delay without affecting any active hardware device. */
    hal_outb((uint16_t)PIC_IO_WAIT_PORT, 0U);
}

static uint8_t pic_read_isr(uint16_t cmd_port)
{
    hal_outb(cmd_port, (uint8_t)PIC_OCW3_READ_ISR);
    return hal_inb(cmd_port);
}

void pic_init(void)
{
    /* ICW1: begin initialization sequence expecting ICW4 */
    hal_outb((uint16_t)PIC1_CMD, (uint8_t)(PIC_ICW1_INIT | PIC_ICW1_ICW4));
    pic_io_wait();
    hal_outb((uint16_t)PIC2_CMD, (uint8_t)(PIC_ICW1_INIT | PIC_ICW1_ICW4));
    pic_io_wait();

    /* ICW2: set vector offsets (master=0x20, slave=0x28) */
    hal_outb((uint16_t)PIC1_DATA, (uint8_t)PIC1_VECTOR_BASE);
    pic_io_wait();
    hal_outb((uint16_t)PIC2_DATA, (uint8_t)PIC2_VECTOR_BASE);
    pic_io_wait();

    /* ICW3: configure master/slave cascade wiring via IRQ2 */
    hal_outb((uint16_t)PIC1_DATA, (uint8_t)PIC1_ICW3_CASCADE);
    pic_io_wait();
    hal_outb((uint16_t)PIC2_DATA, (uint8_t)PIC2_ICW3_SLAVE_ID);
    pic_io_wait();

    /* ICW4: 8086/88 mode */
    hal_outb((uint16_t)PIC1_DATA, (uint8_t)PIC_ICW4_8086);
    pic_io_wait();
    hal_outb((uint16_t)PIC2_DATA, (uint8_t)PIC_ICW4_8086);
    pic_io_wait();

    /* OCW1: mask all IRQs except IRQ0 (PIT timer) */
    hal_outb((uint16_t)PIC1_DATA, (uint8_t)PIC_MASK_IRQ0_ONLY);
    pic_io_wait();
    hal_outb((uint16_t)PIC2_DATA, (uint8_t)PIC_MASK_ALL);
    pic_io_wait();
}

void pic_send_eoi(uint8_t irq)
{
    if (irq >= PIC_SLAVE_IRQ_BASE) {
        hal_outb((uint16_t)PIC2_CMD, (uint8_t)PIC_EOI);
    }
    hal_outb((uint16_t)PIC1_CMD, (uint8_t)PIC_EOI);
}

bool pic_handle_spurious(uint8_t irq)
{
    if (irq == PIC_SPURIOUS_MASTER) {
        if ((pic_read_isr((uint16_t)PIC1_CMD) & (uint8_t)PIC_ISR_IRQ7_BIT) == 0U) {
            /* Spurious master IRQ7: do NOT send EOI */
            return true;
        }
    } else if (irq == PIC_SPURIOUS_SLAVE) {
        if ((pic_read_isr((uint16_t)PIC2_CMD) & (uint8_t)PIC_ISR_IRQ7_BIT) == 0U) {
            /* Spurious slave IRQ15: send EOI to master only (cascade IRQ2) */
            hal_outb((uint16_t)PIC1_CMD, (uint8_t)PIC_EOI);
            return true;
        }
    }
    return false;
}

struct pic_masks pic_read_masks(void)
{
    struct pic_masks masks;
    masks.master = hal_inb((uint16_t)PIC1_DATA);
    masks.slave = hal_inb((uint16_t)PIC2_DATA);
    return masks;
}
