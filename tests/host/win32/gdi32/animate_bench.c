/* area3d round 2: the cost of one frame of a transparent comctl32 animation
 * (Half-Life's launcher title, media\logo.avi, 640x100 MS-RLE8 at 24 fps)
 * through the production gdi32, as Wine 10.0 dlls/comctl32/animate.c
 * ANIMATE_PaintFrame and ANIMATE_TransparentBlt draw it on a 16-bit window
 * DC: SetDIBits of the decoded 8-bit frame into a compatible bitmap, the
 * background fill, the colour-to-monochrome mask, SRCAND twice, SRCPAINT
 * and the final SRCCOPY to the window. Frames are synthetic (a moving bar on
 * a key-coloured field); no game data.
 * `animate_bench [frames]` prints ms per frame and ms/s at 24 fps, and a
 * checksum of the window so two engines can be compared.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifdef HLPAINT3_USER
#define _GNU_SOURCE
#endif
#include "support.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
extern int W32API SetDIBits(HDC, HBITMAP, unsigned, unsigned, const void *, const BITMAPINFO *, unsigned);
static void no_damage(void *unused, const RECT *r) {
  (void)unused;
  (void)r;
}
static uint64_t now_ns(void) {
  struct timespec t;
  assert(!clock_gettime(CLOCK_MONOTONIC, &t));
  return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
#define FW 640
#define FH 100
static struct {
  BITMAPINFOHEADER h;
  RGBQUAD colors[256];
} info;
static uint8_t frame[FW * FH];
static void make_frame(unsigned n) {
  for (unsigned y = 0; y < FH; y++)
    for (unsigned x = 0; x < FW; x++) {
      unsigned bar = (x + n * 7) % 160 < 60 && y > 20 && y < 80;
      frame[y * FW + x] = bar ? (uint8_t)(1 + (x + y) % 200) : 0; /* index 0: key */
    }
}
/* Time spent in each step, summed over the frames. */
enum { T_SETDIBITS, T_FILL, T_MASK, T_SRCAND1, T_SRCAND2, T_SRCPAINT, T_WINDOW, T_STEPS };
static uint64_t steps[T_STEPS];
static const char *const step_names[T_STEPS] = {"SetDIBits-8-to-565", "PatBlt-fill", "BitBlt-565-to-mono",
                                                 "BitBlt-mono-SRCAND-source", "BitBlt-mono-SRCAND-dest",
                                                 "BitBlt-SRCPAINT", "BitBlt-SRCCOPY-window"};
