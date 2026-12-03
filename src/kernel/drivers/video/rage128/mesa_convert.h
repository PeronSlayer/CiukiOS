/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 26 (lead decision 2): when does the Rage 128 client's RGB565 colour plane meet a desktop of the other
 * 16-bit layout (X1R5G5B5; user32 reports it as 16 bpp, the framebuffer's bpp may read 15), so that the copy converts it
 * (mesa_owner.c convert_rects) instead of blitting it. DRM_CONVERT_NONE for every layout the BITBLT serves as before. */
#ifndef CIUKI_R128_MESA_CONVERT_H
#define CIUKI_R128_MESA_CONVERT_H
#include <ciuki/fbdev.h>
#include "mesa_drm.h"
#include "../drm/drm.h"
static inline unsigned r128_mesa_convert_mode(const struct r128_mesa_config *c,const struct fb_device *fb)
{
    if(!c || !fb || c->color_bits!=16 || (fb->bpp!=16 && fb->bpp!=15)) return DRM_CONVERT_NONE;
    if(fb->red_size!=5 || fb->green_size!=5 || fb->blue_size!=5 || fb->red_pos!=10 || fb->green_pos!=5 || fb->blue_pos) return DRM_CONVERT_NONE;
    return drm_frame_conversion(fb,false);
}
#endif
