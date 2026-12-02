/* fx-glerror: renderer shutdown with a surviving, interactive error console.
 * Production USER, GDI, WGL (when enabled), DirectDraw and wire parser;
 * the desktop/kernel transport is the existing USER host fixture.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
extern void host_ddraw_glerror(uintptr_t hwnd, unsigned normal) __attribute__((weak));
static UINT glerror_clicks;
static UINT glerror_copies, glerror_clears;
static HWND glerror_buffer;
static void glerror_mouse(HWND console, HWND button) {
  struct u32_window *w = u32_window(console);
  RECT b;
  CHECK(w && GetWindowRect(button, &b));
  POINT origin = u32_surface_origin(w);
  UINT motion[10] = {0, 0, 0, CIUKI_INPUT_MOTION, 0, 0, 0,
                     (UINT)((b.left + b.right) / 2 - origin.x),
                     (UINT)((b.top + b.bottom) / 2 - origin.y), 0};
  UINT down[10] = {0, 0, 0, CIUKI_INPUT_BUTTON, 0, 0, 1, 1, 0, 0};
  UINT up[10] = {0, 0, 0, CIUKI_INPUT_BUTTON, 0, 0, 1, 0, 0, 0};
  event(w, DESK_MOTION, motion, 10);
  event(w, DESK_BUTTON, down, 10);
  event(w, DESK_BUTTON, up, 10);
}
static void glerror_pump(void) {
  MSG message;
  for (UINT n = 0; n < 1000 && PeekMessageA(&message, 0, 0, 0, 1); n++) {
    TranslateMessage(&message); DispatchMessageA(&message);
  }
}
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
  if (m == WM_COMMAND && (wp & 0xffffu) == 1) {
    glerror_copies++;
    SendMessageA(glerror_buffer, 0x00b1 /* EM_SETSEL */, 0, (LPARAM)-1);
    SendMessageA(glerror_buffer, 0x0301 /* WM_COPY */, 0, 0);
    return 0;
  }
  if (m == WM_COMMAND && (wp & 0xffffu) == 3) {
    glerror_clears++;
    SetWindowTextA(glerror_buffer, "");
    return 0;
  }
  if (m == WM_COMMAND && (wp & 0xffffu) == 2) {
    glerror_clicks++;
    PostQuitMessage(0); /* Sys_Error's GetMessage loop ends here */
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
  for (UINT path = 0; path < 6; path++) {
    HWND console = CreateWindowExA(0, wc.lpszClassName, "Quake 3 Console", WS_CAPTION | WS_SYSMENU,
                                   215, 183, 541, 451, 0, 0, 0, 0);
    CHECK(console);
    SetWindowLongA(console, GWL_USERDATA, 0x123456);
    HWND edit = CreateWindowExA(0, "Edit", "", WS_CHILD | WS_VISIBLE, 6, 390, 320, 20, console,
                                (HMENU)(uintptr_t)101, 0, 0);
    HWND quit = CreateWindowExA(0, "Button", "Quit", WS_CHILD | WS_VISIBLE, 430, 390, 80, 24,
                                console, (HMENU)(uintptr_t)2, 0, 0);
    CHECK(edit && quit);
    glerror_buffer = CreateWindowExA(0, "Edit", "fixture error", WS_CHILD | WS_VISIBLE | 4 /* ES_MULTILINE */,
                                    6, 40, 510, 300, console, (HMENU)(uintptr_t)100, 0, 0);
    HWND copy = CreateWindowExA(0, "Button", "Copy", WS_CHILD | WS_VISIBLE, 250, 390, 80, 24,
                                console, (HMENU)(uintptr_t)1, 0, 0);
    HWND clear = CreateWindowExA(0, "Button", "Clear", WS_CHILD | WS_VISIBLE, 340, 390, 80, 24,
                                 console, (HMENU)(uintptr_t)3, 0, 0);
    CHECK(glerror_buffer && copy && clear);
    uint8_t dm[156];
    q3_devmode(dm, 156, 0x1c0000, 800, 600, 16);
    CHECK(ChangeDisplaySettingsA(dm, 4) == 0);
    HWND carrier = 0;
    for (UINT i = 0; i < u32_window_end; i++)
      if (u32_windows[i].handle && u32_windows[i].lease.active && u32_windows[i].lease_wanted)
        carrier = u32_windows[i].handle;
    CHECK(carrier && carrier != console);
    HWND game = CreateWindowExA(WS_EX_TOPMOST, "USER fixture", "Quake 3: Arena",
                                WS_POPUP | (path==5 ? 0 : WS_VISIBLE) | WS_SYSMENU, 0, 0, 800, 600, 0, 0, 0, 0);
    CHECK(game);
    if (path!=5) glerror_activate(game);
    UINT associations=sent_count(DESK_V3_LEASE);
    struct dd_lease l = {0};
    if (path != 2
#ifdef U32_TEST_GL
        && path != 5
#endif
       ) {
      CHECK(!w32_user_display_lease((uintptr_t)game, 800, 600, path == 4 ? 32 : 16, &l) && l.active);
    }
#ifdef U32_TEST_GL
    extern void ui_gl_open_hl(DWORD, DWORD);
    HDC dc = 0;
    if (path != 2 && path != 3) {
      dc = GetDC(game);
      CHECK(dc);
      ui_gl_open_hl(U32_PTR(dc), path == 4 ? 32 : 16);
      CHECK(ui_gl_frame(U32_PTR(dc)));
      if (path==5) { w32_user_display_poll((uintptr_t)game,&l); CHECK(l.active); }
      if (path != 5) {
        ui_gl_close();
        CHECK(ReleaseDC(game, dc));
      }
    }
#endif
    if (path==5) {
      CHECK(!IsWindowVisible(game));
      CHECK(sent_count(DESK_V3_LEASE)>associations);
      BOOL borrowed=0;
      for (UINT n=0;n<outgoing_count;n++)
        if (outgoing[n].data[1]==DESK_V3_LEASE && desk_get32(outgoing[n].data+16)==DESK_V3_LEASE_BORROW &&
            desk_get32(outgoing[n].data+8)==u32_window(game)->wire) borrowed=1;
      CHECK(borrowed); /* the hidden WGL target was associated before any activation */
    }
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
    if (path != 5) {
      if (!path) CHECK(ChangeDisplaySettingsA(0, 0) == 0);
      ShowWindow(game, 0);
      CHECK(DestroyWindow(game));
      CHECK(!w32_user_display_mode(0) && !IsWindow(carrier) && !u32_display_leased());
      if (path == 1) CHECK(ChangeDisplaySettingsA(0, 0) == 0); /* destroy before reset */
    } /* path 5: GLimp_Shutdown returned early; both windows survive */
    HWND text = CreateWindowExA(0, "STATIC", "User Interface is version 3, expected 4",
                                WS_CHILD | WS_VISIBLE, 6, 5, 526, 30, console, 0, 0, 0);
    CHECK(text && DestroyWindow(edit));
    ShowWindow(console, 1);
    glerror_activate(console);
    InvalidateRect(console, 0, 1);
    gm_settle();
    CHECK(IsWindowVisible(console) && GetForegroundWindow() == console);
    if (path == 5) CHECK(IsWindow(game) && IsWindow(carrier) && w32_user_display_mode(0) && u32_display_leased());
    else CHECK(!u32_display_leased());
    /* Its normal desktop surface is painted; it is no longer hidden behind
     * a live exclusive presenter. Input still dispatches in its message loop. */
    struct u32_window *w = u32_window(console);
    POINT o = u32_surface_origin(w);
    POINT c = u32_origin(w);
    const uint8_t *pixel = (const uint8_t *)w->surface.pixels +
                           (c.y - o.y + 35) * w->surface.pitch + (c.x - o.x + 100) * 4;
    if ((w32_u32(pixel)&0xffffffu)!=0x123456)
      fprintf(stderr,"glerror path=%u pixel=%06x format=%u pitch=%u root=%u foreground=%u\n",
              path,w32_u32(pixel)&0xffffffu,w->surface.format,w->surface.pitch,U32_PTR(w->handle),U32_PTR(GetForegroundWindow()));
    CHECK((w32_u32(pixel) & 0xffffffu) == 0x123456);
    UINT clicks = glerror_clicks;
    UINT copies = glerror_copies, clears = glerror_clears;
    glerror_mouse(console, copy); glerror_pump();
    CHECK(glerror_copies == copies + 1);
    CHECK(OpenClipboard(console));
    HANDLE copied = GetClipboardData(1 /* CF_TEXT */);
    CHECK(copied && !strcmp(GlobalLock(copied), "fixture error"));
    GlobalUnlock(copied); CHECK(CloseClipboard());
    glerror_mouse(console, clear); glerror_pump();
    CHECK(glerror_clears == clears + 1 && !GetWindowTextLengthA(glerror_buffer));
    if (path & 1) {
      CHECK(SetFocus(quit) || GetFocus() == quit);
      g12_input_event(w, CIUKI_INPUT_KEY, 0x39, 1); /* real Space down/up */
      g12_input_event(w, CIUKI_INPUT_KEY, 0x39, 0);
    } else glerror_mouse(console, quit);
    MSG message; BOOL quit_seen = 0;
    for (UINT n = 0; n < 1000 && PeekMessageA(&message, 0, 0, 0, 1); n++) {
      if (message.message == WM_QUIT) { quit_seen = 1; break; }
      TranslateMessage(&message); DispatchMessageA(&message);
    }
    CHECK(glerror_clicks == clicks + 1);
    CHECK(quit_seen);
    if (path == 5) {
#ifdef U32_TEST_GL
      ui_gl_close(); CHECK(ReleaseDC(game, dc));
#endif
      /* Model process teardown after Sys_Quit: ordinary USER cleanup, then
       * the kernel peer-death path (covered by the presenter fixture). */
      CHECK(u32_destroy(u32_window(game), U32_TEARDOWN));
      CHECK(!w32_user_display_mode(0) && !IsWindow(carrier) && !u32_display_leased());
    }
    CHECK(ChangeDisplaySettingsA(0, 0) == 0);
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