static uint64_t mark;
static void lap(unsigned step) {
  uint64_t t = now_ns();
  steps[step] += t - mark;
  mark = t;
}
/* ANIMATE_TransparentBlt */
static void transparent_blt(HDC dest, HDC source, COLORREF key) {
  HDC mask_dc = CreateCompatibleDC(dest);
  HBITMAP mask = CreateBitmap(FW, FH, 1, 1, 0);
  HGDIOBJ old = SelectObject(mask_dc, mask);
  SetBkColor(source, key);
  mark = now_ns();
  assert(BitBlt(mask_dc, 0, 0, FW, FH, source, 0, 0, SRCCOPY));
  lap(T_MASK);
  SetBkColor(source, 0);
  SetTextColor(source, 0xffffff);
  assert(BitBlt(source, 0, 0, FW, FH, mask_dc, 0, 0, SRCAND));
  lap(T_SRCAND1);
  SetBkColor(dest, 0xffffff);
  SetTextColor(dest, 0);
  mark = now_ns();
  assert(BitBlt(dest, 0, 0, FW, FH, mask_dc, 0, 0, SRCAND));
  lap(T_SRCAND2);
  assert(BitBlt(dest, 0, 0, FW, FH, source, 0, 0, SRCPAINT));
  lap(T_SRCPAINT);
  SelectObject(mask_dc, old);
  DeleteObject(mask);
  DeleteDC(mask_dc);
}
/* The engine switch of the ported gdi32 (absent from older trees). */
extern int gdi_wine_engine __attribute__((weak));
#ifdef HLPAINT3_USER
static void publish_frame(HDC);
#endif
static uint64_t run(unsigned frames, uint64_t *checksum) {
  static uint16_t screen[640 * 480];
  memset(screen, 0, sizeof(screen));
  memset(steps, 0, sizeof(steps));
  struct w32_dib target = {.bits=(void *)screen,.width=640,.height=480,.pitch=1280,
                           .size=sizeof(screen),.bpp=16,.top_down=1};
  target.masks[0] = 0xf800;
  target.masks[1] = 0x7e0;
  target.masks[2] = 0x1f;
  HDC window = w32_gdi_surface_dc(&target, (POINT){0, 0}, no_damage, 0);
  assert(window);
  info.h = (BITMAPINFOHEADER){40, FW, FH, 1, 8, 0, 0, 0, 0, 256, 0};
  for (unsigned i = 0; i < 256; i++)
    info.colors[i] = (RGBQUAD){(uint8_t)(i * 37), (uint8_t)(i * 11), (uint8_t)(255 - i), 0};
  info.colors[0] = (RGBQUAD){200, 128, 0, 0}; /* the key: RGB(0,128,200), not exact in 565 */
  HBRUSH background = CreateSolidBrush(0x00203040);
  HBITMAP previous = CreateCompatibleBitmap(window, FW, FH);
  assert(background && previous);
  uint64_t total = 0;
  COLORREF key = (COLORREF)-1;
  for (unsigned n = 0; n < frames; n++) {
    make_frame(n);
    uint64_t t0 = now_ns();
    /* ANIMATE_PaintFrame */
    HDC memory = CreateCompatibleDC(window);
    HGDIOBJ old = SelectObject(memory, previous);
    mark = now_ns();
    assert(SetDIBits(memory, previous, 0, FH, frame, (const BITMAPINFO *)&info, 0) == FH);
    lap(T_SETDIBITS);
    if (key == (COLORREF)-1)
      key = GetPixel(memory, 0, 0);
    HDC final_dc = CreateCompatibleDC(window);
    HBITMAP final_bitmap = CreateCompatibleBitmap(window, FW, FH);
    HGDIOBJ old2 = SelectObject(final_dc, final_bitmap);
    HGDIOBJ old_brush = SelectObject(final_dc, background);
    mark = now_ns();
    assert(PatBlt(final_dc, 0, 0, FW, FH, PATCOPY)); /* FillRect */
    lap(T_FILL);
    SelectObject(final_dc, old_brush);
    transparent_blt(final_dc, memory, key);
    SelectObject(final_dc, old2);
    SelectObject(memory, final_bitmap);
    DeleteDC(final_dc);
    DeleteObject(previous);
    previous = final_bitmap;
    mark = now_ns();
    assert(BitBlt(window, 0, 70, FW, FH, memory, 0, 0, SRCCOPY));
    lap(T_WINDOW);
#ifdef HLPAINT3_USER
    publish_frame(window);
#endif
    SelectObject(memory, old);
    DeleteDC(memory);
    total += now_ns() - t0;
  }
  for (unsigned i = 0; i < T_STEPS; i++)
    printf("STEP %s us_per_frame=%llu\n", step_names[i], (unsigned long long)(steps[i] / frames / 1000u));
  uint64_t sum = 1469598103934665603ull;
  for (unsigned i = 0; i < 640 * 480; i++)
    sum = (sum ^ screen[i]) * 1099511628211ull;
  /* Integers only: the scalar build has no SSE for printf's doubles. */
  unsigned long long us = (unsigned long long)(total / frames / 1000u);
  printf("ANIMATE frames=%u us_per_frame=%llu ms_per_s_at_24fps=%llu.%llu window_fnv=%016llx\n", frames, us,
         us * 24 / 1000, us * 24 / 100 % 10, (unsigned long long)sum);
  DeleteObject(previous);
  DeleteObject(background);
  DeleteDC(window);
  *checksum = sum;
  return total;
}
#ifdef HLPAINT3_REPLAY
#include "hlpaint3.inc"
#else
int main(int argc, char **argv) {
  unsigned frames = argc > 1 ? (unsigned)atoi(argv[1]) : 240;
  uint64_t sum;
  if (argc > 2 && !strcmp(argv[2], "compare")) {
    /* The same frames through the per-pixel engine, then the Wine engine:
     * equal pictures, and the Wine engine at least three times faster. */
    assert(&gdi_wine_engine);
    uint64_t old_sum, new_sum;
    gdi_wine_engine = 0;
    printf("ENGINE per-pixel\n");
    uint64_t old_ns = run(frames, &old_sum);
    gdi_wine_engine = 1;
    printf("ENGINE wine\n");
    uint64_t new_ns = run(frames, &new_sum);
    printf("ANIMATE factor=%llu.%llux\n", (unsigned long long)(old_ns / new_ns),
           (unsigned long long)(old_ns * 10 / new_ns % 10));
    assert(old_sum == new_sum);
    assert(new_ns * 3 < old_ns);
    test_reset();
    puts("PASS animate bench compare");
    return 0;
  }
  run(frames, &sum);
  test_reset();
  puts("PASS animate bench");
  return 0;
}
#endif
