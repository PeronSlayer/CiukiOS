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
int main(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "costs"))
    costs();
  else
    equivalence();
  test_reset();
  return 0;
}
