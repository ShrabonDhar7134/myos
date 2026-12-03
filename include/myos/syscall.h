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
#define SYS_IPC_SEND    12U /* int sys_ipc_send(uint32_t port, const void *data, size_t len, uint32_t flags) */
#define SYS_IPC_RECV    13U /* int sys_ipc_recv(uint32_t port, struct ipc_msg *msg, size_t msg_size, uint32_t flags) */
#define SYS_MUTEX_CREATE  14U /* int mutex_create(uint32_t *handle_out) */
#define SYS_MUTEX_DESTROY 15U /* int mutex_destroy(uint32_t handle) */
#define SYS_MUTEX_LOCK    16U /* int mutex_lock(uint32_t handle) */
#define SYS_MUTEX_TRYLOCK 17U /* int mutex_trylock(uint32_t handle) */
#define SYS_MUTEX_UNLOCK  18U /* int mutex_unlock(uint32_t handle) */
#define SYS_SEM_CREATE    19U /* int sem_create(uint32_t *handle_out, uint32_t initial_count) */
#define SYS_SEM_DESTROY   20U /* int sem_destroy(uint32_t handle) */
#define SYS_SEM_WAIT      21U /* int sem_wait(uint32_t handle) */
#define SYS_SEM_TRYWAIT   22U /* int sem_trywait(uint32_t handle) */
#define SYS_SEM_POST      23U /* int sem_post(uint32_t handle) */
#define SYS_SYNC_TEST_OP  24U /* TEST_BUILD-only shared demo harness op (-ENOSYS in prod) */
#define SYS_RES_REGISTER  25U /* int res_register(const uint32_t *max_vec, size_t count) */
#define SYS_RES_REQUEST   26U /* int res_request(const uint32_t *req_vec, size_t count, uint32_t flags) */
#define SYS_RES_RELEASE   27U /* int res_release(const uint32_t *rel_vec, size_t count) */
#define SYS_RES_QUERY     28U /* int res_query(struct banker_query *out, size_t buf_len) */
#define SYS_RES_TEST_OP   29U /* TEST_BUILD-only Banker snapshot/reset op (-ENOSYS in prod) */
#define SYS_MAX           30U /* Upper bound (exclusive) of syscall table */

#define MAX_WRITE_LEN     4096U
#define MAX_SLEEP_TICKS   1000U
#define MAX_EXEC_NAME_LEN 32U

#endif /* MYOS_SYSCALL_H */
