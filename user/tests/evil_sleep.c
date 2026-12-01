/*
 * Hostile ring-3 test 12: sys_sleep boundary & argument validation
 */

#include "myos.h"
#include <myos/errno.h>
#include <myos/syscall.h>
#include <stdint.h>

static void fail_case(int32_t id, int rc)
{
    char buf[16];
    user_puts("user: sleep case ");
    (void)user_itoa_dec(id, buf, sizeof(buf));
    user_puts(buf);
    user_puts(" failed rc=");
    (void)user_itoa_dec((int32_t)rc, buf, sizeof(buf));
    user_puts(buf);
    user_puts("\n");
    sys_exit(1);
}

int main(void)
{
    int rc = sys_sleep(0xFFFFFFFFU);
    if (rc != -EINVAL) {
        fail_case(0, rc);
    }

    rc = sys_sleep(MAX_SLEEP_TICKS + 1U);
    if (rc != -EINVAL) {
        fail_case(1, rc);
    }

    rc = sys_sleep(0U);
    if (rc != 0) {
        fail_case(2, rc);
    }

    rc = sys_sleep(1U);
    if (rc != 0) {
        fail_case(3, rc);
    }

    user_puts("user: sleep validated\n");
    sys_exit(0);
}
