/* SPDX-License-Identifier: MIT
 * A system scene on the desktop compositor, without a shell or IPC server.
 * The caller binds the same display services as the desktop, owns the output
 * surface, and paints clipped toolkit content in system_paint. */
#ifndef CIUKI_DU_SCREEN_H
#define CIUKI_DU_SCREEN_H
#include "../desktop/desktop.h"
void du_screen_init(struct desktop *, uint32_t width, uint32_t height);
void du_screen_damage(struct desktop *);
void du_screen_invalidate(struct desktop *);
void du_screen_resync(struct desktop *);
/* Keep a full-screen system dialog reachable when the configured DPI
 * would exceed its physical viewport. Preserve aspect ratio and use the
 * configured scale whenever the minimum content fits. */
static inline unsigned du_screen_dpi(const struct desktop *d, unsigned width, unsigned height)
{
    unsigned dpi=desk_appearance_active ? desk_appearance.dpi : 96;
    unsigned x=d->width*96/width, y=d->height*96/height;
    if (dpi>x) dpi=x;
    if (dpi>y) dpi=y;
    return dpi ? dpi : 1;
}
#endif
