/* errno vocabulary of the imported DDX sources (fx-ddxmga/fx-ddxchrome). */
#ifndef XDDX_ERRNO_H
#define XDDX_ERRNO_H
#define EINTR 4
#define EIO 5
#define EPERM 1
#define ENOENT 2
#define E2BIG 7
#define EINTR 4
#define EBADF 9
#define EACCES 13
#define EFAULT 14
#define ENXIO 6
#define EAGAIN 11
#define ENOMEM 12
#define EBUSY 16
#define EINVAL 22
#define ENODEV 19
#define ENOSPC 28
#define ERANGE 34
#define ENOTTY 25
#define EOPNOTSUPP 95
#define ETIMEDOUT 110
#define EOVERFLOW 75
#define ENOSYS 38
int *xddx_errno_location(void);
#define errno (*xddx_errno_location())
#endif
