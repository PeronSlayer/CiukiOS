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
#define _IOC_NRMASK ((1U << _IOC_NRBITS) - 1)
#define _IOC_TYPEMASK ((1U << _IOC_TYPEBITS) - 1)
#define _IOC_SIZEMASK ((1U << _IOC_SIZEBITS) - 1)
#define _IOC_DIRMASK ((1U << 2) - 1)
#define _IOC_DIR(nr) (((nr) >> _IOC_DIRSHIFT) & _IOC_DIRMASK)
#define _IOC_TYPE(nr) (((nr) >> _IOC_TYPESHIFT) & _IOC_TYPEMASK)
#define _IOC_NR(nr) (((nr) >> _IOC_NRSHIFT) & _IOC_NRMASK)
#define _IOC_SIZE(nr) (((nr) >> _IOC_SIZESHIFT) & _IOC_SIZEMASK)
#define IOC_IN (_IOC_WRITE << _IOC_DIRSHIFT)
#define IOC_OUT (_IOC_READ << _IOC_DIRSHIFT)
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
/* Core ioctls of Linux v6.1.100 include/uapi/drm/drm.h that the shared
 * dispatch subset (../device.c) answers. */
typedef unsigned long __kernel_size_t;
struct drm_version {
    int version_major, version_minor, version_patchlevel;
    __kernel_size_t name_len; char __user *name;
    __kernel_size_t date_len; char __user *date;
    __kernel_size_t desc_len; char __user *desc;
};
struct drm_gem_close { __u32 handle; __u32 pad; };
struct drm_gem_flink { __u32 handle; __u32 name; };
struct drm_gem_open { __u32 name; __u32 handle; __u64 size; };
struct drm_get_cap { __u64 capability; __u64 value; };
struct drm_set_client_cap { __u64 capability; __u64 value; };
struct drm_prime_handle { __u32 handle; __u32 flags; __s32 fd; };
#define DRM_IOCTL_VERSION DRM_IOWR(0x00, struct drm_version)
#define DRM_IOCTL_GEM_CLOSE DRM_IOW(0x09, struct drm_gem_close)
#define DRM_IOCTL_GEM_FLINK DRM_IOWR(0x0a, struct drm_gem_flink)
#define DRM_IOCTL_GEM_OPEN DRM_IOWR(0x0b, struct drm_gem_open)
#define DRM_IOCTL_GET_CAP DRM_IOWR(0x0c, struct drm_get_cap)
#define DRM_IOCTL_SET_CLIENT_CAP DRM_IOW(0x0d, struct drm_set_client_cap)
#define DRM_IOCTL_PRIME_HANDLE_TO_FD DRM_IOWR(0x2d, struct drm_prime_handle)
#define DRM_IOCTL_PRIME_FD_TO_HANDLE DRM_IOWR(0x2e, struct drm_prime_handle)
#define DRM_CAP_DUMB_BUFFER 0x1
#define DRM_CAP_PRIME 0x5
#define DRM_CAP_TIMESTAMP_MONOTONIC 0x6
struct drm_clip_rect { unsigned short x1, y1, x2, y2; };
struct drm_tex_region { unsigned char next, prev, in_use, padding; unsigned int age; };
#endif
