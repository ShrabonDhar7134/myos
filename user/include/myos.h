/*
 * MyOS Userland Standard Library Interface (libmyos)
 * Included as "myos.h" via -Iuser/include per ADR-006.
 */

#ifndef MYOS_USER_MYOS_H
#define MYOS_USER_MYOS_H

#include <myos/types.h>
#include <stddef.h>
#include <stdint.h>

int32_t syscall0(uint32_t num);
int32_t syscall1(uint32_t num, uint32_t a1);
int32_t syscall2(uint32_t num, uint32_t a1, uint32_t a2);
int32_t syscall3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);

ssize_t sys_write(int fd, const void *buf, size_t len);
pid_t sys_getpid(void);
uint32_t sys_ticks(void);
__attribute__((noreturn)) void sys_exit(int status);

size_t user_strlen(const char *s);
size_t user_itoa_dec(int32_t val, char *buf, size_t buf_size);
void user_puts(const char *s);

#endif /* MYOS_USER_MYOS_H */
