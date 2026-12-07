/* fx-hlmenu4: Half-Life's launcher under its 640x480x16 lease (trial boot
 * 151, upd13r): "the menu still flashes: while it is drawn after a switch,
 * and while it is used".
 *
 * A page is a dialog without WS_CLIPCHILDREN whose background is painted
 * from WM_ERASEBKGND inside its own BeginPaint (MFC OnEraseBkgnd; boot 151
 * "erase-validated ... handled=1"), with owner-drawn buttons drawn by the
 * page's WM_DRAWITEM, each loading its bitmaps first ("[user32] resource
 * module=... type=6" before every "[user32] ownerdraw" record): the model
 * spends 25 ms there. Every WM_PAINT is a separate dispatch, so the 17 ms
 * frame pacing published the page piece by piece. Checked on every FRAME
 * the leased screen receives (gamemenus_test.inc model, RAM path):
 *  - after a switch the screen never shows the page's background where a
 *    button belongs while the page is already on the screen;
 *  - a hovered button (the page's background under it repainted, then the
 *    button in the new colour) never shows the background between them;
 *  - a tree whose paint never comes (a child invalidated and not
 *    dispatched) is published after the bounded hold (200 ms), counted as
 *    one expired hold ("[user32] paint-hold ... expired=1").
 * Fails on the code before fx-hlmenu4 (frames between the dispatches).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define HLMENU4_PAGE 0x1040a0u
static UINT hlmenu4_frames, hlmenu4_bad, hlmenu4_watch;
static UINT hlmenu4_hover_bad;
static uint32_t hlmenu4_button_rgb = 0xffcc00u;
static void hlmenu4_frame(void) {
  if (!hlmenu4_watch)
    return;
  hlmenu4_frames++;
  uint32_t page = hl_pack(gm_scanout_bpp, HLMENU4_PAGE);
  if (gm_scan(320, 40) != page)
    return; /* the page is not on the screen yet */
  uint32_t yellow = hl_pack(gm_scanout_bpp, 0xffcc00u), orange = hl_pack(gm_scanout_bpp, 0xff8000u);
  for (UINT i = 0; i < 3; i++) {
    uint32_t at = gm_scan(120, 392 + (LONG)i * 30);
    if (at != yellow && at != orange) {
      if (hlmenu4_watch == 2) hlmenu4_hover_bad++;
      else hlmenu4_bad++;
      printf("hlmenu4: frame %u shows %08x over button %u (the page %s)\n", hlmenu4_frames, (unsigned)at, i,
             at == page ? "background" : "not yet drawn there");
      return;
    }
  }
}
static LRESULT W32API hlmenu4_page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_ERASEBKGND) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    gm_fill(dc, c, HLMENU4_PAGE);
    EndPaint(h, &ps);
    return 1;
  }
  if (m == 0x002B /* WM_DRAWITEM */) {
    const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)lp;
    ui_kernel_pause(25); /* LoadBitmap of the button's pictures */
    gm_fill(di->hDC, di->rcItem, (uint32_t)GetWindowLongA(di->hwndItem, GWL_USERDATA));
    return 1;
  }
  return DefWindowProcA(h, m, wp, lp);
}
/* The launcher's message loop: one message per dispatch, the frame pacing
 * between them (PeekMessage flushes). */
