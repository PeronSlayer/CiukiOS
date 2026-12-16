/* DIB/DDB object and transfer facades. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#include "internal.h"
#include "paint.h"
#include "wine_dib.h"
#include "../../../apps/libdeskui/dibparse.h"
/* D3DKMT's DC-from-memory operation has a useful Windows 98 equivalent:
 * a GDI memory DC over caller-owned DIB storage. No WDDM adapter/device is
 * created. Keep the SDK record private; GDI handles are 32-bit on the wire. */
struct memory_dc {
  void *memory;
  DWORD format, width, height, pitch;
  HDC device;
  const PALETTEENTRY *colors;
  HDC dc;
  HBITMAP bitmap;
};
#ifndef W32_HOST_MODEL
_Static_assert(sizeof(struct memory_dc) == 36, "D3DKMT_CREATEDCFROMMEMORY PE32");
_Static_assert(__builtin_offsetof(struct memory_dc, dc) == 28, "D3D memory DC output");
#endif
int32_t W32API D3DKMTCreateDCFromMemory(void *record) {
  GDI_GUARD;
  struct memory_dc *a = record;
  if (!a || !a->memory || !gdi_dc(a->device) || !a->width || !a->height ||
      a->width > GDI_LIMIT || a->height > GDI_LIMIT ||
      (uint64_t)a->pitch * a->height > UINT32_MAX)
    return (int32_t)0xc000000du;
  struct w32_dib dib = {.bits = a->memory, .width = a->width, .height = a->height,
      .pitch = a->pitch, .size = a->pitch * a->height, .top_down = 1};
  switch (a->format) {
  case 20: /* R8G8B8 */
    dib.bpp = 24; dib.masks[0] = 0xff0000; dib.masks[1] = 0xff00; dib.masks[2] = 0xff; break;
  case 21: case 22: /* A8R8G8B8 / X8R8G8B8 */
    dib.bpp = 32; dib.masks[0] = 0xff0000; dib.masks[1] = 0xff00; dib.masks[2] = 0xff; break;
  case 23: /* R5G6B5 */
    dib.bpp = 16; dib.masks[0] = 0xf800; dib.masks[1] = 0x7e0; dib.masks[2] = 0x1f; break;
  case 24: case 25: /* X1R5G5B5 / A1R5G5B5 */
    dib.bpp = 16; dib.masks[0] = 0x7c00; dib.masks[1] = 0x3e0; dib.masks[2] = 0x1f; break;
  case 26: case 30: /* A4R4G4B4 / X4R4G4B4 */
    dib.bpp = 16; dib.masks[0] = 0xf00; dib.masks[1] = 0xf0; dib.masks[2] = 0xf; break;
  case 41: /* P8 */
    dib.bpp = 8; dib.color_count = 256;
    if (!a->colors) gdi_system_palette(dib.colors);
    else for (unsigned i = 0; i < 256; i++)
      dib.colors[i] = (DWORD)a->colors[i].peRed << 16 | (DWORD)a->colors[i].peGreen << 8 | a->colors[i].peBlue;
    break;
  default: return (int32_t)0xc00000bbu;
  }
  if (!w32_dib_validate(&dib)) return (int32_t)0xc000000du;
  HDC dc = CreateCompatibleDC(a->device);
  if (!dc) return (int32_t)0xc0000017u;
  HBITMAP bitmap;
  struct object *o = gdi_new(GDI_BITMAP, &bitmap);
  if (!o) { DeleteDC(dc); return (int32_t)0xc0000017u; }
  o->u.bitmap.dib = dib;
  o->u.bitmap.dib_section = 1;
  o->u.bitmap.external_dc = dc;
  if (!SelectObject(dc, bitmap)) {
    DeleteObject(bitmap); DeleteDC(dc); return (int32_t)0xc0000017u;
  }
  a->dc = dc; a->bitmap = bitmap;
  return 0;
}
int32_t W32API D3DKMTDestroyDCFromMemory(const void *record) {
  GDI_GUARD;
  const HGDIOBJ *a = record;
  struct dc *d = a ? gdi_dc(a[0]) : 0;
  struct object *b = a ? gdi_object(a[1], GDI_BITMAP) : 0;
  if (!d || !b || !b->u.bitmap.external_dc || b->u.bitmap.external_dc != a[0] ||
      d->s.bitmap != a[1]) return (int32_t)0xc000000du;
  if (!DeleteDC(a[0]) || !DeleteObject(a[1])) return (int32_t)0xc0000001u;
  return 0;
}
static int gdi_layout(HDC h, const BITMAPINFO *info, unsigned usage, void *bits,
                      struct w32_dib *d, struct dib_layout *layout) {
  /* Pointer APIs have no allocation-length parameter. The caller supplies a
   * complete header/table; compressed bits are bounded by biSizeImage. */
  if (usage > 1 || !dib_layout_read(info, UINT32_MAX, usage, layout)) return 0;
  const struct dib_layout *l = layout;
  *d = (struct w32_dib){.bits=bits, .width=l->width, .height=l->height,
      .bpp=l->bpp, .top_down=l->top_down, .pitch=l->pitch, .size=l->size};
  for (unsigned i=0;i<3;i++) d->masks[i]=l->masks[i];
  if (d->bpp<=8) {
    d->color_count=l->colors;
    struct dc *dc=gdi_dc(h);
    struct object *palette=dc ? gdi_object(dc->s.palette,GDI_PALETTE) : 0;
    for (unsigned i=0;i<d->color_count;i++) {
      if (usage==DIB_PAL_COLORS) {
        unsigned index=dib_u16((const uint8_t *)info+l->table+i*2);
        if (!palette || index>=palette->u.palette.count) return 0;
        PALETTEENTRY c=palette->u.palette.entries[index];
        d->colors[i]=((DWORD)c.peRed<<16)|((DWORD)c.peGreen<<8)|c.peBlue;
      } else d->colors[i]=dib_palette_rgb((const uint8_t *)info,l,i);
    }
  }
  return 1;
}
int gdi_info(HDC h, const BITMAPINFO *info, unsigned usage, void *bits,
             struct w32_dib *d) {
  struct dib_layout l;
  return gdi_layout(h,info,usage,bits,d,&l) && l.compression!=1 && l.compression!=2;
}
/* Temporary decoded storage and write coverage belong to the input API. */
struct dib_input {
  struct w32_dib dib, coverage;
  void *allocation;
  DWORD allocation_size;
};
static int input_read(HDC h, const BITMAPINFO *info, unsigned usage,
                       const void *bits, struct dib_input *input, int covered) {
  struct dib_layout l;
  *input=(struct dib_input){0};
  if (!bits || !gdi_layout(h,info,usage,(void *)bits,&input->dib,&l)) return 0;
  if (l.compression!=1 && l.compression!=2) return 1;
  if (!l.image_bytes || !dib_rle(&l,bits,l.image_bytes,0)) return 0;
  DWORD pitch=(l.width+7)/8, mask_size=covered ? pitch*l.height : 0;
  input->allocation_size=l.size+mask_size;
  uint8_t *p=gdi_alloc(input->allocation_size);
  if (!p) return 0;
  if (!dib_rle_covered(&l,bits,l.image_bytes,p,covered ? p+l.size : 0)) {
    gdi_free(p,input->allocation_size); return 0;
  }
  input->dib.bits=p; input->allocation=p;
  if (covered) input->coverage=(struct w32_dib){.bits=p+l.size,
      .width=l.width,.height=l.height,.pitch=pitch,.size=mask_size,
      .bpp=1,.color_count=2,.colors={0,0xffffff}};
  return 1;
}
int gdi_source(HDC h, const BITMAPINFO *info, unsigned usage, const void *bits,
                struct w32_dib *d, void **allocation) {
  struct dib_input input;
  *allocation=0;
  if (!input_read(h,info,usage,bits,&input,0)) return 0;
  *d=input.dib; *allocation=input.allocation;
  return 1;
}
#ifndef W32_HOST_MODEL
__declspec(dllimport) void *W32API MapViewOfFile(void *, DWORD, DWORD, DWORD,
                                                 DWORD);
