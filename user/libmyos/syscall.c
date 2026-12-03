/*
 * MyOS Userland System Call Wrappers & Minimal Formatting Helpers (libmyos)
 *
 * i386 int $0x80 ABI: EAX=num, EBX=arg1, ECX=arg2, EDX=arg3, return in EAX.
 */

#include "myos.h"
#include <myos/procinfo.h>
#include <myos/resource.h>
#include <myos/syscall.h>
#include <myos/types.h>
#include <stddef.h>
#include <stdint.h>

int32_t syscall0(uint32_t num)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num) : "memory");
    return ret;
}

int32_t syscall1(uint32_t num, uint32_t a1)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a1) : "memory");
    return ret;
}

int32_t syscall2(uint32_t num, uint32_t a1, uint32_t a2)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80" : "=a"(ret) : "a"(num), "b"(a1), "c"(a2) : "memory");
    return ret;
}

int32_t syscall3(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(num), "b"(a1), "c"(a2), "d"(a3)
                     : "memory");
    return ret;
}

int32_t syscall4(uint32_t num, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4)
{
    int32_t ret = 0;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(num), "b"(a1), "c"(a2), "d"(a3), "S"(a4)
                     : "memory");
    return ret;
}

ssize_t sys_write(int fd, const void *buf, size_t len)
{
    return (ssize_t)syscall3(SYS_WRITE,
                             (uint32_t)fd,
                             (uint32_t)(uintptr_t)buf,
                             (uint32_t)len);
}

pid_t sys_getpid(void)
{
    return (pid_t)syscall0(SYS_GETPID);
}

pid_t sys_getppid(void)
{
    return (pid_t)syscall0(SYS_GETPPID);
}

uint32_t sys_ticks(void)
{
    return (uint32_t)syscall0(SYS_TICKS);
}

__attribute__((noreturn)) void sys_exit(int status)
{
    (void)syscall1(SYS_EXIT, (uint32_t)status);
    for (;;) {
    }
}

int sys_procinfo(pid_t pid, struct proc_info *buf, size_t buf_len)
{
    return (int)syscall3(SYS_PROCINFO,
                         (uint32_t)pid,
                         (uint32_t)(uintptr_t)buf,
                         (uint32_t)buf_len);
}

int sys_sleep(uint32_t ticks)
{
    return (int)syscall1(SYS_SLEEP, ticks);
}

int sys_yield(void)
{
    return (int)syscall0(SYS_YIELD);
}

pid_t sys_fork(void)
{
    return (pid_t)syscall0(SYS_FORK);
}

int sys_exec(const char *program_name)
{
    return (int)syscall1(SYS_EXEC, (uint32_t)(uintptr_t)program_name);
}

int exec(const char *program_name)
{
    return sys_exec(program_name);
}

pid_t sys_waitpid(pid_t pid, int *status, int options)
{
    return (pid_t)syscall3(SYS_WAITPID,
                           (uint32_t)pid,
                           (uint32_t)(uintptr_t)status,
                           (uint32_t)options);
}

pid_t waitpid(pid_t pid, int *status, int options)
{
    return sys_waitpid(pid, status, options);
}

pid_t wait(int *status)
{
    return waitpid(-1, status, 0);
}

int sys_ipc_send(uint32_t port, const void *data, size_t len, uint32_t flags)
{
    return (int)syscall4(SYS_IPC_SEND,
                         port,
                         (uint32_t)(uintptr_t)data,
                         (uint32_t)len,
                         flags);
}

int sys_ipc_recv(uint32_t port, struct ipc_msg *message, size_t message_size,
                 uint32_t flags)
{
    return (int)syscall4(SYS_IPC_RECV,
                         port,
                         (uint32_t)(uintptr_t)message,
                         (uint32_t)message_size,
                         flags);
}

int sys_mutex_create(uint32_t *handle)
{
    return (int)syscall1(SYS_MUTEX_CREATE, (uint32_t)(uintptr_t)handle);
}

int sys_mutex_destroy(uint32_t handle)
{
    return (int)syscall1(SYS_MUTEX_DESTROY, handle);
}

int sys_mutex_lock(uint32_t handle)
{
    return (int)syscall1(SYS_MUTEX_LOCK, handle);
}

int sys_mutex_trylock(uint32_t handle)
{
    return (int)syscall1(SYS_MUTEX_TRYLOCK, handle);
}

int sys_mutex_unlock(uint32_t handle)
{
    return (int)syscall1(SYS_MUTEX_UNLOCK, handle);
}

int mutex_create(uint32_t *handle)
{
    return sys_mutex_create(handle);
}

int mutex_destroy(uint32_t handle)
{
    return sys_mutex_destroy(handle);
}

