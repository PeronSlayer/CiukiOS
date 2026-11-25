/* Errno values used by X.Org DDXs. SPDX-License-Identifier: MIT */
#ifndef XDDX_ERRNO_H
#define XDDX_ERRNO_H
int *xddx_errno_location(void);
#define errno (*xddx_errno_location())
#define EINVAL 22
#define ENOMEM 12
#define EIO 5
#define ENOSYS 38
#define EBUSY 16
#endif
