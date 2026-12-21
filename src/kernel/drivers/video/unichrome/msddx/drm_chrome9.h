/* The modesetting DDX's DRM files on the Chrome9 module's device, borrowed
 * from the display owner (chrome9_owner.c), which serializes every call.
 * Never binds hardware itself. SPDX-License-Identifier: MIT */
#ifndef CIUKI_CHROME9_DDX_DRM_H
#define CIUKI_CHROME9_DDX_DRM_H
#include "../../xddx/include/xddx_drm.h"
#include "../../xddx/include/xddx_port.h"
struct chrome9_port;
struct chrome9_ddx_drm {
    struct chrome9_port *port;
    struct xddx_pci pci;
    unsigned files, mappings, views;
    void *display;                /* the one display file (linuxdrm_open_display) */
    void *retained_mappings;      /* a failed view acquisition whose release also failed */
};
extern const struct xddx_drm_ops chrome9_ddx_drm_ops;
#endif
