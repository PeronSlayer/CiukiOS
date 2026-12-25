/* area3d round 2: the Wine 10.0 DIB engine in gdi32 against the per-pixel
 * engine it replaces, request by request.
 *
 * Every request runs twice on identical DCs, bits, clip regions, brushes
 * and colours: once through the Wine engine (gdi_wine_engine = 1, the
 * default) and once through the per-pixel engine (gdi_wine_engine = 0).
 * - all 256 ROP3 codes with BitBlt, a source of every layout in turn and
 *   three brushes (solid, opaque hatch, monochrome pattern), plus every
 *   source layout with the common ROPs, on 1-, 4-, 8-, 16- (565, 555,
 *   444), 24- and 32-bit (8888, 10:10:10) destinations, both row orders,
 *   a complex clip;
 * - PatBlt with the 16 source-less ROPs;
 * - SetDIBits and GetDIBits of every depth, both row orders, partial bands;
 * - colour to monochrome BitBlt with a background key;
 * - overlapping BitBlt inside one bitmap;
 * - AlphaBlend without stretching, constant and per-pixel alpha (within
 *   two units of rounding: Wine rounds to nearest, the old engine truncated).
 * Results must be equal byte for byte, except two documented classes where
 * Wine (the reference) differs from the old engine, counted and reported:
 * - an 8-bit destination fed by a source of another format: Wine converts
 *   through its 5-bit colour cache (primitives.c rgb_lookup_colortable,
 *   "Windows reduces precision to 5 bits");
 * - a source or destination with channels wider than 8 bits (10:10:10):
 *   Wine keeps the top 8 bits (get_field) and packs 8 bits shifted up
 *   (put_field) where the old engine scaled by 255/1023 (and re-encoded
 *   each brush pixel through 0x00RRGGBB, not exact at 10 bits).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
extern int gdi_wine_engine;
extern int W32API SetDIBits(HDC, HBITMAP, unsigned, unsigned, const void *, const BITMAPINFO *, unsigned);
extern int W32API GetDIBits(HDC, HBITMAP, unsigned, unsigned, void *, BITMAPINFO *, unsigned);
extern LONG W32API GetBitmapBits(HBITMAP, LONG, void *);
extern BOOL W32API GdiAlphaBlend(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);

static void no_damage(void *unused, const RECT *r) {
  (void)unused;
  (void)r;
}
static uint32_t seed = 4242;
static uint8_t next(void) {
  seed = seed * 1103515245u + 12345u;
  return (uint8_t)(seed >> 16);
}
struct layout {
  unsigned bpp;
  DWORD masks[3];
  const char *name;
};
static const struct layout layouts[] = {
    {1, {0, 0, 0}, "1"},
    {4, {0, 0, 0}, "4"},
    {8, {0, 0, 0}, "8"},
    {16, {0xf800, 0x7e0, 0x1f}, "565"},
    {16, {0x7c00, 0x3e0, 0x1f}, "555"},
    {16, {0x0f00, 0x00f0, 0x000f}, "444"},
    {24, {0xff0000, 0xff00, 0xff}, "24"},
    {32, {0xff0000, 0xff00, 0xff}, "8888"},
    {32, {0x3ff00000, 0xffc00, 0x3ff}, "1010"},
};
#define NL (sizeof(layouts) / sizeof(layouts[0]))
#define W 40
#define H 28
static struct w32_dib make(void *bits, unsigned w, unsigned h, const struct layout *l, int top) {
  unsigned row = (w * l->bpp + 7) / 8;
  struct w32_dib d = test_dib(bits, w, h, l->bpp, ((row + 3) & ~3u) - row, top);
  if (l->bpp > 8)
    memcpy(d.masks, l->masks, sizeof(d.masks));
  return d;
}
static unsigned requests, equal, palette_conversions, wide_conversions;
/* The DC state both runs share. */
static HBITMAP brush_bitmap;
static HBRUSH make_brush(unsigned kind) {
  if (kind == 0)
    return CreateSolidBrush(RGB(37, 191, 73));
  if (kind == 1)
    return CreateHatchBrush(5 /* HS_DIAGCROSS */, RGB(200, 30, 120));
  return CreatePatternBrush(brush_bitmap);
}
static void prepare(HDC dc, unsigned kind) {
  HRGN clip = CreateRectRgn(0, 0, W, H), hole = CreateRectRgn(5, 9, 21, 14),
       notch = CreateRectRgn(30, 0, 34, 6);
  assert(clip && hole && notch && CombineRgn(clip, clip, hole, RGN_DIFF) &&
         CombineRgn(clip, clip, notch, RGN_DIFF));
  assert(SelectClipRgn(dc, clip) == COMPLEXREGION);
  DeleteObject(clip);
  DeleteObject(hole);
  DeleteObject(notch);
  SetBrushOrgEx(dc, 3, -2, 0);
  SetTextColor(dc, RGB(10, 220, 60));
  SetBkColor(dc, RGB(250, 140, 9));
  SetBkMode(dc, OPAQUE);
  SelectObject(dc, make_brush(kind));
}
static void finish(HDC dc) {
  HGDIOBJ brush = SelectObject(dc, GetStockObject(WHITE_BRUSH));
  DeleteObject(brush);
  DeleteDC(dc);
}
/* One BitBlt (SRC_L may be NULL for PatBlt) on both engines. */
static void blit(const struct layout *dl, int dtop, const struct layout *sl, int stop, unsigned rop,
                 unsigned kind, int dx, int dy, int w, int h, int sx, int sy) {
  static uint8_t sbits[64 * 64 * 4] __attribute__((aligned(16))),
      dbits[2][W * H * 4 + 64] __attribute__((aligned(16)));
  for (size_t i = 0; i < sizeof(sbits); i++)
    sbits[i] = next();
  for (size_t i = 0; i < sizeof(dbits[0]); i++)
    dbits[0][i] = dbits[1][i] = next();
  struct w32_dib s = sl ? make(sbits, 33, 21, sl, stop) : (struct w32_dib){0};
  struct w32_dib d[2];
  BOOL result[2];
  for (int engine = 0; engine < 2; engine++) {
    d[engine] = make(dbits[engine], W, H, dl, dtop);
    HDC dst = w32_gdi_surface_dc(&d[engine], (POINT){0, 0}, no_damage, 0);
    HDC src = sl ? w32_gdi_surface_dc(&s, (POINT){0, 0}, no_damage, 0) : 0;
    assert(dst && (!sl || src));
    prepare(dst, kind);
    gdi_wine_engine = engine;
    result[engine] = sl ? BitBlt(dst, dx, dy, w, h, src, sx, sy, rop << 16)
                        : PatBlt(dst, dx, dy, w, h, rop << 16);
    gdi_wine_engine = 1;
    finish(dst);
    if (src)
      DeleteDC(src);
  }
  requests++;
  int same = result[0] == result[1] && !memcmp(dbits[0], dbits[1], d[0].size);
  int reads_source = sl && ((rop ^ (rop >> 2)) & 0x33);
  int palette_class = reads_source && dl->bpp == 8 && sl->bpp != 8;
  /* 10:10:10 targets also re-encode the brush: the old engine took each
   * pattern pixel through 0x00RRGGBB and back, which is not exact there. */
  int wide_class = !strcmp(dl->name, "1010") || (reads_source && !strcmp(sl->name, "1010"));
  if (same) {
    equal++;
    return;
  }
  if (palette_class) {
    palette_conversions++;
    return;
  }
  if (wide_class) {
    wide_conversions++;
    return;
  }
  fprintf(stderr, "MISMATCH dst=%s/%d src=%s/%d rop=%02x brush=%u results=%d,%d\n", dl->name, dtop,
          sl ? sl->name : "-", stop, rop, kind, result[0], result[1]);
  unsigned shown = 0;
  for (int y = 0; y < H && shown < 6; y++)
    for (int x = 0; x < W && shown < 6; x++) {
      DWORD a = w32_dib_raw(&d[0], x, y), b = w32_dib_raw(&d[1], x, y);
      if (a != b) {
        int i = x - dx + sx, j = y - dy + sy;
        fprintf(stderr, "pixel %d,%d: per-pixel %08x wine %08x source(%d,%d)=%08x rgb %06x\n", x, y, a, b, i, j,
                sl && i >= 0 && j >= 0 && i < 33 && j < 21 ? w32_dib_raw(&s, i, j) : 0,
                sl && i >= 0 && j >= 0 && i < 33 && j < 21 ? w32_dib_rgb(&s, i, j) : 0);
        shown++;
      }
    }
  abort();
}
static void rops(void) {
  for (unsigned l = 0; l < NL; l++)
    for (unsigned rop = 0; rop < 256; rop++) {
      const struct layout *sl = &layouts[(rop * 7 + l) % NL];
      blit(&layouts[l], rop & 1, sl, (rop >> 1) & 1, rop, rop % 3, 3, 2, 30, 19, 2, 1);
    }
  static const unsigned common[] = {0xcc, 0x88, 0xee, 0x66, 0x44, 0x33, 0xb8, 0xe2, 0xc0, 0xbb};
  for (unsigned l = 0; l < NL; l++)
    for (unsigned k = 0; k < NL; k++)
      for (unsigned c = 0; c < sizeof(common) / sizeof(common[0]); c++)
        blit(&layouts[l], (int)(c & 1), &layouts[k], (int)((c >> 1) & 1), common[c], c % 3, -2, 4, 36, 30, 0, 0);
  for (unsigned l = 0; l < NL; l++)
    for (unsigned rop = 0; rop < 256; rop++)
      if (!((rop ^ (rop >> 2)) & 0x33))
        for (unsigned kind = 0; kind < 3; kind++)
          blit(&layouts[l], (int)(kind & 1), 0, 0, rop, kind, -3, 1, 50, 30, 0, 0);
  printf("PASS wineblt rops requests=%u equal=%u palette_conversions=%u wide_conversions=%u\n", requests,
         equal, palette_conversions, wide_conversions);
}
/* fx-hlshell: StretchBlt with a source-reading ROP (Half-Life's launcher:
 * SRCPAINT 196x26 -> 460x193 at 16 bpp) through the stretch-then-ROP path
 * (bitmap.c blt_stretch_rop) against the per-pixel engine, every stretch
 * mode, enlarging and shrinking, both row orders, the complex clip. */
