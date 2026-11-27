/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 2: forced (-include) into the upstream units of a
 * Gallium family that map buffer objects through their DRM descriptor:
 * libdrm 2.4.110's libdrm_macros.h:57-60 drm_mmap/drm_munmap (radeon_bo_gem.c
 * 173, nouveau.c 879, intel_bufmgr_gem.c) and Mesa 21.3.9's util/os_mman.h
 * os_mmap/os_munmap (radeon_drm_bo.c 473, vmw_screen_ioctl.c 691) are
 * mmap(2)/munmap(2) on that descriptor. CiukiOS maps buffer objects
 * through its DRM device, not through mmap(2) on a device node, so both
 * calls are bound to the personality (cg_drm.h), which hands every other
 * mapping to the C library unchanged. The upstream files are compiled
 * unchanged; each lane lists the forced include in its PATCHES.md. */
#ifndef CG_DRM_PLATFORM_H
#define CG_DRM_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
#include <sys/mman.h> /* declared first, so the macros below never rename the prototypes */
void *cg_drm_mmap(void *, size_t, int, int, int, uint64_t);
int cg_drm_munmap(void *, size_t);
#define mmap(a, s, p, f, fd, o) cg_drm_mmap((a), (s), (p), (f), (fd), (uint64_t)(o))
#define munmap(a, s) cg_drm_munmap((a), (s))
/* Round 4 (doc 13.3): a winsys' direct ioctl(2) on its DRM descriptor
 * (radeon_drm_bo.c:1346 DRM_IOCTL_GEM_FLINK; libdrm's own requests already
 * use drmIoctl, xf86drm.c:623-632) is the personality's drmIoctl as well:
 * the PE profile has no ioctl(2) at all (msvcrt.dll exports none), and a
 * DRM descriptor of the module speaks only through its display's ioctl
 * path in every profile (doc 7.4). */
#include <sys/ioctl.h> /* declared first, as above */
int drmIoctl(int, unsigned long, void *);
#define ioctl(fd, request, arg) drmIoctl((fd), (unsigned long)(request), (arg))
#endif
