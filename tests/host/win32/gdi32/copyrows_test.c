/* fx-hlplay: the SRCCOPY row path equals the per-pixel engine, bit for bit.
 * BitBlt/StretchBlt/StretchDIBits on production DCs (row path) are compared
 * with w32_dib_blt (the unchanged per-pixel engine) under the same clip, for
 * every source/destination layout, both row orders, the four stretch modes,
 * identity, magnified and shrunk sizes, sources partly outside their bitmap
 * and the spare byte of 32-bit pixels. A wrapped gdi_visible shows that the
 * row path never tests pixels one by one; the costs show what Half-Life's
 * 640x480 frame blit pays.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static unsigned visible_tests;
int __real_gdi_visible(void *, int, int);
int __wrap_gdi_visible(void *d, int x, int y) {
  visible_tests++;
  return __real_gdi_visible(d, x, y);
}
static void no_damage(void *unused, const RECT *r) {
  (void)unused;
  (void)r;
}
#define W 40
#define H 28
/* Visible region: two islands; the application clip removes rows 11..13. */
static int inside(void *unused, int x, int y) {
  (void)unused;
  return ((x >= 1 && x < 22 && y >= 2 && y < 25) ||
          (x >= 25 && x < 39 && y >= 0 && y < 20)) &&
         !(y >= 11 && y < 14);
}
static uint32_t seed = 12345;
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
static struct w32_dib make(void *bits, unsigned w, unsigned h,
                           const struct layout *l, int top, int pad) {
  struct w32_dib d = test_dib(bits, w, h, l->bpp, (unsigned)pad, top);
  if (l->bpp > 8)
    memcpy(d.masks, l->masks, sizeof(d.masks));
  return d;
}
static unsigned cases, rows_path;
static void compare(const struct layout *sl, const struct layout *dl,
                    int stop, int dtop, int mode, int dx, int dy, int dw,
                    int dh, int sx, int sy, int sw, int sh, int expect_rows) {
  static uint8_t sbits[64 * 64 * 4 + 512], dbits[W * H * 4 + 512],
      rbits[W * H * 4 + 512], before[W * H * 4 + 512];
  for (size_t i = 0; i < sizeof(sbits); i++)
    sbits[i] = next();
  for (size_t i = 0; i < sizeof(dbits); i++)
    before[i] = next();
  memcpy(dbits, before, sizeof(dbits));
  memcpy(rbits, before, sizeof(rbits));
  struct w32_dib s = make(sbits, 33, 21, sl, stop, 3),
                 d = make(dbits, W, H, dl, dtop, 1), r = d;
  r.bits = rbits;
  HDC src = w32_gdi_surface_dc(&s, (POINT){0, 0}, no_damage, 0);
  HDC dst = w32_gdi_surface_dc(&d, (POINT){0, 0}, no_damage, 0);
  assert(src && dst);
  HRGN visible = CreateRectRgn(1, 2, 22, 25), other = CreateRectRgn(25, 0, 39, 20);
  assert(visible && other && CombineRgn(visible, visible, other, RGN_OR));
  assert(w32_gdi_set_visible_region(dst, visible));
  HRGN clip = CreateRectRgn(0, 0, W, H), hole = CreateRectRgn(0, 11, W, 14);
  assert(clip && hole && CombineRgn(clip, clip, hole, RGN_DIFF));
  assert(SelectClipRgn(dst, clip) == COMPLEXREGION);
  assert(SetStretchBltMode(dst, mode));
  unsigned tests = visible_tests;
  BOOL a = sw == dw && sh == dh ? BitBlt(dst, dx, dy, dw, dh, src, sx, sy, SRCCOPY)
                                : StretchBlt(dst, dx, dy, dw, dh, src, sx, sy, sw, sh, SRCCOPY);
  BOOL b = w32_dib_blt(&r, dx, dy, dw, dh, &s, sx, sy, sw, sh, 0xcc, (unsigned)mode,
                       0, (POINT){0, 0}, 0, -1, inside, 0);
  if (a != b || memcmp(dbits, rbits, d.size)) {
    fprintf(stderr, "MISMATCH src=%s/%d dst=%s/%d mode=%d dst=%d,%d %dx%d src=%d,%d %dx%d a=%d b=%d\n",
            sl->name, stop, dl->name, dtop, mode, dx, dy, dw, dh, sx, sy, sw, sh, a, b);
    for (unsigned i = 0; i < d.size; i++)
      if (dbits[i] != rbits[i]) {
        fprintf(stderr, "first byte %u: %02x != %02x (was %02x)\n", i, dbits[i], rbits[i], before[i]);
        break;
      }
    abort();
  }
  /* The row path never asks gdi_visible about single pixels. */
  if (expect_rows) {
    assert(visible_tests == tests);
    rows_path++;
  }
  cases++;
  DeleteObject(visible);
  DeleteObject(other);
  DeleteObject(clip);
  DeleteObject(hole);
  DeleteDC(src);
  DeleteDC(dst);
}
static void equivalence(void) {
  const unsigned n = sizeof(layouts) / sizeof(layouts[0]);
  for (unsigned i = 0; i < n; i++)
    for (unsigned j = 0; j < n; j++) {
      const struct layout *sl = &layouts[i], *dl = &layouts[j];
      int rows = dl->bpp >= 8;
      for (int stop = 0; stop < 2; stop++)
        for (int dtop = 0; dtop < 2; dtop++)
          for (int mode = 1; mode <= 4; mode++) {
            /* identity, partly off the destination */
            compare(sl, dl, stop, dtop, mode, -3, 1, 30, 20, 2, 1, 30, 20, rows);
            /* identity, whole source */
            compare(sl, dl, stop, dtop, mode, 5, 4, 33, 21, 0, 0, 33, 21, rows);
            /* magnified: nearest sampling except under HALFTONE */
            compare(sl, dl, stop, dtop, mode, 0, 0, 40, 28, 3, 2, 13, 9,
                    rows && mode != 4);
            /* shrunk: COLORONCOLOR only is a copy */
            compare(sl, dl, stop, dtop, mode, 2, 3, 11, 7, 0, 0, 33, 21,
                    rows && mode == 3);
            /* source partly outside its bitmap: per-pixel engine */
            compare(sl, dl, stop, dtop, mode, 1, 1, 20, 12, 25, 15, 20, 12, 0);
            /* mirrored: per-pixel engine */
            compare(sl, dl, stop, dtop, mode, 30, 2, -20, 15, 1, 1, 20, 15, 0);
          }
    }
  /* The same 8-bit palette at COLORONCOLOR copies indices, never the
   * nearest colour (two entries share a colour here). */
  {
    uint8_t s8[16 * 4], d8[16 * 4];
    for (unsigned i = 0; i < sizeof(s8); i++)
      s8[i] = (uint8_t)i, d8[i] = 0;
    struct w32_dib s = test_dib(s8, 16, 4, 8, 0, 1), d = test_dib(d8, 16, 4, 8, 0, 1);
    s.colors[7] = d.colors[7] = s.colors[3];
    HDC src = w32_gdi_surface_dc(&s, (POINT){0, 0}, no_damage, 0),
        dst = w32_gdi_surface_dc(&d, (POINT){0, 0}, no_damage, 0);
    assert(SetStretchBltMode(dst, COLORONCOLOR));
    assert(BitBlt(dst, 0, 0, 16, 4, src, 0, 0, SRCCOPY));
    assert(!memcmp(s8, d8, sizeof(s8)));
    DeleteDC(src);
    DeleteDC(dst);
  }
  printf("PASS copyrows equivalence cases=%u row_path=%u\n", cases, rows_path);
}
static uint64_t now_ns(void) {
  struct timespec t;
  assert(!clock_gettime(CLOCK_MONOTONIC, &t));
  return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
static int all(void *unused, int x, int y) {
  (void)unused;
  (void)x;
  (void)y;
  return 1;
}
/* Half-Life's frame: a 640x480 DIB blitted to the window surface (XRGB8888,
 * USER's window surfaces) every frame. */
static void costs(void) {
  static const struct layout *pairs[][2] = {{&layouts[3], &layouts[7]},
                                            {&layouts[4], &layouts[7]},
                                            {&layouts[2], &layouts[7]},
                                            {&layouts[7], &layouts[7]},
                                            {&layouts[2], &layouts[3]},
                                            {&layouts[3], &layouts[3]},
                                            /* fx-hltrain: 24-bit bitmaps and video frames on a 16-bit screen */
                                            {&layouts[6], &layouts[3]},
                                            {&layouts[6], &layouts[4]},
                                            {&layouts[7], &layouts[3]}};
  unsigned long long row_cost[9] = {0};
  uint8_t *sbits = calloc(1, 640 * 480 * 4), *dbits = calloc(1, 640 * 480 * 4),
          *rbits = calloc(1, 640 * 480 * 4);
  assert(sbits && dbits && rbits);
  for (unsigned i = 0; i < 640 * 480 * 4; i++)
    sbits[i] = next();
  for (unsigned k = 0; k < sizeof(pairs) / sizeof(pairs[0]); k++) {
    struct w32_dib s = make(sbits, 640, 480, pairs[k][0], 1, 0),
                   d = make(dbits, 640, 480, pairs[k][1], 1, 0), r = d;
    r.bits = rbits;
    HDC src = w32_gdi_surface_dc(&s, (POINT){0, 0}, no_damage, 0),
        dst = w32_gdi_surface_dc(&d, (POINT){0, 0}, no_damage, 0);
    assert(src && dst);
    uint64_t t0 = now_ns();
    for (unsigned i = 0; i < 4; i++)
      assert(w32_dib_blt(&r, 0, 0, 640, 480, &s, 0, 0, 640, 480, 0xcc, 1, 0,
                         (POINT){0, 0}, 0, -1, all, 0));
    uint64_t t1 = now_ns();
    for (unsigned i = 0; i < 4; i++)
      assert(BitBlt(dst, 0, 0, 640, 480, src, 0, 0, SRCCOPY));
    uint64_t t2 = now_ns();
    assert(!memcmp(dbits, rbits, d.size));
    unsigned long long pixel = (t1 - t0) / 4, rows = (t2 - t1) / 4;
    row_cost[k] = rows;
    printf("COST BitBlt-640x480-%s-to-%s per_pixel_ns=%llu rows_ns=%llu speedup=%llu.%llux\n",
           pairs[k][0]->name, pairs[k][1]->name, pixel, rows,
           rows ? pixel / rows : 0, rows ? (pixel * 10 / rows) % 10 : 0);
    /* The row path must not be the per-pixel engine in disguise. */
    fflush(stdout);
    assert(rows * 3 < pixel);
    DeleteDC(src);
    DeleteDC(dst);
  }
  /* fx-hltrain: a 24-bit source on a 16-bit screen is a row loop like the
   * 32-bit source beside it (before: raw_rgb and w32_dib_encode calls per
   * pixel, about five times the cost). */
  assert(row_cost[6] < row_cost[8] * 5 / 2 && row_cost[7] < row_cost[8] * 5 / 2);
  puts("PASS fx-hltrain copyrows 24-bit sources on 16-bit destinations: within 2.5 times the 32-bit source's row loop");
  free(sbits);
  free(dbits);
  free(rbits);
  puts("PASS copyrows costs");
}
/* --- fx-hltrain round 2 ---------------------------------------------------
 * Text through clip rectangles equals the per-pixel reference for every
 * destination layout, row order, clip shape, background mode and smoothing
 * threshold, never asks gdi_visible about a pixel, and costs a fraction. */
extern int gdi_text_rows;
extern HFONT W32API w32_gdi_native_font_open(const char *, int);
static void text_case(const struct layout *dl, int dtop, HFONT font, int opaque, int clipped, uint64_t *rows_ns,
                      uint64_t *reference_ns) {
  static uint8_t bits[2][W * H * 4 + 512], before[W * H * 4 + 512];
  for (size_t i = 0; i < sizeof(before); i++)
    before[i] = next();
  for (int pass = 0; pass < 2; pass++) {
    memcpy(bits[pass], before, sizeof(before));
    struct w32_dib d = make(bits[pass], W, H, dl, dtop, 1);
    HDC dc = w32_gdi_surface_dc(&d, (POINT){0, 0}, no_damage, 0);
    assert(dc && SelectObject(dc, font));
    HRGN visible = CreateRectRgn(1, 2, 22, 25), other = CreateRectRgn(25, 0, 39, 20);
    assert(visible && other && CombineRgn(visible, visible, other, RGN_OR));
    assert(w32_gdi_set_visible_region(dc, visible));
    HRGN clip = CreateRectRgn(0, 0, W, H), hole = CreateRectRgn(0, 11, W, 14);
    assert(clip && hole && CombineRgn(clip, clip, hole, RGN_DIFF));
    assert(SelectClipRgn(dc, clip) == COMPLEXREGION);
    SetTextColor(dc, RGB(250, 120, 30));
    SetBkColor(dc, RGB(10, 40, 200));
    SetBkMode(dc, opaque ? OPAQUE : TRANSPARENT);
    RECT box = {3, 1, 36, 23};
    gdi_text_rows = !pass;
    unsigned tests = visible_tests;
    uint64_t t0 = now_ns();
    assert(ExtTextOutA(dc, -2, 3, clipped ? ETO_CLIPPED | (opaque ? ETO_OPAQUE : 0) : 0, clipped ? &box : 0, "Ciuki Wq", 8, 0));
    assert(TextOutA(dc, 4, 14, "gj[]", 4));
    uint64_t t1 = now_ns();
    if (!pass) {
      assert(visible_tests == tests); /* no pixel is tested against the regions */
      *rows_ns += t1 - t0;
    } else
      *reference_ns += t1 - t0;
    gdi_text_rows = 1;
    DeleteObject(visible); DeleteObject(other); DeleteObject(clip); DeleteObject(hole);
    DeleteDC(dc);
  }
  if (memcmp(bits[0], bits[1], sizeof(bits[0]))) {
    fprintf(stderr, "TEXT MISMATCH dst=%s/%d opaque=%d clipped=%d\n", dl->name, dtop, opaque, clipped);
    abort();
  }
  assert(memcmp(bits[0], before, sizeof(before))); /* something was drawn */
}
static void text_rows(const char *font_path, int priced) {
  HFONT font = w32_gdi_native_font_open(font_path, 12 * 64);
  assert(font);
  const unsigned n = sizeof(layouts) / sizeof(layouts[0]);
  unsigned compared = 0;
  uint64_t rows_ns = 0, reference_ns = 0;
  for (unsigned j = 0; j < n; j++) {
    if (layouts[j].bpp < 8)
      continue;
    for (int dtop = 0; dtop < 2; dtop++)
      for (int opaque = 0; opaque < 2; opaque++)
        for (int clipped = 0; clipped < 2; clipped++) {
          text_case(&layouts[j], dtop, font, opaque, clipped, &rows_ns, &reference_ns);
          compared++;
        }
  }
  printf("PASS fx-hltrain round 2 text rows: %u cases equal to the per-pixel reference (8-, 16-, 24- and 32-bit layouts, "
         "both row orders, complex clip, opaque and clipped), no per-pixel region test\n", compared);
  if (!priced) { /* the sanitizer build compares; the scalar build prices */
    assert(DeleteObject(font));
    return;
  }
  /* The launcher's page: lines of help text on a 640x480 RGB565 surface. */
  static uint8_t page[2][640 * 480 * 2];
  uint64_t cost[2] = {0, 0};
  for (int pass = 0; pass < 2; pass++) {
    struct w32_dib d = make(page[pass], 640, 480, &layouts[3], 1, 0);
    HDC dc = w32_gdi_surface_dc(&d, (POINT){0, 0}, no_damage, 0);
    assert(dc && SelectObject(dc, font));
    SetBkMode(dc, OPAQUE);
    SetTextColor(dc, RGB(255, 180, 0));
    SetBkColor(dc, RGB(20, 20, 20));
    gdi_text_rows = !pass;
    uint64_t best = ~0ull;
    for (unsigned round = 0; round < 7; round++) {
      uint64_t t0 = now_ns();
      for (int line = 0; line < 24; line++)
        assert(TextOutA(dc, 8, 8 + line * 18, "Start a new game of Half-Life at the chosen difficulty level.", 61));
      uint64_t t1 = now_ns();
      if (t1 - t0 < best) best = t1 - t0;
    }
    cost[pass] = best;
    gdi_text_rows = 1;
    DeleteDC(dc);
  }
  assert(!memcmp(page[0], page[1], sizeof(page[0])));
  printf("COST text 24 lines of 61 characters, opaque, 640x480 RGB565: per_pixel_ns=%llu rows_ns=%llu\n",
         (unsigned long long)cost[1], (unsigned long long)cost[0]);
  fflush(stdout);
  assert(cost[0] * 3 < cost[1] * 2);
  assert(DeleteObject(font));
  puts("PASS fx-hltrain round 2 text cost: a page of opaque text costs less than two thirds of the per-pixel reference");
}
/* The census of requests that reach a pixel-by-pixel path: each is counted
 * under its reason and one line a second names them. */
static char slow_line[512];
static unsigned slow_lines;
void test_gl_diagnostic(const char *line) {
  if (!strncmp(line, "[gdi32] slow ", 13)) {
    snprintf(slow_line, sizeof(slow_line), "%s", line);
    slow_lines++;
  }
}
enum { SLOW_KEY, SLOW_COVERAGE, SLOW_MIRROR, SLOW_SHRINK, SLOW_HALFTONE, SLOW_OUTSIDE, SLOW_OVERLAP, SLOW_DEPTH,
       SLOW_STRETCH_ROP, SLOW_ROP, SLOW_COPY, SLOW_MASKBLT, SLOW_DIBITS, SLOW_BRUSH };
extern unsigned gdi_slow_calls(int);
static void slow_census(void) {
  static uint8_t sbits[64 * 64 * 4], dbits[640 * 480 * 2];
  for (size_t i = 0; i < sizeof(sbits); i++)
    sbits[i] = next();
  struct w32_dib s = make(sbits, 64, 64, &layouts[2], 0, 0), d = make(dbits, 640, 480, &layouts[3], 1, 0);
  HDC src = w32_gdi_surface_dc(&s, (POINT){0, 0}, no_damage, 0), dst = w32_gdi_surface_dc(&d, (POINT){50, 180}, no_damage, 0);
  assert(src && dst);
  /* The row paths: counted nowhere. */
  assert(BitBlt(dst, 0, 0, 64, 64, src, 0, 0, SRCCOPY));
  assert(SetStretchBltMode(dst, COLORONCOLOR) && StretchBlt(dst, 0, 0, 32, 32, src, 0, 0, 64, 64, SRCCOPY));
  assert(BitBlt(dst, 0, 0, 64, 64, src, 0, 0, SRCINVERT));
  for (int r = 0; r <= SLOW_BRUSH; r++)
    assert(!gdi_slow_calls(r));
  {
    /* fx-uiperf: PatBlt with reflected extents (the Wise installer of trial
     * upd13t boot 159: 1x20 PATCOPY columns, "[gdi32] slow ... mirror", about
     * 1,280 cycles a pixel) is the same rectangle: no per-pixel engine, and
     * the same pixels as the request with positive extents, a hatched
     * brush's pattern included (anchored to the brush origin). */
    static uint8_t abits[200 * 100 * 2], bbits[200 * 100 * 2];
    struct w32_dib a = make(abits, 200, 100, &layouts[3], 1, 0), b = make(bbits, 200, 100, &layouts[3], 1, 0);
    HDC ad = w32_gdi_surface_dc(&a, (POINT){0, 0}, no_damage, 0), bd = w32_gdi_surface_dc(&b, (POINT){0, 0}, no_damage, 0);
    assert(ad && bd);
    HBRUSH red = CreateSolidBrush(0x0000ff), hatch = CreateHatchBrush(HS_DIAGCROSS, 0x00ff00);
    assert(red && hatch && SelectObject(ad, red) && SelectObject(bd, red));
    assert(PatBlt(ad, 101, 10, -1, 20, PATCOPY) && PatBlt(bd, 100, 10, 1, 20, PATCOPY));
    assert(PatBlt(ad, 120, 30, -6, -20, PATINVERT) && PatBlt(bd, 114, 10, 6, 20, PATINVERT));
    assert(PatBlt(ad, 40, 90, 30, -50, DSTINVERT) && PatBlt(bd, 40, 40, 30, 50, DSTINVERT));
    for (int r = 0; r <= SLOW_BRUSH; r++)
      assert(!gdi_slow_calls(r));
    assert(SelectObject(ad, hatch) && SelectObject(bd, hatch));
    assert(PatBlt(ad, 190, 99, -37, -41, PATCOPY) && PatBlt(bd, 153, 58, 37, 41, PATCOPY));
    assert(!gdi_slow_calls(SLOW_MIRROR));
    assert(!memcmp(abits, bbits, sizeof(abits)));
    SelectObject(ad, GetStockObject(BLACK_BRUSH)); SelectObject(bd, GetStockObject(BLACK_BRUSH));
    DeleteObject(red); DeleteObject(hatch); DeleteDC(ad); DeleteDC(bd);
    printf("PASS fx-uiperf reflected PatBlt (PATCOPY, PATINVERT, DSTINVERT, hatched) takes the rectangle paths, same pixels\n");
  }
  /* The engine's: a shrink that averages, a mirrored copy, a colour key, a
   * stretched raster operation, a source partly outside its bitmap. */
  assert(SetStretchBltMode(dst, BLACKONWHITE) && StretchBlt(dst, 0, 0, 32, 32, src, 0, 0, 64, 64, SRCCOPY));
  assert(gdi_slow_calls(SLOW_SHRINK) == 1);
  assert(StretchBlt(dst, 63, 0, -64, 64, src, 0, 0, 64, 64, SRCCOPY) && gdi_slow_calls(SLOW_MIRROR) == 1);
  assert(TransparentBlt(dst, 0, 0, 64, 64, src, 0, 0, 64, 64, 0x00ff00ff) && gdi_slow_calls(SLOW_KEY) == 1);
  assert(StretchBlt(dst, 0, 0, 128, 128, src, 0, 0, 64, 64, SRCAND) && gdi_slow_calls(SLOW_STRETCH_ROP) == 1);
  assert(SetStretchBltMode(dst, COLORONCOLOR));
  (void)BitBlt(dst, 0, 0, 64, 64, src, 32, 32, SRCCOPY);
  assert(gdi_slow_calls(SLOW_OUTSIDE) == 1);
  assert(!slow_lines); /* nothing is written inside the first second */
  struct timespec pause = {1, 100000000};
  nanosleep(&pause, 0);
  assert(StretchBlt(dst, 63, 0, -64, 64, src, 0, 0, 64, 64, SRCCOPY) && gdi_slow_calls(SLOW_MIRROR) == 2);
  assert(slow_lines == 1);
  printf("TRACE %s\n", slow_line);
  assert(strstr(slow_line, " calls=5 ") && strstr(slow_line, " key=1/4096/") && strstr(slow_line, " mirror=1/4096/") &&
         strstr(slow_line, " shrink=1/1024/") && strstr(slow_line, " stretch-rop=1/16384/") && strstr(slow_line, " outside=1/4096/") &&
         strstr(slow_line, " worst=") && strstr(slow_line, " to=640x480@16 at=50,180 "));
  /* An index-preserving 8-bit transfer is a row copy, not a counted pixel loop. */
  struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } info = {{40, 16, -4, 1, 8, 0, 0, 0, 0, 256, 0}, {{0}}};
  for (unsigned i = 0; i < 256; i++)
    info.c[i] = (RGBQUAD){(uint8_t)i, (uint8_t)(i * 3), (uint8_t)(255 - i), 0};
  uint8_t in[64], out[64];
  void *section = 0;
  HDC memory = CreateCompatibleDC(0);
  HBITMAP bitmap = CreateDIBSection(memory, (BITMAPINFO *)&info, DIB_RGB_COLORS, &section, 0, 0);
  assert(bitmap && memory && section);
  for (unsigned i = 0; i < 64; i++)
    in[i] = (uint8_t)(i * 7 + 3), out[i] = 0;
  unsigned counted = gdi_slow_calls(SLOW_DIBITS);
  assert(SetDIBits(memory, bitmap, 0, 4, in, (BITMAPINFO *)&info, DIB_RGB_COLORS) == 4);
  assert(GetDIBits(memory, bitmap, 0, 4, out, (BITMAPINFO *)&info, DIB_RGB_COLORS) == 4);
  assert(!memcmp(in, out, sizeof(in)) && !memcmp(in, section, sizeof(in)));
  assert(gdi_slow_calls(SLOW_DIBITS) == counted);
  DeleteDC(memory); DeleteObject(bitmap);
  DeleteDC(src); DeleteDC(dst);
  puts("PASS fx-hltrain round 2 slow census: row paths uncounted, shrink/mirror/key/stretched-rop/outside counted by reason, "
       "one line a second with the costliest request and its destination; 8-bit same-palette SetDIBits/GetDIBits copy rows");
}
int main(int argc, char **argv) {
  if (argc == 3 && !strcmp(argv[1], "text"))
    text_rows(argv[2], 0);
  else if (argc == 3 && !strcmp(argv[1], "text-cost"))
    text_rows(argv[2], 1);
  else if (argc == 2 && !strcmp(argv[1], "slow"))
    slow_census();
  else if (argc == 2 && !strcmp(argv[1], "costs"))
    costs();
  else
    equivalence();
  test_reset();
  return 0;
}
