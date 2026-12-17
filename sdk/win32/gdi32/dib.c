/* Pitch-aware, integer-only DIB engine; no platform/window dependencies.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
static DWORD pixel_mask(const struct w32_dib *d) {
  return d->bpp <= 8 ? (1u << d->bpp) - 1
                     : d->masks[0] | d->masks[1] | d->masks[2];
}
BOOL w32_dib_validate(const struct w32_dib *d) {
  if (!d || !d->bits || !d->width || !d->height || d->width > 8192 ||
      d->height > 8192 ||
      (d->bpp != 1 && d->bpp != 4 && d->bpp != 8 && d->bpp != 16 &&
       d->bpp != 24 && d->bpp != 32) ||
      d->pitch < (d->width * d->bpp + 7) / 8 ||
      (uint64_t)(d->height - 1) * d->pitch + (d->width * d->bpp + 7) / 8 >
          d->size ||
      d->top_down > 1)
    return 0;
  if (d->bpp <= 8)
    return d->color_count && d->color_count <= (1u << d->bpp);
  DWORD used = 0;
  for (unsigned i = 0; i < 3; i++) {
    DWORD m = d->masks[i];
    if (!m || (m & used) || (d->bpp < 32 && (m >> d->bpp)))
      return 0;
    used |= m;
    while (!(m & 1))
      m >>= 1;
    if (m & (m + 1))
      return 0;
  }
  return 1;
}
static uint8_t *row(const struct w32_dib *d, int y) {
  return d->bits +
         (d->top_down ? (unsigned)y : d->height - 1 - (unsigned)y) * d->pitch;
}
DWORD w32_dib_raw(const struct w32_dib *d, int x, int y) {
  const uint8_t *p = row(d, y);
  if (d->bpp == 1)
    return (p[x >> 3] >> (7 - (x & 7))) & 1;
  if (d->bpp == 4)
    return (p[x >> 1] >> ((1 - (x & 1)) * 4)) & 15;
  p += (unsigned)x * (d->bpp / 8);
  DWORD v = 0;
  for (unsigned i = 0; i < d->bpp / 8; i++)
    v |= (DWORD)p[i] << (i * 8);
  return v;
}
static unsigned expand(DWORD v, DWORD m) {
  unsigned shift = 0;
  while (!(m & 1)) {
    m >>= 1;
    shift++;
  }
  v = (v >> shift) & m;
  if (m == 31)
    return (v << 3) | (v >> 2);
  if (m == 63)
    return (v << 2) | (v >> 4);
  return (unsigned)((uint64_t)v * 255 / m);
}
/* RGB of the raw pixel value V of D (the colour w32_dib_rgb reports). */
static DWORD raw_rgb(const struct w32_dib *d, DWORD v) {
  if (d->bpp <= 8)
    return v < d->color_count ? d->colors[v] & 0xffffff : 0;
  if (d->masks[0] == 0xff0000 && d->masks[1] == 0xff00 && d->masks[2] == 0xff)
    return v & 0xffffff;
  return (expand(v, d->masks[0]) << 16) | (expand(v, d->masks[1]) << 8) |
         expand(v, d->masks[2]);
}
DWORD w32_dib_rgb(const struct w32_dib *d, int x, int y) {
  DWORD v = w32_dib_raw(d, x, y);
  if (d->bpp <= 8)
    return v < d->color_count ? d->colors[v] & 0xffffff : 0;
  if (d->masks[0] == 0xff0000 && d->masks[1] == 0xff00 && d->masks[2] == 0xff)
    return v & 0xffffff;
  return (expand(v, d->masks[0]) << 16) | (expand(v, d->masks[1]) << 8) |
         expand(v, d->masks[2]);
}
DWORD w32_dib_encode(const struct w32_dib *d, DWORD rgb) {
  if (d->bpp >= 24 && d->masks[0] == 0xff0000 && d->masks[1] == 0xff00 &&
      d->masks[2] == 0xff)
    return rgb & 0xffffff;
  if (d->bpp == 16 && d->masks[0] == 0xf800 && d->masks[1] == 0x7e0 &&
      d->masks[2] == 31)
    return ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x7e0) | ((rgb >> 3) & 31);
  /* fx-hlplay: XRGB1555, the general loop's 5-bit truncation unrolled. */
  if (d->bpp == 16 && d->masks[0] == 0x7c00 && d->masks[1] == 0x3e0 &&
      d->masks[2] == 31)
    return ((rgb >> 9) & 0x7c00) | ((rgb >> 6) & 0x3e0) | ((rgb >> 3) & 31);
  if (d->bpp <= 8) {
    unsigned best = 0;
    DWORD distance = 0xffffffff;
    for (unsigned i = 0; i < d->color_count; i++) {
      int r = (int)((rgb >> 16) & 255) - (int)((d->colors[i] >> 16) & 255);
      int g = (int)((rgb >> 8) & 255) - (int)((d->colors[i] >> 8) & 255);
      int b = (int)(rgb & 255) - (int)(d->colors[i] & 255);
      DWORD n = (DWORD)(r * r + g * g + b * b);
      if (n < distance) {
        distance = n;
        best = i;
        if (!n)
          break;
      }
    }
    return best;
  }
  DWORD result = 0;
  for (unsigned i = 0; i < 3; i++) {
    DWORD m = d->masks[i];
    unsigned shift = 0;
    while (!(m & 1)) {
      m >>= 1;
      shift++;
    }
    DWORD c = (rgb >> ((2 - i) * 8)) & 255;
    /* Truncation matches the presenter's 5/6/8-bit quantisation. */
    unsigned bits = 0;
    for (DWORD n = m; n; n >>= 1)
      bits++;
    DWORD value = bits <= 8 ? c >> (8 - bits) : (DWORD)((uint64_t)c * m / 255);
    result |= (value << shift) & d->masks[i];
  }
  return result;
}
void w32_dib_put(struct w32_dib *d, int x, int y, DWORD v) {
  uint8_t *p = row(d, y);
  DWORD mask = pixel_mask(d);
  if (d->bpp == 1) {
    unsigned bit = 7 - (x & 7);
    p[x >> 3] = (uint8_t)((p[x >> 3] & ~(1 << bit)) | ((v & 1) << bit));
    return;
  }
  if (d->bpp == 4) {
    unsigned bit = (1 - (x & 1)) * 4;
    p[x >> 1] = (uint8_t)((p[x >> 1] & ~(15 << bit)) | ((v & 15) << bit));
    return;
  }
  v = (w32_dib_raw(d, x, y) & ~mask) | (v & mask);
  p += (unsigned)x * (d->bpp / 8);
  for (unsigned i = 0; i < d->bpp / 8; i++)
    p[i] = (uint8_t)(v >> (i * 8));
}
/* Truth-table minterms are independent bit planes. This covers all 256 ROPs,
 * including operations whose low Windows encoding word is undocumented. */
