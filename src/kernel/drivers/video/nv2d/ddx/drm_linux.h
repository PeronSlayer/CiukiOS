/* Borrowed whole-nouveau device, owned and serialized by the display
 * family. Never binds hardware itself. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NOUVEAU_DRM_LINUX_H
#define CIUKI_NOUVEAU_DRM_LINUX_H
#include "../../xddx/include/xddx_drm.h"
#include "../../xddx/include/xddx_port.h"
struct nv61;
struct nouveau_ddx_drm {
    struct nv61 *device;
    struct xddx_pci pci;
    unsigned files, mappings;
    void *master;
    void *retained_mappings; /* failed map acquisition whose release also failed */
};
extern const struct xddx_drm_ops nouveau_ddx_drm_ops;
#endif
