/* fx-gtad3d round 3 (item 1): an intro movie played through MCI into a child
 * window of a full-screen OpenGL/Direct3D window that holds the lease.
 *
 * T23 boot 187 (pid 50): the program took 640x480x16 with
 * ChangeDisplaySettings, gave its device window an OpenGL pixel format
 * (WineD3D) and played movies\Logo.mpg through DirectShow, whose video window
 * (class CiukiAVIWindow) it made a child of that window
 * (IVideoWindow::put_Owner: SetParent; put_WindowStyle: WS_CHILD). The movie
 * drew with GDI for about 25 s; USER kept the unrendered OpenGL front and
 * sent no frame (`[3d] ... frames=0`, no gdi-frame), the screen stayed black
 * and the kernel's first-frame watchdog revoked the lease.
 *
 * Windows 98: the screen is one surface; a child window's GDI output reaches
 * it, clipped to the child's visible region, whatever the program has or has
 * not presented (DirectDraw exclusive mode leaves GDI drawing on the
 * primary; the DirectShow Video Renderer's GDI path is GetDC + StretchDIBits
 * on its window, Wine 10.0 dlls/quartz/videorenderer.c). Wine 10.0 composes
 * an OpenGL window's children over it (server/window.c
 * clip_pixel_format_children). Checks, on every offer and depth:
 *   - every movie frame the driver drew is on the screen in the child's
 *     rectangle, the MPEG-1 and the AVI;
 *   - nothing around the movie changes: no black frame of the OpenGL
 *     window's neutral picture, no menu under it;
 *   - after the movie the last frame stays until the renderer's first frame,
 *     which replaces it at once (no flash in between);
 *   - "after": the renderer presented before the movie (its frames are the
 *     screen's): the movie is shown over the last frame, as GDI on a Windows
 *     98 primary, and the next renderer frame replaces it.
 * The production driver path is movie_mci.c's. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#include "../../../../sdk/win32/audio/mci.h"
extern uint32_t movie_open(const char *, uintptr_t, uint32_t) __attribute__((weak));
extern uint32_t movie_command(uint32_t, uint32_t, void *) __attribute__((weak));
extern void movie_service(uint32_t) __attribute__((weak));
extern unsigned movie_done(uint32_t *) __attribute__((weak));
extern void movie_close(void) __attribute__((weak));
extern unsigned movie_open_files(void) __attribute__((weak));
extern unsigned movie_locked(void) __attribute__((weak));
extern unsigned movie_begins(unsigned *) __attribute__((weak));
#define MV_X 256
#define MV_Y 192
#define MV_SCALE 8
static RECT mv_rect, mv_cover; /* the movie on the screen; a window above it */
static DWORD mv_around; /* packed: what the screen shows around the movie */
static unsigned mv_changed, mv_black;
static BOOL mv_in_rect(LONG x, LONG y) {
  return x >= mv_rect.left && x < mv_rect.right && y >= mv_rect.top && y < mv_rect.bottom;
}
static void mv_observe(void) {
  for (LONG y = 1; y < (LONG)hr_h; y += 7)
    for (LONG x = 1; x < (LONG)hr_w; x += 7) {
      if (mv_in_rect(x, y))
        continue;
      if (hr_at(x, y) != mv_around && !mv_changed++)
        printf("gtad3d-movie: first change at %d,%d to %08x (frames %u)\n", (int)x, (int)y, (unsigned)hr_at(x, y),
               gm_scanout_frames);
      if (!hr_at(x, y))
        mv_black++;
    }
}
/* The colour of movie pixel (SX, SY), top-down, of FRAME. MPEG: the authored
 * one-colour picture (tests/host/win32/codecs/active_fixtures.py mpeg, as
 * test_media.py checks it). AVI: MS Video 1 fill blocks with a grey palette,
 * bottom-up (tests/host/win32/media/fixtures.py video_frame). */
