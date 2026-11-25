/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the CiukiOS side of the shared Linux DRM layer
 * (docs/design/gpu-platform-complete.md section 4.1): one V/drm/drm.h
 * driver, linuxdrm_ciuki_driver, for every whole Linux module. A family
 * owner whose render3d backend serves a bound module sets
 * backend->drm = &linuxdrm_ciuki_driver and registers itself here; the
 * existing framework rules (reservation, lease generation, lifetime
 * exclusion, drm_transactions, quarantine; V/drm/drm.c) apply unchanged.
 *
 * Wire (one CiukiOS client = one Linux drm_file on the primary minor):
 * - QUERY/OPEN: the owner's layout fills ciuki_drm_info (driver = the
 *   module's family, CG_FAMILY_*); OPEN opens the file (drm_open).
 * - CONTROL_REF with a ciuki_drm_ioctl_ref: resource is the Linux ioctl
 *   number, format 0, argument_address/argument_bytes the ioctl argument
 *   (argument_bytes = _IOC_SIZE(resource), at most
 *   CIUKI_DRM_IOCTL_ARGUMENT_MAX), data_address/data_bytes 0: every user
 *   pointer inside the argument is read by the module's own copy_from_user
 *   through the transport (linuxdrm_ioctl). The reply bytes are what
 *   upstream drm_ioctl copied back (control_out).
 * - CLOSE: the file's release (drm_release).
 * - CONTROL (inline records), UPLOAD and READ: EOPNOTSUPP (buffers are GEM
 *   objects, written through the module's own ioctls).
 * - PRESENT/PRESENT_PLANE: the owner's presentation hooks (doc 4.8),
 *   EOPNOTSUPP without them. No present_window: a window drawable's OPEN
 *   is refused until a family provides windowed presentation.
 * - fx-svga round 4: CONTROL_REF of the private request
 *   CIUKI_DRM_IOCTL_PRESENT (abi.h, _IOW('C', 3, struct ciuki_drm_present):
 *   a linear colour buffer object of the client) goes to the owner's
 *   present_bo hook with the client's lease, the layout the owner itself
 *   planned at the client's OPEN (origin 0,0 of the leased scanout,
 *   width x height): the destination is never the client's. Without the
 *   hook the request reaches upstream drm_ioctl, which answers a foreign
 *   ioctl type -ENOTTY (the Gallium families keep their CPU path). Nothing
 *   is copied back (_IOW).
 *
 * fx-svga round 4: an owner may register before its module is bound
 * (device NULL): QUERY then plans layouts and OPEN answers ENODEV until the
 * owner binds the module, which a family that must first take the device
 * from its 2D owner does in its render3d reserve (drm.c calls it before the
 * driver's open, and unreserve after the close). */
#ifndef CIUKI_LINUXDRM_ADAPTER_H
#define CIUKI_LINUXDRM_ADAPTER_H
#include <ciuki/abi.h>
#include <stdint.h>
#include "linuxdrm.h"
struct render3d_service;
struct fb_device;
struct drm_driver;

struct linuxdrm_ciuki_owner {
    struct render3d_service *service;   /* backend->drm == &linuxdrm_ciuki_driver */
    struct linuxdrm_device *device;     /* the bound module (linuxdrm_bind); NULL until bound */
    void *ctx;
    /* The client's ciuki_drm_info for QUERY and OPEN (the owner's plan of
     * the lease or drawable, as the classic owners fill it). 0 or -errno. */
    int (*layout)(void *ctx, const struct render3d_service *, const struct ciuki_w32_render3d_args *,
                  struct ciuki_drm_info *);
    /* Optional presentation (doc 4.8). */
    int (*present)(void *ctx, struct linuxdrm_file *, const struct fb_device *);
    int (*present_plane)(void *ctx, struct linuxdrm_file *, const struct fb_device *, uint32_t plane);
    /* fx-svga round 4 (appended, optional): CIUKI_DRM_IOCTL_PRESENT of the
     * client's file. `record` is the kernel's copy of the client's
     * argument; `lease` the layout this owner's layout hook planned for the
     * client's OPEN. 0 or -errno (the client's CPU fallback runs only for
     * -ENOTTY and -EOPNOTSUPP). */
    int (*present_bo)(void *ctx, struct linuxdrm_file *, const struct ciuki_drm_present *record,
                      const struct ciuki_drm_info *lease);
};

extern const struct drm_driver linuxdrm_ciuki_driver;
/* One display owner per boot: -EBUSY while another is registered; -EINVAL
 * without a service or a layout hook. */
int linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *);
void linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *);
#endif
