/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2: the CiukiOS side of the shared Linux DRM layer
 * (docs/design/gpu-platform-complete.md section 4.1): one V/drm/drm.h
 * driver, linuxdrm_ciuki_driver, for every whole Linux module. A family
 * owner whose render3d backend serves a bound module sets
 * backend->drm = &linuxdrm_ciuki_driver and registers itself here; the
 * existing framework rules (reservation, lease generation, lifetime
 * exclusion, drm_transactions, quarantine; V/drm/drm.c) apply unchanged.
 *
 * Wire (one CiukiOS client = one Linux drm_file on the render minor for
 * DRIVER_RENDER modules, otherwise primary):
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
 * - Round 4 (doc 13.1), unified with fx-svga round 4 in round 5 (doc
 *   14.1): CONTROL_REF requests of type 'C' are the private ones of abi.h
 *   (CIUKI_DRM_IOCTL_MAP, UNMAP, PRESENT), answered here and never passed
 *   to the module; any other 'C' request is -ENOTTY, as Linux drm_ioctl
 *   answers a foreign ioctl type. PRESENT (struct ciuki_drm_present, a
 *   linear colour buffer object of the client) is checked (cpp 2 or 4,
 *   1..8192 pixels each way, pitch at least a row) and goes to the owner's
 *   present_bo hook with the client's lease, the layout the owner itself
 *   planned at the client's OPEN (origin 0,0 of the leased scanout): the
 *   destination is never the client's. Without the hook the answer is
 *   -ENOTTY (the Gallium families keep their CPU path). Nothing is copied
 *   back (_IOW).
 *
 * fx-svga round 4: an owner may register before its module is bound
 * (device NULL): QUERY then plans layouts and OPEN answers ENODEV until the
 * owner binds the module, which a family that must first take the device
 * from its 2D owner does in its render3d reserve (drm.c calls it before the
 * driver's open, and unreserve after the close). */
#ifndef CIUKI_LINUXDRM_ADAPTER_H
#define CIUKI_LINUXDRM_ADAPTER_H
#include <ciuki/abi.h>
#include "../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <stdint.h>
#include "linuxdrm.h"
struct render3d_service;
struct fb_device;
struct drm_driver;
struct linuxdrm_ciuki_map;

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
    /* ---- round 4 (appended, optional; doc 13.1) ---------------------------
     * Client mappings (lead decision D2). map_client maps `pages` pages
     * into the caller of the CONTROL_REF (the kernel: the calling thread's
     * process), protection prot (PROT_READ or PROT_READ | PROT_WRITE, at
     * most read/write later: never executable), page i being
     * linuxdrm_ciuki_map_frame(map, i); it returns the user address and the
     * owner's cookie. While the owner's mapping exists it calls
     * linuxdrm_ciuki_fault for a page a revoke left absent, and once its
     * last user mapping is gone (munmap, process exit) it calls
     * linuxdrm_ciuki_map_released exactly once; both under the same
     * service reservation as the wire (the kernel: w32_render3d_locked).
     * revoke_client makes pages [first, first + count) absent (they fault
     * again); it never waits. unmap_client removes the whole mapping from
     * the caller (UNMAP: munmap), calling linuxdrm_ciuki_map_released
     * before it returns. NULL map_client: MAP answers -EOPNOTSUPP. The
     * kernel's implementation is linuxdrm_kernel_owner_hooks (kernel.h). */
    int (*map_client)(void *ctx, struct linuxdrm_ciuki_map *, uint32_t pages, uint32_t prot,
                      uint32_t *address, void **cookie);
    void (*revoke_client)(void *ctx, void *cookie, uint32_t first, uint32_t count);
    int (*unmap_client)(void *ctx, void *cookie);
    /* fx-svga round 4 (appended, optional; round 5: the one PRESENT hook,
     * doc 14.1): CIUKI_DRM_IOCTL_PRESENT of the client's file. `record` is
     * the kernel's copy of the client's argument, already checked for its
     * shape (cpp, sizes, pitch); `lease` the layout this owner's layout
     * hook planned for the client's OPEN. The owner shows the object with
     * the device (vmwgfx: vmw_port_present) or copies its rows through
     * linuxdrm_ciuki_present_view. 0 or -errno (the client's CPU fallback
     * runs only for -ENOTTY and -EOPNOTSUPP). */
    int (*present_bo)(void *ctx, struct linuxdrm_file *, const struct ciuki_drm_present *record,
                      const struct ciuki_drm_info *lease);
    /* fx-r300 round 7 (appended, optional): the display worker's poll of a
     * live client (drm_driver.poll from drm_reap, under the service
     * reservation), before the layer's own polled progress: an owner that
     * keeps a 3D claim parked between requests releases it there after its
     * hold or for a pending mode change, as the DRI1 owners' poll does
     * (mesa-drm-port.md L.8.1). 0, or -errno for a lost owner (drm_reap
     * faults the service). */
    int (*poll)(void *ctx);
    /* fx-r300 c21 (appended, optional; f7-family-radeon-r300.md 21.34; a
     * listed layer change for fx-gpuplat): Linux DRI2 client
     * authentication for a full KMS provider. When an OPEN's layout names
     * a DRI2 back buffer (info->back, its global name), the client's file
     * is opened on the primary node, as Mesa's DRI2 loader opens
     * /dev/dri/cardN, and the owner has the display server's master
     * authenticate it (drm_getmagic, then DRI2Authenticate ->
     * drmAuthMagic), so upstream drm_gem_open_ioctl (DRM_AUTH) admits
     * the name. A failure closes the file and fails the OPEN. NULL, or
     * a layout without back: the render node, as before. */
    int (*authenticate)(void *ctx, struct linuxdrm_file *);
};