int mutex_lock(uint32_t handle)
{
    return sys_mutex_lock(handle);
}

int mutex_trylock(uint32_t handle)
{
    return sys_mutex_trylock(handle);
}

int mutex_unlock(uint32_t handle)
{
    return sys_mutex_unlock(handle);
}

int sys_sem_create(uint32_t *handle, uint32_t initial_count)
{
    return (int)syscall2(SYS_SEM_CREATE,
                         (uint32_t)(uintptr_t)handle,
                         initial_count);
}

int sys_sem_destroy(uint32_t handle)
{
    return (int)syscall1(SYS_SEM_DESTROY, handle);
}

int sys_sem_wait(uint32_t handle)
{
    return (int)syscall1(SYS_SEM_WAIT, handle);
}

int sys_sem_trywait(uint32_t handle)
{
    return (int)syscall1(SYS_SEM_TRYWAIT, handle);
}

int sys_sem_post(uint32_t handle)
{
    return (int)syscall1(SYS_SEM_POST, handle);
}

int sem_create(uint32_t *handle, uint32_t initial_count)
{
    return sys_sem_create(handle, initial_count);
}

int sem_destroy(uint32_t handle)
{
    return sys_sem_destroy(handle);
}

int sem_wait(uint32_t handle)
{
    return sys_sem_wait(handle);
}

int sem_trywait(uint32_t handle)
{
    return sys_sem_trywait(handle);
}

int sem_post(uint32_t handle)
{
    return sys_sem_post(handle);
}

int sys_res_register(const uint32_t *max_vec, size_t count)
{
    return (int)syscall2(SYS_RES_REGISTER,
                         (uint32_t)(uintptr_t)max_vec,
                         (uint32_t)count);
}

int sys_res_request(const uint32_t *req_vec, size_t count, uint32_t flags)
{
    return (int)syscall3(SYS_RES_REQUEST,
                         (uint32_t)(uintptr_t)req_vec,
                         (uint32_t)count,
                         flags);
}

int sys_res_release(const uint32_t *rel_vec, size_t count)
{
    return (int)syscall2(SYS_RES_RELEASE,
                         (uint32_t)(uintptr_t)rel_vec,
                         (uint32_t)count);
}

int sys_res_query(struct banker_query *out, size_t buf_len)
{
    return (int)syscall2(SYS_RES_QUERY,
                         (uint32_t)(uintptr_t)out,
                         (uint32_t)buf_len);
}

int res_register(const uint32_t *max_vec, size_t count)
{
    return sys_res_register(max_vec, count);
}

int res_request(const uint32_t *req_vec, size_t count, uint32_t flags)
{
    return sys_res_request(req_vec, count, flags);
}

int res_release(const uint32_t *rel_vec, size_t count)
{
    return sys_res_release(rel_vec, count);
}

int res_query(struct banker_query *out, size_t buf_len)
{
    return sys_res_query(out, buf_len);
}

size_t user_strlen(const char *s)
{
    size_t n = 0U;
    if (s == NULL) {
        return 0U;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

size_t user_utoa_dec(uint32_t val, char *buf, size_t buf_size)
{
    char rev[16];
    size_t rev_len = 0U;
    size_t out_len = 0U;

    if ((buf == NULL) || (buf_size == 0U)) {
        return 0U;
    }

    if (val == 0U) {
        rev[rev_len++] = '0';
    } else {
        while ((val > 0U) && (rev_len < sizeof(rev))) {
            rev[rev_len++] = (char)('0' + (val % 10U));
            val /= 10U;
        }
    }

    while ((rev_len > 0U) && ((out_len + 1U) < buf_size)) {
        buf[out_len++] = rev[--rev_len];
    }
    buf[out_len] = '\0';
    return out_len;
}

size_t user_itoa_dec(int32_t val, char *buf, size_t buf_size)
{
    if ((buf == NULL) || (buf_size == 0U)) {
        return 0U;
    }
    if (val < 0) {
        if (buf_size < 2U) {
            buf[0] = '\0';
            return 0U;
        }
        buf[0] = '-';
        const uint32_t mag = (uint32_t)(-(val + 1)) + 1U;
        return 1U + user_utoa_dec(mag, buf + 1, buf_size - 1U);
    }
    return user_utoa_dec((uint32_t)val, buf, buf_size);
}

void user_puts(const char *s)
{
    if (s != NULL) {
        (void)sys_write(1, s, user_strlen(s));
    }
}

void user_put_u32(uint32_t val)
{
    char buf[16];
    (void)user_utoa_dec(val, buf, sizeof(buf));
    user_puts(buf);
}