static DWORD mv_pixel(BOOL mpeg, DWORD frame, LONG sx, LONG sy, LONG height) {
  if (mpeg)
    return 0x828282u;
  LONG bx = sx / 4, by = (height - 1 - sy) / 4;
  DWORD c = (DWORD)((frame * 40 + (DWORD)bx * 9 + (DWORD)by * 31) % 251 + 2);
  return c << 16 | c << 8 | c;
}
static BOOL mv_frame_shown(BOOL mpeg, DWORD frame, LONG width, LONG height) {
  for (LONG sy = 1; sy < height; sy += 4)
    for (LONG sx = 1; sx < width; sx += 4) {
      LONG x = MV_X + sx * MV_SCALE + MV_SCALE / 2, y = MV_Y + sy * MV_SCALE + MV_SCALE / 2;
      if (x >= mv_cover.left && x < mv_cover.right && y >= mv_cover.top && y < mv_cover.bottom)
        continue;
      DWORD want = hl_pack(hr_bpp, mv_pixel(mpeg, frame, sx, sy, height));
      if (hr_at(x, y) != want) {
        printf("gtad3d-movie: %s frame %u at %d,%d is %08x, want %08x (offer %s bpp %u)\n", mpeg ? "mpeg" : "avi",
               (unsigned)frame, (int)x, (int)y, (unsigned)hr_at(x, y), (unsigned)want, hr_offer, (unsigned)hr_bpp);
        return 0;
      }
    }
  return 1;
}
/* DirectShow: the movie's own window becomes a child of OWNER
 * (sdk/win32/audio/active_graph.c window_owner, window_style,
 * window_position, as a program calls put_Owner, put_WindowStyle and
 * SetWindowPosition). MCI: "open ... parent OWNER style child". */
static HWND mv_open(const char *file, HWND owner, BOOL child, LONG width, LONG height) {
  CHECK(movie_open && movie_command && movie_service && movie_done && movie_close);
  uint32_t e = movie_open(file, child ? U32_PTR(owner) : 0, child ? WS_CHILD : 0);
  if (e)
    printf("gtad3d-movie: open %s error %u\n", file, (unsigned)e);
  CHECK(!e);
  struct mci_status s = {.item = MCI_DGV_STATUS_HWND};
  CHECK(!movie_command(MCI_STATUS, MCI_STATUS_ITEM, &s) && s.value);
  HWND v = (HWND)s.value;
  struct mci_put put = {.rect = {MV_X, MV_Y, width * MV_SCALE, height * MV_SCALE}};
  if (child) {
    CHECK(GetParent(v) == owner);
    CHECK(!movie_command(MCI_PUT, MCI_DGV_PUT_WINDOW | MCI_DGV_RECT, &put));
  } else {
    CHECK(SetParent(v, owner) == 0 && GetParent(v) == owner);
    SetWindowLongA(v, GWL_STYLE, (LONG)(WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN));
    CHECK(SetWindowPos(v, 0, MV_X, MV_Y, width * MV_SCALE, height * MV_SCALE, SWP_NOZORDER));
  }
  put.rect = (struct mci_rect){0, 0, width * MV_SCALE, height * MV_SCALE};
  CHECK(!movie_command(MCI_PUT, MCI_DGV_PUT_DESTINATION | MCI_DGV_RECT, &put));
  struct mci_set off = {0};
  CHECK(!movie_command(MCI_SET, MCI_SET_AUDIO | MCI_SET_OFF, &off));
  mv_rect = (RECT){MV_X, MV_Y, MV_X + width * MV_SCALE, MV_Y + height * MV_SCALE};
  return v;
}
/* Play to the end: the MCI worker's 5 ms passes, the program's thread
 * pumping its messages every 20 ms. Every frame the driver draws must be on
 * the screen before the next one. Returns the last frame. */
