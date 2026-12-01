/*
 * MyOS Cooperative Scheduler Test Program: Sleeper (Experiment 8a)
 *
 * Sleeps 3 PIT ticks via sys_sleep(3), prints "sleeper: awake\n", and exits 0.
 */

#include "myos.h"

#define SLEEPER_TICKS 3U

int main(void)
{
    if (sys_sleep(SLEEPER_TICKS) != 0) {
        sys_exit(1);
    }
    user_puts("sleeper: awake\n");
    sys_exit(0);
}
