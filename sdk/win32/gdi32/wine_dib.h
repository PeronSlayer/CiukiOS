/* area3d round 2: gdi32's boundary to the Wine 10.0 DIB engine
 * (third_party/wine/dibdrv, compiled in wine_dibdrv.c). Plain C types only:
 * the Wine translation unit and the rest of gdi32 have different Win32
 * headers. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_GDI_WINE_DIB_H
#define W32_GDI_WINE_DIB_H
#include <stdint.h>
/* A DIB as gdi32 holds it (struct w32_dib): logical rows from the top,
 * TOP_DOWN tells how they are stored; colours are 0x00RRGGBB. */
struct wine_dib {
  uint8_t *bits;
  int width, height, pitch, top_down, bpp;
  uint32_t masks[3];
  const uint32_t *colors;
  unsigned color_count;
};
struct wine_rect {
  int left, top, right, bottom;
};
/* Optional destination-store observer, below ROP execution and its fallible
 * temporary allocations. Does not report writes to intermediate bitmaps. */
int wine_dib_rop_written(const struct wine_dib *, const struct wine_rect *,
                        const struct wine_rect *, unsigned, const struct wine_dib *, int, int,
                        const struct wine_dib *, int, int, unsigned,
                        void (*)(void *, const struct wine_rect *), void *);
int wine_dib_blend_written(const struct wine_dib *, const struct wine_rect *,
                          const struct wine_rect *, unsigned, const struct wine_dib *, int, int, uint32_t,
                          void (*)(void *, const struct wine_rect *), void *);
/* Whether the engine handles this layout as a destination or a source:
 * 1, 4 and 8 bits with a colour table, 16 and 32 bits with any channel
 * masks, 24 bits as B,G,R bytes. */
int wine_dib_supported(const struct wine_dib *);
/* The ternary raster operation ROP3 (0..255) on DST inside DST_RECT, limited
 * to the CLIPS (inside DST_RECT and the DIB, banded top to bottom, left to
 * right). SRC (NULL when ROP3 does not read it) is read from (SX, SY), same
 * size, converted to the destination format first (Wine convert_to). PATTERN
 * (NULL when ROP3 does not read it) is an 8x8 brush in the destination's own
 * format, aligned so that destination (ORG_X, ORG_Y) takes its pixel (0, 0).
 * Bits outside a 16- or 32-bit destination's channel masks are kept.
 * Returns 1 when done, 0 when memory is short, -1 when the request is left
 * to the caller (a 1- or 4-bit source overlapping the destination). */
int wine_dib_rop(const struct wine_dib *dst, const struct wine_rect *dst_rect,
                 const struct wine_rect *clips, unsigned clip_count,
                 const struct wine_dib *src, int sx, int sy,
                 const struct wine_dib *pattern, int org_x, int org_y,
                 unsigned rop3);
/* SRC_RECT of SRC converted into DST at (DX, DY) (SetDIBits, GetDIBits). */
int wine_dib_convert(const struct wine_dib *dst, int dx, int dy,
                     const struct wine_dib *src, const struct wine_rect *src_rect);
/* Nonoverlapping nearest SRCCOPY, restricted to CLIP. Zero leaves the
 * operation untouched for the scalar fallback (including allocation failure). */
int wine_dib_copy(const struct wine_dib *dst, const struct wine_rect *clip,
                  int dx, int dy, int dw, int dh, const struct wine_dib *src,
                  int sx, int sy, int sw, int sh);
/* A colour source to a monochrome mask (BitBlt into a 1-bit bitmap): bits
 * of DST (1 bit, at least SRC's size, pitch a multiple of 4) are 1 where a
 * SRC pixel equals the background colour KEY (0x00RRGGBB) encoded in SRC's
 * own format, 0 elsewhere (Wine convert_to_1 with the one-entry table of
 * the background colour, nulldrv_StretchBlt). */
int wine_dib_mono(const struct wine_dib *dst, const struct wine_dib *src, uint32_t key);
/* RECTS of DST set to the raw PIXEL (Wine solid_rects with AND 0, XOR
 * PIXEL); bits outside a 16- or 32-bit destination's masks are kept. */
int wine_dib_solid(const struct wine_dib *dst, const struct wine_rect *rects, unsigned count,
                   uint32_t pixel);
/* AlphaBlend without stretching (Wine dibdrv_AlphaBlend): SRC from (SX, SY)
 * converted to 32-bit BGRA, then blend_rects with the BLENDFUNCTION BLEND
 * (BlendOp, BlendFlags, SourceConstantAlpha, AlphaFormat, low byte first)
 * inside the CLIPS of DST_RECT. */
int wine_dib_blend(const struct wine_dib *dst, const struct wine_rect *dst_rect,
                   const struct wine_rect *clips, unsigned clip_count,
                   const struct wine_dib *src, int sx, int sy, uint32_t blend);
#endif
