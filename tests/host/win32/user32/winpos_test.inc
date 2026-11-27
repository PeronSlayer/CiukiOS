/* fx-winpos: the window-position messages over the production USER.
 * SetWindowPos, MoveWindow, ShowWindow, maximize/minimize/restore and the
 * desktop's moves, sizes and zooms send WM_WINDOWPOSCHANGING (the window
 * may change the WINDOWPOS), WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, and
 * DefWindowProc turns WM_WINDOWPOSCHANGED into WM_MOVE/WM_SIZE; the
 * WM_GETMINMAXINFO track sizes hold sizable windows; SWP_NOREDRAW repaints
 * nothing; EnumThreadWindows and the enumeration order; a posted mouse
 * message is no hardware input (no WM_PARENTNOTIFY); MNC_EXECUTE runs a
 * command item of the menu bar. References: Microsoft Learn (SetWindowPos,
 * WINDOWPOS, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED, WM_GETMINMAXINFO,
 * MINMAXINFO, WM_NCCALCSIZE, ShowWindow, EnumThreadWindows, WM_MENUCHAR)
 * and the Windows message sequences recorded by Wine 10.0's conformance
 * test dlls/user32/tests/msg.c (WmSWP_MoveSeq, WmSWP_ResizeSeq,
 * WmShowChildSeq, WmHideChildSeq, WmShowMaxOverlappedSeq,
 * WmCreateVisibleChildSeq, WmCreateMaximizedChildSeq).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct wp_entry {
  HWND h;
  UINT m;
  WPARAM wp;
  LPARAM lp;
  WINDOWPOS pos;
};
static struct wp_entry wp_log[4096];
static UINT wp_logged;
static int wp_modify;          /* WM_WINDOWPOSCHANGING: 1 x >= 50, 2 SWP_NOMOVE, 3 cx = 33 */
static BOOL wp_own_changed;    /* WM_WINDOWPOSCHANGED handled without DefWindowProc */
static BOOL wp_track;          /* WM_GETMINMAXINFO: 60x40 .. 150x100, or wp_track_min */
static POINT wp_track_min = {60, 40}, wp_track_max = {150, 100};
static UINT wp_menu_char;      /* WM_MENUCHAR answer for 'z' */
/* fx-winpos review, finding 3: in WM_WINDOWPOSCHANGING, DefWindowProc
 * (the outer call's WM_GETMINMAXINFO answer), then other tracking sizes and
 * a nested SetWindowPos */
