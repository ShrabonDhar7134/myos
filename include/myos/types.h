/*
 * MyOS Shared ABI Types
 * Fixed-width type definitions for kernel-user ABI stability.
 * Included as <myos/types.h> by both kernel and userland.
 */

#ifndef MYOS_TYPES_H
#define MYOS_TYPES_H

#include <stdint.h>

/* Fixed-width integer types */
typedef int8_t   i8;
typedef uint8_t  u8;
typedef int16_t  i16;
typedef uint16_t u16;
typedef int32_t  i32;
typedef uint32_t u32;
typedef int64_t  i64;
typedef uint64_t u64;

/* Size types (32-bit in i386 ABI) */
typedef uint32_t size_t;
typedef int32_t  ssize_t;

/* Offsets and time (64-bit for future expansion) */
typedef int64_t  off_t;
typedef int64_t  time_t;

/* Capability handle (opaque 32-bit integer) */
typedef uint32_t cap_t;

/* Port/endpoint identifier */
typedef uint32_t port_t;

/* File descriptor */
typedef int32_t  fd_t;

/* Process ID */
typedef int32_t  pid_t;

/* Capability type enum */
typedef enum {
    CAP_TYPE_PROCESS = 1,
    CAP_TYPE_THREAD  = 2,
    CAP_TYPE_PORT    = 3,
    CAP_TYPE_MEMORY  = 4,
    CAP_TYPE_FILE    = 5,
    CAP_TYPE_IRQ     = 6,
} cap_type_t;

/* Capability rights bitmask */
typedef uint32_t cap_rights_t;

/* Clock ID for time syscalls */
typedef int32_t clockid_t;

/* Errno values (subset, matching Linux i386) */
#define EPERM        1
#define ENOENT       2
#define ESRCH        3
#define EINTR        4
#define EIO          5
#define ENXIO        6
#define E2BIG        7
#define ENOEXEC      8
#define EBADF        9
#define ECHILD      10
#define EAGAIN      11
#define ENOMEM      12
#define EACCES      13
#define EFAULT      14
#define ENOTBLK     15
#define EBUSY       16
#define EEXIST      17
#define EXDEV       18
#define ENODEV      19
#define ENOTDIR     20
#define EISDIR      21
#define EINVAL      22
#define ENFILE      23
#define EMFILE      24
#define ENOTTY      25
#define ETXTBSY     26
#define EFBIG       27
#define ENOSPC      28
#define ESPIPE      29
#define EROFS       30
#define EMLINK      31
#define EPIPE       32
#define EDOM        33
#define ERANGE      34

/* timespec: 64-bit seconds + 32-bit nanoseconds (explicit padding) */
struct timespec {
    int64_t  tv_sec;
    int32_t  tv_nsec;
    int32_t  __pad;  /* explicit padding for 16-byte alignment */
};
_Static_assert(sizeof(struct timespec) == 16, "timespec must be 16 bytes");

/* stat: explicit layout with no implicit padding */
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
    int32_t  __pad1;
    int64_t  st_mtime;
    int32_t  __pad2;
    int64_t  st_ctime;
    int32_t  __pad3;
    int32_t  __unused[2];
};
_Static_assert(sizeof(struct stat) == 88, "stat must be 88 bytes");

/* rusage: explicit layout */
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
_Static_assert(sizeof(struct rusage) == 160, "rusage must be 160 bytes");

#endif /* MYOS_TYPES_H */
