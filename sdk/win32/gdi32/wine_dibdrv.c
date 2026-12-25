/* area3d round 2: the Wine 10.0 DIB engine in gdi32.
 *
 * The raster primitives (dlls/win32u/dibdrv/primitives.c: copy_rect,
 * pattern_rects, solid_rects, convert_to and the rest of each format's
 * primitive_funcs), the ROP3 decomposition (bitblt.c BITBLT_Opcodes,
 * get_overlap, copy_rect, execute_rop), the ROP2 masks and pattern-brush
 * masks (objects.c) and the dib_info set-up (dc.c init_dib_info) are the
 * upstream files under third_party/wine/dibdrv, patched only where they
 * named the win32u DC, regions or the FPU (0001-dibdrv-ciukios.patch,
 * PATCHES.md). This file holds the CiukiOS glue below them: a dib_info
 * for each gdi32 w32_dib, the clip rectangles gdi32 computes, and the
 * conversion-then-execute_rop sequence of dibdrv_PutImage.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wshift-negative-value"
#pragma clang diagnostic ignored "-Wparentheses"
#pragma clang diagnostic ignored "-Wcast-align"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wtype-limits"
#pragma clang diagnostic ignored "-Wextra"
#include "../../../third_party/wine/dibdrv/primitives.c"
#include "../../../third_party/wine/dibdrv/dc.c"
#include "../../../third_party/wine/dibdrv/objects.c"
#include "../../../third_party/wine/dibdrv/bitblt.c"
#include "../../../third_party/wine/dibdrv/dib_default_color_table.c"
#include "../../../third_party/wine/dibdrv/bitblt_free_heap_bits.c"
#pragma clang diagnostic pop
#include "wine_dib.h"
extern int gdi_conversion_begin(unsigned);
extern void gdi_conversion_end(int *);

/* gdi32's allocator (objects.c); it needs the size back, kept in front. */
void *gdi_alloc(DWORD);
void gdi_free(void *, DWORD);
void *wine_dibdrv_malloc(size_t n) {
  if (n > 0x7fffffffu - 16u)
    return NULL;
  uint8_t *p = gdi_alloc((DWORD)n + 16u);
  if (!p)
    return NULL;
  *(DWORD *)p = (DWORD)n + 16u;
  return p + 16;
}
void wine_dibdrv_free(void *p) {
  if (!p)
    return;
  uint8_t *q = (uint8_t *)p - 16;
  gdi_free(q, *(DWORD *)q);
}

/* A dib_info over a gdi32 DIB through Wine's own init_dib_info (dc.c):
 * BI_BITFIELDS for 16 and 32 bits, the colour table for 1, 4 and 8. */
struct glue_dib {
  dib_info dib;
  RGBQUAD table[256];
};
int wine_dib_supported(const struct wine_dib *w) {
  /* Wine's primitives address DIB rows as DWORD-aligned arrays of pixels,
   * as every Windows DIB is laid out (Microsoft BITMAPINFOHEADER: rows are
   * DWORD-aligned); other gdi32 surfaces stay with the per-pixel engine. */
  if (!w || !w->bits || w->width <= 0 || w->height <= 0 || w->pitch <= 0 || (w->pitch & 3) ||
      ((uintptr_t)w->bits & 3))
    return 0;
  switch (w->bpp) {
  case 1: case 4: case 8:
    return w->colors && w->color_count && w->color_count <= (1u << w->bpp);
  case 16: case 32:
    return w->masks[0] && w->masks[1] && w->masks[2];
  case 24:
    return w->masks[0] == 0xff0000 && w->masks[1] == 0xff00 && w->masks[2] == 0xff;
  }
  return 0;
}
static void glue_init(struct glue_dib *g, const struct wine_dib *w) {
  BITMAPINFOHEADER bi = {sizeof(bi), w->width, w->top_down ? -w->height : w->height, 1,
                         (WORD)w->bpp, (w->bpp == 16 || w->bpp == 32) ? BI_BITFIELDS : BI_RGB,
                         0, 0, 0, w->bpp <= 8 ? w->color_count : 0, 0};
  for (unsigned i = 0; w->bpp <= 8 && i < w->color_count; i++) {
    uint32_t c = w->colors[i];
    g->table[i] = (RGBQUAD){(BYTE)c, (BYTE)(c >> 8), (BYTE)(c >> 16), 0};
  }
  init_dib_info(&g->dib, &bi, w->pitch, (const DWORD *)w->masks, g->table, w->bits);
}
/* Observe actual primitive stores, not execute_rop's final status: a later
 * temporary allocation may fail after an earlier destination operation.
 * Each destination has its own function table; source/temporary DIBs keep
 * Wine's original table. No global current-DC state or vendor patch. */
