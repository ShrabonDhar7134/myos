# MyOS Syscall Table

## i386 Syscall ABI

- **Instruction**: `int 0x80`
- **Syscall number**: `eax`
- **Arguments** (up to 6): `ebx`, `ecx`, `edx`, `esi`, `edi`, `ebp`
- **Return value**: `eax`
- **Errors**: Negative values are `-errno` (e.g., `-EINVAL`, `-ENOENT`, `-EPERM`)
- **Preserved registers**: All other registers preserved across the syscall
- **64-bit values**: Passed as pairs of 32-bit registers (low in first, high in second) or via pointer to a user-space struct

## Type Widths (ABI)

All types defined in `<myos/types.h>` (shared ABI header):

| Type | Width | Notes |
|------|-------|-------|
| `int8_t`, `uint8_t` | 8 | |
| `int16_t`, `uint16_t` | 16 | |
| `int32_t`, `uint32_t` | 32 | |
| `int64_t`, `uint64_t` | 64 | |
| `size_t`, `ssize_t` | 32 | 32-bit in i386 ABI |
| `off_t` | 64 | 64-bit file offsets |
| `time_t` | 64 | 64-bit seconds |
| `cap_t` | 32 | Opaque capability handle |
| `port_t` | 32 | Port/endpoint identifier |
| `fd_t` | 32 | File descriptor |
| `pid_t` | 32 | Process ID |
| `clockid_t` | 32 | Clock identifier |

## Struct Layouts (ABI)

### `struct timespec` (16 bytes)
```c
struct timespec {
    int64_t  tv_sec;   /* seconds */
    int32_t  tv_nsec;  /* nanoseconds [0, 1e9) */
    int32_t  pad;      /* explicit padding for 16-byte alignment */
};
```
_Static_assert(sizeof(struct timespec) == 16)_

### `struct stat` (88 bytes)
```c
struct stat {
    uint32_t st_dev;
    uint32_t st_ino;
    uint32_t st_mode;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint32_t st_rdev;
    int64_t  st_size;
    int32_t  st_blksize;
    int32_t  st_blocks;
    int64_t  st_atime;
    int32_t  pad1;
    int64_t  st_mtime;
    int32_t  pad2;
    int64_t  st_ctime;
    int32_t  pad3;
    int32_t  unused[2];
};
```
_Static_assert(sizeof(struct stat) == 88)_

### `struct rusage` (144 bytes)
```c
struct rusage {
    struct timespec ru_utime;
    struct timespec ru_stime;
    int64_t ru_maxrss;
    int64_t ru_ixrss;
    int64_t ru_idrss;
    int64_t ru_isrss;
    int64_t ru_minflt;
    int64_t ru_majflt;
    int64_t ru_nswap;
    int64_t ru_inblock;
    int64_t ru_oublock;
    int64_t ru_msgsnd;
    int64_t ru_msgrcv;
    int64_t ru_nsignals;
    int64_t ru_nvcsw;
    int64_t ru_nivcsw;
};
```
_Static_assert(sizeof(struct rusage) == 144)_

### `struct proc_info` (40 bytes, ABI v1)
Defined in `<myos/procinfo.h>`, with process state constants in `<myos/procstate.h>`:
```c
struct proc_info {
    uint32_t pid;            /* Process ID */
    uint32_t ppid;           /* Parent process ID */
    uint32_t state;          /* enum proc_state (0=UNUSED..5=ZOMBIE) */
    uint32_t reserved0;      /* Always 0 in ABI v1 */
    uint32_t cpu_ticks;      /* PIT ticks accumulated while current */
    uint32_t created_tick;   /* PIT tick at process allocation */
    char     name[16];       /* NUL-terminated, zero-padded to 16 bytes */
};
```
_Static_assert(sizeof(struct proc_info) == 40)_

## Syscall Table (Experiment 7 ABI)

Defined in `<myos/syscall.h>` with error codes from `<myos/errno.h>`.

| Number | Name | Args | Return | Errors | Status |
|--------|------|------|--------|--------|--------|
| 0 | `SYS_INVALID` (reserved) | — | `-ENOSYS` | `-ENOSYS` | implemented |
| 1 | `sys_write` (`SYS_WRITE`) | `int fd, const void *buf, size_t len` | `ssize_t` bytes written | `-EBADF`, `-EFAULT`, `-EINVAL` | implemented |
| 2 | `sys_getpid` (`SYS_GETPID`) | `void` | `pid_t` (`current->pid`) | none | implemented |
| 3 | `sys_ticks` (`SYS_TICKS`) | `void` | `uint32_t` PIT ticks since boot | none | implemented |
| 4 | `sys_exit` (`SYS_EXIT`) | `int status` | never (exits user context with `status & 0xFF`) | `-EPERM` (if kernel) | implemented |
| 5 | `sys_getppid` (`SYS_GETPPID`) | `void` | `pid_t` (`current->ppid`) | none | implemented |
| 6 | `sys_procinfo` (`SYS_PROCINFO`) | `pid_t pid, struct proc_info *buf, size_t buf_len` | `0` on success | `-EINVAL`, `-ESRCH`, `-EFAULT` | implemented |
| 7 | `sys_sleep` (`SYS_SLEEP`) | `uint32_t ticks` | `0` on success | `-EPERM` (if kernel), `-EINVAL` (`ticks > MAX_SLEEP_TICKS`) | implemented |
| 8 | `sys_yield` (`SYS_YIELD`) | `void` | `0` on success | `-EPERM` (if kernel) | implemented |

