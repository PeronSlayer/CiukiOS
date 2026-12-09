/* fx-w32resize: a Win32 top-level window moved and sized at the desktop, over
 * the production USER (owner report 2026-11-27, WinRAR 5.x on upd12v: "it
 * starts to flicker and does not respond" while resized). A WinRAR-like
 * window (a ReBar-like band holding a toolbar, a list and a status bar, laid
 * out in WM_SIZE with BeginDeferWindowPos/DeferWindowPos/EndDeferWindowPos)
 * is sized step by step through the desktop's move/size loop
 * (DESK_V3_SIZEMOVE) as Windows 98 runs it in DefWindowProc:
 *  - WM_GETMINMAXINFO and WM_ENTERSIZEMOVE at the press, WM_EXITSIZEMOVE at
 *    the release, GetGUIThreadInfo GUI_INMOVESIZE between them (Microsoft
 *    Learn WM_ENTERSIZEMOVE/WM_EXITSIZEMOVE; Wine 10.0 dlls/win32u/defwnd.c
 *    sys_command_size_move);
 *  - per step one WM_SIZING (the WMSZ_ edge, screen rectangle the program
 *    may change, then placed and told to the desktop), one WM_SIZE, the
 *    repaint of what the step invalidated, one publication, then the ACK
 *    that lets the desktop send the next step;
 *  - the new surface is never black when the desktop takes it (the old bits
 *    at the top left, the class colour elsewhere);
 *  - without "Show window contents while dragging" WM_EXITSIZEMOVE precedes
 *    the single placement;
 *  - a plain resize invalidates what it exposed unless the class has
 *    CS_HREDRAW/CS_VREDRAW (Microsoft Learn Window Class Styles, WM_NCCALCSIZE);
 *  - a window without a caption answering HTCAPTION over its client area is
 *    dragged by it (WM_NCHITTEST -> WM_NCLBUTTONDOWN -> SC_MOVE), and so is one
 *    that sends WM_NCLBUTTONDOWN(HTCAPTION, 0) from its WM_LBUTTONDOWN.
 * Checks are counted (FAIL lines) so a run on the code before the change
 * lists every difference; the test then requires none.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef DESK_V3_SIZEMOVE /* the protocol before fx-w32resize: compiled, failing */