DWORD w32_gdi_rop3(unsigned rop, DWORD p, DWORD s, DWORD d) {
  DWORD input[8] = {~p & ~s & ~d, ~p & ~s & d, ~p & s & ~d, ~p & s & d,
                    p & ~s & ~d,  p & ~s & d,  p & s & ~d,  p & s & d};
  DWORD out = 0;
  for (unsigned i = 0; i < 8; i++)
    out |= input[i] & (0u - ((rop >> i) & 1));
  return out;
}
static int source_used(unsigned r) { return ((r ^ (r >> 2)) & 0x33) != 0; }
static int valid_extent(int v) { return v >= -GDI_LIMIT && v <= GDI_LIMIT; }
static int abs_i(int v) { return v < 0 ? -v : v; }
static int source_coord(int origin, int extent, int index) {
  return extent < 0 ? origin - 1 - index : origin + index;
}
static DWORD sample(const struct w32_dib *s, int sx, int sy, int sw, int sh,
                    int i, int j, int dw, int dh, unsigned mode, int *ok,
                    const struct w32_dib *coverage) {
  int aw = abs_i(sw), ah = abs_i(sh);
  int x0 = aw == dw ? i : i * aw / dw, y0 = ah == dh ? j : j * ah / dh;
  int x1 = x0 + 1, y1 = y0 + 1;
  if (mode != COLORONCOLOR) {
    if (aw > dw || mode == HALFTONE)
      x1 = ((i + 1) * aw + dw - 1) / dw;
    if (ah > dh || mode == HALFTONE)
      y1 = ((j + 1) * ah + dh - 1) / dh;
  }
  DWORD color = mode == BLACKONWHITE ? 0xffffff : 0;
  uint64_t sum[3] = {0, 0, 0}, weight = 0;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) {
      int px = source_coord(sx, sw, x), py = source_coord(sy, sh, y);
      if (px < 0 || py < 0 || (unsigned)px >= s->width ||
          (unsigned)py >= s->height) {
        *ok = 0;
        return 0;
      }
      if (coverage && !w32_dib_raw(coverage,px,py)) {
        *ok=0; return 0;
      }
      DWORD c = w32_dib_rgb(s, px, py);
      if (mode == COLORONCOLOR)
        return c;
      if (mode == BLACKONWHITE)
        color &= c;
      else if (mode == WHITEONBLACK)
        color |= c;
      else {
        int64_t l = (int64_t)i * aw, r = (int64_t)(i + 1) * aw,
                t = (int64_t)j * ah, b = (int64_t)(j + 1) * ah;
        int64_t xl = (int64_t)x * dw, xr = (int64_t)(x + 1) * dw,
                yt = (int64_t)y * dh, yb = (int64_t)(y + 1) * dh;
        if (xl < l)
          xl = l;
        if (xr > r)
          xr = r;
        if (yt < t)
          yt = t;
        if (yb > b)
          yb = b;
        uint64_t w = (uint64_t)(xr - xl) * (uint64_t)(yb - yt);
        weight += w;
        for (unsigned k = 0; k < 3; k++)
          sum[k] += ((c >> (k * 8)) & 255) * w;
      }
    }
  if (mode == HALFTONE && weight) {
    color = 0;
    for (unsigned k = 0; k < 3; k++)
      color |= (DWORD)((sum[k] + weight / 2) / weight) << (k * 8);
  }
  return color;
}
BOOL gdi_dib_blt_written(struct dc *owner, struct w32_dib *d, int dx, int dy, int dw, int dh,
                 const struct w32_dib *source, int sx, int sy, int sw, int sh,
                 unsigned rop, unsigned mode, const struct w32_dib *pattern,
                 POINT org, DWORD solid, int64_t transparent,
                 int (*clip)(void *, int, int), void *opaque,
                 const struct w32_dib *coverage) {
  GDI_WRITE(owner);
  if (!w32_dib_validate(d) || mode < 1 || mode > 4 || rop > 255 ||
      !valid_extent(dx) || !valid_extent(dy) || !valid_extent(dw) ||
      !valid_extent(dh) || !valid_extent(sx) || !valid_extent(sy) ||
      !valid_extent(sw) || !valid_extent(sh) ||
      (pattern && !w32_dib_validate(pattern)))
    return 0;
  int used = source_used(rop);
  if ((used || coverage) && (!w32_dib_validate(source) || !sw || !sh))
    return 0;
  if (coverage && (!w32_dib_validate(coverage) || !source ||
      coverage->width!=source->width || coverage->height!=source->height)) return 0;
  if (!dw || !dh)
    return 1;
  int w = abs_i(dw), h = abs_i(dh), left = dw < 0 ? dx + dw : dx,
      top = dh < 0 ? dy + dh : dy;
  int right = left + w, bottom = top + h;
  if (left < 0)
    left = 0;
  if (top < 0)
    top = 0;
  if (right > (int)d->width)
    right = (int)d->width;
  if (bottom > (int)d->height)
    bottom = (int)d->height;
  if (right <= left || bottom <= top)
    return 1;
  struct w32_dib copy;
  void *snapshot = 0;
  const struct w32_dib *s = source;
  if (used && (uintptr_t)s->bits < (uintptr_t)d->bits + d->size &&
      (uintptr_t)d->bits < (uintptr_t)s->bits + s->size) {
    snapshot = gdi_alloc(s->size);
    if (!snapshot)
      return 0;
    w32_copy(snapshot, s->bits, s->size);
    copy = *s;
    copy.bits = snapshot;
    s = &copy;
  }
  struct w32_dib pattern_copy;
  void *pattern_snapshot = 0;
  if (pattern && (uintptr_t)pattern->bits < (uintptr_t)d->bits + d->size &&
      (uintptr_t)d->bits < (uintptr_t)pattern->bits + pattern->size) {
    pattern_snapshot = gdi_alloc(pattern->size);
    if (!pattern_snapshot) {
      if (snapshot)
        gdi_free(snapshot, s->size);
      return 0;
    }
    w32_copy(pattern_snapshot, pattern->bits, pattern->size);
    pattern_copy = *pattern;
    pattern_copy.bits = pattern_snapshot;
    pattern = &pattern_copy;
  }
  int same_index = used && s->bpp <= 8 && s->bpp == d->bpp &&
                   s->color_count == d->color_count && mode == COLORONCOLOR;
  if (same_index)
    for (unsigned k = 0; k < s->color_count; k++)
      if (s->colors[k] != d->colors[k]) {
        same_index = 0;
        break;
      }
  int same_pattern = pattern && pattern->bpp <= 8 && pattern->bpp == d->bpp &&
                     pattern->color_count == d->color_count;
  if (same_pattern)
    for (unsigned k = 0; k < pattern->color_count; k++)
      if (pattern->colors[k] != d->colors[k]) {
        same_pattern = 0;
        break;
      }
  for (int y = top; y < bottom; y++)
    for (int x = left; x < right; x++) {
      if (clip && !clip(opaque, x, y))
        continue;
      int i = dw < 0 ? dx - 1 - x : x - dx, j = dh < 0 ? dy - 1 - y : y - dy,
          ok = 1;
      DWORD c = used || coverage ? sample(s, sx, sy, sw, sh, i, j, w, h, mode, &ok, coverage) : 0;
      if (!ok || (transparent >= 0 && c == (DWORD)transparent))
        continue;
      DWORD p = rop == 0xcc ? 0 : w32_dib_encode(d, solid);
      if (pattern && rop != 0xcc) {
        int px = (int)(((int64_t)x - org.x) % (int)pattern->width),
            py = (int)(((int64_t)y - org.y) % (int)pattern->height);
        if (px < 0)
          px += (int)pattern->width;
        if (py < 0)
          py += (int)pattern->height;
        p = same_pattern ? w32_dib_raw(pattern, px, py)
                         : w32_dib_encode(d, w32_dib_rgb(pattern, px, py));
      }
      DWORD converted =
          same_index ? w32_dib_raw(s, source_coord(sx, sw, i * abs_i(sw) / w),
                                   source_coord(sy, sh, j * abs_i(sh) / h))
          : used     ? w32_dib_encode(d, c)
                     : 0;
      DWORD out = rop == 0xcc
                      ? converted
                      : w32_gdi_rop3(rop, p, converted, w32_dib_raw(d, x, y));
      w32_dib_put(d, x, y, out);
      gdi_write_pixel(&written,x,y);
    }
  if (snapshot)
    gdi_free(snapshot, s->size);
  if (pattern_snapshot)
    gdi_free(pattern_snapshot, pattern->size);
  return 1;
}

