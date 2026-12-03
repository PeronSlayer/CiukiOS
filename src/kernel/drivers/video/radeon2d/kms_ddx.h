/* Private display glue of RADEON.CKM; no userspace or SDK ABI.
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * fx-r300 continuation 18 (docs/design/f7-family-radeon-r300.md 21.29):
 * the display owner's accel_ops on the ATI 6.14.6 KMS server that
 * ciuki_radeon_kms_activate returned, the rage128 ddx.c pattern on the
 * shared server's entry points (xddx_port.h): solid fill and copy through
 * the screen's EXA hooks (RADEONPrepareSolid/Solid, RADEONPrepareCopy/Copy),
 * each completed as upstream completes work before a CPU access
 * (ciuki_radeon_kms_idle: radeon_cs_flush_indirect, then the front BO
 * waited for), the cursor through drmmode's CRTC cursor (xf86_cursors_init,
 * the ramdac record of xddx_cursor_set), DPMS through the server's DPMSSet
 * (drmmode_output_dpms), and the power pair as LeaveVT/EnterVT. EXA has no
 * mono 8x8 pattern fill: pattern_rect is -EOPNOTSUPP (nothing submitted). */
#ifndef CIUKI_RADEON2D_KMS_DDX_H
#define CIUKI_RADEON2D_KMS_DDX_H
#include <ciuki/accel.h>
#include "../../../../../third_party/xf86-video-ati-6.14.6/ciuki/radeon_kms_activation.h"

struct radeon2d_kms_ops {
    struct accel_ops ops;
    struct xddx *server;                 /* ciuki_radeon_kms_activate's instance */
    struct fb_device fb;                 /* the published front's geometry (no mapping) */
    struct xddx_layout layout;
    struct xddx_mode mode;
    bool active, quarantined, cpu_safe, cursor_hidden, away;
    int32_t cursor_x, cursor_y;
    const char *reason;
    uint64_t operations, waits, refusals;
};
/* The ops of an activated server whose front matches fb (geometry and
 * layout; fb->mapped is ignored and never used). 0, or -errno with nothing
 * kept. The caller owns the server; ops.stop leaves it idle, cursor hidden,
 * VT kept (the worker's deactivation is the server's exit). */
int radeon2d_kms_ops_start(struct radeon2d_kms_ops *, struct xddx *, const struct fb_device *fb);
/* After the worker's deactivation: forget the server (nothing touched). */
void radeon2d_kms_ops_end(struct radeon2d_kms_ops *);
#endif