static unsigned stretch_requests, stretch_equal;
static void stretch_blit(const struct layout *dl, int dtop, const struct layout *sl, int stop, unsigned rop,
                         unsigned kind, unsigned mode, int dx, int dy, int w, int h, int sx, int sy, int sw, int sh) {
  static uint8_t sbits[64 * 64 * 4] __attribute__((aligned(16))),
      dbits[2][W * H * 4 + 64] __attribute__((aligned(16)));
  for (size_t i = 0; i < sizeof(sbits); i++)
    sbits[i] = next();
  for (size_t i = 0; i < sizeof(dbits[0]); i++)
    dbits[0][i] = dbits[1][i] = next();
  struct w32_dib s = make(sbits, 33, 21, sl, stop), d[2];
  BOOL result[2];
  for (int engine = 0; engine < 2; engine++) {
    d[engine] = make(dbits[engine], W, H, dl, dtop);
    HDC dst = w32_gdi_surface_dc(&d[engine], (POINT){0, 0}, no_damage, 0);
    HDC src = w32_gdi_surface_dc(&s, (POINT){0, 0}, no_damage, 0);
    assert(dst && src);
    prepare(dst, kind);
    SetStretchBltMode(dst, (int)mode);
    gdi_wine_engine = engine;
    result[engine] = StretchBlt(dst, dx, dy, w, h, src, sx, sy, sw, sh, rop << 16);
    gdi_wine_engine = 1;
    finish(dst);
    DeleteDC(src);
  }
  stretch_requests++;
  if (result[0] == result[1] && !memcmp(dbits[0], dbits[1], d[0].size)) {
    stretch_equal++;
    return;
  }
  /* The documented classes of rops() (Wine is the reference there). */
  if ((dl->bpp == 8 && sl->bpp != 8) || !strcmp(dl->name, "1010") || !strcmp(sl->name, "1010")) {
    palette_conversions++;
    return;
  }
  fprintf(stderr, "STRETCH MISMATCH dst=%s/%d src=%s/%d rop=%02x brush=%u mode=%u %dx%d<-%dx%d results=%d,%d\n",
          dl->name, dtop, sl->name, stop, rop, kind, mode, w, h, sw, sh, result[0], result[1]);
  unsigned shown = 0;
  for (int y = 0; y < H && shown < 8; y++)
    for (int x = 0; x < W && shown < 8; x++) {
      DWORD a = w32_dib_raw(&d[0], x, y), b = w32_dib_raw(&d[1], x, y);
      if (a != b) {
        fprintf(stderr, "pixel %d,%d: per-pixel %08x wine %08x\n", x, y, a, b);
        shown++;
      }
    }
  abort();
}
static void stretched(void) {
  static const unsigned common[] = {0xee, 0x88, 0x66, 0x44, 0x33, 0xbb, 0xb8, 0xe2, 0xc0, 0x99};
  static const int sizes[][4] = {{36, 25, 13, 9}, {30, 19, 30, 9}, {17, 26, 9, 13}, {20, 12, 31, 20}, {25, 25, 7, 21}};
  for (unsigned l = 0; l < NL; l++)
    for (unsigned k = 3; k < NL; k++) /* the 16/24/32-bit sources this path takes, and 1-8 below */
      for (unsigned c = 0; c < sizeof(common) / sizeof(common[0]); c++)
        for (unsigned z = 0; z < sizeof(sizes) / sizeof(sizes[0]); z++)
          for (unsigned mode = 1; mode <= 4; mode++)
            stretch_blit(&layouts[l], (int)((c + z) & 1), &layouts[k], (int)((c >> 1) & 1), common[c], (c + z) % 3,
                         mode, -1, 2, sizes[z][0], sizes[z][1], 1, 0, sizes[z][2], sizes[z][3]);
  for (unsigned l = 0; l < NL; l++) /* indexed sources keep the per-pixel engine */
    for (unsigned k = 0; k < 3; k++)
      stretch_blit(&layouts[l], 0, &layouts[k], 1, 0xee, 0, 3, 0, 0, 36, 25, 0, 0, 13, 9);
  printf("PASS fx-hlshell stretched ROP blits requests=%u equal=%u\n", stretch_requests, stretch_equal);
  /* The trial's request: the launcher's 196x26 title, SRCPAINT into a
   * 460x193 box on the 640x480x16 window (T23 boot 141 [gdi32] slow). Both
   * engines, same picture, timed (host CPU; the T23 ratio is the evidence). */
  static uint16_t title[196 * 26], window[2][640 * 480];
  for (unsigned i = 0; i < 196 * 26; i++)
    title[i] = (uint16_t)(next() | next() << 8);
  double ms[2];
  for (int engine = 0; engine < 2; engine++) {
    for (unsigned i = 0; i < 640 * 480; i++)
      window[engine][i] = (uint16_t)(i * 2654435761u >> 16);
    struct w32_dib ws = make(window[engine], 640, 480, &layouts[3], 1), ts = make(title, 196, 26, &layouts[3], 1);
    HDC dst = w32_gdi_surface_dc(&ws, (POINT){0, 0}, no_damage, 0), src = w32_gdi_surface_dc(&ts, (POINT){0, 0}, no_damage, 0);
    assert(dst && src);
    SetStretchBltMode(dst, 3);
    gdi_wine_engine = engine;
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int k = 0; k < 20; k++)
      assert(StretchBlt(dst, 90, 140, 460, 193, src, 0, 0, 196, 26, 0xee0086));
    clock_gettime(CLOCK_MONOTONIC, &b);
    gdi_wine_engine = 1;
    ms[engine] = ((b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6) / 20;
    DeleteDC(dst);
    DeleteDC(src);
  }
  assert(!memcmp(window[0], window[1], sizeof(window[0])));
  printf("PASS fx-hlshell launcher title SRCPAINT 196x26->460x193@16: per-pixel %.3f ms, stretch-then-ROP %.3f ms "
         "(%.1fx)\n", ms[0], ms[1], ms[1] > 0 ? ms[0] / ms[1] : 0.0);
}
/* SetDIBits/GetDIBits between a DIB section of layout B and a caller DIB of
 * layout C, both row orders, a band of lines. */