#else
extern void *W32API MapViewOfFile(void *, DWORD, DWORD, DWORD, DWORD);
#endif
HBITMAP W32API CreateDIBSection(HDC h, const BITMAPINFO *info, unsigned usage,
                                void **out, void *section, DWORD offset) {
  GDI_GUARD_OP(CIUKI_W32_GDI_CREATE);
  /* ppvBits may be NULL: Windows (including Win98/ME for a 40-byte header)
   * and Wine 10.0 win32u/dib.c NtGdiCreateDIBSection ("if (bits) *bits")
   * create the section anyway; Wine COMCTL32 ImageList_CreateImage relies
   * on it (Wine 10.0 dlls/gdi32/tests/bitmap.c test_bitmapinfoheadersize). */
  if (out)
    *out = 0;
  struct w32_dib dib;
  if ((h && !gdi_dc(h)) || (offset & 3) || (!section && offset) ||
      !gdi_info(h, info, usage, 0, &dib))
    return 0;
  HBITMAP handle;
  struct object *o = gdi_new(GDI_BITMAP, &handle);
  if (!o)
    return 0;
  struct bitmap *b = &o->u.bitmap;
  b->dib = dib;
  b->dib_section = 1;
  b->offset = offset;
  if (section) {
    DWORD base = offset & ~65535u, delta = offset - base;
    if (dib.size > 0xffffffffu - delta) {
      DeleteObject(handle);
      return 0;
    }
    b->allocation = MapViewOfFile(section, 2, 0, base, delta + dib.size);
    if (b->allocation) {
      b->section = section;
      b->dib.bits = (uint8_t *)b->allocation + delta;
    }
  } else {
    b->alloc_size = dib.size;
    b->allocation = gdi_alloc_pages(dib.size); /* page-aligned, as on Windows */
    b->dib.bits = b->allocation;
  }
  if (!b->allocation) {
    DeleteObject(handle);
    return 0;
  }
  gdi_paint_bitmap(b,0,0);
  if (out)
    *out = b->dib.bits;
  return handle;
}
HBITMAP W32API CreateBitmap(int width, int height, unsigned planes,
                            unsigned bpp, const void *bits) {
  GDI_GUARD_OP(CIUKI_W32_GDI_CREATE);
  if (width < 0 || height < 0 || width > 8192 || height > 8192 || planes != 1)
    return 0;
  if (!width || !height)
    return CreateBitmap(1, 1, 1, 1, 0);
  if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)
    return 0;
  HBITMAP h;
  struct object *o = gdi_new(GDI_BITMAP, &h);
  if (!o)
    return 0;
  struct bitmap *b = &o->u.bitmap;
  b->dib = (struct w32_dib){.width = (DWORD)width,
                            .height = (DWORD)height,
                            .pitch = ((DWORD)width * bpp + 15) / 16 * 2,
                            .bpp = bpp,
                            .top_down = 1};
  b->dib.size = b->dib.pitch * b->dib.height;
  b->alloc_size = b->dib.size;
  b->mono = bpp == 1;
  b->allocation = gdi_alloc(b->alloc_size);
  b->dib.bits = b->allocation;
  if (!b->allocation) {
    DeleteObject(h);
    return 0;
  }
  if (bits)
    w32_copy(b->allocation, bits, b->alloc_size);
  else {
    /* Wine heap_allocate_large commits zero-backed VM without a memset.
     * Materialize the private DDB before its first draw. Cover an unaligned
     * heap block's final page too. Never touch a caller's section here. */
    volatile uint8_t *storage=b->allocation;
    for (DWORD i=0;i<b->alloc_size;i+=4096) storage[i]=0;
    storage[b->alloc_size-1]=0;
  }
  if (bpp <= 8) {
    DWORD system[256];
    gdi_system_palette(system);
    b->dib.color_count = 1u << bpp;
    for (unsigned i = 0; i < b->dib.color_count; i++)
      b->dib.colors[i] = bpp == 1 ? (i ? 0xffffff : 0) : system[i];
  } else {
    b->dib.masks[0] = bpp == 16 ? 0x7c00 : 0xff0000;
    b->dib.masks[1] = bpp == 16 ? 0x3e0 : 0xff00;
    b->dib.masks[2] = bpp == 16 ? 0x1f : 0xff;
  }
  gdi_paint_bitmap(b,0,0);
  return h;
}
HBITMAP W32API CreateBitmapIndirect(const BITMAP *b) {
  return b ? CreateBitmap(b->bmWidth, b->bmHeight, b->bmPlanes, b->bmBitsPixel,
                          b->bmBits)
           : 0;
}
HBITMAP W32API CreateCompatibleBitmap(HDC h, int w, int height) {
  GDI_GUARD_OP(CIUKI_W32_GDI_CREATE);
  struct dc *d = gdi_dc(h);
  /* Only the format is inherited. A button-sized DDB must never pull
   * the window's stale resident pixels into the CPU staging image. */
  struct w32_dib *s = gdi_target_raw(d);
  if (!s)
    return 0;
  struct w32_dib display;
  if (d->display) {
    gdi_display_layout(&display);
    s = &display;
  }
  HBITMAP bitmap = CreateBitmap(w, height, 1, s->bpp, 0);
  struct object *b = gdi_object(bitmap, GDI_BITMAP);
  if (b && !b->stock && w && height) {
    for (unsigned i = 0; i < 3; i++)
      b->u.bitmap.dib.masks[i] = s->masks[i];
    b->u.bitmap.dib.color_count = s->color_count;
    w32_copy(b->u.bitmap.dib.colors, s->colors, sizeof(s->colors));
    gdi_paint_bitmap(&b->u.bitmap,0,0);
  }
  return bitmap;
}
HBITMAP W32API CreateDIBitmap(HDC h, const BITMAPINFOHEADER *header, DWORD init,
                              const void *bits, const BITMAPINFO *info,
                              unsigned usage) {
  GDI_GUARD_OP(CIUKI_W32_GDI_CREATE);
  if (!header) return 0;
  const uint8_t *raw=(const uint8_t *)header;
  DWORD size=dib_u32(raw);
  if (size!=12 && size!=40 && size!=52 && size!=56 && size!=108 && size!=124) return 0;
  int width=size==12 ? (int)dib_u16(raw+4) : (LONG)dib_u32(raw+4);
  int height=size==12 ? (int)dib_u16(raw+6) : (LONG)dib_u32(raw+8);
  if (width<=0 || width>8192 || !height || height < -8192 || height>8192) return 0;
  int lines=height<0 ? -height : height;
  /* Without a DC Windows creates a monochrome bitmap. */
  HBITMAP b=h ? CreateCompatibleBitmap(h,width,lines) : CreateBitmap(width,lines,1,1,0);
  if (b && (init & CBM_INIT) &&
      (!info || !bits ||
       !SetDIBits(h, b, 0,
                  (unsigned)lines,
                  bits, info, usage))) {
    DeleteObject(b);
    return 0;
  }
  return b;
}
BOOL W32API GdiFlush(void) { return 1; }
/* area3d round 2: gdi32's DIBs as the Wine 10.0 DIB engine sees them
 * (wine_dibdrv.c); the per-pixel engine below stays for what it does not
 * take (see wine_blt). */
