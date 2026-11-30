/*
 * MyOS 8254 Programmable Interval Timer (PIT) Driver Interface
 */

#ifndef MYOS_PIT_H
#define MYOS_PIT_H

#include <stdint.h>

#define PIT_IRQ         0U
#define PIT_TARGET_HZ   100U

extern volatile uint32_t g_ticks;

void pit_init(void);
uint32_t pit_ticks(void);

#endif /* MYOS_PIT_H */