static DWORD mv_play(BOOL mpeg, LONG width, LONG height) {
  struct mci_play p = {0};
  CHECK(movie_command(MCI_PLAY, 0, &p) == MCI_ASYNC);
  DWORD shown = 0, last = 0xffffffffu, frames = 0;
  for (unsigned t = 0; t < 2000 && !movie_done(0); t++) {
    ui_kernel_pause(5);
    movie_service(GetTickCount());
    if (t % 4 != 3)
      continue;
    discard();
    u32_flush_now();
    struct mci_status s = {.item = MCI_STATUS_POSITION};
    CHECK(!movie_command(MCI_STATUS, MCI_STATUS_ITEM, &s));
    if (s.value == last)
      continue;
    /* The presenter has had its turn: the new frame is on the screen. */
    for (unsigned i = 0; i < 3 && !mv_frame_shown(mpeg, (DWORD)s.value, width, height); i++) {
      discard();
      u32_flush_now();
      ui_kernel_pause(1);
    }
    if (!mv_frame_shown(mpeg, (DWORD)s.value, width, height)) {
      printf("gtad3d-movie: frame %u never reached the screen\n", (unsigned)s.value);
      CHECK(!"movie frame not shown");
    }
    last = (DWORD)s.value;
    shown++;
    frames = last + 1;
  }
  uint32_t status = 0;
  CHECK(movie_done(&status) && status == MCI_NOTIFY_SUCCESSFUL);
  unsigned aborts = 0;
  CHECK(!movie_locked() && movie_begins(&aborts) == 1 && !aborts);
  printf("TRACE fx-gtad3d movie %s offer=%s bpp=%u frames_shown=%u last=%u\n", mpeg ? "mpeg" : "avi", hr_offer,
         (unsigned)hr_bpp, (unsigned)shown, (unsigned)last);
  CHECK(shown >= 2 && frames >= 2);
  return last;
}
static void mv_close(HWND v) {
  movie_close();
  hr_pump(4);
  CHECK(!IsWindow(v) && !movie_open_files());
}
static void mv_case(BOOL child, BOOL after) {
  hr_resident_home = 1;
  hr_loading(); /* the program's GDI picture on the new mode */
  hr_borrow();  /* its window is the OpenGL target of the lease */
  hr_pump(8);
  if (after) {
    hr_renderer(hr_game, HR_SCENE);
    hr_pump(4);
  }
  mv_around = hl_pack(hr_bpp, after ? HR_SCENE : HR_PICTURE);
  CHECK(hr_is((RECT){0, 0, 1024, 768}, after ? HR_SCENE : HR_PICTURE));
  mv_changed = mv_black = 0;
  hr_observe = mv_observe;
  HWND v = mv_open("movies\\logo.mpg", hr_game, child, 16, 16);
  DWORD last = mv_play(1, 16, 16);
  mv_close(v);
  CHECK(mv_frame_shown(1, last, 16, 16)); /* the last frame stays */
  v = mv_open("movies\\clip.avi", hr_game, child, 32, 16);
  last = mv_play(0, 32, 16);
  mv_close(v);
  hr_observe = 0;
  printf("TRACE fx-gtad3d movie around offer=%s bpp=%u changed=%u black=%u\n", hr_offer, (unsigned)hr_bpp,
         mv_changed, mv_black);
  CHECK(!mv_changed && !mv_black);
  CHECK(mv_frame_shown(0, last, 32, 16));
  /* Hand back: the renderer's frame replaces the movie, nothing between. */
  unsigned frames = hr_renderer_frames;
  hr_renderer(hr_game, 0x3060a0u);
  CHECK(hr_renderer_frames == frames + 1);
  CHECK(hr_is((RECT){0, 0, 1024, 768}, 0x3060a0u));
  hr_pump(6);
  CHECK(hr_is((RECT){0, 0, 1024, 768}, 0x3060a0u));
}
/* A GDI window of the program above the OpenGL window while the movie
 * plays (an error box, a console): the presenter composes the whole damage
 * then, the OpenGL window's neutral picture with its child windows on it
 * (gdi_compose_pixels), and the box above both. Closing the box exposes the
 * movie under it again. */
static void hr_case_movie_box(void) {
  hr_resident_home = 1;
  hr_loading();
  hr_borrow();
  hr_pump(8);
  mv_cover = (RECT){0};
  HWND v = mv_open("movies\\clip.avi", hr_game, 0, 32, 16);
  mv_cover = (RECT){MV_X + 128, MV_Y + 32, MV_X + 328, MV_Y + 96};
  HWND box = gm_window(WS_VISIBLE | WS_POPUP, mv_cover.left, mv_cover.top, 200, 64, hr_game, 0x00aa00);
  hr_pump(6);
  CHECK(hr_is(mv_cover, 0x00aa00));
  DWORD last = mv_play(0, 32, 16);
  CHECK(hr_is(mv_cover, 0x00aa00));
  CHECK(DestroyWindow(box));
  hr_pump(8);
  RECT outside = {mv_rect.right, mv_cover.top, mv_cover.right, mv_cover.bottom};
  mv_cover = (RECT){0};
  CHECK(mv_frame_shown(0, last, 32, 16)); /* the movie where the box was */
  CHECK(hr_is(outside, 0));               /* the OpenGL window's neutral picture */
  mv_close(v);
  hr_renderer(hr_game, HR_SCENE);
  CHECK(hr_is((RECT){0, 0, 1024, 768}, HR_SCENE));
}
static void hr_case_movie(void) { mv_case(0, 0); }
static void hr_case_movie_child(void) { mv_case(1, 0); }
static void hr_case_movie_after(void) { mv_case(0, 1); }