int gdi_wine_engine = 1;
static int wine_transfer(struct w32_dib *dst, unsigned start, unsigned lines,
                         const struct w32_dib *src, int get) {
  if (!gdi_wine_engine || !w32_dib_validate(dst) || !w32_dib_validate(src))
    return 0;
  struct wine_dib to = wine_of(dst), from = wine_of(src);
  /* The rows scan_transfer maps one by one form one rectangle: the caller's
   * DIB numbers its scan lines from its own first row in memory. */
  int width = (int)(dst->width < src->width ? dst->width : src->width);
  const struct w32_dib *dib = get ? dst : src;
  int dy, sy;
  if (get) {
    dy = 0;
    sy = dib->top_down ? (int)start : (int)src->height - (int)start - (int)lines;
  } else {
    sy = 0;
    dy = dib->top_down ? (int)start : (int)dst->height - (int)start - (int)lines;
  }
  struct wine_rect rect = {0, sy, width, sy + (int)lines};
  return wine_dib_convert(&to, 0, dy, &from, &rect);
}
/* fx-ddraw8: Wine 10.0 win32u/dibdrv/bitblt.c matching_color_info: an
 * indexed transfer between DIBs of the same depth and the same colour table
 * copies the indices; only a different format converts through RGB. Nearest-
 * colour encoding would move duplicate palette entries (DXMfc.dll's sprite
 * sheets read the indices of a LoadImage(LR_CREATEDIBSECTION) 8-bpp DIB). */
static int same_indexed(const struct w32_dib *a, const struct w32_dib *b) {
  if (a->bpp > 8 || a->bpp != b->bpp || a->color_count != b->color_count)
    return 0;
  for (unsigned i = 0; i < a->color_count; i++)
    if ((a->colors[i] & 0xffffff) != (b->colors[i] & 0xffffff))
      return 0;
  return 1;
}
static DWORD transfer_value(const struct w32_dib *dst, const struct w32_dib *src,
                            int raw, int x, int y) {
  return raw ? w32_dib_raw(src, x, y) : w32_dib_encode(dst, w32_dib_rgb(src, x, y));
}
static int scan_transfer(struct w32_dib *dst, unsigned start, unsigned lines,
                         const struct w32_dib *src, int get) {
  unsigned height = get ? src->height : dst->height;
  if (start >= height)
    return 0;
  if (lines > height - start)
    lines = height - start;
  unsigned width = dst->width < src->width ? dst->width : src->width;
  /* Scan lines are numbered in the caller's DIB orientation (bottom-up DIBs
   * count from the bottom row); the bitmap side is addressed in logical
   * top-down rows, so orientation never depends on how the bitmap object
   * itself is stored (Microsoft SetDIBits/GetDIBits uStartScan). */
  /* fx-ddraw8 index-preserving copy first (same depth and colour table, as
   * Wine's matching_color_info); the Wine DIB engine converts the rest. */
  int raw = same_indexed(dst, src);
  if (!raw && wine_transfer(dst, start, lines, src, get))
    return (int)lines;
  const struct w32_dib *dib = get ? dst : src;
  for (unsigned i = 0; i < lines; i++) {
    unsigned sy =
        get ? (dib->top_down ? start + i : src->height - 1 - start - i)
            : (dib->top_down ? i : lines - 1 - i);
    unsigned dy =
        get ? (dib->top_down ? i : lines - 1 - i)
            : (dib->top_down ? start + i : dst->height - 1 - start - i);
    /* fx-hltrain round 2: an index-preserving 8-bit transfer is a row copy
     * (Wine 10.0 dlls/win32u/dib.c: matching colour tables copy the bits).
     * Half-Life's launcher reads back and rewrites the 8-bit bitmaps of its
     * owner-drawn buttons with GetDIBits/SetDIBits; each pixel went through
     * w32_dib_raw and w32_dib_put. */
    if (raw && dst->bpp == 8 && sy < src->height && dy < dst->height) {
      w32_copy(dst->bits + (dst->top_down ? dy : dst->height - 1 - dy) * dst->pitch,
               src->bits + (src->top_down ? sy : src->height - 1 - sy) * src->pitch, width);
      continue;
    }
    uint64_t began = gdi_slow_begin(); /* fx-hltrain round 2 */
    for (unsigned x = 0; x < width; x++)
      w32_dib_put(dst, (int)x, (int)dy, transfer_value(dst, src, raw, (int)x, (int)sy));
    gdi_slow_note(GDI_SLOW_DIBITS, began, 0, &(struct gdi_slow_request){0xcc, 0, src->bpp, (int)width, 1, (int)width, 1});
  }
  return (int)lines;
}
/* fx-hlrun: SetDIBits/GetDIBits also work on a bitmap that is selected into
 * a memory DC. Microsoft's reference asks callers not to do it, but Windows
 * performs the transfer (it is a copy of the bitmap's bits, not a DC
 * operation) and Wine 10.0 dlls/win32u/dib.c NtGdiSetDIBitsInternal and
 * NtGdiGetDIBitsInternal have no such refusal; Half-Life's launcher draws
 * its owner-drawn buttons by reading back the bitmap of its memory DC. */
