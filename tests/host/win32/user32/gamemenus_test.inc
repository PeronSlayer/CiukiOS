/* fx-gamemenus: what a full-screen game's own windows leave on its leased
 * screen (Half-Life's launcher on the trial machine, upd12h: a dialog of the
 * video page drawn only in its bottom strip, the list and combo box of a
 * dialog already closed still on the screen under the next page's texts).
 *
 * The kernel scanout keeps a FRAME's pixels until a later FRAME covers them
 * (src/kernel/core/display_present.c frame: only the damaged rectangle is
 * written, plus the other page's pending damage when flipping). This model
 * applies every admitted FRAME the same way: a partial FRAME copies its
 * rectangle from the screen copy, a whole FRAME the complete screen.
 *
 * Windows 98 reference: the screen is one surface; hiding, moving or
 * destroying a window exposes what is under it, and USER invalidates the
 * exposed part of the windows below (Wine 10.0 dlls/win32u/window.c
 * set_window_pos -> expose_window / move_window_bits, dce.c
 * invalidate_dce / expose_window_surface); their repaint puts their pixels
 * back on the screen. A window whose ancestor is hidden has an empty
 * visible region and draws nothing on the screen (dce.c get_visible_region
 * of a window that is not visible). */
static uint8_t gm_scanout[2048 * 4 * 768];
static DWORD gm_scanout_pitch, gm_scanout_bpp, gm_scanout_w, gm_scanout_h;
static UINT gm_scanout_frames;
static void (*gm_frame_hook)(void); /* fx-hlmenu4: every applied FRAME */
static void gm_scanout_frame(const struct ciuki_w32_display_args *r) {
  if (!gm_scanout_pitch || !r->address)
    return;
  DWORD x = r->count ? r->first & 0xffffu : 0, y = r->count ? r->first >> 16 : 0;
  DWORD w = r->count ? r->count & 0xffffu : gm_scanout_w, h = r->count ? r->count >> 16 : gm_scanout_h;
  if (x + w > gm_scanout_w || y + h > gm_scanout_h)
    return;
  const uint8_t *src = (const uint8_t *)(uintptr_t)r->address;
  for (DWORD row = y; row < y + h; row++)
    memcpy(gm_scanout + row * gm_scanout_pitch + x * (gm_scanout_bpp / 8),
           src + row * gm_scanout_pitch + x * (gm_scanout_bpp / 8), w * (gm_scanout_bpp / 8));
  gm_scanout_frames++;
  if (gm_frame_hook)
    gm_frame_hook();
}
static uint32_t gm_scan(LONG x, LONG y) {
  const uint8_t *p = gm_scanout + y * gm_scanout_pitch + x * (gm_scanout_bpp / 8);
  return gm_scanout_bpp == 16 ? w32_u16(p) : w32_u32(p) & 0xffffffu;
}
/* Every pixel of R on the scanout is RGB (packed in the lease layout). */
static BOOL gm_scan_is(RECT r, uint32_t rgb) {
  uint32_t want = hl_pack(gm_scanout_bpp, rgb);
  for (LONG y = r.top; y < r.bottom; y += 3)
    for (LONG x = r.left; x < r.right; x += 3)
      if (gm_scan(x, y) != want) {
        printf("gamemenus: scanout %ld,%ld is %08x, want %08x\n", (long)x, (long)y,
               (unsigned)gm_scan(x, y), (unsigned)want);
        return 0;
      }
  return 1;
}
static void gm_settle(void) {
  for (UINT i = 0; i < 6; i++) {
    discard();
    u32_flush_now();
    ui_kernel_pause(20);
  }
}
/* A window procedure that paints its whole client area in one colour on
 * WM_PAINT, as the launcher's pages and message box do (memory DC, FillRect,
 * one SRCCOPY BitBlt into the paint DC). The colour lives in GWL_USERDATA. */