BOOL gdi_dib_blt_covered(struct w32_dib *d, int dx, int dy, int dw, int dh,
                 const struct w32_dib *source, int sx, int sy, int sw, int sh,
                 unsigned rop, unsigned mode, const struct w32_dib *pattern,
                 POINT org, DWORD solid, int64_t transparent,
                 int (*clip)(void *, int, int), void *opaque,
                 const struct w32_dib *coverage) {
  return gdi_dib_blt_written(0,d,dx,dy,dw,dh,source,sx,sy,sw,sh,rop,mode,
      pattern,org,solid,transparent,clip,opaque,coverage);
}

BOOL w32_dib_blt(struct w32_dib *d, int dx, int dy, int dw, int dh,
                 const struct w32_dib *source, int sx, int sy, int sw, int sh,
                 unsigned rop, unsigned mode, const struct w32_dib *pattern,
                 POINT org, DWORD solid, int64_t transparent,
                 int (*clip)(void *, int, int), void *opaque) {
  return gdi_dib_blt_covered(d,dx,dy,dw,dh,source,sx,sy,sw,sh,rop,mode,
      pattern,org,solid,transparent,clip,opaque,0);
}

/* fx-hlplay: the SRCCOPY row path (Wine 10.0 dlls/win32u/dibdrv/bitblt.c
 * copy_rect for SRCCOPY, primitives.c copy_rect_* and convert_to_*): a
 * source copy is converted row by row inside each clip rectangle instead of
 * pixel by pixel through the clip callback, sample(), w32_dib_rgb/encode and
 * the ternary ROP. Half-Life's software renderer (SciTech MGL windowed DC)
 * blits every 640x480 frame through GDI; the per-pixel engine took most of
 * the T23's CPU (upd12a [3d] prof: gdi32 w32_gdi_rop3/w32_dib_blt pages).
 * Every value equals what gdi_dib_blt_covered writes for the same request:
 * the colour of each source pixel is raw_rgb(), its encoding w32_dib_encode()
 * (a lookup table of both for palettised sources), and bits outside the
 * destination's pixel mask are kept, as w32_dib_put keeps them. */