struct write_funcs {
  primitive_funcs funcs;
  const primitive_funcs *original;
  const dib_info *target;
  void (*notify)(void *, const struct wine_rect *);
  void *opaque;
};
static void stored(const struct write_funcs *w, const dib_info *d, int n, const RECT *r) {
  if (d!=w->target) return;
  for (int i=0;i<n;i++) if (!IsRectEmpty(&r[i])) {
    struct wine_rect q={r[i].left,r[i].top,r[i].right,r[i].bottom};
    w->notify(w->opaque,&q);
  }
}
static void write_solid(const dib_info *d,int n,const RECT *r,DWORD and,DWORD xor) {
  const struct write_funcs *w=(const void *)d->funcs;
  w->original->solid_rects(d,n,r,and,xor);
  stored(w,d,n,r);
}
static void write_pattern(const dib_info *d,int n,const RECT *r,const POINT *p,
                          const dib_info *brush,const rop_mask_bits *bits) {
  const struct write_funcs *w=(const void *)d->funcs;
  w->original->pattern_rects(d,n,r,p,brush,bits);
  stored(w,d,n,r);
}
static void write_copy(const dib_info *d,const RECT *r,const dib_info *src,
                       const POINT *p,int rop,int overlap) {
  const struct write_funcs *w=(const void *)d->funcs;
  w->original->copy_rect(d,r,src,p,rop,overlap);
  if (rop!=R2_NOP) stored(w,d,1,r);
}
static void write_blend(const dib_info *d,int n,const RECT *r,const dib_info *src,
                        const POINT *p,BLENDFUNCTION blend) {
  const struct write_funcs *w=(const void *)d->funcs;
  w->original->blend_rects(d,n,r,src,p,blend);
  stored(w,d,n,r);
}
static void watch_writes(struct write_funcs *w,dib_info *d,
                         void (*notify)(void *,const struct wine_rect *),void *opaque) {
  if (!notify) return;
  w->target=d;w->original=d->funcs;w->funcs=*d->funcs;w->notify=notify;w->opaque=opaque;
  w->funcs.solid_rects=write_solid;w->funcs.pattern_rects=write_pattern;
  w->funcs.copy_rect=write_copy;w->funcs.blend_rects=write_blend;
  d->funcs=&w->funcs;
}
/* Wine dibdrv_PutImage matching_color_info: no conversion needed. */
static BOOL glue_matching(const dib_info *a, const dib_info *b) {
  if (a->bit_count != b->bit_count)
    return FALSE;
  switch (a->bit_count) {
  case 1: case 4: case 8:
    return a->color_table_size == b->color_table_size &&
           !memcmp(a->color_table, b->color_table, a->color_table_size * sizeof(RGBQUAD));
  case 16: case 32:
    return a->red_mask == b->red_mask && a->green_mask == b->green_mask && a->blue_mask == b->blue_mask;
  }
  return TRUE;
}
/* CiukiOS keeps the bits a 16- or 32-bit pixel does not use (the X of
 * USER's XRGB8888 window surfaces, bit 15 of XRGB1555), as gdi32 always did;
 * Wine's primitives write whole pixels. */
struct glue_spare {
  uint8_t *saved;
  size_t bytes;
  DWORD keep;
};
static DWORD glue_keep_mask(const struct wine_dib *w) {
  if (w->bpp != 16 && w->bpp != 32)
    return 0;
  DWORD all = w->bpp == 16 ? 0xffffu : 0xffffffffu;
  return all & ~(w->masks[0] | w->masks[1] | w->masks[2]);
}
static uint8_t *glue_row(const struct wine_dib *w, int y) {
  return w->bits + (size_t)(w->top_down ? y : w->height - 1 - y) * (size_t)w->pitch;
}
/* The Animate mask expands to only two device colours. Build four-pixel
 * groups once, instead of extracting and encoding each bit on every row.
 * Other formats/dithering retain Wine's converter unchanged. */
static BOOL convert_mono_16(dib_info *dst, const dib_info *src, const RECT *r) {
  if (dst->bit_count != 16 || src->bit_count != 1 || src->color_table_size != 2 || (r->left & 7))
    return FALSE;
  int conversion __attribute__((cleanup(gdi_conversion_end))) =
      (uint64_t)(r->right-r->left)*(r->bottom-r->top)>=4096 ? gdi_conversion_begin(2) : -1;
  WORD colors[2] = {rgbquad_to_pixel_masks(dst, src->color_table[0]),
                    rgbquad_to_pixel_masks(dst, src->color_table[1])};
  WORD groups[16][4];
  for (unsigned n=0;n<16;n++)
    for (unsigned k=0;k<4;k++) groups[n][k]=colors[(n>>(3-k))&1];
  int width=r->right-r->left;
  for (int y=0;y<r->bottom-r->top;y++) {
    const BYTE *in=get_pixel_ptr_1(src,r->left,r->top+y);
    WORD *out=get_pixel_ptr_16(dst,0,y);
    int x=0;
    for (;x+8<=width;x+=8,in++,out+=8) {
      memcpy(out,groups[*in>>4],8);memcpy(out+4,groups[*in&15],8);
    }
    for (;x<width;x++) *out++=colors[(*in>>(7-(x&7)))&1];
    memset(out,0,((dst->width+1)&~1)*2-width*2);
  }
  return TRUE;
}
/* Wine convert_to_16 (1-bit source) followed by R2_MASKPEN. With
 * complete mask bytes and no spare bits the two operations can share a
 * row. No temporary DIB, second walk or read outside a clip. */
