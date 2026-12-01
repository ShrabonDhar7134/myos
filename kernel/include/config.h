/*
 * MyOS Build-Time Kernel Configuration Switches
 *
 * Per ADR-015: Boot self-tests remain active during development
 * (CONFIG_BOOT_SELFTESTS = 1) and are gated off in Phase B hardening builds.
 */

#ifndef MYOS_CONFIG_H
#define MYOS_CONFIG_H

#ifndef CONFIG_BOOT_SELFTESTS
#define CONFIG_BOOT_SELFTESTS 1
#endif

#endif /* MYOS_CONFIG_H */
