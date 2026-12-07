/* fx-hlmenu3: Half-Life's launcher dialogs on its own lease (trial boot 147,
 * upd13q): "Load Game" and "New Game" showed a blue gradient with the cursor
 * and nothing else; the dialog's controls never appeared.
 *
 * The model follows the boot 147 records: the launcher (640x480x16 lease,
 * hwnd 62465) is the RAM back-buffered primary ("gdi-primary") because the
 * kernel offered no resident primary at the grant; the resident primary
 * appears later. The Load Game dialog (#32770, 640x480, owned by the
 * launcher, hidden at creation) has three buttons and an owner-drawn list
 * with a scroll bar child; it is shown, its handlers paint, it is closed.
 * The quit confirmation (318x198 at 161,141) follows. Production USER and
 * gdi32 against the independent VRAM model (resident_model.inc) and against
 * the RAM FRAME scanout model (gamemenus_test.inc).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static DWORD hlmenu3_pixel_rgb(unsigned bpp, uint32_t rgb) { return hl_pack(bpp, rgb); }
/* Every third pixel of R on the shown resident surface is RGB. */
static BOOL hlmenu3_shown_is(unsigned bpp, RECT r, uint32_t rgb) {
  if (!resident_model_shown) { printf("hlmenu3: nothing shown\n"); return 0; }
  DWORD want = hlmenu3_pixel_rgb(bpp, rgb);
  for (LONG y = r.top; y < r.bottom; y += 3)
    for (LONG x = r.left; x < r.right; x += 3)
      if ((resident_model_pixel((unsigned)x, (unsigned)y) & (bpp == 32 ? 0xffffffu : 0xffffu)) != want) {
        printf("hlmenu3: shown %ld,%ld is %08x, want %08x\n", (long)x, (long)y,
               (unsigned)resident_model_pixel((unsigned)x, (unsigned)y), (unsigned)want);
        return 0;
      }
  return 1;
}
static void hlmenu3_settle(void) {
  for (UINT i = 0; i < 8; i++) {
    discard();
    u32_flush_now();
    ui_kernel_pause(20);
  }
}
struct hlmenu3_dialog { HWND dialog, buttons[3], list, scroll; };
/* The MFC page (CDialog with OnEraseBkgnd and owner-drawn CButtons): the
 * background is painted from WM_ERASEBKGND inside its own BeginPaint (the
 * window is validated there: "erase-validated ... handled=1" in boot 147),
 * WM_PAINT finds nothing left, and each BS_OWNERDRAW button asks the page
 * to draw it (WM_DRAWITEM). The button colour lives in its GWL_USERDATA. */
static LRESULT W32API hlmenu3_page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_ERASEBKGND) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    gm_fill(dc, c, (uint32_t)GetWindowLongA(h, GWL_USERDATA));
    EndPaint(h, &ps);
    return 1;
  }
  if (m == WM_PAINT) { /* area3d-r2: WM_PAINT copies the whole background too */
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    gm_fill(dc, c, (uint32_t)GetWindowLongA(h, GWL_USERDATA));
    EndPaint(h, &ps);
    return 0;
  }
  if (m == 0x002B /* WM_DRAWITEM */) {
    const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)lp;
    gm_fill(di->hDC, di->rcItem, (uint32_t)GetWindowLongA(di->hwndItem, GWL_USERDATA));
    return 1;
  }
  return DefWindowProcA(h, m, wp, lp);
}
/* The Load Game dialog: hidden at creation, owned by the launcher. MFC
 * (HL's launcher) sizes it to the screen in OnInitDialog while hidden. */
