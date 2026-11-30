/*
 * Host unit tests for <myos/usermode.h> exit status encoding/decoding
 * with ASan/UBSan.
 */

#include <assert.h>
#include <myos/usermode.h>
#include <stdint.h>
#include <stdio.h>

int main(void)
{
    /* Normal exit statuses 0..255 */
    assert(user_status_encode_exit(0) == 0);
    assert(user_status_encode_exit(1) == 1);
    assert(user_status_encode_exit(255) == 255);
    assert(user_status_encode_exit(0x123) == 0x23);
    assert(user_status_encode_exit(-1) == 0xFF);

    assert(user_status_is_normal(0));
    assert(user_status_is_normal(255));
    assert(!user_status_is_normal(0x100));
    assert(!user_status_is_normal(USER_STATUS_WATCHDOG));
    assert(user_status_exit_code(42) == 42);

    /* Exception fault encoding: 0x100 | vector */
    const int st_de = user_status_encode_fault(0U);
    const int st_ss = user_status_encode_fault(12U);
    const int st_gp = user_status_encode_fault(13U);

    assert(st_de == 0x100);
    assert(st_ss == 0x10C);
    assert(st_gp == 0x10D);
    assert(USER_STATUS_FAULT(13U) == 0x10D);

    assert(user_status_is_fault(st_de));
    assert(user_status_is_fault(st_ss));
    assert(user_status_is_fault(st_gp));
    assert(!user_status_is_fault(0));
    assert(!user_status_is_fault(USER_STATUS_WATCHDOG));
    assert(user_status_fault_vector(st_de) == 0U);
    assert(user_status_fault_vector(st_ss) == 12U);
    assert(user_status_fault_vector(st_gp) == 13U);

    /* Watchdog encoding: 0x200 */
    assert(USER_STATUS_WATCHDOG == 0x200);
    assert(user_status_is_watchdog(USER_STATUS_WATCHDOG));
    assert(!user_status_is_watchdog(0));
    assert(!user_status_is_watchdog(st_gp));

    printf("test_user_status: ALL PASS\n");
    return 0;
}