int W32API SetDIBits(HDC h, HBITMAP bitmap, unsigned start, unsigned lines,
                     const void *bits, const BITMAPINFO *info, unsigned usage) {
  GDI_GUARD_OP(CIUKI_W32_GDI_SET);
  struct object *o = gdi_object(bitmap, GDI_BITMAP);
  struct dib_input input;
  if (!o || !lines || !input_read(h,info,usage,bits,&input,1)) return 0;
  struct w32_dib *dst=&o->u.bitmap.dib, *src=&input.dib;
  gdi_paint_bitmap(&o->u.bitmap,src,0);
  int result;
  if (input.allocation) {
    /* RLE is a whole-image transfer: start/nonzero lines are ignored. */
    lines=src->height<dst->height ? src->height : dst->height;
    unsigned width=src->width<dst->width ? src->width : dst->width;
    int raw=same_indexed(dst,src);
    for (unsigned y=0;y<lines;y++) for (unsigned x=0;x<width;x++) {
      if (w32_dib_raw(&input.coverage,(int)x,(int)y))
        w32_dib_put(dst,(int)x,(int)y,transfer_value(dst,src,raw,(int)x,(int)y));
    }
    result=(int)src->height;
  } else {
    if (start>=dst->height) return 0;
    if (lines>dst->height-start) lines=dst->height-start;
    if (lines>src->height) lines=src->height;
    src->height=lines;
    result=scan_transfer(dst,start,lines,src,0);
  }
  gdi_free(input.allocation,input.allocation_size);
  return result;
}
int W32API GetDIBits(HDC h, HBITMAP bitmap, unsigned start, unsigned lines,
                     void *bits, BITMAPINFO *info, unsigned usage) {
  GDI_GUARD_OP(CIUKI_W32_GDI_GET);
  struct object *o = gdi_object(bitmap, GDI_BITMAP);
  if (!o || !info || usage > 1 || info->bmiHeader.biSize < 40)
    return 0;
  struct w32_dib *src = &o->u.bitmap.dib;
  gdi_paint_bitmap(&o->u.bitmap,0,1);
  if (!info->bmiHeader.biBitCount) {
    info->bmiHeader = (BITMAPINFOHEADER){40,
                                         (LONG)src->width,
                                         (LONG)src->height,
                                         1,
                                         (uint16_t)src->bpp,
                                         BI_RGB,
                                         ((src->width * src->bpp + 31) / 32) *
                                             4 * src->height,
                                         0,
                                         0,
                                         0,
                                         0};
    if (!bits)
      return (int)src->height;
  }
  if (info->bmiHeader.biBitCount <= 8) {
    /* Wine 10.0 win32u/dib.c NtGdiGetDIBitsInternal: a DIB section of the
     * requested depth gives its own colour table; any other source (a DDB,
     * or a different depth) gives the default table of the requested depth
     * (black/white, the 16 VGA colours, the 8-bit halftone table) and
     * biClrUsed = 1 << depth. The query above reports biClrUsed 0, as Wine's
     * fill_query_info and Windows do. */
    unsigned depth = info->bmiHeader.biBitCount;
    unsigned count = 1u << depth;
    DWORD table[256];
    if (o->u.bitmap.dib_section && src->bpp == depth && src->color_count) {
      count = src->color_count < count ? src->color_count : count;
      w32_copy(table, src->colors, count * sizeof(DWORD));
    } else if (depth == 8) {
      gdi_halftone_colors(table);
    } else if (depth == 4) {
      static const DWORD vga[16] = {0x000000, 0x800000, 0x008000, 0x808000,
                                    0x000080, 0x800080, 0x008080, 0x808080,
                                    0xc0c0c0, 0xff0000, 0x00ff00, 0xffff00,
                                    0x0000ff, 0xff00ff, 0x00ffff, 0xffffff};
      w32_copy(table, vga, sizeof(vga));
    } else {
      table[0] = 0;
      table[1] = 0xffffff;
    }
    info->bmiHeader.biClrUsed = count;
    for (unsigned i = 0; i < count; i++) {
      DWORD c = table[i];
      if (usage == DIB_RGB_COLORS)
        ((RGBQUAD *)((uint8_t *)info + info->bmiHeader.biSize))[i] =
            (RGBQUAD){(uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16), 0};
      else
        w32_put16((uint8_t *)info + info->bmiHeader.biSize + i * 2,
                  (uint16_t)i);
    }
  }
  struct w32_dib dst;
  if (!gdi_info(h, info, usage, bits, &dst))
    return 0;
  gdi_paint_bitmap(&o->u.bitmap,&dst,1);
  info->bmiHeader.biSizeImage = dst.size;
  if (!bits)
    return (int)src->height;
  if (start >= src->height)
    return 0;
  if (lines > src->height - start)
    lines = src->height - start;
  if (lines > dst.height)
    lines = dst.height;
  dst.height = lines;
  if (!lines)
    return 0;
  return scan_transfer(&dst, start, lines, src, 1);
}
struct blt_clip {
  struct dc *dc;
  HBRUSH brush;
  int pattern_used;
};
static int blt_visible(void *opaque, int x, int y) {
  struct blt_clip *clip = opaque;
  DWORD c;
  return gdi_visible(clip->dc, x, y) &&
         (!clip->pattern_used ||
          gdi_brush_pixel(clip->dc, clip->brush, x, y, &c));
}
/* fx-hlplay: the SRCCOPY row path; 0 leaves the request to the per-pixel
 * engine. Its own frame keeps the 1 KiB table off blt_covered's. */
struct resident_copy { struct dc *dc; struct w32_dib *dst; const struct w32_dib *src; int dx,dy,sx,sy,failed; };
static void resident_copy_rect(void *opaque, const RECT *r) {
  struct resident_copy *c=opaque;
  if (c->failed) return;
  int stored=0;
  if (gdi_resident_copy_written(c->dst,r,c->src,
      (POINT){c->sx+r->left-c->dx,c->sy+r->top-c->dy},&stored)<=0) c->failed=1;
  if (stored) gdi_native_written(c->dc,*r);
}
struct row_copy { struct gdi_dib_copy *copy; struct dc *dc; };
static void row_copy_rect(void *opaque, const RECT *r) {
  struct row_copy *c=opaque;
  gdi_dib_copy_rect(c->copy,r);
  gdi_written(c->dc,*r);
}
static void copy_area(void *opaque,const RECT *r) {
  uint64_t *area=opaque;*area+=(uint64_t)(r->right-r->left)*(r->bottom-r->top);
}
static __attribute__((noinline)) BOOL blt_copy(struct dc *d, int x, int y,
                                               int w, int h,
                                               const struct w32_dib *src,
                                               int sx, int sy, int sw, int sh) {
  struct w32_dib *target=gdi_target_raw(d);
  if (target && w==sw && h==sh && w>0 && h>0 && sx>=0 && sy>=0 &&
      (uint64_t)(unsigned)sx+(unsigned)w<=src->width && (uint64_t)(unsigned)sy+(unsigned)h<=src->height &&
      target->bpp==src->bpp && target->masks[0]==src->masks[0] &&
      target->masks[1]==src->masks[1] && target->masks[2]==src->masks[2]) {
    /* Probe without touching pixels: a nonresident destination returns 0. */
    struct resident_copy c={d,target,src,x,y,sx,sy,0};
    RECT r={x,y,x+w,y+h};
    int gpu=gdi_resident_copy_written(target,&(RECT){0,0,0,0},src,(POINT){0,0},0);
    if (gpu) {
      gdi_clip_rects(d,r,resident_copy_rect,&c);
      if (!c.failed) gdi_damage_bounds(d,r);
      return c.failed ? -1 : 1;
    }
  }
  if (!gdi_resident_read(src)) return 0;
  struct gdi_dib_copy copy;
  if (!gdi_dib_copy_prepare(&copy, target, x, y, w, h, src, sx, sy, sw,
                            sh, (unsigned)d->s.stretch))
    return 0;
  DWORD mask=target->masks[0]|target->masks[1]|target->masks[2];
  BOOL opaque=target->bpp==16 ? mask==0xffffu : target->bpp==24 && mask==0xffffffu;
  BOOL full=opaque && x==0 && y==0 && w==(int)target->width && h==(int)target->height &&
      sx>=0 && sy>=0 && sw>0 && sh>0 && (uint64_t)(unsigned)sx+(unsigned)sw<=src->width &&
      (uint64_t)(unsigned)sy+(unsigned)sh<=src->height &&
      !((uintptr_t)src->bits<(uintptr_t)target->bits+target->size &&
        (uintptr_t)target->bits<(uintptr_t)src->bits+src->size);
  if (full) {
    uint64_t area=0;gdi_clip_rects(d,(RECT){x,y,x+w,y+h},copy_area,&area);
    full=area==(uint64_t)target->width*target->height;
  }
  if (!(full ? gdi_resident_overwrite(target) : gdi_resident_read(target))) return 0;
  struct row_copy rows={&copy,d};
  gdi_clip_rects(d, (RECT){x, y, x + w, y + h}, row_copy_rect, &rows);
  gdi_damage_bounds(d,(RECT){x,y,x+w,y+h});
  return 1;
}
/* area3d round 2: the clip rectangles of a blit, as gdi_clip_rects visits
 * them (banded, top to bottom), inside the destination rectangle. */
