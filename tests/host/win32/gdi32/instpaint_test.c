/* Installer-style clipped erases: production GDI, transport damage and work.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "support.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct dc;
static unsigned conversions, visible_tests, damages, damaged[32][48];
DWORD __real_gdi_encode_color(struct dc *, COLORREF);
DWORD __wrap_gdi_encode_color(struct dc *d, COLORREF color) {
  conversions++;
  return __real_gdi_encode_color(d, color);
}
int __real_gdi_visible(void *, int, int);
int __wrap_gdi_visible(void *d, int x, int y) {
  visible_tests++;
  return __real_gdi_visible(d, x, y);
}
static void damage(void *unused, const RECT *r) {
  (void)unused;
  assert(r->left >= 0 && r->top >= 0 && r->right <= 48 && r->bottom <= 32);
  damages++;
  for (int y = r->top; y < r->bottom; y++)
    for (int x = r->left; x < r->right; x++)
      damaged[y][x]++;
}
static int inside(int x, int y) {
  /* Visible DC = two islands. Application clip removes their middle rows;
   * the window shape removes the right half. All are surface coordinates. */
  return ((x >= 4 && x < 12 && y >= 3 && y < 13) ||
          (x >= 18 && x < 28 && y >= 5 && y < 15)) &&
         !(y >= 7 && y < 10) && x < 23;
}
static void clipped(int work_only) {
  const unsigned depths[] = {1, 4, 8, 16, 24, 32};
  for (unsigned i = 0; i < sizeof(depths) / sizeof(depths[0]); i++) {
    unsigned depth = depths[i];
    for (unsigned top = 0; top < 2; top++) {
      uint8_t pixels[32 * (48 * 4 + 7)], expected[sizeof(pixels)];
      memset(pixels, 0xa5, sizeof(pixels));
      memcpy(expected, pixels, sizeof(pixels));
      struct w32_dib s = test_dib(pixels, 48, 32, depth, 7, top), e = s;
      e.bits = expected;
      HDC dc = w32_gdi_surface_dc(&s, (POINT){2, 1}, damage, 0);
      assert(dc);
      HRGN visible = CreateRectRgn(4, 3, 12, 13), other = CreateRectRgn(18, 5, 28, 15);
      assert(visible && other && CombineRgn(visible, visible, other, RGN_OR));
      assert(w32_gdi_set_visible_region(dc, visible));
      HRGN shape = CreateRectRgn(0, 0, 23, 32);
      assert(shape && w32_gdi_window_shape(dc, shape));
      /* Application regions passed to SelectClipRgn are client coordinates. */
      HRGN clip = CreateRectRgn(-2, -1, 46, 31), hole = CreateRectRgn(-2, 6, 46, 9);
      assert(clip && hole && CombineRgn(clip, clip, hole, RGN_DIFF));
      assert(SelectClipRgn(dc, clip) == COMPLEXREGION);
      HBRUSH brush = CreateSolidBrush(RGB(37, 91, 173));
      assert(brush);
      DWORD encoded = w32_dib_encode(&s, 0x255bad);
      for (int y = 0; y < 32; y++)
        for (int x = 0; x < 48; x++)
          if (inside(x, y)) w32_dib_put(&e, x, y, encoded);
      for (unsigned op = 0; op < 3; op++) {
        memset(pixels, 0xa5, sizeof(pixels));
        memset(damaged, 0, sizeof(damaged));
        damages = conversions = visible_tests = 0;
        /* No allocation is permitted while filling or publishing damage. */
        test_fail_after = 0;
        RECT all = {-2, -1, 46, 31};
        if (!op) assert(FillRect(dc, &all, brush));
        else {
          HBRUSH old = SelectObject(dc, op == 1 ? brush : GetStockObject(DC_BRUSH));
          assert(old);
          if (op == 2) SetDCBrushColor(dc, RGB(37, 91, 173));
          assert(PatBlt(dc, -2, -1, 48, 32, PATCOPY));
          assert(SelectObject(dc, old));
        }
        test_fail_after = -1;
        assert(!memcmp(pixels, expected, sizeof(pixels)));
        printf("TRACE instpaint depth=%u top=%u op=%u damage_rects=%u conversions=%u point_tests=%u\n",
               depth, top, op, damages, conversions, visible_tests);
        if (work_only) {
          assert(conversions <= 1 && visible_tests == 0);
        } else {
          assert(damages);
          for (int y = 0; y < 32; y++)
            for (int x = 0; x < 48; x++)
              assert(damaged[y][x] == (unsigned)inside(x, y));
        }
      }
      /* An empty visible region must generate neither pixels nor damage. */
      assert(SetRectRgn(visible, 0, 0, 0, 0) && w32_gdi_set_visible_region(dc, visible));
      memset(damaged, 0, sizeof(damaged)); damages = 0;
      RECT all = {-2, -1, 46, 31};
      assert(FillRect(dc, &all, brush) && !damages);
      assert(!memcmp(pixels, expected, sizeof(pixels)));
      assert(DeleteObject(brush) && DeleteObject(visible) && DeleteObject(other));
      assert(DeleteObject(shape) && DeleteObject(clip) && DeleteObject(hole));
      assert(DeleteDC(dc));
      test_reset();
    }
  }
  puts(work_only ? "PASS instpaint bounded solid-fill work" : "PASS instpaint clipped damage, formats, padding and empty clips");
}
static void repaint_semantics(void) {
  extern DWORD W32API SetBoundsRect(HDC, const RECT *, DWORD);
  extern DWORD W32API GetBoundsRect(HDC, RECT *, DWORD);
  enum { RESET = 1, SET = 3, ENABLE = 4 };
  uint8_t pixels[48 * 32];
  memset(pixels, 0, sizeof(pixels));
  struct w32_dib s = test_dib(pixels, 48, 32, 8, 0, 1);
  HDC dc = w32_gdi_surface_dc(&s, (POINT){0, 0}, damage, 0);
  assert(dc && IntersectClipRect(dc, 4, 3, 12, 13));
  /* Drawing bounds have their own semantics; narrowing transport damage
   * must not narrow GetBoundsRect. Palette changes affect the surface
   * independent of the clip of the DC that changes the table. */
  assert(SetBoundsRect(dc, 0, ENABLE | RESET));
  RECT all = {0, 0, 48, 32}, bounds;
  assert(FillRect(dc, &all, GetStockObject(BLACK_BRUSH)));
  assert(GetBoundsRect(dc, &bounds, 0) == SET);
  assert(!memcmp(&bounds, &all, sizeof(all)));
  damages = 0;
  memset(damaged, 0, sizeof(damaged));
  RGBQUAD color = {37, 91, 173, 0};
  assert(SetDIBColorTable(dc, 0, 1, &color) == 1 && damages == 1);
  for (int y = 0; y < 32; y++)
    for (int x = 0; x < 48; x++) assert(damaged[y][x] == 1);
  damages = 0;
  assert(UpdateColors(dc) && damages); /* also bypasses the drawing clip */
  assert(DeleteDC(dc));
  test_reset();
  puts("PASS instpaint drawing bounds and palette-wide repaint");
}
static void blit_damage(void) {
  uint32_t source[48 * 32], pixels[48 * 32];
  for (unsigned i = 0; i < 48 * 32; i++) {
    source[i] = i;
    pixels[i] = 0xa5000000;
  }
  struct w32_dib src = test_dib(source, 48, 32, 32, 0, 1);
  struct w32_dib dst = test_dib(pixels, 48, 32, 32, 0, 1);
  HDC s = w32_gdi_surface_dc(&src, (POINT){0, 0}, 0, 0);
  HDC d = w32_gdi_surface_dc(&dst, (POINT){0, 0}, damage, 0);
  assert(s && d && IntersectClipRect(d, 4, 3, 12, 13));
  damages = 0;
  memset(damaged, 0, sizeof(damaged));
  assert(BitBlt(d, 0, 0, 48, 32, s, 0, 0, SRCCOPY));
  assert(damages == 1);
  for (int y = 0; y < 32; y++)
    for (int x = 0; x < 48; x++) {
      int hit = x >= 4 && x < 12 && y >= 3 && y < 13;
      assert(damaged[y][x] == (unsigned)hit);
      assert(pixels[y * 48 + x] == (0xa5000000u | (hit ? source[y * 48 + x] : 0)));
    }
  assert(DeleteDC(d) && DeleteDC(s));
  test_reset();
  puts("PASS instpaint BitBlt updates and damages only the DC clip");
}
static void benchmark(void) {
  uint8_t *pixels = calloc(640 * 480, 4);
  assert(pixels);
  struct w32_dib s = test_dib(pixels, 640, 480, 32, 0, 1);
  HDC dc = w32_gdi_surface_dc(&s, (POINT){0, 0}, 0, 0);
  HBRUSH brush = CreateSolidBrush(RGB(37, 91, 173));
  assert(dc && brush);
  HBRUSH old = SelectObject(dc, brush);
  assert(old);
  for (unsigned clipped = 0; clipped < 2; clipped++) {
    if (clipped) assert(IntersectClipRect(dc, 10, 10, 20, 20));
    struct timespec begin, end;
    conversions = visible_tests = 0;
    assert(!clock_gettime(CLOCK_MONOTONIC, &begin));
    for (unsigned n = 0; n < 100; n++) assert(PatBlt(dc, 0, 0, 640, 480, PATCOPY));
    assert(!clock_gettime(CLOCK_MONOTONIC, &end));
    long long elapsed = (long long)(end.tv_sec - begin.tv_sec) * 1000000000 + end.tv_nsec - begin.tv_nsec;
    printf("COST instpaint PATCOPY 640x480 clip=%s ns/fill=%lld conversions=%u point_tests=%u\n",
           clipped ? "10x10" : "full", elapsed / 100, conversions, visible_tests);
  }
  assert(w32_dib_rgb(&s, 10, 10) == 0x255bad);
  assert(SelectObject(dc, old) && DeleteObject(brush) && DeleteDC(dc));
  free(pixels);
  test_reset();
  puts("PASS instpaint benchmark (timing is diagnostic only)");
}
int main(int argc, char **argv) {
  setbuf(stdout, 0);
  if (argc > 1 && !strcmp(argv[1], "benchmark")) benchmark();
  else {
    clipped(argc > 1 && !strcmp(argv[1], "work"));
    repaint_semantics();
    blit_damage();
  }
  return 0;
}
