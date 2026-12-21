/* SPDX-License-Identifier: MIT
 * fx-intelops round 4 item 3: the X server's libdrm file personality
 * (xddx_drm_ops, xddx/include/xddx_drm.h) over the Linux v6.1.100 i810 DRM
 * module of a live owner (drm_owner.h). The legacy libdrm calls of
 * xorg-server 1.7.7 hw/xfree86/dri/dri.c and xf86-video-intel 2.21.15
 * legacy/i810/i810_dri.c (drmOpen, drmSetInterfaceVersion, drmAddMap,
 * drmMap, drmAgp*, drmAddBufs, drmGetLock/drmUnlock, contexts,
 * drmCtlInstHandler, drmCommand* DRM_I810_*) reach ci810_core_ioctl and
 * ci810_ioctl as Linux drm_ioctl dispatches them (drm_ioctl.c 770-860).
 * services.drm_ctx is the struct i810_drm_owner. Private kernel interface. */
#ifndef CIUKI_I810_DRM_PROVIDER_H
#define CIUKI_I810_DRM_PROVIDER_H
#include "../xddx/include/xddx_drm.h"
extern const struct xddx_drm_ops i810_drm_provider_ops;
#endif