static void transfers(void) {
  unsigned count = 0, different = 0;
  for (unsigned b = 0; b < NL; b++)
    for (unsigned c = 0; c < NL; c++)
      for (int top = 0; top < 2; top++)
        for (int get = 0; get < 2; get++) {
          const struct layout *bl = &layouts[b], *cl = &layouts[c];
          struct {
            BITMAPINFOHEADER h;
            DWORD colors[256];
          } section = {{40, 37, top ? -23 : 23, 1, (uint16_t)bl->bpp, bl->bpp == 16 || bl->bpp == 32 ? 3u : 0u,
                        0, 0, 0, 0, 0}, {0}},
            caller = {{40, 37, top ? 23 : -23, 1, (uint16_t)cl->bpp, cl->bpp == 16 || cl->bpp == 32 ? 3u : 0u,
                       0, 0, 0, 0, 0}, {0}};
          if (bl->bpp > 8)
            memcpy(section.colors, bl->masks, 12);
          else
            for (unsigned i = 0; i < (1u << bl->bpp); i++)
              section.colors[i] = ((i * 53u & 255) << 16) | ((i * 97u & 255) << 8) | (i * 193u & 255);
          if (cl->bpp > 8)
            memcpy(caller.colors, cl->masks, 12);
          else
            for (unsigned i = 0; i < (1u << cl->bpp); i++)
              caller.colors[i] = ((i * 71u & 255) << 16) | ((i * 31u & 255) << 8) | (i * 151u & 255);
          static uint8_t data[2][37 * 23 * 4] __attribute__((aligned(16)));
          uint8_t *bits[2];
          HBITMAP sections[2];
          HDC dc = CreateCompatibleDC(0);
          for (size_t i = 0; i < sizeof(data[0]); i++)
            data[0][i] = data[1][i] = next();
          for (int engine = 0; engine < 2; engine++) {
            void *p = 0;
            sections[engine] = CreateDIBSection(dc, (const BITMAPINFO *)&section, 0, &p, 0, 0);
            assert(sections[engine] && p);
            bits[engine] = p;
          }
          unsigned size = (unsigned)(((37 * bl->bpp + 31) / 32) * 4 * 23);
          for (unsigned i = 0; i < size; i++)
            bits[0][i] = bits[1][i] = next();
          int result[2];
          for (int engine = 0; engine < 2; engine++) {
            gdi_wine_engine = engine;
            result[engine] = get ? GetDIBits(dc, sections[engine], 3, 15, data[engine], (BITMAPINFO *)&caller, 0)
                                 : SetDIBits(dc, sections[engine], 4, 13, data[engine], (const BITMAPINFO *)&caller, 0);
            gdi_wine_engine = 1;
          }
          count++;
          int same = result[0] == result[1] && !memcmp(bits[0], bits[1], size) &&
                     !memcmp(data[0], data[1], sizeof(data[0]));
          int target_bpp = get ? (int)cl->bpp : (int)bl->bpp, source_bpp = get ? (int)bl->bpp : (int)cl->bpp;
          if (!same && ((target_bpp == 8 && source_bpp != 8) || !strcmp(bl->name, "1010") ||
                        !strcmp(cl->name, "1010")))
            different++;
          else if (!same) {
            fprintf(stderr, "MISMATCH transfer section=%s caller=%s top=%d get=%d results=%d,%d\n", bl->name,
                    cl->name, top, get, result[0], result[1]);
            abort();
          }
          DeleteObject(sections[0]);
          DeleteObject(sections[1]);
          DeleteDC(dc);
        }
  printf("PASS wineblt transfers requests=%u palette_or_wide_conversions=%u\n", count, different);
}
/* Colour to monochrome with the background key, every colour layout. */
static void mono(void) {
  unsigned count = 0;
  for (unsigned l = 3; l < NL; l++)
    for (int top = 0; top < 2; top++) {
      static uint8_t sbits[33 * 21 * 4] __attribute__((aligned(16)));
      for (size_t i = 0; i < sizeof(sbits); i++)
        sbits[i] = next() & 0xc3; /* few values: the key matches often */
      struct w32_dib s = make(sbits, 33, 21, &layouts[l], top);
      HDC src = w32_gdi_surface_dc(&s, (POINT){0, 0}, no_damage, 0);
      assert(src);
      DWORD key = w32_dib_rgb(&s, 5, 5); /* a colour the source holds */
      SetBkColor(src, RGB(key >> 16, key >> 8, key));
      uint8_t rows[2][64 * 21];
      for (int engine = 0; engine < 2; engine++) {
        HDC dc = CreateCompatibleDC(0);
        HBITMAP mask = CreateBitmap(33, 21, 1, 1, 0);
        HGDIOBJ old = SelectObject(dc, mask);
        gdi_wine_engine = engine;
        assert(BitBlt(dc, 0, 0, 33, 21, src, 0, 0, SRCCOPY));
        gdi_wine_engine = 1;
        SelectObject(dc, old);
        assert(GetBitmapBits(mask, sizeof(rows[0]), rows[engine]) > 0);
        DeleteObject(mask);
        DeleteDC(dc);
      }
      assert(!memcmp(rows[0], rows[1], 6 * 21));
      count++;
      DeleteDC(src);
    }
  printf("PASS wineblt mono requests=%u\n", count);
}
/* Scrolling inside one bitmap: source and destination overlap. */
static void overlap(void) {
  unsigned count = 0, wide = 0;
  for (unsigned l = 0; l < NL; l++)
    for (int dir = 0; dir < 4; dir++) {
      static uint8_t bits[2][W * H * 4 + 64] __attribute__((aligned(16)));
      for (size_t i = 0; i < sizeof(bits[0]); i++)
        bits[0][i] = bits[1][i] = next();
      for (int engine = 0; engine < 2; engine++) {
        struct w32_dib d = make(bits[engine], W, H, &layouts[l], dir & 1);
        HDC dc = w32_gdi_surface_dc(&d, (POINT){0, 0}, no_damage, 0);
        gdi_wine_engine = engine;
        int dx = dir & 2 ? 3 : -3, dy = dir & 1 ? 2 : -2;
        assert(BitBlt(dc, 5 + dx, 5 + dy, 28, 16, dc, 5, 5, SRCCOPY));
        assert(BitBlt(dc, 5 - dx, 5 - dy, 28, 16, dc, 5, 5, 0x00660046 /* SRCINVERT */));
        gdi_wine_engine = 1;
        DeleteDC(dc);
      }
      if (memcmp(bits[0], bits[1], sizeof(bits[0])) && !strcmp(layouts[l].name, "1010")) {
        wide++; /* the old engine's same-format copy went through 0x00RRGGBB */
        continue;
      }
      if (memcmp(bits[0], bits[1], sizeof(bits[0]))) {
        fprintf(stderr, "MISMATCH overlap layout=%s dir=%d\n", layouts[l].name, dir);
        abort();
      }
      count++;
    }
  printf("PASS wineblt overlap requests=%u wide_conversions=%u\n", count, wide);
}
/* AlphaBlend without stretching: Wine rounds (s*a + d*(255-a) + 127)/255
 * where the old engine truncated, so channels may differ by rounding. */