int gdi_dib_copy_prepare(struct gdi_dib_copy *c, struct w32_dib *d, int dx,
                         int dy, int dw, int dh, const struct w32_dib *s,
                         int sx, int sy, int sw, int sh, unsigned mode) {
  if (!w32_dib_validate(d) || !w32_dib_validate(s) || mode < 1 || mode > 4 ||
      dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0 || !valid_extent(dx) ||
      !valid_extent(dy) || !valid_extent(dw) || !valid_extent(dh) ||
      !valid_extent(sx) || !valid_extent(sy) || !valid_extent(sw) ||
      !valid_extent(sh) || d->bpp < 8 || sx < 0 || sy < 0 ||
      (int64_t)sx + sw > (int64_t)s->width ||
      (int64_t)sy + sh > (int64_t)s->height)
    return 0;
  /* sample() averages when shrinking outside COLORONCOLOR and always under
   * HALFTONE; only nearest sampling (or an identity size) is a copy. */
  if (mode != COLORONCOLOR &&
      ((mode == HALFTONE && (sw != dw || sh != dh)) || sw > dw || sh > dh))
    return 0;
  /* gdi_dib_blt_covered snapshots an overlapping source. */
  if ((uintptr_t)s->bits < (uintptr_t)d->bits + d->size &&
      (uintptr_t)d->bits < (uintptr_t)s->bits + s->size)
    return 0;
  *c = (struct gdi_dib_copy){.d = d, .s = s, .dx = dx, .dy = dy, .dw = dw,
                             .dh = dh, .sx = sx, .sy = sy, .sw = sw, .sh = sh};
  c->mask = pixel_mask(d);
  if (s->bpp <= 8) {
    /* fx-ddraw8b: an unstretched copy between indexed DIBs with the same
     * colour table keeps the indices in every stretch mode (Wine 10.0
     * win32u/dibdrv/bitblt.c dibdrv_PutImage: matching_color_info and no
     * stretch copy the bits; nulldrv_StretchBlt and StretchDIBits end
     * there), so a duplicate palette entry is not folded into the first. */
    int same_index = s->bpp == d->bpp && s->color_count == d->color_count &&
                     (mode == COLORONCOLOR || (sw == dw && sh == dh));
    for (unsigned k = 0; same_index && k < s->color_count; k++)
      if (s->colors[k] != d->colors[k])
        same_index = 0;
    unsigned n = 1u << s->bpp;
    for (unsigned v = 0; v < n; v++)
      c->table[v] = same_index ? v : w32_dib_encode(d, raw_rgb(s, v));
    c->kind = 1;
  } else if (s->bpp == d->bpp && s->masks[0] == d->masks[0] &&
             s->masks[1] == d->masks[1] && s->masks[2] == d->masks[2] &&
             ((s->bpp == 16 && s->masks[0] == 0xf800 && s->masks[1] == 0x7e0 &&
               s->masks[2] == 31) ||
              (s->bpp == 16 && s->masks[0] == 0x7c00 && s->masks[1] == 0x3e0 &&
               s->masks[2] == 31) ||
              (s->bpp >= 24 && s->masks[0] == 0xff0000 &&
               s->masks[1] == 0xff00 && s->masks[2] == 0xff)))
    c->kind = 2; /* 5/6/8-bit channels: encode(rgb(v)) == v & mask */
  else
    c->kind = 3;
  return 1;
}
static inline DWORD load_px(const uint8_t *p, unsigned bpp) {
  if (bpp == 8)
    return p[0];
  if (bpp == 16)
    return (DWORD)p[0] | (DWORD)p[1] << 8;
  if (bpp == 24)
    return (DWORD)p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16;
  return (DWORD)p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16 |
         (DWORD)p[3] << 24;
}
static inline void store_px(uint8_t *p, unsigned bpp, DWORD v, DWORD mask) {
  if (bpp == 8) {
    p[0] = (uint8_t)v; /* the mask of an 8-bit DIB is the whole byte */
    return;
  }
  v = (load_px(p, bpp) & ~mask) | (v & mask);
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  if (bpp >= 24)
    p[2] = (uint8_t)(v >> 16);
  if (bpp == 32)
    p[3] = (uint8_t)(v >> 24);
}
/* Source and destination layouts the row loops specialise; anything else
 * goes through raw_rgb() and w32_dib_encode() per pixel (still exact). */
