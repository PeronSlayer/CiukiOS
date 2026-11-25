/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, host tests only: the uapi of the Linux 6.1 test
 * module of tests/host/linuxdrm/round4_driver.c ("ciukimap"), a TTM driver
 * whose buffer objects clients map (doc 13.1). Needs <drm/drm.h>. */
#ifndef CIUKIMAP_DRM_H
#define CIUKIMAP_DRM_H
#define DRM_CIUKIMAP_CREATE 0x00
#define DRM_CIUKIMAP_MOVE   0x01
#define DRM_CIUKIMAP_PEEK   0x02
#define DRM_CIUKIMAP_INFO   0x03
#define CIUKIMAP_SYSTEM 0u
#define CIUKIMAP_TT     1u
#define CIUKIMAP_VRAM   2u
#define CIUKIMAP_WC     0x100u   /* create flag: TT pages write-combined (ttm_write_combined) */
#define CIUKIMAP_IOCACHED 0x200u /* round 6, test only: a VRAM object whose io_mem caching is ttm_cached (the layer refuses its client mapping) */
struct drm_ciukimap_create { __u32 size; __u32 domain; __u32 handle; __u32 pad; __u64 offset; };
struct drm_ciukimap_move { __u32 handle; __u32 domain; };
/* The kernel's own view of one word of the object (ttm_bo_kmap):
 * write != 0 stores value, else value is read back. */
struct drm_ciukimap_peek { __u32 handle; __u32 offset; __u32 value; __u32 write; };
struct drm_ciukimap_info { __u32 objects; __u32 destroyed; __u32 moves; __u32 memcpy_moves; };
#define DRM_IOCTL_CIUKIMAP_CREATE DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKIMAP_CREATE, struct drm_ciukimap_create)
#define DRM_IOCTL_CIUKIMAP_MOVE DRM_IOW(DRM_COMMAND_BASE + DRM_CIUKIMAP_MOVE, struct drm_ciukimap_move)
#define DRM_IOCTL_CIUKIMAP_PEEK DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKIMAP_PEEK, struct drm_ciukimap_peek)
#define DRM_IOCTL_CIUKIMAP_INFO DRM_IOR(DRM_COMMAND_BASE + DRM_CIUKIMAP_INFO, struct drm_ciukimap_info)
#endif
