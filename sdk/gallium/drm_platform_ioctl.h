/* SPDX-License-Identifier: MIT
 * fx-i915 (gen3): forced (-include), beside drm_platform.h, into the
 * upstream units of a Gallium family that call ioctl(2) directly on their
 * DRM descriptor instead of drmIoctl: Mesa 21.3.9
 * src/gallium/winsys/i915/drm/i915_drm_winsys.c:27 (DRM_IOCTL_I915_GETPARAM,
 * the device ID) and libdrm 2.4.110 intel/intel_bufmgr_gem.c:2509
 * (DRM_IOCTL_I915_GEM_SET_TILING). CiukiOS reaches a DRM device through the
 * display's ioctl path, not through ioctl(2) on a device node, so the call
 * is bound to the personality (cg_drm.h cg_drm_ioctl), which hands every
 * other descriptor to the C library unchanged. The upstream files are
 * compiled unchanged; the lane lists the forced include in its PATCHES.md. */
#ifndef CG_DRM_PLATFORM_IOCTL_H
#define CG_DRM_PLATFORM_IOCTL_H
#include <sys/ioctl.h> /* declared first, so the macro below never renames the prototype */
int cg_drm_ioctl(int, unsigned long, ...);
#define ioctl(fd, request, ...) cg_drm_ioctl((fd), (request), __VA_ARGS__)
#endif
