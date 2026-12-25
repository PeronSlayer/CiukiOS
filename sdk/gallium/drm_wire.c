/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 2: the device registry of the Gallium module
 * (sdk/mesa/device.c's cm_drivers[]; docs/design/gpu-platform-complete.md
 * 7.2 and 7.4).
 *
 * Every Gallium hardware family is a whole Linux DRM module behind the
 * kernel's shared layer (src/kernel/drivers/video/linuxdrm): its memory is
 * GEM buffer objects (cm_driver.buffer_objects) and its one wire is
 * CIUKI_DRM_CONTROL_REF with the unchanged Linux request number in
 * `resource` and a ciuki_drm_ioctl_ref naming the caller's argument
 * (_IOC_SIZE bytes, at most CIUKI_DRM_IOCTL_ARGUMENT_MAX), as Linux
 * drm_ioctl receives it; the kernel copies the argument once, the module
 * copies the user memory the argument names itself (copy_from_user), and
 * the argument's reply bytes come back as drm_ioctl copies them (abi.h
 * CIUKI_DRM_CONTROL_REF; adapter.h of the layer). The libdrm personality
 * (libdrm.c) reaches it through display.ioctl.
 *
 * The reserved family numbers of ciuki_gallium.h are listed once here with
 * the shared wire; a lane adds its cg_family to families.c and needs no
 * entry of its own. The 32-bit wire names the caller's memory by address:
 * a 64-bit host build refuses arguments above 4 GiB (-EFAULT) instead of
 * truncating them. */
#include <errno.h>
#include "ciuki_gallium.h"
#include "cg_drm.h"
#include "driver.h"

/* Round 4: the private records are abi.h's (cg_drm.h restates them). */
#define CG_SAME(a, b, f) (__builtin_offsetof(struct a, f) == __builtin_offsetof(struct b, f))
_Static_assert(CG_DRM_IOCTL_MAP == CIUKI_DRM_IOCTL_MAP && CG_DRM_IOCTL_UNMAP == CIUKI_DRM_IOCTL_UNMAP &&
               CG_DRM_IOCTL_PRESENT == CIUKI_DRM_IOCTL_PRESENT, "private request numbers");
_Static_assert(sizeof(struct cg_drm_map) == sizeof(struct ciuki_drm_map) && CG_SAME(cg_drm_map, ciuki_drm_map, offset) &&
               CG_SAME(cg_drm_map, ciuki_drm_map, bytes) && CG_SAME(cg_drm_map, ciuki_drm_map, prot) &&
               CG_SAME(cg_drm_map, ciuki_drm_map, pad) && CG_SAME(cg_drm_map, ciuki_drm_map, address), "map record");
_Static_assert(sizeof(struct cg_drm_unmap) == sizeof(struct ciuki_drm_unmap) &&
               CG_SAME(cg_drm_unmap, ciuki_drm_unmap, address) && CG_SAME(cg_drm_unmap, ciuki_drm_unmap, bytes),
               "unmap record");
_Static_assert(sizeof(struct cg_drm_present) == sizeof(struct ciuki_drm_present) &&
               CG_SAME(cg_drm_present, ciuki_drm_present, handle) && CG_SAME(cg_drm_present, ciuki_drm_present, offset) &&
               CG_SAME(cg_drm_present, ciuki_drm_present, pitch) && CG_SAME(cg_drm_present, ciuki_drm_present, width) &&
               CG_SAME(cg_drm_present, ciuki_drm_present, height) && CG_SAME(cg_drm_present, ciuki_drm_present, cpp),
               "present record");

static int cg_drm_wire(void *opaque, cm_exchange exchange, unsigned request, void *data, size_t bytes) {
    if (bytes != CG_DRM_IOC_SIZE(request) || bytes > CIUKI_DRM_IOCTL_ARGUMENT_MAX || (bytes && !data))
        return -EINVAL;
    if (bytes && (uint64_t)(uintptr_t)data + bytes > UINT32_MAX)
        return -EFAULT;
    struct ciuki_drm_ioctl_ref ref = {bytes ? (uint32_t)(uintptr_t)data : 0u, (uint32_t)bytes, 0u, 0u};
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_CONTROL_REF, .resource = request, .bytes = sizeof(ref)};
    return exchange(opaque, &a, &ref);
}

/* fx-gpuhist round 24 (lead decision 4): window_present, the kernel's
 * shared linuxdrm adapter presents a window drawable's client
 * (linuxdrm/adapter.h PRESENT_WINDOW): the family's present names the
 * finished frame's buffer object (CG_DRM_IOCTL_PRESENT, recorded for the
 * window) and opengl32's windowed swap (PRESENT_WINDOW) has the display
 * owner copy it into the window's visible boxes, as the X server's Present
 * extension copies a DRI3 client's pixmap through the window's clip. */
#define CG_WIRE_DRIVER(family) \
    {.id = (family), .wire_control = cg_drm_wire, .transfer_bytes = 65536u, .window_present = 1u, .buffer_objects = 1u, \
     .render_node = 1u /* fx-drmrender: every whole Linux 6.1 module has DRIVER_RENDER */, .retire = cg_drm_retire}
static const struct cm_driver r300 = CG_WIRE_DRIVER(CG_FAMILY_R300);
static const struct cm_driver nv30 = CG_WIRE_DRIVER(CG_FAMILY_NV30);
static const struct cm_driver svga = CG_WIRE_DRIVER(CG_FAMILY_SVGA);
static const struct cm_driver i915 = CG_WIRE_DRIVER(CG_FAMILY_I915);
/* fx-chromeh6 part 4: the pinned Chrome9 module (chrome9_drv.c driver_features: DRIVER_GEM | DRIVER_MODESET |
 * DRIVER_ATOMIC | DRIVER_RENDER) on the shared layer. */
static const struct cm_driver chrome9 = CG_WIRE_DRIVER(CG_FAMILY_CHROME9);

int cg_drm_wait_vblank(const struct cm_display *d, uint32_t type, uint32_t sequence, uint32_t *count) {
    if (!d || !d->wait_vblank || !count)
        return -95;
    struct ciuki_drm_wait_vblank w = {.type = type, .sequence = sequence};
    int e = d->wait_vblank(d->opaque, &w);
    if (!e)
        *count = w.sequence;
    return e;
}

const struct cm_driver *const cm_drivers[] = {&r300, &nv30, &svga, &i915, &chrome9, NULL};