static void hlmenu4_loop(UINT turns) {
  for (UINT i = 0; i < turns; i++) {
    MSG msg;
    if (PeekMessageA(&msg, 0, 0, 0, 1))
      DispatchMessageA(&msg);
    ui_kernel_pause(2);
  }
}
static void test_hlmenu4(void) {
  if (!host_gdi_proc) return;
  BOOL saved_modules = host_modules, saved_real = real_gdi, saved_resident = resident_model_enabled;
  host_modules = real_gdi = 1;
  u32_gdi = 0; u32_gdi_ensure(); /* the production gdi32 adapter, as test_hlmenu3 */
  CHECK(u32_gdi && u32_gdi != &test_gdi);
  resident_model_enabled = 0; /* the RAM FRAME path (gamemenus_test.inc scanout model) */
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  CHECK(gm_brush && gm_delete);
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  wc.lpfnWndProc = hlmenu4_page_proc;
  wc.lpszClassName = "hlmenu4 page";
  RegisterClassA(&wc);
  HWND launcher = gm_window(WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, 0, 0x203040);
  u32_pump();
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)launcher, 640, 480, 16, &l) == 0 && l.active);
  gm_scanout_pitch = l.pitch; gm_scanout_bpp = 16; gm_scanout_w = 640; gm_scanout_h = 480;
  memset(gm_scanout, 0x5a, sizeof(gm_scanout));
  gm_frame_hook = hlmenu4_frame;
  InvalidateRect(launcher, 0, 1);
  gm_settle(); ui_kernel_pause(300); gm_settle();
  CHECK(gm_scan_is((RECT){0, 0, 640, 480}, 0x203040));
  /* The New Game page: hidden at creation, then shown. */
  HWND page = CreateWindowExA(0, "hlmenu4 page", "", WS_POPUP, 0, 0, 640, 480, launcher, 0, 0, 0);
  CHECK(page);
  u32_window(page)->redraw = 1;
  HWND buttons[3];
  for (UINT i = 0; i < 3; i++) {
    buttons[i] = CreateWindowExA(0, "Button", "", WS_VISIBLE | WS_CHILD | 0x0B /* BS_OWNERDRAW */,
                                 40, 380 + (int)i * 30, 160, 24, page, (HMENU)(uintptr_t)(1016 + i), 0, 0);
    CHECK(buttons[i]);
    SetWindowLongA(buttons[i], GWL_USERDATA, (LONG)hlmenu4_button_rgb);
  }
  u32_pump();
  hlmenu4_frames = hlmenu4_bad = hlmenu4_hover_bad = 0;
  hlmenu4_watch = 1;
  ShowWindow(page, 5 /* SW_SHOW */);
  hlmenu4_loop(64);
  gm_settle();
  UINT switch_frames = hlmenu4_frames;
  BOOL shown = gm_scan_is((RECT){0, 0, 640, 360}, HLMENU4_PAGE) && gm_scan_is((RECT){40, 380, 200, 404}, 0xffcc00) &&
               gm_scan_is((RECT){40, 440, 200, 464}, 0xffcc00);
  /* Hover: the page repaints the background under the button, then the
   * button is drawn in its highlight colour. */
  hlmenu4_watch = 2;
  UINT before = hlmenu4_frames;
  for (UINT k = 0; k < 4; k++) {
    SetWindowLongA(buttons[0], GWL_USERDATA, (LONG)(k & 1 ? 0xffcc00 : 0xff8000));
    RECT under = {40, 380, 200, 404};
    InvalidateRect(page, &under, 1);
    InvalidateRect(buttons[0], 0, 1);
    hlmenu4_loop(16);
  }
  gm_settle();
  UINT hover_frames = hlmenu4_frames - before;
  BOOL hovered = gm_scan_is((RECT){40, 380, 200, 404}, 0xffcc00);
  hlmenu4_watch = 0;
  /* A child whose WM_PAINT never comes: the page's own drawing is held at
   * most PAINT_HOLD_MS, then published. */
  UINT expired = u32_paint_hold_expired, holds = u32_paint_holds;
  HWND idle = gm_window(WS_VISIBLE | WS_CHILD, 500, 20, 40, 40, page, 0x00ff00);
  discard(); u32_flush_now();
  InvalidateRect(idle, 0, 0);
  HDC dc = GetDC(page);
  CHECK(dc);
  gm_fill(dc, (RECT){300, 200, 340, 240}, 0xff0000);
  CHECK(ReleaseDC(page, dc));
  ui_kernel_pause(20); u32_flush_now();
  BOOL held = gm_scan_is((RECT){300, 200, 340, 240}, HLMENU4_PAGE);
  ui_kernel_pause(200); u32_flush_now();
  BOOL released = gm_scan_is((RECT){300, 200, 340, 240}, 0xff0000);
  BOOL record = u32_paint_hold_expired == expired; /* counted when the hold ends */
  discard(); u32_flush_now();
  record = record && u32_paint_hold_expired == expired + 1 && u32_paint_hold_max_ms >= 200;
  printf("TRACE fx-hlmenu4 frames: switch=%u (intermediate %u) hover=%u (intermediate %u) shown=%d hovered=%d "
         "held=%d released=%d holds=%u expired=%u\n",
         switch_frames, hlmenu4_bad, hover_frames, hlmenu4_hover_bad, shown, hovered, held, released,
         u32_paint_holds - holds, u32_paint_hold_expired - expired);
  CHECK(!hlmenu4_bad && !hlmenu4_hover_bad && shown && hovered && switch_frames && hover_frames);
  CHECK(held && released && record && u32_paint_holds > holds);
  gm_frame_hook = 0;
  w32_user_display_release((uintptr_t)launcher);
  u32_flush_now();
  /* Round 2 (lead decision 1): the hold is for full-screen leases only. A
   * windowed program (no lease) keeps the fx-animoff model: the same tree
   * with a child's paint pending publishes the page's drawing at the next
   * frame, unheld. */
  CHECK(!u32_display_leased());
  UINT windowed_holds = u32_paint_holds;
  discard(); u32_flush_now();
  InvalidateRect(idle, 0, 0);
  dc = GetDC(page);
  CHECK(dc);
  gm_fill(dc, (RECT){300, 200, 340, 240}, 0x0000ff);
  CHECK(ReleaseDC(page, dc));
  struct u32_window *pw = u32_window(page);
  ui_kernel_pause(20); u32_flush_now();
  BOOL windowed = pw && !pw->paint_hold_at && !pw->damage.n && u32_paint_holds == windowed_holds;
  printf("TRACE fx-hlmenu4 round 2 windowed: unheld=%d damage=%u\n", windowed, pw ? pw->damage.n : 99u);
  CHECK(windowed);
  discard(); u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(launcher));
  discard();
  UnregisterClassA("gamemenus page", 0);
  UnregisterClassA("hlmenu4 page", 0);
  resident_model_enabled = saved_resident;
  u32_set_gdi(&test_gdi); host_modules = saved_modules; real_gdi = saved_real;
  puts("PASS fx-hlmenu4 USER: a launcher page and a hovered owner-drawn button reach the leased screen whole, "
       "never their erased background between WM_PAINT dispatches; a tree that never validates is published after the bounded hold");
}