static BOOL mono_and_565(const dib_info *dst,const RECT *target,const dib_info *src,const RECT *sr,
                         const struct clipped_rects *clips,
                         void (*notify)(void *,const struct wine_rect *),void *opaque) {
  if (dst->bit_count!=16 || dst->red_mask!=0xf800 || dst->green_mask!=0x7e0 || dst->blue_mask!=31 ||
      src->bit_count!=1 || src->color_table_size!=2) return FALSE;
  for (int i=0;i<clips->count;i++) {
    const RECT *r=&clips->rects[i];
    if ((sr->left+r->left-target->left)&7 || (r->right-r->left)&7) return FALSE;
  }
  int conversion __attribute__((cleanup(gdi_conversion_end))) =
      (uint64_t)(target->right-target->left)*(target->bottom-target->top)>=4096 ? gdi_conversion_begin(2) : -1;
  WORD c[2]={rgbquad_to_pixel_masks(dst,src->color_table[0]),rgbquad_to_pixel_masks(dst,src->color_table[1])};
  DWORD groups[16][2];
  for (unsigned n=0;n<16;n++) {
    groups[n][0]=c[n>>3]|((DWORD)c[(n>>2)&1]<<16);
    groups[n][1]=c[(n>>1)&1]|((DWORD)c[n&1]<<16);
  }
  for (int i=0;i<clips->count;i++) {
    const RECT *r=&clips->rects[i];
    for (int y=r->top;y<r->bottom;y++) {
      const BYTE *in=get_pixel_ptr_1(src,sr->left+r->left-target->left,sr->top+y-target->top);
      BYTE *out=(BYTE *)get_pixel_ptr_16(dst,r->left,y);
      for (int x=r->left;x<r->right;x+=8,out+=16) {
        BYTE v=*in++;
        DWORD pixels[4];
        __builtin_memcpy(pixels,out,16);
        pixels[0]&=groups[v>>4][0];pixels[1]&=groups[v>>4][1];
        pixels[2]&=groups[v&15][0];pixels[3]&=groups[v&15][1];
        __builtin_memcpy(out,pixels,16);
      }
    }
    if (notify) {struct wine_rect rect={r->left,r->top,r->right,r->bottom};notify(opaque,&rect);}
  }
  return TRUE;
}
/* Common two-input 565 ROPs operate on two pixels at a time. Avoid the
 * generic ROP-code interpreter's masks/shifts for every WORD. Overlap and
 * spare-bit layouts keep the upstream path. */