enum { S_INDEX, S_565, S_555, S_X888, S_888, S_RAW, S_ANY };
enum { D_X8888, D_888, D_565, D_555, D_8, D_ANY };
static unsigned source_layout(const struct gdi_dib_copy *c) {
  const struct w32_dib *s = c->s;
  if (c->kind == 1)
    return S_INDEX;
  if (c->kind == 2)
    return S_RAW;
  if (s->bpp == 16 && s->masks[0] == 0xf800 && s->masks[1] == 0x7e0 && s->masks[2] == 31)
    return S_565;
  if (s->bpp == 16 && s->masks[0] == 0x7c00 && s->masks[1] == 0x3e0 && s->masks[2] == 31)
    return S_555;
  if (s->bpp >= 24 && s->masks[0] == 0xff0000 && s->masks[1] == 0xff00 && s->masks[2] == 0xff)
    return s->bpp == 32 ? S_X888 : S_888;
  return S_ANY;
}
static unsigned destination_layout(const struct w32_dib *d) {
  if (d->bpp == 8)
    return D_8;
  if (d->bpp >= 24 && d->masks[0] == 0xff0000 && d->masks[1] == 0xff00 && d->masks[2] == 0xff)
    return d->bpp == 32 ? D_X8888 : D_888;
  if (d->bpp == 16 && d->masks[0] == 0xf800 && d->masks[1] == 0x7e0 && d->masks[2] == 31)
    return D_565;
  if (d->bpp == 16 && d->masks[0] == 0x7c00 && d->masks[1] == 0x3e0 && d->masks[2] == 31)
    return D_555;
  return D_ANY;
}
/* One destination row segment [left,right) of row Y. SL/DL are constants at
 * every call site, so each instance is a straight loop. */