static struct hlmenu3_dialog hlmenu3_load_game(HWND launcher, UINT mfc) {
  struct hlmenu3_dialog d;
  d.dialog = CreateWindowExA(0, mfc ? "hlmenu3 page" : "gamemenus page", "", WS_POPUP | WS_CLIPCHILDREN,
                             0, 0, mfc ? 400 : 640, mfc ? 300 : 480, launcher, 0, 0, 0);
  CHECK(d.dialog);
  SetWindowLongA(d.dialog, GWL_USERDATA, (LONG)0x1040a0); /* the blue page */
  struct u32_window *uw = u32_window(d.dialog);
  CHECK(uw);
  uw->redraw = 1;
  for (UINT i = 0; i < 3; i++) {
    if (mfc) {
      d.buttons[i] = CreateWindowExA(0, "Button", "Load", WS_VISIBLE | WS_CHILD | 0x0B /* BS_OWNERDRAW */,
                                     40, 380 + (int)i * 30, 160, 24, d.dialog, (HMENU)(uintptr_t)(1000 + i), 0, 0);
      CHECK(d.buttons[i]);
      SetWindowLongA(d.buttons[i], GWL_USERDATA, (LONG)0xffcc00);
    } else
      d.buttons[i] = gm_window(WS_VISIBLE | WS_CHILD, 40, 380 + (int)i * 30, 160, 24, d.dialog, 0xffcc00);
  }
  d.list = gm_window(WS_VISIBLE | WS_CHILD | WS_CLIPCHILDREN, 240, 100, 360, 300, d.dialog, 0x000000);
  d.scroll = gm_window(WS_VISIBLE | WS_CHILD, 340, 0, 20, 300, d.list, 0x808080);
  if (mfc) {
    /* The desktop's first placement of the hidden window (boot 147:
     * "[desktop] window-thread ... window=6" before the show), then
     * OnInitDialog's MoveWindow to the full screen, still hidden. The
     * surface follows the window (u32_resize: drawn = the carried bits and
     * the paper, as "lease-expose ... new=0,0-640,480" at the show). */
    UINT placed[] = {400, 300, 1, 77, 0, 0, 2 /* hidden */, 1};
    event(uw, DESK_CONFIGURE, placed, 8);
    u32_pump();
    uw = u32_window(d.dialog);
    CHECK(uw && uw->serial);
    CHECK(SetWindowPos(d.dialog, 0, 0, 0, 640, 480, 0x0004 /* SWP_NOZORDER */ | 0x0010 /* SWP_NOACTIVATE */));
    u32_pump();
    if (mfc == 1) { /* boot 147: the desktop's answer arrives while the dialog is still hidden */
      UINT sized[] = {640, 480, 1, 78, 0, 0, 2 /* hidden */, 1};
      event(uw, DESK_CONFIGURE, sized, 8);
      u32_pump();
      uw = u32_window(d.dialog);
      CHECK(uw && uw->surface.width == 640 && uw->surface.height == 480);
    }
  }
  return d;
}
static BOOL hlmenu3_dialog_shown(unsigned bpp, BOOL resident, RECT *bad) {
  struct { RECT r; uint32_t rgb; } parts[] = {
      {{0, 0, 640, 90}, 0x1040a0},       /* the page above the list */
      {{0, 100, 230, 370}, 0x1040a0},    /* left of the list */
      {{40, 380, 200, 404}, 0xffcc00},   /* the first button */
      {{40, 440, 200, 464}, 0xffcc00},   /* the third button */
      {{240, 100, 580, 400}, 0x000000},  /* the list */
      {{580, 100, 600, 400}, 0x808080},  /* its scroll bar */
  };
  for (UINT i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
    BOOL ok = resident ? hlmenu3_shown_is(bpp, parts[i].r, parts[i].rgb) : gm_scan_is(parts[i].r, parts[i].rgb);
    if (!ok) { if (bad) *bad = parts[i].r; return 0; }
  }
  return 1;
}
static BOOL hlmenu3_launcher_shown(unsigned bpp, BOOL resident) {
  if (resident)
    return hlmenu3_shown_is(bpp, (RECT){0, 0, 640, 90}, 0x203040) &&
           hlmenu3_shown_is(bpp, (RECT){40, 100, 200, 130}, 0x506070) &&
           hlmenu3_shown_is(bpp, (RECT){300, 300, 640, 480}, 0x203040);
  return gm_scan_is((RECT){0, 0, 640, 90}, 0x203040) && gm_scan_is((RECT){40, 100, 200, 130}, 0x506070) &&
         gm_scan_is((RECT){300, 300, 640, 480}, 0x203040);
}
/* One run: the launcher, the Load Game dialog shown and closed, the quit
 * confirmation shown and closed. RESIDENT selects the VRAM model (a late
 * resident primary, as on the T23) or the RAM FRAME path. */