static BOOL rop_565(const dib_info *dst,const RECT *target,const dib_info *src,const RECT *sr,
                    const struct clipped_rects *clips,unsigned rop,
                    void (*notify)(void *,const struct wine_rect *),void *opaque) {
  if (!src || dst->bit_count!=16 || src->bit_count!=16 ||
      dst->red_mask!=0xf800 || dst->green_mask!=0x7e0 || dst->blue_mask!=31 ||
      src->red_mask!=dst->red_mask || src->green_mask!=dst->green_mask || src->blue_mask!=dst->blue_mask ||
      (rop!=0x88 && rop!=0xee && rop!=0x66)) return FALSE;
  uintptr_t d0=(uintptr_t)dst->bits.ptr,s0=(uintptr_t)src->bits.ptr;
  uintptr_t dn=(uintptr_t)get_pixel_ptr_16(dst,0,dst->height-1),sn=(uintptr_t)get_pixel_ptr_16(src,0,src->height-1);
  uintptr_t dlo=d0<dn?d0:dn,dhi=(d0>dn?d0:dn)+(size_t)dst->width*2;
  uintptr_t slo=s0<sn?s0:sn,shi=(s0>sn?s0:sn)+(size_t)src->width*2;
  if (dlo<shi && slo<dhi) return FALSE;
  int conversion __attribute__((cleanup(gdi_conversion_end))) =
      (uint64_t)(target->right-target->left)*(target->bottom-target->top)>=4096 ? gdi_conversion_begin(3) : -1;
  for (int i=0;i<clips->count;i++) {
    const RECT *r=&clips->rects[i];
    for (int y=r->top;y<r->bottom;y++) {
      BYTE *out=(BYTE *)get_pixel_ptr_16(dst,r->left,y);
      const BYTE *in=(const BYTE *)get_pixel_ptr_16(src,sr->left+r->left-target->left,sr->top+y-target->top);
      int x=r->left;
      for (;x+2<=r->right;x+=2,in+=4,out+=4) {
        DWORD a,b;__builtin_memcpy(&a,out,4);__builtin_memcpy(&b,in,4);
        a=rop==0x88 ? a&b : rop==0xee ? a|b : a^b;__builtin_memcpy(out,&a,4);
      }
      if (x<r->right) {
        WORD a,b;__builtin_memcpy(&a,out,2);__builtin_memcpy(&b,in,2);
        a=rop==0x88 ? a&b : rop==0xee ? a|b : a^b;__builtin_memcpy(out,&a,2);
      }
    }
    if (notify) {struct wine_rect rect={r->left,r->top,r->right,r->bottom};notify(opaque,&rect);}
  }
  return TRUE;
}
static BOOL glue_spare_save(struct glue_spare *s, const struct wine_dib *w, const RECT *r, int n) {
  s->saved = NULL;
  s->keep = glue_keep_mask(w);
  if (!s->keep)
    return TRUE;
  size_t count = 0;
  for (int i = 0; i < n; i++)
    count += (size_t)(r[i].right - r[i].left) * (size_t)(r[i].bottom - r[i].top);
  s->bytes = count * (size_t)(w->bpp / 8);
  if (!count)
    return TRUE;
  if (!(s->saved = malloc(s->bytes)))
    return FALSE;
  uint8_t *out = s->saved;
  for (int i = 0; i < n; i++)
    for (int y = r[i].top; y < r[i].bottom; y++) {
      size_t len = (size_t)(r[i].right - r[i].left) * (size_t)(w->bpp / 8);
      memcpy(out, glue_row(w, y) + (size_t)r[i].left * (size_t)(w->bpp / 8), len);
      out += len;
    }
  return TRUE;
}
static void glue_spare_restore(struct glue_spare *s, const struct wine_dib *w, const RECT *r, int n,
                                void (*notify)(void *,const struct wine_rect *),void *opaque) {
  if (!s->saved)
    return;
  const uint8_t *in = s->saved;
  for (int i = 0; i < n; i++)
    for (int y = r[i].top; y < r[i].bottom; y++) {
      uint8_t *p = glue_row(w, y) + (size_t)r[i].left * (size_t)(w->bpp / 8);
      for (int x = r[i].left; x < r[i].right; x++) {
        if (w->bpp == 16) {
          WORD now, was;
          __builtin_memcpy(&now, p, 2);
          __builtin_memcpy(&was, in, 2);
          now = (WORD)((now & ~s->keep) | (was & s->keep));
          __builtin_memcpy(p, &now, 2);
          p += 2, in += 2;
        } else {
          DWORD now, was;
          __builtin_memcpy(&now, p, 4);
          __builtin_memcpy(&was, in, 4);
          now = (now & ~s->keep) | (was & s->keep);
          __builtin_memcpy(p, &now, 4);
          p += 4, in += 4;
        }
      }
    }
  if (notify) for (int i=0;i<n;i++) {
    struct wine_rect q={r[i].left,r[i].top,r[i].right,r[i].bottom};
    if (!IsRectEmpty(&r[i])) notify(opaque,&q);
  }
  free(s->saved);
  s->saved = NULL;
}
int wine_dib_rop_written(const struct wine_dib *dst, const struct wine_rect *dst_rect,
                 const struct wine_rect *clips, unsigned clip_count,
                 const struct wine_dib *src, int sx, int sy,
                 const struct wine_dib *pattern, int org_x, int org_y,
                 unsigned rop3, void (*notify)(void *,const struct wine_rect *),void *opaque) {
  if (!wine_dib_supported(dst) || (src && !wine_dib_supported(src)) ||
      (pattern && (pattern->bpp != dst->bpp || pattern->width != 8 || pattern->height != 8)) ||
      rop3 > 255 || !clip_count)
    return clip_count == 0;
  /* A scroll inside one 1- or 4-bit bitmap stays with the per-pixel engine
   * (it copies the source first); Wine's sub-byte shifting copies are
   * exact for distinct bitmaps (equivalence test), not for these. */
  if (src && src->bpp < 8 && src->bits < dst->bits + (size_t)dst->pitch * (size_t)dst->height &&
      dst->bits < src->bits + (size_t)src->pitch * (size_t)src->height)
    return -1;
  static dibdrv_physdev zero;
  dibdrv_physdev pdev = zero;
  struct glue_dib d, s;
  glue_init(&d, dst);
  pdev.dib = d.dib;
  struct write_funcs writes;watch_writes(&writes,&pdev.dib,notify,opaque);
  RECT target = {dst_rect->left, dst_rect->top, dst_rect->right, dst_rect->bottom};
  struct clipped_rects clipped;
  init_clipped_rects(&clipped);
  if (clip_count > ARRAY_SIZE(clipped.buffer) &&
      !(clipped.rects = malloc(clip_count * sizeof(RECT))))
    return 0;
  for (unsigned i = 0; i < clip_count; i++)
    clipped.rects[i] = (RECT){clips[i].left, clips[i].top, clips[i].right, clips[i].bottom};
  clipped.count = (int)clip_count;
  int width = target.right - target.left, height = target.bottom - target.top;
  RECT src_rect = {sx, sy, sx + width, sy + height};
  dib_info *source = NULL, converted;
  BOOL have_converted = FALSE;
  int ok = 1;
  if (src) {
    glue_init(&s, src);
    source = &s.dib;
    if (rop3==0x88 && mono_and_565(&pdev.dib,&target,source,&src_rect,&clipped,notify,opaque)) {
      free_clipped_rects(&clipped);
      return 1;
    }
    if (!glue_matching(&pdev.dib, &s.dib)) {
      /* dibdrv_PutImage: the source in the destination's format first. */
      if (create_tmp_dib(&pdev.dib, width, height, &converted)) {
        free_clipped_rects(&clipped);
        return 0;
      }
      have_converted = TRUE;
      if (!convert_mono_16(&converted,&s.dib,&src_rect))
        converted.funcs->convert_to(&converted, &s.dib, &src_rect, FALSE);
      src_rect = (RECT){0, 0, width, height};
      source = &converted;
    }
  }
  /* The pattern brush (objects.c pattern_brush) over gdi32's 8x8 brush
   * rendered in the destination's format, in Wine's DWORD-aligned rows. */
  uint8_t pattern_bits[8 * 32];
  /* Wine expresses some ROPs that ignore the pattern (BLACKNESS, WHITENESS,
   * DSTINVERT) as pattern operations: a zero pattern stands in then. */
  {
    int stride = get_dib_stride(8, dst->bpp);
    if (pattern)
      for (int y = 0; y < 8; y++)
        memcpy(pattern_bits + y * stride, glue_row(pattern, y), (size_t)(dst->bpp * 8 + 7) / 8);
    else
      memset(pattern_bits, 0, sizeof(pattern_bits));
    copy_dib_color_info(&pdev.brush.dib, &pdev.dib);
    pdev.brush.dib.width = pdev.brush.dib.height = 8;
    pdev.brush.dib.stride = stride;
    pdev.brush.dib.rect = (RECT){0, 0, 8, 8};
    pdev.brush.dib.bits.ptr = pattern_bits;
    pdev.brush.style = BS_DIBPATTERN;
    pdev.brush.rop = -1;
    pdev.brush.rects = pattern_brush;
  }
  struct glue_spare spare;
  if (!glue_spare_save(&spare, dst, clipped.rects, clipped.count))
    ok = 0;
  else {
    POINT origin = {org_x, org_y};
    RECT unused = {0, 0, width, height};
    if (!rop_565(&pdev.dib,&target,source,&src_rect,&clipped,rop3,notify,opaque) &&
        execute_rop(&pdev, &target, source, source ? &src_rect : &unused, &clipped, &origin,
                    rop3 << 16))
      ok = 0;
    glue_spare_restore(&spare, dst, clipped.rects, clipped.count,notify,opaque);
  }
  free_brush_mask_bits(&pdev.brush);
  if (have_converted)
    free_dib_info(&converted);
  if (source == &s.dib)
    free_dib_info(&s.dib); /* copy_src_bits may have copied the source */
  free_clipped_rects(&clipped);
  return ok;
}
int wine_dib_rop(const struct wine_dib *dst, const struct wine_rect *dst_rect,
                 const struct wine_rect *clips, unsigned clip_count,
                 const struct wine_dib *src, int sx, int sy,
                 const struct wine_dib *pattern, int org_x, int org_y, unsigned rop3) {
  return wine_dib_rop_written(dst,dst_rect,clips,clip_count,src,sx,sy,pattern,org_x,org_y,rop3,NULL,NULL);
}

