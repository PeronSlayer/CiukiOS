/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-xprocwin: another process's windows through the production w32srv
 * window directory, and the requests that operate on them.
 *
 * This fixture runs one USER for both kernel processes (ui_threads[2] is a
 * thread of the second process, with that process's PID and the same
 * credential). A window "of another process" is therefore a directory
 * record the second process's thread allocated: this USER's table does not
 * hold it, as on CiukiOS, where every process has its own table. The two
 * halves of a request (the sender's WM_COPYDATA / private message, the
 * receiver's handling) run through the production kernel queues; the
 * end-to-end case with two real processes is the H1 fixture
 * (tests/host/win32/installers/test_xprocwin.py). */
extern UINT u32_place_rpcs, u32_sync_rpcs;
extern int W32API GetWindowTextA(HWND, char *, int);
extern int W32API GetClassNameA(HWND, char *, int);
extern int W32API GetDlgCtrlID(HWND);
extern HWND W32API GetDlgItem(HWND, int);
extern HWND W32API GetAncestor(HWND, UINT);
extern HWND W32API GetTopWindow(HWND);
extern BOOL W32API IsWindowUnicode(HWND);
extern LONG W32API GetWindowLongW(HWND, int);
extern int W32API MapWindowPoints(HWND, HWND, POINT *, UINT);
struct xp_placement {
  UINT length, flags, show;
  POINT minimum, maximum;
  RECT normal;
};
static BOOL xp_record(HWND h, struct w32r_window *v, char *title) {
  struct { struct w32r_request r; char empty[2]; } q = {{.version = 1, .op = W32R_WINDOW_GET,
      .key = U32_PTR(h), .path_bytes = 1, .name_bytes = 1}, {0, 0}};
  static uint8_t out[W32R_MAX];
  size_t total = 0;
  if (wr_dispatch(&server, 999, &q, sizeof(q.r) + 2, out, sizeof(out), &total))
    return 0;
  struct w32r_reply r;
  memcpy(&r, out, sizeof(r));
  if (r.error || r.data_bytes < sizeof(*v) + 1)
    return 0;
  memcpy(v, out + sizeof(r), sizeof(*v));
  if (title)
    snprintf(title, 64, "%s", (const char *)out + sizeof(r) + sizeof(*v));
  return 1;
}
/* A window of the second process: allocated by its thread, complete. */
static ATOM xp_atom;
static HWND xp_foreign(HWND parent, DWORD style, DWORD ex, DWORD id, RECT window, RECT client, DWORD z,
                       DWORD owner, BOOL unicode, const char *title) {
  unsigned before = ui_kernel_current();
  ui_kernel_switch(2);
  struct w32r_reply r;
  if (!xp_atom) {
    CHECK(u32_directory(W32R_ATOM_ADD, 0, 1, 0, 0, "Xproc Pane", 0, 0, &r, 0, 0));
    xp_atom = (ATOM)r.key;
  }
  struct w32r_window v = {.pid = u32_pid(), .tid = u32_tid(), .parent = U32_PTR(parent), .class_atom = xp_atom,
                          .flags = style, .owner = owner, .exstyle = ex, .id = id, .instance = 0x00500000u,
                          .state = unicode ? W32R_WINDOW_UNICODE : 0, .window_left = window.left,
                          .window_top = window.top, .window_right = window.right, .window_bottom = window.bottom,
                          .client_left = client.left, .client_top = client.top, .client_right = client.right,
                          .client_bottom = client.bottom, .z = z};
  CHECK(u32_directory(W32R_WINDOW_ALLOC, 0, v.tid, v.class_atom, v.flags, title, &v, sizeof(v), &r, 0, 0));
  ui_kernel_switch(before);
  HWND h = (HWND)(uintptr_t)r.key;
  CHECK(h && !u32_window(h));
  return h;
}
static void xp_free(HWND h) {
  unsigned before = ui_kernel_current();
  ui_kernel_switch(2);
  struct w32r_reply r;
  CHECK(u32_directory(W32R_WINDOW_FREE, h, 0, 0, 0, "", 0, 0, &r, 0, 0));
  ui_kernel_switch(before);
}
static HWND xp_enum_seen[16];
static UINT xp_enum_count;
static BOOL W32API xp_enum(HWND h, LPARAM l) {
  (void)l;
  if (xp_enum_count < 16)
    xp_enum_seen[xp_enum_count] = h;
  xp_enum_count++;
  return 1;
}
/* The second process's thread: takes one sent message with its copied
 * payload and answers it (the receiving half is tested separately). */
static struct {
  UINT seen, message;
  WPARAM wp;
  LPARAM lp;
  uint8_t data[64];
  DWORD bytes;
  LRESULT answer;
  int busy;
} xp_peer;
static void xp_receive(void) {
  if (xp_peer.busy)
    return;
  xp_peer.busy = 1;
  unsigned before = ui_kernel_current();
  ui_kernel_switch(2);
  uint8_t buffer[128];
  struct ciuki_w32_message_args a = {.action = W32_MSG_GET, .bits = QS_SENDMESSAGE, .buffer = U32_PTR(buffer),
                                     .bytes = sizeof(buffer)};
  if (u32_message(&a) && a.result && a.token) {
    xp_peer.seen++;
    xp_peer.message = a.message.message;
    xp_peer.wp = a.message.wparam;
    xp_peer.lp = a.message.lparam;
    xp_peer.bytes = a.bytes;
    memcpy(xp_peer.data, buffer, a.bytes < sizeof(xp_peer.data) ? a.bytes : sizeof(xp_peer.data));
    struct ciuki_w32_message_args reply = {.action = W32_MSG_REPLY, .token = a.token,
                                           .message = {.lparam = (DWORD)xp_peer.answer}};
    CHECK(u32_message(&reply));
  }
  ui_kernel_switch(before);
  xp_peer.busy = 0;
}
static void test_xprocwin_queries(void) {
  discard();
  /* The second process's dialog at (100, 50) with a client area at
   * (103, 72); a pane whose own child is the RichEdit-like 0x701 control,
   * a button, a password-less edit, and an owned pop-up. */
  HWND dlg = xp_foreign(0, WS_POPUP | WS_CAPTION | WS_VISIBLE, 0x101, 0, (RECT){100, 50, 500, 350},
                        (RECT){103, 72, 497, 347}, 1, 0, 1, "Xproc viewer");
  HWND pane = xp_foreign(dlg, WS_CHILD | WS_VISIBLE, 0x200, 0x700, (RECT){10, 20, 210, 120},
                         (RECT){12, 22, 208, 118}, 7, 0, 1, "Pane");
  HWND rich = xp_foreign(pane, WS_CHILD | WS_VISIBLE, 0, 0x701, (RECT){4, 5, 104, 55}, (RECT){4, 5, 104, 55}, 3, 0, 1,
                         "Rich");
  HWND button = xp_foreign(dlg, WS_CHILD | WS_VISIBLE | WS_DISABLED, 0, 1, (RECT){300, 250, 380, 274},
                           (RECT){300, 250, 380, 274}, 9, 0, 0, "OK");
  HWND low = xp_foreign(dlg, WS_CHILD, 0, 0x701, (RECT){0, 0, 5, 5}, (RECT){0, 0, 5, 5}, 2, 0, 0, "Second 0x701");
  HWND popup = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, (RECT){200, 200, 260, 240}, (RECT){201, 201, 259, 239}, 1,
                          U32_PTR(dlg), 0, "Owned");
  /* Rectangles in screen coordinates through the parents' client areas
   * (Wine 10.0 get_window_rects, COORDS_SCREEN). */
  RECT r;
  CHECK(GetWindowRect(dlg, &r) && r.left == 100 && r.top == 50 && r.right == 500 && r.bottom == 350);
  CHECK(GetClientRect(dlg, &r) && r.left == 0 && r.top == 0 && r.right == 394 && r.bottom == 275);
  CHECK(GetWindowRect(pane, &r) && r.left == 113 && r.top == 92 && r.right == 313 && r.bottom == 192);
  CHECK(GetWindowRect(rich, &r) && r.left == 103 + 12 + 4 && r.top == 72 + 22 + 5 && r.right == 103 + 12 + 104);
  CHECK(GetClientRect(rich, &r) && r.right == 100 && r.bottom == 50);
  POINT pt = {1, 2};
  CHECK(ClientToScreen(rich, &pt) && pt.x == 103 + 12 + 4 + 1 && pt.y == 72 + 22 + 5 + 2);
  CHECK(ScreenToClient(rich, &pt) && pt.x == 1 && pt.y == 2);
  POINT pts[2] = {{0, 0}, {10, 10}};
  CHECK(MapWindowPoints(rich, 0, pts, 2) && pts[0].x == 119 && pts[1].y == 109);
  CHECK(MapWindowPoints(0, pane, pts, 2) && pts[0].x == 4 && pts[0].y == 5);
  struct xp_placement placement;
  memset(&placement, 0, sizeof(placement));
  placement.length = sizeof(placement);
  CHECK(GetWindowPlacement(button, &placement) && placement.show == 1 && placement.normal.left == 300);
  /* GetWindowLong: what the window server holds; the window procedure and
   * the instance data are refused (Wine get_window_long_size). */
  CHECK((DWORD)GetWindowLongA(button, GWL_STYLE) == (WS_CHILD | WS_VISIBLE | WS_DISABLED));
  CHECK(GetWindowLongA(pane, GWL_EXSTYLE) == 0x200 && GetWindowLongA(pane, GWL_ID) == 0x700);
  CHECK(GetWindowLongA(pane, GWL_HINSTANCE) == 0x00500000 && GetWindowLongW(pane, GWL_ID) == 0x700);
  CHECK(GetWindowLongA(pane, GWL_HWNDPARENT) == (LONG)U32_PTR(dlg));
  CHECK(GetWindowLongA(popup, GWL_HWNDPARENT) == (LONG)U32_PTR(dlg));
  SetLastError(0);
  CHECK(!GetWindowLongA(pane, GWL_WNDPROC) && GetLastError() == 5);
  SetLastError(0);
  CHECK(!GetWindowLongW(pane, GWL_WNDPROC) && GetLastError() == 5);
  SetLastError(0);
  CHECK(!GetWindowLongA(pane, GWL_USERDATA) && GetLastError() == 5);
  SetLastError(0);
  CHECK(!GetWindowLongA(pane, 0) && GetLastError() == 5);
  SetLastError(0);
  CHECK(!GetWindowLongA(pane, -100) && GetLastError() == 1413);
  CHECK(IsWindowUnicode(pane) && !IsWindowUnicode(button));
  CHECK(!IsWindowEnabled(button) && IsWindowEnabled(pane) && IsWindowVisible(rich) && !IsWindowVisible(low));
  /* The dialog's items: the first child with the identifier in its
   * stacking order (Wine 10.0 GetDlgItem); only direct children. */
  CHECK(GetDlgItem(dlg, 1) == button && GetDlgItem(pane, 0x701) == rich && GetDlgItem(dlg, 0x701) == low);
  SetLastError(0);
  CHECK(!GetDlgItem(dlg, 999) && GetLastError() == 1421);
  CHECK(GetDlgCtrlID(rich) == 0x701 && GetDlgCtrlID(dlg) == 0);
  /* Text and class from the window server. */
  char text[64];
  CHECK(GetWindowTextA(button, text, sizeof(text)) == 2 && !strcmp(text, "OK"));
  CHECK(GetClassNameA(rich, text, sizeof(text)) && !strcmp(text, "Xproc Pane"));
  /* The tree: FindWindowEx in the stacking order, its class and text. */
  CHECK(FindWindowExA(dlg, 0, "Xproc Pane", "OK") == button);
  CHECK(FindWindowExA(dlg, 0, "xproc pane", 0) == button);
  CHECK(FindWindowExA(dlg, button, "Xproc Pane", 0) == pane);
  CHECK(FindWindowExA(dlg, pane, 0, 0) == low && !FindWindowExA(dlg, low, 0, 0));
  CHECK(FindWindowExA(pane, 0, 0, "Rich") == rich && FindWindowA(0, "Xproc viewer") == dlg);
  CHECK(FindWindowExA(GetDesktopWindow(), 0, "Xproc Pane", "Owned") == popup);
  /* EnumChildWindows: depth first, each level in its stacking order. */
  xp_enum_count = 0;
  CHECK(EnumChildWindows(dlg, xp_enum, 0));
  CHECK(xp_enum_count == 4 && xp_enum_seen[0] == button && xp_enum_seen[1] == pane && xp_enum_seen[2] == rich &&
        xp_enum_seen[3] == low);
  /* GetWindow and GetTopWindow over the children of another process's window. */
  CHECK(GetWindow(dlg, 5 /* GW_CHILD */) == button && GetTopWindow(dlg) == button);
  CHECK(GetWindow(button, 2 /* GW_HWNDNEXT */) == pane && GetWindow(pane, 3 /* GW_HWNDPREV */) == button);
  CHECK(GetWindow(button, 1 /* GW_HWNDLAST */) == low && GetWindow(low, 0 /* GW_HWNDFIRST */) == button);
  CHECK(GetWindow(rich, 2) == 0 && GetWindow(popup, 4 /* GW_OWNER */) == dlg);
  /* The tree upwards. */
  CHECK(GetParent(rich) == pane && GetParent(popup) == dlg && GetParent(dlg) == 0);
  CHECK(GetAncestor(rich, 1 /* GA_PARENT */) == pane && GetAncestor(rich, 2 /* GA_ROOT */) == dlg);
  CHECK(GetAncestor(dlg, 1) == GetDesktopWindow() && GetAncestor(popup, 3 /* GA_ROOTOWNER */) == dlg);
  CHECK(IsChild(dlg, rich) && !IsChild(pane, button));
  /* Never destroyed from here (Microsoft Learn, DestroyWindow). */
  SetLastError(0);
  CHECK(!DestroyWindow(pane) && GetLastError() == 5 && IsWindow(pane));
  SetLastError(0);
  CHECK(!DestroyWindow((HWND)(uintptr_t)0x7ffff000u) && GetLastError() == 1400);
  xp_free(rich);
  xp_free(low);
  xp_free(button);
  xp_free(pane);
  xp_free(popup);
  xp_free(dlg);
  SetLastError(0);
  CHECK(!GetWindowRect(dlg, &r) && GetLastError() == 1400);
  puts("TRACE fx-xprocwin queries: GetWindowRect/GetClientRect/ClientToScreen/ScreenToClient/MapWindowPoints/"
       "GetWindowPlacement, GetWindowLong (procedure and instance data refused), GetDlgItem/GetDlgCtrlID, FindWindowEx, "
       "EnumChildWindows depth first, GetWindow/GetTopWindow, GetParent/GetAncestor, IsWindowUnicode, DestroyWindow refused");
}
/* The sending half: the request each operation sends to the window's
 * thread, with the kernel's copy of its payload. */
