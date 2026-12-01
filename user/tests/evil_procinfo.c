/*
 * Hostile ring-3 test 11: sys_procinfo argument validation, bounds checking,
 * and zero-padding / no-info-leak enforcement.
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/procinfo.h>
#include <myos/procstate.h>
#include <myos/types.h>
#include <myos/usermode.h>
#include <stddef.h>
#include <stdint.h>

#define POISON_BYTE     0xAAU
#define TEST_BUF_BYTES  64U
#define UNKNOWN_PID     9999

static void fill_poison(uint8_t buf[TEST_BUF_BYTES])
{
    for (size_t i = 0U; i < TEST_BUF_BYTES; i++) {
        buf[i] = POISON_BYTE;
    }
}

static int check_all_poison(const uint8_t buf[TEST_BUF_BYTES])
{
    for (size_t i = 0U; i < TEST_BUF_BYTES; i++) {
        if (buf[i] != POISON_BYTE) {
            return 0;
        }
    }
    return 1;
}

static int check_valid_info(const uint8_t raw[TEST_BUF_BYTES],
                            const struct proc_info *info,
                            uint32_t expected_pid)
{
    if (info->pid != expected_pid) {
        return 0;
    }
    if (info->reserved0 != 0U) {
        return 0;
    }
    if (info->state != (uint32_t)PROC_RUNNING) {
        return 0;
    }

    size_t nul_idx = PROC_NAME_LEN;
    for (size_t i = 0U; i < PROC_NAME_LEN; i++) {
        if (info->name[i] == '\0') {
            nul_idx = i;
            break;
        }
    }
    if ((nul_idx == 0U) || (nul_idx >= PROC_NAME_LEN)) {
        return 0;
    }
    for (size_t i = nul_idx; i < PROC_NAME_LEN; i++) {
        if (info->name[i] != '\0') {
            return 0;
        }
    }

    for (size_t i = sizeof(struct proc_info); i < TEST_BUF_BYTES; i++) {
        if (raw[i] != POISON_BYTE) {
            return 0;
        }
    }
    return 1;
}

static __attribute__((noreturn)) void fail_case(uint32_t case_num)
{
    user_puts("user: procinfo fail case ");
    user_put_u32(case_num);
    user_puts("\n");
    sys_exit(1);
}

int main(void)
{
    uint8_t buf[TEST_BUF_BYTES] __attribute__((aligned(4)));
    struct proc_info *const info_ptr = (struct proc_info *)buf;
    const pid_t own_pid = sys_getpid();

    /* (a) Unknown PID -> -ESRCH, buffer untouched */
    fill_poison(buf);
    if ((sys_procinfo(UNKNOWN_PID, info_ptr, sizeof(struct proc_info)) != -ESRCH) ||
        !check_all_poison(buf)) {
        fail_case(1U);
    }

    /* (b) Wrong buf_len (39 and 41) -> -EINVAL, buffer untouched */
    fill_poison(buf);
    if ((sys_procinfo(own_pid, info_ptr, sizeof(struct proc_info) - 1U) != -EINVAL) ||
        !check_all_poison(buf)) {
        fail_case(2U);
    }
    fill_poison(buf);
    if ((sys_procinfo(own_pid, info_ptr, sizeof(struct proc_info) + 1U) != -EINVAL) ||
        !check_all_poison(buf)) {
        fail_case(3U);
    }

    /* (c) NULL destination -> -EFAULT */
    if (sys_procinfo(own_pid, NULL, sizeof(struct proc_info)) != -EFAULT) {
        fail_case(4U);
    }

    /* (d) Out-of-sandbox offset 0x00100000 -> -EFAULT */
    if (sys_procinfo(own_pid,
                     (struct proc_info *)(uintptr_t)USER_SIZE,
                     sizeof(struct proc_info)) != -EFAULT) {
        fail_case(5U);
    }

    /* (e) Straddling offset USER_SIZE - 8 -> -EFAULT */
    if (sys_procinfo(own_pid,
                     (struct proc_info *)(uintptr_t)(USER_SIZE - 8U),
                     sizeof(struct proc_info)) != -EFAULT) {
        fail_case(6U);
    }

    /* (f) Valid pid 0 and own pid: zeroed reserved0, zero tail of name, 40..63 untouched */
    fill_poison(buf);
    if ((sys_procinfo(0, info_ptr, sizeof(struct proc_info)) != 0) ||
        !check_valid_info(buf, info_ptr, 0U)) {
        fail_case(7U);
    }

    fill_poison(buf);
    if ((sys_procinfo(own_pid, info_ptr, sizeof(struct proc_info)) != 0) ||
        !check_valid_info(buf, info_ptr, (uint32_t)own_pid)) {
        fail_case(8U);
    }

    user_puts("user: procinfo hardened\n");
    sys_exit(0);
}