int wine_dib_convert(const struct wine_dib *dst, int dx, int dy,
                     const struct wine_dib *src, const struct wine_rect *src_rect) {
  int width = src_rect->right - src_rect->left, height = src_rect->bottom - src_rect->top;
  if (width <= 0 || height <= 0)
    return 1;
  struct wine_rect r = {dx, dy, dx + width, dy + height};
  if (wine_dib_copy(dst, &r, dx, dy, width, height, src, src_rect->left, src_rect->top, width, height))
    return 1;
  return wine_dib_rop(dst, &r, &r, 1, src, src_rect->left, src_rect->top, NULL, 0, 0, 0xcc) == 1;
}

/* Source reads in convert_to_16/24 are BYTE accesses for indexed and
 * BGR24 DIBs. A file's 14-byte BITMAPFILEHEADER can leave the first
 * scanline unaligned even though the pitch is a multiple of four. Keep
 * the stricter admission rule for all word/dword reads and general ROPs. */
static BOOL copy_source(const struct wine_dib *w) {
  if (!w->bits || w->width <= 0 || w->height <= 0 || w->pitch <= 0 ||
      (w->pitch & 3) || w->height > INT32_MAX / w->pitch)
    return FALSE;
  switch (w->bpp) {
  case 1: case 4: case 8:
    return w->colors && w->color_count == (1u << w->bpp);
  case 16:
    return wine_dib_supported(w) && w->masks[2] == 31 &&
        ((w->masks[0] == 0xf800 && w->masks[1] == 0x7e0) ||
         (w->masks[0] == 0x7c00 && w->masks[1] == 0x3e0));
  case 32:
    if (!wine_dib_supported(w)) return FALSE;
    /* fall through */
  case 24:
    return w->masks[0] == 0xff0000 && w->masks[1] == 0xff00 && w->masks[2] == 0xff;
  default:
    return FALSE;
  }
}

