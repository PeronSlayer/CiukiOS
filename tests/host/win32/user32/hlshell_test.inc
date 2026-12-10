/* fx-hlshell round 2: the cost of the leased screen's primary-window check
 * while a launcher menu animates (trial boot 141, Half-Life's launcher menu
 * and settings dialogs: user32.dll!primary_qualifies was user32's largest
 * item, 7377 samples in the prof64 top lists).
 *
 * The model: the launcher's 640x480 page with its child controls, a settings
 * section shown above it (a full-screen page with its own controls), the
 * hidden top-level windows a Win32 program keeps (IME, tooltip, DDE), and an
 * animation control repainting one child every frame (comctl32 SysAnimate32).
 * Before, every present ran primary_qualifies for every window slot's window
 * and for the primary window, each run walking the window list again. Now the
 * answer is kept for the generation of its inputs (display.c
 * primary_inputs_changed): frames that change nothing but pixels run no
 * qualification, and a window shown above the primary still takes the screen
 * back at once.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
extern UINT u32_primary_evaluations;
extern BOOL u32_primary_memo_off;
static uint64_t hlshell_now_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
struct hlshell_run { UINT evaluations, frames; uint64_t ns; };
/* FRAMES animation frames: the animation child repaints, then the presenter
 * runs (u32_flush_now ends in u32_display_gdi_present). */
