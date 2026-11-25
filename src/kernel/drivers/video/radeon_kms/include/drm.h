/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300: the parts of Linux v6.1.100 include/uapi/drm/drm.h that the
 * vendored uapi radeon_drm.h ("drm.h") uses: the ioctl encoding and the two
 * legacy SAREA records its DRI1 section declares. Values as upstream
 * (include/uapi/asm-generic/ioctl.h, drm.h). */
#ifndef CIUKI_RADEON_KMS_UAPI_DRM_H
#define CIUKI_RADEON_KMS_UAPI_DRM_H
#include "ciuki_radeon_kms_linux.h"
#define _IOC_NRBITS 8
#define _IOC_TYPEBITS 8
#define _IOC_SIZEBITS 14
#define _IOC_NRSHIFT 0
#define _IOC_TYPESHIFT (_IOC_NRSHIFT + _IOC_NRBITS)
#define _IOC_SIZESHIFT (_IOC_TYPESHIFT + _IOC_TYPEBITS)
#define _IOC_DIRSHIFT (_IOC_SIZESHIFT + _IOC_SIZEBITS)
#define _IOC_NONE 0U
#define _IOC_WRITE 1U
#define _IOC_READ 2U
#define _IOC(dir, type, nr, size) (((dir) << _IOC_DIRSHIFT) | ((type) << _IOC_TYPESHIFT) | ((nr) << _IOC_NRSHIFT) | ((size) << _IOC_SIZESHIFT))
#define _IO(type, nr) _IOC(_IOC_NONE, (type), (nr), 0)
#define _IOR(type, nr, size) _IOC(_IOC_READ, (type), (nr), sizeof(size))
#define _IOW(type, nr, size) _IOC(_IOC_WRITE, (type), (nr), sizeof(size))
#define _IOWR(type, nr, size) _IOC(_IOC_READ | _IOC_WRITE, (type), (nr), sizeof(size))
#define DRM_IOCTL_BASE 'd'
#define DRM_IO(nr) _IO(DRM_IOCTL_BASE, nr)
#define DRM_IOR(nr, type) _IOR(DRM_IOCTL_BASE, nr, type)
#define DRM_IOW(nr, type) _IOW(DRM_IOCTL_BASE, nr, type)
#define DRM_IOWR(nr, type) _IOWR(DRM_IOCTL_BASE, nr, type)
#define DRM_COMMAND_BASE 0x40
#define DRM_COMMAND_END 0xA0
typedef unsigned int drm_handle_t;
struct drm_clip_rect { unsigned short x1, y1, x2, y2; };
struct drm_tex_region { unsigned char next, prev, in_use, padding; unsigned int age; };
#endif
