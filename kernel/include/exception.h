/*
 * MyOS CPU Exception Handler Interface
 */

#ifndef MYOS_EXCEPTION_H
#define MYOS_EXCEPTION_H

#include "arch/x86/trapframe.h"
#ifdef TEST_BUILD
#include <stdbool.h>
#include <stdint.h>
#endif

void exception_handler(const struct trapframe *tf);

#ifdef TEST_BUILD
struct pf_test_telemetry {
    bool valid;
    bool is_user;
    bool recovered;
    uint32_t count;
    uint32_t pid;
    uint32_t slot;
    uint32_t cr2;
    uint32_t error_code;
    uint32_t eip;
};

void pf_test_reset_telemetry(void);
void pf_test_arm_ring0_wp(uint32_t expected_cr2);
void pf_test_disarm_ring0_wp(void);
bool pf_test_get_ring0_telemetry(struct pf_test_telemetry *out);
bool pf_test_get_user_telemetry(struct pf_test_telemetry *out);
#endif

#endif /* MYOS_EXCEPTION_H */