static int wp_nested;
static POINT wp_nested_min = {240, 130};
static LRESULT W32API wp_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (wp_logged < 4096) {
    struct wp_entry *e = &wp_log[wp_logged++];
    *e = (struct wp_entry){h, m, wp, lp, {0}};
    if ((m == WM_WINDOWPOSCHANGING || m == WM_WINDOWPOSCHANGED) && lp)
      e->pos = *(WINDOWPOS *)lp;
  }
  if (m == WM_WINDOWPOSCHANGING && wp_nested == 1) {
    wp_nested = 2;
    DefWindowProcA(h, m, wp, lp);
    wp_track_min = wp_nested_min;
    CHECK(SetWindowPos(h, 0, 0, 0, 300, 220, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    return 0;
  }
  if (m == WM_WINDOWPOSCHANGING) {
    WINDOWPOS *pos = (WINDOWPOS *)lp;
    if (wp_modify == 1 && !(pos->flags & SWP_NOMOVE) && pos->x < 50)
      pos->x = 50;
    if (wp_modify == 2)
      pos->flags |= SWP_NOMOVE;
    if (wp_modify == 3 && !(pos->flags & SWP_NOSIZE))
      pos->cx = 33;
  }
  if (m == WM_WINDOWPOSCHANGED && wp_own_changed)
    return 0;
  if (m == WM_GETMINMAXINFO && wp_track) {
    MINMAXINFO *mmi = (MINMAXINFO *)lp;
    mmi->ptMinTrackSize = wp_track_min;
    mmi->ptMaxTrackSize = wp_track_max;
    return 0;
  }
  if (m == WM_MENUCHAR && wp_menu_char && (wp & 0xffff) == 'z')
    return (LRESULT)wp_menu_char;
  return DefWindowProcA(h, m, wp, lp);
}
static const char *wp_name(UINT m) {
  switch (m) {
  case WM_WINDOWPOSCHANGING: return "CHANGING";
  case WM_WINDOWPOSCHANGED: return "CHANGED";
  case WM_MOVE: return "MOVE";
  case WM_SIZE: return "SIZE";
  case WM_GETMINMAXINFO: return "GETMINMAXINFO";
  case WM_NCCALCSIZE: return "NCCALCSIZE";
  case WM_SHOWWINDOW: return "SHOWWINDOW";
  case WM_CHILDACTIVATE: return "CHILDACTIVATE";
  case WM_QUERYOPEN: return "QUERYOPEN";
  default: return "?";
  }
}
static BOOL wp_interesting(UINT m) { return wp_name(m)[0] != '?'; }
/* The position messages H got since FROM, in order, against EXPECTED. */
static void wp_expect(HWND h, UINT from, const UINT *expected, UINT n, int line) {
  UINT got[64], count = 0;
  for (UINT i = from; i < wp_logged && count < 64; i++)
    if (wp_log[i].h == h && wp_interesting(wp_log[i].m))
      got[count++] = wp_log[i].m;
  BOOL same = count == n;
  for (UINT i = 0; same && i < n; i++)
    same = got[i] == expected[i];
  if (!same) {
    fprintf(stderr, "winpos line %d: got", line);
    for (UINT i = 0; i < count; i++)
      fprintf(stderr, " %s", wp_name(got[i]));
    fprintf(stderr, "; expected");
    for (UINT i = 0; i < n; i++)
      fprintf(stderr, " %s", wp_name(expected[i]));
    fprintf(stderr, "\n");
  }
  CHECK(same);
}
#define WP_EXPECT(h, from, ...)                                                                  \
  do {                                                                                           \
    static const UINT wp_seq[] = {__VA_ARGS__};                                                  \
    wp_expect(h, from, wp_seq, sizeof(wp_seq) / sizeof(wp_seq[0]), __LINE__);                    \
  } while (0)
/* The I-th logged message M of H since FROM, or 0. */
static struct wp_entry *wp_find(HWND h, UINT m, UINT from, UINT nth) {
  for (UINT i = from; i < wp_logged; i++)
    if (wp_log[i].h == h && wp_log[i].m == m && !nth--)
      return &wp_log[i];
  return 0;
}
static LPARAM wp_pair(int a, int b) { return (LPARAM)((uint16_t)a | ((uint32_t)(uint16_t)b << 16)); }
static RECT wp_rect(HWND h) { return u32_window(h)->rect; }
static BOOL wp_is(RECT r, int l, int t, int rr, int b) {
  return r.left == l && r.top == t && r.right == rr && r.bottom == b;
}

/* SetWindowPos of a child: move, size, both, nothing, the stacking, the
 * activation; the show at creation; ShowWindow hide/show/SW_SHOWNA. */
static void winpos_child(HWND parent) {
  wp_logged = 0;
  HWND c = CreateWindowExA(0, "winpos", 0, WS_CHILD | WS_VISIBLE, 10, 10, 100, 80, parent,
                           (HANDLE)1, 0, 0);
  CHECK(c);
  /* WmCreateVisibleChildSeq (Wine 10.0 dlls/user32/tests/msg.c): WM_NCCALCSIZE
   * after WM_NCCREATE (fx-bc-w32q), WM_SIZE, WM_MOVE, then the show */
  WP_EXPECT(c, 0, WM_NCCALCSIZE, WM_SIZE, WM_MOVE, WM_SHOWWINDOW, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED);
  struct wp_entry *e = wp_find(c, WM_WINDOWPOSCHANGED, 0, 0);
  CHECK(e && (e->pos.flags & (SWP_SHOWWINDOW | SWP_NOSIZE | SWP_NOMOVE | SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE)) ==
                 (SWP_SHOWWINDOW | SWP_NOSIZE | SWP_NOMOVE | SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE));
  CHECK(wp_find(c, WM_SIZE, 0, 0)->wp == SIZE_RESTORED && wp_find(c, WM_SIZE, 0, 0)->lp == wp_pair(100, 80));
  /* WmSWP_MoveSeq */
  UINT at = wp_logged;
  CHECK(SetWindowPos(c, 0, 30, 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED, WM_MOVE);
  e = wp_find(c, WM_WINDOWPOSCHANGED, at, 0);
  CHECK(e->pos.x == 30 && e->pos.y == 40 && e->pos.cx == 100 && e->pos.cy == 80 &&
        (e->pos.flags & (SWP_NOSIZE | SWP_NOCLIENTSIZE)) == (SWP_NOSIZE | SWP_NOCLIENTSIZE) &&
        !(e->pos.flags & (SWP_NOMOVE | SWP_NOCLIENTMOVE)));
  CHECK(wp_find(c, WM_MOVE, at, 0)->lp == wp_pair(30, 40) && wp_is(wp_rect(c), 30, 40, 130, 120));
  /* WmSWP_ResizeSeq */
  at = wp_logged;
  CHECK(SetWindowPos(c, 0, 0, 0, 120, 90, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, WM_SIZE);
  e = wp_find(c, WM_WINDOWPOSCHANGED, at, 0);
  CHECK((e->pos.flags & (SWP_NOMOVE | SWP_NOCLIENTMOVE)) == (SWP_NOMOVE | SWP_NOCLIENTMOVE) &&
        !(e->pos.flags & SWP_NOCLIENTSIZE));
  CHECK(wp_find(c, WM_SIZE, at, 0)->wp == SIZE_RESTORED && wp_find(c, WM_SIZE, at, 0)->lp == wp_pair(120, 90));
  /* MoveWindow: both */
  at = wp_logged;
  CHECK(MoveWindow(c, 12, 14, 110, 70, 0));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, WM_MOVE, WM_SIZE);
  CHECK(wp_is(wp_rect(c), 12, 14, 122, 84));
  /* nothing changes: only WM_WINDOWPOSCHANGING */
  at = wp_logged;
  CHECK(SetWindowPos(c, 0, 12, 14, 110, 70, SWP_NOZORDER | SWP_NOACTIVATE));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING);
  /* the stacking: a sibling above, then the child on top */
  HWND sibling = CreateWindowExA(0, "winpos", 0, WS_CHILD | WS_VISIBLE, 200, 10, 50, 50, parent,
                                 (HANDLE)2, 0, 0);
  /* fx-bc-w32q round 6: a new child window goes to the bottom (Wine 10.0
   * create_window: HWND_BOTTOM for WS_CHILD); raised, it is above. */
  CHECK(sibling && GetWindow(parent, 5 /* GW_CHILD */) == c && GetWindow(c, 2 /* GW_HWNDNEXT */) == sibling);
  CHECK(SetWindowPos(sibling, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) &&
        GetWindow(parent, 5) == sibling);
  at = wp_logged;
  CHECK(SetWindowPos(c, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED);
  e = wp_find(c, WM_WINDOWPOSCHANGED, at, 0);
  CHECK(!(e->pos.flags & SWP_NOZORDER) && GetWindow(parent, 5) == c);
  /* already on top: nothing changes */
  at = wp_logged;
  CHECK(SetWindowPos(c, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING);
  /* activation of a child: WM_CHILDACTIVATE even when nothing moves */
  at = wp_logged;
  CHECK(SetWindowPos(c, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING, WM_CHILDACTIVATE);
  /* WmHideChildSeq, WmShowChildSeq */
  at = wp_logged;
  CHECK(ShowWindow(c, 0));
  WP_EXPECT(c, at, WM_SHOWWINDOW, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED);
  e = wp_find(c, WM_WINDOWPOSCHANGING, at, 0);
  CHECK(!wp_find(c, WM_SHOWWINDOW, at, 0)->wp &&
        (e->pos.flags & (SWP_HIDEWINDOW | SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER)) ==
            (SWP_HIDEWINDOW | SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER));
  CHECK(!IsWindowVisible(c));
  at = wp_logged;
  CHECK(!ShowWindow(c, 5));
  WP_EXPECT(c, at, WM_SHOWWINDOW, WM_WINDOWPOSCHANGING, WM_WINDOWPOSCHANGED);
  e = wp_find(c, WM_WINDOWPOSCHANGED, at, 0);
  CHECK(wp_find(c, WM_SHOWWINDOW, at, 0)->wp == 1 && (e->pos.flags & SWP_SHOWWINDOW) &&
        (e->pos.flags & (SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE)) == (SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE));
  /* SW_SHOWNA of a visible child: WM_SHOWWINDOW, nothing changes */
  at = wp_logged;
  CHECK(ShowWindow(c, 8));
  WP_EXPECT(c, at, WM_SHOWWINDOW, WM_WINDOWPOSCHANGING);
  CHECK(DestroyWindow(sibling));
  /* a WINDOWPOS the window changes: x held at 50, SWP_NOMOVE, cx 33 */
  wp_modify = 1;
  at = wp_logged;
  CHECK(SetWindowPos(c, 0, 5, 60, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  e = wp_find(c, WM_WINDOWPOSCHANGED, at, 0);
  CHECK(e && e->pos.x == 50 && e->pos.y == 60 && wp_find(c, WM_MOVE, at, 0)->lp == wp_pair(50, 60) &&
        wp_is(wp_rect(c), 50, 60, 160, 130));
  wp_modify = 2;
  at = wp_logged;
  CHECK(SetWindowPos(c, 0, 200, 200, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING);
  CHECK(wp_is(wp_rect(c), 50, 60, 160, 130));
  wp_modify = 3;
  at = wp_logged;
  CHECK(SetWindowPos(c, 0, 0, 0, 90, 40, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  CHECK(wp_rect(c).right - wp_rect(c).left == 33 && wp_rect(c).bottom - wp_rect(c).top == 40 &&
        wp_find(c, WM_SIZE, at, 0)->lp == wp_pair(33, 40));
  wp_modify = 0;
  /* WM_WINDOWPOSCHANGED without DefWindowProc: no WM_MOVE, no WM_SIZE */
  wp_own_changed = 1;
  at = wp_logged;
  CHECK(SetWindowPos(c, 0, 1, 2, 50, 50, SWP_NOZORDER | SWP_NOACTIVATE));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED);
  wp_own_changed = 0;
  /* MDI review, finding 3: a posted button press is no hardware input:
   * no WM_PARENTNOTIFY, and the click still reaches the window */
  at = wp_logged;
  CHECK(PostMessageA(c, WM_LBUTTONDOWN, 1, wp_pair(5, 5)));
  MSG msg;
  while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
    DispatchMessageA(&msg);
  CHECK(!wp_find(parent, WM_PARENTNOTIFY, at, 0) && wp_find(c, WM_LBUTTONDOWN, at, 0));
  CHECK(DestroyWindow(c));
  puts("TRACE fx-winpos child: creation show, move, size, MoveWindow, no change, stacking, "
       "WM_CHILDACTIVATE, hide/show/SW_SHOWNA, WINDOWPOS changed by the window, own WM_WINDOWPOSCHANGED, "
       "posted click without WM_PARENTNOTIFY");
}

/* WM_GETMINMAXINFO holds a sizable child, an overlapped window and the
 * maximized place; a child without a sizing frame or a popup is not held. */
static void winpos_track(HWND parent) {
  wp_logged = 0;
  HWND c = CreateWindowExA(0, "winpos", 0, WS_CHILD | WS_VISIBLE | WS_THICKFRAME, 10, 10, 100, 80,
                           parent, (HANDLE)3, 0, 0);
  CHECK(c);
  wp_track = 1;
  UINT at = wp_logged;
  CHECK(SetWindowPos(c, 0, 0, 0, 10, 10, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, WM_SIZE);
  RECT r = wp_rect(c);
  CHECK(r.right - r.left == 60 && r.bottom - r.top == 40);
  CHECK(SetWindowPos(c, 0, 0, 0, 500, 500, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  r = wp_rect(c);
  CHECK(r.right - r.left == 150 && r.bottom - r.top == 100);
  /* no sizing frame (a child): not held, no WM_GETMINMAXINFO */
  HWND plain = CreateWindowExA(0, "winpos", 0, WS_CHILD | WS_VISIBLE, 10, 10, 100, 80, parent,
                               (HANDLE)4, 0, 0);
  CHECK(plain);
  at = wp_logged;
  CHECK(SetWindowPos(plain, 0, 0, 0, 10, 10, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  WP_EXPECT(plain, at, WM_WINDOWPOSCHANGING, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, WM_SIZE);
  CHECK(wp_rect(plain).right - wp_rect(plain).left == 10);
  wp_track = 0;
  /* an overlapped top-level window is held to the default SM_CXMINTRACK x
   * SM_CYMINTRACK, a popup is not */
  HWND top = CreateWindowExA(0, "winpos", "overlapped", WS_CAPTION, 40, 40, 200, 150, 0, 0, 0, 0);
  HWND popup = CreateWindowExA(0, "winpos", 0, WS_POPUP, 40, 40, 200, 150, 0, 0, 0, 0);
  CHECK(top && popup);
  CHECK(SetWindowPos(top, 0, 0, 0, 20, 10, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  r = wp_rect(top);
  CHECK(r.right - r.left == GetSystemMetrics(34) && r.bottom - r.top == GetSystemMetrics(35) &&
        GetSystemMetrics(35) == 27);
  CHECK(SetWindowPos(popup, 0, 0, 0, 20, 10, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  r = wp_rect(popup);
  CHECK(r.right - r.left == 20 && r.bottom - r.top == 10);
  CHECK(DestroyWindow(top) && DestroyWindow(popup) && DestroyWindow(plain) && DestroyWindow(c));
  /* fx-winpos review, finding 4: the default largest tracking size leaves
   * room for the frame (Wine sysparams.c: the screen + 4 + 2 * SM_CXFRAME):
   * a framed window whose client area is as wide as the screen keeps it, on
   * an 800x600 and a 1024x768 screen; a client as tall as the screen is
   * held to SM_CYMAXTRACK, as on Windows */
  UINT saved_w = u32_screen_w, saved_h = u32_screen_h;
  for (UINT k = 0; k < 2; k++) {
    u32_screen_w = k ? 1024 : 800;
    u32_screen_h = k ? 768 : 600;
    int sw = (int)u32_screen_w, sh = (int)u32_screen_h, frame_x = GetSystemMetrics(32),
        frame_y = GetSystemMetrics(33);
    CHECK(GetSystemMetrics(59) == sw + 4 + 2 * frame_x && GetSystemMetrics(60) == sh + 4 + 2 * frame_y);
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME;
    HWND game = CreateWindowExA(0, "winpos", "game", style, 0, 0, 100, 100, 0, 0, 0, 0);
    CHECK(game);
    RECT want = {0, 0, sw, sh - 100}, client;
    AdjustWindowRectEx(&want, style, 0, 0);
    CHECK(SetWindowPos(game, 0, 0, 0, want.right - want.left, want.bottom - want.top,
                       SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    GetClientRect(game, &client);
    CHECK(client.right == sw && client.bottom == sh - 100);
    want = (RECT){0, 0, sw, sh};
    AdjustWindowRectEx(&want, style, 0, 0);
    CHECK(SetWindowPos(game, 0, 0, 0, want.right - want.left, want.bottom - want.top,
                       SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
    GetClientRect(game, &client);
    r = wp_rect(game);
    CHECK(client.right == sw && r.bottom - r.top == GetSystemMetrics(60));
    CHECK(DestroyWindow(game));
  }
  u32_screen_w = saved_w;
  u32_screen_h = saved_h;
  /* fx-winpos review, finding 3: a SetWindowPos nested in
   * WM_WINDOWPOSCHANGING does not leave its WM_GETMINMAXINFO answer to the
   * outer call: the outer placement tells the desktop the outer answer */
  HWND nest = CreateWindowExA(0, "winpos", "nested", WS_VISIBLE | WS_CAPTION | WS_THICKFRAME, 30, 30, 260,
                              180, 0, 0, 0, 0);
  CHECK(nest);
  wp_track = 1;
  wp_track_min = (POINT){220, 120};
  wp_track_max = (POINT){600, 500};
  wp_nested = 1;
  UINT limits = sent_count(DESK_V3_LIMITS);
  CHECK(SetWindowPos(nest, 0, 0, 0, 280, 200, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  const struct ciuki_message *l = last_sent(DESK_V3_LIMITS);
  CHECK(wp_nested == 2 && sent_count(DESK_V3_LIMITS) == limits + 2 && l &&
        desk_get32(l->data + 16) == 220 - 6 && desk_get32(l->data + 20) == 120 - 27);
  r = wp_rect(nest);
  CHECK(r.right - r.left == 280 && r.bottom - r.top == 200);
  wp_nested = 0;
  wp_track = 0;
  wp_track_min = (POINT){60, 40};
  wp_track_max = (POINT){150, 100};
  CHECK(DestroyWindow(nest));
  puts("TRACE fx-winpos track sizes: WM_GETMINMAXINFO in WM_WINDOWPOSCHANGING holds sizable children "
       "and overlapped windows to ptMinTrackSize/ptMaxTrackSize, not plain children and popups; default "
       "SM_CXMAXTRACK/SM_CYMAXTRACK with the frame on 800x600 and 1024x768; nested SetWindowPos keeps "
       "its own WM_GETMINMAXINFO answer");
}

/* Maximize, restore, minimize, restore from minimized, restore to
 * maximized of a child (Wine's WmShowMaxOverlappedSeq for the order). */
static void winpos_states(HWND parent) {
  wp_logged = 0;
  RECT area;
  GetClientRect(parent, &area);
  HWND c = CreateWindowExA(0, "winpos", "doc",
                           WS_CHILD | WS_VISIBLE | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME |
                               WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
                           20, 30, 160, 120, parent, (HANDLE)5, 0, 0);
  CHECK(c);
  RECT normal = wp_rect(c);
  UINT at = wp_logged;
  CHECK(ShowWindow(c, 3));
  WP_EXPECT(c, at, WM_GETMINMAXINFO, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE,
            WM_CHILDACTIVATE, WM_WINDOWPOSCHANGED, WM_MOVE, WM_SIZE);
  struct wp_entry *e = wp_find(c, WM_WINDOWPOSCHANGING, at, 0);
  CHECK((e->pos.flags & (SWP_FRAMECHANGED | SWP_STATECHANGED)) == (SWP_FRAMECHANGED | SWP_STATECHANGED));
  e = wp_find(c, WM_SIZE, at, 0);
  CHECK(e->wp == SIZE_MAXIMIZED && e->lp == wp_pair(area.right, area.bottom) && IsZoomed(c));
  RECT client;
  GetClientRect(c, &client);
  CHECK(client.right == area.right && client.bottom == area.bottom);
  at = wp_logged;
  CHECK(ShowWindow(c, 9));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE, WM_CHILDACTIVATE,
            WM_WINDOWPOSCHANGED, WM_MOVE, WM_SIZE);
  CHECK(wp_find(c, WM_SIZE, at, 0)->wp == SIZE_RESTORED && EqualRect(&normal, &u32_window(c)->rect) &&
        !IsZoomed(c));
  /* minimize: no activation, SIZE_MINIMIZED with a zero size */
  at = wp_logged;
  CHECK(ShowWindow(c, 6));
  WP_EXPECT(c, at, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED,
            WM_MOVE, WM_SIZE);
  e = wp_find(c, WM_SIZE, at, 0);
  CHECK(e->wp == SIZE_MINIMIZED && !e->lp && IsIconic(c));
  /* restore from minimized asks WM_QUERYOPEN first */
  at = wp_logged;
  CHECK(ShowWindow(c, 9));
  WP_EXPECT(c, at, WM_QUERYOPEN, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE,
            WM_CHILDACTIVATE, WM_WINDOWPOSCHANGED, WM_MOVE, WM_SIZE);
  CHECK(!IsIconic(c) && EqualRect(&normal, &u32_window(c)->rect));
  /* maximized, minimized, restored: maximized again */
  ShowWindow(c, 3);
  ShowWindow(c, 6);
  at = wp_logged;
  ShowWindow(c, 9);
  CHECK(IsZoomed(c) && wp_find(c, WM_SIZE, at, 0)->wp == SIZE_MAXIMIZED);
  ShowWindow(c, 9);
  CHECK(!IsZoomed(c) && EqualRect(&normal, &u32_window(c)->rect));
  CHECK(DestroyWindow(c));
  /* created maximized (MDI review, finding 4): SIZE_RESTORED first, then
   * the state with its own WM_SIZE (WmCreateMaximizedChildSeq) */
  at = wp_logged;
  c = CreateWindowExA(0, "winpos", "zoomed", WS_CHILD | WS_CAPTION | WS_THICKFRAME | WS_MAXIMIZE, 20, 30,
                      160, 120, parent, (HANDLE)6, 0, 0);
  CHECK(c && IsZoomed(c));
  WP_EXPECT(c, at, WM_GETMINMAXINFO, WM_NCCALCSIZE, WM_SIZE, WM_MOVE, WM_GETMINMAXINFO, WM_WINDOWPOSCHANGING,
            WM_GETMINMAXINFO, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, WM_MOVE, WM_SIZE);
  CHECK(wp_find(c, WM_SIZE, at, 0)->wp == SIZE_RESTORED && wp_find(c, WM_SIZE, at, 1)->wp == SIZE_MAXIMIZED);
  CHECK(DestroyWindow(c));
  puts("TRACE fx-winpos states: maximize/restore/minimize/WM_QUERYOPEN/restore to maximized of a child, "
       "created maximized: SIZE_RESTORED then SIZE_MAXIMIZED");
}

/* SWP_NOREDRAW repaints nothing (MDI review, finding 2). */
static void winpos_noredraw(HWND parent) {
  wp_logged = 0;
  HWND c = CreateWindowExA(0, "winpos", 0, WS_CHILD | WS_VISIBLE, 10, 10, 60, 40, parent, (HANDLE)7, 0, 0);
  HWND s = CreateWindowExA(0, "winpos", 0, WS_CHILD | WS_VISIBLE, 40, 20, 60, 40, parent, (HANDLE)8, 0, 0);
  CHECK(c && s);
  UpdateWindow(parent);
  ValidateRect(parent, 0);
  ValidateRect(c, 0);
  ValidateRect(s, 0);
  CHECK(SetWindowPos(c, 0, 100, 100, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW));
  CHECK(wp_is(wp_rect(c), 100, 100, 160, 140));
  CHECK(!u32_window(parent)->update.n && !u32_window(c)->update.n && !u32_window(s)->update.n);
  CHECK(SetWindowPos(c, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOREDRAW));
  CHECK(!u32_window(parent)->update.n && !u32_window(c)->update.n && !u32_window(s)->update.n);
  CHECK(SetWindowPos(c, 0, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_HIDEWINDOW | SWP_NOREDRAW));
  CHECK(!IsWindowVisible(c) && !u32_window(parent)->update.n && !u32_window(s)->update.n);
  /* without the flag the parent repaints where the window was */
  ShowWindow(c, 5);
  ValidateRect(parent, 0);
  ValidateRect(c, 0);
  CHECK(SetWindowPos(c, 0, 10, 10, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_DEFERERASE));
  CHECK(u32_window(parent)->update.n && u32_window(c)->update.n);
  CHECK(DestroyWindow(c) && DestroyWindow(s));
  ValidateRect(parent, 0);
  puts("TRACE fx-winpos SWP_NOREDRAW: move, restack and hide repaint nothing");
}

/* EnumThreadWindows and the enumeration order. */
static UINT enum_seen, enum_stop;
static HWND enum_list[64];
static BOOL W32API winpos_enum(HWND h, LPARAM l) {
  (void)l;
  if (enum_seen < 64)
    enum_list[enum_seen] = h;
  enum_seen++;
  return !enum_stop || enum_seen < enum_stop;
}
/* fx-wormsauto: another process's top-level window, known to this USER only
 * through the window directory (as on CiukiOS, where each process has its
 * own window table). The Visual Basic runtime's AppActivate (MSVBVM50
 * rtcAppActivate) walks GetWindow(GetDesktopWindow(), GW_CHILD) and
 * GW_HWNDNEXT comparing GetWindowText, tests IsWindowEnabled and
 * IsWindowVisible, then calls SetForegroundWindow. */
static HWND winpos_foreign_window(const char *title, DWORD style) {
  struct w32r_reply r;
  CHECK(u32_directory(W32R_WINDOW_ALLOC, 0, u32_tid(), 1, style, title, 0, 0, &r, 0, 0));
  HWND h = (HWND)(uintptr_t)r.key;
  CHECK(h && !u32_window(h) && IsWindow(h));
  return h;
}
static void winpos_foreign_free(HWND h) {
  struct w32r_reply r;
  CHECK(u32_directory(W32R_WINDOW_FREE, h, 0, 0, 0, "", 0, 0, &r, 0, 0));
}
extern HWND W32API GetDesktopWindow(void);
extern int W32API GetWindowTextLengthA(HWND);
static void winpos_foreign(HWND parent) {
  HWND other = winpos_foreign_window("PreLoad.Now", WS_POPUP | WS_VISIBLE);
  HWND hidden = winpos_foreign_window("PreLoad.Hidden", WS_POPUP | WS_DISABLED | WS_MINIMIZE);
  /* The desktop's children: GW_CHILD, then GW_HWNDNEXT, reach it by title. */
  HWND found = 0;
  char text[64];
  UINT walked = 0;
  /* (Only the foreign record's text is read: this fixture's other UI
   * threads share the window table and do not pump, so a same-process
   * WM_GETTEXT to them would wait, as it would on Windows.) */
  for (HWND h = GetWindow(GetDesktopWindow(), 5 /* GW_CHILD */); h && walked < 4096;
       h = GetWindow(h, 2 /* GW_HWNDNEXT */), walked++)
    if (h == other)
      found = h;
  CHECK(found == other && GetWindowTextA(found, text, sizeof(text)) == 11 &&
        !strcmp(text, "PreLoad.Now") && GetWindowTextLengthA(found) == 11);
  /* The walk is EnumWindows's order, whoever owns the windows. */
  enum_seen = enum_stop = 0;
  CHECK(EnumWindows(winpos_enum, 0) && enum_seen == walked && enum_seen >= 2);
  UINT listed = enum_seen < 64 ? enum_seen : 64;
  CHECK(GetWindow(GetDesktopWindow(), 5) == enum_list[0] && GetTopWindow(0) == enum_list[0] &&
        GetWindow(other, 0 /* GW_HWNDFIRST */) == enum_list[0] &&
        (enum_seen > 64 || GetWindow(parent, 1 /* GW_HWNDLAST */) == enum_list[enum_seen - 1]));
  for (UINT i = 0; i + 1 < listed; i++)
    CHECK(GetWindow(enum_list[i], 2) == enum_list[i + 1] && GetWindow(enum_list[i + 1], 3) == enum_list[i]);
  CHECK(!GetWindow(other, 5) && !GetWindow(other, 4)); /* no child, no owner yet */
  /* The owner its USER published (w32r_window.owner) and its first child. */
  HWND owned = winpos_foreign_window("Owned", WS_POPUP | WS_VISIBLE);
  {
    struct w32r_window v = {.hwnd = U32_PTR(owned), .pid = u32_pid(), .tid = u32_tid(), .class_atom = 1,
                            .flags = WS_POPUP | WS_VISIBLE, .owner = U32_PTR(other)};
    uint8_t set[sizeof(v) + 6];
    w32_copy(set, &v, sizeof(v));
    w32_copy(set + sizeof(v), "Owned", 6);
    struct w32r_reply r;
    CHECK(u32_directory(W32R_WINDOW_SET, owned, 0, 0, 0, "", set, sizeof(set), &r, 0, 0));
  }
  CHECK(GetWindow(owned, 4 /* GW_OWNER */) == other);
  HWND inner = winpos_foreign_window("Child", WS_CHILD | WS_VISIBLE);
  {
    struct w32r_window v = {.hwnd = U32_PTR(inner), .pid = u32_pid(), .tid = u32_tid(), .parent = U32_PTR(other),
                            .class_atom = 1, .flags = WS_CHILD | WS_VISIBLE};
    uint8_t set[sizeof(v) + 6];
    w32_copy(set, &v, sizeof(v));
    w32_copy(set + sizeof(v), "Child", 6);
    struct w32r_reply r;
    CHECK(u32_directory(W32R_WINDOW_SET, inner, 0, 0, 0, "", set, sizeof(set), &r, 0, 0));
  }
  CHECK(GetWindow(other, 5 /* GW_CHILD */) == inner && IsChild(other, inner) && IsWindowVisible(inner));
  winpos_foreign_free(inner);
  winpos_foreign_free(owned);
  /* Its published style answers the state queries. */
  CHECK(IsWindowVisible(other) && IsWindowEnabled(other) && !IsIconic(other) && !IsZoomed(other));
  CHECK(!IsWindowVisible(hidden) && !IsWindowEnabled(hidden) && IsIconic(hidden));
  DWORD pid = 0;
  CHECK(GetWindowThreadProcessId(other, &pid) == u32_tid() && pid == u32_pid());
  /* SetForegroundWindow hands the request to the window's thread. */
  SetLastError(0);
  CHECK(SetForegroundWindow(other));
  SetLastError(0);
  CHECK(!SetForegroundWindow(hidden) && GetLastError() == 1400);
  winpos_foreign_free(other);
  winpos_foreign_free(hidden);
  CHECK(!SetForegroundWindow(other) && GetLastError() == 1400);
  /* The window's thread: a hidden owner (Visual Basic's ThunderRT5Main)
   * gives the activation to the visible window it owns. */
  HWND owner = CreateWindowExA(0, "winpos", "Main", WS_POPUP, 0, 0, 10, 10, 0, 0, 0, 0);
  HWND form = CreateWindowExA(0, "winpos", "Form", WS_POPUP | WS_CAPTION, 0, 0, 40, 40, owner, 0, 0, 0);
  CHECK(owner && form);
  ShowWindow(form, 8 /* SW_SHOWNA */);
  struct u32_window *fw = u32_window(form);
  CHECK(fw && fw->wire);
  UINT before = outgoing_count, activations = 0;
  CHECK(SendMessageA(owner, U32_FOREGROUND, 0, 0));
  for (UINT k = before; k < outgoing_count; k++)
    if (outgoing[k].data[1] == DESK_V3_ACTIVATE) {
      CHECK(desk_get32(outgoing[k].data + 8) == fw->wire);
      activations++;
    }
  CHECK(activations == 1);
  ShowWindow(form, 0);
  CHECK(!SendMessageA(owner, U32_FOREGROUND, 0, 0)); /* nothing visible to activate */
  CHECK(DestroyWindow(form) && DestroyWindow(owner));
  discard();
  puts("TRACE fx-wormsauto foreign windows: GetWindow desktop walk across processes in EnumWindows order, "
       "directory style for IsWindowVisible/Enabled/Iconic, owner and first child across processes, SetForegroundWindow to the owner thread, "
       "hidden owner activates its visible window");
}
static void winpos_enumeration(HWND parent) {
  DWORD tid = GetWindowThreadProcessId(parent, 0);
  HWND expected[64];
  UINT n = 0;
  for (HWND h = GetTopWindow(0); h && n < 64; h = GetWindow(h, 2 /* GW_HWNDNEXT */))
    if (GetWindowThreadProcessId(h, 0) == tid)
      expected[n++] = h;
  CHECK(n >= 1);
  enum_seen = enum_stop = 0;
  CHECK(EnumThreadWindows(tid, winpos_enum, 0) && enum_seen == n);
  for (UINT i = 0; i < n; i++)
    CHECK(enum_list[i] == expected[i]);
  enum_seen = 0;
  enum_stop = 1;
  CHECK(!EnumThreadWindows(tid, winpos_enum, 0) && enum_seen == 1);
  enum_seen = enum_stop = 0;
  CHECK(EnumThreadWindows(0x7777, winpos_enum, 0) && !enum_seen);
  /* EnumChildWindows: depth first, each level from the top of the stacking */
  HWND a = CreateWindowExA(0, "winpos", 0, WS_CHILD, 0, 0, 10, 10, parent, (HANDLE)9, 0, 0);
  HWND b = CreateWindowExA(0, "winpos", 0, WS_CHILD, 0, 0, 10, 10, parent, (HANDLE)10, 0, 0);
  HWND a1 = CreateWindowExA(0, "winpos", 0, WS_CHILD, 0, 0, 5, 5, a, (HANDLE)11, 0, 0);
  CHECK(a && b && a1);
  CHECK(SetWindowPos(a, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE));
  enum_seen = 0;
  CHECK(EnumChildWindows(parent, winpos_enum, 0) && enum_seen == 3 && enum_list[0] == a &&
        enum_list[1] == a1 && enum_list[2] == b);
  enum_seen = 0;
  CHECK(!EnumChildWindows(a1, winpos_enum, 0) && !enum_seen); /* no child: FALSE */
  CHECK(DestroyWindow(a) && DestroyWindow(b));
  puts("TRACE fx-winpos enumeration: EnumThreadWindows in stacking order, early stop, unknown thread; "
       "EnumChildWindows depth first, FALSE without children");
  /* fx-wormsw16: AnyPopup (Wine 10.0 user32/win.c): a visible owned
   * top-level window; hidden or gone, the answer returns to before. */
  BOOL before = AnyPopup();
  HWND popup = CreateWindowExA(0, "winpos", 0, WS_POPUP, 0, 0, 10, 10, parent, 0, 0, 0);
  CHECK(popup && GetWindow(popup, 4 /* GW_OWNER */) == parent && AnyPopup() == before);
  ShowWindow(popup, 8 /* SW_SHOWNA */);
  CHECK(AnyPopup());
  CHECK(DestroyWindow(popup) && AnyPopup() == before);
  puts("TRACE fx-wormsw16 AnyPopup: visible owned top-level window only");
  winpos_foreign(parent);
}

/* fx-sfix-r7 (review P2): DispatchMessageW runs DispatchMessageA's
 * post-processing. A Unicode window whose WM_PAINT handler does not call
 * BeginPaint still gets its pending erase from DispatchMessage (Wine 10.0
 * win32u/message.c dispatch_message: NtUserGetUpdateRgn(hwnd, rgn, TRUE)),
 * as an ANSI one does; before, the W path skipped it. */
extern ATOM W32API RegisterClassW(const WNDCLASSW *);
extern BOOL W32API UnregisterClassW(const WCHAR *, HINSTANCE);
extern HWND W32API CreateWindowExW(DWORD, const WCHAR *, const WCHAR *, DWORD, int, int, int, int, HWND, HMENU,
                                   HINSTANCE, void *);
extern BOOL W32API PeekMessageW(MSG *, HWND, UINT, UINT, UINT);
extern LRESULT W32API DispatchMessageW(const MSG *);
extern LRESULT W32API DefWindowProcW(HWND, UINT, WPARAM, LPARAM);
static UINT wpaint_paints, wpaint_erases;
static LRESULT W32API wpaint_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_PAINT) {
    wpaint_paints++;
    return 0; /* no BeginPaint: the update stays, the erase is DispatchMessage's */
  }
  if (m == WM_ERASEBKGND) {
    wpaint_erases++;
    return 1;
  }
  return DefWindowProcW(h, m, wp, lp);
}
static void winpos_dispatch_w(HWND parent) {
  WNDCLASSW cls = {.lpfnWndProc = wpaint_proc, .lpszClassName = (const WCHAR *)u"winpos wide paint"};
  CHECK(RegisterClassW(&cls));
  HWND w = CreateWindowExW(0, (const WCHAR *)u"winpos wide paint", (const WCHAR *)u"", WS_CHILD | WS_VISIBLE,
                           5, 5, 60, 40, parent, (HMENU)30, 0, 0);
  CHECK(w && IsWindowUnicode(w));
  MSG m;
  /* GetUpdateRgn/dispatch erase is correctly delayed under an unpainted
   * ancestor. Finish creation painting before testing Unicode dispatch. */
  CHECK(UpdateWindow(parent));
  CHECK(RedrawWindow(w, 0, 0, 0x808 /* RDW_VALIDATE | RDW_NOFRAME */));
  wpaint_paints = wpaint_erases = 0;
  InvalidateRect(w, 0, 1);
  CHECK(PeekMessageW(&m, w, WM_PAINT, WM_PAINT, PM_REMOVE) && m.message == WM_PAINT && !wpaint_erases);
  DispatchMessageW(&m);
  CHECK(wpaint_paints == 1 && wpaint_erases == 1);
  ValidateRect(w, 0);
  CHECK(DestroyWindow(w) && UnregisterClassW((const WCHAR *)u"winpos wide paint", 0));
  puts("TRACE fx-sfix-r7 DispatchMessageW: the WM_PAINT post-processing of DispatchMessageA (pending erase)");
}

/* fx-sfix-r7 (review P1): WindowFromPoint sends WM_NCHITTEST down the
 * candidates and passes over HTTRANSPARENT ones (Wine 10.0
 * win32u/window.c window_from_point). New children go to the bottom of the
 * Z order, so a group box or an etched frame created before the controls
 * it frames lies above them; the controls must still take the mouse.
 * ChildWindowFromPoint keeps treating transparent areas as the control
 * (Microsoft Learn, RealChildWindowFromPoint remarks). */
HWND W32API ChildWindowFromPoint(HWND, POINT);
static void winpos_hittest(HWND parent) {
  HWND group = CreateWindowExA(0, "Button", "Group", WS_CHILD | WS_VISIBLE | BS_GROUPBOX, 0, 0,
                               200, 150, parent, (HANDLE)20, 0, 0);
  HWND frame = CreateWindowExA(0, "Static", "", WS_CHILD | WS_VISIBLE | SS_ETCHEDFRAME, 10, 60,
                               180, 70, parent, (HANDLE)21, 0, 0);
  HWND radio = CreateWindowExA(0, "Button", "Radio", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON, 20,
                               25, 100, 20, parent, (HANDLE)22, 0, 0);
  HWND push = CreateWindowExA(0, "Button", "Push", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 30, 80,
                              80, 24, parent, (HANDLE)23, 0, 0);
  HWND label = CreateWindowExA(0, "Static", "Label", WS_CHILD | WS_VISIBLE | SS_NOTIFY, 120, 25,
                               60, 20, parent, (HANDLE)24, 0, 0);
  CHECK(group && frame && radio && push && label);
  POINT p = {5, 5};
  ClientToScreen(radio, &p);
  CHECK(SendMessageA(group, WM_NCHITTEST, 0, (LPARAM)((uint16_t)p.x | ((uint32_t)(uint16_t)p.y << 16))) ==
        (LRESULT)HTTRANSPARENT);
  CHECK(WindowFromPoint(p) == radio);
  p = (POINT){5, 5};
  ClientToScreen(push, &p);
  CHECK(SendMessageA(frame, WM_NCHITTEST, 0, (LPARAM)((uint16_t)p.x | ((uint32_t)(uint16_t)p.y << 16))) ==
        (LRESULT)HTTRANSPARENT);
  CHECK(WindowFromPoint(p) == push);
  p = (POINT){5, 5};
  ClientToScreen(label, &p);
  CHECK(WindowFromPoint(p) == label); /* SS_NOTIFY: HTCLIENT */
  p = (POINT){190, 5};                /* the group box alone: its parent */
  ClientToScreen(parent, &p);
  CHECK(WindowFromPoint(p) == parent);
  POINT c = {25, 30};
  CHECK(ChildWindowFromPoint(parent, c) == group); /* not RealChildWindowFromPoint */
  CHECK(DestroyWindow(label) && DestroyWindow(push) && DestroyWindow(radio) && DestroyWindow(frame) &&
        DestroyWindow(group));
  puts("TRACE fx-sfix-r7 hit testing: WM_NCHITTEST HTTRANSPARENT group box and etched frame let the "
       "controls below them take the point; SS_NOTIFY static takes it; ChildWindowFromPoint unchanged");
}

/* A top-level window: the desktop answers each placement as apps/desktop
 * v3_place does (the content origin and size, before the RESULT), and that
 * answer belongs to the same SetWindowPos/ShowWindow. */
static struct u32_window *wp_desktop_window;
static UINT wp_serial = 500;
static RECT wp_zoom; /* the desktop's zoom: content box */
static void wp_desktop(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result || sent->data[1] != DESK_V3_PLACE || !wp_desktop_window ||
      desk_get32(sent->data + 8) != wp_desktop_window->wire)
    return;
  const uint8_t *b = sent->data + 16;
  UINT state = desk_get32(b + 20);
  int popup = (desk_get32(b + 24) & 3) == DESK_V3_POPUP;
  UINT x = desk_get32(b) + (popup ? 0 : 3), y = desk_get32(b + 4) + (popup ? 0 : 24),
       cx = desk_get32(b + 8), cy = desk_get32(b + 12);
  if (state == 3) {
    x = (UINT)wp_zoom.left;
    y = (UINT)wp_zoom.top;
    cx = (UINT)(wp_zoom.right - wp_zoom.left);
    cy = (UINT)(wp_zoom.bottom - wp_zoom.top);
  }
  UINT values[] = {cx, cy, 1, ++wp_serial, x, y, state, 0};
  event(wp_desktop_window, DESK_CONFIGURE, values, 8);
}
/* fx-wormsauto: a top-level window resized while the program holds a DC on
 * it (the Visual Basic 5 runtime keeps one per form) gets its new surface at
 * once; the held DC draws into it, clipped to the new client area. Before,
 * the resize waited for a ReleaseDC that never came. */
static void winpos_held_dc_resize(void) {
  HWND h = CreateWindowExA(0, "winpos", "Form", WS_POPUP | WS_CAPTION | WS_VISIBLE, 10, 10, 434, 205, 0, 0, 0, 0);
  CHECK(h);
  struct u32_window *w = u32_window(h);
  CHECK(w && w->wire);
  wp_desktop_window = w;
  desk_reply_hook = wp_desktop; /* the desktop answers the placement */
  discard();
  HDC dc = GetDC(h);
  CHECK(dc && w->dcs == 1);
  RECT before;
  GetClientRect(h, &before);
  CHECK(w->surface.height == (UINT)before.bottom);
  UINT sent = outgoing_count, moved = retargets;
  CHECK(SetWindowPos(h, 0, 0, 0, 434, 159, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  RECT after;
  GetClientRect(h, &after);
  CHECK(after.bottom == before.bottom - 46);
  CHECK(w->surface.height == (UINT)after.bottom && w->surface.width == (UINT)after.right);
  UINT resizes = 0;
  for (UINT k = sent; k < outgoing_count; k++)
    if (outgoing[k].data[1] == DESK_V3_RESIZE) resizes++;
  CHECK(resizes == 1 && retargets == moved + 1);
  struct test_dc *held = (struct test_dc *)dc;
  CHECK(held->surface.pixels == w->surface.pixels && held->surface.height == w->surface.height);
  CHECK(held->clips == 1 && held->clip[0].bottom == after.bottom && held->clip[0].right == after.right);
  CHECK(ReleaseDC(h, dc) && !w->dcs);
  desk_reply_hook = 0;
  wp_desktop_window = 0;
  CHECK(DestroyWindow(h));
  discard();
  puts("TRACE fx-wormsauto held DC resize: surface resized at once, held DC retargeted and clipped to the new client area");
}
static void winpos_toplevel(void) {
  wp_logged = 0;
  RECT area;
  CHECK(SystemParametersInfoA(48, 0, &area, 0));
  wp_zoom = (RECT){area.left + 3, area.top + 24, area.right - 3, area.bottom - 3};
  HWND top = CreateWindowExA(0, "winpos", "top", WS_VISIBLE | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME |
                                                    WS_MAXIMIZEBOX,
                             50, 60, 300, 200, 0, 0, 0, 0);
  CHECK(top);
  struct u32_window *w = u32_window(top);
  wp_desktop_window = w;
  desk_reply_hook = wp_desktop;
  /* move and size: one WM_GETMINMAXINFO (the desktop limits reuse it) */
  UINT at = wp_logged, places = sent_count(DESK_V3_PLACE);
  CHECK(SetWindowPos(top, 0, 70, 80, 320, 220, SWP_NOZORDER | SWP_NOACTIVATE));
  WP_EXPECT(top, at, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED,
            WM_MOVE, WM_SIZE);
  CHECK(sent_count(DESK_V3_PLACE) == places + 1 && wp_is(wp_rect(top), 70, 80, 390, 300));
  CHECK(wp_find(top, WM_MOVE, at, 0)->lp == wp_pair(73, 104) &&
        wp_find(top, WM_SIZE, at, 0)->lp == wp_pair(314, 193));
  /* maximize: the desktop zooms over the work area */
  at = wp_logged;
  ShowWindow(top, 3);
  WP_EXPECT(top, at, WM_GETMINMAXINFO, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE,
            WM_WINDOWPOSCHANGED, WM_MOVE, WM_SIZE);
  struct wp_entry *e = wp_find(top, WM_SIZE, at, 0);
  CHECK(IsZoomed(top) && e->wp == SIZE_MAXIMIZED &&
        e->lp == wp_pair(wp_zoom.right - wp_zoom.left, wp_zoom.bottom - wp_zoom.top));
  CHECK(wp_is(wp_rect(top), area.left, area.top, area.right, area.bottom));
  /* restore: back to the normal rectangle */
  at = wp_logged;
  ShowWindow(top, 9);
  CHECK(!IsZoomed(top) && wp_is(wp_rect(top), 70, 80, 390, 300) &&
        wp_find(top, WM_SIZE, at, 0)->wp == SIZE_RESTORED && !wp_find(top, WM_SIZE, at, 1));
  /* the user sizes it at the desktop below its tracking size: held, and
   * the desktop is told the held size */
  wp_track = 1;
  wp_track_min = (POINT){200, 100};
  wp_track_max = (POINT){600, 500};
  at = wp_logged;
  places = sent_count(DESK_V3_PLACE);
  UINT small[] = {144, 33, 1, ++wp_serial, 73, 104, 0, 0};
  event(w, DESK_CONFIGURE, small, 8);
  u32_pump();
  WP_EXPECT(top, at, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, WM_SIZE);
  RECT r = wp_rect(top);
  CHECK(r.right - r.left == 200 && r.bottom - r.top == 100 && sent_count(DESK_V3_PLACE) == places + 1 &&
        wp_find(top, WM_SIZE, at, 0)->lp == wp_pair(194, 73));
  /* a size it accepts is not placed back */
  at = wp_logged;
  places = sent_count(DESK_V3_PLACE);
  UINT fine[] = {294, 173, 1, ++wp_serial, 73, 104, 0, 0};
  event(w, DESK_CONFIGURE, fine, 8);
  u32_pump();
  CHECK(sent_count(DESK_V3_PLACE) == places && wp_find(top, WM_SIZE, at, 0)->lp == wp_pair(294, 173));
  /* the desktop's title button zooms it: WM_GETMINMAXINFO, then the round */
  wp_track = 0;
  at = wp_logged;
  UINT zoomed[] = {(UINT)(wp_zoom.right - wp_zoom.left), (UINT)(wp_zoom.bottom - wp_zoom.top), 1,
                   ++wp_serial, (UINT)wp_zoom.left, (UINT)wp_zoom.top, 3, 0};
  event(w, DESK_CONFIGURE, zoomed, 8);
  u32_pump();
  WP_EXPECT(top, at, WM_GETMINMAXINFO, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE,
            WM_WINDOWPOSCHANGED, WM_MOVE, WM_SIZE);
  e = wp_find(top, WM_WINDOWPOSCHANGED, at, 0);
  CHECK(IsZoomed(top) && (e->pos.flags & SWP_STATECHANGED) && wp_find(top, WM_SIZE, at, 0)->wp == SIZE_MAXIMIZED);
  wp_track = 0;
  wp_track_min = (POINT){60, 40};
  wp_track_max = (POINT){150, 100};
  desk_reply_hook = 0;
  wp_desktop_window = 0;
  CHECK(DestroyWindow(top));
  discard();
  puts("TRACE fx-winpos top-level: SetWindowPos with the desktop's answer in the same round, one "
       "WM_GETMINMAXINFO, maximize/restore through the desktop's zoom, user sizing held to the track size "
       "and placed back, desktop zoom as a SetWindowPos of the system");
}

/* DrawMenuBar is a frame change (MDI review, finding 6): a bar that wraps
 * onto a second row shrinks the client area and the window gets WM_SIZE. */
static void winpos_menu_bar(void) {
  wp_logged = 0;
  HMENU bar = CreateMenu();
  CHECK(bar && AppendMenuA(bar, MF_STRING, 801, "&One"));
  HWND top = CreateWindowExA(0, "winpos", "bar", WS_VISIBLE | WS_CAPTION | WS_SYSMENU, 10, 10, 150, 120,
                             0, bar, 0, 0);
  CHECK(top);
  RECT before, after;
  GetClientRect(top, &before);
  CHECK(AppendMenuA(bar, MF_STRING, 802, "&Second") && AppendMenuA(bar, MF_STRING | MF_MENUBREAK, 803, "&Third"));
  UINT at = wp_logged;
  CHECK(DrawMenuBar(top));
  /* the client area moved down and lost a row: WM_MOVE and WM_SIZE */
  WP_EXPECT(top, at, WM_WINDOWPOSCHANGING, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, WM_MOVE, WM_SIZE);
  GetClientRect(top, &after);
  CHECK(after.bottom < before.bottom && wp_find(top, WM_SIZE, at, 0)->lp == wp_pair(after.right, after.bottom));
  /* DrawMenuBar without a change: the frame round, no WM_SIZE */
  at = wp_logged;
  CHECK(DrawMenuBar(top));
  WP_EXPECT(top, at, WM_WINDOWPOSCHANGING, WM_NCCALCSIZE, WM_WINDOWPOSCHANGED);
  /* MDI review, finding 5: F10, then a key the program's WM_MENUCHAR
   * answers with MNC_EXECUTE on a bar item without a popup: it runs */
  CHECK(InsertMenuA(bar, 0, MF_BYPOSITION | MF_BITMAP, 804, (const char *)HBMMENU_MBAR_CLOSE));
  wp_menu_char = (UINT)((DWORD)MNC_EXECUTE << 16) | 0;
  at = wp_logged;
  CHECK(PostMessageA(top, WM_CHAR, 'z', 0) && PostMessageA(top, WM_KEYDOWN, VK_ESCAPE, 0) &&
        PostMessageA(top, WM_KEYDOWN, VK_ESCAPE, 0));
  SendMessageA(top, WM_SYSCOMMAND, SC_KEYMENU, 0);
  MSG msg;
  while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
    DispatchMessageA(&msg);
  struct wp_entry *command = wp_find(top, WM_COMMAND, at, 0);
  CHECK(wp_find(top, WM_MENUCHAR, at, 0) && command && (command->wp & 0xffff) == 804);
  wp_menu_char = 0;
  CHECK(DestroyWindow(top));
  discard();
  puts("TRACE fx-winpos menu bar: DrawMenuBar frame change resizes the client of a wrapped bar; "
       "MNC_EXECUTE runs a bar command item during keyboard tracking");
}

static void test_winpos(void) {
  WNDCLASSA cls = {.style = 8, .lpfnWndProc = wp_proc, .lpszClassName = "winpos"};
  CHECK(RegisterClassA(&cls));
  HWND parent = CreateWindowExA(0, "winpos", "parent", WS_VISIBLE | WS_CAPTION | WS_THICKFRAME, 20, 20,
                                420, 320, 0, 0, 0, 0);
  CHECK(parent);
  winpos_child(parent);
  winpos_track(parent);
  winpos_states(parent);
  winpos_noredraw(parent);
  winpos_enumeration(parent);
  winpos_hittest(parent);
  winpos_dispatch_w(parent);
  CHECK(DestroyWindow(parent));
  winpos_toplevel();
  winpos_held_dc_resize();
  winpos_menu_bar();
  discard();
  CHECK(UnregisterClassA("winpos", 0));
  puts("PASS fx-winpos WM_WINDOWPOSCHANGING/CHANGED, WM_GETMINMAXINFO, EnumThreadWindows");
}
