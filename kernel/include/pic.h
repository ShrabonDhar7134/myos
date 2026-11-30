/*
 * MyOS 8259A PIC Driver Interface
 */

#ifndef MYOS_PIC_H
#define MYOS_PIC_H

#include <stdbool.h>
#include <stdint.h>

#define PIC1_VECTOR_BASE    0x20U
#define PIC2_VECTOR_BASE    0x28U

struct pic_masks {
    uint8_t master;
    uint8_t slave;
};

void pic_init(void);
void pic_send_eoi(uint8_t irq);
bool pic_handle_spurious(uint8_t irq);
struct pic_masks pic_read_masks(void);

#endif /* MYOS_PIC_H */