Constants:
- `SYSCALL_VECTOR = 0x80`
- `SYS_MAX = 9`
- `MAX_WRITE_LEN = 4096`
- `MAX_SLEEP_TICKS = 1000`

Notes on Experiment 7 syscalls:
- `sys_sleep(0)` returns `0` immediately and counts as a yield (`PREEMPT` -> `DISPATCH`).
- `sys_sleep(ticks)` for `1 <= ticks <= MAX_SLEEP_TICKS` transitions `RUNNING -> BLOCKED` (`BLOCK`), wakes on PIT IRQ0 (`WAKE`), transitions `READY -> RUNNING` (`DISPATCH`), and returns `0`.
- `sys_sleep` and `sys_yield` called from ring 0 (`from_user == false`) return `-EPERM` because kernel PID `0` cannot block or be preempted.
- See [EXP07-STATE-MACHINE](EXP07-STATE-MACHINE.md) and `ADR-018`/`ADR-019`/`ADR-020` in [DECISIONS](DECISIONS.md) for the state machine and blocking design.

## Future Planned Syscalls (Experiments 8–14)

| Number | Name | Args | Return | Capability Required | Status |
|--------|------|------|--------|---------------------|--------|
| (TBD) | sys_fork | void | pid_t / 0 / -err | CAP_PROC_FORK | planned |
| (TBD) | sys_execve | const char *path, char *const argv[], char *const envp[] | int / -err | CAP_PROC_EXEC | planned |
| (TBD) | sys_wait4 | pid_t pid, int *wstatus, int options, struct rusage *rusage | pid_t / -err | CAP_PROC_WAIT | planned |
| (TBD) | sys_cap_create | cap_type_t type, uint32_t rights, uint32_t param1, uint32_t param2 | cap_t / -err | CAP_CAP_CREATE | planned |
| (TBD) | sys_cap_invoke | cap_t cap, uint32_t op, void *args, size_t arglen | int / -err | (cap-dependent) | planned |
| (TBD) | sys_cap_delete | cap_t cap | int / -err | CAP_CAP_DELETE | planned |
| (TBD) | sys_ipc_send | port_t port, const void *msg, size_t len, cap_t *caps, uint32_t ncap | int / -err | CAP_IPC_SEND | planned |
| (TBD) | sys_ipc_recv | port_t port, void *buf, size_t len, cap_t *caps, uint32_t *ncap | ssize_t / -err | CAP_IPC_RECV | planned |
| (TBD) | sys_ipc_reply | port_t port, const void *msg, size_t len | int / -err | CAP_IPC_REPLY | planned |
| (TBD) | sys_mem_map | void *addr, size_t len, int prot, int flags, int fd, off_t off | void * / -err | CAP_MEM_MAP | planned |
| (TBD) | sys_mem_unmap | void *addr, size_t len | int / -err | CAP_MEM_UNMAP | planned |
| (TBD) | sys_mem_protect | void *addr, size_t len, int prot | int / -err | CAP_MEM_PROTECT | planned |
| (TBD) | sys_fs_open | const char *path, int flags, mode_t mode | fd_t / -err | CAP_FS_OPEN | planned |
| (TBD) | sys_fs_close | fd_t fd | int / -err | CAP_FS_CLOSE | planned |
| (TBD) | sys_fs_read | fd_t fd, void *buf, size_t count | ssize_t / -err | CAP_FS_READ | planned |
| (TBD) | sys_fs_lseek | fd_t fd, off_t offset, int whence | off_t / -err | CAP_FS_LSEEK | planned |
| (TBD) | sys_fs_stat | const char *path, struct stat *buf | int / -err | CAP_FS_STAT | planned |
| (TBD) | sys_fs_mkdir | const char *path, mode_t mode | int / -err | CAP_FS_MKDIR | planned |
| (TBD) | sys_fs_unlink | const char *path | int / -err | CAP_FS_UNLINK | planned |
| (TBD) | sys_time_get | clockid_t clk, struct timespec *ts | int / -err | CAP_TIME_GET | planned |
| (TBD) | sys_time_set | clockid_t clk, const struct timespec *ts | int / -err | CAP_TIME_SET | planned |
| (TBD) | sys_debug_log | const char *fmt, ... | int / -err | CAP_DEBUG_LOG | planned |

**Notes:**
- Syscall numbers are fixed for ABI stability; new syscalls append.
- All pointer arguments go through `copy_from_user` / `copy_to_user` in the kernel.
- Capabilities are opaque integer handles (unforgeable, kernel-managed). `sys_cap_create` never takes a raw kernel object pointer from user space; it takes an object-type enum (`cap_type_t`) plus parameters.
- `CAP_*` constants defined in `include/myos/capability.h` (future).
- Error returns: negative errno (e.g., `-EINVAL`, `-ENOENT`, `-EPERM`).
- Variadic `sys_debug_log` only available in debug builds; removed in release.