CKM_EXPORT extern const struct drm_driver linuxdrm_ciuki_driver;
/* One display owner per boot: -EBUSY while another is registered; -EINVAL
 * without a service or a layout hook. */
CKM_EXPORT_RETAINS(linuxdrm, linuxdrm_ciuki_unregister) int linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *);
CKM_EXPORT void linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *);
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.7, KM10.7.1): the layer's
 * CiukiOS side is built in and exported to the family modules, so its
 * records are retained pointers into a module. references: the scanner of
 * the RETAINS table `linuxdrm` (linuxdrm_ciuki_register): the owner record,
 * clients' owners, client mappings' cookies and spaces inside [lo, hi); the
 * route records have kernel.h/irq_kernel.h scanners of their own.
 * maps_live: client mappings processes still hold (the unbind query
 * answers busy_3d). unbind_clear: the display binding's end forgets the
 * owner record. */
unsigned linuxdrm_references(uint32_t lo, uint32_t hi);
uint32_t linuxdrm_ciuki_maps_live(void);
void linuxdrm_ciuki_unbind_clear(void);

/* ---- round 4: the client mappings (doc 13.1) ------------------------------
 * A frame value is the page's physical address with its caching
 * (LINUXDRM_CACHING_*) in bits 0-1 and LINUXDRM_CIUKI_FRAME_VALID set; 0
 * when the page is absent (revoked). Only pages of the layer's page service
 * are ever mapped (VRAM frames: -EOPNOTSUPP at MAP, -EFAULT at a fault). */
#define LINUXDRM_CIUKI_FRAME_VALID 0x800u
#define LINUXDRM_CIUKI_FRAME_CACHING 0x3u
struct linuxdrm_ciuki_map;
uint32_t linuxdrm_ciuki_map_frame(const struct linuxdrm_ciuki_map *, uint32_t index);
/* The page fault of an absent page: the module's fault handler runs again
 * (the object's current pages). 0 with *frame, -EFAULT when the client was
 * closed, the mapping is gone or the page is not a layer page now (the
 * object moved to VRAM), other -errno from the layer. */
int linuxdrm_ciuki_fault(struct linuxdrm_ciuki_map *, uint32_t index, uint32_t *frame);
void linuxdrm_ciuki_map_released(struct linuxdrm_ciuki_map *);
/* The kernel side of struct linuxdrm_platform.unmap (drm_vma_node_unmap ->
 * unmap_mapping_range): every client mapping of [offset, offset + bytes)
 * of `space` loses those pages (revoke_client). Called inside a layer
 * operation; it does not enter the layer. */
void linuxdrm_ciuki_revoke(const void *space, uint64_t offset, uint64_t bytes);
struct linuxdrm_ciuki_map_stats { uint32_t live, maps, unmaps, revokes, revoked_pages, faults, refused; };
void linuxdrm_ciuki_map_stats(struct linuxdrm_ciuki_map_stats *);
/* For an owner that presents with the CPU (round 5, doc 14.1): a kernel
 * view of the PRESENT record's object (linuxdrm_bo_vmap: the module's
 * vmap under the object's reservation), 0 when every row of the record
 * lies inside the object, -EINVAL when one does not, -ENOENT for an
 * unknown handle, other -errno from the module. The view ends with
 * linuxdrm_ciuki_present_view_end. Only inside the present_bo hook. */
CKM_EXPORT int linuxdrm_ciuki_present_view(struct linuxdrm_file *, const struct ciuki_drm_present *, struct linuxdrm_bo_view *);
CKM_EXPORT void linuxdrm_ciuki_present_view_end(struct linuxdrm_file *, struct linuxdrm_bo_view *);
#endif
