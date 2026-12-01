/*
 * MyOS 8254 Programmable Interval Timer (PIT) Driver Interface
 */

#ifndef MYOS_PIT_H
#define MYOS_PIT_H

#include <stdbool.h>
#include <stdint.h>

#define PIT_IRQ         0U
#define PIT_TARGET_HZ   100U

extern volatile uint32_t g_ticks;

/* Modular wrap-safe tick comparison: true iff `now` is strictly after `deadline`. */
static inline bool ticks_after(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) > 0;
}

void pit_init(void);
uint32_t pit_ticks(void);

#endif /* MYOS_PIT_H */