static DWORD(W32API *gm_brush)(DWORD);
static BOOL(W32API *gm_delete)(DWORD);
static void gm_fill(HDC dc, RECT r, uint32_t rgb) {
  DWORD b = gm_brush((rgb & 0xffu) << 16 | (rgb & 0xff00u) | (rgb >> 16 & 0xffu)); /* 0xRRGGBB */
  CHECK(b);
  FillRect(dc, &r, (HBRUSH)(uintptr_t)b);
  gm_delete(b);
}
static LRESULT W32API gm_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_ERASEBKGND)
    return 1;
  if (m == WM_PAINT) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    uint32_t rgb = (uint32_t)GetWindowLongA(h, GWL_USERDATA);
    gm_fill(dc, c, rgb);
    EndPaint(h, &ps);
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static HWND gm_window(DWORD style, int x, int y, int w, int h, HWND parent, uint32_t rgb) {
  HWND r = CreateWindowExA(0, "gamemenus page", "", style, x, y, w, h, parent, 0, 0, 0);
  CHECK(r);
  SetWindowLongA(r, GWL_USERDATA, (LONG)rgb);
  struct u32_window *uw = u32_window(r);
  CHECK(uw);
  if (!parent)
    uw->redraw = 1;
  return r;
}
static void gm_exposure_run(DWORD bpp) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  CHECK(gm_brush && gm_delete);
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  /* The launcher page: a full-screen popup that holds the lease. */
  HWND page = gm_window(WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, 0, 0x203040);
  u32_pump();
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)page, 640, 480, bpp, &l) == 0 && l.active && l.bpp == bpp);
  gm_scanout_pitch = l.pitch;
  gm_scanout_bpp = bpp;
  gm_scanout_w = 640;
  gm_scanout_h = 480;
  memset(gm_scanout, 0x5a, sizeof(gm_scanout)); /* what the screen showed before */
  InvalidateRect(page, 0, 1);
  gm_settle();
  ui_kernel_pause(300); /* the presenter's grace period: one complete composition */
  gm_settle();
  CHECK(gm_scan_is((RECT){0, 0, 640, 480}, 0x203040));
  /* 1. A second full-screen page above it (the video modes dialog), then
   * hidden (EndDialog): the page below must be on the screen again. */
  HWND modes = gm_window(WS_POPUP, 0, 0, 640, 480, 0, 0x00ff00);
  HWND list = gm_window(WS_CHILD | WS_VISIBLE, 300, 190, 300, 180, modes, 0x000000);
  ShowWindow(modes, 5 /* SW_SHOW */);
  gm_settle();
  CHECK(gm_scan_is((RECT){0, 0, 640, 180}, 0x00ff00));
  CHECK(gm_scan_is((RECT){300, 190, 600, 370}, 0x000000));
  ShowWindow(modes, 0 /* SW_HIDE */);
  gm_settle();
  BOOL hide_ok = gm_scan_is((RECT){0, 0, 640, 480}, 0x203040);
  /* 2. The children of a hidden dialog draw nothing on the screen. */
  HDC dc = GetDC(list);
  CHECK(dc);
  gm_fill(dc, (RECT){0, 0, 300, 180}, 0x0000ff);
  ReleaseDC(list, dc);
  InvalidateRect(list, 0, 1);
  UpdateWindow(list);
  gm_settle();
  BOOL hidden_child_ok = gm_scan_is((RECT){300, 190, 600, 370}, 0x203040);
  /* 3. The message box: 320x200 centred, shown, painted, then destroyed. */
  HWND box = gm_window(WS_POPUP | WS_BORDER, 160, 140, 320, 200, 0, 0x383838);
  ShowWindow(box, 5 /* SW_SHOW */);
  UpdateWindow(box);
  gm_settle();
  BOOL box_ok = gm_scan_is((RECT){162, 142, 478, 338}, 0x383838);
  /* 4. Moved by its own WM_INITDIALOG-like MoveWindow while visible. */
  MoveWindow(box, 0, 0, 320, 200, 1);
  gm_settle();
  BOOL move_ok = gm_scan_is((RECT){2, 2, 318, 198}, 0x383838) &&
                 gm_scan_is((RECT){322, 202, 478, 338}, 0x203040);
  CHECK(DestroyWindow(box));
  gm_settle();
  BOOL destroy_ok = gm_scan_is((RECT){0, 0, 640, 480}, 0x203040);
  printf("TRACE fx-gamemenus exposure %u bpp: hide=%d hidden-child=%d box=%d move=%d destroy=%d frames=%u\n",
         (unsigned)bpp, hide_ok, hidden_child_ok, box_ok, move_ok, destroy_ok, gm_scanout_frames);
  CHECK(hide_ok && hidden_child_ok && box_ok && move_ok && destroy_ok);
  w32_user_display_release((uintptr_t)page);
  u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(modes) && DestroyWindow(page));
  discard();
  UnregisterClassA("gamemenus page", 0);
}
/* hl.exe's CODMessageBox (dialog 174: WS_POPUP | WS_BORDER | DS_SETFONT,
 * 214x123 dialog units, two owner-drawn buttons, no static control). Its
 * WM_INITDIALOG (0x43c220) centres it at 320x200 with MoveWindow, moves the
 * buttons to its bottom, then ShowWindow(SW_RESTORE) and BringWindowToTop;
 * WM_ERASEBKGND (0x43c760) and WM_PAINT (0x43c440) fill the client area
 * through a memory DC and one SRCCOPY BitBlt (the body text is DrawText
 * 0x815 into the same memory DC; this fixture has no fonts). */
