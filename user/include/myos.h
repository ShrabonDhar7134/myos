/*
 * MyOS Userland Standard Library Interface (libmyos)
 * Included as "myos.h" via -Iuser/include per ADR-006.
 */

#ifndef MYOS_USER_MYOS_H
#define MYOS_USER_MYOS_H

#include <myos/procinfo.h>
#include <myos/types.h>
#include <myos/usermode.h>
#include <stddef.h>
#include <stdint.h>

int32_t syscall0(uint32_t num);
int32_t syscall1(uint32_t num, uint32_t a1);
int32_t syscall2(uint32_t num, uint32_t a1, uint32_t a2);
int32_t syscall3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);

ssize_t sys_write(int fd, const void *buf, size_t len);
pid_t sys_getpid(void);
pid_t sys_getppid(void);
uint32_t sys_ticks(void);
__attribute__((noreturn)) void sys_exit(int status);
int sys_procinfo(pid_t pid, struct proc_info *buf, size_t buf_len);
int sys_sleep(uint32_t ticks);
int sys_yield(void);
pid_t sys_fork(void);
int sys_exec(const char *program_name);
int exec(const char *program_name);
pid_t sys_waitpid(pid_t pid, int *status, int options);
pid_t waitpid(pid_t pid, int *status, int options);
pid_t wait(int *status);

size_t user_strlen(const char *s);
size_t user_utoa_dec(uint32_t val, char *buf, size_t buf_size);
size_t user_itoa_dec(int32_t val, char *buf, size_t buf_size);
void user_puts(const char *s);
void user_put_u32(uint32_t val);

#endif /* MYOS_USER_MYOS_H */
