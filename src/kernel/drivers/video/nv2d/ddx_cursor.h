/* Native sprite input to the common X server cursor path. No GPU programming.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NV_DDX_CURSOR_H
#define CIUKI_NV_DDX_CURSOR_H
#include <ciuki/accel.h>
#include "ddx/nouveau_port.h"
static uint32_t nv2d_ddx_cursor_rgb(uint32_t pixel, const struct fb_device *fb)
{
    const unsigned size[3]={fb->red_size,fb->green_size,fb->blue_size};
    const unsigned pos[3]={fb->red_pos,fb->green_pos,fb->blue_pos};
    uint32_t rgb=0;
    for (unsigned i=0;i<3;i++) {
        if (!size[i] || size[i]>8 || pos[i]>32-size[i]) return 0;
        uint32_t max=(1u<<size[i])-1;
        rgb=(rgb<<8) | (((pixel>>pos[i])&max)*255u+max/2)/max;
    }
    return rgb;
}
static int nv2d_ddx_cursor_set(struct xddx *p, const struct accel_cursor *c, const struct fb_device *fb)
{
    if (!c || !fb) return -EINVAL;
    uint8_t source[512]={0}, mask[512]={0};
    for (unsigned y=0;y<32;y++) for (unsigned x=0;x<32;x++) {
        uint32_t bit=1u<<(31-x);
        if (c->image[y]&bit) source[y*8+x/8]|=1u<<(x&7);
        if (c->mask[y]&bit) mask[y*8+x/8]|=1u<<(x&7);
    }
    return nouveau_ddx_cursor_image(p,source,mask,
        c->exact_rgb ? c->background_rgb : nv2d_ddx_cursor_rgb(c->background,fb),
        c->exact_rgb ? c->foreground_rgb : nv2d_ddx_cursor_rgb(c->foreground,fb));
}
#endif
