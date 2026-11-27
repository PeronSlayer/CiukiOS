/* errno vocabulary of the imported DDX sources (fx-ddxmga/fx-ddxchrome). */
#ifndef XDDX_ERRNO_H
#define XDDX_ERRNO_H
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define EAGAIN 11
#define ENOMEM 12
#define EBUSY 16
#define EINVAL 22
#define ENOSYS 38
int *xddx_errno_location(void);
#define errno (*xddx_errno_location())
#endif
