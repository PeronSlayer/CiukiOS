/* SPDX-License-Identifier: MIT
 * Allocation-free snapshot of the physical owner's existing native screen.
 * The caller holds the display reservation; no resource pin is created. */
#ifndef CIUKI_GPUHIST_DRI_SCREEN_H
#define CIUKI_GPUHIST_DRI_SCREEN_H
#include "dri_backend.h"
#include "dri_physical.h"

static inline int gpuhist_dri_native_screen(struct gpuhist_dri_screen_config *out,
                                           const struct gpuhist_dri_physical *p, bool rgba32)
{
    if (!out || !p) return -22;
    struct xddx *port = p->port;
    if (!p->generation || !p->register_token || !p->register_bytes || !port ||
        port != xddx_current || port->fault || port->state != XDDX_ACTIVE ||
        !port->current || !port->current->open) return -13;
    ScrnInfoPtr s = port->current->scrn;
    if (!s || s->scrnIndex < 0 || s->scrnIndex >= (int)XDDX_MAX_SCREENS ||
        port->current != &port->screens[s->scrnIndex] ||
        s->pScreen != &port->current->screen || xf86Screens[s->scrnIndex] != s)
        return -13;
    /* Trident also has original 32-bit RGBA templates on a depth-24 X
     * visual. S3 keeps its 16/16 contract. Never mutate the live screen. */
    if (!((s->depth == 16 && s->bitsPerPixel == 16) ||
          (rgba32 && s->depth == 24 && s->bitsPerPixel == 32)) ||
        p->bpp != (unsigned)s->bitsPerPixel ||
        s->virtualX <= 0 || s->virtualY <= 0 || s->displayWidth < s->virtualX ||
        s->virtualX > 2048 || s->virtualY > 2048 || s->displayWidth > 2048 ||
        (unsigned)s->virtualX != p->width || (unsigned)s->virtualY != p->height ||
        (unsigned)s->displayWidth * (p->bpp / 8) != p->pitch ||
        (uint64_t)p->pitch * p->height != p->visible_bytes ||
        s->videoRam <= 0 || (uint64_t)(unsigned)s->videoRam * 1024 != p->framebuffer_bytes ||
        p->visible_bytes > p->framebuffer_bytes || p->bus > 255 || p->slot > 31 || p->function > 7)
        return -22;
    *out = (struct gpuhist_dri_screen_config){.port=port, .scrn=s, .device=p->device,
        .bus=p->bus, .slot=p->slot, .function=p->function};
    return 0;
}
#endif
