/* NVIDIA family module's private port entry points. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NOUVEAU_PORT_H
#define CIUKI_NOUVEAU_PORT_H
#include "../../xddx/include/xddx_port.h"
int nouveau_ddx_open(const struct xddx_pci *, const struct xddx_services *,
                     const struct xddx_option *, unsigned, struct xddx **);
int nouveau_ddx_enter(struct xddx *, const struct xddx_layout *, const struct xddx_mode *);
int nouveau_ddx_leave(struct xddx *);
int nouveau_ddx_destroy(struct xddx *);
int nouveau_ddx_sync(struct xddx *);
int nouveau_ddx_fill(struct xddx *, int, int, int, int, uint32_t);
int nouveau_ddx_copy(struct xddx *, int, int, int, int, int, int);
bool nouveau_ddx_cursor_capable(const struct xddx *);
int nouveau_ddx_cursor_image(struct xddx *, const uint8_t[512], const uint8_t[512], uint32_t, uint32_t);
int nouveau_ddx_cursor_move(struct xddx *, int, int);
int nouveau_ddx_cursor_show(struct xddx *, bool);
const char *nouveau_ddx_fault(const struct xddx *);
/* Pinned linear KMS front buffer. Lifetime ends only after owner withdrawal
 * and checked destruction; offset is relative to the owner's VRAM BAR. */
struct nouveau_ddx_surface {
    void *pixels;
    uint64_t offset, bytes;
    uint32_t pitch, width, height, bpp, depth;
};
int nouveau_ddx_surface(struct xddx *, struct nouveau_ddx_surface *);
/* Shared production activation, also exercised by the complete GPU model.
 * On failure *out may retain a partially initialized driver for checked
 * teardown by the display owner. */
int nouveau_ddx_start(const struct xddx_pci *, const struct xddx_services *,
                      const struct xddx_layout *, const struct xddx_mode *,
                      struct xddx **out, struct nouveau_ddx_surface *);
/* Grow the DDX-owned GEM scanout before publishing it. Every admitted
 * resident row is inside that same pinned BO; no BAR-tail alias is invented. */
int nouveau_ddx_reserve_rows(struct xddx *,unsigned,struct nouveau_ddx_surface *);
int nouveau_ddx_resident_rows(struct xddx *,unsigned);
#endif