static inline __attribute__((always_inline)) void
copy_row(const struct gdi_dib_copy *c, int y, int left, int right, unsigned sl,
         unsigned dl, unsigned index_bits, int identity) {
  const struct w32_dib *s = c->s;
  struct w32_dib *d = c->d;
  int j = y - c->dy;
  int py = c->sy + (c->sh == c->dh ? j : j * c->sh / c->dh);
  const uint8_t *srow = row(s, py);
  unsigned db = dl == D_565 || dl == D_555 ? 2 : dl == D_X8888 ? 4 : dl == D_888 ? 3 : d->bpp / 8;
  unsigned sb = sl == S_565 || sl == S_555 ? 2 : sl == S_X888 ? 4 : sl == S_888 ? 3 : s->bpp / 8;
  uint8_t *dp = row(d, y) + (unsigned)left * db;
  /* Exact nearest-neighbour mapping, including clipped starts. Divide once
   * per row, then step the quotient/remainder. AVI stretching used to do
   * an integer divide at every destination pixel (boot 176, tid 90). */
  int offset = left - c->dx, step = 1, rem = 0, carry = 0;
  int px = c->sx + offset;
  if (!identity) {
    step = c->sw / c->dw;
    rem = c->sw % c->dw;
    px = c->sx + offset * c->sw / c->dw;
    carry = offset * c->sw % c->dw;
  }
  for (int x = left; x < right; x++, dp += db) {
    DWORD v, rgb = 0;
    if (sl == S_INDEX) {
      unsigned sbpp = index_bits ? index_bits : s->bpp;
      DWORD index = sbpp == 8   ? srow[px]
                    : sbpp == 4 ? (DWORD)(srow[px >> 1] >> ((1 - (px & 1)) * 4)) & 15
                                : (DWORD)(srow[px >> 3] >> (7 - (px & 7))) & 1;
      v = c->table[index];
    } else {
      const uint8_t *sp = srow + (unsigned)px * sb;
      if (sl == S_565 || sl == S_555) {
        uint16_t w;
        __builtin_memcpy(&w, sp, 2);
        DWORD r5 = sl == S_565 ? (w >> 11) & 31 : (w >> 10) & 31, b5 = w & 31;
        DWORD g = sl == S_565 ? (w >> 5) & 63 : (w >> 5) & 31;
        DWORD g8 = sl == S_565 ? (g << 2) | (g >> 4) : (g << 3) | (g >> 2);
        rgb = ((r5 << 3) | (r5 >> 2)) << 16 | g8 << 8 | ((b5 << 3) | (b5 >> 2));
      } else if (sl == S_X888) {
        uint32_t w;
        __builtin_memcpy(&w, sp, 4);
        rgb = w & 0xffffff;
      } else if (sl == S_888)
        rgb = (DWORD)sp[0] | (DWORD)sp[1] << 8 | (DWORD)sp[2] << 16;
      else if (sl == S_RAW)
        rgb = load_px(sp, s->bpp); /* the raw value: same layout */
      else
        rgb = raw_rgb(s, load_px(sp, s->bpp));
      if (sl == S_RAW)
        v = rgb;
      else if (dl == D_X8888 || dl == D_888)
        v = rgb;
      else if (dl == D_565)
        v = ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x7e0) | ((rgb >> 3) & 31);
      else if (dl == D_555)
        v = ((rgb >> 9) & 0x7c00) | ((rgb >> 6) & 0x3e0) | ((rgb >> 3) & 31);
      else
        v = w32_dib_encode(d, rgb);
    }
    if (dl == D_X8888) {
      uint32_t old;
      __builtin_memcpy(&old, dp, 4);
      old = (old & 0xff000000u) | (v & 0xffffffu);
      __builtin_memcpy(dp, &old, 4);
    } else if (dl == D_888) {
      dp[0] = (uint8_t)v;
      dp[1] = (uint8_t)(v >> 8);
      dp[2] = (uint8_t)(v >> 16);
    } else if (dl == D_565) {
      uint16_t w = (uint16_t)v;
      __builtin_memcpy(dp, &w, 2);
    } else if (dl == D_555) {
      uint16_t w;
      __builtin_memcpy(&w, dp, 2);
      w = (uint16_t)((w & 0x8000u) | (v & 0x7fffu));
      __builtin_memcpy(dp, &w, 2);
    } else if (dl == D_8)
      dp[0] = (uint8_t)v;
    else
      store_px(dp, d->bpp, v, c->mask);
    px += step;
    if (!identity) {
      carry += rem;
      if (carry >= c->dw) { carry -= c->dw; px++; }
    }
  }
}
#define COPY_CASE(S, D)                                                       \
  case (S) * 8 + (D):                                                          \
    if (c->sw == c->dw) {                                                     \
      for (int y = top; y < bottom; y++)                                      \
        copy_row(c, y, left, right, (S), (D), 0, 1);                           \
    } else {                                                                 \
      for (int y = top; y < bottom; y++)                                      \
        copy_row(c, y, left, right, (S), (D), 0, 0);                           \
    }                                                                        \
    return;