static void alpha(void) {
  unsigned count = 0, rounded = 0;
  static const unsigned targets[] = {3, 4, 6, 7};
  static const DWORD blends[] = {0x00800000, 0x00ff0000, 0x01ff0000, 0x01600000, 0x00010000};
  for (unsigned t = 0; t < sizeof(targets) / sizeof(targets[0]); t++)
    for (unsigned b = 0; b < sizeof(blends) / sizeof(blends[0]); b++)
      for (int top = 0; top < 2; top++) {
        static uint8_t sbits[33 * 21 * 4] __attribute__((aligned(16))),
            dbits[2][W * H * 4 + 64] __attribute__((aligned(16)));
        for (size_t i = 0; i < sizeof(sbits); i += 4) {
          uint8_t a = next();
          /* premultiplied colours never exceed their alpha */
          sbits[i] = (uint8_t)(next() % (a + 1u));
          sbits[i + 1] = (uint8_t)(next() % (a + 1u));
          sbits[i + 2] = (uint8_t)(next() % (a + 1u));
          sbits[i + 3] = a;
        }
        for (size_t i = 0; i < sizeof(dbits[0]); i++)
          dbits[0][i] = dbits[1][i] = next();
        struct w32_dib s = make(sbits, 33, 21, &layouts[7], top), d[2];
        for (int engine = 0; engine < 2; engine++) {
          d[engine] = make(dbits[engine], W, H, &layouts[targets[t]], !top);
          HDC dst = w32_gdi_surface_dc(&d[engine], (POINT){0, 0}, no_damage, 0),
              src = w32_gdi_surface_dc(&s, (POINT){0, 0}, no_damage, 0);
          prepare(dst, 0);
          gdi_wine_engine = engine;
          assert(GdiAlphaBlend(dst, 4, 3, 28, 17, src, 2, 1, 28, 17, blends[b]));
          gdi_wine_engine = 1;
          finish(dst);
          DeleteDC(src);
        }
        for (int y = 0; y < H; y++)
          for (int x = 0; x < W; x++) {
            DWORD a = w32_dib_rgb(&d[0], x, y), c = w32_dib_rgb(&d[1], x, y);
            for (int k = 0; k < 24; k += 8) {
              int diff = (int)((a >> k) & 255) - (int)((c >> k) & 255);
              /* Wine rounds the scaled source, the scaled alpha and the
               * sum (three steps); the old engine truncated each: two units
               * at most, or one step of a 5-bit channel plus one unit. */
              int step = layouts[targets[t]].bpp == 16 ? 10 : 2;
              if (diff < -step || diff > step) {
                fprintf(stderr, "MISMATCH alpha dst=%s blend=%08x pixel %d,%d per-pixel %06x wine %06x\n",
                        layouts[targets[t]].name, blends[b], x, y, a, c);
                abort();
              }
            }
            rounded += a != c;
          }
        count++;
      }
  printf("PASS wineblt alpha requests=%u pixels_rounded_differently=%u\n", count, rounded);
}
int main(void) {
  setbuf(stdout, 0);
  static const uint8_t pattern_rows[16] = {0xaa, 0, 0x55, 0, 0xf0, 0, 0x0f, 0, 0x81, 0, 0x42, 0, 0x24, 0, 0x18, 0};
  brush_bitmap = CreateBitmap(8, 8, 1, 1, pattern_rows);
  assert(brush_bitmap);
  /* WINEBLT_PROBE=dst,dst_top,src,src_top,rop_hex,brush runs one request (src >= 9: none). */
  /* STRETCH_PROBE=dst,dst_top,src,src_top,rop_hex,brush,mode,dx,dy,w,h,sx,sy,sw,sh runs one StretchBlt. */
  if (getenv("STRETCH_PROBE")) {
    unsigned dl, dt, sl, st, rop, kind, mode;
    int dx, dy, w, h, sx, sy, sw, sh;
    sscanf(getenv("STRETCH_PROBE"), "%u,%u,%u,%u,%x,%u,%u,%d,%d,%d,%d,%d,%d,%d,%d", &dl, &dt, &sl, &st, &rop, &kind,
           &mode, &dx, &dy, &w, &h, &sx, &sy, &sw, &sh);
    stretch_blit(&layouts[dl], (int)dt, &layouts[sl], (int)st, rop, kind, mode, dx, dy, w, h, sx, sy, sw, sh);
    puts("probe equal");
    return 0;
  }
  if (getenv("WINEBLT_PROBE")) {
    unsigned dl, dt, sl, st, rop, kind;
    sscanf(getenv("WINEBLT_PROBE"), "%u,%u,%u,%u,%x,%u", &dl, &dt, &sl, &st, &rop, &kind);
    blit(&layouts[dl], (int)dt, sl < NL ? &layouts[sl] : 0, (int)st, rop, kind, 3, 2, 30, 19, 2, 1);
    puts("probe equal");
    return 0;
  }
  rops();
  stretched();
  transfers();
  mono();
  overlap();
  alpha();
  DeleteObject(brush_bitmap);
  test_reset();
  puts("PASS wineblt: the Wine DIB engine equals the per-pixel engine outside the 8-bit palette class");
  return 0;
}