static struct hlshell_run hlshell_frames(HWND anim, UINT frames) {
  struct hlshell_run r = {0, frames, 0};
  UINT before = u32_primary_evaluations;
  uint64_t start = hlshell_now_ns();
  for (UINT i = 0; i < frames; i++) {
    SetWindowLongA(anim, GWL_USERDATA, (LONG)(i & 1 ? 0x804020 : 0x408020));
    InvalidateRect(anim, 0, 0);
    u32_pump();
    discard(); /* Dispatch the animation's WM_PAINT, as its actual message loop does. */
    u32_flush_now();
  }
  r.ns = hlshell_now_ns() - start;
  r.evaluations = u32_primary_evaluations - before;
  return r;
}
static void test_hlshell_menu_presents(DWORD bpp) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  CHECK(gm_brush && gm_delete);
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  HWND page = gm_window(WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, 0, 0x203040);
  for (UINT i = 0; i < 24; i++)
    (void)gm_window(WS_VISIBLE | WS_CHILD, 20 + (int)(i % 4) * 150, 20 + (int)(i / 4) * 60, 140, 40, page, 0x506070);
  HWND hidden[8];
  for (UINT i = 0; i < 8; i++)
    hidden[i] = i == 3 ? gm_window(WS_POPUP, 100, 100, 200, 50, 0, 0x445566) /* a message box, shown later */
                       : gm_window(WS_POPUP, 10 * (int)i, 10, 100, 30, 0, 0x111111); /* never shown */
  u32_pump();
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)page, 640, 480, bpp, &l) == 0 && l.active && l.bpp == bpp);
  gm_scanout_pitch = l.pitch; gm_scanout_bpp = bpp; gm_scanout_w = 640; gm_scanout_h = 480;
  memset(gm_scanout, 0x5a, sizeof(gm_scanout));
  HWND section = gm_window(WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, 0, 0x00ff00);
  HWND anim = 0;
  for (UINT i = 0; i < 16; i++) {
    HWND c = gm_window(WS_VISIBLE | WS_CHILD, 30 + (int)(i % 4) * 150, 200 + (int)(i / 4) * 60, 120, 30, section, 0x0000ff);
    if (!i) anim = c;
  }
  InvalidateRect(page, 0, 1); InvalidateRect(section, 0, 1);
  gm_settle(); ui_kernel_pause(300); gm_settle();
  CHECK(gm_scan_is((RECT){0, 0, 640, 180}, 0x00ff00));
  /* Warm both paths once, then measure the same animation without and with
   * the generation memo (without: the behaviour before round 2). */
  (void)hlshell_frames(anim, 4);
  u32_primary_memo_off = 1;
  struct hlshell_run before = hlshell_frames(anim, 120);
  u32_primary_memo_off = 0;
  (void)hlshell_frames(anim, 1); /* the first frame computes the generation's answer */
  struct hlshell_run after = hlshell_frames(anim, 120);
  /* The presenter alone (u32_display_gdi_present, nothing damaged): the
   * per-present cost of the check, without the painting around it. */
  struct hlshell_run present_before = {0, 2000, 0}, present_after = {0, 2000, 0};
  u32_primary_memo_off = 1;
  UINT e0 = u32_primary_evaluations; uint64_t t0 = hlshell_now_ns();
  for (UINT i = 0; i < present_before.frames; i++) u32_display_gdi_present();
  present_before.ns = hlshell_now_ns() - t0; present_before.evaluations = u32_primary_evaluations - e0;
  u32_primary_memo_off = 0;
  u32_display_gdi_present();
  e0 = u32_primary_evaluations; t0 = hlshell_now_ns();
  for (UINT i = 0; i < present_after.frames; i++) u32_display_gdi_present();
  present_after.ns = hlshell_now_ns() - t0; present_after.evaluations = u32_primary_evaluations - e0;
  printf("COST fx-hlshell presenter %u bpp: %u presents, primary_qualifies before=%u (%.2f us per present) after=%u (%.2f us per present)\n",
         (unsigned)bpp, present_before.frames, present_before.evaluations, (double)present_before.ns / 1e3 / present_before.frames,
         present_after.evaluations, (double)present_after.ns / 1e3 / present_after.frames);
  CHECK(present_after.evaluations == 0 && present_before.evaluations >= present_before.frames);
  gm_settle();
  BOOL animated = gm_scan_is((RECT){30, 200, 150, 230}, 0x804020); /* the last frame's colour (frame 119) */
  /* A window shown above the primary takes its place on the screen at
   * once; hidden again, the section comes back (memo on). */
  UINT shown_before = u32_primary_evaluations;
  SetWindowPos(hidden[3], 0 /* HWND_TOP */, 0, 0, 0, 0, 0x0040 /* SWP_SHOWWINDOW */ | 0x0001 /* SWP_NOSIZE */ | 0x0002 /* SWP_NOMOVE */);
  gm_settle();
  BOOL note = gm_scan_is((RECT){100, 100, 300, 150}, 0x445566);
  BOOL recomputed = u32_primary_evaluations != shown_before;
  ShowWindow(hidden[3], 0);
  gm_settle();
  BOOL back = gm_scan_is((RECT){0, 0, 640, 180}, 0x00ff00);
  /* The section closed: the launcher page is the screen again. */
  CHECK(DestroyWindow(section));
  gm_settle();
  BOOL launcher = gm_scan_is((RECT){0, 0, 10, 10}, 0x203040) && gm_scan_is((RECT){20, 20, 160, 60}, 0x506070);
  printf("COST fx-hlshell menu presents %u bpp: windows=%u frames=%u primary_qualifies before=%u (%.1f per frame, %.3f ms per frame) "
         "after=%u (%.3f ms per frame)\n",
         (unsigned)bpp, 1u + 24u + 8u + 1u + 16u, before.frames, before.evaluations, (double)before.evaluations / before.frames,
         (double)before.ns / 1e6 / before.frames, after.evaluations, (double)after.ns / 1e6 / after.frames);
  printf("TRACE fx-hlshell menu %u bpp: animated=%d note=%d recomputed=%d back=%d launcher=%d\n", (unsigned)bpp, animated, note,
         recomputed, back, launcher);
  CHECK(before.evaluations >= before.frames);   /* the cost the trial profile showed: at least one per present */
  CHECK(after.evaluations == 0);                  /* nothing but pixels changed: no qualification ran */
  CHECK(animated && note && recomputed && back && launcher);
  w32_user_display_release((uintptr_t)page);
  u32_flush_now();
  gm_scanout_pitch = 0;
  for (UINT i = 0; i < 8; i++) CHECK(DestroyWindow(hidden[i]));
  CHECK(DestroyWindow(page));
  discard();
  UnregisterClassA("gamemenus page", 0);
}
static void test_hlshell_menu(void) {
  if (!host_gdi_proc) return;
  BOOL saved_modules = host_modules, saved_real = real_gdi;
  host_modules = real_gdi = 1;
  u32_gdi = 0; u32_gdi_ensure(); /* the production gdi32 adapter, as test_hltrain_sections */
  CHECK(u32_gdi && u32_gdi != &test_gdi);
  test_hlshell_menu_presents(16);
  test_hlshell_menu_presents(32);
  u32_set_gdi(&test_gdi); host_modules = saved_modules; real_gdi = saved_real;
  puts("PASS fx-hlshell round 2 USER: a launcher menu's animation frames run no primary-window qualification while the window "
       "tree is unchanged; a window shown above the primary still takes the leased screen at once (16/32 bpp)");
}
