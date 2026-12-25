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
 *   EOPNOTSUPP without them.
 * - PRESENT_WINDOW (fx-gpuhist round 24, lead decision 4): the window
 *   drawable's client (drm.c sets window_open during its OPEN) presents as
 *   a DRI3 client does: its CIUKI_DRM_IOCTL_PRESENT names the buffer object
 *   that holds the finished frame and the adapter records it as the
 *   window's picture instead of showing it on a lease; PRESENT_WINDOW
 *   (FRONT or BACK: a Gallium client keeps no private front plane, both
 *   name the recorded object) then has the owner copy that object into the
 *   window's visible boxes, one copy per box (present_window_bo), as the X
 *   server's Present extension copies a client's pixmap through the
 *   window's clip list (xserver present/present_execute.c
 *   present_execute_copy -> present/present.c present_copy_region: a
 *   scratch GC with the update region as clip, ValidateGC on the window,
 *   CopyArea of the whole pixmap; the clip splits it into one copy per
 *   box). No recorded object: -EINVAL. Box admission and translation are
 *   drm.c's (drm_window_boxes_check, drm_window_rects) against the
 *   recorded object's size; a client whose colour depth is not the
 *   screen's: -EACCES. Round 25 (lead decision 2): the record holds the
 *   object, not the client's handle, as a Linux framebuffer holds its GEM
 *   objects (drm_gem_framebuffer_helper.c v6.1.100
 *   drm_gem_fb_init_with_funcs: drm_gem_object_lookup once at creation,
 *   -ENOENT for an unknown handle, -EINVAL for an object smaller than the
 *   record's rows; drm_gem_fb_destroy: drm_gem_object_put) and as the X
 *   server's Present keeps the client's pixmap for its copy: PRESENT looks
 *   the handle up once (linuxdrm_bo_hold) and keeps that reference as the
 *   window's picture; the next accepted record drops the previous one, the
 *   client's close (CLOSE, a revoke's reap, the service's teardown: all are
 *   the driver's close) drops the last, exactly once, before the file's
 *   release. A refused record keeps the previous one. A later GEM_CLOSE of
 *   the handle leaves the picture alive and PRESENT_WINDOW copies the held
 *   object (present_window_bo's `frame`; the handle is never resolved
 *   again). The desktop's exposure repaint (R3D_WINDOW_REPAINT) asks for
 *   the last completed frame: refused with -EAGAIN once the client issued a
 *   request of the module other than DRM_IOCTL_GEM_CLOSE after its record
 *   (a GPU write into the held object always needs one: the object may
 *   hold a frame being drawn); the client's own swap records again and
 *   shows the frame whole (the Riva 128/ViRGE rule, gpu-historical-ports.md
 *   round 22). The X server itself never repaints from a client's buffer
 *   (an exposure gets the window's own pixels or an Expose event), so the
 *   repaint is valid only while the held object still holds the swapped
 *   frame. GEM_CLOSE cannot change the held object, and a mapping is the
 *   client's own CPU rendering into its frame, which Linux's Present copy
 *   shows as it finds it (present_copy_region reads the pixmap at the
 *   copy): neither refuses the repaint any more (round 24 refused both).
 *   An owner without present_window_bo: a window drawable's OPEN is refused
 *   (-EOPNOTSUPP, as display_drawable answers for a family without a
 *   window present).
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
    /* fx-gpuhist round 24 (appended, optional; lead decision 4): the window
     * present of a window drawable's client. `record` is the client's last
     * accepted CIUKI_DRM_IOCTL_PRESENT (shape checked, inside the OPEN's
     * size, the OPEN's colour depth, its rows inside the object); round 25
     * (lead decision 2): `frame` is the object the adapter holds for it
     * (linuxdrm_bo_hold at the record): the owner copies from `frame` and
     * never resolves record->handle again (the client may have closed it or
     * named another object with it); the reference stays the adapter's (an
     * owner that needs one beyond its call takes its own). `lease` the layout of the
     * client's OPEN, `fb` the screen (its bpp is the record's: checked).
     * rect[i] = {source x, source y in the object, destination x, y on the
     * screen, width, height} (drm.c drm_window_rects of boxes already
     * admitted against the screen and the record's size), count 0..
     * R3D_WINDOW_BOXES. The owner copies each rectangle with the engine its
     * present_bo uses and returns after the copies completed; count 0 is the
     * idle proof alone (0 while the owner is live). A refusal before any
     * copy (-EINVAL, -EACCES, -EOPNOTSUPP, -ENOENT) fails that request alone;
     * a device fault is the owner's to report as for present_bo. */
    int (*present_window_bo)(void *ctx, struct linuxdrm_file *, struct drm_gem_object *frame,
                             const struct ciuki_drm_present *record, const struct ciuki_drm_info *lease,
                             const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count);
    /* fx-gpuhist round 26 (appended, optional; lead decision 2): the same
     * present when the window's 16-bit layout is not the screen's
     * (drm_frame_conversion(fb, false) != DRM_CONVERT_NONE: `mode`, a
     * DRM_CONVERT_* value, 5:6:5 frames on a 5:5:5 desktop or the reverse).
     * The adapter calls it instead of present_window_bo: the owner makes
     * the frame idle for the CPU with its port's own wait, then converts
     * with the CPU from the frame's view into the screen (drm.h
     * drm_convert_copy, through linuxdrm_ciuki_convert_frame), so no
     * unconverted pixel reaches the screen and the screen is never read.
     * Same arguments, answers and rectangles as present_window_bo. An owner
     * without it refuses such a window present with -EOPNOTSUPP. The
     * owner's own present_bo does the same for the lease's frame. */
    int (*present_window_convert)(void *ctx, struct linuxdrm_file *, struct drm_gem_object *frame,
                                  const struct ciuki_drm_present *record, const struct ciuki_drm_info *lease,
                                  const struct fb_device *fb, const uint32_t (*rect)[6], unsigned count,
                                  unsigned mode);
    /* fx-radeonops final round (appended, optional; lead review of
     * fx-drmrender, finding 3): the lease holder's file was released
     * (ld_close, after linuxdrm_close succeeded; an unwound release keeps
     * the client and does not call it). The owner gives back at once what
     * it took for that client's lease alone (the Radeon KMS owner's DRI2
     * back and window back), not at the unreserve: fx-drmrender's render
     * clients keep the device reserved after the lease holder closes. A
     * render client's close (fx-drmrender ld_open_render, c->render) never
     * calls it. Same context as the unreserve that follows a last close
     * (drm.c drm_close_excluded). fx-radeonops review Low 3: also called
     * once when an OPEN is refused after the owner's layout succeeded
     * (ld_open: window present missing, device unbound, no memory, the
     * file's open or authentication refused): the layout's buffers go back
     * at once, as drm.c's rollback unreserve would not run while render
     * clients keep the device reserved. Never for a QUERY, a refusing
     * layout or a render client's open. */
    void (*client_closed)(void *ctx);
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
 * linuxdrm_ciuki_present_view_end. Release errors retain the view: the owner
 * must retain its record/backing and contain the device. Only inside the
 * present_bo hook. */
CKM_EXPORT int linuxdrm_ciuki_present_view(struct linuxdrm_file *, const struct ciuki_drm_present *, struct linuxdrm_bo_view *);
CKM_EXPORT int linuxdrm_ciuki_present_view_end(struct linuxdrm_file *, struct linuxdrm_bo_view *);
/* fx-gpuhist round 26 (lead decision 2): the CPU convert-copy of a frame whose 16-bit layout is not the screen's
 * (an owner's present_bo or present_window_convert, after its port's own wait for the object to be idle and with
 * the screen's writer handed over). `frame` is the held object, or NULL to resolve record->handle. rect[i] =
 * {source x, y in the record's plane, destination x, y on the screen, width, height} as drm_window_rects,
 * count <= R3D_WINDOW_BOXES; every row of the record must lie inside the object (-EINVAL), -ENOENT for an unknown
 * handle, -EOPNOTSUPP when the object has no CPU view (the module provides no vmap) or the screen no linear
 * mapping; drm_convert_copy's contract otherwise (checks every rectangle, reads the frame once, writes the screen
 * once, never reads it). Only inside a present hook. */
CKM_EXPORT int linuxdrm_ciuki_convert_frame(struct linuxdrm_file *, struct drm_gem_object *frame,
                                            const struct ciuki_drm_present *record, const struct fb_device *fb,
                                            const uint32_t (*rect)[6], unsigned count, unsigned mode);
#endif
