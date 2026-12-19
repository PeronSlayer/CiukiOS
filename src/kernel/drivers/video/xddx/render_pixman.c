/* The pixman half of xorg-server 1.7.7 fb/fbpict.c (fbComposite,
 * create_solid_fill_image, create_bits_picture's pixman calls,
 * set_image_properties, image_from_pict_18, free_pixman_pict), compiled
 * with pixman 0.46.4's own headers like pixman_glue.c. The X half that
 * reads the PicturePtr is render.c; the records are xddx_render_pixman.h.
 * Upstream order and calls are kept; what changes is only where each value
 * comes from (a record field instead of a PicturePtr member).
 * fx-r300 continuation 20, f7-family-radeon-r300.md 21.31.
 * SPDX-License-Identifier: MIT */
#include <pixman-config.h>
#include <stddef.h>
#include "pixman.h"
#include "xddx_render_pixman.h"

/* render.h RepeatNone..RepeatReflect, picturestr.h filter indices. */
enum { REPEAT_NONE, REPEAT_NORMAL, REPEAT_PAD, REPEAT_REFLECT };
enum { FILTER_NEAREST, FILTER_BILINEAR, FILTER_FAST, FILTER_GOOD, FILTER_BEST, FILTER_CONVOLUTION };

static pixman_image_t *image_from_record(const struct xddx_render_image *r, int has_clip, int *xoff, int *yoff);

/* fbpict.c 210-226 create_solid_fill_image. */
static pixman_image_t *create_solid_fill_image(const struct xddx_render_image *r)
{
    pixman_color_t color;
    uint32_t a = (r->color & 0xff000000) >> 24, red = (r->color & 0x00ff0000) >> 16;
    uint32_t g = (r->color & 0x0000ff00) >> 8, b = (r->color & 0x000000ff) >> 0;
    color.alpha = (uint16_t)((a << 8) | a);
    color.red = (uint16_t)((red << 8) | red);
    color.green = (uint16_t)((g << 8) | g);
    color.blue = (uint16_t)((b << 8) | b);
    return pixman_image_create_solid_fill(&color);
}

/* fbpict.c 236-292 create_bits_picture (pixman part). */
static pixman_image_t *create_bits_picture(const struct xddx_render_image *r, int has_clip, int *xoff, int *yoff)
{
    pixman_image_t *image = pixman_image_create_bits((pixman_format_code_t)r->format, r->width, r->height,
                                                     (uint32_t *)r->bits, r->stride);
    if (!image) return NULL;
    *xoff = *yoff = 0; /* fbGetDrawablePixmap of a pixmap drawable */
    if (has_clip) {
        pixman_region16_t clip;
        if (r->has_client_clip) pixman_image_set_has_client_clip(image, 1);
        /* pixman_image_set_clip_region copies the region; the boxes are the
         * picture's pCompositeClip (render.c). */
        if (!pixman_region_init_rects(&clip, (const pixman_box16_t *)r->clip, r->clip_count)) {
            pixman_image_unref(image);
            return NULL;
        }
        int ok = pixman_image_set_clip_region(image, &clip);
        pixman_region_fini(&clip);
        if (!ok) { pixman_image_unref(image); return NULL; }
    }
    *xoff += r->xoff;
    *yoff += r->yoff;
    return image;
}

