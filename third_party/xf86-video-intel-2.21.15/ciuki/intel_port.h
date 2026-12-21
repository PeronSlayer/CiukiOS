/* Private kernel interface. SPDX-License-Identifier: MIT */
#ifndef CIUKI_INTEL_PORT_H
#define CIUKI_INTEL_PORT_H
#include "../../../src/kernel/drivers/video/xddx/include/xddx_port.h"
int intel_ddx_open(const struct xddx_pci *, const struct xddx_services *,
                   const struct xddx_option *, unsigned, struct xddx **);
int intel_ddx_enter(struct xddx *p, const struct xddx_layout *l, const struct xddx_mode *m);
int intel_ddx_destroy(struct xddx *p);
const char *intel_ddx_fault(const struct xddx *p);
int intel_ddx_leave(struct xddx *p);
int intel_ddx_close(struct xddx *p);
int intel_ddx_sync(struct xddx *p);
int intel_ddx_handoff_3d(struct xddx *p);
int intel_ddx_handback_2d(struct xddx *p);
int intel_ddx_fill(struct xddx *p, int x, int y, int w, int h, uint32_t pixel);
int intel_ddx_copy(struct xddx *p, int sx, int sy, int dx, int dy, int w, int h);
int intel_ddx_pattern(struct xddx *p, int x, int y, int w, int h, const uint8_t pattern[8], uint32_t fg, uint32_t bg);
int intel_ddx_expand(struct xddx *p, int x, int y, int w, int h, const uint8_t *bits, unsigned stride, uint32_t fg, uint32_t bg);
int intel_ddx_cursor_image(struct xddx *p, const uint8_t source[512], const uint8_t mask[512]);
int intel_ddx_cursor_colors(struct xddx *p, uint32_t bg, uint32_t fg);
int intel_ddx_cursor_move(struct xddx *p, int x, int y);
int intel_ddx_cursor_show(struct xddx *p, bool show);
int intel_ddx_dpms(struct xddx *p, int mode);
int intel_ddx_palette(struct xddx *p, unsigned first, unsigned count, const uint8_t *rgb);
unsigned intel_ddx_capabilities(const struct xddx *);
/* The running screen's displayWidth (pixels), as xf86ValidateModes and
 * I810DRIScreenInit chose it; 0 without an open screen. fx-intelops round 6. */
unsigned intel_ddx_display_width(const struct xddx *);
/* fx-intelops round 6: what the X server's DRI1 screen gives a direct
 * client, read as xorg-server 1.7.7 glx/glxdri.c __glXDRIscreenProbe does
 * (DRIQueryDirectRenderingCapable, DRIOpenConnection's SAREA handle,
 * DRIGetDeviceInfo's I810DRIRec from I810DRIScreenInit). -ENODEV when the
 * DDX runs without direct rendering. */
struct intel_ddx_dri_screen {
    uint32_t device_id, width, height, cpp, pitch, pitch_bits;
    uint32_t front_offset, back_offset, depth_offset;
    uint32_t texture_offset, texture_bytes, log_texture_granularity;
    uint32_t sarea_priv_offset;
    uint64_t sarea_token;
};
int intel_ddx_dri_screen(struct xddx *, struct intel_ddx_dri_screen *);
struct cm_i810_glx_wire;
int intel_ddx_glx_request(struct xddx *, const void *, struct cm_i810_glx_wire *, uint32_t bytes);
/* Original AGP front, visible rows only. A successful retain pins the
 * current screen/VT/storage until release, including through GPU faults.
 * Identity is kernel-owned, unique and retained; callbacks borrow no token. */
struct intel_ddx_front {
    uint32_t offset, bytes, pitch, width, height;
    unsigned bpp, depth;
};
typedef int (*intel_ddx_front_fn)(void *, const struct intel_ddx_front *);
int intel_ddx_front_retain(struct xddx *, const void *identity, struct intel_ddx_front *);
int intel_ddx_front_access(struct xddx *, const void *identity, intel_ddx_front_fn, void *);
int intel_ddx_front_release(struct xddx *, const void *identity);
#endif
