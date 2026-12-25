/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 2, host tests only: the uapi of the Linux 6.1 test
 * driver of tests/host/linuxdrm/test_driver.c ("ciukitest"), a GEM
 * driver that exercises the shared layer's ioctl dispatch, files, GEM
 * handles, mmap offsets, fences and failure paths. Needs <drm/drm.h>. */
#ifndef CIUKITEST_DRM_H
#define CIUKITEST_DRM_H
#define DRM_CIUKITEST_CREATE 0x00
#define DRM_CIUKITEST_OFFSET 0x01
#define DRM_CIUKITEST_FENCE  0x02
#define DRM_CIUKITEST_WAIT   0x03
#define DRM_CIUKITEST_MASTER 0x04
#define DRM_CIUKITEST_AUTH   0x05
#define DRM_CIUKITEST_BUG    0x06
#define DRM_CIUKITEST_COPY   0x07
#define DRM_CIUKITEST_HANG   0x08
#define DRM_CIUKITEST_INFO   0x09
/* fx-gpuhist round 26: byte i of the object created with `tag` as its kernel view (.vmap) shows it */
#define CIUKI_TEST_PATTERN(tag, i) ((unsigned char)(((i) * 29u) + ((i) >> 9) + (unsigned)(tag) + 3u))
struct drm_ciukitest_create { __u64 size; __u32 handle; __u32 flags; __u64 tag; };
struct drm_ciukitest_offset { __u32 handle; __u32 pad; __u64 offset; };
struct drm_ciukitest_fence { __u32 handle; __u32 steps; __u64 seqno; };
struct drm_ciukitest_wait { __u32 handle; __u32 timeout_ms; __s64 result; };
struct drm_ciukitest_copy { __u64 src; __u64 dst; __u32 bytes; __u32 sum; };
struct drm_ciukitest_info { __u32 objects; __u32 fences_pending; __u32 postcloses; __u32 is_master; __u32 authenticated; __u32 render; };
#define DRM_IOCTL_CIUKITEST_CREATE DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKITEST_CREATE, struct drm_ciukitest_create)
#define DRM_IOCTL_CIUKITEST_OFFSET DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKITEST_OFFSET, struct drm_ciukitest_offset)
#define DRM_IOCTL_CIUKITEST_FENCE DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKITEST_FENCE, struct drm_ciukitest_fence)
#define DRM_IOCTL_CIUKITEST_WAIT DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKITEST_WAIT, struct drm_ciukitest_wait)
#define DRM_IOCTL_CIUKITEST_MASTER DRM_IO(DRM_COMMAND_BASE + DRM_CIUKITEST_MASTER)
#define DRM_IOCTL_CIUKITEST_AUTH DRM_IO(DRM_COMMAND_BASE + DRM_CIUKITEST_AUTH)
#define DRM_IOCTL_CIUKITEST_BUG DRM_IO(DRM_COMMAND_BASE + DRM_CIUKITEST_BUG)
#define DRM_IOCTL_CIUKITEST_COPY DRM_IOWR(DRM_COMMAND_BASE + DRM_CIUKITEST_COPY, struct drm_ciukitest_copy)
#define DRM_IOCTL_CIUKITEST_HANG DRM_IOW(DRM_COMMAND_BASE + DRM_CIUKITEST_HANG, struct drm_ciukitest_wait)
#define DRM_IOCTL_CIUKITEST_INFO DRM_IOR(DRM_COMMAND_BASE + DRM_CIUKITEST_INFO, struct drm_ciukitest_info)
#endif
