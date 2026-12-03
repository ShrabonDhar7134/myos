/*
 * MyOS Userland Standard Library Interface (libmyos)
 * Included as "myos.h" via -Iuser/include per ADR-006.
 */

#ifndef MYOS_USER_MYOS_H
#define MYOS_USER_MYOS_H

#include <myos/ipc.h>
#include <myos/procinfo.h>
#include <myos/resource.h>
#include <myos/sync.h>
#include <myos/types.h>
#include <myos/usermode.h>
#include <stddef.h>
#include <stdint.h>

int32_t syscall0(uint32_t num);
int32_t syscall1(uint32_t num, uint32_t a1);
int32_t syscall2(uint32_t num, uint32_t a1, uint32_t a2);
int32_t syscall3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3);
int32_t syscall4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4);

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
/*
 * Prefixed with sys_ to follow libmyos syscall-wrapper naming and avoid
 * colliding with kernel-private ipc_send()/ipc_recv() across shared -I paths.
 */
int sys_ipc_send(uint32_t port, const void *data, size_t len, uint32_t flags);
int sys_ipc_recv(uint32_t port, struct ipc_msg *message, size_t message_size,
                 uint32_t flags);

int sys_mutex_create(uint32_t *handle);
int sys_mutex_destroy(uint32_t handle);
int sys_mutex_lock(uint32_t handle);
int sys_mutex_trylock(uint32_t handle);
int sys_mutex_unlock(uint32_t handle);
int mutex_create(uint32_t *handle);
int mutex_destroy(uint32_t handle);
int mutex_lock(uint32_t handle);
int mutex_trylock(uint32_t handle);
int mutex_unlock(uint32_t handle);

int sys_sem_create(uint32_t *handle, uint32_t initial_count);
int sys_sem_destroy(uint32_t handle);
int sys_sem_wait(uint32_t handle);
int sys_sem_trywait(uint32_t handle);
int sys_sem_post(uint32_t handle);
int sem_create(uint32_t *handle, uint32_t initial_count);
int sem_destroy(uint32_t handle);
int sem_wait(uint32_t handle);
int sem_trywait(uint32_t handle);
int sem_post(uint32_t handle);

int sys_res_register(const uint32_t *max_vec, size_t count);
int sys_res_request(const uint32_t *req_vec, size_t count, uint32_t flags);
int sys_res_release(const uint32_t *rel_vec, size_t count);
int sys_res_query(struct banker_query *out, size_t buf_len);
int res_register(const uint32_t *max_vec, size_t count);
int res_request(const uint32_t *req_vec, size_t count, uint32_t flags);
int res_release(const uint32_t *rel_vec, size_t count);
int res_query(struct banker_query *out, size_t buf_len);

size_t user_strlen(const char *s);
size_t user_utoa_dec(uint32_t val, char *buf, size_t buf_size);
size_t user_itoa_dec(int32_t val, char *buf, size_t buf_size);
void user_puts(const char *s);
void user_put_u32(uint32_t val);

#endif /* MYOS_USER_MYOS_H */
