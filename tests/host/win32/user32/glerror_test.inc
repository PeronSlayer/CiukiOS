/* fx-glerror: renderer shutdown with a surviving, interactive error console.
 * Production USER, GDI, WGL (when enabled), DirectDraw and wire parser;
 * the desktop/kernel transport is the existing USER host fixture.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
extern void host_ddraw_glerror(uintptr_t hwnd, unsigned normal) __attribute__((weak));
static UINT glerror_clicks;
static void glerror_activate(HWND h) {
  CHECK(SetForegroundWindow(h));
  /* The fixture transport answers ACTIVATE requests; the desktop's later
   * focus event is delivered explicitly, as in the Alt+Tab fixtures. */
  UINT on[2] = {1, 1};
  event(u32_window(h), DESK_V3_ACTIVATE, on, 2);
  u32_pump();
  CHECK(GetForegroundWindow() == h);
}
static LRESULT W32API glerror_console_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_COMMAND && (wp & 0xffffu) == 2) {
    glerror_clicks++;
    return 0;
  }
  return gm_proc(h, m, wp, lp);
}
static void test_glerror(void) {
  if (!host_gdi_proc) return; /* input-only reuse of this fixture */
  BOOL saved_modules = host_modules, saved_real = real_gdi;
  host_modules = real_gdi = 1;
  u32_gdi = 0;
  u32_gdi_ensure();
  gm_brush = host_gdi_proc("CreateSolidBrush");
  gm_delete = host_gdi_proc("DeleteObject");
  WNDCLASSA wc = {.lpfnWndProc = glerror_console_proc, .lpszClassName = "glerror console"};
  CHECK(RegisterClassA(&wc));
  /* Reset before destroy, destroy before reset, no borrow (partial GL init),
   * borrowed CDS tuple, and a drawable with its own depth-specific lease. */
  for (UINT path = 0; path < 5; path++) {
    HWND console = CreateWindowExA(0, wc.lpszClassName, "Quake 3 Console", WS_CAPTION | WS_SYSMENU,
                                   215, 183, 541, 451, 0, 0, 0, 0);
    CHECK(console);
    SetWindowLongA(console, GWL_USERDATA, 0x123456);
    HWND edit = CreateWindowExA(0, "Edit", "", WS_CHILD | WS_VISIBLE, 6, 390, 320, 20, console,
                                (HMENU)(uintptr_t)101, 0, 0);
    HWND quit = CreateWindowExA(0, "Button", "Quit", WS_CHILD | WS_VISIBLE, 430, 390, 80, 24,
                                console, (HMENU)(uintptr_t)2, 0, 0);
    CHECK(edit && quit);
    uint8_t dm[156];
    q3_devmode(dm, 156, 0x1c0000, 800, 600, 16);
    CHECK(ChangeDisplaySettingsA(dm, 4) == 0);
    HWND carrier = 0;
    for (UINT i = 0; i < u32_window_end; i++)
      if (u32_windows[i].handle && u32_windows[i].lease.active && u32_windows[i].lease_wanted)
        carrier = u32_windows[i].handle;
    CHECK(carrier && carrier != console);
    HWND game = CreateWindowExA(WS_EX_TOPMOST, "USER fixture", "Quake 3: Arena",
                                WS_POPUP | WS_VISIBLE | WS_SYSMENU, 0, 0, 800, 600, 0, 0, 0, 0);
    CHECK(game);
    glerror_activate(game);
    struct dd_lease l = {0};
    if (path != 2) {
      CHECK(!w32_user_display_lease((uintptr_t)game, 800, 600, path == 4 ? 32 : 16, &l) && l.active);
    }
#ifdef U32_TEST_GL
    extern void ui_gl_open_hl(DWORD, DWORD);
    HDC dc = 0;
    if (!path) {
      dc = GetDC(game);
      CHECK(dc);
      ui_gl_open_hl(U32_PTR(dc), 16);
      CHECK(ui_gl_frame(U32_PTR(dc)));
      ui_gl_close();
      CHECK(ReleaseDC(game, dc));
    }
#endif
    /* A helper/child is not the last full-screen window. */
    HWND probe = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 1, 1, 0, 0, 0, 0);
    CHECK(probe && DestroyWindow(probe) && w32_user_display_mode(0));
    HWND dialog = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 800, 600, game, 0, 0, 0);
    CHECK(dialog && DestroyWindow(dialog) && w32_user_display_mode(0));
    probe = CreateWindowExA(0, "STATIC", "", WS_POPUP, -8192, -8192, 800, 600, 0, 0, 0, 0);
    CHECK(probe && DestroyWindow(probe) && w32_user_display_mode(0));
    if (path == 3) {
      HWND second = CreateWindowExA(0, "USER fixture", "second drawable", WS_POPUP,
                                    0, 0, 800, 600, 0, 0, 0, 0);
      struct dd_lease shared = {0};
      CHECK(second && !w32_user_display_lease((uintptr_t)second, 800, 600, 16, &shared));
      CHECK(shared.active && shared.token == l.token);
      CHECK(DestroyWindow(game) && w32_user_display_mode(0) && IsWindow(carrier));
      w32_user_display_poll((uintptr_t)second, &shared);
      CHECK(shared.active && shared.token == l.token);
      game = second; /* only the last drawable's destruction restores */
      CHECK(MoveWindow(game, 20, 20, 640, 480, 0));
    }
    if (!path) CHECK(ChangeDisplaySettingsA(0, 0) == 0);
    ShowWindow(game, 0);
    CHECK(DestroyWindow(game));
    CHECK(!w32_user_display_mode(0) && !IsWindow(carrier) && !u32_display_leased());
    CHECK(ChangeDisplaySettingsA(0, 0) == 0); /* repeated reset is harmless */
    HWND text = CreateWindowExA(0, "STATIC", "User Interface is version 3, expected 4",
                                WS_CHILD | WS_VISIBLE, 6, 5, 526, 30, console, 0, 0, 0);
    CHECK(text && DestroyWindow(edit));
    ShowWindow(console, 1);
    glerror_activate(console);
    InvalidateRect(console, 0, 1);
    gm_settle();
    CHECK(IsWindowVisible(console) && GetForegroundWindow() == console && !u32_display_leased());
    /* Its normal desktop surface is painted; it is no longer hidden behind
     * a live exclusive presenter. Input still dispatches in its message loop. */
    struct u32_window *w = u32_window(console);
    POINT o = u32_surface_origin(w);
    POINT c = u32_origin(w);
    const uint8_t *pixel = (const uint8_t *)w->surface.pixels +
                           (c.y - o.y + 100) * w->surface.pitch + (c.x - o.x + 100) * 4;
    CHECK((w32_u32(pixel) & 0xffffffu) == 0x123456);
    UINT clicks = glerror_clicks;
    SendMessageA(quit, 0x00f5 /* BM_CLICK */, 0, 0);
    CHECK(glerror_clicks == clicks + 1);
    CHECK(DestroyWindow(console));
    discard();
  }
  /* DirectDraw must release through the same production USER boundary. */
  for (UINT normal = 0; normal < 2; normal++) {
    HWND game = CreateWindowExA(0, "USER fixture", "DirectDraw shutdown", WS_POPUP | WS_VISIBLE,
                                0, 0, 800, 600, 0, 0, 0, 0);
    CHECK(game);
    glerror_activate(game);
    host_ddraw_glerror((uintptr_t)game, normal);
    CHECK(!u32_display_leased() && !u32_window(game)->lease_wanted);
    CHECK(DestroyWindow(game));
    discard();
  }
  CHECK(UnregisterClassA(wc.lpszClassName, 0));
  u32_set_gdi(&test_gdi);
  host_modules = saved_modules;
  real_gdi = saved_real;
  puts("PASS fx-glerror USER: CDS restore, last drawable destruction before/after borrow, depth regrant, painted console and Quit; DirectDraw RestoreDisplayMode and NORMAL");
}