struct wine_clips {
  RECT box;
  struct wine_rect *r, local[32];
  unsigned n, cap;
  int failed;
};
static void wine_clip(void *opaque, const RECT *r) {
  struct wine_clips *c = opaque;
  RECT hit = {r->left > c->box.left ? r->left : c->box.left, r->top > c->box.top ? r->top : c->box.top,
              r->right < c->box.right ? r->right : c->box.right,
              r->bottom < c->box.bottom ? r->bottom : c->box.bottom};
  if (c->failed || hit.left >= hit.right || hit.top >= hit.bottom)
    return;
  if (c->n == c->cap) {
    unsigned cap = c->cap * 2;
    struct wine_rect *grown = gdi_alloc(cap * sizeof(*grown));
    if (!grown) {
      c->failed = 1;
      return;
    }
    w32_copy(grown, c->r, c->n * sizeof(*grown));
    if (c->r != c->local)
      gdi_free(c->r, c->cap * sizeof(*grown));
    c->r = grown;
    c->cap = cap;
  }
  c->r[c->n++] = (struct wine_rect){hit.left, hit.top, hit.right, hit.bottom};
}
/* area3d round 2: an unstretched raster operation on a 1- to 32-bit DIB
 * through the Wine 10.0 DIB engine (third_party/wine/dibdrv, glue in
 * wine_dibdrv.c): the source converted to the destination format once
 * (convert_to), then the ROP3 as Wine's sequence of ROP2 row operations
 * (execute_rop: copy_rect, pattern_rects) inside the clip rectangles. The
 * per-pixel engine keeps stretched and mirrored blits, sources partly
 * outside their bitmap, colour keys, RLE coverage and brushes that leave
 * pixels untouched (BS_NULL, a hatch on a TRANSPARENT background). */
static void wine_written(void *dc,const struct wine_rect *r) {
  gdi_written(dc,(RECT){r->left,r->top,r->right,r->bottom});
}
static BOOL wine_blt(struct dc *d, int x, int y, int w, int h, const struct w32_dib *src,
                     int sx, int sy, unsigned r) {
  struct w32_dib *target = gdi_target(d);
  if (!gdi_wine_engine || !target || !w32_dib_validate(target) || w <= 0 || h <= 0)
    return 0;
  struct wine_dib dst = wine_of(target), source, pattern_dib;
  if (!wine_dib_supported(&dst))
    return 0;
  int used = ((r ^ (r >> 2)) & 0x33) != 0, uses_pattern = ((r ^ (r >> 4)) & 15) != 0;
  if (used) {
    if (!src || !w32_dib_validate(src) || sx < 0 || sy < 0 ||
        (int64_t)sx + w > (int64_t)src->width || (int64_t)sy + h > (int64_t)src->height)
      return 0;
    source = wine_of(src);
    if (!wine_dib_supported(&source))
      return 0;
  }
  DWORD pixels[64];
  struct w32_dib pattern;
  if (uses_pattern) {
    struct object *brush = gdi_object(d->s.brush, GDI_BRUSH);
    if (!brush || brush->u.brush.log.lbStyle == BS_NULL ||
        (brush->u.brush.log.lbStyle == BS_HATCHED && d->s.bk_mode == TRANSPARENT))
      return 0;
    gdi_brush_pattern(d, &pattern, pixels);
    pattern_dib = wine_of(&pattern);
  }
  struct wine_clips clips = {.box = {x, y, x + w, y + h}, .cap = 32};
  clips.r = clips.local;
  gdi_clip_rects(d, clips.box, wine_clip, &clips);
  int good = !clips.failed &&
             wine_dib_rop_written(&dst, &(struct wine_rect){x, y, x + w, y + h}, clips.r, clips.n,
                          used ? &source : 0, sx, sy, uses_pattern ? &pattern_dib : 0,
                          d->s.brush_org.x + d->origin.x, d->s.brush_org.y + d->origin.y, r, wine_written,d) == 1;
  if (clips.r != clips.local)
    gdi_free(clips.r, clips.cap * sizeof(*clips.r));
  if (good)
    gdi_damage(d, clips.box);
  return good;
}
/* area3d round 2: AlphaBlend without stretching through Wine 10.0
 * blend_rects (upper.c GdiAlphaBlend keeps stretched requests). */
int gdi_wine_alpha(struct dc *d, RECT r, const struct w32_dib *src, int sx, int sy, DWORD blend) {
  struct w32_dib *target = gdi_target(d);
  if (!gdi_wine_engine || !target || !w32_dib_validate(target) || !w32_dib_validate(src))
    return 0;
  struct wine_dib dst = wine_of(target), source = wine_of(src);
  if (!wine_dib_supported(&dst) || !wine_dib_supported(&source))
    return 0;
  struct wine_clips clips = {.box = r, .cap = 32};
  clips.r = clips.local;
  gdi_clip_rects(d, r, wine_clip, &clips);
  int good = !clips.failed &&
             wine_dib_blend_written(&dst, &(struct wine_rect){r.left, r.top, r.right, r.bottom}, clips.r, clips.n,
                            &source, sx, sy, blend,wine_written,d);
  if (clips.r != clips.local)
    gdi_free(clips.r, clips.cap * sizeof(*clips.r));
  return good;
}
/* fx-hlshell: a stretched blit with a raster operation that reads the
 * source (Half-Life's launcher draws its 196x26 title with SRCPAINT into a
 * 460x193 box: T23 boot 141 "[gdi32] slow ... stretch-rop rop=ee ... from=
 * 196x26@16 to=460x193@16 kcyc=39394", about 900 cycles a pixel in the
 * per-pixel engine, 35 ms a request on each menu section change). Wine 10.0
 * does what Windows' DIB engine does: it stretches the source into a
 * temporary bitmap of the source's format first, then runs the ROP
 * unstretched (dlls/win32u/dibdrv/bitblt.c dibdrv_StretchBlt -> stretch_bits:
 * "if (rop != SRCCOPY) ... a temporary bitmap", stretch_bitmapinfo, then
 * blit with the ROP). Here the stretch is the row copy engine
 * (gdi_dib_copy_prepare/gdi_dib_copy_rect, the same sample() mapping as the
 * per-pixel engine) into a 16/24/32-bit temporary of the source's own layout
 * (kind 2: every value copied unchanged), then wine_blt. Anything else
 * (indexed sources, 1- and 4-bit destinations, averaging stretch modes when
 * shrinking, mirrored or clipped sources, colour keys, RLE coverage) keeps
 * the per-pixel engine.
 * Its own frame: the temporary's descriptor and the copy table are 2 KiB. */
