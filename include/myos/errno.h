/*
 * MyOS Shared Error Numbers (POSIX-compatible subset)
 *
 * System calls return non-negative values on success and -errno on failure.
 * Included as <myos/errno.h> by both kernel and userland (ADR-005 / ADR-006).
 */

#ifndef MYOS_ERRNO_H
#define MYOS_ERRNO_H

#define EPERM   1   /* Operation not permitted */
#define ENOENT  2   /* No such file or directory */
#define ESRCH   3   /* No such process */
#define EIO     5   /* I/O error */
#define ENXIO   6   /* No such device or address */
#define EBADF   9   /* Bad file descriptor */
#define ECHILD  10  /* No child processes */
#define EAGAIN      11  /* Try again / resource temporarily unavailable */
#define ENOMEM      12  /* Out of memory */
#define EFAULT      14  /* Bad address */
#define EBUSY       16  /* Device or resource busy */
#define EINVAL      22  /* Invalid argument */
#define EDEADLK     35  /* Resource deadlock would occur */
#define ENOSYS      38  /* Function not implemented */
#define EOVERFLOW   75  /* Value too large for defined data type */
#define EOWNERDEAD  130 /* Owner died while holding lock */

#endif /* MYOS_ERRNO_H */
