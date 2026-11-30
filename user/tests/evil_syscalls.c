/*
 * Hostile ring-3 test 10: bad syscall arguments rejected with exact -errno
 */

#include "myos.h"
#include <myos/errno.h> /* NOLINT(misc-include-cleaner) -- freestanding <myos/errno.h> provides errno macros instead of hosted <errno.h> */
#include <myos/syscall.h>
#include <myos/usermode.h>
#include <stddef.h>
#include <stdint.h>

#define BAD_FD          7U
#define WRAP_ADDR       0xFFFFFFF0U
#define WRAP_LEN        0x20U
#define LEN_TOO_LONG    (MAX_WRITE_LEN + 1U)

struct bad_syscall_case {
    uint32_t num;
    uint32_t a1;
    uint32_t a2;
    uint32_t a3;
    int32_t expected;
};

int main(void)
{
    static const char sample[] = "test";
    const uint32_t valid_ptr = (uint32_t)(uintptr_t)sample;

    const struct bad_syscall_case cases[] = {
        {SYS_WRITE, BAD_FD, valid_ptr, 4U, -EBADF},         /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
        {SYS_WRITE, 1U, 0U, 4U, -EFAULT},                   /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
        {SYS_WRITE, 1U, USER_SIZE, 4U, -EFAULT},            /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
        {SYS_WRITE, 1U, WRAP_ADDR, WRAP_LEN, -EFAULT},      /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
        {SYS_WRITE, 1U, valid_ptr, LEN_TOO_LONG, -EINVAL},  /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
        {SYS_INVALID, 0U, 0U, 0U, -ENOSYS},                 /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
        {SYS_MAX, 0U, 0U, 0U, -ENOSYS},                     /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
        {0xFFFFFFFFU, 0U, 0U, 0U, -ENOSYS}                  /* NOLINT(misc-include-cleaner) -- provided by <myos/errno.h> */
    };

    const size_t ncases = sizeof(cases) / sizeof(cases[0]);
    for (size_t i = 0U; i < ncases; i++) {
        const int32_t rc = syscall3(cases[i].num, cases[i].a1, cases[i].a2, cases[i].a3);
        if (rc != cases[i].expected) {
            char num_buf[16];
            (void)user_itoa_dec((int32_t)i, num_buf, sizeof(num_buf));
            user_puts("user: bad syscall case ");
            user_puts(num_buf);
            user_puts(" failed\n");
            sys_exit(1);
        }
    }

    user_puts("user: all bad syscalls rejected\n");
    sys_exit(0);
}
