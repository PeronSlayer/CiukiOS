/* Private display glue of RADEON.CKM; no userspace or SDK ABI.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * fx-r300 continuation 19 (docs/design/f7-family-radeon-r300.md 21.30): the
 * RADEON.CKM worker, the display's KMS scanout provider on R300/R4xx. It is
 * registered with core/display.c (display_kms_register), which runs its
 * three steps inside its own mode-change transactions (P2):
 *   handover: BAR2 for the provider host, the aperture lease
 *     (fbdev_change_take_aperture), radeon_kms_provider_load, ATI's KMS
 *     activation with the firmware mode as the desired mode, the scanout's
 *     front retained (radeon_kms_ddx_front_acquire: the pin), published
 *     (fbdev_native_publish) and attached as the frame (fbdev_native_attach,
 *     P1) with the owner's accel_ops (kms_ddx.c). Every failure undoes the
 *     steps already taken; once the lease was taken it is left quiesced and
 *     *firmware_owed tells the display to set the firmware mode and call
 *     restore.
 *   handback: withdraw, front release, deactivation (CloseScreen and the
 *     server's exit), provider unload (bus mastering off, read back), then
 *     fbdev_aperture_quiesce with the provider's stopped proof.
 *   restore: fbdev_aperture_restore with the confirmed firmware frame, then
 *     BAR2 given back.
 * The environment (the provider host, the X server's services) comes from
 * kms_host.c in the kernel and from the module model in the host tests. */
#ifndef CIUKI_RADEON2D_KMS_WORKER_H
#define CIUKI_RADEON2D_KMS_WORKER_H
#include <ciuki/display_driver.h>
#include <ciuki/fbdev_native.h>
#include "kms_ddx.h"
#include "kms_front.h"
#include "kms_owner.h"
#include "../radeon_kms/provider.h"

struct radeon_kms_worker_env {
    void *ctx;
    /* Step 1: claim and map BAR2 and fill the provider host (identity,
     * register window, config/ROM, io maps, quarantine). 0 or -errno with
     * nothing kept. */
    int (*host)(void *ctx, struct radeon_kms_provider_host *out);
    /* The aperture lease the module's io maps address (NULL: released). */
    void (*aperture)(void *ctx, const struct fbdev_aperture_lease *lease);
    /* BAR2 given back (after the firmware frame is restored, or before
     * anything else was taken). */
    void (*host_release)(void *ctx);
    const struct xddx_services *services;   /* alloc/free/log/now; no map, register or port */
    struct xddx_pci pci;
    uint32_t aperture_base, aperture_bytes; /* BAR0 and the VRAM the module owns */
    unsigned pid;                           /* the display server's DRM lease owner */
    /* fx-r300 c21 (design 21.34): the server's PRESENT operations for the
     * 3D backend, given after the attach and withdrawn (NULL) first at the
     * hand-back (kms_host.c: radeon_kms_backend_operations.provide).
     * NULL: no 3D on the provider. */
    void (*present)(void *ctx, const struct radeon_kms_backend_provider *);
};

enum radeon_kms_worker_stage {
    RADEON_KMS_WORKER_IDLE, RADEON_KMS_WORKER_REGISTERS, RADEON_KMS_WORKER_LEASE, RADEON_KMS_WORKER_LOADED,
    RADEON_KMS_WORKER_ACTIVE, RADEON_KMS_WORKER_FRONT, RADEON_KMS_WORKER_PUBLISHED, RADEON_KMS_WORKER_OPS,
    RADEON_KMS_WORKER_ATTACHED, RADEON_KMS_WORKER_QUIESCED
};

struct radeon_kms_worker {
    struct radeon_kms_worker_env env;
    struct display_kms_scanout scanout;
    enum radeon_kms_worker_stage stage;
    struct radeon_kms_provider_host host;
    struct fbdev_aperture_lease lease;
    gen_t publication;
    struct xddx *server;
    struct radeon_kms_native_front front;
    struct fb_device frame;
    struct radeon2d_kms_ops ops;
    struct radeon_kms_backend_provider provider;   /* c21: given while attached */
    bool provided;
    const char *reason;
    int error;
    unsigned handovers, handbacks, restores, failures;
};

/* Firmware layouts ATI's KMS driver accepts (kms_mode_valid) and fbdev can
 * attach (16/32 bpp): 0 or -EINVAL. */
int radeon_kms_worker_layout(const struct fb_device *firmware, struct xddx_layout *layout, struct xddx_mode *mode);
/* Registers the worker with the display (display_kms_register). The record
 * and env are retained until radeon_kms_worker_unregister. */
int radeon_kms_worker_register(struct radeon_kms_worker *, const struct radeon_kms_worker_env *);
/* -EBUSY while the scanout is attached or handed back without restore. */
int radeon_kms_worker_unregister(struct radeon_kms_worker *);
#endif
