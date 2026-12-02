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
#define EBADF   9   /* Bad file descriptor */
#define ECHILD  10  /* No child processes */
#define ENOMEM  12  /* Out of memory */
#define EFAULT  14  /* Bad address */
#define EINVAL  22  /* Invalid argument */
#define ENOSYS  38  /* Function not implemented */

#endif /* MYOS_ERRNO_H */
