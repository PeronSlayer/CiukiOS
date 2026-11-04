/* Keep retained 3D claims disjoint from every listed linear scanout.
 * Original CiukiOS policy; no device register programming.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RENDER3D_SCANOUT_H
#define CIUKI_RENDER3D_SCANOUT_H
#include <ciuki/kernel.h>
#include <ciuki/fbdev.h>

static inline uint32_t render3d_scanout_bytes(const struct fb_device *fb)
{
    if (!fb || g_boot.display.mode_count>CBI_DISPLAY_MAX) return UINT32_MAX;
    uint32_t bytes=fb->size;
    for (unsigned i=0;i<g_boot.display.mode_count;i++) {
        const struct ciuki_boot_display_mode *m=&g_boot.display.modes[i];
        if (!m->linear) continue;
        if (!m->width || !m->height || !m->bpp ||
            (uint32_t)m->pitch < (uint32_t)m->width*((m->bpp+7u)/8u)) return UINT32_MAX;
        uint32_t extent=(uint32_t)m->pitch*m->height;
        if (extent>bytes) bytes=extent;
    }
    return bytes>UINT32_MAX-4095u ? UINT32_MAX : (bytes+4095u)&~4095u;
}
#endif
