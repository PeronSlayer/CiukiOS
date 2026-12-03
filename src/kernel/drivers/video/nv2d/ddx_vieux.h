/* SPDX-License-Identifier: GPL-2.0-only
 * XDDX transport on the existing typed v3.3 display-file seam. */
#ifndef CIUKI_NV_DDX_VIEUX_H
#define CIUKI_NV_DDX_VIEUX_H
#include <stdbool.h>
#include "mesa/nv_mesa.h"
#include "../xddx/include/xddx_drm.h"
struct nv2d_vieux_drm {
    struct nv_mesa *device;
    struct nv_mesa_display_file *file;
    unsigned references, mappings;
    bool failed;
    char busid[40];
};
extern const struct xddx_drm_ops nv2d_vieux_drm_ops;
#endif