/* Wine 10.0 dibdrv/bitblt.c:1261-1290. GDI validated positive extents
 * and clipped the destination. Keep the existing left-edge sampling:
 * Wine's stretch_row advances on err > 0, so bias exact ties by one. */
static void stretch_copy(dib_info *dst, const RECT *r, const dib_info *src, POINT start,
                         int dx, int dy, int dw, int dh, int sw, int sh) {
  struct stretch_params params = {
      .err_start = 2 * (((r->left - dx) * sw) % dw + sw - dw) + 1,
      .err_add_1 = 2 * (sw - dw), .err_add_2 = 2 * sw,
      .length = r->right - r->left, .dst_inc = 1, .src_inc = 1};
  int err = (r->top - dy) * sh % dh;
  BOOL need_row = TRUE;
  for (int y = r->top; y < r->bottom; y++) {
    if (need_row) {
      POINT dest = {r->left, y};
      dst->funcs->stretch_row(dst, &dest, src, &start, &params, STRETCH_DELETESCANS, FALSE);
    } else {
      RECT row = {r->left, y, r->right, y + 1};
      POINT last = {r->left, y - 1};
      dst->funcs->copy_rect(dst, &row, dst, &last, R2_COPYPEN, 0);
    }
    err += sh;
    need_row = err >= dh;
    if (need_row) {
      err -= dh;
      start.y++;
    }
  }
}

/* Give the compiler the constant field positions for the usual device
 * format. The upstream conversion loop otherwise shifts all three BGR
 * components by runtime amounts for every pixel, even on a 565 screen. */
static __attribute__((flatten)) void convert_bgr565(dib_info dst, dib_info src, const RECT *r) {
  dst.red_shift = 11;
  dst.green_shift = 5;
  dst.blue_shift = 0;
  dst.red_len = dst.blue_len = 5;
  dst.green_len = 6;
  src.bit_count = 24;
  convert_to_16(&dst, &src, r, FALSE);
}

static void convert_copy(dib_info *dst, const dib_info *src, const RECT *r) {
  if (dst->bit_count == 16 && dst->red_mask == 0xf800 && src->bit_count == 24)
    convert_bgr565(*dst, *src, r);
  else
    dst->funcs->convert_to(dst, src, r, FALSE);
}

