/* Scoped fbdev provider over the actual KMS front and TTM mapping.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "kms_front.h"
#include <ciuki/kernel.h>
#include <ciuki/mm.h>
#include "../linuxdrm/linuxdrm.h"

_Static_assert(LINUXDRM_CACHING_WC == VMM_CACHE_WC, "shared WC encoding");
_Static_assert(LINUXDRM_CACHING_UC == VMM_CACHE_UC, "shared UC encoding");
/* Exact UAPI little-endian layout codes, libdrm 2.4.110 drm_fourcc.h
 * lines 133, 143 and 151. Do not pull its Linux/BSD host headers into CKM. */
#define NATIVE_FOURCC(a,b,c,d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)

struct mapped_front {
    fbdev_native_map_fn fn;
    void *ctx;
    unsigned int view_width, view_height;   /* c23 */
};
static int front_pixels(void *ctx, void *pixels, const struct radeon_kms_front *front)
{
    struct mapped_front *q = ctx;
    linuxdrm_u64 physical = 0;
    int applied = -1;
    /* This query stays inside the real BO reservation/map/layer operation.
     * No physical/cache assertion is inferred from the TTM request. */
    int e = linuxdrm_iomap_query(pixels, front->bytes, &physical, &applied);
    if (e) return e;
    if (physical != front->physical || physical > UINT32_MAX || front->bytes > UINT32_MAX ||
        front->bytes > UINT32_MAX - physical) return -EINVAL;
    struct fb_device frame = {.mapped = pixels, .phys = (uint32_t)physical, .size = (uint32_t)front->bytes,
        .width = front->width, .height = front->height, .pitch = front->pitch, .present = true,
        .blue_pos = 0};
    /* c23: a mode smaller than the screen shows the front's top-left window. */
    if (q->view_width || q->view_height) {
        if (!q->view_width || !q->view_height || q->view_width > front->width || q->view_height > front->height)
            return -EINVAL;
        frame.width = q->view_width;
        frame.height = q->view_height;
        frame.size = front->pitch * q->view_height;
    }
    switch (front->format) {
    case NATIVE_FOURCC('X','R','2','4'):
        frame.bpp = 32; frame.red_size = frame.green_size = frame.blue_size = frame.rsvd_size = 8;
        frame.red_pos = 16; frame.green_pos = 8; frame.rsvd_pos = 24;
        break;
    case NATIVE_FOURCC('R','G','1','6'):
        frame.bpp = 16; frame.red_size = frame.blue_size = 5; frame.green_size = 6;
        frame.red_pos = 11; frame.green_pos = 5;
        break;
    case NATIVE_FOURCC('X','R','1','5'):
        frame.bpp = 16; frame.red_size = frame.green_size = frame.blue_size = 5; frame.rsvd_size = 1;
        frame.red_pos = 10; frame.green_pos = 5; frame.rsvd_pos = 15;
        break;
    default: return -EINVAL;
    }
    return q->fn(q->ctx, &frame, applied);
}
int radeon_kms_native_front_access(void *ctx, fbdev_native_map_fn map, void *map_ctx)
{
    if (!ctx || !map) return -EINVAL;
    const struct radeon_kms_native_front *front = ctx;
    struct mapped_front q = {.fn = map, .ctx = map_ctx, .view_width = front->view_width,
                             .view_height = front->view_height};
    return radeon_kms_ddx_front_access(front->fd, &front->bo, front_pixels, &q);
}
