/*
 * MyOS Initial Ring-3 User Program (Experiment 5b)
 *
 * Exercises sys_write, sys_getpid, sys_ticks (bounded spin until timer ticks),
 * and clean termination via sys_exit(0).
 */

#include "myos.h"
#include <myos/types.h>
#include <stdint.h>

#define TICK_SPIN_LIMIT 50000000U

int main(void)
{
    char num_buf[16];
    const pid_t pid = sys_getpid();
    const uint32_t t0 = sys_ticks();
    int advanced = 0;

    user_puts("Hello from ring 3!\n");

    (void)user_itoa_dec((int32_t)pid, num_buf, sizeof(num_buf));
    user_puts("user: getpid=");
    user_puts(num_buf);
    user_puts("\n");

    for (uint32_t iter = 0U; iter < TICK_SPIN_LIMIT; iter++) {
        if (sys_ticks() != t0) {
            advanced = 1;
            break;
        }
    }
    if (!advanced) {
        sys_exit(2);
    }

    user_puts("user: ticks advancing\n");
    sys_exit(0);
}