int wine_dib_copy(const struct wine_dib *dst, const struct wine_rect *clip,
                  int dx, int dy, int dw, int dh, const struct wine_dib *src,
                  int sx, int sy, int sw, int sh) {
  /* No Wine primitive writes just the RGB portion of an XRGB pixel.
   * Keep the existing masked rows for these and the palette encoder for
   * unequal tables. Avoid allocating any spare-bit save/restore image. */
  if (!wine_dib_supported(dst) || dst->bpp < 8 || glue_keep_mask(dst) ||
      !copy_source(dst) || !copy_source(src) ||
      sw <= 0 || sh <= 0 || sw > dw || sh > dh || dw > 32767 || dh > 32767 ||
      sx < 0 || sy < 0 || (int64_t)sx + sw > src->width || (int64_t)sy + sh > src->height ||
      clip->left < 0 || clip->top < 0 || clip->right > dst->width || clip->bottom > dst->height ||
      clip->left < dx || clip->top < dy || (int64_t)clip->right > (int64_t)dx + dw ||
      (int64_t)clip->bottom > (int64_t)dy + dh)
    return 0;
  uintptr_t s0 = (uintptr_t)src->bits, d0 = (uintptr_t)dst->bits;
  if (s0 < d0 ? d0 - s0 < (size_t)src->pitch * src->height
              : s0 - d0 < (size_t)dst->pitch * dst->height)
    return 0;
  RECT r = {clip->left, clip->top, clip->right, clip->bottom};
  int w = r.right - r.left, h = r.bottom - r.top;
  if (w <= 0 || h <= 0) return 1;
  struct glue_dib d, s;
  glue_init(&d, dst);
  glue_init(&s, src);
  BOOL stretch = sw != dw || sh != dh;
  POINT start = {sx + (r.left - dx) * sw / dw, sy + (r.top - dy) * sh / dh};
  const dib_info *source = &s.dib;
  dib_info converted;
  if (!glue_matching(&d.dib, source)) {
    if (dst->bpp == 8) return 0;
    RECT from = {start.x, start.y, sx + (r.right - 1 - dx) * sw / dw + 1,
                 sy + (r.bottom - 1 - dy) * sh / dh + 1};
    /* convert_to writes from (0,0) and clears DWORD padding. A packed
     * view is safe only when no padding can spill into a neighbour. */
    if (!stretch && get_dib_stride(w, dst->bpp) == w * (dst->bpp / 8)) {
      dib_info view = d.dib;
      view.bits.ptr = glue_row(dst, r.top) + (size_t)r.left * (dst->bpp / 8);
      view.width = w;
      view.height = h;
      view.rect = (RECT){0, 0, w, h};
      convert_copy(&view, source, &from);
      return 1;
    }
    /* Allocate only the sampled source bounds, before the first store.
     * Allocation failure leaves the clipped scalar fallback untouched. */
    if (create_tmp_dib(&d.dib, from.right - start.x, from.bottom - start.y, &converted))
      return 0;
    convert_copy(&converted, source, &from);
    source = &converted;
    start = (POINT){0, 0};
  }
  if (stretch)
    stretch_copy(&d.dib, &r, source, start, dx, dy, dw, dh, sw, sh);
  else
    d.dib.funcs->copy_rect(&d.dib, &r, source, &start, R2_COPYPEN, 0);
  if (source == &converted) free_dib_info(&converted);
  return 1;
}
int wine_dib_mono(const struct wine_dib *dst, const struct wine_dib *src, uint32_t key) {
  /* Wine compares whole source pixels; gdi32 has always ignored the bits a
   * pixel does not use (the X of XRGB), so such sources keep its loop.
   * Their key encoding must also remain w32_dib_encode's: Wine packs
   * nine-bit fields differently (e.g. red in mask 0x7fc0). */
  if (dst->bpp != 1 || !wine_dib_supported(src) || dst->width < src->width ||
      dst->height < src->height || dst->pitch < get_dib_stride(src->width, 1) ||
      glue_keep_mask(src))
    return 0;
  struct glue_dib s, d;
  glue_init(&s, src);
  /* nulldrv_StretchBlt: a 1-bit destination without a colour table gets
   * the one-entry table of the source DC's background colour. */
  RGBQUAD background = {(BYTE)key, (BYTE)(key >> 8), (BYTE)(key >> 16), 0};
  if (src->bpp==16) {
    int conversion __attribute__((cleanup(gdi_conversion_end))) =
        (uint64_t)src->width*src->height>=4096 ? gdi_conversion_begin(1) : -1;
    WORD value=rgbquad_to_pixel_masks(&s.dib,background);
    /* convert_to_1 compares encoded pixels. The admission above
     * guarantees all 16 bits participate. Pack MSB first, with a cheap
     * test for a byte of background, common on transparent frames. */
    DWORD pair=value|((DWORD)value<<16);
    for (int y=0;y<src->height;y++) {
      const BYTE *in=glue_row(src,y);BYTE *out=glue_row(dst,y);
      int x=0;
      for (;x+8<=src->width;x+=8) {
        DWORD words[4];
        __builtin_memcpy(words,in+2*x,16);
        if (words[0]==pair && words[1]==pair && words[2]==pair && words[3]==pair)
          out[x/8]=0xff;
        else {
          BYTE bits=0;
          for (int k=0;k<4;k++) {
            DWORD v=words[k]^pair;
            bits=(bits<<2)|((!(v&0xffff))<<1)|(!(v>>16));
          }
          out[x/8]=bits;
        }
      }
      if (x<src->width) {
        BYTE bits=0;
        for (int k=0;x+k<src->width;k++) {
          WORD pixel;__builtin_memcpy(&pixel,in+2*(x+k),2);
          bits|=(pixel==value)<<(7-k);
        }
        out[x/8]=bits;
      }
      memset(out+(src->width+7)/8,0,(src->width+31)/32*4-(src->width+7)/8);
    }
    return 1;
  }
  BITMAPINFOHEADER bi = {sizeof(bi), src->width, dst->top_down ? -src->height : src->height, 1, 1,
                         BI_RGB, 0, 0, 0, 1, 0};
  init_dib_info(&d.dib, &bi, dst->pitch, NULL, &background, dst->bits);
  if (!dst->top_down) /* a bottom-up destination taller than the source */
    d.dib.bits.ptr = dst->bits + (size_t)(dst->height - 1) * (size_t)dst->pitch;
  RECT rect = {0, 0, src->width, src->height};
  d.dib.funcs->convert_to(&d.dib, &s.dib, &rect, FALSE);
  return 1;
}
int wine_dib_solid(const struct wine_dib *dst, const struct wine_rect *rects, unsigned count,
                   uint32_t pixel) {
  if (!wine_dib_supported(dst) || count > 32)
    return 0;
  struct glue_dib d;
  glue_init(&d, dst);
  RECT r[32];
  for (unsigned i = 0; i < count; i++)
    r[i] = (RECT){rects[i].left, rects[i].top, rects[i].right, rects[i].bottom};
  /* D = (D & AND) ^ XOR keeps the unused bits without a copy. */
  DWORD keep = glue_keep_mask(dst);
  /* One repeated store for a contiguous span of complete device rows.
   * A partial row, row padding or a spare bit keeps Wine's row walk. */
  if (count == 1 && !keep && dst->bpp == 16 && !r[0].left &&
      r[0].right == dst->width && dst->pitch == dst->width * 2) {
    WORD *first = (WORD *)glue_row(dst, dst->top_down ? r[0].top : r[0].bottom - 1);
    memset_16(first, (WORD)pixel, (r[0].bottom - r[0].top) * dst->width);
  } else
    d.dib.funcs->solid_rects(&d.dib, (int)count, r, keep, pixel & ~keep);
  return 1;
}
int wine_dib_blend_written(const struct wine_dib *dst, const struct wine_rect *dst_rect,
                   const struct wine_rect *clips, unsigned clip_count,
                   const struct wine_dib *src, int sx, int sy, uint32_t blend,
                   void (*notify)(void *,const struct wine_rect *),void *opaque) {
  if (!clip_count)
    return 1;
  if (!wine_dib_supported(dst) || !wine_dib_supported(src))
    return 0;
  int width = dst_rect->right - dst_rect->left, height = dst_rect->bottom - dst_rect->top;
  struct glue_dib d, s;
  glue_init(&d, dst);
  struct write_funcs writes;watch_writes(&writes,&d.dib,notify,opaque);
  glue_init(&s, src);
  /* dibdrv_AlphaBlend / blend_bitmapinfo: the source as 32-bit BGRA. */
  BITMAPINFOHEADER bi = {sizeof(bi), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
  dib_info argb;
  void *bits = malloc((size_t)width * (size_t)height * 4);
  if (!bits)
    return 0;
  init_dib_info(&argb, &bi, width * 4, NULL, NULL, bits);
  RECT src_rect = {sx, sy, sx + width, sy + height};
  argb.funcs->convert_to(&argb, &s.dib, &src_rect, FALSE);
  RECT local[32], *r = clip_count <= 32 ? local : malloc(clip_count * sizeof(RECT));
  if (!r) {
    free(bits);
    return 0;
  }
  for (unsigned i = 0; i < clip_count; i++)
    r[i] = (RECT){clips[i].left, clips[i].top, clips[i].right, clips[i].bottom};
  struct glue_spare spare;
  int ok = glue_spare_save(&spare, dst, r, (int)clip_count);
  if (ok) {
    POINT offset = {-dst_rect->left, -dst_rect->top};
    BLENDFUNCTION f = {(BYTE)blend, (BYTE)(blend >> 8), (BYTE)(blend >> 16), (BYTE)(blend >> 24)};
    d.dib.funcs->blend_rects(&d.dib, (int)clip_count, r, &argb, &offset, f);
    glue_spare_restore(&spare, dst, r, (int)clip_count,notify,opaque);
  }
  if (r != local)
    free(r);
  free(bits);
  return ok;
}

int wine_dib_blend(const struct wine_dib *dst,const struct wine_rect *dst_rect,
                   const struct wine_rect *clips,unsigned clip_count,
                   const struct wine_dib *src,int sx,int sy,uint32_t blend) {
  return wine_dib_blend_written(dst,dst_rect,clips,clip_count,src,sx,sy,blend,NULL,NULL);
}