static void test_xprocwin_requests(void) {
  discard();
  HWND dlg = xp_foreign(0, WS_POPUP | WS_CAPTION | WS_VISIBLE, 0, 0, (RECT){100, 50, 500, 350},
                        (RECT){103, 72, 497, 347}, 1, 0, 0, "Xproc target");
  HWND hidden = xp_foreign(0, WS_POPUP, 0, 0, (RECT){0, 0, 10, 10}, (RECT){0, 0, 10, 10}, 1, 0, 0, "Hidden");
  memset(&xp_peer, 0, sizeof(xp_peer));
  ui_kernel_schedule(xp_receive);
  xp_peer.answer = 1;
  CHECK(SetWindowPos(dlg, HWND_TOPMOST, 7, 8, 90, 60, SWP_NOACTIVATE));
  CHECK(xp_peer.seen == 1 && xp_peer.message == WM_COPYDATA && xp_peer.bytes == 8 + 28);
  {
    uint32_t words[9];
    memcpy(words, xp_peer.data, sizeof(words));
    CHECK(words[0] == 0x53505743u && words[1] == 28 && words[2] == 1 && words[3] == 0xffffffffu &&
          words[4] == SWP_NOACTIVATE && (int32_t)words[5] == 7 && (int32_t)words[6] == 8 && words[7] == 90 &&
          words[8] == 60);
  }
  xp_peer.answer = 0;
  CHECK(!MoveWindow(dlg, 1, 2, 3, 4, 1) && xp_peer.seen == 2);
  xp_peer.answer = 1;
  CHECK(ShowWindow(dlg, 6 /* SW_MINIMIZE */) && xp_peer.seen == 3 && xp_peer.message == U32_SHOWWINDOW &&
        xp_peer.wp == 6);
  /* Wine NtUserShowWindow: no request when the state already answers. */
  CHECK(ShowWindow(dlg, 5 /* SW_SHOW */) && xp_peer.seen == 3);
  CHECK(!ShowWindow(hidden, 0 /* SW_HIDE */) && xp_peer.seen == 3);
  CHECK(EnableWindow(dlg, 0) && xp_peer.seen == 4 && xp_peer.message == U32_ENABLE && xp_peer.wp == 0);
  xp_peer.answer = 0x1234;
  CHECK(SetWindowLongA(dlg, GWL_EXSTYLE, 0x80) == 0x1234 && xp_peer.seen == 5 &&
        xp_peer.message == U32_SETLONG && (int)xp_peer.wp == GWL_EXSTYLE && xp_peer.lp == 0x80);
  SetLastError(0);
  CHECK(!SetWindowLongA(dlg, GWL_WNDPROC, 0x1000) && GetLastError() == 5 && xp_peer.seen == 5);
  SetLastError(0);
  CHECK(!SetWindowLongA(dlg, GWL_USERDATA, 1) && GetLastError() == 5 && xp_peer.seen == 5);
  /* SWP_ASYNCWINDOWPOS: the request is started and not waited for; the
   * answer is collected from the caller's message loop. */
  ui_kernel_schedule(0);
  UINT before = xp_peer.seen;
  CHECK(SetWindowPos(dlg, 0, 1, 1, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_ASYNCWINDOWPOS) && xp_peer.seen == before);
  xp_receive();
  CHECK(xp_peer.seen == before + 1 && xp_peer.message == WM_COPYDATA);
  MSG m;
  PeekMessageA(&m, 0, 0, 0, PM_REMOVE);
  CHECK(!u32_callbacks_pending());
  /* A window that is gone: ERROR_INVALID_WINDOW_HANDLE, nothing sent. */
  xp_free(hidden);
  SetLastError(0);
  CHECK(!SetWindowPos(hidden, 0, 0, 0, 1, 1, SWP_NOZORDER) && GetLastError() == 1400);
  SetLastError(0);
  CHECK(!ShowWindow(hidden, 5) && GetLastError() == 1400 && !EnableWindow(hidden, 1));
  xp_free(dlg);
  puts("TRACE fx-xprocwin requests: SetWindowPos/MoveWindow as a WM_COPYDATA WINDOWPOS request (SWP_ASYNCWINDOWPOS not "
       "waited for), ShowWindow/EnableWindow/SetWindowLong as private requests, refusals sent nothing");
}
/* The receiving half: another process's request arrives through the
 * kernel queue and the window's thread runs it as its own call. */
