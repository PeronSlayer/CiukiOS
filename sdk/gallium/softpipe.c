/* SPDX-License-Identifier: MIT
 * fx-gpuplat: the software Gallium family, Mesa 21.3.9 softpipe on the
 * CiukiOS software winsys. Screen creation follows the upstream OSMesa
 * target (src/gallium/targets/osmesa/target.c) with softpipe named
 * directly (softpipe_create_screen, sp_public.h) instead of the
 * GALLIUM_DRIVER environment choice of inline_sw_helper.h, so the
 * provider never depends on the environment. Presentation is the drisw
 * frontend's path (drisw_present_texture -> screen->flush_frontbuffer ->
 * winsys displaytarget_display). */
#include <errno.h>
#include <stdbool.h>
#include "ciuki_gallium.h"
#include "pipe/p_compiler.h"
#include "frontend/sw_winsys.h"
#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "softpipe/sp_public.h"
#include "softpipe/sp_screen.h"
#include "util/format/u_format.h"

static struct pipe_screen *screen_create(const struct cm_display *d) {
    (void)d;
    struct sw_winsys *ws = cg_sw_winsys_create();
    if (!ws)
        return NULL;
    struct pipe_screen *screen = softpipe_create_screen(ws);
    if (!screen)
        ws->destroy(ws); /* softpipe_destroy_screen destroys it otherwise */
    return screen;
}

static int present(const struct cm_display *d, struct pipe_screen *screen, struct pipe_context *pipe,
                   struct pipe_resource *color) {
    if (!d || !screen || !color || d->read_only)
        return -EINVAL;
    unsigned bpp = util_format_get_blocksize(color->format);
    uint64_t last = (uint64_t)d->front + (uint64_t)(d->height - 1) * d->color_pitch + (uint64_t)d->width * bpp;
    if (!d->framebuffer || bpp * 8u != d->color_bits || color->width0 != d->width ||
        color->height0 != d->height || d->color_pitch < (uint64_t)d->width * bpp || last > d->framebuffer_bytes)
        return -EINVAL;
    struct sw_winsys *ws = softpipe_screen(screen)->winsys;
    uint64_t before = cg_sw_winsys_presented(ws);
    screen->flush_frontbuffer(screen, pipe, color, 0, 0, (void *)d, NULL);
    /* A resource without a display target (not created with
     * PIPE_BIND_DISPLAY_TARGET) presents nothing: report it, never a frame
     * that did not reach the display. */
    return cg_sw_winsys_presented(ws) - before == (uint64_t)d->width * bpp * d->height ? 0 : -EIO;
}

const struct cg_family cg_softpipe_family = {
    .id = CG_FAMILY_SOFTPIPE,
    .name = "softpipe",
    .screen_create = screen_create,
    .present = present,
};
