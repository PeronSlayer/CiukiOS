/* Independent Boolean/region oracles and public API/lifetime tests.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/gdi32/native_font.h"
#include "support.h"
#include "../../desktop/metafile_fixture.h"
#include "../../desktop/legacy_dib_fixtures.h"
#include <ciuki/font.h>
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
static unsigned damage_count;
static RECT last_damage;
static void damage(void *opaque, const RECT *r) {
  (void)opaque;
  damage_count++;
  last_damage = *r;
}
static HDC dc_for(struct w32_dib *s) {
  HDC h = w32_gdi_surface_dc(s, (POINT){0, 0}, damage, 0);
  assert(h);
  return h;
}
static void lifetime(void) {
  uint32_t pixels[32 * 24] = {0};
  struct w32_dib surface = test_dib(pixels, 32, 24, 32, 0, 1);
  HDC dc = dc_for(&surface), memory = CreateCompatibleDC(dc);
  HBITMAP bitmap = CreateCompatibleBitmap(dc, 12, 8);
  assert(bitmap);
  HBITMAP old = SelectObject(memory, bitmap);
  assert(old);
  BITMAP default_bitmap;
  assert(GetObjectA(old, sizeof(default_bitmap), &default_bitmap) ==
         sizeof(default_bitmap));
  assert(default_bitmap.bmWidthBytes == 2);
  assert(SaveDC(memory));
  assert(SelectObject(memory, old) == bitmap);
  assert(SelectObject(memory, bitmap) == old);
  HDC other = CreateCompatibleDC(dc);
  assert(other && !SelectObject(other, bitmap));
  assert(DeleteDC(other));
  assert(RestoreDC(memory, -1));
  HPEN pen = CreatePen(PS_DASH, 1, RGB(255, 0, 0));
  assert(pen);
  HPEN oldpen = SelectObject(dc, pen);
  assert(oldpen);
  assert(!DeleteObject(pen));
  assert(SaveDC(dc) == 1);
  assert(SelectObject(dc, oldpen) == pen);
  assert(!DeleteObject(pen));
  assert(SaveDC(dc) == 2);
  assert(RestoreDC(dc, 1));
  assert(GetCurrentObject(dc, 1) == pen);
  assert(!RestoreDC(dc, 0));
  assert(DeleteDC(dc));
  assert(DeleteObject(pen));
  assert(!DeleteObject(pen));
  assert(!GetObjectType(pen));
  assert(!DeleteObject(bitmap));
  assert(SelectObject(memory, old) == bitmap);
  assert(DeleteObject(bitmap));
  assert(DeleteDC(memory));
  DWORD before = w32_gdi_live_objects();
  test_fail_after = 0;
  assert(!CreateCompatibleDC(0));
  test_fail_after = -1;
  assert(w32_gdi_live_objects() == before);
  for (unsigned i = 0; i < 200; i++) {
    HDC h = CreateCompatibleDC(0);
    assert(h);
    HBRUSH b = CreateSolidBrush(i);
    assert(b);
    assert(SelectObject(h, b));
    assert(SaveDC(h));
  }
  test_reset();
  assert(!GetObjectType(bitmap));
  puts("PASS lifetime");
}
static int rand32(void) {
  static unsigned n = 0x12345678;
  n ^= n << 13;
  n ^= n >> 17;
  n ^= n << 5;
  return (int)(n & 0x7fffffff);
}
static void regions(void) {
  for (unsigned trial = 0; trial < 40; trial++) {
    HRGN a = CreateRectRgn(0, 0, 0, 0), b = CreateRectRgn(0, 0, 0, 0),
         out = CreateRectRgn(0, 0, 0, 0);
    unsigned char aa[32][32] = {0}, bb[32][32] = {0};
    for (unsigned k = 0; k < 10; k++) {
      int x = rand32() % 22, y = rand32() % 22, w = rand32() % 9 + 1,
          h = rand32() % 9 + 1;
      HRGN r = CreateRectRgn(x, y, x + w, y + h);
      assert(CombineRgn(k & 1 ? a : b, k & 1 ? a : b, r, RGN_OR));
      assert(DeleteObject(r));
      for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
          if (k & 1)
            aa[yy][xx] = 1;
          else
            bb[yy][xx] = 1;
    }
    for (int mode = 1; mode <= 5; mode++) {
      assert(CombineRgn(out, a, b, mode));
      for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) {
          int expected = mode == 1   ? aa[y][x] && bb[y][x]
                         : mode == 2 ? aa[y][x] || bb[y][x]
                         : mode == 3 ? aa[y][x] != bb[y][x]
                         : mode == 4 ? aa[y][x] && !bb[y][x]
                                     : aa[y][x];
          assert(PtInRegion(out, x, y) == expected);
        }
      DWORD size = GetRegionData(out, 0, 0);
      RGNDATA *data = malloc(size);
      assert(GetRegionData(out, size, data) == size);
      HRGN copy = ExtCreateRegion(0, size, data);
      assert(copy && EqualRgn(copy, out));
      assert(OffsetRgn(copy, 3, 4));
      assert(OffsetRgn(copy, -3, -4));
      assert(EqualRgn(copy, out));
      assert(DeleteObject(copy));
      free(data);
    }
    assert(DeleteObject(a));
    assert(DeleteObject(b));
    assert(DeleteObject(out));
  }
  POINT p[] = {{2, 2}, {20, 2}, {20, 20}, {2, 20},
               {2, 2}, {20, 2}, {20, 20}, {2, 20}};
  int counts[] = {4, 4};
  HRGN alternate = CreatePolyPolygonRgn(p, counts, 2, ALTERNATE),
       winding = CreatePolyPolygonRgn(p, counts, 2, WINDING);
  RECT box;
  assert(GetRgnBox(alternate, &box) == NULLREGION);
  assert(PtInRegion(winding, 5, 5));
  assert(!PtInRegion(winding, 20, 5));
  HRGN ellipse = CreateEllipticRgn(0, 0, 20, 16);
  assert(PtInRegion(ellipse, 10, 8));
  assert(!PtInRegion(ellipse, 0, 0));
  test_reset();
  puts("PASS regions");
}
static void state(void) {
  uint32_t pixels[64 * 48] = {0};
  struct w32_dib s = test_dib(pixels, 64, 48, 32, 0, 1);
  HDC dc = dc_for(&s);
  POINT point;
  assert(w32_gdi_set_desktop(&s));
  assert(GetDeviceCaps(dc, 8) == 64);
  assert(GetDeviceCaps(dc, 10) == 48);
  assert(GetDeviceCaps(dc, 88) == 96);
  assert(GetDeviceCaps(dc, 14) == 1);
  HDC display = CreateDCA("DISPLAY", 0, 0, 0);
  assert(display);
  assert(!CreateDCA("printer", 0, 0, 0));
  assert(DeleteDC(display));
  assert(GetDCOrgEx(dc, &point) && point.x == 0 && point.y == 0);
  assert(SetMapMode(dc, MM_ANISOTROPIC) == MM_TEXT);
  assert(SetWindowExtEx(dc, 10, 10, 0));
  assert(SetViewportExtEx(dc, 20, -30, 0));
  assert(SetWindowOrgEx(dc, 1, 2, 0));
  assert(SetViewportOrgEx(dc, 3, 44, 0));
  POINT p[2] = {{1, 2}, {11, 12}};
  assert(LPtoDP(dc, p, 2));
  assert(p[0].x == 3 && p[0].y == 44 && p[1].x == 23 && p[1].y == 14);
  assert(DPtoLP(dc, p, 2));
  assert(p[1].x == 11 && p[1].y == 12);
  assert(SetMapMode(dc, MM_ISOTROPIC));
  assert(SetWindowExtEx(dc, 10, 20, 0));
  assert(SetViewportExtEx(dc, 40, 40, 0));
  SIZE size;
  assert(GetViewportExtEx(dc, &size));
  assert(abs(size.cx) * 20 == abs(size.cy) * 10);
  for (int mode = MM_LOMETRIC; mode <= MM_TWIPS; mode++) {
    assert(SetMapMode(dc, mode));
    p[0] = (POINT){100, 100};
    assert(LPtoDP(dc, p, 1));
    assert(p[0].y < 44);
  }
  SetMapMode(dc, MM_TEXT);
  SetWindowOrgEx(dc, 0, 0, 0);
  SetViewportOrgEx(dc, 0, 0, 0);
  HRGN clip = CreateRectRgn(2, 3, 20, 22),
       visible = CreateRectRgn(5, 6, 15, 18);
  assert(SelectClipRgn(dc, clip));
  assert(w32_gdi_set_visible_region(dc, visible));
  assert(SaveDC(dc));
  assert(ExcludeClipRect(dc, 8, 8, 12, 12));
  assert(!PtVisible(dc, 10, 10));
  assert(RestoreDC(dc, -1));
  assert(PtVisible(dc, 10, 10));
  assert(OffsetClipRgn(dc, 1, 2));
  RECT box;
  assert(GetClipBox(dc, &box));
  assert(box.left == 5 && box.top == 6 && box.right == 15 && box.bottom == 18);
  assert(SetPixel(dc, 1, 1, RGB(3, 4, 5)) == CLR_INVALID);
  assert(SetPixel(dc, 10, 10, RGB(3, 4, 5)) == RGB(3, 4, 5));
  assert(GetPixel(dc, 10, 10) == RGB(3, 4, 5));
  assert(SelectClipRgn(dc, 0));
  assert(w32_gdi_window_shape(dc, clip));
  assert(!PtVisible(dc, 1, 1));
  assert(w32_gdi_window_shape(dc, 0));
  test_reset();
  puts("PASS state");
}
struct info256 {
  BITMAPINFOHEADER h;
  RGBQUAD colors[256];
};
/* Exported by GDI32 (upper.c); not declared by the Ciuki SDK header. */
HPALETTE W32API CreateHalftonePalette(HDC);
static void bitmaps(void) {
  uint32_t pixels[40 * 30] = {0};
  struct w32_dib surface = test_dib(pixels, 40, 30, 32, 0, 1);
  HDC dc = dc_for(&surface);
  struct info256 info = {.h = {40, 7, -5, 1, 8, BI_RGB, 0, 0, 0, 256, 0}};
  for (unsigned i = 0; i < 256; i++)
    info.colors[i] =
        (RGBQUAD){(uint8_t)i, (uint8_t)(255 - i), (uint8_t)(i ^ 85), 0};
  void *bits = 0;
  HBITMAP bitmap =
      CreateDIBSection(dc, (BITMAPINFO *)&info, DIB_RGB_COLORS, &bits, 0, 0);
  assert(bitmap && bits);
  memset(bits, 0xcc, 40);
  ((uint8_t *)bits)[0] = 3;
  assert(GdiFlush());
  HDC memory = CreateCompatibleDC(dc);
  HBITMAP old = SelectObject(memory, bitmap);
  assert(old);
  assert(BitBlt(dc, 2, 3, 7, 5, memory, 0, 0, SRCCOPY));
  assert(GetPixel(dc, 2, 3) == RGB(3 ^ 85, 252, 3));
  DIBSECTION object;
  assert(GetObjectA(bitmap, sizeof(object), &object) == sizeof(object));
  assert(object.dsBm.bmBits == bits);
  assert(SetDIBColorTable(memory, 3, 1, (RGBQUAD[]){{7, 8, 9, 0}}) == 1);
  assert(BitBlt(dc, 2, 3, 1, 1, memory, 0, 0, SRCCOPY));
  assert(GetPixel(dc, 2, 3) == RGB(9, 8, 7));
  assert(SelectObject(memory, old) == bitmap);
  uint8_t output[40];
  memset(output, 0xee, sizeof(output));
  assert(GetDIBits(dc, bitmap, 0, 5, output, (BITMAPINFO *)&info,
                   DIB_RGB_COLORS) == 5);
  assert(output[0] == 3 && output[7] == 0xee);
  uint8_t band[8] = {4, 4, 4, 4, 4, 4, 4, 0};
  assert(SetDIBits(dc, bitmap, 2, 1, band, (BITMAPINFO *)&info,
                   DIB_RGB_COLORS) == 1);
  assert(((uint8_t *)bits)[16] == 4);
  {
    /* Mixed orientations: scan lines follow the caller's DIB (a bottom-up
     * DIB counts from the bottom row), whatever the bitmap's own storage. */
    BITMAPINFOHEADER top = {40, 2, -2, 1, 32, BI_RGB, 0, 0, 0, 0, 0},
                     bottom = {40, 2, 2, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void *pixels = 0;
    HBITMAP section =
        CreateDIBSection(dc, (BITMAPINFO *)&top, DIB_RGB_COLORS, &pixels, 0, 0);
    assert(section && pixels);
    const uint32_t upright[4] = {0x111111, 0x222222, 0x333333, 0x444444},
                   stored[4] = {0x333333, 0x444444, 0x111111, 0x222222};
    assert(SetDIBits(dc, section, 0, 2, stored, (BITMAPINFO *)&bottom,
                     DIB_RGB_COLORS) == 2);
    assert(!memcmp(pixels, upright, sizeof(upright)));
    uint32_t back[4] = {0};
    assert(GetDIBits(dc, section, 0, 2, back, (BITMAPINFO *)&bottom,
                     DIB_RGB_COLORS) == 2);
    assert(!memcmp(back, stored, sizeof(stored)));
    assert(DeleteObject(section));
  }
  {
    /* fx-bc-w32q: ppvBits may be NULL (Windows incl. Win98/ME, Wine 10.0
     * NtGdiCreateDIBSection); Wine COMCTL32 image lists create their
     * 4/8/16/24/32-bit images this way. The bits stay reachable through
     * GetObject and GetDIBits works on the section. */
    BITMAPINFOHEADER nobits = {40, 6, 3, 1, 24, BI_RGB, 0, 0, 0, 0, 0};
    HBITMAP section =
        CreateDIBSection(dc, (BITMAPINFO *)&nobits, DIB_RGB_COLORS, 0, 0, 0);
    assert(section);
    DIBSECTION described;
    assert(GetObjectA(section, sizeof(described), &described) ==
           sizeof(described));
    assert(described.dsBm.bmBits && described.dsBm.bmWidth == 6 &&
           described.dsBmih.biBitCount == 24);
    BITMAPINFOHEADER query = {40, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    assert(GetDIBits(dc, section, 0, 0, 0, (BITMAPINFO *)&query,
                     DIB_RGB_COLORS) == 3);
    assert(query.biBitCount == 24 && query.biWidth == 6);
    assert(DeleteObject(section));
    /* Colour tables (Wine 10.0 NtGdiGetDIBitsInternal): the depth query
     * reports biClrUsed 0; a DIB section read at its own depth gives its
     * table; a DDB or another depth gives the default table of the
     * requested depth: 8 bits = CreateHalftonePalette, 4 bits = the 16 VGA
     * colours (Wine COMCTL32 image lists build their tables this way). */
    struct info256 table = {.h = {40, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};
    HBITMAP mono = CreateBitmap(1, 1, 1, 1, 0);
    assert(GetDIBits(dc, mono, 0, 0, 0, (BITMAPINFO *)&table, DIB_RGB_COLORS) == 1);
    assert(table.h.biBitCount == 1 && table.h.biClrUsed == 0);
    table.h.biBitCount = 8;
    assert(GetDIBits(dc, mono, 0, 0, 0, (BITMAPINFO *)&table, DIB_RGB_COLORS) == 1);
    PALETTEENTRY halftone[256];
    HPALETTE ht = CreateHalftonePalette(dc);
    assert(ht && GetPaletteEntries(ht, 0, 256, halftone) == 256);
    assert(table.h.biClrUsed == 256);
    for (unsigned i = 0; i < 256; i++)
      assert(table.colors[i].rgbRed == halftone[i].peRed &&
             table.colors[i].rgbGreen == halftone[i].peGreen &&
             table.colors[i].rgbBlue == halftone[i].peBlue);
    assert(DeleteObject(ht));
    table.h.biBitCount = 4;
    table.h.biClrUsed = 0;
    assert(GetDIBits(dc, bitmap, 0, 0, 0, (BITMAPINFO *)&table, DIB_RGB_COLORS) == 5);
    assert(table.h.biClrUsed == 16 && table.colors[4].rgbBlue == 0x80 &&
           table.colors[4].rgbRed == 0 && table.colors[8].rgbRed == 0xc0 &&
           table.colors[15].rgbGreen == 0xff);
    table.h.biBitCount = 8;
    table.h.biClrUsed = 0;
    assert(GetDIBits(dc, bitmap, 0, 0, 0, (BITMAPINFO *)&table, DIB_RGB_COLORS) == 5);
    assert(table.colors[3].rgbRed == 9 && table.colors[3].rgbGreen == 8 &&
           table.colors[3].rgbBlue == 7 && table.colors[200].rgbBlue == 200);
    assert(DeleteObject(mono));
  }
  assert(CreateBitmap(0, 0, 1, 32, 0));
  assert(CreateBitmap(4, 3, 1, 1, 0));
  uint32_t masks[3] = {0xf800, 0x7e0, 0x1f};
  struct {
    BITMAPINFOHEADER h;
    DWORD masks[3];
  } rgb565 = {{40, 5, 4, 1, 16, BI_BITFIELDS, 0, 0, 0, 0, 0}, {0}};
  memcpy(rgb565.masks, masks, sizeof(masks));
  void *rgbbits;
  assert(CreateDIBSection(dc, (BITMAPINFO *)&rgb565, 0, &rgbbits, 0, 0));
  rgb565.masks[1] = 0xf800;
  assert(!CreateDIBSection(dc, (BITMAPINFO *)&rgb565, 0, &rgbbits, 0, 0));
  unsigned char shared[1024] = {0};
  info.h.biWidth = 7;
  info.h.biHeight = -5;
  void *view;
  HBITMAP section =
      CreateDIBSection(dc, (BITMAPINFO *)&info, 0, &view, shared, 4);
  assert(section && view == shared + 4);
  ((uint8_t *)view)[0] = 99;
  assert(shared[4] == 99);
  assert(DeleteObject(section));
  {
    /* fx-hlrun: GetDIBits and SetDIBits on a bitmap selected into a memory
     * DC transfer its bits (Windows and Wine 10.0 do; Half-Life's launcher
     * reads its owner-drawn button image back this way). */
    HDC memory = CreateCompatibleDC(dc);
    HBITMAP picture = CreateCompatibleBitmap(dc, 4, 2);
    HGDIOBJ previous = SelectObject(memory, picture);
    assert(memory && picture && previous);
    assert(SetPixel(memory, 1, 0, RGB(10, 20, 30)) == RGB(10, 20, 30));
    BITMAPINFOHEADER top = {40, 4, -2, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    uint32_t read[8] = {0}, written[8] = {0, 0, 0, 0, 0, 0, 0x405060, 0};
    assert(GetDIBits(memory, picture, 0, 2, read, (BITMAPINFO *)&top, DIB_RGB_COLORS) == 2);
    assert(read[1] == 0x0a141e && read[0] == 0);
    assert(SetDIBits(memory, picture, 0, 2, written, (BITMAPINFO *)&top, DIB_RGB_COLORS) == 2);
    assert(GetPixel(memory, 2, 1) == RGB(0x40, 0x50, 0x60) && GetPixel(memory, 1, 0) == 0);
    assert(SelectObject(memory, previous) == picture);
    assert(DeleteObject(picture) && DeleteDC(memory));
  }
  test_reset();
  puts("PASS bitmaps");
}
static unsigned palette_changed, query_palette;
static int palette_metrics(void *face, unsigned em,
                           struct w32_gdi_font_metrics *out) {
  (void)face;
  (void)em;
  *out = (struct w32_gdi_font_metrics){64, 0, 0, 64};
  return 1;
}
static int palette_glyph(void *face, unsigned em, DWORD cp, int index,
                         struct w32_gdi_glyph *out) {
  (void)face;
  (void)em;
  (void)cp;
  (void)index;
  static uint8_t coverage = 255;
  *out = (struct w32_gdi_glyph){1, 1, 1, 0, 1, 64, &coverage};
  return 1;
}
static void palette_glyph_free(void *face, struct w32_gdi_glyph *g) {
  (void)face;
  (void)g;
}
static void palette_hook(void *opaque, HDC dc, unsigned message) {
  (void)opaque;
  (void)dc;
  if (message == 0x311)
    palette_changed++;
  if (message == 0x30f)
    query_palette++;
}
static void palettes(void) {
  uint8_t pixels[64] = {0};
  struct w32_dib s = test_dib(pixels, 8, 8, 8, 0, 1);
  HDC dc = dc_for(&s);
  assert(w32_gdi_set_desktop(&s));
  struct {
    uint16_t version, count;
    PALETTEENTRY entries[4];
  } log = {0x300,
           4,
           {{1, 2, 3, PC_RESERVED},
            {1, 2, 3, PC_NOCOLLAPSE},
            {255, 0, 0, 0},
            {4, 5, 6, 0}}};
  HPALETTE p = CreatePalette((LOGPALETTE *)&log);
  assert(p);
  w32_gdi_palette_hook(palette_hook, 0);
  HPALETTE old = SelectPalette(dc, p, 0);
  assert(old);
  assert(RealizePalette(dc) > 0);
  assert(RealizePalette(dc) == 0);
  assert(palette_changed && query_palette);
  PALETTEENTRY system[256];
  assert(GetSystemPaletteEntries(dc, 0, 256, system) == 256);
  assert(system[10].peRed == 1 && system[11].peRed == 1);
  assert(system[0].peRed == 0 && system[255].peRed == 255);
  assert(GetNearestPaletteIndex(p, RGB(255, 0, 0)) == 2);
  assert(SetPixel(dc, 0, 0, PALETTEINDEX(0)) == RGB(1, 2, 3) &&
         pixels[0] == 10);
  assert(SetPixel(dc, 1, 0, PALETTEINDEX(1)) == RGB(1, 2, 3) &&
         pixels[1] == 11);
  assert(SetPixel(dc, 2, 0, PALETTERGB(2, 3, 4)) == RGB(1, 2, 3) &&
         pixels[2] == 10);
  assert(SelectObject(dc, CreateSolidBrush(PALETTEINDEX(1))));
  assert(PatBlt(dc, 3, 0, 1, 1, PATCOPY) && pixels[3] == 11);
  assert(SelectObject(dc, CreatePen(PS_SOLID, 1, PALETTEINDEX(1))));
  assert(MoveToEx(dc, 4, 0, 0) && LineTo(dc, 5, 0) && pixels[4] == 11);
  SetBkColor(dc, PALETTEINDEX(1));
  assert(ExtTextOutA(dc, 0, 0, ETO_OPAQUE, &(RECT){5, 0, 6, 1}, 0, 0, 0) &&
         pixels[5] == 11);
  const struct w32_gdi_font_provider provider = {.metrics = palette_metrics,
                                                 .raster = palette_glyph,
                                                 .free_glyph =
                                                     palette_glyph_free};
  HFONT font = w32_gdi_create_font(&provider, 0, 12 * 64);
  assert(font && SelectObject(dc, font));
  SetTextColor(dc, PALETTEINDEX(1));
  SetBkMode(dc, TRANSPARENT);
  assert(TextOutA(dc, 6, 0, "X", 1) && pixels[6] == 11);
  assert(AnimatePalette(
      p, 0, 4,
      (PALETTEENTRY[]){
          {7, 8, 9, 0}, {10, 11, 12, 0}, {13, 14, 15, 0}, {16, 17, 18, 0}}));
  PALETTEENTRY actual[4];
  assert(GetPaletteEntries(p, 0, 4, actual) == 4);
  assert(actual[0].peRed == 7 && actual[1].peRed == 1);
  assert(GetSystemPaletteEntries(dc, 10, 1, system) == 1 &&
         system[0].peRed == 7);
  assert(GetPixel(dc, 0, 0) == RGB(7, 8, 9) &&
         GetPixel(dc, 1, 0) == RGB(1, 2, 3));
  DWORD rgb_pixels[64] = {0};
  struct w32_dib rgb = test_dib(rgb_pixels, 8, 8, 32, 0, 1);
  HDC truecolor = dc_for(&rgb);
  assert(w32_gdi_set_desktop(&rgb));
  assert(SelectPalette(truecolor, p, 0));
  assert(SetPixel(truecolor, 0, 0, PALETTERGB(123, 45, 67)) ==
         RGB(123, 45, 67));
  assert(SetPixel(truecolor, 1, 0, PALETTEINDEX(1)) == RGB(1, 2, 3));
  assert(DeleteDC(truecolor));
  assert(SelectPalette(dc, old, 0) == p);
  assert(DeleteObject(p));
  w32_gdi_palette_hook(0, 0);
  test_reset();
  puts("PASS palettes");
}
/* fx-inst-sysfacts: LineDDA (Windows 95/98 GDI32; Inno Setup imports it). */
static int dda_points[64][2], dda_count;
static void W32API dda_point(int x, int y, intptr_t data) {
  assert(data == 77 && dda_count < 64);
  dda_points[dda_count][0] = x; dda_points[dda_count][1] = y; dda_count++;
}
extern BOOL W32API LineDDA(int, int, int, int, void (W32API *)(int, int, intptr_t), intptr_t);
static void line_dda(void) {
  dda_count = 0;
  assert(LineDDA(0, 0, 4, 2, dda_point, 77) && dda_count == 4);   /* end point excluded */
  static const int horizontal[4][2] = {{0, 0}, {1, 0}, {2, 1}, {3, 1}}; /* Wine objects.c DDA */
  for (int i = 0; i < 4; i++) assert(dda_points[i][0] == horizontal[i][0] && dda_points[i][1] == horizontal[i][1]);
  dda_count = 0;
  assert(LineDDA(5, 5, 5, 1, dda_point, 77) && dda_count == 4 && dda_points[3][0] == 5 && dda_points[3][1] == 2);
  dda_count = 0;
  assert(LineDDA(3, 3, 3, 3, dda_point, 77) && dda_count == 0);
  assert(!LineDDA(0, 0, 1, 1, 0, 77));
}
/* fx-inst-sysfacts round 2: graphics mode and world transforms (Windows 98
 * and Wine 10.0 semantics), GetICMProfile, GetEnhMetaFile. XFORM is six
 * IEEE singles; the bits are written by hand (the GDI builtin has no FPU,
 * the test does). */
extern int W32API GetGraphicsMode(HDC);
extern int W32API SetGraphicsMode(HDC, int);
extern BOOL W32API GetWorldTransform(HDC, uint32_t *);
extern BOOL W32API SetWorldTransform(HDC, const uint32_t *);
extern BOOL W32API ModifyWorldTransform(HDC, const uint32_t *, DWORD);
extern BOOL W32API GetICMProfileA(HDC, DWORD *, char *);
extern BOOL W32API GetICMProfileW(HDC, DWORD *, WCHAR *);
extern HGDIOBJ W32API GetEnhMetaFileA(const char *);
extern DWORD W32API GetEnhMetaFileBits(HGDIOBJ, DWORD, void *);
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static float bitsf(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static void world_and_profiles(void) {
  uint32_t pixels[64 * 48] = {0};
  struct w32_dib s = test_dib(pixels, 64, 48, 32, 0, 1);
  HDC dc = dc_for(&s);
  uint32_t x[6];
  assert(GetGraphicsMode(dc) == 1);
  assert(GetWorldTransform(dc, x) && bitsf(x[0]) == 1.0f && bitsf(x[3]) == 1.0f && !x[1] && !x[2] && !x[4] && !x[5]);
  const uint32_t scale[6] = {fbits(2.0f), 0, 0, fbits(3.0f), fbits(5.0f), fbits(-1.0f)};
  assert(!SetWorldTransform(dc, scale));                       /* GM_COMPATIBLE: fails */
  assert(!SetGraphicsMode(dc, 3) && !SetGraphicsMode(dc, 0));   /* > GM_LAST, <= 0 */
  assert(SetGraphicsMode(dc, 2) == 1 && GetGraphicsMode(dc) == 2);
  const uint32_t singular[6] = {fbits(1.0f), fbits(2.0f), fbits(2.0f), fbits(4.0f), 0, 0};
  assert(!SetWorldTransform(dc, singular));                     /* zero determinant */
  assert(SetWorldTransform(dc, scale));
  assert(GetWorldTransform(dc, x) && !memcmp(x, scale, sizeof(scale)));
  POINT q = {10, 10};
  assert(LPtoDP(dc, &q, 1) && q.x == 25 && q.y == 29);          /* 2*10+5, 3*10-1 */
  assert(DPtoLP(dc, &q, 1) && q.x == 10 && q.y == 10);
  /* Wine combine_transform: LEFTMULTIPLY = xform * world. */
  const uint32_t shift[6] = {fbits(1.0f), 0, 0, fbits(1.0f), fbits(1.0f), fbits(2.0f)};
  assert(ModifyWorldTransform(dc, shift, 2));
  assert(GetWorldTransform(dc, x) && bitsf(x[4]) == 7.0f && bitsf(x[5]) == 5.0f);   /* (1,2)*M + (5,-1) */
  assert(ModifyWorldTransform(dc, shift, 3));                   /* RIGHTMULTIPLY: world * xform */
  assert(GetWorldTransform(dc, x) && bitsf(x[4]) == 8.0f && bitsf(x[5]) == 7.0f);
  const uint32_t rotate[6] = {0, fbits(1.0f), fbits(-1.0f), 0, 0, 0};   /* 90 degrees */
  assert(SetWorldTransform(dc, rotate));
  q = (POINT){3, 4};
  assert(LPtoDP(dc, &q, 1) && q.x == -4 && q.y == 3);
  assert(DPtoLP(dc, &q, 1) && q.x == 3 && q.y == 4);
  assert(!ModifyWorldTransform(dc, rotate, 4) && !ModifyWorldTransform(dc, 0, 2));
  assert(ModifyWorldTransform(dc, 0, 1));                       /* MWT_IDENTITY */
  assert(GetWorldTransform(dc, x) && bitsf(x[0]) == 1.0f && !x[4]);
  assert(SetGraphicsMode(dc, 1) == 2);
  /* ICM: the Windows 98 sRGB profile path, Wine's buffer rules. */
  DWORD size = 0;
  char name[128];
  assert(!GetICMProfileA(dc, &size, 0) && size == 53);
  size = 10;
  assert(!GetICMProfileA(dc, &size, name) && size == 53);
  size = sizeof(name);
  assert(GetICMProfileA(dc, &size, name) && !strcmp(name, "C:\\WINDOWS\\SYSTEM\\COLOR\\sRGB Color Space Profile.icm"));
  WCHAR wide[128];
  size = 128;
  assert(GetICMProfileW(dc, &size, wide) && wide[0] == 'C' && !wide[52] && size == 53);
  assert(!GetICMProfileA(0, &size, name));
  /* GetEnhMetaFileA: a metafile written to disk loads back byte for byte;
   * a file that is not an EMF fails. */
  HDC meta = CreateEnhMetaFileA(dc, 0, 0, 0);
  assert(meta && Rectangle(meta, 1, 1, 9, 9));
  HGDIOBJ emf = CloseEnhMetaFile(meta);
  DWORD n = GetEnhMetaFileBits(emf, 0, 0);
  uint8_t *bits = malloc(n), *back = malloc(n);
  assert(bits && back && GetEnhMetaFileBits(emf, n, bits) == n);
  char path[512];
  assert(getcwd(path, 400));
  strcat(path, "/build/host/win32/gdi32-getenh.emf");
  FILE *f = fopen(path, "wb");
  assert(f && fwrite(bits, 1, n, f) == n && !fclose(f));
  HGDIOBJ loaded = GetEnhMetaFileA(path);
  assert(loaded && GetEnhMetaFileBits(loaded, n, back) == n && !memcmp(bits, back, n));
  f = fopen(path, "wb");
  assert(f && fwrite("not a metafile", 1, 14, f) == 14 && !fclose(f));
  assert(!GetEnhMetaFileA(path));
  assert(!GetEnhMetaFileA("/nonexistent/x.emf"));
  unlink(path);
  free(bits);
  free(back);
  test_reset();
  puts("PASS fx-inst-sysfacts GDI: graphics mode, world transforms, ICM profile, GetEnhMetaFileA");
}
static void drawing(void) {
  line_dda();
  world_and_profiles();
  uint32_t pixels[64 * 48] = {0};
  struct w32_dib s = test_dib(pixels, 64, 48, 32, 0, 1);
  HDC dc = dc_for(&s);
  /* fx-inst-engines: GetFontLanguageInfo (Windows 95/98 GDI32; Inno Setup 5 Compil32.exe imports it). */
  extern DWORD W32API GetFontLanguageInfo(HDC);
  assert(GetFontLanguageInfo(dc) == 0);            /* the default (Latin) font */
  assert(GetFontLanguageInfo((HDC)0) == 0x8000);   /* GCP_ERROR for an invalid device context */
  HBRUSH b = CreateSolidBrush(RGB(80, 120, 160));
  assert(SelectObject(dc, b));
  assert(Rectangle(dc, 2, 2, 20, 20));
  assert(GetPixel(dc, 10, 10) == RGB(80, 120, 160));
  assert(GetPixel(dc, 2, 2) == 0);
  assert(GetPixel(dc, 20, 20) == 0);
  assert(Ellipse(dc, 22, 2, 42, 20));
  assert(RoundRect(dc, 2, 22, 25, 44, 8, 10));
  POINT polygon[] = {{40, 22}, {60, 30}, {42, 44}};
  assert(Polygon(dc, polygon, 3));
  assert(MoveToEx(dc, 1, 1, 0));
  assert(LineTo(dc, 30, 30));
  POINT q;
  assert(GetCurrentPositionEx(dc, &q) && q.x == 30 && q.y == 30);
  assert(PolyBezier(dc, (POINT[]){{1, 5}, {10, 40}, {30, 3}, {50, 40}}, 4));
  assert(Arc(dc, 5, 5, 40, 40, 40, 22, 5, 22));
  assert(SelectObject(dc, GetStockObject(NULL_PEN)));
  assert(SelectObject(dc, CreateSolidBrush(RGB(255, 0, 0))));
  assert(Rectangle(dc, 1, 1, 10, 10));
  assert(ExtFloodFill(dc, 5, 5, RGB(255, 0, 0), 1));
  assert(GetPixel(dc, 5, 5) == RGB(255, 0, 0));
  assert(damage_count && last_damage.right <= 64 && last_damage.bottom <= 48);
  memset(pixels, 0, sizeof(pixels));
  assert(SelectObject(dc, CreatePen(PS_INSIDEFRAME, 256, RGB(255, 0, 0))));
  assert(SelectObject(dc, GetStockObject(NULL_BRUSH)));
  assert(Rectangle(dc, 10, 10, 14, 14));
  for (int y = 0; y < 48; y++)
    for (int x = 0; x < 64; x++)
      assert(pixels[y * 64 + x] ==
             (x >= 10 && x < 14 && y >= 10 && y < 14 ? 0xff0000u : 0));
  assert(SelectObject(dc, GetStockObject(BLACK_PEN)));
  assert(Rectangle(dc, 2, 2, 3, 3));
  assert(pixels[2 * 64 + 2] == 0);
  test_reset();
  puts("PASS drawing");
}
static void rops(void) {
  for (unsigned r = 0; r < 256; r++)
    for (unsigned trial = 0; trial < 100; trial++) {
      DWORD p = (DWORD)rand32(), s = (DWORD)rand32(), d = (DWORD)rand32(),
            expected = 0;
      for (unsigned bit = 0; bit < 32; bit++) {
        unsigned index = (((p >> bit) & 1) << 2) | (((s >> bit) & 1) << 1) |
                         ((d >> bit) & 1);
        expected |= ((r >> index) & 1u) << bit;
      }
      assert(w32_gdi_rop3(r, p, s, d) == expected);
    }
  uint8_t pixels[512], before[512];
  memset(pixels, 0xa5, sizeof(pixels));
  struct w32_dib d = test_dib(pixels, 12, 7, 32, 5, 1);
  memcpy(before, pixels, sizeof(pixels));
  test_fail_after = 0;
  assert(!w32_dib_blt(&d, 1, 1, 10, 5, &d, 0, 0, 10, 5, 0xcc, 3, 0, (POINT){0},
                      0, -1, 0, 0));
  test_fail_after = -1;
  assert(!memcmp(pixels, before, sizeof(pixels)));
  assert(w32_dib_blt(&d, 1, 1, 10, 5, &d, 0, 0, 10, 5, 0xcc, 3, 0, (POINT){0},
                     0, -1, 0, 0));
  for (int y = 1; y < 6; y++)
    for (int x = 1; x < 11; x++)
      assert(w32_dib_raw(&d, x, y) == 0xa5a5a5a5u);
  struct w32_dib bad = d;
  bad.pitch = 2;
  assert(!w32_dib_blt(&bad, 0, 0, 1, 1, &d, 0, 0, 1, 1, 0xcc, 3, 0, (POINT){0},
                      0, -1, 0, 0));
  test_reset();
  puts("PASS rops");
}
static void *thread_test(void *unused) {
  (void)unused;
  for (unsigned i = 0; i < 200; i++) {
    HDC dc = CreateCompatibleDC(0);
    assert(dc);
    HBRUSH b = CreateSolidBrush(i);
    assert(b);
    HBRUSH old = SelectObject(dc, b);
    assert(old);
    assert(PatBlt(dc, 0, 0, 1, 1, PATCOPY));
    assert(DeleteDC(dc));
    assert(DeleteObject(b));
  }
  return 0;
}
static void concurrency(void) {
  pthread_t a, b;
  assert(!pthread_create(&a, 0, thread_test, 0));
  assert(!pthread_create(&b, 0, thread_test, 0));
  pthread_join(a, 0);
  pthread_join(b, 0);
  test_reset();
  puts("PASS concurrency");
}
static int mock_metrics(void *face, unsigned em,
                        struct w32_gdi_font_metrics *out) {
  (void)face;
  (void)em;
  *out = (struct w32_gdi_font_metrics){6 * 64, 2 * 64, 0, 8 * 64};
  return 1;
}
static int mock_raster(void *face, unsigned em, DWORD cp, int index,
                       struct w32_gdi_glyph *out) {
  (void)face;
  (void)em;
  (void)cp;
  (void)index;
  *out = (struct w32_gdi_glyph){.advance = 8 * 64};
  return 1;
}
static void mock_free(void *face, struct w32_gdi_glyph *g) {
  (void)face;
  assert(!g->coverage);
}
static void mock_retain(void *face) { (*(int *)face)++; }
static void mock_release(void *face) { (*(int *)face)--; }
static int mock_object(void *face, int bytes, void *out, int wide) {
  (void)face;
  if (!out)
    return sizeof(DWORD);
  if (bytes < (int)sizeof(DWORD))
    return 0;
  *(DWORD *)out = 0xab000000u + (unsigned)wide;
  return sizeof(DWORD);
}
static void font_boundary(void) {
  const struct w32_gdi_font_provider provider = {.metrics = mock_metrics,
                                                 .raster = mock_raster,
                                                 .free_glyph = mock_free,
                                                 .retain = mock_retain,
                                                 .release = mock_release,
                                                 .get_object = mock_object};
  int refs = 0;
  HFONT font = w32_gdi_create_font(&provider, &refs, 12 * 64);
  assert(font && refs == 1);
  DWORD metadata;
  assert(GetObjectA(font, sizeof(metadata), &metadata) == sizeof(metadata) &&
         metadata == 0xab000000u);
  assert(GetObjectW(font, sizeof(metadata), &metadata) == sizeof(metadata) &&
         metadata == 0xab000001u);
  HDC dc = CreateCompatibleDC(0);
  HFONT stock = SelectObject(dc, font);
  assert(stock);
  assert(SaveDC(dc));
  assert(SelectObject(dc, stock) == font);
  assert(!DeleteObject(font));
  assert(RestoreDC(dc, -1));
  SIZE size;
  assert(GetTextExtentPoint32A(dc, "ABC", 3, &size) && size.cx == 24 &&
         size.cy == 8);
  int fit = -1, dx[3];
  assert(GetTextExtentExPointA(dc, "ABC", 3, 17, &fit, dx, &size) && fit == 2 &&
         dx[2] == 24);
  assert(DeleteDC(dc));
  assert(DeleteObject(font) && refs == 0);
  assert(w32_gdi_stock_font(&provider, &refs, 12 * 64) && refs == 1);
  test_reset();
  assert(refs == 0);
  puts("PASS font boundary");
}
static DWORD clip_version = 0x80000000u;
DWORD W32API GetVersion(void) { return clip_version; }
static int left_clip(void *opaque, int x, int y) {
  (void)opaque;
  return x >= 3 && y >= 2;
}
static void child_dc(void) {
  {
    extern int32_t W32API D3DKMTCreateDCFromMemory(void *);
    extern int32_t W32API D3DKMTDestroyDCFromMemory(const void *);
    struct {
      void *memory;
      DWORD format, width, height, pitch;
      HDC device;
      const PALETTEENTRY *colors;
      HDC dc;
      HBITMAP bitmap;
    } a = {0};
    DWORD data[12] = {0};
    a.memory = data; a.format = 22; a.width = 3; a.height = 2; a.pitch = 24;
    a.device = CreateCompatibleDC(0);
    assert(a.device && D3DKMTCreateDCFromMemory(&a) == 0);
    assert(SetPixel(a.dc, 1, 1, RGB(7, 19, 31)) == RGB(7, 19, 31));
    assert(data[7] == 0x07131f && data[4] == 0); /* aliases padded rows, top down */
    data[0] = 0xabcdef;
    assert(GetPixel(a.dc, 0, 0) == RGB(0xab, 0xcd, 0xef));
    HGDIOBJ pair[2] = {a.dc, a.bitmap}, bad[2] = {a.device, a.bitmap};
    assert(D3DKMTDestroyDCFromMemory(bad) < 0 && GetPixel(a.dc, 0, 0) != CLR_INVALID);
    assert(D3DKMTDestroyDCFromMemory(pair) == 0 && D3DKMTDestroyDCFromMemory(pair) < 0);
    assert(data[0] == 0xabcdef); /* caller's storage is never freed */
    a.format = 23; a.width = 2; a.height = 1; a.pitch = 8;
    assert(!D3DKMTCreateDCFromMemory(&a));
    assert(SetPixel(a.dc, 0, 0, RGB(255, 0, 0)) == RGB(255, 0, 0));
    assert(((uint16_t *)data)[0] == 0xf800);
    pair[0] = a.dc; pair[1] = a.bitmap;
    assert(!D3DKMTDestroyDCFromMemory(pair));
    const DWORD formats[] = {20, 21, 22, 24, 25, 26, 30, 41};
    a.width = a.height = 1; a.pitch = 8;
    for (unsigned i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
      a.format = formats[i];
      assert(!D3DKMTCreateDCFromMemory(&a));
      assert(SetPixel(a.dc, 0, 0, RGB(255, 255, 255)) == RGB(255, 255, 255));
      assert(GetPixel(a.dc, 0, 0) == RGB(255, 255, 255));
      pair[0] = a.dc; pair[1] = a.bitmap;
      assert(!D3DKMTDestroyDCFromMemory(pair));
    }
    PALETTEENTRY table[256] = {{255, 0, 0, 0}};
    a.colors = table; a.format = 41; data[0] = 0;
    assert(!D3DKMTCreateDCFromMemory(&a) && GetPixel(a.dc, 0, 0) == RGB(255, 0, 0));
    pair[0] = a.dc; pair[1] = a.bitmap;
    assert(!D3DKMTDestroyDCFromMemory(pair)); a.colors = 0;
    long allocated = test_allocations, bytes = test_bytes;
    for (int fail = 0; fail < 2; fail++) {
      a.format = 22; a.dc = 0x111; a.bitmap = 0x222; test_fail_after = fail;
      assert(D3DKMTCreateDCFromMemory(&a) < 0 && a.dc == 0x111 && a.bitmap == 0x222);
      test_fail_after = -1;
      assert(test_allocations == allocated && test_bytes == bytes);
    }
    a.pitch = 1; a.dc = 0x111; a.bitmap = 0x222;
    assert(D3DKMTCreateDCFromMemory(&a) < 0 && a.dc == 0x111 && a.bitmap == 0x222);
    a.pitch = 8; a.format = 0;
    assert(D3DKMTCreateDCFromMemory(&a) < 0 && a.dc == 0x111);
    assert(DeleteDC(a.device));
  }
  DWORD pixels[32 * 24] = {0};
  struct w32_dib s = test_dib(pixels, 32, 24, 32, 0, 1);
  s.masks[0] = s.masks[1] = s.masks[2] = 0;
  HDC dc = w32_gdi_surface_dc(&s, (POINT){7, 9}, damage, 0);
  assert(dc);
  HRGN visible = CreateRectRgn(7, 9, 20, 20), clip = CreateRectRgn(1, 1, 3, 3),
       out = CreateRectRgn(0, 0, 0, 0);
  assert(w32_gdi_set_visible_region(dc, visible));
  assert(SelectClipRgn(dc, clip));
  assert(GetClipRgn(dc, out) == 1 && EqualRgn(clip, out));
  assert(FillRect(dc, &(RECT){0, 0, 5, 5}, GetStockObject(WHITE_BRUSH)));
  assert(pixels[10 * 32 + 8] == 0xffffff && pixels[9 * 32 + 7] == 0);
  POINT point = {1, 1};
  assert(LPtoDP(dc, &point, 1) && point.x == 1 && point.y == 1);
  assert(GetDCOrgEx(dc, &point) && point.x == 7 && point.y == 9);
  assert(w32_gdi_set_screen_origin(dc, (POINT){107, 209}));
  assert(GetDCOrgEx(dc, &point) && point.x == 107 && point.y == 209);
  {
    extern int W32API GetRandomRgn(HDC, HRGN, int);
    RECT box;
    assert(GetRandomRgn(dc, out, 4) == 1 && GetRgnBox(out, &box) == SIMPLEREGION);
    assert(box.left == 0 && box.top == 0 && box.right == 13 && box.bottom == 11);
    clip_version = 0; /* NT version shims use screen coordinates. */
    assert(GetRandomRgn(dc, out, 4) == 1 && GetRgnBox(out, &box) == SIMPLEREGION);
    assert(box.left == 107 && box.top == 209 && box.right == 120 && box.bottom == 220);
    /* SYSRGN ignores the much smaller application clip above. */
    assert(PtInRegion(out, 119, 219) && !PtInRegion(out, 106, 209));
    clip_version = 0x80000000u;
    assert(GetRandomRgn(dc, out, 1) == 1 && GetRgnBox(out, &box) == SIMPLEREGION);
    assert(box.left == 8 && box.top == 10 && box.right == 10 && box.bottom == 12);
    assert(GetRandomRgn(dc, out, 2) == 0 && GetRgnBox(out, &box) == SIMPLEREGION && box.left == 8);
    assert(GetRandomRgn(0, out, 4) == -1 && GetRandomRgn(dc, 0, 4) == -1);
    assert(GetRandomRgn(dc, out, 5) == -1 && GetRgnBox(out, &box) == SIMPLEREGION && box.left == 8);
  }
  assert(SetViewportOrgEx(dc, 1, 2, 0));
  assert(SetPixel(dc, 0, 0, RGB(1, 2, 3)) == RGB(1, 2, 3));
  assert(pixels[11 * 32 + 8] == 0x010203);
  assert(GetClipBox(dc, &(RECT){0}));
  assert(IntersectClipRect(dc, 0, 0, 1, 1));
  assert(SetPixel(dc, 1, 1, RGB(4, 5, 6)) == CLR_INVALID);
  {
    /* fx-hlrun: bounding-rectangle accumulation (Wine 10.0 win32u/dc.c
     * NtGdiSetBoundsRect/NtGdiGetBoundsRect): device rectangles of drawing
     * while enabled, reported in logical units inside the visible area. */
    extern DWORD W32API SetBoundsRect(HDC, const RECT *, DWORD);
    extern DWORD W32API GetBoundsRect(HDC, RECT *, DWORD);
    enum { RESET = 1, ACCUMULATE = 2, SET = 3, ENABLE = 4, DISABLE = 8 };
    HDC b = w32_gdi_surface_dc(&s, (POINT){7, 9}, damage, 0);
    HRGN area = CreateRectRgn(7, 9, 20, 20);
    assert(b && area && w32_gdi_set_visible_region(b, area));
    RECT r;
    assert(SetBoundsRect(b, 0, ENABLE | DISABLE) == 0);
    assert(GetBoundsRect(b, &r, 0) == RESET && !r.left && !r.top && !r.right && !r.bottom);
    assert(SetBoundsRect(b, 0, ENABLE | RESET) == (DISABLE | RESET));
    assert(FillRect(b, &(RECT){1, 1, 4, 3}, GetStockObject(WHITE_BRUSH)));
    assert(GetBoundsRect(b, &r, 0) == SET && r.left == 1 && r.top == 1 && r.right == 4 && r.bottom == 3);
    assert(SetBoundsRect(b, &(RECT){-5, -5, 30, 30}, ACCUMULATE) == (ENABLE | SET));
    assert(GetBoundsRect(b, &r, RESET) == SET && !r.left && !r.top && r.right == 13 && r.bottom == 11);
    assert(GetBoundsRect(b, &r, 0) == RESET);
    assert(SetViewportOrgEx(b, 2, 3, 0));
    assert(SetPixel(b, 0, 0, RGB(1, 1, 1)) == RGB(1, 1, 1));
    assert(GetBoundsRect(b, &r, 0) == SET && r.left == 0 && r.top == 0 && r.right == 1 && r.bottom == 1);
    assert(!GetBoundsRect(b, 0, RESET) && GetBoundsRect(b, &r, 0) == RESET);
    assert(SetBoundsRect(b, 0, DISABLE) == (ENABLE | RESET));
    assert(FillRect(b, &(RECT){0, 0, 2, 2}, GetStockObject(WHITE_BRUSH)));
    assert(GetBoundsRect(b, &r, 0) == RESET);
    assert(DeleteObject(area) && DeleteDC(b));
  }
  test_reset();
  puts("PASS child DC");
}
static void transfers(void) {
  uint8_t src_pixels[256], dst_pixels[512];
  struct w32_dib src = test_dib(src_pixels, 7, 5, 32, 5, 1),
                 dst = test_dib(dst_pixels, 9, 7, 32, 5, 1);
  for (int y = 0; y < 5; y++)
    for (int x = 0; x < 7; x++)
      w32_dib_put(&src, x, y, (DWORD)(x + y * 7 + 1));
  for (int direction = 0; direction < 4; direction++) {
    memset(dst_pixels, 0, sizeof(dst_pixels));
    int negative_x = direction & 1, negative_y = direction & 2;
    assert(w32_dib_blt(&dst, negative_x ? 9 : 0, negative_y ? 7 : 0,
                       negative_x ? -9 : 9, negative_y ? -7 : 7, &src, 0, 0, 7,
                       5, 0xcc, COLORONCOLOR, 0, (POINT){0}, 0, -1, left_clip,
                       0));
    for (int y = 0; y < 7; y++)
      for (int x = 0; x < 9; x++) {
        DWORD expected =
            x < 3 || y < 2
                ? 0
                : (DWORD)(((negative_x ? 8 - x : x) * 7 / 9) +
                          ((negative_y ? 6 - y : y) * 5 / 7) * 7 + 1);
        assert(w32_dib_raw(&dst, x, y) == expected);
      }
  }
  memset(dst_pixels, 0, sizeof(dst_pixels));
  assert(w32_dib_blt(&dst, 0, 0, 7, 5, &src, 7, 5, -7, -5, 0xcc, 3, 0,
                     (POINT){0}, 0, -1, 0, 0));
  for (int y = 0; y < 5; y++)
    for (int x = 0; x < 7; x++)
      assert(w32_dib_raw(&dst, x, y) == (DWORD)(6 - x + (4 - y) * 7 + 1));
  HDC dc = dc_for(&dst), source = dc_for(&src);
  uint8_t mask_bits[10] = {0xaa, 0, 0x55, 0, 0xaa, 0, 0x55, 0, 0xaa, 0};
  HBITMAP mask = CreateBitmap(7, 5, 1, 1, mask_bits);
  assert(mask);
  memset(dst_pixels, 0, sizeof(dst_pixels));
  assert(MaskBlt(dc, 0, 0, 7, 5, source, 0, 0, mask, 0, 0, 0xaacc0020u));
  for (int y = 0; y < 5; y++)
    for (int x = 0; x < 7; x++)
      assert(
          w32_dib_raw(&dst, x, y) ==
          (((mask_bits[y * 2] >> (7 - x)) & 1) ? (DWORD)(x + y * 7 + 1) : 0));
  memset(dst_pixels, 0, sizeof(dst_pixels));
  assert(TransparentBlt(dc, 0, 0, 7, 5, source, 0, 0, 7, 5, RGB(0, 0, 3)));
  assert(w32_dib_raw(&dst, 2, 0) == 0 && w32_dib_raw(&dst, 3, 0) == 4);
  HDC mono = CreateCompatibleDC(dc);
  HBITMAP mono_bitmap = CreateBitmap(7, 5, 1, 1, 0);
  assert(SelectObject(mono, mono_bitmap));
  SetBkColor(source, RGB(0, 0, 3));
  assert(BitBlt(mono, 0, 0, 7, 5, source, 0, 0, SRCCOPY));
  SetTextColor(dc, RGB(80, 90, 100));
  SetBkColor(dc, RGB(200, 210, 220));
  assert(BitBlt(dc, 0, 0, 7, 5, mono, 0, 0, SRCCOPY));
  assert(GetPixel(dc, 2, 0) == RGB(200, 210, 220) &&
         GetPixel(dc, 3, 0) == RGB(80, 90, 100));
  SetBrushOrgEx(dc, -2, 3, 0);
  HBRUSH pattern = CreatePatternBrush(mask);
  assert(pattern);
  assert(SelectObject(dc, pattern));
  SetBkMode(dc, OPAQUE);
  assert(PatBlt(dc, 0, 0, 7, 5, PATCOPY));
  for (int y = 0; y < 5; y++)
    for (int x = 0; x < 7; x++) {
      int xx = (x + 2) % 8, yy = (y - 3) % 8;
      if (yy < 0)
        yy += 8;
      xx %= 7;
      yy %= 5;
      COLORREF expected = ((mask_bits[yy * 2] >> (7 - xx)) & 1)
                              ? RGB(200, 210, 220)
                              : RGB(80, 90, 100);
      assert(GetPixel(dc, x, y) == expected);
    }
  uint8_t input[1] = {2}, output[1] = {0};
  struct w32_dib indexed = test_dib(input, 1, 1, 8, 0, 1);
  indexed.colors[2] = indexed.colors[0];
  struct w32_dib same = indexed;
  same.bits = output;
  assert(w32_dib_blt(&same, 0, 0, 1, 1, &indexed, 0, 0, 1, 1, 0xcc, 3, 0,
                     (POINT){0}, 0, -1, 0, 0) &&
         output[0] == 2);
  test_reset();
  puts("PASS transfers");
}
static void faults(void) {
  for (long fail = 0; fail < 12; fail++) {
    HRGN a = CreateRectRgn(1, 1, 20, 20), b = CreateEllipticRgn(0, 0, 24, 24),
         out = CreateRectRgn(7, 8, 9, 10);
    long before = test_allocations;
    test_fail_after = fail;
    int result = CombineRgn(out, a, b, RGN_XOR);
    test_fail_after = -1;
    if (!result) {
      RECT box;
      assert(GetRgnBox(out, &box) == SIMPLEREGION && box.left == 7 &&
             box.top == 8);
      assert(test_allocations == before);
    }
    test_reset();
  }
  HDC dc = CreateCompatibleDC(0);
  HRGN clip = CreateRectRgn(0, 0, 1, 1);
  assert(SelectClipRgn(dc, clip));
  long before = test_allocations;
  test_fail_after = 1;
  assert(!SaveDC(dc));
  test_fail_after = -1;
  assert(test_allocations == before);
  assert(!RestoreDC(dc, -1));
  RGNDATA *data = malloc(GetRegionData(clip, 0, 0));
  DWORD bytes = GetRegionData(clip, 0, 0);
  assert(GetRegionData(clip, bytes, data));
  DWORD rotate[6] = {0, 0x3f800000, 0xbf800000, 0, 0x41200000, 0x41a00000};
  HRGN transformed = ExtCreateRegion(rotate, bytes, data);
  assert(transformed);
  RECT box;
  assert(GetRgnBox(transformed, &box) == SIMPLEREGION);
  assert(box.left == 9 && box.top == 20 && box.right == 10 && box.bottom == 21);
  rotate[0] = 0x7fc00000;
  assert(!ExtCreateRegion(rotate, bytes, data));
  data->rdh.nCount = 0xffffffff;
  assert(!ExtCreateRegion(0, bytes, data));
  free(data);
  test_reset();
  puts("PASS faults");
}
static void text(const char *font_path) {
  uint32_t pixels[160 * 100] = {0};
  struct w32_dib s = test_dib(pixels, 160, 100, 32, 0, 1);
  HDC dc = dc_for(&s);
  HFONT font = w32_gdi_native_font_open(font_path, 12 * 64);
  assert(font);
  assert(SelectObject(dc, font));
  SIZE a, b;
  assert(GetTextExtentPoint32A(dc, "A\x80\xe9", 3, &a));
  assert(GetTextExtentPoint32W(dc, (WCHAR[]){'A', 0x20ac, 0xe9}, 3, &b));
  assert(a.cx == b.cx && a.cy == b.cy);
  /* fx-accents: CP1252 ANSI and UTF-16 must select the same real glyph and
   * produce identical pixels. Include uppercase accents and smart quotes. */
  const unsigned char ansi_letters[]={0xe0,0xe8,0xe9,0xec,0xed,0xf2,0xf3,0xf9,0xfa,
                                    0xc0,0xc8,0xc9,0xcc,0xd2,0xd9,0x92,0xab,0xbb};
  struct ciuki_font_face *face;
  assert(!ciuki_font_open(font_path,&face));
  uint32_t ansi_pixels[160*100];
  SetTextColor(dc,RGB(255,255,255));SetBkMode(dc,TRANSPARENT);
  for(unsigned i=0;i<sizeof(ansi_letters);i++) {
    char ansi_text[2]={(char)ansi_letters[i],0};
    WCHAR wide_text[2]={ansi_letters[i]==0x92 ? 0x2019 : ansi_letters[i],0};
    unsigned glyph;assert(!ciuki_font_lookup(face,wide_text[0],&glyph) && glyph);
    assert(GetTextExtentPoint32A(dc,ansi_text,1,&a));
    assert(GetTextExtentPoint32W(dc,wide_text,1,&b) && a.cx==b.cx && a.cy==b.cy);
    memset(pixels,0,sizeof(pixels));assert(TextOutA(dc,16,16,ansi_text,1));
    memcpy(ansi_pixels,pixels,sizeof(pixels));
    unsigned ink=0;for(unsigned k=0;k<160*100;k++)ink+=pixels[k]!=0;assert(ink);
    memset(pixels,0,sizeof(pixels));assert(TextOutW(dc,16,16,wide_text,1));
    assert(!memcmp(ansi_pixels,pixels,sizeof(pixels)));
    RECT ra={16,16,150,90},rw=ra;
    memset(pixels,0,sizeof(pixels));assert(w32_gdi_draw_text(dc,ansi_text,1,&ra,0,0,NULL));
    memcpy(ansi_pixels,pixels,sizeof(pixels));
    memset(pixels,0,sizeof(pixels));assert(w32_gdi_draw_text(dc,wide_text,1,&rw,0,1,NULL));
    assert(!memcmp(ansi_pixels,pixels,sizeof(pixels)));
  }
  ciuki_font_close(face);
  assert(SetTextAlign(dc, TA_RIGHT | TA_BASELINE) == 0);
  assert(TextOutA(dc, 100, 30, "Ciuki", 5));
  assert(GetTextAlign(dc) == (TA_RIGHT | TA_BASELINE));
  assert(SetTextAlign(dc, TA_UPDATECP | TA_BASELINE) != (unsigned)-1);
  assert(MoveToEx(dc, 20, 50, 0));
  int dx[] = {8, 9, 10};
  assert(ExtTextOutA(dc, 999, 999, ETO_CLIPPED | ETO_OPAQUE,
                     &(RECT){10, 20, 90, 70}, "ABC", 3, dx));
  POINT p;
  assert(GetCurrentPositionEx(dc, &p) && p.x == 47 && p.y == 50);
  RECT calc = {0, 0, 50, 100};
  assert(w32_gdi_draw_text(dc, "&Classic\tCiuki\nOne woof", -1, &calc,
                           DT_WORDBREAK | DT_EXPANDTABS | DT_CALCRECT, 0,
                           0) > 0);
  assert(calc.bottom > 12 && calc.right > 0);
  RECT layout = {1, 1, 100, 90};
  assert(w32_gdi_draw_text(dc, "&Classic computing, one woof at a time.", -1,
                           &layout, DT_WORDBREAK, 0, 0));
  char ell[64] = "C:\\WINDOWS\\SYSTEM\\ciuki.exe";
  assert(w32_gdi_draw_text(dc, ell, -1, &(RECT){0, 70, 90, 95},
                           DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_MODIFYSTRING,
                           0, 0));
  assert(strstr(ell, "..."));
  assert(!TextOutA(dc, 1, 1, "bad", -1));
  assert(!DeleteObject(font));
  test_reset();
  puts("PASS text");
}
/* f5-10C2 baseline: glyph rows against the outline box read independently
 * from the font file (head.unitsPerEm, loca/glyf yMin/yMax), with the
 * Win32 convention (GLYPHMETRICS.gmptGlyphOrigin.y above the baseline). */
static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 |
         p[3];
}
static const uint8_t *sfnt_table(const uint8_t *d, size_t n, const char *tag) {
  unsigned count = be16(d + 4);
  for (unsigned i = 0; i < count && 12 + 16 * (i + 1) <= n; i++)
    if (!memcmp(d + 12 + 16 * i, tag, 4)) {
      uint32_t at = be32(d + 12 + 16 * i + 8);
      assert(at < n);
      return d + at;
    }
  abort();
}
static void outline_box(const uint8_t *d, size_t n, unsigned glyph,
                        int *ymin, int *ymax, unsigned *upem) {
  const uint8_t *head = sfnt_table(d, n, "head"), *loca = sfnt_table(d, n, "loca"),
                *glyf = sfnt_table(d, n, "glyf");
  *upem = be16(head + 18);
  uint32_t at = be16(head + 50) ? be32(loca + 4 * glyph)
                                : 2u * be16(loca + 2 * glyph);
  const uint8_t *g = glyf + at;
  assert(g + 10 <= d + n);
  *ymin = (int16_t)be16(g + 4);
  *ymax = (int16_t)be16(g + 8);
}
static void ink_rows(const uint32_t *pixels, int w, int h, int *top,
                     int *bottom) {
  *top = h, *bottom = -1;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
      if (pixels[y * w + x] & 0xffffff) {
        if (y < *top)
          *top = y;
        *bottom = y;
      }
}
static void baseline(const char *font_path) {
  FILE *file = fopen(font_path, "rb");
  assert(file);
  static uint8_t data[1 << 20];
  size_t n = fread(data, 1, sizeof(data), file);
  fclose(file);
  assert(n > 64 && n < sizeof(data));
  struct ciuki_font_face *face;
  assert(!ciuki_font_open(font_path, &face));
  static uint32_t pixels[64 * 80];
  struct w32_dib s = test_dib(pixels, 64, 80, 32, 0, 1);
  HDC dc = dc_for(&s);
  HFONT font = w32_gdi_native_font_open(font_path, 12 * 64);
  assert(font && SelectObject(dc, font));
  SetTextColor(dc, RGB(255, 255, 255));
  SetBkMode(dc, TRANSPARENT);
  struct ciuki_font_size_metrics m;
  assert(!ciuki_font_get_size_metrics(face, 12 * 64, &m));
  int ascent = (m.ascent + 63) / 64;
  const char probes[] = {'H', 'x', 'g', 'p'};
  int pinned[4][2];
  for (unsigned i = 0; i < 4; i++) {
    unsigned glyph, upem;
    int ymin, ymax, top, bottom, top2, bottom2;
    assert(!ciuki_font_lookup(face, (unsigned char)probes[i], &glyph));
    outline_box(data, n, glyph, &ymin, &ymax, &upem);
    /* TA_BASELINE at y=40: rows above the baseline are 39, 38, ... */
    memset(pixels, 0, sizeof(pixels));
    SetTextAlign(dc, TA_BASELINE);
    assert(TextOutA(dc, 4, 40, &probes[i], 1));
    ink_rows(pixels, 64, 80, &top, &bottom);
    int want_top = 40 - (ymax * 12 + (int)upem / 2) / (int)upem;
    int want_bottom = 40 - (ymin * 12 + (int)upem / 2) / (int)upem - 1;
    printf("GLYPH %c top=%d bottom=%d outline_top=%d outline_bottom=%d\n",
           probes[i], top, bottom, want_top, want_bottom);
    /* Grid fitting moves edges by at most one pixel (FreeType glyph
     * conventions); a flat bottom on the baseline stays exactly on it. */
    assert(top >= want_top - 1 && top <= want_top + 1);
    assert(bottom >= want_bottom - 1 && bottom <= want_bottom + 1);
    if (!ymin)
      assert(bottom == 39);
    if (ymin < 0)
      assert(bottom >= 40);
    /* TA_TOP at y=4 puts the baseline at 4 + ascent. */
    memset(pixels, 0, sizeof(pixels));
    SetTextAlign(dc, TA_TOP);
    assert(TextOutA(dc, 4, 4, &probes[i], 1));
    ink_rows(pixels, 64, 80, &top2, &bottom2);
    assert(top2 - top == 4 + ascent - 40 && bottom2 - bottom == 4 + ascent - 40);
    pinned[i][0] = top, pinned[i][1] = bottom;
  }
  /* Pinned rows: Liberation Sans Regular 2.1.5, 12 px em, FreeType 2.13.3
   * v35, baseline y=40. */
  static const int expected[4][2] = {{31, 39}, {33, 39}, {33, 41}, {33, 41}};
  assert(!memcmp(pinned, expected, sizeof(expected)));
  assert(!DeleteObject(font));
  ciuki_font_close(face);
  test_reset();
  puts("PASS baseline");
}
static DWORD authored(unsigned x, unsigned y) {
  return (((x * 37 + y * 19) & 255) << 16) | (((x * 13 + y * 43) & 255) << 8) |
         ((x * 61 + y * 7) & 255);
}
static void frames(const char *folder, const char *font_path) {
  uint8_t source_bytes[4096], dest_bytes[4096], pattern_bytes[256];
  struct w32_dib src = test_dib(source_bytes, 17, 11, 32, 5, 1),
                 pattern = test_dib(pattern_bytes, 8, 8, 32, 0, 1);
  for (int y = 0; y < 11; y++)
    for (int x = 0; x < 17; x++)
      w32_dib_put(&src, x, y, authored((unsigned)x, (unsigned)y));
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++)
      w32_dib_put(&pattern, x, y, authored((unsigned)x + 2, (unsigned)y + 5));
  char name[100];
  for (unsigned depth = 16; depth <= 32; depth += 16)
    for (unsigned r = 0; r < 256; r++) {
      memset(dest_bytes, 0xa5, sizeof(dest_bytes));
      struct w32_dib dst = test_dib(dest_bytes, 17, 11, depth, 7, 1);
      for (int y = 0; y < 11; y++)
        for (int x = 0; x < 17; x++)
          w32_dib_put(
              &dst, x, y,
              w32_dib_encode(&dst, authored((unsigned)x + 7, (unsigned)y + 9)));
      assert(w32_dib_blt(&dst, 0, 0, 17, 11, &src, 0, 0, 17, 11, r, 3, &pattern,
                         (POINT){-3, 2}, 0, -1, 0, 0));
      snprintf(name, sizeof(name), depth == 16 ? "rop16-%03u" : "rop-%03u", r);
      test_save(folder, name, &dst);
    }
  unsigned depths[] = {1, 4, 8, 16, 24, 32, 16};
  for (unsigned si = 0; si < 7; si++)
    for (unsigned di = 0; di < 2; di++)
      for (int top = 0; top < 2; top++) {
        memset(source_bytes, 0xc3, sizeof(source_bytes));
        memset(dest_bytes, 0xa5, sizeof(dest_bytes));
        src = test_dib(source_bytes, 17, 11, depths[si], 5, top);
        if (si == 6) {
          src.masks[0] = 0x7c00;
          src.masks[1] = 0x3e0;
        }
        struct w32_dib dst = test_dib(dest_bytes, 17, 11, di ? 32 : 16, 7, 1);
        for (int y = 0; y < 11; y++)
          for (int x = 0; x < 17; x++) {
            DWORD v =
                src.bpp <= 8
                    ? ((unsigned)x * 7 + (unsigned)y * 11) % src.color_count
                    : w32_dib_encode(&src, authored((unsigned)x, (unsigned)y));
            w32_dib_put(&src, x, y, v);
          }
        assert(w32_dib_blt(&dst, 0, 0, 17, 11, &src, 0, 0, 17, 11, 0xcc, 3, 0,
                           (POINT){0}, 0, -1, 0, 0));
        snprintf(name, sizeof(name),
                 si == 6 ? "format555-%u-%u-%d" : "format-%u-%u-%d", src.bpp,
                 dst.bpp, top);
        test_save(folder, name, &dst);
      }
  src = test_dib(source_bytes, 17, 11, 32, 5, 1);
  for (int y = 0; y < 11; y++)
    for (int x = 0; x < 17; x++)
      w32_dib_put(&src, x, y, authored((unsigned)x, (unsigned)y));
  for (unsigned mode = 1; mode <= 4; mode++)
    for (unsigned size = 0; size < 3; size++) {
      int widths[] = {9, 25, 34}, heights[] = {7, 17, 22};
      memset(dest_bytes, 0xa5, sizeof(dest_bytes));
      struct w32_dib dst = test_dib(dest_bytes, (unsigned)widths[size],
                                    (unsigned)heights[size], 32, 7, 1);
      assert(w32_dib_blt(&dst, 0, 0, widths[size], heights[size], &src, 0, 0,
                         17, 11, 0xcc, mode, 0, (POINT){0}, 0, -1, 0, 0));
      snprintf(name, sizeof(name), "stretch-%u-%u", mode, size);
      test_save(folder, name, &dst);
    }
  for (int mode = 1; mode <= 5; mode++) {
    memset(dest_bytes, 0xa5, sizeof(dest_bytes));
    struct w32_dib dst = test_dib(dest_bytes, 32, 24, 32, 7, 1);
    HDC dc = dc_for(&dst);
    HRGN a = CreateEllipticRgn(1, 1, 22, 21), b = CreateRectRgn(10, 3, 30, 17),
         r = CreateRectRgn(0, 0, 0, 0);
    assert(CombineRgn(r, a, b, mode));
    assert(FillRgn(dc, r, GetStockObject(WHITE_BRUSH)));
    snprintf(name, sizeof(name), "region-%d", mode);
    test_save(folder, name, &dst);
    test_reset();
  }
  uint8_t *text_pixels = calloc(1, 160 * 80 * 4);
  assert(text_pixels);
  struct w32_dib dst = test_dib(text_pixels, 160, 80, 32, 0, 1);
  HDC dc = dc_for(&dst);
  HFONT font = w32_gdi_native_font_open(font_path, 12 * 64);
  assert(font);
  SelectObject(dc, font);
  SetTextColor(dc, RGB(230, 190, 50));
  SetBkColor(dc, RGB(20, 40, 80));
  unsigned aligns[] = {0,
                       TA_RIGHT,
                       TA_CENTER,
                       TA_BASELINE,
                       TA_BOTTOM,
                       TA_CENTER | TA_BASELINE,
                       TA_RIGHT | TA_BOTTOM,
                       TA_RIGHT | TA_BASELINE,
                       TA_CENTER | TA_BOTTOM,
                       TA_UPDATECP | TA_BASELINE};
  for (unsigned i = 0; i < sizeof(aligns) / sizeof(aligns[0]); i++) {
    memset(text_pixels, 0, 160 * 80 * 4);
    SetTextAlign(dc, aligns[i]);
    MoveToEx(dc, 80, 40, 0);
    assert(TextOutA(dc, 80, 40, "Ciuki \x80\xe9", 8));
    snprintf(name, sizeof(name), "text-align-%u", aligns[i]);
    test_save(folder, name, &dst);
  }
  test_reset();
  free(text_pixels);
  uint8_t indexes[17 * 11];
  unsigned entries[4] = {10, 11, 249, 12};
  for (unsigned i = 0; i < sizeof(indexes); i++)
    indexes[i] = (uint8_t)entries[i % 4];
  struct w32_dib indexed = test_dib(indexes, 17, 11, 8, 0, 1),
                 rgb = test_dib(dest_bytes, 17, 11, 32, 7, 1);
  HDC indexed_dc = dc_for(&indexed), rgb_dc = dc_for(&rgb);
  w32_gdi_set_desktop(&indexed);
  struct {
    uint16_t version, count;
    PALETTEENTRY colors[4];
  } pal = {0x300,
           4,
           {{1, 2, 3, PC_RESERVED},
            {1, 2, 3, PC_NOCOLLAPSE},
            {255, 0, 0, 0},
            {4, 5, 6, 0}}};
  HPALETTE hp = CreatePalette((LOGPALETTE *)&pal);
  assert(hp && SelectPalette(indexed_dc, hp, 0));
  assert(RealizePalette(indexed_dc) > 0);
  memset(dest_bytes, 0xa5, sizeof(dest_bytes));
  assert(BitBlt(rgb_dc, 0, 0, 17, 11, indexed_dc, 0, 0, SRCCOPY));
  test_save(folder, "palette-realize", &rgb);
  assert(AnimatePalette(hp, 0, 1, (PALETTEENTRY[]){{200, 100, 50, 0}}));
  memset(dest_bytes, 0xa5, sizeof(dest_bytes));
  assert(BitBlt(rgb_dc, 0, 0, 17, 11, indexed_dc, 0, 0, SRCCOPY));
  test_save(folder, "palette-animate", &rgb);
  test_reset();
  puts("PASS frames");
}
static uint64_t nanoseconds(void) {
  struct timespec t;
  assert(!clock_gettime(CLOCK_MONOTONIC, &t));
  return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}
static void benchmark(void) {
  uint8_t *indexed = malloc(640 * 480), *pixels = calloc(1, 640 * 480 * 4),
          *source = calloc(1, 640 * 480 * 4);
  assert(indexed && pixels && source);
  memset(indexed, 42, 640 * 480);
  struct w32_dib dst = test_dib(pixels, 640, 480, 32, 0, 1),
                 src = test_dib(source, 640, 480, 32, 0, 1);
  HDC dc = dc_for(&dst), sdc = dc_for(&src);
  struct info256 info = {.h = {40, 640, -480, 1, 8, 0, 0, 0, 0, 256, 0}};
  for (unsigned i = 0; i < 256; i++)
    info.colors[i] =
        (RGBQUAD){(uint8_t)i, (uint8_t)(i ^ 85), (uint8_t)(255 - i), 0};
  uint64_t start = nanoseconds();
  for (unsigned i = 0; i < 12; i++)
    assert(StretchDIBits(dc, 0, 0, 640, 480, 0, 0, 640, 480, indexed,
                         (BITMAPINFO *)&info, 0, SRCCOPY) == 480);
  printf("COST StretchDIBits-8-to-32 ns/frame=%llu\n",
         (unsigned long long)((nanoseconds() - start) / 12));
  start = nanoseconds();
  for (unsigned i = 0; i < 12; i++)
    assert(BitBlt(dc, 0, 0, 640, 480, sdc, 0, 0, SRCCOPY));
  printf("COST BitBlt-SRCCOPY-32 ns/frame=%llu\n",
         (unsigned long long)((nanoseconds() - start) / 12));
  test_reset();
  free(source);
  free(pixels);
  free(indexed);
}
/* f7 (Quake III Arena): display device capabilities of display DCs, driver
 * pixel formats and device gamma ramps. USER's value-only queries are the
 * weak seams of the host model; they answer only while a case enables them. */
#include <w32/pixelformat.h>
static DWORD q3_display[3], q3_mode[3], q3_masks[3];
static int q3_display_on, q3_mode_on;
void drm_rank_extent(unsigned width, unsigned height);
void drm_rank_extent(unsigned width, unsigned height) {
  q3_display_on = width && height;
  q3_display[0] = width; q3_display[1] = height; q3_display[2] = 32;
}
BOOL W32API w32_user_display_caps(DWORD *out) {
  if (!q3_display_on)
    return 0;
  memcpy(out, q3_display, sizeof(q3_display));
  return 1;
}
BOOL W32API w32_user_display_format(DWORD *out) {
  if (!w32_user_display_caps(out))
    return 0;
  memcpy(out + 3, q3_masks, sizeof(q3_masks));
  return 1;
}
/* fx-hltrain: USER's mode query is never made under GDI's lock (USER's
 * order is USER -> GDI: Half-Life's ChoosePixelFormat deadlocked with the
 * launcher's animation thread on the trial machine). */
extern int gdi_lock_held(void);
static unsigned q3_mode_queries, q3_mode_queries_locked;
BOOL W32API w32_user_display_mode(DWORD *out) {
  q3_mode_queries++;
  if (gdi_lock_held())
    q3_mode_queries_locked++;
  if (!q3_mode_on)
    return 0;
  if (out)
    memcpy(out, q3_mode, sizeof(q3_mode));
  return 1;
}
/* fx-hltrain: the queries USER registers with GDI (w32_gdi_user_display)
 * answer in place of a lookup through the loader. */
static unsigned hltrain_registered_calls;
static BOOL W32API hltrain_registered_format(DWORD *out) {
  hltrain_registered_calls++;
  out[0] = 800, out[1] = 600, out[2] = 16, out[3] = 0xf800, out[4] = 0x7e0, out[5] = 0x1f;
  return 1;
}
static BOOL W32API hltrain_registered_caps(DWORD *out) {
  hltrain_registered_calls++;
  out[0] = 800, out[1] = 600, out[2] = 16;
  return 1;
}
static void demoshield(unsigned depth, int rgb565) {
  /* Runtime USER never calls w32_gdi_set_desktop. The old state test did,
   * hiding CreateDC(DISPLAY)'s rejection of a normal application. */
  q3_display_on = 1;
  q3_display[0] = 1024, q3_display[1] = 768, q3_display[2] = depth;
  q3_masks[0] = depth == 16 ? (rgb565 ? 0xf800 : 0x7c00) : 0xff0000;
  q3_masks[1] = depth == 16 ? (rgb565 ? 0x7e0 : 0x3e0) : 0xff00;
  q3_masks[2] = depth == 16 ? 0x1f : 0xff;
  static const WCHAR display_w[] = {'D','I','S','P','L','A','Y',0};
  extern HDC W32API w32_gdi_display_dc(void);
  extern DWORD W32API SetLayout(HDC, DWORD);
  for (unsigned api = 0; api < 6; api++) {
    HDC display = api == 0 ? CreateDCA("DISPLAY", 0, 0, 0)
        : api == 1 ? CreateDCW(display_w, 0, 0, 0)
        : api == 2 ? CreateDCA("\\\\.\\DISPLAY1", "\\\\.\\DISPLAY1", 0, 0)
        : api == 3 ? CreateICA("DISPLAY", 0, 0, 0)
        : api == 4 ? CreateICW(display_w, 0, 0, 0) : w32_gdi_display_dc();
    assert(display);
    assert(GetObjectType(display) == 3); /* OBJ_DC, never OBJ_MEMDC */
    assert(GetDeviceCaps(display, 8) == 1024 && GetDeviceCaps(display, 10) == 768);
    assert(GetDeviceCaps(display, 12) == (int)depth);
    RECT box;
    assert(GetClipBox(display, &box) == SIMPLEREGION);
    assert(box.left == 0 && box.top == 0 && box.right == 1024 && box.bottom == 768);
    assert(PtVisible(display, 500, 300) && !PtVisible(display, 1024, 300));
    int saved = SaveDC(display);
    assert(saved && IntersectClipRect(display, 10, 20, 700, 500) == SIMPLEREGION);
    assert(GetClipBox(display, &box) == SIMPLEREGION);
    assert(box.left == 10 && box.top == 20 && box.right == 700 && box.bottom == 500);
    assert(RestoreDC(display, saved));
    assert(GetClipBox(display, &box) == SIMPLEREGION && box.right == 1024 && box.bottom == 768);
    saved = SaveDC(display);
    assert(saved && ExcludeClipRect(display, 0, 0, 10, 768) == SIMPLEREGION);
    assert(GetClipBox(display, &box) == SIMPLEREGION && box.left == 10 && box.right == 1024);
    assert(!PtVisible(display, 5, 300) && PtVisible(display, 500, 300));
    assert(RestoreDC(display, saved));
    assert(SetLayout(display, 1) == 0);
    POINT p = {0, 0};
    assert(LPtoDP(display, &p, 1) && p.x == 1023 && p.y == 0);
    assert(GetClipBox(display, &box) == SIMPLEREGION && box.left == 0 && box.right == 1024);
    assert(SetLayout(display, 0) == 1);
    HDC memory = CreateCompatibleDC(display);
    HBITMAP canvas = CreateCompatibleBitmap(display, 4, 2);
    HBITMAP mono = CreateCompatibleBitmap(memory, 4, 2);
    BITMAP bm;
    assert(memory && canvas && mono);
    assert(GetObjectType(memory) == 10);
    assert(GetClipBox(memory, &box) == SIMPLEREGION && box.right == 1 && box.bottom == 1);
    HGDIOBJ original = GetCurrentObject(display, 7);
    assert(!SelectObject(display, canvas) && GetCurrentObject(display, 7) == original);
    assert(GetObjectA(canvas, sizeof(bm), &bm) && bm.bmBitsPixel == depth);
    assert(GetObjectA(mono, sizeof(bm), &bm) && bm.bmBitsPixel == 1);
    HBITMAP empty = CreateCompatibleBitmap(display, 0, 8);
    assert(empty && GetObjectA(empty, sizeof(bm), &bm));
    assert(bm.bmWidth == 1 && bm.bmHeight == 1 && bm.bmBitsPixel == 1 && DeleteObject(empty));
    HGDIOBJ old = SelectObject(memory, canvas);
    assert(old);
    if (depth == 16) {
      /* Intermediate green distinguishes 5:5:5 from 5:6:5; saturated
       * primaries round-trip identically through either layout. */
      uint16_t raw[8] = {0};
      extern LONG W32API GetBitmapBits(HBITMAP, LONG, void *);
      SetPixel(memory, 0, 0, RGB(0,128,0));
      assert(GetPixel(memory, 0, 0) == RGB(0,rgb565 ? 130 : 132,0));
      assert(GetBitmapBits(canvas, sizeof(raw), raw) == sizeof(raw));
      assert(raw[0] == (rgb565 ? 0x400 : 0x200));
      HBITMAP copy = CreateCompatibleBitmap(memory, 4, 2);
      assert(copy && SelectObject(memory, copy) == canvas);
      SetPixel(memory, 0, 0, RGB(0,128,0));
      assert(GetBitmapBits(copy, sizeof(raw), raw) == sizeof(raw));
      assert(raw[0] == (rgb565 ? 0x400 : 0x200));
      assert(SelectObject(memory, canvas) == copy && DeleteObject(copy));
      /* Refresh after a mode switch even inside GetDeviceCaps' cache
       * interval. Already-created bitmaps retain their original format. */
      q3_masks[0] = rgb565 ? 0x7c00 : 0xf800;
      q3_masks[1] = rgb565 ? 0x3e0 : 0x7e0;
      copy = CreateCompatibleBitmap(display, 4, 2);
      assert(copy && SelectObject(memory, copy) == canvas);
      SetPixel(memory, 0, 0, RGB(0,128,0));
      assert(GetBitmapBits(copy, sizeof(raw), raw) == sizeof(raw));
      assert(raw[0] == (rgb565 ? 0x200 : 0x400));
      assert(SelectObject(memory, canvas) == copy && DeleteObject(copy));
      q3_masks[0] = rgb565 ? 0xf800 : 0x7c00;
      q3_masks[1] = rgb565 ? 0x7e0 : 0x3e0;
    }
    struct {
      BITMAPINFOHEADER header;
      RGBQUAD colors[2];
    } info = {{40, 4, 2, 1, 8, BI_RGB, 8, 0, 0, 2, 0},
              {{0,0,255,0}, {0,255,0,0}}};
    uint8_t bits[8] = {0,1,0,1, 1,0,1,0};
    HBITMAP image = CreateDIBitmap(display, &info.header, CBM_INIT, bits,
                                   (BITMAPINFO *)&info, DIB_RGB_COLORS);
    assert(image && GetObjectA(image, sizeof(bm), &bm) && bm.bmBitsPixel == depth);
    HDC image_dc = CreateCompatibleDC(display);
    assert(image_dc);
    HGDIOBJ image_old = SelectObject(image_dc, image);
    assert(image_old && BitBlt(memory, 0, 0, 4, 2, image_dc, 0, 0, SRCCOPY));
    assert(GetPixel(memory, 0, 0) == RGB(0,255,0) && GetPixel(memory, 1, 0) == RGB(255,0,0));
    assert(SelectObject(image_dc, image_old) == image);
    assert(DeleteObject(image) && DeleteDC(image_dc));
    assert(StretchDIBits(memory, 0, 0, 4, 2, 0, 0, 4, 2, bits,
                         (BITMAPINFO *)&info, DIB_RGB_COLORS, SRCCOPY) == 2);
    uint32_t pixels[8] = {0};
    struct w32_dib surface = test_dib(pixels, 4, 2, 32, 0, 1);
    HDC window = dc_for(&surface);
    assert(BitBlt(window, 0, 0, 4, 2, memory, 0, 0, SRCCOPY));
    for (unsigned i = 0; i < 8; i++)
      assert(pixels[i] == ((i % 4 + i / 4) % 2 ? 0xff0000u : 0x00ff00u));
    assert(SelectObject(memory, old) == canvas);
    assert(DeleteObject(canvas) && DeleteObject(mono));
    assert(DeleteDC(memory) && DeleteDC(display) && DeleteDC(window));
    test_reset();
  }
  /* Refusal is recoverable and leaves no object behind. */
  test_fail_after = 0;
  assert(!CreateDCA("DISPLAY", 0, 0, 0));
  test_fail_after = -1;
  test_reset();
  q3_display_on = 0;
  puts("PASS demoshield DISPLAY DC without desktop DIB, compatible canvas and exact indexed pixels, A/W/device name and OOM");
}
static void quake3(void) {
  /* Screen DC of GetDC(NULL) is a memory DC: before the fix it reported its
   * 1x1 monochrome default bitmap (Quake III then asked "Low Desktop Color
   * Depth" and used 1x1 as the desktop size). */
  HDC screen = CreateCompatibleDC(0);
  assert(screen);
  assert(GetDeviceCaps(screen, 12) == 1 && GetDeviceCaps(screen, 8) == 1);
  q3_display_on = 1;
  q3_display[0] = 1024, q3_display[1] = 768, q3_display[2] = 32;
  /* (a failed query is never cached) */
  assert(GetDeviceCaps(screen, 12) == 32);   /* BITSPIXEL */
  assert(GetDeviceCaps(screen, 8) == 1024);  /* HORZRES */
  assert(GetDeviceCaps(screen, 10) == 768);  /* VERTRES */
  assert(GetDeviceCaps(screen, 24) == -1);   /* NUMCOLORS, direct colour */
  assert(GetDeviceCaps(screen, 2) == 1);     /* TECHNOLOGY: DT_RASDISPLAY */
  {
    /* fx-hlrun: USER's screen DC (w32_gdi_display_dc) stands for the display:
     * bitmaps compatible with it take the display format, while a memory
     * DC's default 1x1 bitmap still makes monochrome ones; CreateDIBitmap on
     * the screen DC keeps the DIB's colours, without a DC it is monochrome
     * (Microsoft CreateCompatibleBitmap; Wine 10.0 win32u/bitmap.c,
     * gdi32/dib.c CreateDIBitmap). InstallShield 5 built its dialog images
     * on GetDC(NULL) and showed them black and white before. */
    extern HDC W32API w32_gdi_display_dc(void);
    HDC display = w32_gdi_display_dc(), memory = CreateCompatibleDC(display);
    assert(display && memory && GetDeviceCaps(display, 12) == 32);
    HBITMAP colour = CreateCompatibleBitmap(display, 4, 4), mono = CreateCompatibleBitmap(memory, 4, 4);
    BITMAP a, b;
    assert(GetObjectA(colour, sizeof(a), &a) && GetObjectA(mono, sizeof(b), &b));
    assert(a.bmBitsPixel == 32 && a.bmWidth == 4 && b.bmBitsPixel == 1);
    BITMAPINFOHEADER bih = {40, 2, 1, 1, 24, BI_RGB, 0, 0, 0, 0, 0};
    uint8_t rgb[8] = {0x30, 0x20, 0x10, 0x60, 0x50, 0x40, 0, 0};
    HBITMAP picture = CreateDIBitmap(display, &bih, CBM_INIT, rgb, (BITMAPINFO *)&bih, DIB_RGB_COLORS);
    HBITMAP none = CreateDIBitmap(0, &bih, 0, 0, 0, 0);
    assert(picture && none && GetObjectA(none, sizeof(b), &b) && b.bmBitsPixel == 1);
    HGDIOBJ old = SelectObject(memory, picture);
    assert(old && GetPixel(memory, 0, 0) == RGB(0x10, 0x20, 0x30) && GetPixel(memory, 1, 0) == RGB(0x40, 0x50, 0x60));
    assert(SelectObject(memory, old) == picture);
    assert(DeleteObject(picture) && DeleteObject(none) && DeleteObject(colour) && DeleteObject(mono));
    assert(DeleteDC(memory) && DeleteDC(display));
  }
  uint32_t pixels[16 * 8] = {0};
  struct w32_dib surface = test_dib(pixels, 16, 8, 32, 0, 1);
  HDC window = dc_for(&surface);
  assert(GetDeviceCaps(window, 8) == 1024 && GetDeviceCaps(window, 12) == 32);
  {
    /* fx-hlrun: the transparent blit of an animation control (Wine 10.0
     * comctl32 animate.c ANIMATE_TransparentBlt, ACS_TRANSPARENT): a colour
     * to monochrome BitBlt sets 1 where the source matches its background
     * colour; monochrome to colour takes the destination's text colour for
     * 0 and background colour for 1 (Microsoft BitBlt, "Remarks";
     * SetBkColor). Half-Life's launcher plays media/logo.avi this way. */
    const COLORREF clear = RGB(0x10, 0x10, 0x10), brush_colour = RGB(0x3f, 0x3f, 0x3f);
    HDC source = CreateCompatibleDC(window), target = CreateCompatibleDC(window), mask_dc = CreateCompatibleDC(window);
    HBITMAP sb = CreateCompatibleBitmap(window, 4, 1), tb = CreateCompatibleBitmap(window, 4, 1),
            mb = CreateBitmap(4, 1, 1, 1, 0);
    assert(SelectObject(source, sb) && SelectObject(target, tb) && SelectObject(mask_dc, mb));
    SetPixel(source, 0, 0, clear);
    SetPixel(source, 1, 0, RGB(200, 0, 0));
    SetPixel(source, 2, 0, clear);
    SetPixel(source, 3, 0, RGB(0, 200, 0));
    RECT all = {0, 0, 4, 1};
    HBRUSH fill_brush = CreateSolidBrush(brush_colour);
    FillRect(target, &all, fill_brush);
    SetBkColor(source, GetPixel(source, 0, 0));
    assert(BitBlt(mask_dc, 0, 0, 4, 1, source, 0, 0, SRCCOPY));
    assert(GetPixel(mask_dc, 0, 0) == RGB(255, 255, 255) && GetPixel(mask_dc, 1, 0) == 0);
    SetBkColor(source, 0);
    SetTextColor(source, RGB(255, 255, 255));
    assert(BitBlt(source, 0, 0, 4, 1, mask_dc, 0, 0, SRCAND));
    SetBkColor(target, RGB(255, 255, 255));
    SetTextColor(target, 0);
    assert(BitBlt(target, 0, 0, 4, 1, mask_dc, 0, 0, SRCAND));
    assert(BitBlt(target, 0, 0, 4, 1, source, 0, 0, SRCPAINT));
    assert(GetPixel(target, 0, 0) == brush_colour && GetPixel(target, 1, 0) == RGB(200, 0, 0) &&
           GetPixel(target, 2, 0) == brush_colour && GetPixel(target, 3, 0) == RGB(0, 200, 0));
    assert(DeleteDC(source) && DeleteDC(target) && DeleteDC(mask_dc));
    assert(DeleteObject(sb) && DeleteObject(tb) && DeleteObject(mb) && DeleteObject(fill_brush));
  }
  /* Driver formats (ten since f7-08: XRGB/RGB565 pairs with D16/S0 double
   * and single buffered, then D24/S0, D16/S8, D24/S8): never
   * PFD_GENERIC_FORMAT, depth of at least 15 bits (Quake III GLW_ChoosePFD
   * keeps them and takes format 9 for its 32/24/8 request). */
  PIXELFORMATDESCRIPTOR pfd;
  /* fx-intelops round 6 (R5-2): 11-16 are the single-buffered twins of 5-10. */
  assert(DescribePixelFormat(window, 0, 0, NULL) == 16);
  assert(DescribePixelFormat(window, -1, 0, NULL) == 16);
  assert(DescribePixelFormat(window, 17, 1, NULL) == 16);
  assert(DescribePixelFormat(0, 0, 0, NULL) == 0);
  assert(DescribePixelFormat(window, 0, 40, &pfd) == 0);
  assert(DescribePixelFormat(window, 17, 40, &pfd) == 0);
  assert(DescribePixelFormat(window, 1, 40, &pfd) == 16);
  for (int n = 1; n <= 16; n++) {
    int m = n > 10 ? n - 6 : n;
    assert(DescribePixelFormat(window, n, 40, &pfd) == 16);
    assert(!(pfd.dwFlags & PFD_GENERIC_FORMAT) && pfd.iPixelType == PFD_TYPE_RGBA);
    assert(pfd.cDepthBits >= 15 && (pfd.dwFlags & PFD_SUPPORT_OPENGL));
    assert(!!(pfd.dwFlags & PFD_DOUBLEBUFFER) == (n != 3 && n != 4 && n <= 10));
    assert(pfd.cColorBits == (n & 1 ? 32 : 16) && pfd.cStencilBits == (m >= 7 ? 8 : 0));
  }
  PIXELFORMATDESCRIPTOR want = {.nSize = 40, .nVersion = 1, .iPixelType = PFD_TYPE_RGBA,
                                .dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
                                .cColorBits = 32, .cDepthBits = 24, .cStencilBits = 8};
  assert(ChoosePixelFormat(window, &want) == 9);
  /* Gamma ramps: no presenter, or no full-screen mode, means no device ramp
   * (FALSE, the program keeps its software gamma). */
  uint16_t ramp[3][256], set[3][256], copy[768];
  assert(!GetDeviceGammaRamp(screen, ramp) && !SetDeviceGammaRamp(screen, ramp));
  assert(w32_gdi_gamma_presenter(1) == 1);
  assert(!GetDeviceGammaRamp(screen, ramp));
  q3_mode_on = 1;
  q3_mode[0] = 640, q3_mode[1] = 480, q3_mode[2] = 32;
  assert(!GetDeviceGammaRamp(screen, 0) && !GetDeviceGammaRamp(0, ramp));
  assert(w32_gdi_gamma(copy) == 0);
  assert(GetDeviceGammaRamp(screen, ramp));
  for (unsigned c = 0; c < 3; c++)
    for (unsigned i = 0; i < 256; i++) {
      assert(ramp[c][i] == i * 257u);
      set[c][i] = (uint16_t)(i * 200u + c);
    }
  assert(SetDeviceGammaRamp(window, set));
  assert(w32_gdi_gamma(copy) == 1 && !memcmp(copy, set, sizeof(set)));
  assert(GetDeviceGammaRamp(screen, ramp) && !memcmp(ramp, set, sizeof(set)));
  assert(SetDeviceGammaRamp(screen, set) && w32_gdi_gamma(0) == 2);
  assert(w32_gdi_gamma_presenter(0) == 0);
  assert(!GetDeviceGammaRamp(screen, ramp) && !SetDeviceGammaRamp(screen, set));
  q3_mode_on = 0;
  assert(q3_mode_queries >= 4 && !q3_mode_queries_locked);
  {
    extern void W32API w32_gdi_user_display(BOOL(W32API *)(DWORD *), BOOL(W32API *)(DWORD *));
    extern HDC W32API w32_gdi_display_dc(void);
    HDC display = w32_gdi_display_dc();
    BITMAP info;
    q3_display_on = 1;
    q3_display[0] = 1024, q3_display[1] = 768, q3_display[2] = 32;
    HBITMAP before = CreateCompatibleBitmap(display, 4, 4);
    assert(before && GetObjectA(before, sizeof(info), &info) && info.bmBitsPixel == 32);
    w32_gdi_user_display(hltrain_registered_caps, hltrain_registered_format);
    HBITMAP registered = CreateCompatibleBitmap(display, 4, 4);
    assert(registered && GetObjectA(registered, sizeof(info), &info) && info.bmBitsPixel == 16 && hltrain_registered_calls);
    w32_gdi_user_display(0, 0);
    HBITMAP after = CreateCompatibleBitmap(display, 4, 4);
    assert(after && GetObjectA(after, sizeof(info), &info) && info.bmBitsPixel == 32);
    assert(DeleteObject(before) && DeleteObject(registered) && DeleteObject(after));
    q3_display_on = 0;
  }
  DeleteDC(window);
  DeleteDC(screen);
  puts("PASS quake3 display caps, driver pixel formats, device gamma ramps");
  puts("PASS fx-hltrain GDI: ChoosePixelFormat, DescribePixelFormat and the device gamma ramps ask USER for the full-screen mode before GDI's lock; "
       "the display queries USER registers answer without a loader lookup");
}
extern HGDIOBJ W32API CreateMetaFileA(const char *);
extern HGDIOBJ W32API CloseMetaFile(HDC);
extern BOOL W32API DeleteMetaFile(HGDIOBJ);
extern BOOL W32API DeleteEnhMetaFile(HGDIOBJ);
extern BOOL W32API PlayEnhMetaFile(HDC,HGDIOBJ,const RECT *);
extern DWORD W32API GetEnhMetaFileBits(HGDIOBJ,DWORD,void *);
static int W32API enum_play(HDC dc,HGDIOBJ *handles,const void *record,int count,intptr_t user) {
  (*(unsigned *)user)++;
  return PlayMetaFileRecord(dc,handles,record,(unsigned)count);
}
/* fx-intelops round 6 (lead decision R5-2): drm_rank_test.c. */
extern void drm_rank(void);
extern HGDIOBJ W32API SetEnhMetaFileBits(DWORD, const uint8_t *);
extern HGDIOBJ W32API SetMetaFileBitsEx(DWORD, const uint8_t *);
extern BOOL W32API PlayMetaFile(HDC, HGDIOBJ);
static void metafile_units(void) {
  uint32_t pixels[104 * 106];
  struct w32_dib surface = test_dib(pixels, 104, 106, 32, 0, 1);
  HDC dc = dc_for(&surface);
  /* Units per inch from SetMapMode, independent of the EMF mapper's divisors.
   * Match the native player's half-inch red square on a white background. */
  const unsigned units[] = {254, 2540, 100, 1000, 1440};
  for (unsigned k = 0; k < sizeof(units) / sizeof(*units); k++) {
    unsigned mode = MM_LOMETRIC + k, unit = units[k], org = unit / 10;
    struct mf_fixture emf = {.n = 88, .records = 1}, wmf = {.n = 18};
    mf32(emf.b, 1); mf32(emf.b + 4, 88);
    mf32(emf.b + 16, 95); mf32(emf.b + 20, 95);
    mf32(emf.b + 32, 2540); mf32(emf.b + 36, 2540);
    mf32(emf.b + 40, 0x464d4520); mf32(emf.b + 44, 0x10000);
    mf16(emf.b + 56, 2);
    mf32(emf.b + 72, 960); mf32(emf.b + 76, 960);
    mf32(emf.b + 80, 254); mf32(emf.b + 84, 254);
    MF_E(&emf, 17, mode); MF_E(&emf, 10, org, org);
    MF_E(&emf, 12, 0, 96);
    MF_E(&emf, 39, 1, 0, 255, 0); /* red brush */
    MF_E(&emf, 37, 1); MF_E(&emf, 37, 0x80000008); /* null pen */
    MF_E(&emf, 43, org, org + unit / 2, org + unit / 2, org + unit);
    MF_E(&emf, 14, 0, 0, 20);
    mf32(emf.b + 48, emf.n); mf32(emf.b + 52, emf.records);

    mf16(wmf.b, 1); mf16(wmf.b + 2, 9); mf16(wmf.b + 4, 0x300);
    mf16(wmf.b + 10, 2); mf32(wmf.b + 12, 8);
    MF_W(&wmf, 0x0103, mode); MF_W(&wmf, 0x020b, org, org);
    MF_W(&wmf, 0x020d, 96, 0);
    MF_W(&wmf, 0x02fc, 0, 255, 0, 0); /* red brush */
    MF_W(&wmf, 0x012d, 0);
    MF_W(&wmf, 0x02fa, PS_NULL, 0, 0, 0, 0); /* null pen */
    MF_W(&wmf, 0x012d, 1);
    MF_W(&wmf, 0x041b, org + unit, org + unit / 2, org + unit / 2, org);
    mf_w(&wmf, 0, NULL, 0); mf32(wmf.b + 6, wmf.n / 2);

    for (unsigned enhanced = 0; enhanced < 2; enhanced++) {
      for (unsigned i = 0; i < sizeof(pixels) / sizeof(*pixels); i++)
        pixels[i] = 0xffffff;
      HGDIOBJ meta = enhanced ? SetEnhMetaFileBits(emf.n, emf.b)
                             : SetMetaFileBitsEx(wmf.n, wmf.b);
      assert(meta);
      RECT frame = {3, 5, 99, 101};
      assert(enhanced ? PlayEnhMetaFile(dc, meta, &frame) : PlayMetaFile(dc, meta));
      unsigned left = enhanced ? 3 : 0, top = enhanced ? 5 : 0;
      for (unsigned y = 0; y < 106; y++)
        for (unsigned x = 0; x < 104; x++) {
          uint32_t expected = x >= left && x < left + 48 &&
                              y >= top && y < top + 48 ? 0xff0000 : 0xffffff;
          if (pixels[y * 104 + x] != expected)
            fprintf(stderr, "%s mode %u pixel (%u,%u): %06x != %06x\n",
                    enhanced ? "EMF" : "WMF", mode, x, y,
                    pixels[y * 104 + x], expected);
          assert(pixels[y * 104 + x] == expected);
        }
      assert(enhanced ? DeleteEnhMetaFile(meta) : DeleteMetaFile(meta));
    }
  }
  assert(DeleteDC(dc));
  test_reset();
  puts("PASS WMF/EMF physical sizes for all five fixed mapping modes");
}
static void utility_paths(void) {
  uint32_t pixels[32*24]={0};
  struct w32_dib surface=test_dib(pixels,32,24,32,0,1);HDC dc=dc_for(&surface);
  HBRUSH brush=CreateSolidBrush(RGB(250,10,20));HGDIOBJ old=SelectObject(dc,brush);
  assert(!EndPath(dc));
  assert(BeginPath(dc));assert(MoveToEx(dc,2,2,0));assert(LineTo(dc,16,2));
  assert(LineTo(dc,2,16));assert(CloseFigure(dc));assert(EndPath(dc));
  for(unsigned i=0;i<32*24;i++) assert(!pixels[i]);
  POINT points[8];uint8_t types[8];assert(GetPath(dc,points,types,8)==3);
  assert(points[0].x==2 && types[0]==6 && types[2]==3);
  assert(FillPath(dc));assert(GetPixel(dc,4,4)==RGB(250,10,20));
  assert(GetPixel(dc,20,20)==0);assert(GetPath(dc,0,0,0)==-1);
  assert(BeginPath(dc));MoveToEx(dc,1,1,0);LineTo(dc,7,7);
  int saved_path=SaveDC(dc);assert(saved_path && EndPath(dc) && AbortPath(dc));
  assert(RestoreDC(dc,saved_path) && EndPath(dc) && GetPath(dc,0,0,0)==2);
  saved_path=SaveDC(dc);assert(saved_path && BeginPath(dc));
  assert(RestoreDC(dc,saved_path) && GetPath(dc,0,0,0)==2 && AbortPath(dc));
  assert(BeginPath(dc));assert(Rectangle(dc,1,1,6,6));assert(EndPath(dc));
  assert(SetViewportOrgEx(dc,10,0,0));
  HRGN region=PathToRegion(dc);assert(region && PtInRegion(region,2,2) && !PtInRegion(region,12,2));
  DeleteObject(region);SetViewportOrgEx(dc,0,0,0);
  POINT curve[4]={{1,20},{4,10},{16,10},{20,20}};
  assert(BeginPath(dc) && PolyBezier(dc,curve,4) && EndPath(dc));
  assert(GetPath(dc,points,types,8)==4 && types[1]==4);
  assert(FlattenPath(dc) && GetPath(dc,0,0,0)==33 && StrokePath(dc));
  assert(BeginPath(dc) && Rectangle(dc,10,4,20,12) && EndPath(dc));
  assert(SelectClipPath(dc,RGN_COPY));
  assert(PatBlt(dc,0,0,32,24,PATCOPY));
  assert(GetPixel(dc,12,8)==RGB(250,10,20));SelectClipRgn(dc,0);
  assert(BeginPath(dc));MoveToEx(dc,10,5,0);LineTo(dc,10,18);assert(EndPath(dc));
  HPEN pen=CreatePen(PS_SOLID,4,0);HGDIOBJ oldpen=SelectObject(dc,pen);
  assert(WidenPath(dc));region=PathToRegion(dc);assert(region && PtInRegion(region,10,10) && PtInRegion(region,10,5) && PtInRegion(region,10,6));
  assert(!PtInRegion(region,20,10));DeleteObject(region);SelectObject(dc,oldpen);DeleteObject(pen);
  HDC meta=CreateEnhMetaFileA(dc,0,0,"CiukiOS\0Paths\0\0");assert(meta);
  SelectObject(meta,brush);Rectangle(meta,2,2,16,16);
  const uint8_t comment[3]={7,8,9};assert(GdiComment(meta,3,comment));
  HGDIOBJ emf=CloseEnhMetaFile(meta);assert(emf);
  DWORD size=GetEnhMetaFileBits(emf,0,0);uint8_t *bits=malloc(size);
  assert(size>100 && GetEnhMetaFileBits(emf,size,bits)==size);
  assert(w32_u32(bits+48)==size);free(bits);
  memset(pixels,0,sizeof(pixels));RECT frame={0,0,96,96};
  assert(PlayEnhMetaFile(dc,emf,&frame));assert(GetPixel(dc,4,4)==RGB(250,10,20));
  assert(DeleteEnhMetaFile(emf));
  meta=CreateMetaFileA(0);assert(meta);SelectObject(meta,brush);Rectangle(meta,3,3,12,12);
  HGDIOBJ wmf=CloseMetaFile(meta);assert(wmf);
  memset(pixels,0,sizeof(pixels));unsigned records=0;
  assert(EnumMetaFile(dc,wmf,enum_play,(intptr_t)&records));assert(records>=3);
  assert(GetPixel(dc,5,5)==RGB(250,10,20));SelectObject(dc,old);assert(DeleteMetaFile(wmf));
  DeleteObject(brush);DeleteDC(dc);w32_gdi_process_exit();
  puts("PASS utility path pixels, mapping, flattening, clips, widening, EMF and WMF callbacks");
}
/* Review regressions: holes are write coverage, not palette index zero. */
static void rle_review(int bands) {
  uint32_t pixels[12];
  struct w32_dib surface=test_dib(pixels,6,2,32,0,1);
  HDC dc=dc_for(&surface);
  struct { BITMAPINFOHEADER header; DWORD palette[2]; } input={
      .header={.biSize=40,.biWidth=3,.biHeight=2,.biPlanes=1,.biClrUsed=2},
      .palette={0,0xff0000}};
  const BITMAPINFO *info=(const BITMAPINFO *)&input;
  for (unsigned depth=4;depth<=8;depth+=4) {
    input.header.biBitCount=depth;
    input.header.biCompression=depth==4 ? 2 : 1; /* BI_RLE4 : BI_RLE8 */
    unsigned red=depth==4 ? 0x11 : 1;
    /* Delta leaves the middle pixel; short EOL leaves two pixels; early
     * EOB leaves the rest of that row and the next row. Explicit zero is
     * deliberately written too, to distinguish black from an absent run. */
    const uint8_t streams[][14]={
      {1,red,0,2,1,0,1,red,0,0,3,red,0,1},
      {1,red,0,0,3,red,0,1},
      {1,red,0,1},
      {1,0,0,1},
      {3,red,0,0,3,0,0,1},
      {1,red,0,2,1,1,1,red,0,1}};
    const unsigned lengths[]={14,8,4,4,8,10};
    const uint32_t expected[][6]={
      {0xff0000,0xff0000,0xff0000,0xff0000,0x00ff00,0xff0000},
      {0xff0000,0xff0000,0xff0000,0xff0000,0x00ff00,0x00ff00},
      {0x00ff00,0x00ff00,0x00ff00,0xff0000,0x00ff00,0x00ff00},
      {0x00ff00,0x00ff00,0x00ff00,0,0x00ff00,0x00ff00},
      {0,0,0,0xff0000,0xff0000,0xff0000},
      {0x00ff00,0x00ff00,0xff0000,0xff0000,0x00ff00,0x00ff00}};
    for (unsigned which=0;which<6;which++) {
      if (bands ? which!=4 : which==4) continue;
      input.header.biSizeImage=lengths[which];
      for (unsigned api=0;api<(bands ? 2u : 3u);api++)
      for (unsigned trial=0;trial<(bands ? 3u : 1u);trial++) {
        unsigned start=bands ? (trial==2 ? ~0u : 1) : 0;
        unsigned lines=bands ? (trial==1 ? 99 : 1) : 2;
        for (unsigned i=0;i<12;i++) pixels[i]=0x00ff00;
        void *raw; BITMAPINFO dest={.bmiHeader={.biSize=40,.biWidth=3,.biHeight=-2,
            .biPlanes=1,.biBitCount=32}};
        HBITMAP bitmap=CreateDIBSection(dc,&dest,0,&raw,0,0); assert(bitmap);
        for (unsigned i=0;i<6;i++) ((uint32_t *)raw)[i]=0x00ff00;
        int count=api==0 ? SetDIBits(dc,bitmap,start,lines,streams[which],info,0)
            : api==1 ? SetDIBitsToDevice(dc,0,0,3,2,0,0,start,lines,streams[which],info,0)
            : StretchDIBits(dc,0,0,3,2,0,0,3,2,streams[which],info,0,SRCCOPY);
        assert(count==2);
        for (unsigned y=0;y<2;y++) for (unsigned x=0;x<3;x++)
          assert((api==0 ? ((uint32_t *)raw)[y*3+x] : pixels[y*6+x])==expected[which][y*3+x]);
        if (bands) {
          /* Zero scan count remains a no-op even with a compressed source. */
          assert(!SetDIBits(dc,bitmap,1,0,streams[which],info,0));
          assert(!SetDIBitsToDevice(dc,0,0,3,2,0,0,1,0,streams[which],info,0));
          for (unsigned y=0;y<2;y++) for (unsigned x=0;x<3;x++)
            assert((api==0 ? ((uint32_t *)raw)[y*3+x] : pixels[y*6+x])==expected[which][y*3+x]);
        }
        /* Every compressed input API validates before writing, and releases
         * temporary pixels/coverage both on malformed data and allocation failure. */
        for (unsigned failure=0;failure<2;failure++) {
          for (unsigned i=0;i<12;i++) pixels[i]=0x00ff00;
          for (unsigned i=0;i<6;i++) ((uint32_t *)raw)[i]=0x00ff00;
          long before=test_bytes;
          if (failure) test_fail_after=0;
          else input.header.biSizeImage=lengths[which]-1;
          assert(!(api==0 ? SetDIBits(dc,bitmap,start,lines,streams[which],info,0)
              : api==1 ? SetDIBitsToDevice(dc,0,0,3,2,0,0,start,lines,streams[which],info,0)
              : StretchDIBits(dc,0,0,3,2,0,0,3,2,streams[which],info,0,SRCCOPY)));
          test_fail_after=-1; input.header.biSizeImage=lengths[which];
          assert(test_bytes==before);
          for (unsigned i=0;i<12;i++) assert(pixels[i]==0x00ff00);
          for (unsigned i=0;i<6;i++) assert(((uint32_t *)raw)[i]==0x00ff00);
        }
        assert(DeleteObject(bitmap));
      }
    }
    if (!bands) {
      input.header.biSizeImage=lengths[0];
      SetStretchBltMode(dc,COLORONCOLOR);
      for (unsigned i=0;i<12;i++) pixels[i]=0x00ff00;
      assert(StretchDIBits(dc,0,0,6,2,0,0,3,2,streams[0],info,0,SRCCOPY)==2);
      for (unsigned y=0;y<2;y++) for (unsigned x=0;x<6;x++)
        assert(pixels[y*6+x]==expected[0][y*3+x/2]);
      for (unsigned i=0;i<12;i++) pixels[i]=0x00ff00;
      assert(IntersectClipRect(dc,1,0,3,2));
      assert(StretchDIBits(dc,0,0,3,2,0,0,3,2,streams[0],info,0,SRCINVERT)==2);
      const uint32_t xor_expected[]={0x00ff00,0xffff00,0xffff00,0x00ff00,0x00ff00,0xffff00};
      for (unsigned y=0;y<2;y++) for (unsigned x=0;x<3;x++)
        assert(pixels[y*6+x]==xor_expected[y*3+x]);
      assert(SelectClipRgn(dc,0));
      /* Source-independent ROPs still respect the RLE write coverage. */
      for (unsigned i=0;i<12;i++) pixels[i]=0x00ff00;
      assert(StretchDIBits(dc,0,0,3,2,0,0,3,2,streams[0],info,0,DSTINVERT)==2);
      const uint32_t inverted[]={0xff00ff,0xff00ff,0xff00ff,0xff00ff,0x00ff00,0xff00ff};
      for (unsigned y=0;y<2;y++) for (unsigned x=0;x<3;x++)
        assert(pixels[y*6+x]==inverted[y*3+x]);
    } else {
      /* Whole-image return count and top alignment do not depend on the
       * destination bitmap height or its storage orientation. */
      input.header.biSizeImage=lengths[4];
      for (int h=1;h<=3;h+=2) for (unsigned top_down=0;top_down<2;top_down++) {
        void *raw; BITMAPINFO dest={.bmiHeader={.biSize=40,.biWidth=3,
            .biHeight=top_down ? -h : h,.biPlanes=1,.biBitCount=32}};
        HBITMAP bitmap=CreateDIBSection(dc,&dest,0,&raw,0,0); assert(bitmap);
        for (int i=0;i<h*3;i++) ((uint32_t *)raw)[i]=0x00ff00;
        assert(SetDIBits(dc,bitmap,1,1,streams[4],info,0)==2);
        for (int y=0;y<h;y++) for (unsigned x=0;x<3;x++)
          assert(((uint32_t *)raw)[(top_down ? y : h-1-y)*3+x]==
              (y==0 ? 0 : y==1 ? 0xff0000 : 0x00ff00));
        assert(DeleteObject(bitmap));
      }
      for (unsigned i=0;i<12;i++) pixels[i]=0x00ff00;
      assert(SetDIBitsToDevice(dc,0,0,3,1,0,0,1,1,streams[4],info,0)==2);
      for (unsigned i=0;i<12;i++) assert(pixels[i]==(i<3 ? 0xff0000u : 0x00ff00u));
    }
  }
  assert(DeleteDC(dc)); test_reset();
  puts(bands ? "PASS RLE scan-band arguments ignored" : "PASS RLE skips preserve destination");
}
static void legacy_dib(void) {
  uint32_t pixels[21]={0}; struct w32_dib surface=test_dib(pixels,7,3,32,0,1);
  HDC dc=dc_for(&surface);
  for (unsigned kind=0;kind<8;kind++) {
    struct legacy_fixture f=legacy_fixture(kind);
    const BITMAPINFO *info=(const BITMAPINFO *)f.data;
    const void *bits=f.data+f.offset;
    memset(pixels,0,sizeof(pixels));
    assert(StretchDIBits(dc,0,0,f.width,f.height,0,0,f.width,f.height,bits,info,0,SRCCOPY)==(int)f.height);
    for (unsigned y=0;y<f.height;y++) for (unsigned x=0;x<f.width;x++)
      assert((pixels[y*7+x]&0xffffff)==f.rgb[y*f.width+x]);
    if (kind!=5) {
      unsigned colors=kind==0 ? 16 : kind==3 ? 2 : kind==4 ? 256 : 4;
      struct { uint16_t version,count; PALETTEENTRY entry[256]; } logical={.version=0x300,.count=256};
      logical.entry[2].peRed=255; logical.entry[1].peGreen=255; logical.entry[0].peBlue=255;
      HPALETTE pal=CreatePalette((const LOGPALETTE *)&logical); assert(pal);
      HPALETTE old=SelectPalette(dc,pal,0);
      uint8_t indexed[124+512]={0}; unsigned header=kind==0 || kind==3 || kind==4 ? 12 : 40;
      memcpy(indexed,f.data,header);
      for (unsigned i=0;i<colors;i++) fixture16(indexed+header+i*2,i<4 ? 3-i : 3);
      memset(pixels,0,sizeof(pixels));
      assert(StretchDIBits(dc,0,0,f.width,f.height,0,0,f.width,f.height,bits,(const BITMAPINFO *)indexed,1,SRCCOPY)==(int)f.height);
      for (unsigned y=0;y<f.height;y++) for (unsigned x=0;x<f.width;x++)
        assert((pixels[y*7+x]&0xffffff)==f.rgb[y*f.width+x]);
      SelectPalette(dc,old,0); assert(DeleteObject(pal));
    }
    memset(pixels,0,sizeof(pixels));
    assert(SetDIBitsToDevice(dc,0,0,f.width,f.height,0,0,0,f.height,bits,info,0)==(int)f.height);
    for (unsigned y=0;y<f.height;y++) for (unsigned x=0;x<f.width;x++)
      assert((pixels[y*7+x]&0xffffff)==f.rgb[y*f.width+x]);
    HBITMAP bitmap=CreateDIBitmap(dc,(const BITMAPINFOHEADER *)info,CBM_INIT,bits,info,0);
    assert(bitmap);
    uint32_t readback[21]={0}; BITMAPINFO out={.bmiHeader={.biSize=40,.biWidth=(LONG)f.width,.biHeight=-(LONG)f.height,.biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    assert(GetDIBits(dc,bitmap,0,f.height,readback,&out,0)==(int)f.height);
    assert(!memcmp(readback,f.rgb,f.width*f.height*4));
    assert(DeleteObject(bitmap));
    HBRUSH brush=CreateDIBPatternBrushPt(f.data,0); assert(brush && DeleteObject(brush));
    if (kind==1 || kind==2 || kind>=6) {
      for (unsigned n=1;n<f.bytes-f.offset;n++) {
        fixture32(f.data+20,n); memset(pixels,0x5a,sizeof(pixels));
        assert(!StretchDIBits(dc,0,0,7,3,0,0,7,3,bits,info,0,SRCCOPY));
        for (unsigned i=0;i<21;i++) assert(pixels[i]==0x5a5a5a5a);
      }
      fixture32(f.data+20,f.bytes-f.offset);
      uint8_t first=f.data[f.offset]; f.data[f.offset]=8;
      memset(pixels,0x5a,sizeof(pixels));
      assert(!StretchDIBits(dc,0,0,7,3,0,0,7,3,bits,info,0,SRCCOPY));
      for (unsigned i=0;i<21;i++) assert(pixels[i]==0x5a5a5a5a);
      DWORD live=w32_gdi_live_objects(); long bytes_before=test_bytes;
      assert(!CreateDIBitmap(dc,(const BITMAPINFOHEADER *)info,CBM_INIT,bits,info,0));
      assert(w32_gdi_live_objects()==live && test_bytes==bytes_before);
      f.data[f.offset]=first;
      void *section_bits=(void *)1;
      assert(!CreateDIBSection(dc,info,0,&section_bits,0,0) && !section_bits);
      test_fail_after=0;
      assert(!StretchDIBits(dc,0,0,7,3,0,0,7,3,bits,info,0,SRCCOPY));
      test_fail_after=-1;
    }
  }
  assert(DeleteDC(dc)); test_reset();
  puts("PASS fx-os-dib GDI CORE/RLE independent pixels, DDB and pattern input, truncated streams atomic and OOM");
}
#include "layout_test.inc"
#include "resident_test.inc"
int main(int argc, char **argv) {
  assert(argc >= 2);
  if (!strcmp(argv[1], "resident"))
    resident_gdi_test();
  else if (!strcmp(argv[1], "rtl-layout"))
    rtl_layout();
  else if (!strcmp(argv[1], "rle-skips"))
    rle_review(0);
  else if (!strcmp(argv[1], "rle-bands"))
    rle_review(1);
  else if (!strcmp(argv[1], "legacy-dib"))
    legacy_dib();
  else if (!strcmp(argv[1], "utility-paths"))
    utility_paths();
  else if (!strcmp(argv[1], "metafile-units"))
    metafile_units();
  else if (!strcmp(argv[1], "lifetime"))
    lifetime();
  else if (!strcmp(argv[1], "regions"))
    regions();
  else if (!strcmp(argv[1], "state"))
    state();
  else if (!strcmp(argv[1], "bitmaps"))
    bitmaps();
  else if (!strcmp(argv[1], "palettes"))
    palettes();
  else if (!strcmp(argv[1], "drawing"))
    drawing();
  else if (!strcmp(argv[1], "rops"))
    rops();
  else if (!strcmp(argv[1], "concurrency"))
    concurrency();
  else if (!strcmp(argv[1], "transfers"))
    transfers();
  else if (!strcmp(argv[1], "child"))
    child_dc();
  else if (!strcmp(argv[1], "font-boundary"))
    font_boundary();
  else if (!strcmp(argv[1], "faults"))
    faults();
  else if (!strcmp(argv[1], "quake3"))
    quake3();
  else if (!strcmp(argv[1], "drm-rank"))
    drm_rank();
  else if (!strcmp(argv[1], "demoshield"))
    demoshield(32, 0);
  else if (!strcmp(argv[1], "demoshield-16"))
    demoshield(16, 0);
  else if (!strcmp(argv[1], "demoshield-565"))
    demoshield(16, 1);
  else if (!strcmp(argv[1], "demoshield-8"))
    demoshield(8, 0);
  else if (!strcmp(argv[1], "text")) {
    assert(argc == 3);
    text(argv[2]);
  } else if (!strcmp(argv[1], "baseline")) {
    assert(argc == 3);
    baseline(argv[2]);
  } else if (!strcmp(argv[1], "frames")) {
    assert(argc == 4);
    frames(argv[2], argv[3]);
  } else if (!strcmp(argv[1], "benchmark"))
    benchmark();
  else
    abort();
  return 0;
}