#define DESK_V3_SIZEMOVE 137u
#define DESK_SIZEMOVE_BEGIN 1u
#define DESK_SIZEMOVE_END 2u
#define DESK_SIZEMOVE_ACK 3u
#define DESK_SIZEMOVE_FULL 1u
#define DESK_SIZEMOVE_KEYBOARD 2u
#define DESK_SIZEMOVE_CANCELLED 4u
#endif
#ifndef WM_SIZING
#define WM_SIZING 0x0214u
#endif
#ifndef WS_OVERLAPPEDWINDOW
#define WS_OVERLAPPEDWINDOW (WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)
#endif
HANDLE W32API BeginDeferWindowPos(int);
HANDLE W32API DeferWindowPos(HANDLE, HWND, HWND, int, int, int, int, UINT);
BOOL W32API EndDeferWindowPos(HANDLE);
#ifndef WM_MOVING
#define WM_MOVING 0x0216u
#endif
static UINT rz_fail;
#define RZ_EXPECT(x, what)                                                                  \
  do {                                                                                      \
    if (!(x)) {                                                                             \
      rz_fail++;                                                                            \
      printf("FAIL fx-w32resize %s (%s:%d: %s)\n", what, __FILE__, __LINE__, #x);           \
    }                                                                                       \
  } while (0)
struct rz_entry {
  HWND h;
  UINT m;
  WPARAM wp;
  LPARAM lp;
  UINT out; /* outgoing_count when the message arrived */
};
static struct rz_entry rz_log[4096];
static UINT rz_logged;
static HWND rz_main, rz_bar, rz_tool, rz_list, rz_status;
static UINT rz_snap;          /* WM_SIZING: width held to a multiple of 16 */
static BOOL rz_caption_client; /* WM_NCHITTEST: HTCAPTION over the client area */
static BOOL rz_trick;          /* WM_LBUTTONDOWN: ReleaseCapture + WM_NCLBUTTONDOWN(HTCAPTION, 0) */
static UINT rz_black_surfaces, rz_resizes_seen;
static RECT rz_last_sizing;
static void rz_note(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (rz_logged < sizeof(rz_log) / sizeof(rz_log[0]))
    rz_log[rz_logged++] = (struct rz_entry){h, m, wp, lp, outgoing_count};
}
static void rz_layout(HWND h) {
  RECT c;
  GetClientRect(h, &c);
  HANDLE dwp = BeginDeferWindowPos(3);
  dwp = DeferWindowPos(dwp, rz_bar, 0, 0, 0, c.right, 30, SWP_NOZORDER | SWP_NOACTIVATE);
  dwp = DeferWindowPos(dwp, rz_list, 0, 0, 30, c.right, c.bottom - 30 - 20, SWP_NOZORDER | SWP_NOACTIVATE);
  dwp = DeferWindowPos(dwp, rz_status, 0, 0, c.bottom - 20, c.right, 20, SWP_NOZORDER | SWP_NOACTIVATE);
  CHECK(dwp && EndDeferWindowPos(dwp));
}
static LRESULT W32API rz_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  rz_note(h, m, wp, lp);
  if (h == rz_main && m == WM_SIZE && rz_bar)
    rz_layout(h);
  if (h == rz_bar && m == WM_SIZE && rz_tool) /* the band keeps its toolbar at its full width */
    SetWindowPos(rz_tool, 0, 2, 2, (int)(lp & 0xffff) - 4, 26, SWP_NOZORDER | SWP_NOACTIVATE);
  if (h == rz_main && m == WM_SIZING) {
    RECT *r = (RECT *)lp;
    if (rz_snap)
      r->right = r->left + (r->right - r->left) / 16 * 16;
    rz_last_sizing = *r;
    return 1;
  }
  if (h == rz_main && m == WM_NCHITTEST && rz_caption_client) {
    LRESULT hit = DefWindowProcA(h, m, wp, lp);
    return hit == HTCLIENT ? HTCAPTION : hit;
  }
  if (h == rz_main && m == WM_LBUTTONDOWN && rz_trick) {
    ReleaseCapture();
    SendMessageA(h, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    return 0;
  }
  if (m == WM_PAINT && h != rz_main) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    FillRect(dc, &c, (HBRUSH)(uintptr_t)(h == rz_list ? 6 /* COLOR_WINDOW + 1 */ : 16 /* COLOR_BTNFACE + 1 */));
    EndPaint(h, &ps);
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static UINT rz_count(HWND h, UINT m, UINT from) {
  UINT n = 0;
  for (UINT k = from; k < rz_logged; k++)
    n += (!h || rz_log[k].h == h) && rz_log[k].m == m;
  return n;
}
static int rz_at(HWND h, UINT m, UINT from) {
  for (UINT k = from; k < rz_logged; k++)
    if ((!h || rz_log[k].h == h) && rz_log[k].m == m)
      return (int)k;
  return -1;
}
static UINT rz_sent(UINT op, UINT from) {
  UINT n = 0;
  for (UINT k = from; k < outgoing_count; k++)
    n += outgoing[k].data[1] == op;
  return n;
}
/* The fake desktop: answers PLACE as v3_place does (wp_desktop) and looks
 * at every new surface when it receives it, as the compositor would show
 * it at once. */
static void rz_desktop(const struct ciuki_message *sent, BOOL after_result) {
  wp_desktop(sent, after_result);
  if (after_result || sent->data[1] != DESK_V3_RESIZE || !sent->fd_count)
    return;
  for (UINT i = 0; i < HARNESS_SURFACES; i++)
    if (surfaces[i].fd == sent->fds[0]) {
      const uint32_t *px = surfaces[i].s.pixels;
      UINT black = 0;
      for (UINT k = 0; k < surfaces[i].s.width * surfaces[i].s.height; k++)
        black += !(px[k] & 0xffffffu);
      rz_resizes_seen++;
      rz_black_surfaces += black != 0;
      return;
    }
}
static void rz_configure(struct u32_window *w, UINT cw, UINT ch, UINT x, UINT y, UINT serial) {
  UINT values[] = {cw, ch, 1, serial, x, y, 0, 0};
  event(w, DESK_CONFIGURE, values, 8);
  u32_pump();
}
static void rz_sizemove(struct u32_window *w, UINT phase, UINT edge, UINT flags) {
  UINT values[] = {phase, edge, flags};
  event(w, DESK_V3_SIZEMOVE, values, 3);
  u32_pump();
}
static void rz_drain(void) {
  MSG msg;
  for (UINT i = 0; i < 2000 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); i++) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
}
static int rz_ack_serial(UINT from) {
  int at = -1;
  for (UINT k = from; k < outgoing_count; k++)
    if (outgoing[k].data[1] == DESK_V3_SIZEMOVE && desk_get32(outgoing[k].data + 16) == DESK_SIZEMOVE_ACK)
      at = (int)k;
  return at < 0 ? -1 : (int)desk_get32(outgoing[at].data + 20);
}
/* The WinRAR-like window sized step by step at the desktop, full drag. */
static void rz_full_drag(void) {
  rz_logged = 0;
  rz_main = CreateWindowExA(0, "RzMain", "WinRAR-like", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 406, 327, 0, 0, 0, 0);
  CHECK(rz_main);
  rz_bar = CreateWindowExA(0, "RzBand", 0, WS_CHILD | WS_VISIBLE, 0, 0, 10, 30, rz_main, 0, 0, 0);
  rz_tool = CreateWindowExA(0, "RzBand", 0, WS_CHILD | WS_VISIBLE, 2, 2, 6, 26, rz_bar, 0, 0, 0);
  rz_list = CreateWindowExA(0, "RzList", 0, WS_CHILD | WS_VISIBLE, 0, 30, 10, 10, rz_main, 0, 0, 0);
  rz_status = CreateWindowExA(0, "RzBand", 0, WS_CHILD | WS_VISIBLE, 0, 280, 10, 20, rz_main, 0, 0, 0);
  CHECK(rz_bar && rz_tool && rz_list && rz_status);
  rz_layout(rz_main);
  struct u32_window *w = u32_window(rz_main);
  CHECK(w && w->wire);
  wp_desktop_window = w;
  desk_reply_hook = rz_desktop;
  discard();
  RECT client;
  GetClientRect(rz_main, &client);
  POINT origin = {0, 0};
  ClientToScreen(rz_main, &origin);
  UINT cw = (UINT)client.right, ch = (UINT)client.bottom;
  /* The press on the bottom-right sizing border. */
  UINT at = rz_logged;
  rz_sizemove(w, DESK_SIZEMOVE_BEGIN, 8 /* WMSZ_BOTTOMRIGHT */, DESK_SIZEMOVE_FULL);
  RZ_EXPECT(rz_count(rz_main, WM_ENTERSIZEMOVE, at) == 1, "WM_ENTERSIZEMOVE at the press");
  RZ_EXPECT(rz_count(rz_main, WM_GETMINMAXINFO, at) == 1 &&
                rz_at(rz_main, WM_GETMINMAXINFO, at) < rz_at(rz_main, WM_ENTERSIZEMOVE, at),
            "WM_GETMINMAXINFO before WM_ENTERSIZEMOVE");
  U32GUITHREADINFO gi = {.cbSize = sizeof(gi)};
  CHECK(GetGUIThreadInfo(GetCurrentThreadId(), &gi));
  RZ_EXPECT(gi.hwndMoveSize == rz_main && (gi.flags & U32_GUI_INMOVESIZE), "GetGUIThreadInfo GUI_INMOVESIZE in the loop");
  UINT steps = 10, sizings = 0, sizes = 0, early_publish = 0, ack_ok = 0, double_paint = 0, places = 0, published = 0, ordered = 0;
  rz_black_surfaces = rz_resizes_seen = 0;
  for (UINT k = 1; k <= steps; k++) {
    rz_snap = k == 5;
    UINT from = rz_logged, out = outgoing_count, serial = ++wp_serial;
    rz_configure(w, cw + 9 * k, ch + 7 * k, (UINT)origin.x, (UINT)origin.y, serial);
    sizings += rz_count(rz_main, WM_SIZING, from) == 1 && rz_log[rz_at(rz_main, WM_SIZING, from)].wp == 8;
    sizes += rz_count(rz_main, WM_SIZE, from) == 1;
    /* fx-resize: one step in Wine 10.0's order (win32u/window.c set_window_pos: WM_WINDOWPOSCHANGING, whose
     * DefWindowProc asks WM_GETMINMAXINFO and clamps to the track sizes (defwnd.c handle_window_pos_changing),
     * WM_NCCALCSIZE, WM_WINDOWPOSCHANGED, whose DefWindowProc sends WM_SIZE), after the loop's WM_SIZING. */
    {
      int sizing = rz_at(rz_main, WM_SIZING, from), changing = rz_at(rz_main, WM_WINDOWPOSCHANGING, from),
          minmax = changing >= 0 ? rz_at(rz_main, WM_GETMINMAXINFO, (UINT)changing) : -1,
          calc = rz_at(rz_main, WM_NCCALCSIZE, from), changed = rz_at(rz_main, WM_WINDOWPOSCHANGED, from),
          size = rz_at(rz_main, WM_SIZE, from);
      int in_order = sizing >= 0 && sizing < changing && changing < minmax && minmax < calc && calc < changed && changed < size;
      ordered += in_order;
      if (!in_order)
        printf("TRACE fx-resize step %u order: SIZING %d CHANGING %d MINMAX %d NCCALCSIZE %d CHANGED %d SIZE %d\n", k, sizing,
               changing, minmax, calc, changed, size);
    }
    int ack = -1;
    for (UINT q = out; q < outgoing_count; q++)
      if (outgoing[q].data[1] == DESK_V3_SIZEMOVE && desk_get32(outgoing[q].data + 16) == DESK_SIZEMOVE_ACK)
        ack = (int)q;
    /* every publication of the step comes after its last paint, then the ACK */
    UINT last_paint = 0;
    for (UINT q = from; q < rz_logged; q++)
      if (rz_log[q].m == WM_PAINT || rz_log[q].m == WM_ERASEBKGND)
        last_paint = rz_log[q].out > last_paint ? rz_log[q].out : last_paint;
    UINT damage = 0;
    for (UINT q = out; q < outgoing_count; q++)
      if (outgoing[q].data[1] == DESK_DAMAGE) {
        damage++;
        if (q < last_paint || (ack >= 0 && (int)q > ack))
          early_publish++;
      }
    published += damage > 0;
    ack_ok += ack >= 0 && (int32_t)(desk_get32(outgoing[ack].data + 20) - serial) >= 0;
    if (!(ack >= 0 && (int32_t)(desk_get32(outgoing[ack].data + 20) - serial) >= 0))
      printf("TRACE fx-w32resize step %u serial %u: ACK %d (%u)\n", k, serial, ack,
             ack >= 0 ? desk_get32(outgoing[ack].data + 20) : 0u);
    for (HWND *hw = (HWND[]){rz_main, rz_bar, rz_tool, rz_list, rz_status, 0}; *hw; hw++)
      double_paint += rz_count(*hw, WM_PAINT, from) > 1;
    if (k == 5) {
      /* WM_SIZING held the width to 16 pixels: that rectangle is placed */
      RECT r;
      GetWindowRect(rz_main, &r);
      places = rz_sent(DESK_V3_PLACE, out);
      RZ_EXPECT((r.right - r.left) % 16 == 0 && EqualRect(&r, &rz_last_sizing) && places >= 1,
                "WM_SIZING's changed rectangle is placed and told to the desktop");
    }
  }
  rz_snap = 0;
  RZ_EXPECT(sizings == steps, "one WM_SIZING (WMSZ_BOTTOMRIGHT) per step");
  RZ_EXPECT(sizes == steps, "one WM_SIZE per step");
  RZ_EXPECT(ordered == steps, "each step: WM_SIZING, WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE, "
                              "WM_WINDOWPOSCHANGED, WM_SIZE (Wine 10.0 order)");
  RZ_EXPECT(ack_ok == steps, "each step acknowledged with its CONFIGURE serial");
  RZ_EXPECT(!early_publish && published == steps, "each step's paints published in the step, after its last paint and before the ACK");
  RZ_EXPECT(!double_paint, "no window painted twice in one step");
  RZ_EXPECT(rz_resizes_seen >= steps - 1 && !rz_black_surfaces, "no new surface is black when the desktop takes it");
  /* The release: WM_EXITSIZEMOVE, the loop over. */
  at = rz_logged;
  UINT out = outgoing_count;
  rz_sizemove(w, DESK_SIZEMOVE_END, 8, DESK_SIZEMOVE_FULL);
  RZ_EXPECT(rz_count(rz_main, WM_EXITSIZEMOVE, at) == 1, "WM_EXITSIZEMOVE at the release");
  RZ_EXPECT(!rz_sent(DESK_V3_SIZEMOVE, out), "no ACK outside a step");
  CHECK(GetGUIThreadInfo(GetCurrentThreadId(), &gi));
  RZ_EXPECT(!gi.hwndMoveSize && !(gi.flags & U32_GUI_INMOVESIZE), "GetGUIThreadInfo after the loop");
  /* Without "Show window contents while dragging": WM_EXITSIZEMOVE, then the
   * single placement of the outline (Wine sys_command_size_move order). */
  GetClientRect(rz_main, &client);
  origin = (POINT){0, 0};
  ClientToScreen(rz_main, &origin);
  at = rz_logged;
  out = outgoing_count;
  rz_sizemove(w, DESK_SIZEMOVE_BEGIN, 2 /* WMSZ_RIGHT */, 0);
  rz_sizemove(w, DESK_SIZEMOVE_END, 2, 0);
  rz_configure(w, (UINT)client.right + 40, (UINT)client.bottom, (UINT)origin.x, (UINT)origin.y, ++wp_serial);
  int exit_at = rz_at(rz_main, WM_EXITSIZEMOVE, at), size_at = rz_at(rz_main, WM_SIZE, at);
  RZ_EXPECT(rz_count(rz_main, WM_ENTERSIZEMOVE, at) == 1 && exit_at >= 0 && size_at > exit_at,
            "outline: WM_EXITSIZEMOVE before the one WM_SIZE");
  RZ_EXPECT(!rz_count(rz_main, WM_SIZING, at), "outline: no WM_SIZING after the loop");
  RZ_EXPECT(rz_ack_serial(out) < 0, "outline: the final placement is no step");
  rz_drain();
  printf("TRACE fx-w32resize full drag: %u steps, %u WM_SIZING, %u WM_SIZE, %u surfaces taken, %u black, "
         "%u steps published, %u early publications, the WM_SIZING snap placed (%u PLACE); outline order EXITSIZEMOVE "
         "then SIZE\n",
         steps, sizings, sizes, rz_resizes_seen, rz_black_surfaces, published, early_publish, places);
  desk_reply_hook = 0;
  wp_desktop_window = 0;
  CHECK(DestroyWindow(rz_main));
  rz_main = rz_bar = rz_tool = rz_list = rz_status = 0;
  discard();
}
/* A plain resize at the desktop invalidates what it exposed, the old bits
 * kept at the top left; CS_HREDRAW | CS_VREDRAW invalidates everything. */
static void rz_exposure(void) {
  for (UINT redraw = 0; redraw <= 1; redraw++) {
    HWND h = CreateWindowExA(0, redraw ? "RzRedraw" : "RzList", "plain", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 60, 60,
                             206, 177, 0, 0, 0, 0);
    CHECK(h);
    struct u32_window *w = u32_window(h);
    wp_desktop_window = w;
    desk_reply_hook = rz_desktop;
    discard();
    CHECK(!w->update.n);
    RECT client;
    GetClientRect(h, &client);
    POINT origin = {0, 0};
    ClientToScreen(h, &origin);
    int top, right, bottom;
    u32_nonclient(w, &top, &right, &bottom);
    uint32_t *px = w->surface.pixels;
    px[(10 + top) * (w->surface.pitch / 4) + 10] = 0x123456u; /* drawn earlier */
    rz_configure(w, (UINT)client.right + 40, (UINT)client.bottom + 30, (UINT)origin.x, (UINT)origin.y, ++wp_serial);
    BOOL old_spot = 0, new_spot = 0;
    for (UINT k = 0; k < w->update.n; k++) {
      POINT a = {10, 10}, b = {client.right + 30, client.bottom + 20};
      old_spot |= PtInRect(&w->update.r[k], a);
      new_spot |= PtInRect(&w->update.r[k], b);
    }
    uint32_t *now = w->surface.pixels;
    UINT pitch = w->surface.pitch / 4;
    if (redraw)
      RZ_EXPECT(old_spot && new_spot, "CS_HREDRAW | CS_VREDRAW: the whole client area invalidated");
    else {
      RZ_EXPECT(!old_spot && new_spot, "no CS_HREDRAW/CS_VREDRAW: only the exposed area invalidated");
      RZ_EXPECT(now[(10 + top) * pitch + 10] == 0x123456u, "the old bits carried to the new surface");
      /* set_pos erases what it exposed at once (fx-hlrun, Wine set_window_pos):
       * the fixture GDI's fill; never the black of a fresh surface */
      RZ_EXPECT(now[(client.bottom + 20 + top) * pitch + client.right + 30] & 0xffffffu,
                "the exposed area erased, not black");
    }
    desk_reply_hook = 0;
    wp_desktop_window = 0;
    CHECK(DestroyWindow(h));
    discard();
  }
  puts("TRACE fx-w32resize exposure: plain class keeps its bits and repaints the exposed strips; "
       "CS_HREDRAW|CS_VREDRAW repaints whole");
}
/* A window dragged by its client area: WM_NCHITTEST HTCAPTION, and the
 * WM_NCLBUTTONDOWN(HTCAPTION, 0) a program sends from WM_LBUTTONDOWN. */
static void rz_client_drag(void) {
  for (UINT trick = 0; trick <= 1; trick++) {
    rz_logged = 0;
    rz_main = CreateWindowExA(0, "RzMain", "skin", WS_POPUP | WS_VISIBLE, 100, 100, 200, 120, 0, 0, 0, 0);
    CHECK(rz_main);
    struct u32_window *w = u32_window(rz_main);
    wp_desktop_window = w;
    desk_reply_hook = rz_desktop;
    rz_caption_client = !trick;
    rz_trick = trick;
    discard();
    RECT before;
    GetWindowRect(rz_main, &before);
    POINT so = u32_surface_origin(w);
    UINT down[10] = {0, 0, 0, CIUKI_INPUT_BUTTON, 5000000u, 0, 1, 1, 0, 0};
    UINT up[10] = {0, 0, 0, CIUKI_INPUT_BUTTON, 5100000u, 0, 1, 0, 0, 0};
    UINT start[10] = {0, 0, 0, CIUKI_INPUT_MOTION, 0, 0, 0, 40, 30, 0};
    UINT moved[10] = {0, 0, 0, CIUKI_INPUT_MOTION, 0, 0, 0, 40 + 30, 30 + 20, 0};
    (void)so;
    event(w, DESK_MOTION, start, 10);
    event(w, DESK_BUTTON, down, 10);
    event(w, DESK_MOTION, moved, 10);
    event(w, DESK_BUTTON, up, 10);
    UINT at = rz_logged;
    u32_pump();
    rz_drain();
    RECT after;
    GetWindowRect(rz_main, &after);
    OffsetRect(&before, 30, 20);
    RZ_EXPECT(rz_count(rz_main, WM_NCLBUTTONDOWN, at) >= 1 || trick, "WM_NCHITTEST HTCAPTION makes WM_NCLBUTTONDOWN");
    RZ_EXPECT(rz_count(rz_main, WM_ENTERSIZEMOVE, at) == 1 && rz_count(rz_main, WM_EXITSIZEMOVE, at) == 1,
              trick ? "WM_NCLBUTTONDOWN(HTCAPTION, 0) from WM_LBUTTONDOWN enters the move loop"
                    : "the client-area caption enters the move loop");
    RZ_EXPECT(EqualRect(&before, &after), trick ? "moved by the pointer from the press position (message pos)"
                                                : "moved by the pointer over its client area");
    rz_caption_client = rz_trick = 0;
    desk_reply_hook = 0;
    wp_desktop_window = 0;
    CHECK(DestroyWindow(rz_main));
    rz_main = 0;
    discard();
  }
  puts("TRACE fx-w32resize client drag: HTCAPTION from WM_NCHITTEST and WM_NCLBUTTONDOWN(HTCAPTION, 0) move "
       "a captionless window through DefWindowProc's loop");
}
static void test_w32resize(void) {
  WNDCLASSA main_class = {.style = 8, .lpfnWndProc = rz_proc, .hbrBackground = (HBRUSH)(uintptr_t)16,
                          .lpszClassName = "RzMain"};
  WNDCLASSA band = {.style = 3 /* CS_VREDRAW | CS_HREDRAW, as comctl32's bands */, .lpfnWndProc = rz_proc,
                    .hbrBackground = (HBRUSH)(uintptr_t)16, .lpszClassName = "RzBand"};
  WNDCLASSA list = {.style = 8, .lpfnWndProc = rz_proc, .hbrBackground = (HBRUSH)(uintptr_t)6,
                    .lpszClassName = "RzList"};
  WNDCLASSA redraw = {.style = 3, .lpfnWndProc = rz_proc, .hbrBackground = (HBRUSH)(uintptr_t)6,
                      .lpszClassName = "RzRedraw"};
  CHECK(RegisterClassA(&main_class) && RegisterClassA(&band) && RegisterClassA(&list) && RegisterClassA(&redraw));
  rz_fail = 0;
  rz_exposure();    /* no new protocol: first, so a run before the change shows them */
  rz_client_drag();
  rz_full_drag();
  CHECK(UnregisterClassA("RzMain", 0) && UnregisterClassA("RzBand", 0) && UnregisterClassA("RzList", 0) &&
        UnregisterClassA("RzRedraw", 0));
  printf("RESULT fx-w32resize USER failures=%u\n", rz_fail);
  CHECK(!rz_fail);
  puts("PASS fx-w32resize USER: desktop move/size loop messages, one WM_SIZE and one paint per step, ACK pacing, "
       "no black surface, exposure only, client-area drag");
}
