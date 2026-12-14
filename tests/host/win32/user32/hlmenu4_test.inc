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
/* Round 4 (F1): when the held drawing first reaches the leased screen. */
static DWORD hlmenu4_f1_at;
static void hlmenu4_f1_frame(void) {
  if (!hlmenu4_f1_at && gm_scan(310, 210) == hl_pack(gm_scanout_bpp, 0x00ffffu))
    hlmenu4_f1_at = ui_kernel_ticks();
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
  /* Round 4 (review F1): the hold's 200 ms deadline bounds the message
   * wait. The pending child belongs to another thread (busy or hung), so
   * this thread has no WM_PAINT to dispatch and blocks with no timer and no
   * message: the page's drawing is still published at the deadline, by the
   * wait itself (MsgWaitForMultipleObjectsEx, as GetMessage blocks).
   * Before the fix the wait slept its whole timeout with the page held. */
  {
    DWORD helper = 77005;
    CHECK(u32_thread_for(helper));
    struct u32_window *iw = u32_window(idle);
    CHECK(iw);
    DWORD saved_tid = iw->tid;
    discard(); u32_flush_now();
    iw->tid = helper;
    InvalidateRect(idle, 0, 0);
    dc = GetDC(page);
    CHECK(dc);
    gm_fill(dc, (RECT){300, 200, 340, 240}, 0x00ffff);
    CHECK(ReleaseDC(page, dc));
    u32_flush_now();
    struct u32_window *pw4 = u32_window(page);
    DWORD hold_at = pw4 ? pw4->paint_hold_at : 0, due = u32_paint_hold_due();
    BOOL held4 = hold_at && due && due <= 200 && !gm_scan_is((RECT){300, 200, 340, 240}, 0x00ffff);
    hlmenu4_f1_at = 0;
    gm_frame_hook = hlmenu4_f1_frame;
    uint64_t first_deadline;
    ui_kernel_idle_begin(UINT32_MAX); /* the wait sleeps to its deadline: no message, no timer */
    DWORD start = ui_kernel_ticks(), r = MsgWaitForMultipleObjectsEx(0, 0, 1000, QS_ALLINPUT, 0);
    unsigned waits = ui_kernel_idle_end(&first_deadline);
    gm_frame_hook = 0;
    BOOL published = gm_scan_is((RECT){300, 200, 340, 240}, 0x00ffff);
    DWORD at = hlmenu4_f1_at ? hlmenu4_f1_at - hold_at : 0xffffffffu;
    printf("TRACE fx-hlmenu4 round 4 F1: held=%d due=%u result=%u waits=%u first_deadline=+%u published=%d "
           "at=+%u ms after the hold began\n", held4, (unsigned)due, (unsigned)r, waits,
           (unsigned)(first_deadline - start), published, (unsigned)at);
    CHECK(held4 && r == W32_WAIT_TIMEOUT && waits >= 2 && first_deadline - start <= 200);
    CHECK(published && at >= 200 && at <= 220);
    iw->tid = saved_tid;
    discard(); u32_flush_now();
    CHECK(!pw4->paint_hold_at && u32_paint_hold_due() == 0xffffffffu);
    puts("PASS fx-hlmenu4 round 4 hold deadline: a page whose pending window belongs to another thread is published "
         "at the 200 ms deadline by the blocked thread's own wait, with no message and no timer");
  }
  gm_frame_hook = 0;
  w32_user_display_release((uintptr_t)launcher);
  u32_flush_now();
  /* A fresh windowed program keeps the fx-animoff model. Round 5 retains
   * private painting for pages that existed during the retired lease;
   * those pages cannot stand in for an ordinary, never-leased window. */
  CHECK(!u32_display_leased());
  UINT windowed_holds = u32_paint_holds;
  discard(); u32_flush_now();
  HWND windowed_page=gm_window(WS_VISIBLE|WS_POPUP,40,40,64,64,0,0x203040);
  HWND windowed_child=gm_window(WS_VISIBLE|WS_CHILD,40,40,16,16,windowed_page,0x00ff00);
  CHECK(windowed_page && windowed_child);
  discard();u32_flush_now();
  InvalidateRect(windowed_child, 0, 0);
  dc = GetDC(windowed_page);
  CHECK(dc);
  gm_fill(dc, (RECT){4, 4, 24, 24}, 0x0000ff);
  CHECK(ReleaseDC(windowed_page, dc));
  struct u32_window *pw = u32_window(windowed_page);
  ui_kernel_pause(20); u32_flush_now();
  BOOL windowed = pw && !pw->paint_hold_at && !pw->damage.n && u32_paint_holds == windowed_holds;
  printf("TRACE fx-hlmenu4 round 2 windowed: unheld=%d damage=%u\n", windowed, pw ? pw->damage.n : 99u);
  CHECK(windowed);
  CHECK(DestroyWindow(windowed_page));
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
