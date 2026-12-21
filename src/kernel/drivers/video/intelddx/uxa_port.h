/* xf86-video-intel 2.21.15 UXA on the one native X server, over the Linux
 * i915 module's primary DRM file (fx-intelops round 4). Private interface
 * of INTEL.CKM; no userspace or SDK ABI. SPDX-License-Identifier: MIT
 *
 * Every entry runs on the serialized display/DRM owner, inside its native
 * DDX execution scope (intel_i915_ddx_call): the driver's BO mappings are
 * the native kernel aliases of that scope. Errors are negative errno.
 *
 *   intel_uxa_start   intelModuleData's DriverRec through the server:
 *                     PciProbe (intel_pci_probe), PreInit (I830PreInit),
 *                     ScreenInit (I830ScreenInit, which ends in
 *                     I830EnterVT: DRM master, xf86SetDesiredModes on the
 *                     driver's front BO), then the front's description.
 *   intel_uxa_fill    the UXA solid hooks of the screen pixmap
 *   intel_uxa_copy    (check_solid/prepare_solid/solid/done_solid, the copy
 *                     ones likewise), then the batch submitted
 *                     (intel_batch_submit, as the flush callback does).
 *   intel_uxa_sync    the batch submitted and the front BO moved to the GTT
 *                     domain for CPU writes (libdrm-intel
 *                     drm_intel_bo_wait_rendering).
 *   intel_uxa_leave/enter  LeaveVT (DropMaster) / EnterVT (SetMaster and the
 *                     desired modes); intel_uxa_destroy CloseScreen and the
 *                     driver's FreeScreen through the server. */
#ifndef CIUKI_INTEL_UXA_PORT_H
#define CIUKI_INTEL_UXA_PORT_H
#include <stdint.h>
#include "../xddx/include/xddx_port.h"

/* The driver's front BO (intel->front_buffer) as UXA created it: its GEM
 * handle on the server's primary file, its layout and the I915_TILING_*
 * the driver chose (X tiling by default, upstream's INTEL_TILING_FB). The
 * display owner finds the same object as the CRTC's scanout in the module
 * (i915_port_scanout, by that handle on that file) and checks they agree. */
struct intel_uxa_surface {
    uint32_t handle;
    uint32_t width, height, pitch, bpp, depth, tiling;
    uint64_t bytes;
};
int intel_uxa_start(const struct xddx_pci *, const struct xddx_services *, const struct xddx_layout *,
                    const struct xddx_mode *, struct xddx **out, struct intel_uxa_surface *);
int intel_uxa_surface(struct xddx *, struct intel_uxa_surface *);
int intel_uxa_fill(struct xddx *, int x, int y, int w, int h, uint32_t pixel);
int intel_uxa_copy(struct xddx *, int sx, int sy, int dx, int dy, int w, int h);
int intel_uxa_sync(struct xddx *);
int intel_uxa_leave(struct xddx *);
int intel_uxa_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int intel_uxa_destroy(struct xddx *);
int intel_uxa_destroy_ready(struct xddx *);
/* After the owner's module stop/idle proof only: discard this failed X
 * generation through original CloseScreen, without submitting its pending
 * CPU-side batch. Failure retains the server for containment. */
int intel_uxa_retire(struct xddx *);
/* A GL client's frame (its object by flink `name`, `pitch` bytes per row,
 * width x height, no offset: a DRI2 buffer has none) onto a window at
 * (x, y) of the screen whose visible boxes (screen coordinates) are `boxes`: the driver's DRI2 copy
 * (I830DRI2CopyRegion) of a WindowRec, submitted and awaited. -EINVAL,
 * -ENOENT (no such name), -ENOMEM, -EBUSY, -EIO (a latched fault). */
struct intel_uxa_box { int16_t x1, y1, x2, y2; };   /* regionstr.h BoxRec's layout */
int intel_uxa_present(struct xddx *, uint32_t name, uint32_t pitch, uint32_t width, uint32_t height,
                      int x, int y, const struct intel_uxa_box *boxes, unsigned count);
/* The DRM provider's file of the driver's primary fd (xddx_drm_file_of),
 * NULL before PreInit opened it or after FreeScreen closed it. */
void *intel_uxa_drm_file(struct xddx *);
const char *intel_uxa_fault(const struct xddx *);
#endif
