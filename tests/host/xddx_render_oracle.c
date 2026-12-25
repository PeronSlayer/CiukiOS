/* An independent oracle for xddx_render_test.c: the same composite done
 * straight with pixman 0.46.4's public API on raw buffers (no X record, no
 * render_pixman.c code). For a pixmap destination without client clip the
 * X composite clip is the pixmap's bounds, which is pixman's own image
 * bound, so the result must match byte for byte.
 * fx-r300 continuation 20. SPDX-License-Identifier: MIT */
#include <pixman.h>
#include <stddef.h>
#include <stdint.h>
#include "xddx_render_oracle.h"

static pixman_image_t *image(const struct oracle_image *i)
{
    if (!i) return NULL;
    pixman_image_t *img;
    if (i->is_solid) {
        uint32_t a = i->solid >> 24, r = (i->solid >> 16) & 255, g = (i->solid >> 8) & 255, b = i->solid & 255;
        pixman_color_t c = {(uint16_t)(r * 257), (uint16_t)(g * 257), (uint16_t)(b * 257), (uint16_t)(a * 257)};
        img = pixman_image_create_solid_fill(&c);
    } else
        img = pixman_image_create_bits((pixman_format_code_t)i->format, i->w, i->h, i->bits, i->stride);
    if (!img) return NULL;
    if (i->transform) {
        struct pixman_transform t;
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) t.matrix[r][c] = i->transform[r * 3 + c];
        pixman_image_set_transform(img, &t);
    }
    static const pixman_repeat_t repeats[] = {PIXMAN_REPEAT_NONE, PIXMAN_REPEAT_NORMAL, PIXMAN_REPEAT_PAD,
                                              PIXMAN_REPEAT_REFLECT};
    pixman_image_set_repeat(img, repeats[i->repeat & 3]);
    pixman_image_set_filter(img, i->filter ? PIXMAN_FILTER_BILINEAR : PIXMAN_FILTER_NEAREST, NULL, 0);
    pixman_image_set_component_alpha(img, i->component_alpha);
    return img;
}
int oracle_composite(int op, const struct oracle_image *s, const struct oracle_image *m, const struct oracle_image *d,
                     int xs, int ys, int xm, int ym, int xd, int yd, int w, int h)
{
    pixman_image_t *si = image(s), *mi = image(m), *di = image(d);
    int ok = si && di && (!m || mi);
    if (ok) pixman_image_composite((pixman_op_t)op, si, mi, di, (int16_t)xs, (int16_t)ys, (int16_t)xm, (int16_t)ym,
                                   (int16_t)xd, (int16_t)yd, (uint16_t)w, (uint16_t)h);
    if (si) pixman_image_unref(si);
    if (mi) pixman_image_unref(mi);
    if (di) pixman_image_unref(di);
    return ok ? 0 : -1;
}