static BOOL hlmenu3_run(unsigned bpp, BOOL resident, BOOL late_primary, UINT mfc, UINT topmost) {
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  CHECK(gm_brush && gm_delete);
  WNDCLASSA wc = {0};
  wc.lpfnWndProc = gm_proc;
  wc.lpszClassName = "gamemenus page";
  RegisterClassA(&wc);
  wc.lpfnWndProc = hlmenu3_page_proc;
  wc.lpszClassName = "hlmenu3 page";
  RegisterClassA(&wc);
  if (resident) {
    resident_model_reset();
    resident_model_bpp = bpp;
    resident_model_refuse_primary = late_primary;
  }
  HWND launcher = gm_window(WS_VISIBLE | WS_POPUP | WS_CLIPCHILDREN, 0, 0, 640, 480, 0, 0x203040);
  HWND menu = gm_window(WS_VISIBLE | WS_CHILD, 40, 100, 160, 30, launcher, 0x506070);
  (void)gm_window(WS_VISIBLE | WS_CHILD, 40, 140, 160, 30, launcher, 0x506070);
  /* TOPMOST 1: the cooperative window is WS_EX_TOPMOST (DirectDraw's
   * exclusive full-screen window on Windows, Wine 10.0 wined3d
   * swapchain.c setup_fullscreen; Worms Armageddon's WAGame frame; the
   * desktop's Half-Life launcher model, v3_test.c) before its pages are
   * created; they are created without the bit and never restacked
   * (ShowWindow leaves the stacking to the desktop). TOPMOST 2: the bit
   * appears on the frame after the page exists without a restack, a state
   * Windows never has: the presenter still ranks an owner below the windows
   * it owns (display.c stacked_above). */
  if (topmost == 1)
    CHECK(SetWindowPos(launcher, HWND_TOPMOST, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010 /* NOSIZE NOMOVE NOACTIVATE */));
  u32_pump();
  struct dd_lease l;
  CHECK(w32_user_display_lease((uintptr_t)launcher, 640, 480, bpp, &l) == 0 && l.active && l.bpp == bpp);
  if (!resident) {
    gm_scanout_pitch = l.pitch; gm_scanout_bpp = bpp; gm_scanout_w = 640; gm_scanout_h = 480;
    memset(gm_scanout, 0x5a, sizeof(gm_scanout));
  }
  InvalidateRect(launcher, 0, 1);
  hlmenu3_settle(); ui_kernel_pause(300); hlmenu3_settle();
  struct u32_window *lw = u32_window(launcher);
  CHECK(lw);
  BOOL primary = u32_display_target(lw) != &lw->surface;
  if (resident && late_primary) {
    resident_model_refuse_primary = 0; /* the accelerator finished its initialisation */
    InvalidateRect(menu, 0, 1);
    hlmenu3_settle();
  }
  BOOL launcher_first = hlmenu3_launcher_shown(bpp, resident);
  /* Load Game. */
  struct hlmenu3_dialog d = hlmenu3_load_game(launcher, mfc);
  u32_pump();
  if (topmost == 2) {
    u32_window(launcher)->exstyle |= WS_EX_TOPMOST;
    u32_window(d.dialog)->exstyle &= ~(DWORD)WS_EX_TOPMOST;
  }
  ShowWindow(d.dialog, 5 /* SW_SHOW */);
  hlmenu3_settle();
  RECT bad = {0, 0, 0, 0};
  BOOL dialog = hlmenu3_dialog_shown(bpp, resident, &bad);
  /* A button repaints (hover highlight), then the list (a selection). */
  SetWindowLongA(d.buttons[0], GWL_USERDATA, (LONG)0xff8000);
  InvalidateRect(d.buttons[0], 0, 0);
  SetWindowLongA(d.list, GWL_USERDATA, (LONG)0x004000);
  InvalidateRect(d.list, 0, 0);
  hlmenu3_settle();
  BOOL repaint = resident ? hlmenu3_shown_is(bpp, (RECT){40, 380, 200, 404}, 0xff8000) &&
                                hlmenu3_shown_is(bpp, (RECT){240, 100, 580, 400}, 0x004000) &&
                                hlmenu3_shown_is(bpp, (RECT){580, 100, 600, 400}, 0x808080)
                          : gm_scan_is((RECT){40, 380, 200, 404}, 0xff8000) &&
                                gm_scan_is((RECT){240, 100, 580, 400}, 0x004000) &&
                                gm_scan_is((RECT){580, 100, 600, 400}, 0x808080);
  /* Cancel: the dialog is destroyed and the launcher shows again. */
  CHECK(DestroyWindow(d.dialog));
  hlmenu3_settle();
  BOOL back = hlmenu3_launcher_shown(bpp, resident);
  /* The quit confirmation (318x198 at 161,141, owned by the launcher). */
  HWND quit = CreateWindowExA(0, "gamemenus page", "", WS_POPUP | WS_CLIPCHILDREN, 161, 141, 318, 198, launcher, 0, 0, 0);
  CHECK(quit);
  SetWindowLongA(quit, GWL_USERDATA, (LONG)0x00ff00);
  u32_window(quit)->redraw = 1;
  HWND ok = gm_window(WS_VISIBLE | WS_CHILD, 72, 170, 68, 24, quit, 0xff0000);
  (void)ok;
  ShowWindow(quit, 5);
  hlmenu3_settle();
  BOOL quit_shown = resident ? hlmenu3_shown_is(bpp, (RECT){165, 145, 475, 300}, 0x00ff00) &&
                                   hlmenu3_shown_is(bpp, (RECT){161 + 72, 141 + 170, 161 + 140, 141 + 194}, 0xff0000) &&
                                   hlmenu3_shown_is(bpp, (RECT){0, 0, 640, 90}, 0x203040)
                             : gm_scan_is((RECT){165, 145, 475, 300}, 0x00ff00) &&
                                   gm_scan_is((RECT){161 + 72, 141 + 170, 161 + 140, 141 + 194}, 0xff0000) &&
                                   gm_scan_is((RECT){0, 0, 640, 90}, 0x203040);
  CHECK(DestroyWindow(quit));
  hlmenu3_settle();
  BOOL quit_closed = hlmenu3_launcher_shown(bpp, resident);
  printf("TRACE fx-hlmenu3 %s %u bpp%s%s%s: primary=%d launcher=%d dialog=%d (bad %ld,%ld-%ld,%ld) repaint=%d back=%d "
         "quit=%d quit_closed=%d copies=%u writes=%u\n",
         resident ? "resident" : "ram", bpp, late_primary ? " late primary" : "", mfc == 1 ? " mfc" : mfc == 2 ? " mfc resized at show" : "", topmost == 1 ? " topmost owner" : topmost == 2 ? " owner bit without restack" : "", primary, launcher_first, dialog,
         (long)bad.left, (long)bad.top, (long)bad.right, (long)bad.bottom, repaint, back, quit_shown, quit_closed,
         resident_model_copies, resident_model_writes);
  w32_user_display_release((uintptr_t)launcher);
  u32_flush_now();
  gm_scanout_pitch = 0;
  CHECK(DestroyWindow(launcher));
  discard();
  UnregisterClassA("gamemenus page", 0);
  UnregisterClassA("hlmenu3 page", 0);
  return launcher_first && dialog && repaint && back && quit_shown && quit_closed;
}
/* The stacking Windows keeps (Microsoft Learn, Window Features: "An owned
 * window is always above its owner", "All topmost windows appear in the
 * z-order before any non-topmost windows", "When an application creates a
 * window, the system puts it at the top of the z-order for windows of the
 * same type"; Wine 10.0 server/window.c link_window; Extended Window
 * Styles, WS_EX_TOPMOST: "To add or remove this style, use the SetWindowPos
 * function"; Wine 10.0 win32u/window.c set_window_long). */
