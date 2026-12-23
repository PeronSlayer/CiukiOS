/* UNICHROM.CKM's private entry points of the modesetting DDX port on the
 * Chrome9 module (fx-chromeh6 part 3, D2). SPDX-License-Identifier: MIT */
#ifndef CIUKI_CHROME9_DDX_PORT_H
#define CIUKI_CHROME9_DDX_PORT_H
#include "../../xddx/include/xddx_port.h"
int chrome9_ddx_open(const struct xddx_pci *, const struct xddx_services *, struct xddx **);
int chrome9_ddx_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int chrome9_ddx_leave(struct xddx *);
int chrome9_ddx_destroy(struct xddx *);
int chrome9_ddx_sync(struct xddx *);
/* One nonblocking server turn (xddx_dispatch): the screen's BlockHandler,
 * i.e. the release's msBlockHandler with its DIRTYFB of the damaged root. */
int chrome9_ddx_dispatch(struct xddx *);
bool chrome9_ddx_cursor_capable(const struct xddx *);
/* 32x32 two-colour cursor of the presenter (left pixel in bit 31), shown
 * through the server's core-cursor path to the release's ARGB cursor
 * (xf86_cursors_init with HARDWARE_CURSOR_ARGB, drmmode_load_cursor_argb). */
int chrome9_ddx_cursor_image(struct xddx *, const uint32_t mask[32], const uint32_t image[32],
                             uint32_t bg_rgb, uint32_t fg_rgb);
int chrome9_ddx_cursor_move(struct xddx *, int x, int y);
int chrome9_ddx_cursor_show(struct xddx *, bool);
const char *chrome9_ddx_fault(const struct xddx *);
/* The DDX's front buffer: the dumb object drmmode_create_initial_bos made
 * and drmmode_map_front_bo mapped, scanned out by the module's fixed_iga1
 * CRTC. System memory behind the GART: no linear physical alias. Valid
 * until chrome9_ddx_destroy. */
struct chrome9_ddx_surface {
    void *pixels;
    uint64_t bytes;
    uint32_t pitch, width, height, bpp, depth, fb_id;
};
int chrome9_ddx_surface(struct xddx *, struct chrome9_ddx_surface *);
/* open + enter + surface. On failure *out may retain a partially
 * initialized server for the owner's checked destroy. */
int chrome9_ddx_start(const struct xddx_pci *, const struct xddx_services *, const struct xddx_layout *,
                      const struct xddx_mode *, struct xddx **out, struct chrome9_ddx_surface *);
#endif
