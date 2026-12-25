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
 *   handback (fx-r300 c22, design 21.35, replacing c19's unload): as Linux
 *     keeps radeon.ko and its clients across a VT switch, the module stays
 *     loaded: the 3D provider record goes away (clients and the DRI2 back
 *     kept, requests wait), the publication is withdrawn, the front
 *     released, the server leaves its VT (LeaveVT: DRM master dropped),
 *     the module is frozen for the firmware (radeon_pmops_freeze, bus
 *     mastering off) and the aperture quiesced with that proof (frozen, no
 *     aperture mapping live). A module that cannot be frozen takes the c19
 *     path: clients closed, CloseScreen and exit, unload, quiesce.
 *   restore: fbdev_aperture_restore with the confirmed firmware frame, then
 *     BAR2 given back (the firmware mode's 2D owner takes it, as after
 *     c19); a frozen module is then SUSPENDED (its interrupt action off).
 *     Every later step on it claims BAR2 again first (rehost).
 *   handover from SUSPENDED: BAR2 and the aperture again, the module thawed
 *     (radeon_pmops_thaw: re-post, startup, every CRTC's mode forced), the
 *     server back on its VT (EnterVT: master, desired modes) when the
 *     firmware layout and mode are the server's, a new server on the same
 *     module otherwise (new epoch), then the front, publication and attach
 *     as at a first hand-over, and the provider record back. Any failure
 *     unloads the module and leaves the aperture owed, as c19.
 *   release (optional op): drop what a hand-back kept (provider withdrawn,
 *     the away server's exit, the frozen module's unload, BAR2), for a
 *     transaction whose next owner needs the device (a present lease).
 * The environment (the provider host, the X server's services) comes from
 * kms_host.c in the kernel and from the module model in the host tests. */
#ifndef CIUKI_RADEON2D_KMS_WORKER_H
#define CIUKI_RADEON2D_KMS_WORKER_H
#include <ciuki/display_driver.h>
#include <ciuki/display_kms.h>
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
    RADEON_KMS_WORKER_ATTACHED, RADEON_KMS_WORKER_QUIESCED,
    RADEON_KMS_WORKER_SUSPENDED   /* c22: firmware frame restored, module frozen (IRQ off), server away, BAR2 given back */
};

struct radeon_kms_worker {
    struct radeon_kms_worker_env env;
    struct display_kms_provider scanout;
    enum radeon_kms_worker_stage stage;
    struct radeon_kms_provider_host host;
    struct fbdev_aperture_lease lease;
    gen_t publication;
    struct xddx *server;
    struct radeon_kms_native_front front;
    /* A resize whose old and replacement front both refused release. */
    struct radeon_kms_native_front pending_front;
    bool pending_front_live;
    struct fb_device frame;
    struct radeon2d_kms_ops ops;
    struct radeon_kms_backend_provider provider;   /* c21: given while attached */
    bool provided;
    const char *reason;
    int error;
    unsigned handovers, handbacks, restores, failures;
    /* c22 */
    bool frozen;                       /* the module is frozen for the firmware */
    bool hosted;                       /* BAR2 claimed and mapped (env.host) */
    struct xddx_layout layout;         /* the server's screen */
    struct xddx_mode mode;
    uint32_t epoch;                    /* the server's screen instance (provider record) */
    uint32_t invalidations;            /* c24: DRI2 invalidations of that screen (mode or size set through it) */
    unsigned freezes, resumes, restarts, releases, freeze_refusals;
    unsigned mode_sets, mode_failures;   /* c23 (21.38): lease modes through the server */
    /* c24 (21.44): the screen's size before the first RandR resize (0: not
     * resized), restored when a lease mode of that size comes back. */
    unsigned home_width, home_height, resizes;
};

/* Firmware layouts ATI's KMS driver accepts (kms_mode_valid) and fbdev can
 * attach (16/32 bpp): 0 or -EINVAL. c25 (design 21.45): the server's
 * layout pitch is ATI's own displayWidth for the mode's width
 * (CIUKI_RADEON_KMS_PITCH), not the firmware's pitch. */
int radeon_kms_worker_layout(const struct fb_device *firmware, struct xddx_layout *layout, struct xddx_mode *mode);
/* Registers the worker with the display (display_kms_register). The record
 * and env are retained until radeon_kms_worker_unregister. */
int radeon_kms_worker_register(struct radeon_kms_worker *, const struct radeon_kms_worker_env *);
/* -EBUSY while the scanout is attached or handed back without restore; a
 * SUSPENDED worker drops what it kept first (provider, server, module). */
int radeon_kms_worker_unregister(struct radeon_kms_worker *);
#endif
