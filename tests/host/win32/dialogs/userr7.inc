/* fx-userr7: independent regression for each review finding. The harness uses
 * production USER/GDI and kernel queues; every mode starts in a fresh process. */
static UINT r7_case, r7_queries, r7_destroy, r7_nccreate, r7_nc, r7_erase;
static HWND r7_redirect, r7_seen;
static DWORD r7_hook_style, r7_hook_ex;
static LPARAM r7_other;
static BOOL r7_region_shaped, r7_region_hole, r7_validate_patch;
static RECT r7_later = {30, 20, 40, 30};
static LRESULT W32API r7_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_GETMINMAXINFO) {
    r7_queries++;
    MINMAXINFO *mmi = (MINMAXINFO *)lp;
    if (r7_case == 3 || r7_case == 5 || r7_case == 9) {
      mmi->ptMinTrackSize = (POINT){r7_case == 3 ? 20 : r7_case == 5 ? 200 : 100, 20};
      mmi->ptMaxTrackSize = (POINT){1500, 1000};
    } else if (r7_case == 4)
      mmi->ptMinTrackSize.x = 3000;
  }
  if (m == WM_NCCREATE) {
    r7_nccreate++;
    if (r7_case == 10) {
      CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
      if (cs->lpCreateParams) {
        cs->lpszName = "edited create text";
        return DefWindowProcA(h, m, wp, lp);
      }
      SetWindowTextA(h, "explicit text");
      return 1;
    }
  }
  if (m == WM_DESTROY) r7_destroy++;
  if (m == WM_ACTIVATEAPP) r7_other = lp;
  if (m == WM_ACTIVATE && wp && r7_redirect) {
    HWND next = r7_redirect;
    r7_redirect = 0;
    u32_activate(u32_window(next), 1, 1);
    return 0;
  }
  if (m == 0x85) {
    r7_nc++;
    if (r7_case == 12 || r7_case == 13) {
      RECT wr;
      GetWindowRect(h, &wr);
      r7_region_shaped = wp > 1;
      if (wp > 1)
        r7_region_hole = !GDI(BOOL(W32API *)(HANDLE,int,int), PtInRegion)((HANDLE)wp, wr.left + 30, wr.top + 20) &&
          !!GDI(BOOL(W32API *)(HANDLE,int,int), PtInRegion)((HANDLE)wp, wr.left, wr.top) == !r7_validate_patch &&
          GDI(BOOL(W32API *)(HANDLE,int,int), PtInRegion)((HANDLE)wp, wr.right - 1, wr.bottom - 1);
    }
    if (r7_case == 16) {
      InvalidateRect(h, &r7_later, 0);
      return 0;
    }
  }
  if (m == WM_ERASEBKGND) r7_erase++;
  return DefWindowProcA(h, m, wp, lp);
}
static LRESULT W32API r7_wproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_NCCREATE) {
    /* CREATESTRUCT A/W have identical pointer-field layouts. */
    CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
    if (cs->lpCreateParams) {
      cs->lpszName = (const char *)u"wide edited text";
      return DefWindowProcW(h, m, wp, lp);
    }
    SetWindowTextW(h, (const WCHAR *)u"wide explicit text");
    return 1;
  }
  return DefWindowProcW(h, m, wp, lp);
}
static LRESULT W32API r7_hook(int code, WPARAM wp, LPARAM lp) {
  if (code == 3) {
    r7_seen = (HWND)wp;
    r7_hook_style = GetWindowLongA(r7_seen, GWL_STYLE);
    r7_hook_ex = GetWindowLongA(r7_seen, GWL_EXSTYLE);
  }
  return CallNextHookEx(0, code, wp, lp);
}
static HWND r7_window(DWORD ex, DWORD style, HWND parent, int width, int height) {
  HWND h = CreateWindowExA(ex, "R7 Window", "original text", style, 20, 20, width, height, parent, 0, FIXTURE, 0);
  CHECK(h);
  return h;
}
static void r7_creation(UINT finding) {
  RECT r;
  if (finding == 4) {
    HANDLE hook = SetWindowsHookExA(5, r7_hook, 0, u32_tid());
    CHECK(hook);
    CHECK(!CreateWindowExA(0, "R7 Window", "limit", WS_THICKFRAME, 0, 0, 50, 80, 0, 0, FIXTURE, 0));
    CHECK(r7_queries == 1 && !r7_nccreate && !r7_destroy && r7_seen && !IsWindow(r7_seen));
    CHECK(UnhookWindowsHookEx(hook));
    /* All desktop surfaces and window records were freed on refusal. */
    for (UINT i = 0; i < U32_WINDOWS; i++) CHECK(!u32_windows[i].handle);
    for (UINT i = 0; i < HARNESS_SURFACES; i++) CHECK(!surfaces[i].fd);
    return;
  }
  if (finding == 8) {
    HANDLE hook = SetWindowsHookExA(5, r7_hook, 0, u32_tid());
    CHECK(hook);
    HWND h = r7_window(0, 0, 0, 200, 100);
    CHECK(r7_hook_style == 0 && r7_hook_ex == 0);
    CHECK((GetWindowLongA(h, GWL_STYLE) & (WS_CAPTION | WS_CLIPSIBLINGS)) == (WS_CAPTION | WS_CLIPSIBLINGS));
    CHECK(GetWindowLongA(h, GWL_EXSTYLE) & 0x100);
    CHECK(UnhookWindowsHookEx(hook) && DestroyWindow(h));
    return;
  }
  if (finding == 10) {
    HWND h = r7_window(0, WS_POPUP, 0, 60, 40);
    char text[64];
    CHECK(GetWindowTextA(h, text, sizeof(text)) && !strcmp(text, "explicit text"));
    /* These messages used to share NCCREATE's constant-return switch arm. */
    CHECK(DefWindowProcA(h, 0x11 /* WM_QUERYENDSESSION */, 0, 0) == 1);
    CHECK(DefWindowProcA(h, 0x218 /* WM_POWERBROADCAST */, 0, 0) == 1);
    CHECK(DefWindowProcA(h, WM_QUERYOPEN, 0, 0) == 1);
    DestroyWindow(h);
    h = CreateWindowExA(0, "R7 Window", "original", WS_POPUP, 0, 0, 60, 40, 0, 0, FIXTURE, (void *)1);
    CHECK(h && GetWindowTextA(h, text, sizeof(text)) && !strcmp(text, "edited create text"));
    DestroyWindow(h);
    WNDCLASSW wc = {.lpfnWndProc = r7_wproc, .lpszClassName = (const WCHAR *)u"R7 Wide"};
    CHECK(RegisterClassW(&wc));
    for (UINT edited = 0; edited < 2; edited++) {
      h = CreateWindowExW(0, (const WCHAR *)u"R7 Wide", (const WCHAR *)u"original", WS_POPUP,
                          0, 0, 60, 40, 0, 0, FIXTURE, (void *)(uintptr_t)edited);
      CHECK(h && GetWindowTextA(h, text, sizeof(text)) &&
            !strcmp(text, edited ? "wide edited text" : "wide explicit text"));
      DestroyWindow(h);
    }
    CHECK(UnregisterClassW((const WCHAR *)u"R7 Wide", FIXTURE));
    return;
  }
  HWND parent = finding == 9 ? r7_window(0, WS_POPUP, 0, 300, 200) : 0;
  r7_queries = 0;
  HWND h = r7_window(0, finding == 9 ? WS_CHILD | WS_THICKFRAME : WS_THICKFRAME | WS_VISIBLE, parent, finding == 5 ? 150 : 50, 80);
  CHECK(GetWindowRect(h, &r) && r.right - r.left == (finding == 3 ? 50 : finding == 5 ? 200 : 100));
  CHECK(r7_queries == 1);
  if (finding == 3) {
    DestroyWindow(h);
    /* An application may also increase the offered default maximum. */
    h = r7_window(0, WS_THICKFRAME, 0, 1400, 80);
    CHECK(GetWindowRect(h, &r) && r.right - r.left == 1400);
  }
  if (finding == 5) {
    CHECK(SetWindowPos(h, 0, 40, 50, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
    CHECK(r7_queries == 1); /* corrective hidden placement, show and move reuse the answer */
    CHECK(SetWindowPos(h, 0, 0, 0, 130, 90, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    CHECK(r7_queries == 2); /* a new sizing request really does query */
    CHECK(SetWindowPos(h, 0, 60, 70, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
    CHECK(r7_queries == 2);
  }
  DestroyWindow(h);
  if (parent) DestroyWindow(parent);
}
static void r7_activation(UINT finding) {
  HWND a = r7_window(0, WS_POPUP | WS_VISIBLE, 0, 200, 150);
  HWND b = r7_window(0, WS_POPUP | WS_VISIBLE, 0, 200, 150);
  HWND c = r7_window(0, WS_POPUP | WS_VISIBLE, 0, 200, 150);
  u32_activate(u32_window(a), 1, 1);
  if (finding == 6) {
    r7_redirect = c;
    u32_activate(u32_window(b), 1, 1);
    CHECK(GetActiveWindow() == c && GetFocus() == c);
  } else {
    /* Production packet decoder and USER desktop-event path, both sides. */
    struct ciuki_message m;
    struct desk_packet p;
    struct u32_window *w = u32_window(a);
    desk_v3_message(&m, DESK_V3_ACTIVATE, 12, 0, w->wire, w->generation);
    desk_put32(m.data + 24, 9876);
    CHECK(desk_parse(&m, 0, 0, &p));
    u32_event(&p);
    CHECK(r7_other == 9876);
    desk_put32(m.data + 16, 1); desk_put32(m.data + 20, 1); desk_put32(m.data + 24, 5678);
    CHECK(desk_parse(&m, 0, 0, &p));
    u32_event(&p);
    CHECK(r7_other == 5678);
  }
  DestroyWindow(c); DestroyWindow(b); DestroyWindow(a);
}
static void r7_paint(UINT finding) {
  HWND top = r7_window(0, WS_POPUP | WS_VISIBLE | (finding == 15 ? 0 : WS_CLIPCHILDREN), 0, 220, 150);
  HWND a = r7_window(0, WS_CHILD | WS_VISIBLE | WS_BORDER, top, 60, 40);
  HWND b = 0;
  drain(0);
  r7_nc = r7_erase = 0;
  if (finding == 11) {
    SetWindowLongA(a, GWL_EXSTYLE, 0x20 /* WS_EX_TRANSPARENT */);
    b = r7_window(0, WS_CHILD | WS_VISIBLE, top, 60, 40);
    drain(0);
    InvalidateRect(a, 0, 0); InvalidateRect(b, 0, 0);
    MSG m;
    CHECK(PeekMessageA(&m, 0, WM_PAINT, WM_PAINT, PM_REMOVE) && m.hwnd == b);
  } else if (finding == 12) {
    CHECK(RedrawWindow(a, 0, 0, 0x401 | 0x40));
    CHECK(ValidateRect(a, 0) && !GetUpdateRect(a, 0, 0));
    CHECK(UpdateWindow(a) && r7_nc == 1 && r7_region_shaped && r7_region_hole);
  } else if (finding == 13) {
    RECT first = {-1, -1, 1, 1}, second = {57, 37, 59, 39};
    CHECK(RedrawWindow(a, &first, 0, 0x401 | 0x40));
    CHECK(RedrawWindow(a, &second, 0, 0x401 | 0x40));
    CHECK(UpdateWindow(a) && r7_nc == 1 && r7_region_shaped && r7_region_hole);
    r7_nc = 0; r7_region_shaped = r7_region_hole = 0; r7_validate_patch = 1;
    CHECK(RedrawWindow(a, &first, 0, 0x441));
    CHECK(RedrawWindow(a, &second, 0, 0x441));
    CHECK(RedrawWindow(a, &first, 0, 0x848 /* VALIDATE NOFRAME NOCHILDREN */));
    CHECK(UpdateWindow(a) && r7_nc == 1 && r7_region_shaped && r7_region_hole);
  } else if (finding == 14) {
    HDC dc = GetWindowDC(a);
    CHECK(dc && GDI(DWORD(W32API *)(HDC,int,int,DWORD), SetPixel)(dc, 59, 20, 0xff00ff) == 0xff00ff);
    ReleaseDC(a, dc);
    RECT whole;
    GetWindowRect(a, &whole);
    HANDLE rgn = GDI(HANDLE(W32API *)(int,int,int,int), CreateRectRgn)(whole.left, whole.top, whole.left + 1, whole.bottom);
    CHECK(rgn);
    DefWindowProcA(a, 0x85, (WPARAM)rgn, 0);
    dc = GetWindowDC(a);
    CHECK(dc && GDI(DWORD(W32API *)(HDC,int,int), GetPixel)(dc, 59, 20) == 0xff00ff);
    ReleaseDC(a, dc);
    GDI(BOOL(W32API *)(HANDLE), DeleteObject)(rgn);
  } else if (finding == 15) {
    InvalidateRect(top, 0, 1);
    CHECK(GetUpdateRect(a, 0, 1) && !r7_nc && !r7_erase);
    HANDLE rgn = GDI(HANDLE(W32API *)(int,int,int,int), CreateRectRgn)(0, 0, 0, 0);
    CHECK(rgn && GetUpdateRgn(a, rgn, 1) > 1 && !r7_nc && !r7_erase);
    GDI(BOOL(W32API *)(HANDLE), DeleteObject)(rgn);
  } else if (finding == 16) {
    HDC held[64];
    for (UINT i = 0; i < 64; i++) CHECK((held[i] = GetDC(0)));
    RECT first = {1, 1, 5, 5};
    InvalidateRect(a, &first, 0);
    u32_nc_invalidate(u32_window(a), 0);
    PAINTSTRUCT ps;
    CHECK(!BeginPaint(a, &ps) && r7_nc == 1);
    for (UINT i = 0; i < 64; i++) CHECK(ReleaseDC(0, held[i]));
    CHECK(BeginPaint(a, &ps) && ps.rcPaint.left <= 1 && ps.rcPaint.right >= 40 && ps.rcPaint.bottom >= 30);
    CHECK(EndPaint(a, &ps));
  } else if (finding == 17) {
    HDC dc = GetDCEx(a, 0, 0x80);
    RECT box;
    CHECK(dc && GDI(int(W32API *)(HDC,RECT *), GetClipBox)(dc, &box) == 1 && IsRectEmpty(&box));
    CHECK(GDI(DWORD(W32API *)(HDC,int,int,DWORD), SetPixel)(dc, 3, 3, 0xff00ff) == 0xffffffffu);
    ReleaseDC(a, dc);
  } else if (finding == 18) {
    b = r7_window(0, WS_CHILD | WS_VISIBLE, a, 20, 10);
    drain(0);
    HDC dc = GetDCEx(a, 0, 8 /* DCX_CLIPCHILDREN */);
    CHECK(dc && !GDI(BOOL(W32API *)(HDC,int,int), PtVisible)(dc, 21, 21));
    ReleaseDC(a, dc);
    SetWindowLongA(a, GWL_STYLE, GetWindowLongA(a, GWL_STYLE) | WS_CLIPCHILDREN);
    dc = GetDCEx(a, 0, 0);
    CHECK(dc && GDI(BOOL(W32API *)(HDC,int,int), PtVisible)(dc, 21, 21));
    ReleaseDC(a, dc);
    dc = GetDC(a);
    CHECK(dc && !GDI(BOOL(W32API *)(HDC,int,int), PtVisible)(dc, 21, 21));
    ReleaseDC(a, dc);
    dc = GetDCEx(a, 0, 0x20 /* DCX_PARENTCLIP */);
    CHECK(dc && GDI(BOOL(W32API *)(HDC,int,int), PtVisible)(dc, -10, -10));
    ReleaseDC(a, dc);
    POINT origin = {0, 0}; ClientToScreen(a, &origin);
    HANDLE cut = GDI(HANDLE(W32API *)(int,int,int,int), CreateRectRgn)(origin.x, origin.y, origin.x+10, origin.y+10);
    dc = GetDCEx(a, cut, 0x60 /* DCX_PARENTCLIP | DCX_EXCLUDERGN */);
    CHECK(dc && GDI(BOOL(W32API *)(HDC,int,int), PtVisible)(dc, -10, -10) &&
          !GDI(BOOL(W32API *)(HDC,int,int), PtVisible)(dc, 3, 3));
    ReleaseDC(a, dc);
  } else if (finding == 19) {
    POINT origin = {0, 0}; ClientToScreen(a, &origin);
    HANDLE rgn = GDI(HANDLE(W32API *)(int,int,int,int), CreateRectRgn)(origin.x, origin.y, origin.x+10, origin.y+10);
    HDC dc = GetDCEx(a, rgn, 0x80);
    CHECK(dc && ReleaseDC(a, dc));
    CHECK(!GDI(DWORD(W32API *)(HANDLE), GetObjectType)(rgn));
    /* Exhaustion does not transfer ownership. */
    HDC held[64];
    for (UINT i = 0; i < 64; i++) CHECK((held[i] = GetDC(0)));
    rgn = GDI(HANDLE(W32API *)(int,int,int,int), CreateRectRgn)(0, 0, 10, 10);
    CHECK(rgn && !GetDCEx(a, rgn, 0x80) && GDI(DWORD(W32API *)(HANDLE), GetObjectType)(rgn));
    for (UINT i = 0; i < 64; i++) CHECK(ReleaseDC(0, held[i]));
    CHECK(GDI(BOOL(W32API *)(HANDLE), DeleteObject)(rgn));
  }
  DestroyWindow(top);
}
static void r7_misc(UINT finding) {
  if (finding == 20) {
    /* Deferred architectural finding: runnable desired-behavior probe.
     * It is deliberately excluded from the passing regression list. */
    HWND h = r7_window(0, WS_CAPTION | WS_VISIBLE, 0, 150, 100);
    HDC dc = GetWindowDC(h);
    CHECK(dc && GDI(DWORD(W32API *)(HDC,int,int,DWORD), SetPixel)(dc, 1, 1, 0xff00ff) == 0xff00ff);
    ReleaseDC(h, dc);
    DestroyWindow(h);
    return;
  }
  if (finding == 21) {
    const DWORD styles[] = {WS_THICKFRAME, WS_THICKFRAME|WS_BORDER, WS_BORDER, 0, WS_BORDER};
    const DWORD edges[] = {0, 0, WS_EX_CLIENTEDGE, WS_EX_STATICEDGE, WS_EX_STATICEDGE|WS_EX_CLIENTEDGE};
    const int borders[] = {3, 4, 3, 1, 4};
    for (UINT i = 0; i < 5; i++) {
      HWND h = r7_window(edges[i], WS_POPUP | styles[i], 0, 150, 100);
      RECT r;
      CHECK(GetClientRect(h, &r) && r.right == 150 - 2*borders[i] && r.bottom == 100 - 2*borders[i]);
      CHECK(desk_popup_border(u32_style(u32_window(h))) == borders[i]);
      DestroyWindow(h);
    }
    return;
  }
  HWND h = r7_window(0, WS_POPUP, 0, 60, 40);
  if (finding == 23) {
    CHECK(!IsWindowVisible(h));
    UINT places = sent_count(DESK_V3_PLACE);
    DefWindowProcA(h, WM_SETREDRAW, 1, 0);
    CHECK(IsWindowVisible(h) && (GetWindowLongA(h, GWL_STYLE) & WS_VISIBLE));
    const struct ciuki_message *place = last_sent(DESK_V3_PLACE);
    CHECK(sent_count(DESK_V3_PLACE) == places + 1 && place && !desk_get32(place->data + 36));
  } else if (finding == 24) {
    WNDPROC original = u32_window(h)->proc;
    CHECK(!IsWindowUnicode(h));
    SetWindowLongW(h, GWL_WNDPROC, 0);
    CHECK(IsWindowUnicode(h) && u32_window(h)->proc == original);
    SetWindowLongA(h, GWL_WNDPROC, 0);
    CHECK(!IsWindowUnicode(h) && u32_window(h)->proc == original);
  }
  DestroyWindow(h);
}
static void test_userr7(UINT finding) {
  CHECK((finding >= 3 && finding <= 21) || finding == 23 || finding == 24);
  r7_case = finding;
  WNDCLASSA cls = {.lpfnWndProc = r7_proc, .lpszClassName = "R7 Window"};
  CHECK(RegisterClassA(&cls));
  if (finding == 3 || finding == 4 || finding == 5 || finding == 8 || finding == 9 || finding == 10)
    r7_creation(finding);
  else if (finding == 6 || finding == 7)
    r7_activation(finding);
  else if (finding >= 11 && finding <= 19)
    r7_paint(finding);
  else
    r7_misc(finding);
  CHECK(UnregisterClassA("R7 Window", FIXTURE));
  printf("TRACE fx-userr7 finding %u passed\n", finding);
}