static __attribute__((noinline)) int blt_stretch_rop(struct dc *d, int x, int y, int w, int h,
                                                     const struct w32_dib *src, int sx, int sy, int sw,
                                                     int sh, unsigned r) {
  const struct w32_dib *to = gdi_target_raw(d);
  if (!gdi_wine_engine || !src || !to || to->bpp < 8 || w <= 0 || h <= 0 || sw <= 0 || sh <= 0 ||
      (sw == w && sh == h) || !w32_dib_validate(src) || src->bpp < 16 || sx < 0 || sy < 0 ||
      (int64_t)sx + sw > (int64_t)src->width || (int64_t)sy + sh > (int64_t)src->height)
    return 0;
  uint64_t pitch = ((uint64_t)(unsigned)w * src->bpp + 31) / 32 * 4, bytes = pitch * (uint64_t)(unsigned)h;
  if (bytes > (16u << 20))
    return 0;
  struct w32_dib temp = *src;
  temp.width = (DWORD)w;
  temp.height = (DWORD)h;
  temp.pitch = (DWORD)pitch;
  temp.size = (DWORD)bytes;
  temp.top_down = 1;
  temp.bits = gdi_alloc((DWORD)bytes);
  if (!temp.bits)
    return 0;
  struct gdi_dib_copy copy;
  int good = gdi_dib_copy_prepare(&copy, &temp, 0, 0, w, h, src, sx, sy, sw, sh, (unsigned)d->s.stretch) &&
             copy.kind == 2;
  if (good) {
    gdi_dib_copy_rect(&copy, &(RECT){0, 0, w, h});
    good = wine_blt(d, x, y, w, h, &temp, 0, 0, r);
  }
  gdi_free(temp.bits, (DWORD)bytes);
  return good;
}
static BOOL blt_covered(struct dc *d, int x, int y, int w, int height,
             const struct w32_dib *src, int sx, int sy, int sw, int sh,
             DWORD rop, int64_t key, const struct w32_dib *coverage) {
  POINT p[2] = {{x, y}, {0, 0}};
  if ((int64_t)x + w < -GDI_LIMIT || (int64_t)x + w > GDI_LIMIT ||
      (int64_t)y + height < -GDI_LIMIT || (int64_t)y + height > GDI_LIMIT)
    return 0;
  p[1] = (POINT){x + w, y + height};
  if (!gdi_transform(d, p, 2, 0))
    return 0;
  if (d->s.layout & 1) {
    p[0].x++; p[1].x++;
    if (d->s.layout & 8) { LONG temp=p[0].x; p[0].x=p[1].x; p[1].x=temp; }
  }
  unsigned r = (rop >> 16) & 255;
  /* fx-uiperf: a raster operation without a source (PatBlt: PATCOPY,
   * PATINVERT, DSTINVERT, BLACKNESS, WHITENESS) covers the same pixels
   * whatever the sign of its extents (gdi_dib_blt_covered takes dx+dw..dx
   * for a negative width), and its pattern is anchored to the DC's brush
   * origin, not to the request: the reflected request is the same
   * rectangle. Before, a negative extent (a mapping mode with a flipped
   * axis, a right-to-left layout, or the caller's own -w) missed the fill
   * fast path and every row path and went to the per-pixel engine: the Wise
   * installer of trial upd13t boot 159 drew its progress bar as 1x20
   * PATCOPY requests at about 1,280 cycles a pixel ("[gdi32] slow ...
   * mirror"), against one solid fill. */
  if (!((r ^ (r >> 2)) & 0x33) && !coverage && key < 0) {
    if (p[1].x < p[0].x) { LONG t = p[0].x; p[0].x = p[1].x; p[1].x = t; }
    if (p[1].y < p[0].y) { LONG t = p[0].y; p[0].y = p[1].y; p[1].y = t; }
  }
  int dw = p[1].x - p[0].x, dh = p[1].y - p[0].y;
  if (gdi_paint.sequence)
    gdi_paint_raster(d,(RECT){p[0].x,p[0].y,p[1].x,p[1].y},0,src,sw,sh,rop,
                     ((r^(r>>4))&15) ? d->s.brush : 0);
  /* USER's background erases use solid PATCOPY via PatBlt. Share the
   * clipped fill path, retaining the generic engine's extent validation,
   * formats, reflected transfers and all other raster operations. */
  struct object *brush = r == 0xf0 ? gdi_object(d->s.brush, GDI_BRUSH) : 0;
  if (brush && brush->u.brush.log.lbStyle == BS_SOLID && !coverage && key < 0 &&
      dw > 0 && dw <= GDI_LIMIT && dh > 0 && dh <= GDI_LIMIT &&
      p[0].x >= -GDI_LIMIT && p[0].x <= GDI_LIMIT &&
      p[0].y >= -GDI_LIMIT && p[0].y <= GDI_LIMIT &&
      w32_dib_validate(gdi_target_raw(d)))
    return gdi_fill(d, (RECT){p[0].x, p[0].y, p[1].x, p[1].y}, d->s.brush, 0);
  /* fx-hlplay: a plain source copy goes row by row through the DC's clip
   * rectangles (Wine 10.0 dibdrv copy_rect); the per-pixel engine below
   * keeps every other case. The visitor sees exactly the pixels for which
   * blt_visible (gdi_visible, no pattern for SRCCOPY) holds. */
  if (r == 0xcc && src && !coverage && key < 0 && dw > 0 && dh > 0 &&
      p[0].x >= -GDI_LIMIT && p[0].x <= GDI_LIMIT && p[0].y >= -GDI_LIMIT &&
      p[0].y <= GDI_LIMIT) {
    int copied=blt_copy(d,p[0].x,p[0].y,dw,dh,src,sx,sy,sw,sh);
    if (copied) return copied>0;
  }
  if (!gdi_resident_read(src)) return 0;
  if (!coverage && key < 0 && dw > 0 && dh > 0 && (!((r ^ (r >> 2)) & 0x33) || (sw == dw && sh == dh)) &&
      p[0].x >= -GDI_LIMIT && p[0].x <= GDI_LIMIT && p[0].y >= -GDI_LIMIT && p[0].y <= GDI_LIMIT &&
      wine_blt(d, p[0].x, p[0].y, dw, dh, src, sx, sy, r))
    return 1;
  if (src && !coverage && key < 0 && r != 0xcc && ((r ^ (r >> 2)) & 0x33) && (sw != dw || sh != dh) &&
      p[0].x >= -GDI_LIMIT && p[0].x <= GDI_LIMIT && p[0].y >= -GDI_LIMIT && p[0].y <= GDI_LIMIT &&
      blt_stretch_rop(d, p[0].x, p[0].y, dw, dh, src, sx, sy, sw, sh, r))
    return 1;
  DWORD pixels[64];
  struct w32_dib pattern;
  int uses_pattern = ((r ^ (r >> 4)) & 15) != 0;
  if (uses_pattern)
    gdi_brush_pattern(d, &pattern, pixels);
  struct blt_clip clip = {d, d->s.brush, uses_pattern};
  /* fx-hltrain round 2: why this request is the per-pixel engine's. */
  const struct w32_dib *to = gdi_target_raw(d);
  int sized = src && (sw != dw || sh != dh), uses_source = ((r ^ (r >> 2)) & 0x33) != 0;
  enum gdi_slow why =
      key >= 0 ? GDI_SLOW_KEY : coverage ? GDI_SLOW_COVERAGE
      : dw < 0 || dh < 0 || (uses_source && (sw < 0 || sh < 0)) ? GDI_SLOW_MIRROR
      : to && to->bpp < 8 ? GDI_SLOW_DEPTH
      : r != 0xcc ? (uses_source && sized ? GDI_SLOW_STRETCH_ROP : GDI_SLOW_ROP)
      : sized && d->s.stretch == HALFTONE ? GDI_SLOW_HALFTONE
      : sized && d->s.stretch != COLORONCOLOR && (sw > dw || sh > dh) ? GDI_SLOW_SHRINK
      : src && (sx < 0 || sy < 0 || (int64_t)sx + sw > (int64_t)src->width || (int64_t)sy + sh > (int64_t)src->height)
            ? GDI_SLOW_OUTSIDE
      : src && to && (uintptr_t)src->bits < (uintptr_t)to->bits + to->size &&
            (uintptr_t)to->bits < (uintptr_t)src->bits + src->size ? GDI_SLOW_OVERLAP
      : GDI_SLOW_COPY;
  uint64_t began = gdi_slow_begin();
  BOOL good = gdi_dib_blt_written(
      d, gdi_target(d), p[0].x, p[0].y, dw, dh, src, sx, sy, sw, sh, r,
      (unsigned)d->s.stretch, uses_pattern ? &pattern : 0,
      (POINT){d->s.brush_org.x + d->origin.x, d->s.brush_org.y + d->origin.y},
      0, key, blt_visible, &clip, coverage);
  gdi_slow_note(why, began, d, &(struct gdi_slow_request){r, (unsigned)d->s.stretch, src ? src->bpp : 0, dw, dh,
                                                           src ? sw : 0, src ? sh : 0});
  if (good)
    gdi_damage(d, (RECT){p[0].x < p[1].x ? p[0].x : p[1].x,
                         p[0].y < p[1].y ? p[0].y : p[1].y,
                         p[0].x > p[1].x ? p[0].x : p[1].x,
                         p[0].y > p[1].y ? p[0].y : p[1].y});
  return good;
}
BOOL gdi_blt(struct dc *d, int x, int y, int w, int height,
             const struct w32_dib *src, int sx, int sy, int sw, int sh,
             DWORD rop, int64_t key) {
  return blt_covered(d,x,y,w,height,src,sx,sy,sw,sh,rop,key,0);
}
int W32API StretchDIBits(HDC h, int x, int y, int w, int height, int sx, int sy,
                         int sw, int sh, const void *bits,
                         const BITMAPINFO *info, unsigned usage, DWORD rop) {
  GDI_GUARD_OP(CIUKI_W32_GDI_DIB);
  struct dc *d = gdi_dc(h);
  struct dib_input input;
  if (!d || sy < -GDI_LIMIT || sy > GDI_LIMIT || sh < -GDI_LIMIT || sh > GDI_LIMIT ||
      !input_read(h,info,usage,bits,&input,1)) return 0;
  struct w32_dib *src=&input.dib;
  if (!src->top_down) sy=(int)src->height-sy-sh;
  int good=d->record ? gdi_record_bitmap(d,x,y,w,height,src,sx,sy,sw,sh,rop)
      : blt_covered(d,x,y,w,height,src,sx,sy,sw,sh,rop,-1,
                    input.allocation ? &input.coverage : 0);
  int result=good ? (sh<0 ? -sh : sh) : 0;
  gdi_free(input.allocation,input.allocation_size);
  return result;
}
int W32API SetDIBitsToDevice(HDC h, int x, int y, DWORD w, DWORD height, int sx,
                             int sy, unsigned start, unsigned lines,
                             const void *bits, const BITMAPINFO *info,
                             unsigned usage) {
  GDI_GUARD_OP(CIUKI_W32_GDI_DIB);
  struct dc *d = gdi_dc(h);
  struct dib_input input;
  if (!d || !lines || w > GDI_LIMIT || height > GDI_LIMIT || !bits || x < -GDI_LIMIT ||
      x > GDI_LIMIT || y < -GDI_LIMIT || y > GDI_LIMIT || sy < -GDI_LIMIT ||
      sy > GDI_LIMIT || !input_read(h,info,usage,bits,&input,1)) return 0;
  struct w32_dib src=input.dib;
  if (input.allocation) { start=0; lines=src.height; }
  if (start>=src.height) { gdi_free(input.allocation,input.allocation_size); return 0; }
  if (lines>src.height-start) lines=src.height-start;
  /* Uncompressed input is a scan band; RLE describes the complete image. */
  DWORD full_height=src.height;
  src.height=lines; src.size=src.pitch*lines;
  int top=src.top_down ? (int)start : (int)(full_height-start-lines);
  int requested_top=src.top_down ? sy : (int)full_height-sy-(int)height;
  int first=requested_top>top ? requested_top : top, last=requested_top+(int)height;
  if (last>top+(int)lines) last=top+(int)lines;
  int result=last>first && blt_covered(d,x,y+first-requested_top,(int)w,last-first,&src,
      sx,first-top,(int)w,last-first,SRCCOPY,-1,
      input.allocation ? &input.coverage : 0) ? last-first : 0;
  if (result && input.allocation) result=(int)full_height;
  gdi_free(input.allocation,input.allocation_size);
  return result;
}
BOOL W32API StretchBlt(HDC dst, int x, int y, int w, int height, HDC source,
                       int sx, int sy, int sw, int sh, DWORD rop) {
  GDI_GUARD_OP(CIUKI_W32_GDI_STRETCH);
  struct dc *d = gdi_dc(dst), *s = gdi_dc(source);
  unsigned r = (rop >> 16) & 255;
  if (!d)
    return 0;
  if (d->record) { /* f5-20B metafile DC */
    if (!((r ^ (r >> 2)) & 0x33)) {
      int16_t v[6] = {(int16_t)(rop & 0xffff), (int16_t)(rop >> 16),
                      (int16_t)height,         (int16_t)w,
                      (int16_t)y,              (int16_t)x};
      return gdi_record(d, 0x061du, v, 6);
    }
    return s && gdi_target(s) &&
           gdi_record_bitmap(d, x, y, w, height, gdi_target(s), sx, sy, sw, sh,
                             rop);
  }
  if (!((r ^ (r >> 2)) & 0x33))
    return gdi_blt(d, x, y, w, height, 0, 0, 0, 0, 0, rop, -1);
  if (!s || (int64_t)sx + sw < -GDI_LIMIT || (int64_t)sx + sw > GDI_LIMIT ||
      (int64_t)sy + sh < -GDI_LIMIT || (int64_t)sy + sh > GDI_LIMIT)
    return 0;
  POINT p[2] = {{sx, sy}, {sx + sw, sy + sh}};
  if (!gdi_transform(s, p, 2, 0))
    return 0;
  if (s->s.layout & 1) {
    p[0].x++; p[1].x++;
    if (s->s.layout & 8) { LONG temp=p[0].x; p[0].x=p[1].x; p[1].x=temp; }
  }
  gdi_paint_source(s);
  struct w32_dib src = *gdi_target_raw(s);
  struct object *b = gdi_object(s->s.bitmap, GDI_BITMAP);
  if (s->memory && b && b->u.bitmap.mono) {
    src.colors[0] = gdi_resolve_color(d, d->s.text);
    src.colors[1] = gdi_resolve_color(d, d->s.bk);
  }
  struct object *destination =
      d->memory ? gdi_object(d->s.bitmap, GDI_BITMAP) : 0;
  void *mono_bits = 0;
  if (destination && destination->u.bitmap.mono && src.bpp > 1) {
    /* Conversion reads the original surface before blt_covered can
     * synchronize it. A stale primary must never become an old mask. */
    if (!gdi_resident_read(&src)) return 0;
    struct w32_dib mono = {.width = src.width,
                           .height = src.height,
                           .bpp = 1,
                           .top_down = 1,
                           .pitch = (src.width + 31) / 32 * 4, /* area3d: Wine's DWORD rows */
                           .colors = {0, 0xffffff},
                           .color_count = 2};
    mono.size = mono.pitch * mono.height;
    mono_bits = gdi_alloc(mono.size);
    if (!mono_bits)
      return 0;
    mono.bits = mono_bits;
    /* fx-hlmenu: a source pixel is the background when it equals the
     * source's own encoding of the background colour, as on Windows (the
     * colour is first mapped to the source device's physical colour) and
     * Wine 10.0 dlls/win32u/dibdrv/bitblt.c (get_pixel_color(...,
     * mono_fixup) then primitives.c convert_to_mono compares pixel values).
     * Comparing the expanded RGB with the exact COLORREF never matched a
     * colour that 5/6-bit channels or a palette cannot hold: a 16-bit
     * compatible bitmap (a window DC on a 16-bit full-screen mode) or an
     * 8-bit one got an all-foreground mask and lost its transparency. */
    DWORD rgb = gdi_resolve_color(s, s->s.bk);
    /* Every target layout has a palette or three channel masks
     * (surface_layout, CreateBitmap, DIB sections); without them the
     * expanded colour is compared as before. */
    BOOL encoded = src.bpp <= 8 || (src.masks[0] && src.masks[1] && src.masks[2]);
    DWORD background = encoded ? w32_dib_encode(&src, rgb) : rgb;
    DWORD mask = src.bpp <= 8 ? (1u << src.bpp) - 1u
                              : src.masks[0] | src.masks[1] | src.masks[2];
    /* area3d round 2: Wine 10.0 convert_to_1 with the one-entry table of
     * the background colour (nulldrv_StretchBlt), the source pixel compared
     * with the background in the source's own encoding. */
    struct wine_dib wine_mono = wine_of(&mono), wine_src = wine_of(&src);
    if (!encoded || !gdi_wine_engine || !wine_dib_mono(&wine_mono, &wine_src, rgb))
      for (unsigned yy = 0; yy < src.height; yy++)
        for (unsigned xx = 0; xx < src.width; xx++)
          w32_dib_put(&mono, (int)xx, (int)yy,
                      encoded ? (w32_dib_raw(&src, (int)xx, (int)yy) & mask) == (background & mask)
                              : w32_dib_rgb(&src, (int)xx, (int)yy) == background);
    src = mono;
  }
  BOOL result = gdi_blt(d, x, y, w, height, &src, p[0].x, p[0].y,
                        p[1].x - p[0].x, p[1].y - p[0].y, rop, -1);
  if (mono_bits)
    gdi_free(mono_bits, src.size);
  return result;
}
BOOL W32API BitBlt(HDC d, int x, int y, int w, int height, HDC s, int sx,
                   int sy, DWORD rop) {
  GDI_GUARD_OP(CIUKI_W32_GDI_BLT);
  return StretchBlt(d, x, y, w, height, s, sx, sy, w, height, rop);
}
BOOL W32API PatBlt(HDC h, int x, int y, int w, int height, DWORD rop) {
  GDI_GUARD_OP(CIUKI_W32_GDI_FILL);
  struct dc *d = gdi_dc(h);
  unsigned r = (rop >> 16) & 255;
  if (!d || ((r ^ (r >> 2)) & 0x33))
    return 0;
  if (d->record) { /* f5-20B metafile DC */
    int16_t v[6] = {(int16_t)(rop & 0xffff), (int16_t)(rop >> 16),
                    (int16_t)height,         (int16_t)w,
                    (int16_t)y,              (int16_t)x};
    return gdi_record(d, 0x061du, v, 6);
  }
  return gdi_blt(d, x, y, w, height, 0, 0, 0, 0, 0, rop, -1);
}
BOOL W32API TransparentBlt(HDC h, int x, int y, int w, int height, HDC source,
                           int sx, int sy, int sw, int sh, COLORREF color) {
  GDI_GUARD_OP(CIUKI_W32_GDI_KEY);
  struct dc *d = gdi_dc(h), *s = gdi_dc(source);
  if (!d || !s || w < 0 || height < 0 || sw < 0 || sh < 0 ||
      (int64_t)sx + sw < -GDI_LIMIT || (int64_t)sx + sw > GDI_LIMIT ||
      (int64_t)sy + sh < -GDI_LIMIT || (int64_t)sy + sh > GDI_LIMIT)
    return 0;
  POINT p[2] = {{sx, sy}, {sx + sw, sy + sh}};
  if (!gdi_transform(s, p, 2, 0))
    return 0;
  gdi_paint_source(s);
  return gdi_blt(d, x, y, w, height, gdi_target(s), p[0].x, p[0].y,
                 p[1].x - p[0].x, p[1].y - p[0].y, SRCCOPY,
                 gdi_color(GetNearestColor(source, color)));
}
struct mask_clip {
  struct dc *dc;
  const struct w32_dib *mask;
  int x, y, mx, my, value;
};
static int mask_visible(void *opaque, int x, int y) {
  struct mask_clip *m = opaque;
  int xx = x - m->x + m->mx, yy = y - m->y + m->my;
  return gdi_visible(m->dc, x, y) && xx >= 0 && yy >= 0 &&
         (DWORD)xx < m->mask->width && (DWORD)yy < m->mask->height &&
         (int)w32_dib_raw(m->mask, xx, yy) == m->value;
}
BOOL W32API MaskBlt(HDC dst, int x, int y, int w, int height, HDC source,
                    int sx, int sy, HBITMAP mask, int mx, int my, DWORD rop) {
  GDI_GUARD_OP(CIUKI_W32_GDI_MASK);
  struct dc *d = gdi_dc(dst), *s = gdi_dc(source);
  struct object *m = gdi_object(mask, GDI_BITMAP);
  if (!d || !s || !m || m->u.bitmap.dib.bpp != 1 || w < 0 || height < 0 ||
      w > GDI_LIMIT || height > GDI_LIMIT || x < -GDI_LIMIT || x > GDI_LIMIT ||
      y < -GDI_LIMIT || y > GDI_LIMIT || sx < -GDI_LIMIT || sx > GDI_LIMIT ||
      sy < -GDI_LIMIT || sy > GDI_LIMIT || mx < -GDI_LIMIT || mx > GDI_LIMIT ||
      my < -GDI_LIMIT || my > GDI_LIMIT || d->s.map != MM_TEXT ||
      s->s.map != MM_TEXT)
    return 0;
  if (gdi_paint.sequence)
    gdi_paint_raster(d,gdi_rect(d,(RECT){x,y,x+w,y+height}),s,0,w,height,rop,d->s.brush);
  struct w32_dib *source_dib=gdi_target(s);
  if (!source_dib) return 0;
  struct w32_dib src = *source_dib;
  void *copy = gdi_alloc(src.size);
  if (!copy)
    return 0;
  w32_copy(copy, src.bits, src.size);
  src.bits = copy;
  DWORD pixels[64];
  struct w32_dib pattern;
  gdi_brush_pattern(d, &pattern, pixels);
  struct mask_clip clip = {
      d,
      &m->u.bitmap.dib,
      x + d->s.viewport_org.x - d->s.window_org.x + d->origin.x,
      y + d->s.viewport_org.y - d->s.window_org.y + d->origin.y,
      mx,
      my,
      0};
  int good = 1;
  uint64_t began = gdi_slow_begin(); /* fx-hltrain round 2 */
  for (int value = 0; value < 2; value++) {
    clip.value = value;
    unsigned r = value ? (rop >> 16) & 255 : rop >> 24;
    if (!gdi_dib_blt_written(d,gdi_target(d), clip.x, clip.y, w, height, &src,
                     sx + s->s.viewport_org.x - s->s.window_org.x + s->origin.x,
                     sy + s->s.viewport_org.y - s->s.window_org.y + s->origin.y,
                     w, height, r, COLORONCOLOR, &pattern,
                     (POINT){d->s.brush_org.x + d->origin.x,
                             d->s.brush_org.y + d->origin.y},
                     0, -1, mask_visible, &clip,0))
      good = 0;
  }
  gdi_slow_note(GDI_SLOW_MASKBLT, began, d, &(struct gdi_slow_request){rop >> 16 & 0xffff, COLORONCOLOR, src.bpp, w, height, w, height});
  gdi_free(copy, src.size);
  /* The first pass may have stored pixels before the second pass fails.
   * Store spans have already reported exact progress; retain damage on
   * both outcomes so those completed pixels are not lost. */
  gdi_damage(d, (RECT){clip.x, clip.y, clip.x + w, clip.y + height});
  return good;
}