static LRESULT W32API xp_local_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_USER + 50) { /* WINHLP32's HELP_SETWINPOS shape: moved inside a sent message */
    CHECK(MoveWindow(h, (int)wp, (int)lp, 220, 140, 1));
    return 1;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static void test_xprocwin_receiver(HWND *target) {
  discard();
  WNDCLASSA cls = {.lpfnWndProc = xp_local_proc, .lpszClassName = "xproc local"};
  CHECK(RegisterClassA(&cls));
  HWND h = CreateWindowExA(0, "xproc local", "Local", WS_POPUP | WS_VISIBLE, 40, 40, 200, 100, 0, 0, 0, 0);
  CHECK(h);
  *target = h;
  discard();
  peer = 2;
  ui_kernel_schedule(schedule_peer);
  ui_kernel_switch(2);
  struct { uint32_t version, after, flags; int32_t x, y, cx, cy; } wire = {1, 0, SWP_NOZORDER | SWP_NOACTIVATE,
                                                                           30, 35, 150, 90};
  COPYDATASTRUCT c = {0x53505743u, sizeof(wire), &wire};
  CHECK(SendMessageA(h, WM_COPYDATA, 0, (LPARAM)&c) == 1);
  c.cbData = 4; /* malformed: answered 0, nothing moved */
  CHECK(SendMessageA(h, WM_COPYDATA, 0, (LPARAM)&c) == 0);
  CHECK(SendMessageA(h, U32_ENABLE, 0, 0) == 0);
  CHECK(SendMessageA(h, U32_SETLONG, (WPARAM)(intptr_t)GWL_WNDPROC, 0x1000) == 0); /* refused by the receiver too */
  CHECK(SendMessageA(h, U32_SETLONG, (WPARAM)(intptr_t)GWL_ID, 77) == 0);
  CHECK(SendMessageA(h, U32_SHOWWINDOW, 0 /* SW_HIDE */, 0) == 1);
  ui_kernel_switch(0);
  ui_kernel_schedule(0);
  struct u32_window *w = u32_window(h);
  RECT r;
  CHECK(w && GetWindowRect(h, &r) && r.left == 30 && r.top == 35 && r.right == 180 && r.bottom == 125);
  CHECK(!IsWindowEnabled(h) && !IsWindowVisible(h) && w->id == 77 && w->proc == xp_local_proc);
  ShowWindow(h, 5);
  EnableWindow(h, 1);
  discard();
  puts("TRACE fx-xprocwin receiver: another process's WINDOWPOS, enable, show and window-long requests run on the "
       "window's thread; malformed and window-procedure requests change nothing");
}
/* Publication: the window server learns this process's geometry without a
 * round trip per placement. */
static BOOL xp_matches(HWND h) {
  struct w32r_window v;
  struct u32_window *w = u32_window(h);
  RECT client;
  if (!w || !xp_record(h, &v, 0))
    return 0;
  client = u32_client_in_parent(w);
  return v.window_left == w->rect.left && v.window_top == w->rect.top && v.window_right == w->rect.right &&
         v.window_bottom == w->rect.bottom && v.client_left == client.left && v.client_top == client.top &&
         v.client_right == client.right && v.client_bottom == client.bottom && v.z == w->z &&
         v.exstyle == w->exstyle && v.id == w->id && v.flags == w->style;
}
static void test_xprocwin_publication(HWND h) {
  discard();
  struct u32_window *w = u32_window(h);
  CHECK(w && xp_matches(h));
  HWND edit = CreateWindowExA(0, "EDIT", "hunter2", WS_CHILD | WS_VISIBLE | 0x20 /* ES_PASSWORD */, 5, 5, 80, 20, h,
                              (HANDLE)(uintptr_t)42, 0, 0);
  HWND plain = CreateWindowExA(0, "EDIT", "visible", WS_CHILD | WS_VISIBLE, 5, 30, 80, 20, h,
                               (HANDLE)(uintptr_t)43, 0, 0);
  CHECK(edit && plain);
  discard();
  struct w32r_window v;
  char title[64];
  /* A password edit control's text never reaches the window server. */
  CHECK(xp_record(edit, &v, title) && !strcmp(title, "") && v.id == 42 && xp_matches(edit));
  CHECK(xp_record(plain, &v, title) && !strcmp(title, "visible"));
  SendMessageA(plain, 0xcc /* EM_SETPASSWORDCHAR */, '*', 0);
  discard();
  CHECK(xp_record(plain, &v, title) && !strcmp(title, "") && (v.flags & 0x20));
  /* (1) The program places its windows: no round trip in the call. */
  UINT sets = u32_sync_rpcs, places = u32_place_rpcs;
  CHECK(MoveWindow(h, 60, 70, 240, 150, 1) && MoveWindow(edit, 9, 9, 70, 22, 1));
  CHECK(EnableWindow(plain, 0) == 0);
  CHECK(u32_sync_rpcs == sets && u32_place_rpcs == places && !xp_matches(h));
  /* (2) ... before its next message to a thread of another process: one
   * PLACE for the moved windows, the style change as WINDOW_SET. */
  CHECK(!PostThreadMessageA(0x7777, WM_USER, 0, 0));
  CHECK(u32_place_rpcs == places + 1 && u32_sync_rpcs == sets + 1);
  CHECK(xp_matches(h) && xp_matches(edit) && xp_matches(plain) && xp_record(plain, &v, 0) && (v.flags & WS_DISABLED));
  CHECK(!PostThreadMessageA(0x7777, WM_USER, 0, 0) && u32_place_rpcs == places + 1);
  /* (3) ... before its reply: another process's SendMessage that made it
   * move its window returns after the window server has the new place. */
  peer = 2;
  ui_kernel_schedule(schedule_peer);
  ui_kernel_switch(2);
  places = u32_place_rpcs;
  CHECK(SendMessageA(h, WM_USER + 50, 15, 25) == 1);
  ui_kernel_switch(0);
  ui_kernel_schedule(0);
  CHECK(u32_place_rpcs == places + 1 && xp_record(h, &v, 0) && v.window_left == 15 && v.window_top == 25 &&
        v.window_right == 235 && v.window_bottom == 165);
  /* (4) The desktop moves it (a drag: DESK_CONFIGURE per pointer motion):
   * nothing is sent while it keeps moving, not even before a message to
   * another process; the idle point publishes it once still. */
  discard();
  int bx, by;
  u32_frame(w->style, w->exstyle, &bx, &by);
  places = u32_place_rpcs;
  sets = u32_sync_rpcs;
  MSG m;
  for (UINT i = 0; i < 20; i++) {
    UINT values[] = {(UINT)(220 - 2 * bx), (UINT)(140 - by - bx), 1, w->serial + 1, 100u + i + (UINT)bx,
                     90u + (UINT)by, 0, 0};
    event(w, DESK_CONFIGURE, values, 8);
    u32_pump();
    PeekMessageA(&m, 0, 0, 0, PM_REMOVE);
  }
  CHECK(w->rect.left == 119 && u32_place_rpcs == places && u32_sync_rpcs == sets);
  CHECK(!PostThreadMessageA(0x7777, WM_USER, 0, 0) && u32_place_rpcs == places);
  DWORD start = ui_kernel_ticks();
  CHECK(MsgWaitForMultipleObjectsEx(0, 0, 200, QS_ALLINPUT, 0) == W32_WAIT_TIMEOUT);
  CHECK(ui_kernel_ticks() - start == 200 && u32_place_rpcs == places + 1 && u32_sync_rpcs == sets && xp_matches(h));
  printf("TRACE fx-xprocwin publication: move/enable 0 round trips in the call; 1 PLACE before a message to another "
         "process or a reply; 20-motion drag 0 PLACE while moving, 1 at the idle point\n");
  CHECK(DestroyWindow(h));
  discard();
}
static void test_xprocwin(void) {
  test_xprocwin_queries();
  test_xprocwin_requests();
  HWND h = 0;
  test_xprocwin_receiver(&h);
  test_xprocwin_publication(h);
  puts("PASS fx-xprocwin another process's windows: window-server queries, requests to the owning thread, lazy "
       "publication");
}
