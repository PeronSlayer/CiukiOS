/* SPDX-License-Identifier: MIT
 * fx-r300 round 2: the thin libdrm personality of the CiukiOS Gallium
 * module (drm_thin.c). THIN ADAPTER: fx-gpuplat round 2 publishes the
 * module's one libdrm personality (docs/design/gpu-platform-complete.md
 * 7.4, "the one libdrm personality of sdk/mesa/dri_platform.c, extended to
 * the subset the MG21 winsys call"); this file and drm_thin.c are replaced
 * by it, and the r300 family (r300.c) then opens its device through that
 * service instead. Not an installed SDK header. */
#ifndef CIUKI_GALLIUM_DRM_THIN_H
#define CIUKI_GALLIUM_DRM_THIN_H
#include "ciuki_mesa.h"

/* A DRM file descriptor naming the display's device: every drmIoctl on it
 * (or on a duplicate of it) is d->ioctl(d->opaque, request, arg,
 * _IOC_SIZE(request)). The display's ioctl callback and opaque are copied;
 * the cm_display itself need not outlive the call. -errno on failure. */
int cg_drm_open(const struct cm_display *d);
/* Forget the device and close the descriptor. Duplicates the winsys made
 * must already be closed (the winsys closes its own when it is destroyed). */
void cg_drm_close(int fd);
#endif
