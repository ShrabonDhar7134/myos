/*
 * Host Unit Test Stubs Interface (kpanic longjmp, kprintf capture, HAL/PIT stubs)
 */

#ifndef MYOS_TESTS_UNIT_STUBS_H
#define MYOS_TESTS_UNIT_STUBS_H

#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>

extern jmp_buf g_test_panic_jmp;
extern bool g_test_panic_armed;
extern bool g_test_panic_hit;
extern char g_test_panic_msg[256];
extern char g_test_kprintf_buf[2048];
extern uint32_t g_test_ticks;
extern uint32_t g_test_cr0;
extern uint32_t g_test_cr3;
extern uint32_t g_test_cr4;
extern bool g_test_irqs_enabled;
extern int g_test_paging_asm_ret;
extern uint32_t g_test_paging_asm_calls;
extern bool g_test_paging_asm_skip_hw_update;
extern uint32_t g_test_paging_post_cr0_mask_clear;
extern uint32_t g_test_paging_post_cr3_xor;
extern uint32_t g_test_paging_post_cr4_or;
extern uint32_t g_test_invlpg_calls;
extern uint32_t g_test_last_invlpg_va;

void test_stubs_reset(void);
void test_stubs_clear_kprintf(void);

#define EXPECT_PANIC(stmt)                                                   \
    do {                                                                     \
        g_test_panic_hit = false;                                            \
        g_test_panic_msg[0] = '\0';                                          \
        g_test_panic_armed = true;                                           \
        if (setjmp(g_test_panic_jmp) == 0) {                                 \
            stmt;                                                            \
            g_test_panic_armed = false;                                      \
            assert(0 && "Expected PANIC did not fire");                      \
        }                                                                    \
        g_test_panic_armed = false;                                          \
        assert(g_test_panic_hit);                                            \
    } while (0)

#endif /* MYOS_TESTS_UNIT_STUBS_H */