#define COPY_INDEX_CASE(D)                                                    \
  case S_INDEX * 8 + (D):                                                     \
    if (c->s->bpp == 8 && c->sw == c->dw) {                                   \
      for (int y = top; y < bottom; y++)                                      \
        copy_row(c, y, left, right, S_INDEX, (D), 8, 1);                       \
    } else {                                                                 \
      for (int y = top; y < bottom; y++)                                      \
        copy_row(c, y, left, right, S_INDEX, (D), 0, c->sw == c->dw);           \
    }                                                                        \
    return;
/* Copy the destination pixels of R (inside the prepared destination
 * rectangle and the destination surface). */
void gdi_dib_copy_rect(void *opaque, const RECT *r) {
  const struct gdi_dib_copy *c = opaque;
  struct w32_dib *d = c->d;
  int left = r->left > c->dx ? r->left : c->dx;
  int right = r->right < c->dx + c->dw ? r->right : c->dx + c->dw;
  int top = r->top > c->dy ? r->top : c->dy;
  int bottom = r->bottom < c->dy + c->dh ? r->bottom : c->dy + c->dh;
  if (left < 0) left = 0;
  if (top < 0) top = 0;
  if (right > (int)d->width) right = (int)d->width;
  if (bottom > (int)d->height) bottom = (int)d->height;
  if (left >= right || top >= bottom)
    return;
  int conversion __attribute__((cleanup(gdi_conversion_end))) =
      (uint64_t)(right-left)*(bottom-top)>=4096 ? gdi_conversion_begin(0) : -1;
  /* Fully packed, identical layouts need no channel decode or masked
   * destination read. Keep XRGB8888's alpha and XRGB1555's reserved bit on
   * the existing row path. prepare() already excluded overlapping storage.
   * Wine 10.0 dibdrv/primitives.c copy_rect_16/copy_rect_24 does the same
   * row transfer for an unstretched SRCCOPY. */
  if (c->kind == 2 && c->dw == c->sw && c->dh == c->sh &&
      ((d->bpp == 16 && c->mask == 0xffffu) ||
       (d->bpp == 24 && c->mask == 0xffffffu))) {
    unsigned bytes = d->bpp / 8;
    for (int y = top; y < bottom; y++)
      __builtin_memcpy(row(d,y)+(unsigned)left*bytes,
          row(c->s,c->sy+y-c->dy)+(unsigned)(c->sx+left-c->dx)*bytes,
          (unsigned)(right-left)*bytes);
    return;
  }
  /* Wine 10 dibdrv convert_to_16, indexed input. Each high/low nibble
   * pair selects two translated pixels. No masked bits or partial pairs. */
  if (gdi_wine_engine && c->kind == 1 && c->s->bpp == 4 &&
      d->bpp == 16 && c->mask == 0xffff && c->dw == c->sw && c->dh == c->sh &&
      !((c->sx + left - c->dx) & 1) && !((right - left) & 1) &&
      (uint64_t)(right - left) * (bottom - top) >= 4096) {
    DWORD pairs[256];
    for (unsigned i = 0; i < 256; i++)
      pairs[i] = c->table[i >> 4] | (c->table[i & 15] << 16);
    for (int y = top; y < bottom; y++) {
      const uint8_t *in = row(c->s, c->sy + y - c->dy) + (c->sx + left - c->dx) / 2;
      uint8_t *out = row(d, y) + left * 2;
      for (int x = 0; x < (right - left) / 2; x++)
        __builtin_memcpy(out + 4 * x, &pairs[in[x]], 4);
    }
    return;
  }
  if (gdi_wine_engine) {
    struct wine_dib to = wine_of(d), from = wine_of(c->s);
    struct wine_rect clip = {left, top, right, bottom};
    /* Some indexed stretches re-encode duplicate palette entries. Only
     * an identity translation may hand raw indices to stretch_row_8. */
    unsigned i = 0;
    if (to.bpp == 8 && from.bpp == 8)
      while (i < 256 && c->table[i] == i) i++;
    if ((to.bpp != 8 || i == 256) &&
        wine_dib_copy(&to, &clip, c->dx, c->dy, c->dw, c->dh,
                      &from, c->sx, c->sy, c->sw, c->sh))
      return;
  }
  unsigned sl = source_layout(c), dl = destination_layout(d);
  switch (sl * 8 + dl) {
    COPY_INDEX_CASE(D_X8888)
    COPY_INDEX_CASE(D_565)
    COPY_INDEX_CASE(D_555)
    COPY_INDEX_CASE(D_888)
    COPY_INDEX_CASE(D_8)
    COPY_CASE(S_565, D_X8888)
    COPY_CASE(S_555, D_X8888)
    COPY_CASE(S_X888, D_565)
    COPY_CASE(S_X888, D_555)
    COPY_CASE(S_888, D_X8888)
    /* fx-hltrain: 24-bit sources on a 16-bit screen (the launcher's intro
     * videos and bitmaps on the RGB565 resident primary went through
     * raw_rgb/w32_dib_encode calls per pixel: trial upd13h, "[3d] prof
     * pid=26 ... 703b3000:225,703b1000:200" of 1067 samples a second while
     * the intro played), and 16-bit sources on a 24-bit DIB. */
    COPY_CASE(S_888, D_565)
    COPY_CASE(S_888, D_555)
    COPY_CASE(S_565, D_888)
    COPY_CASE(S_555, D_888)
    COPY_CASE(S_X888, D_888)
    COPY_CASE(S_565, D_555)
    COPY_CASE(S_555, D_565)
    COPY_CASE(S_RAW, D_X8888)
    COPY_CASE(S_RAW, D_888)
    COPY_CASE(S_RAW, D_565)
    COPY_CASE(S_RAW, D_555)
  default: /* exact, through raw_rgb/w32_dib_encode or the index table */
    for (int y = top; y < bottom; y++)
      if (sl == S_INDEX)
        copy_row(c, y, left, right, S_INDEX, D_ANY, 0, c->sw == c->dw);
      else
        copy_row(c, y, left, right, S_ANY, D_ANY, 0, c->sw == c->dw);
  }
}