static intptr_t W32API gm_box_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)wp;
  if (m == WM_INITDIALOG) {
    MoveWindow(h, 160, 140, 320, 200, 1);
    MoveWindow(GetDlgItem(h, 1), 60, 170, 90, 26, 1);
    MoveWindow(GetDlgItem(h, 2), 170, 170, 90, 26, 1);
    ShowWindow(h, 9 /* SW_RESTORE */);
    BringWindowToTop(h);
    return 1;
  }
  if (m == WM_DRAWITEM) {
    const DRAWITEMSTRUCT *d = (const DRAWITEMSTRUCT *)lp;
    gm_fill(d->hDC, d->rcItem, 0xffb418);
    return 1;
  }
  if (m == WM_ERASEBKGND || m == WM_PAINT) {
    DWORD(W32API *compatible)(DWORD) = host_gdi_proc("CreateCompatibleDC");
    DWORD(W32API *bitmap)(DWORD, int, int) = host_gdi_proc("CreateCompatibleBitmap");
    DWORD(W32API *select)(DWORD, DWORD) = host_gdi_proc("SelectObject");
    BOOL(W32API *blit)(DWORD, int, int, int, int, DWORD, int, int, DWORD) = host_gdi_proc("BitBlt");
    BOOL(W32API *delete_dc)(DWORD) = host_gdi_proc("DeleteDC");
    PAINTSTRUCT ps;
    HDC dc = m == WM_PAINT ? BeginPaint(h, &ps) : (HDC)wp;
    RECT c;
    GetClientRect(h, &c);
    DWORD memory = compatible(U32_PTR(dc)), bits = bitmap(U32_PTR(dc), c.right, c.bottom);
    CHECK(memory && bits);
    DWORD old = select(memory, bits);
    gm_fill((HDC)(uintptr_t)memory, c, 0x383838);
    CHECK(blit(U32_PTR(dc), 0, 0, c.right, c.bottom, memory, 0, 0, 0x00cc0020));
    select(memory, old);
    gm_delete(bits);
    delete_dc(memory);
    if (m == WM_PAINT)
      EndPaint(h, &ps);
    SetWindowLongA(h, 0 /* DWL_MSGRESULT */, 1);
    return 1;
  }
  return 0;
}
static void gm_box_run(DWORD bpp) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  HWND page = gm_window(WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, 0, 0x203040);
  u32_pump();
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)page, 640, 480, bpp, &l) == 0 && l.active);
  gm_scanout_pitch = l.pitch;
  gm_scanout_bpp = bpp;
  gm_scanout_w = 640;
  gm_scanout_h = 480;
  memset(gm_scanout, 0x5a, sizeof(gm_scanout));
  InvalidateRect(page, 0, 1);
  gm_settle();
  ui_kernel_pause(300);
  gm_settle();
  CHECK(gm_scan_is((RECT){0, 0, 640, 480}, 0x203040));
  static uint8_t t[512];
  size_t at = 0;
  #define GM_W16(v) do { w32_put16(t + at, (uint16_t)(v)); at += 2; } while (0)
  #define GM_W32(v) do { w32_put32(t + at, (uint32_t)(v)); at += 4; } while (0)
  #define GM_STR(s) do { for (const char *q = (s); ; q++) { GM_W16(*q); if (!*q) break; } } while (0)
  #define GM_ALIGN() do { while (at & 3) t[at++] = 0; } while (0)
  GM_W32(0x80800040u); GM_W32(0); GM_W16(2); GM_W16(0); GM_W16(0); GM_W16(214); GM_W16(123);
  GM_W16(0); GM_W16(0); GM_W16(0); GM_W16(8); GM_STR("MS Sans Serif");
  for (UINT i = 0; i < 2; i++) {
    GM_ALIGN();
    GM_W32(0x5001000bu); GM_W32(0); GM_W16(35 + 62 * i); GM_W16(74); GM_W16(48); GM_W16(14); GM_W16(1 + i);
    GM_W16(0xffff); GM_W16(0x80); GM_STR(i ? "&Cancel" : "&Ok"); GM_W16(0);
  }
  #undef GM_W16
  #undef GM_W32
  #undef GM_STR
  #undef GM_ALIGN
  CHECK(at < sizeof(t));
  HWND box = CreateDialogIndirectParamA(0, (const DLGTEMPLATE *)t, page, gm_box_proc, 0);
  CHECK(box && IsWindowVisible(box));
  struct u32_window *bw = u32_window(box);
  CHECK(bw);
  bw->redraw = 1;
  gm_settle();
  RECT wr;
  GetWindowRect(box, &wr);
  CHECK(wr.left == 160 && wr.top == 140 && wr.right == 480 && wr.bottom == 340);
  /* The whole client area (border excluded), above and beside the buttons. */
  BOOL top_ok = gm_scan_is((RECT){162, 142, 478, 300}, 0x383838);
  BOOL buttons_ok = gm_scan_is((RECT){222, 312, 248, 334}, 0xffb418) &&
                    gm_scan_is((RECT){332, 312, 358, 334}, 0xffb418);
  /* The answer: EndDialog-like hide and destroy; the page is back. */
  ShowWindow(box, 0);
  DestroyWindow(box);
  gm_settle();
  BOOL gone_ok = gm_scan_is((RECT){0, 0, 640, 480}, 0x203040);
  printf("TRACE fx-gamemenus message box %u bpp: body=%d buttons=%d closed=%d\n", (unsigned)bpp, top_ok,
         buttons_ok, gone_ok);
  CHECK(top_ok && buttons_ok && gone_ok);
  w32_user_display_release((uintptr_t)page);
  u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(page));
  discard();
  UnregisterClassA("gamemenus page", 0);
}
static void test_gamemenus_exposure(void) {
  gm_exposure_run(16);
  gm_exposure_run(32);
  gm_box_run(16);
  puts("TRACE fx-gamemenus: a hidden, moved or destroyed window of a leased full-screen program uncovers "
       "the windows below on the screen; children of a hidden dialog draw nothing");
}