/* EnumWindows lists the top-level windows from the top of the Z order
 * (Microsoft Learn, EnumWindows); the place of each hwnd in that list. */
static HWND hlmenu3_order_of[2];
static int hlmenu3_order_at[2], hlmenu3_order_n;
static BOOL W32API hlmenu3_order(HWND h, LPARAM l) {
  (void)l;
  for (int i = 0; i < 2; i++)
    if (h == hlmenu3_order_of[i]) hlmenu3_order_at[i] = hlmenu3_order_n;
  hlmenu3_order_n++;
  return 1;
}
static void test_hlmenu3_stacking(void) {
  HWND frame = CreateWindowExA(0, "USER fixture", "frame", WS_POPUP, 0, 0, 640, 480, 0, 0, 0, 0);
  CHECK(frame && SetWindowPos(frame, HWND_TOPMOST, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010));
  CHECK(GetWindowLongA(frame, GWL_EXSTYLE) & WS_EX_TOPMOST);
  /* A page the frame owns is created topmost, above the frame. */
  HWND page = CreateWindowExA(0, "USER fixture", "page", WS_POPUP, 0, 0, 640, 480, frame, 0, 0, 0);
  CHECK(page && GetWindow(page, 4 /* GW_OWNER */) == frame);
  CHECK(GetWindowLongA(page, GWL_EXSTYLE) & WS_EX_TOPMOST);
  CHECK(u32_window(page)->z > u32_window(frame)->z);
  /* The band-first rankings (EnumWindows, WindowFromPoint, the presenter)
   * put the page above the frame too: before fx-hlmenu3 they listed the
   * topmost frame first. */
  hlmenu3_order_of[0] = page; hlmenu3_order_of[1] = frame;
  hlmenu3_order_at[0] = hlmenu3_order_at[1] = -1; hlmenu3_order_n = 0;
  CHECK(EnumWindows(hlmenu3_order, 0) && hlmenu3_order_at[0] >= 0 && hlmenu3_order_at[1] > hlmenu3_order_at[0]);
  /* A window it does not own goes to the top of the non-topmost band. */
  HWND other = CreateWindowExA(0, "USER fixture", "other", WS_POPUP, 0, 0, 100, 100, 0, 0, 0, 0);
  CHECK(other && !(GetWindowLongA(other, GWL_EXSTYLE) & WS_EX_TOPMOST));
  CHECK(u32_window(other)->z < u32_window(frame)->z && u32_window(other)->z < u32_window(page)->z);
  /* SetWindowLong does not change the band. */
  SetWindowLongA(other, GWL_EXSTYLE, GetWindowLongA(other, GWL_EXSTYLE) | WS_EX_TOPMOST);
  CHECK(!(GetWindowLongA(other, GWL_EXSTYLE) & WS_EX_TOPMOST));
  SetWindowLongA(frame, GWL_EXSTYLE, GetWindowLongA(frame, GWL_EXSTYLE) & ~WS_EX_TOPMOST);
  CHECK(GetWindowLongA(frame, GWL_EXSTYLE) & WS_EX_TOPMOST);
  /* SetWindowPos(HWND_NOTOPMOST) takes the owned windows along. */
  CHECK(SetWindowPos(frame, HWND_NOTOPMOST, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010));
  CHECK(!(GetWindowLongA(frame, GWL_EXSTYLE) & WS_EX_TOPMOST) && !(GetWindowLongA(page, GWL_EXSTYLE) & WS_EX_TOPMOST));
  CHECK(u32_window(page)->z > u32_window(frame)->z);
  CHECK(DestroyWindow(other) && DestroyWindow(frame) && !IsWindow(page));
  discard();
  puts("PASS fx-hlmenu3 stacking: a window owned by a topmost window is created topmost above it, an unowned one "
       "below the topmost band, SetWindowLong keeps WS_EX_TOPMOST, HWND_NOTOPMOST takes the owned windows along");
}
static void test_hlmenu3(void) {
  if (!host_gdi_proc) return;
  BOOL saved_modules = host_modules, saved_real = real_gdi;
  host_modules = real_gdi = 1;
  u32_gdi = 0; u32_gdi_ensure(); /* the production gdi32 adapter, as test_hltrain_sections */
  CHECK(u32_gdi && u32_gdi != &test_gdi);
  UINT failed = 0;
  test_hlmenu3_stacking();
  /* MFC 0: shown at its final size; 1: resized while hidden (boot 147);
   * 2: resized when shown (the surface catches up at the erase's
   * ReleaseDC). Cases 3 and 4: case 1 under a WS_EX_TOPMOST owner (boot
   * 147: TOPMOST 1), and with the owner's bit set without a restack. */
  for (unsigned c = 0; c < 5; c++)
    for (unsigned bpp = 16; bpp <= 32; bpp += 16) failed += !hlmenu3_run(bpp, 0, 0, c >= 3 ? 1 : c, c >= 3 ? c - 2 : 0);
  resident_model_enabled = 1;
  for (unsigned c = 0; c < 5; c++)
    for (unsigned bpp = 16; bpp <= 32; bpp += 16) {
      /* boot 147: gdi-primary in RAM, the resident primary later */
      failed += !hlmenu3_run(bpp, 1, 1, c >= 3 ? 1 : c, c >= 3 ? c - 2 : 0);
      /* a resident primary from the grant */
      failed += !hlmenu3_run(bpp, 1, 0, c >= 3 ? 1 : c, c >= 3 ? c - 2 : 0);
    }
  resident_model_reset(); resident_model_enabled = 0;
  u32_set_gdi(&test_gdi); host_modules = saved_modules; real_gdi = saved_real;
  printf("TRACE fx-hlmenu3 failed cases=%u\n", failed);
  CHECK(!failed);
  puts("PASS fx-hlmenu3 USER: the launcher's full-screen Load Game dialog (buttons, owner-drawn list, scroll bar) and its "
       "quit confirmation reach the leased screen and leave it to the launcher when closed (RAM and resident paths, 16/32 bpp; "
       "pages sized before or at the show, under a WS_EX_TOPMOST launcher)");
}
