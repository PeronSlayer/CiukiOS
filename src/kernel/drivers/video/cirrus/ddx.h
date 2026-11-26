/* CiukiOS events on the complete Cirrus DDX. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_CIRRUS_DDX_H
#define CIUKI_CIRRUS_DDX_H
#include <ciuki/display_driver.h>
#include "../../../../../third_party/xf86-video-cirrus-1.5.3/ciuki/cirrus_port.h"
extern const struct display_driver cirrus_driver;
struct cirrus_ddx {
    struct xddx *port;
    struct fb_device fb;
    struct xddx_layout layout;
    struct xddx_mode mode;
    bool shape;
    uint8_t source[512], mask[512];
};
bool cirrus_ddx_describe(uint16_t, const struct fb_device *, struct xddx_layout *, struct xddx_mode *);
unsigned cirrus_ddx_capabilities(struct cirrus_ddx *);
int cirrus_ddx_fill(struct cirrus_ddx *, const struct fb_rect *, uint32_t);
int cirrus_ddx_copy(struct cirrus_ddx *, const struct fb_rect *, int32_t, int32_t);
int cirrus_ddx_pattern(struct cirrus_ddx *, const struct fb_rect *, const uint8_t[8], uint32_t, uint32_t);
int cirrus_ddx_cursor_set(struct cirrus_ddx *, const struct accel_cursor *);
/* CIRRUS.CKM's exit (module.c; kernel-modules.md KM3, KM10.5 step 9): gives
 * the kernel MMIO windows the provider reserved for this load back. */
void cirrus_module_exit(void);
#endif