/* fbpict.c 294-363 set_image_properties. */
static int set_image_properties(pixman_image_t *image, const struct xddx_render_image *r, int has_clip,
                                int *xoff, int *yoff)
{
    if (r->transform) {
        struct pixman_transform t;
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 3; j++) t.matrix[i][j] = r->transform[i * 3 + j];
        if (!has_clip) {
            pixman_transform_translate(&t, NULL, pixman_int_to_fixed(*xoff), pixman_int_to_fixed(*yoff));
            pixman_image_set_transform(image, &t);
            *xoff = 0;
            *yoff = 0;
        } else
            pixman_image_set_transform(image, &t);
    }
    pixman_repeat_t repeat;
    switch (r->repeat_type) {
    default:
    case REPEAT_NONE: repeat = PIXMAN_REPEAT_NONE; break;
    case REPEAT_PAD: repeat = PIXMAN_REPEAT_PAD; break;
    case REPEAT_NORMAL: repeat = PIXMAN_REPEAT_NORMAL; break;
    case REPEAT_REFLECT: repeat = PIXMAN_REPEAT_REFLECT; break;
    }
    pixman_image_set_repeat(image, repeat);
    if (r->alpha_map) {
        int ax = 0, ay = 0;
        pixman_image_t *alpha_map = image_from_record(r->alpha_map, 0, &ax, &ay);
        pixman_image_set_alpha_map(image, alpha_map, (int16_t)r->alpha_x, (int16_t)r->alpha_y);
        if (alpha_map) pixman_image_unref(alpha_map); /* free_pixman_pict */
    }
    pixman_image_set_component_alpha(image, r->component_alpha);
    pixman_filter_t filter;
    switch (r->filter) {
    default:
    case FILTER_NEAREST:
    case FILTER_FAST: filter = PIXMAN_FILTER_NEAREST; break;
    case FILTER_BILINEAR:
    case FILTER_GOOD: filter = PIXMAN_FILTER_BILINEAR; break;
    case FILTER_CONVOLUTION: filter = PIXMAN_FILTER_CONVOLUTION; break;
    }
    pixman_image_set_filter(image, filter, (const pixman_fixed_t *)r->filter_params, r->filter_nparams);
    pixman_image_set_source_clipping(image, 1);
    return 1;
}

/* fbpict.c 366-401 image_from_pict_18. */
static pixman_image_t *image_from_record(const struct xddx_render_image *r, int has_clip, int *xoff, int *yoff)
{
    pixman_image_t *image = NULL;
    if (!r) return NULL;
    if (r->kind == XDDX_RENDER_BITS) image = create_bits_picture(r, has_clip, xoff, yoff);
    else if (r->kind == XDDX_RENDER_SOLID) {
        image = create_solid_fill_image(r);
        *xoff = *yoff = 0;
    }
    if (image) set_image_properties(image, r, has_clip, xoff, yoff);
    return image;
}

/* fbpict.c 146-185 fbComposite after miCompositeSourceValidate (render.c). */
int xddx_pixman_composite(int op, const struct xddx_render_image *src, const struct xddx_render_image *mask,
                          const struct xddx_render_image *dst, int x_src, int y_src, int x_mask, int y_mask,
                          int x_dst, int y_dst, int width, int height)
{
    int src_xoff = 0, src_yoff = 0, msk_xoff = 0, msk_yoff = 0, dst_xoff = 0, dst_yoff = 0;
    pixman_image_t *s = image_from_record(src, 0, &src_xoff, &src_yoff);
    pixman_image_t *m = image_from_record(mask, 0, &msk_xoff, &msk_yoff);
    pixman_image_t *d = image_from_record(dst, 1, &dst_xoff, &dst_yoff);
    int e = -12;
    if (s && d && !(mask && !m)) {
        pixman_image_composite((pixman_op_t)op, s, m, d, (int16_t)(x_src + src_xoff), (int16_t)(y_src + src_yoff),
                               (int16_t)(x_mask + msk_xoff), (int16_t)(y_mask + msk_yoff),
                               (int16_t)(x_dst + dst_xoff), (int16_t)(y_dst + dst_yoff),
                               (uint16_t)width, (uint16_t)height);
        e = 0;
    }
    /* free_pixman_pict: the X half finishes CPU access (render.c). */
    if (s) pixman_image_unref(s);
    if (m) pixman_image_unref(m);
    if (d) pixman_image_unref(d);
    return e;
}

/* fbtrap.c 36-52 fbAddTraps after image_from_pict_18 (pPicture, FALSE, ...)
 * (render.c): pixman_add_traps, then free_pixman_pict. xTrap and
 * pixman_trap_t share their layout, as upstream's cast assumes. 0 done,
 * negative when the image could not be created (nothing drawn, as
 * upstream's early return). */
int xddx_pixman_add_traps(const struct xddx_render_image *dst, int x_off, int y_off, int ntrap, const void *traps)
{
    int image_xoff = 0, image_yoff = 0;
    pixman_image_t *image = image_from_record(dst, 0, &image_xoff, &image_yoff);
    if (!image) return -12;
    pixman_add_traps(image, (int16_t)x_off, (int16_t)y_off, ntrap, (const pixman_trap_t *)traps);
    pixman_image_unref(image);
    return 0;
}
