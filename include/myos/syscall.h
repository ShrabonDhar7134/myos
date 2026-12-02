/*
 * MyOS Shared System Call ABI Definitions
 *
 * i386 System Call Calling Convention (Linux-style):
 *   - Trap instruction: int $0x80
 *   - Syscall number:   EAX
 *   - Arguments 1..6:   EBX, ECX, EDX, ESI, EDI, EBP
 *   - Return value:     EAX (negative values are -errno from <myos/errno.h>)
 *   - Register preservation: All registers except EAX are preserved across
 *     the system call (EFLAGS/EIP/CS/ESP/SS restored by iret).
 *
 * Included as <myos/syscall.h> by both kernel and userland (ADR-005 / ADR-006).
 */

#ifndef MYOS_SYSCALL_H
#define MYOS_SYSCALL_H

#define SYSCALL_VECTOR  0x80U

#define SYS_INVALID     0U  /* Reserved invalid slot -> -ENOSYS */
#define SYS_WRITE       1U  /* ssize_t sys_write(int fd, const void *buf, size_t len) */
#define SYS_GETPID      2U  /* pid_t sys_getpid(void) */
#define SYS_TICKS       3U  /* uint32_t sys_ticks(void) */
#define SYS_EXIT        4U  /* __attribute__((noreturn)) void sys_exit(int status) */
#define SYS_GETPPID     5U  /* pid_t sys_getppid(void) */
#define SYS_PROCINFO    6U  /* int sys_procinfo(pid_t pid, struct proc_info *buf, size_t len) */
#define SYS_SLEEP       7U  /* int sys_sleep(uint32_t ticks) */
#define SYS_YIELD       8U  /* int sys_yield(void) */
#define SYS_FORK        9U  /* pid_t sys_fork(void) */
#define SYS_EXEC        10U /* int sys_exec(const char *program_name) */
#define SYS_WAITPID     11U /* pid_t sys_waitpid(pid_t pid, int *status, int options) */
#define SYS_MAX         12U /* Upper bound (exclusive) of syscall table */

#define MAX_WRITE_LEN     4096U
#define MAX_SLEEP_TICKS   1000U
#define MAX_EXEC_NAME_LEN 32U

#endif /* MYOS_SYSCALL_H */
