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

static int cg_drm_wire(void *opaque, cm_exchange exchange, unsigned request, void *data, size_t bytes) {
    if (bytes != CG_DRM_IOC_SIZE(request) || bytes > CIUKI_DRM_IOCTL_ARGUMENT_MAX || (bytes && !data))
        return -EINVAL;
    if (bytes && (uint64_t)(uintptr_t)data + bytes > UINT32_MAX)
        return -EFAULT;
    struct ciuki_drm_ioctl_ref ref = {bytes ? (uint32_t)(uintptr_t)data : 0u, (uint32_t)bytes, 0u, 0u};
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_CONTROL_REF, .resource = request, .bytes = sizeof(ref)};
    return exchange(opaque, &a, &ref);
}

#define CG_WIRE_DRIVER(family) \
    {.id = (family), .wire_control = cg_drm_wire, .transfer_bytes = 65536u, .buffer_objects = 1u}
static const struct cm_driver r300 = CG_WIRE_DRIVER(CG_FAMILY_R300);
static const struct cm_driver nv30 = CG_WIRE_DRIVER(CG_FAMILY_NV30);
static const struct cm_driver svga = CG_WIRE_DRIVER(CG_FAMILY_SVGA);
static const struct cm_driver i915 = CG_WIRE_DRIVER(CG_FAMILY_I915);

const struct cm_driver *const cm_drivers[] = {&r300, &nv30, &svga, &i915, NULL};
