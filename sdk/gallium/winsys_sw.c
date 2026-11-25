/* SPDX-License-Identifier: MIT
 * fx-gpuplat: the CiukiOS software winsys for softpipe (sw_winsys,
 * src/gallium/include/frontend/sw_winsys.h of Mesa 21.3.9). Display targets
 * live in process memory, as in upstream's gdi_sw_winsys.c (Windows GDI)
 * and hgl_sw_winsys.cpp (Haiku); "display" copies a target into the
 * cm_display memory the frontend passes as the context private (the role
 * StretchDIBits plays for the GDI winsys). Shared handles do not exist on
 * this winsys: from_handle/get_handle refuse, as null_sw_winsys.c does. */
#include <stdbool.h>
#include <string.h>
#include "ciuki_gallium.h"
#include "pipe/p_compiler.h"
#include "pipe/p_format.h"
#include "pipe/p_state.h"
#include "frontend/sw_winsys.h"
#include "util/format/u_format.h"
#include "util/u_math.h"
#include "util/u_memory.h"

struct cg_displaytarget {
    enum pipe_format format;
    unsigned width, height, stride;
    size_t bytes;
    void *data;
};

struct cg_sw_winsys {
    struct sw_winsys base;
    uint64_t presented;
};

static struct cg_displaytarget *dt_cast(struct sw_displaytarget *dt) { return (struct cg_displaytarget *)dt; }

static bool format_supported(struct sw_winsys *ws, unsigned usage, enum pipe_format format) {
    (void)ws; (void)usage;
    /* The two CiukiOS present formats (CIUKI_PRESENT_XRGB8888/RGB565);
     * B8G8R8A8 is the same memory layout as XRGB8888 with alpha kept. */
    return format == PIPE_FORMAT_B8G8R8X8_UNORM || format == PIPE_FORMAT_B8G8R8A8_UNORM ||
           format == PIPE_FORMAT_B5G6R5_UNORM;
}

static struct sw_displaytarget *dt_create(struct sw_winsys *ws, unsigned usage, enum pipe_format format,
                                          unsigned width, unsigned height, unsigned alignment,
                                          const void *front_private, unsigned *stride) {
    (void)usage; (void)front_private;
    if (!format_supported(ws, usage, format) || !width || !height || width > 16384 || height > 16384)
        return NULL;
    struct cg_displaytarget *dt = CALLOC_STRUCT(cg_displaytarget);
    if (!dt)
        return NULL;
    unsigned row = util_format_get_stride(format, width);
    dt->format = format;
    dt->width = width;
    dt->height = height;
    dt->stride = alignment > 1 ? align(row, alignment) : row;
    dt->bytes = (size_t)dt->stride * util_format_get_nblocksy(format, height);
    dt->data = align_malloc(dt->bytes, 64);
    if (!dt->data) {
        FREE(dt);
        return NULL;
    }
    memset(dt->data, 0, dt->bytes);
    *stride = dt->stride;
    return (struct sw_displaytarget *)dt;
}

static struct sw_displaytarget *dt_from_handle(struct sw_winsys *ws, const struct pipe_resource *templat,
                                               struct winsys_handle *whandle, unsigned *stride) {
    (void)ws; (void)templat; (void)whandle; (void)stride;
    return NULL;
}

static bool dt_get_handle(struct sw_winsys *ws, struct sw_displaytarget *dt, struct winsys_handle *whandle) {
    (void)ws; (void)dt; (void)whandle;
    return false;
}

static void *dt_map(struct sw_winsys *ws, struct sw_displaytarget *dt, unsigned flags) {
    (void)ws; (void)flags;
    return dt_cast(dt)->data;
}

static void dt_unmap(struct sw_winsys *ws, struct sw_displaytarget *dt) { (void)ws; (void)dt; }

/* Copy the target (or its sub-box) into the display plane. Every byte
 * written is inside framebuffer[front .. front + (rows-1)*pitch + row
 * bytes), checked against framebuffer_bytes; a display that does not
 * describe a plane of the target's pixel size receives nothing. */
static void dt_display(struct sw_winsys *ws, struct sw_displaytarget *target, void *context_private,
                       struct pipe_box *box) {
    struct cg_sw_winsys *self = (struct cg_sw_winsys *)ws;
    struct cg_displaytarget *dt = dt_cast(target);
    const struct cm_display *d = context_private;
    if (!d || !d->framebuffer || d->read_only)
        return;
    unsigned bpp = util_format_get_blocksize(dt->format);
    if (bpp * 8u != d->color_bits)
        return;
    unsigned x0 = 0, y0 = 0, x1 = MIN2(dt->width, d->width), y1 = MIN2(dt->height, d->height);
    if (box) {
        x0 = (unsigned)MAX2(box->x, 0);
        y0 = (unsigned)MAX2(box->y, 0);
        x1 = MIN2(x1, (unsigned)MAX2(box->x + box->width, 0));
        y1 = MIN2(y1, (unsigned)MAX2(box->y + box->height, 0));
    }
    if (x0 >= x1 || y0 >= y1)
        return;
    uint64_t last = (uint64_t)d->front + (uint64_t)(y1 - 1) * d->color_pitch + (uint64_t)x1 * bpp;
    if (d->color_pitch < (uint64_t)d->width * bpp || last > d->framebuffer_bytes)
        return;
    size_t bytes = (size_t)(x1 - x0) * bpp;
    for (unsigned y = y0; y < y1; y++) {
        memcpy(d->framebuffer + d->front + (size_t)y * d->color_pitch + (size_t)x0 * bpp,
               (const unsigned char *)dt->data + (size_t)y * dt->stride + (size_t)x0 * bpp, bytes);
    }
    self->presented += (uint64_t)bytes * (y1 - y0);
}

static void dt_destroy(struct sw_winsys *ws, struct sw_displaytarget *target) {
    (void)ws;
    struct cg_displaytarget *dt = dt_cast(target);
    align_free(dt->data);
    FREE(dt);
}

static void ws_destroy(struct sw_winsys *ws) { FREE(ws); }

struct sw_winsys *cg_sw_winsys_create(void) {
    struct cg_sw_winsys *ws = CALLOC_STRUCT(cg_sw_winsys);
    if (!ws)
        return NULL;
    ws->base.destroy = ws_destroy;
    ws->base.is_displaytarget_format_supported = format_supported;
    ws->base.displaytarget_create = dt_create;
    ws->base.displaytarget_from_handle = dt_from_handle;
    ws->base.displaytarget_get_handle = dt_get_handle;
    ws->base.displaytarget_map = dt_map;
    ws->base.displaytarget_unmap = dt_unmap;
    ws->base.displaytarget_display = dt_display;
    ws->base.displaytarget_destroy = dt_destroy;
    return &ws->base;
}

uint64_t cg_sw_winsys_presented(const struct sw_winsys *ws) {
    return ws ? ((const struct cg_sw_winsys *)ws)->presented : 0;
}
