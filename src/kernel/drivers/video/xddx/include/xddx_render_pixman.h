/* The boundary between the X server's Render picture layer (render.c,
 * compiled with the server's X headers) and pixman (render_pixman.c,
 * compiled with pixman's own headers): fb/fbpict.c of xorg-server 1.7.7
 * split at its one data hand-over. The X half fills these plain records
 * from a PicturePtr exactly as create_bits_picture/set_image_properties
 * read it (fbpict.c 236-363); the pixman half builds the pixman images
 * and composites (fbpict.c 146-185, 210-226, 365-409). No X or pixman type
 * crosses: pixman's and the server's names stay apart, as in
 * pixman_glue.c. fx-r300 continuation 20, f7-family-radeon-r300.md 21.31.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_RENDER_PIXMAN_H
#define XDDX_RENDER_PIXMAN_H
#include <stdint.h>

enum { XDDX_RENDER_BITS = 1, XDDX_RENDER_SOLID = 2 };
struct xddx_render_box { int16_t x1, y1, x2, y2; };
struct xddx_render_image {
    int kind;                       /* XDDX_RENDER_BITS or XDDX_RENDER_SOLID */
    uint32_t format;                /* pict->format: the pixman format code, bpp included */
    int width, height;              /* the pixmap's (create_bits_picture) */
    void *bits;
    int stride;                     /* bytes */
    uint32_t color;                 /* SourcePict solidFill.color (a8r8g8b8) */
    int has_clip, has_client_clip;  /* the destination's composite clip */
    const struct xddx_render_box *clip;
    int clip_count;
    const int32_t *transform;       /* 3x3 xFixed, or NULL */
    int repeat_type;                /* RepeatNone/Normal/Pad/Reflect: render.h values */
    int filter;                     /* PictFilterNearest..Convolution: picturestr.h values */
    const int32_t *filter_params;
    int filter_nparams;
    int component_alpha;
    const struct xddx_render_image *alpha_map;
    int alpha_x, alpha_y;
    int xoff, yoff;                 /* fbGetDrawablePixmap + drawable origin */
};
/* fbComposite's pixman half: 0 composited, -ENOMEM-like negative when an
 * image could not be created (fbComposite then draws nothing, as upstream). */
int xddx_pixman_composite(int op, const struct xddx_render_image *src, const struct xddx_render_image *mask,
                          const struct xddx_render_image *dst, int x_src, int y_src, int x_mask, int y_mask,
                          int x_dst, int y_dst, int width, int height);
/* fbAddTraps's pixman half (fbtrap.c 36-52): traps are xTrap records. */
int xddx_pixman_add_traps(const struct xddx_render_image *dst, int x_off, int y_off, int ntrap, const void *traps);
#endif
