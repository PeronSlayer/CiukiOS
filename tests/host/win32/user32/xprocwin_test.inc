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
static uint32_t xp_state_extra; /* round 2: the extra-byte count a record publishes */
extern BOOL W32API LockSetForegroundWindow(UINT);
extern BOOL W32API AllowSetForegroundWindow(DWORD);
extern HWND W32API GetNextDlgTabItem(HWND, HWND, BOOL);
extern HWND W32API GetLastActivePopup(HWND);
extern uintptr_t W32API GetClassLongA(HWND, int);
extern uintptr_t W32API GetClassLongW(HWND, int);
extern HWND W32API WindowFromPoint(POINT);
extern BOOL W32API SystemParametersInfoW(UINT, UINT, void *, UINT);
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
                          .state = (unicode ? W32R_WINDOW_UNICODE : 0) | xp_state_extra, .window_left = window.left,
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
  SetLastError(0); /* round 2: no extra bytes published, so offset 0 is out of range without a request */
  CHECK(!GetWindowLongA(pane, 0) && GetLastError() == 1413);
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
  /* Round 2 (lead decision 2): GWL_USERDATA is set by the window's thread, as Wine's WM_WINE_SETWINDOWLONG. */
  CHECK(SetWindowLongA(dlg, GWL_USERDATA, 1) == 0x1234 && xp_peer.seen == 6 && xp_peer.message == U32_SETLONG &&
        (int)xp_peer.wp == GWL_USERDATA && xp_peer.lp == 1);
  SetLastError(0);
  CHECK(!SetWindowLongA(dlg, 0, 1) && GetLastError() == 1413 && xp_peer.seen == 6); /* no extra bytes */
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
/* fx-xprocwin round 2 (lead decisions 1, 2 and 5): the foreground lock's
 * requests, instance data and class values of another process's window,
 * GetLastActivePopup, GetNextDlgTabItem and WindowFromPoint. */
static void test_xprocwin_round2(void) {
  discard();
  /* Decision 1: the desktop decides (apps/desktop/client.c desk_fg_allowed). */
  UINT asked = fg_fixture_requests;
  SetLastError(0);
  CHECK(!LockSetForegroundWindow(0) && GetLastError() == 87 && fg_fixture_requests == asked);
  CHECK(LockSetForegroundWindow(1) && fg_fixture_requests == asked + 1 && fg_fixture_last[0] == 1);
  fg_fixture_error = -13;
  SetLastError(0);
  CHECK(!LockSetForegroundWindow(2) && GetLastError() == 5 && fg_fixture_last[0] == 2);
  CHECK(!AllowSetForegroundWindow(55) && GetLastError() == 5);
  fg_fixture_error = 0;
  CHECK(AllowSetForegroundWindow(0xffffffffu) && fg_fixture_last[0] == 3 && fg_fixture_last[1] == 0xffffffffu);
  DWORD value = 0;
  CHECK(SystemParametersInfoA(0x2000, 0, &value, 0) && value == 200000 && fg_fixture_last[0] == 6);
  CHECK(SystemParametersInfoA(0x2001, 0, (void *)(uintptr_t)5000, 1) && fg_fixture_last[0] == 4 &&
        fg_fixture_last[1] == 5000 && fg_fixture_last[2] == 1);
  CHECK(SystemParametersInfoW(0x2000, 0, &value, 0) && value == 5000);
  CHECK(SystemParametersInfoA(0x2005, 0, (void *)(uintptr_t)7, 2) && fg_fixture_last[0] == 5 && !fg_fixture_last[2]);
  CHECK(SystemParametersInfoA(0x2004, 0, &value, 0) && value == 7);
  SetLastError(0);
  CHECK(!SystemParametersInfoA(0x2000, 0, 0, 0) && GetLastError() == 87);
  fg_fixture_error = -13;
  CHECK(!SystemParametersInfoA(0x2001, 0, (void *)(uintptr_t)1, 0) && GetLastError() == 5);
  fg_fixture_error = 0;
  CHECK(SystemParametersInfoA(0x2001, 0, (void *)(uintptr_t)200000, 0) && SystemParametersInfoA(0x2005, 0, (void *)3, 0));
  /* SetForegroundWindow refused: zero, the last error untouched. */
  HWND mine = CreateWindowExA(0, "STATIC", "Mine", WS_POPUP | WS_VISIBLE, 0, 0, 50, 50, 0, 0, 0, 0);
  CHECK(mine);
  activate_fixture_error = -13;
  SetLastError(1234);
  CHECK(!SetForegroundWindow(mine) && GetLastError() == 1234);
  activate_fixture_error = 0;
  CHECK(SetForegroundWindow(mine));
  DestroyWindow(mine);
  discard();

  /* Decision 2: instance data from the window's thread, an extra-byte offset
   * checked against the count the record publishes. */
  xp_state_extra = 12u << W32R_WINDOW_EXTRA_SHIFT;
  HWND dlg = xp_foreign(0, WS_POPUP | WS_CAPTION | WS_VISIBLE, 0, 0, (RECT){300, 200, 600, 400},
                        (RECT){303, 222, 597, 397}, 5, 0, 0, "Round two");
  xp_state_extra = 0;
  DWORD pid = 0;
  GetWindowThreadProcessId(dlg, &pid);
  CHECK(pid && pid != u32_pid());
  memset(&xp_peer, 0, sizeof(xp_peer));
  ui_kernel_schedule(xp_receive);
  xp_peer.answer = 0x5151;
  CHECK(GetWindowLongA(dlg, GWL_USERDATA) == 0x5151 && xp_peer.seen == 1 && xp_peer.message == U32_GETLONG &&
        (int)xp_peer.wp == GWL_USERDATA && xp_peer.lp == U32_GETLONG_WINDOW);
  CHECK(GetWindowLongW(dlg, 8) == 0x5151 && xp_peer.seen == 2 && xp_peer.wp == 8);
  SetLastError(0);
  CHECK(!GetWindowLongA(dlg, 9) && GetLastError() == 1413 && xp_peer.seen == 2);
  CHECK(SetWindowLongA(dlg, 4, 7) == 0x5151 && xp_peer.seen == 3 && xp_peer.message == U32_SETLONG && xp_peer.wp == 4);
  SetLastError(0);
  CHECK(!GetWindowLongA(dlg, GWL_WNDPROC) && GetLastError() == 5 && xp_peer.seen == 3);
  /* Decision 5: GetClassLong (Wine 10.0 get_class_long_size, OBJ_OTHER_PROCESS). */
  CHECK(GetClassLongA(dlg, -32) == xp_atom && GetClassLongA(dlg, -18) == 12 && xp_peer.seen == 3);
  xp_peer.answer = 0x0b;
  CHECK(GetClassLongA(dlg, -26) == 0x0b && xp_peer.seen == 4 && xp_peer.message == U32_GETLONG && (int)xp_peer.wp == -26 &&
        xp_peer.lp == U32_GETLONG_CLASS);
  SetLastError(0);
  CHECK(!GetClassLongA(dlg, -14) && GetLastError() == 6 && xp_peer.seen == 4);
  SetLastError(0);
  CHECK(!GetClassLongW(dlg, -24) && GetLastError() == 6 && xp_peer.seen == 4);
  xp_peer.answer = 8; /* cbClsExtra 8, then the value */
  CHECK(GetClassLongA(dlg, 4) == 8 && xp_peer.seen == 6);
  SetLastError(0);
  CHECK(!GetClassLongA(dlg, 8) && GetLastError() == 1413 && xp_peer.seen == 7);
  /* GetLastActivePopup: from the window server (the visible owned pop-up
   * highest in the stacking), never waiting for the window's thread. */
  CHECK(GetLastActivePopup(dlg) == dlg && xp_peer.seen == 7);
  HWND older = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, (RECT){310, 250, 410, 310}, (RECT){311, 251, 409, 309}, 4,
                          U32_PTR(dlg), 0, "Owned older");
  HWND owned = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, (RECT){320, 260, 420, 320}, (RECT){321, 261, 419, 319}, 6,
                          U32_PTR(dlg), 0, "Owned two");
  HWND hidden = xp_foreign(0, WS_POPUP, 0, 0, (RECT){330, 270, 430, 330}, (RECT){331, 271, 429, 329}, 9,
                           U32_PTR(dlg), 0, "Owned hidden");
  CHECK(GetLastActivePopup(dlg) == owned && GetLastActivePopup(owned) == owned && xp_peer.seen == 7);
  xp_free(hidden);
  xp_free(older);
  /* SetForegroundWindow of another process's window: the caller's right
   * first (DESK_FG_FOR); refused, nothing reaches the window's thread. */
  fg_fixture_error = -13;
  SetLastError(77);
  CHECK(!SetForegroundWindow(dlg) && GetLastError() == 77 && fg_fixture_last[0] == 7 && fg_fixture_last[1] == pid &&
        fg_fixture_last[3] == U32_PTR(dlg) && xp_peer.seen == 7);
  fg_fixture_error = 0;
  ui_kernel_schedule(0);
  CHECK(SetForegroundWindow(dlg) && fg_fixture_last[0] == 7);
  {
    /* The window's thread received the activation request (a notify). */
    unsigned before = ui_kernel_current();
    ui_kernel_switch(2);
    uint8_t buffer[64];
    struct ciuki_w32_message_args a = {.action = W32_MSG_GET, .bits = QS_SENDMESSAGE, .buffer = U32_PTR(buffer),
                                       .bytes = sizeof(buffer)};
    CHECK(u32_message(&a) && a.result && a.message.message == U32_FOREGROUND);
    ui_kernel_switch(before);
  }
  xp_free(owned);
  /* GetNextDlgTabItem of another process's dialog (top of the stacking
   * order first; disabled controls skipped; a control parent flattened). */
  HWND e1 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 11, (RECT){10, 10, 60, 30}, (RECT){10, 10, 60, 30}, 4, 0,
                       0, "e1");
  HWND e2 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_DISABLED, 0, 12, (RECT){10, 40, 60, 60},
                       (RECT){10, 40, 60, 60}, 3, 0, 0, "e2");
  HWND e3 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 13, (RECT){10, 70, 60, 90}, (RECT){10, 70, 60, 90}, 2, 0,
                       0, "e3");
  HWND box = xp_foreign(dlg, WS_CHILD | WS_VISIBLE, WS_EX_CONTROLPARENT, 14, (RECT){100, 10, 250, 150},
                        (RECT){102, 12, 248, 148}, 1, 0, 0, "box");
  HWND e4 = xp_foreign(box, WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 15, (RECT){5, 5, 105, 25}, (RECT){5, 5, 105, 25}, 1, 0,
                       0, "e4");
  CHECK(GetNextDlgTabItem(dlg, 0, 0) == e1 && GetNextDlgTabItem(dlg, e1, 0) == e3 && GetNextDlgTabItem(dlg, e3, 0) == e4);
  CHECK(GetNextDlgTabItem(dlg, e4, 0) == e1 && GetNextDlgTabItem(dlg, e1, 1) == e4 && GetNextDlgTabItem(dlg, e3, 1) == e1);
  /* WindowFromPoint: the desktop names the top-level window at the point
   * (DESK_V3_WINDOW_AT); below another process's window the window
   * server's visible, enabled children answer. */
  window_at_fixture = U32_PTR(dlg);
  asked = window_at_requests;
  CHECK(WindowFromPoint((POINT){323, 242}) == e1 && window_at_requests == asked + 1);
  CHECK(WindowFromPoint((POINT){323, 272}) == dlg);             /* e2 is disabled */
  CHECK(WindowFromPoint((POINT){420, 249}) == e4);              /* inside the control parent */
  CHECK(WindowFromPoint((POINT){503, 382}) == dlg);             /* client area, no child */
  CHECK(WindowFromPoint((POINT){310, 205}) == dlg);             /* caption */
  window_at_fixture = 0;
  CHECK(WindowFromPoint((POINT){323, 242}) != e1);              /* not a Win32 window there: this process's own search */
  xp_free(e4);
  xp_free(box);
  xp_free(e3);
  xp_free(e2);
  xp_free(e1);
  xp_free(dlg);
  discard();
  puts("TRACE fx-xprocwin round 2: LockSetForegroundWindow/AllowSetForegroundWindow/SPI foreground values through the "
       "desktop, SetForegroundWindow refusals (own and another process's window), GWL_USERDATA and extra bytes from the "
       "window's thread, GetClassLong, GetLastActivePopup, GetNextDlgTabItem, WindowFromPoint");
}
static void test_xprocwin_receiver_round2(HWND h) {
  /* The receiving half of the round-2 requests runs on the window's thread. */
  CHECK(SetWindowLongA(h, GWL_USERDATA, 0x4242) == 0);
  peer = 2;
  ui_kernel_schedule(schedule_peer);
  ui_kernel_switch(2);
  CHECK(SendMessageA(h, U32_GETLONG, (WPARAM)(intptr_t)GWL_USERDATA, U32_GETLONG_WINDOW) == 0x4242);
  CHECK(SendMessageA(h, U32_GETLONG, (WPARAM)(intptr_t)GWL_WNDPROC, U32_GETLONG_WINDOW) == 0);
  CHECK(SendMessageA(h, U32_GETLONG, (WPARAM)(intptr_t)-24, U32_GETLONG_CLASS) == 0);
  CHECK(SendMessageA(h, U32_GETLONG, (WPARAM)(intptr_t)-32, U32_GETLONG_CLASS) == 0); /* the record answers the atom */
  CHECK(SendMessageA(h, U32_GETLONG, (WPARAM)(intptr_t)-20, U32_GETLONG_CLASS) == 0);
  CHECK(SendMessageA(h, U32_SETLONG, (WPARAM)(intptr_t)GWL_USERDATA, 0x99) == 0x4242);
  ui_kernel_switch(0);
  ui_kernel_schedule(0);
  CHECK(GetWindowLongA(h, GWL_USERDATA) == 0x99);
  discard();
  puts("TRACE fx-xprocwin round 2 receiver: GWL_USERDATA and class values answered on the window's thread; window "
       "and class procedures never");
}
/* fx-xprocwin round 3 (lead decisions of 2026-11-23): a refused
 * SetActiveWindow activates the window within its thread; the program's menu
 * loop is reported to the desktop; ChildWindowFromPoint(Ex),
 * RealChildWindowFromPoint and GetNextDlgGroupItem of another process's
 * windows answer from the window server. */
extern HWND W32API ChildWindowFromPoint(HWND, POINT);
extern HWND W32API ChildWindowFromPointEx(HWND, POINT, UINT);
extern HWND W32API RealChildWindowFromPoint(HWND, POINT);
extern HWND W32API GetNextDlgGroupItem(HWND, HWND, BOOL);
struct xp3_entry {
  HWND h;
  UINT m;
  WPARAM wp;
};
static struct xp3_entry xp3_log[32];
static UINT xp3_logged;
static LRESULT W32API xp3_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if ((m == WM_ACTIVATE || m == WM_NCACTIVATE || m == WM_SETFOCUS || m == WM_ACTIVATEAPP) && xp3_logged < 32)
    xp3_log[xp3_logged++] = (struct xp3_entry){h, m, wp};
  return DefWindowProcA(h, m, wp, lp);
}
static int xp3_find(HWND h, UINT m, UINT from) {
  for (UINT i = from; i < xp3_logged; i++)
    if (xp3_log[i].h == h && xp3_log[i].m == m)
      return (int)i;
  return -1;
}
static void test_xprocwin_round3(void) {
  discard();
  /* Decision 4: SetActiveWindow while the program may not take the
   * foreground (the desktop answers -EACCES). */
  WNDCLASSA cls = {.lpfnWndProc = xp3_proc, .lpszClassName = "XprocR3"};
  CHECK(RegisterClassA(&cls));
  HWND one = CreateWindowExA(0, "XprocR3", "One", WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_VISIBLE, 10, 10, 200, 120, 0, 0, 0, 0);
  HWND two = CreateWindowExA(0, "XprocR3", "Two", WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_VISIBLE, 40, 40, 200, 120, 0, 0, 0, 0);
  CHECK(one && two);
  u32_activate(u32_window(one), 1, 1); /* the desktop activated One */
  CHECK(GetActiveWindow() == one && GetForegroundWindow() == one);
  xp3_logged = 0;
  activate_fixture_error = -13;
  SetLastError(1234);
  CHECK(SetActiveWindow(two) == one && GetLastError() == 1234);
  CHECK(GetActiveWindow() == two && GetForegroundWindow() == one && GetFocus() == two);
  int off = xp3_find(one, WM_ACTIVATE, 0), nc = xp3_find(two, WM_NCACTIVATE, 0), on = xp3_find(two, WM_ACTIVATE, 0);
  CHECK(off >= 0 && !xp3_log[off].wp && nc > off && !xp3_log[nc].wp && on > nc && xp3_log[on].wp == 1);
  CHECK(xp3_find(two, WM_SETFOCUS, 0) > on && xp3_find(two, WM_ACTIVATEAPP, 0) < 0 && xp3_find(one, WM_ACTIVATEAPP, 0) < 0);
  /* Already the thread's active window: the previous one again, nothing sent. */
  UINT mark = xp3_logged;
  CHECK(SetActiveWindow(two) == two && xp3_logged == mark);
  /* Another failure keeps the Windows 98 answer. */
  activate_fixture_error = -12;
  CHECK(!SetActiveWindow(one) && GetLastError() == 8 && GetActiveWindow() == two);
  activate_fixture_error = 0;
  /* The desktop activates the program later: its caption is drawn active. */
  mark = xp3_logged;
  u32_activate(u32_window(two), 1, 1);
  int now = xp3_find(two, WM_NCACTIVATE, mark);
  CHECK(now >= 0 && xp3_log[now].wp == 1 && xp3_find(two, WM_ACTIVATE, mark) < 0 && GetForegroundWindow() == two);
  /* Decision 6: the program's own menu loop is an active menu at the desktop. */
  HMENU bar = CreateMenu(), file = CreatePopupMenu();
  CHECK(bar && file && AppendMenuA(file, MF_STRING, 301, "Item") && AppendMenuA(bar, MF_POPUP, (uintptr_t)file, "File") &&
        SetMenu(two, bar));
  UINT enters = fg_fixture_menu_enters, leaves = fg_fixture_menu_leaves, asked = fg_fixture_requests;
  CHECK(PostMessageA(two, WM_KEYDOWN, VK_ESCAPE, 0) && PostMessageA(two, WM_KEYDOWN, VK_ESCAPE, 0));
  SendMessageA(two, WM_SYSCOMMAND, SC_KEYMENU, 0);
  MSG msg;
  while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE))
    DispatchMessageA(&msg);
  CHECK(fg_fixture_menu_enters == enters + 1 && fg_fixture_menu_leaves == leaves + 1 && fg_fixture_requests == asked + 2 &&
        fg_fixture_menu_hwnd == U32_PTR(two) && fg_fixture_last[0] == 8 && !fg_fixture_last[1] && !fg_fixture_last[3]);
  CHECK(DestroyWindow(two) && DestroyWindow(one));
  CHECK(UnregisterClassA("XprocR3", 0));
  discard();

  /* Decision 6: ChildWindowFromPoint(Ex) and RealChildWindowFromPoint of
   * another process's dialog (client coordinates; Wine 10.0
   * NtUserChildWindowFromPointEx). */
  HWND dlg = xp_foreign(0, WS_POPUP | WS_CAPTION | WS_VISIBLE, 0, 0, (RECT){300, 200, 600, 400},
                        (RECT){303, 222, 597, 397}, 5, 0, 0, "Round three");
  HWND c1 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE, 0, 21, (RECT){10, 10, 60, 30}, (RECT){10, 10, 60, 30}, 6, 0, 0, "c1");
  HWND c2 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE | WS_DISABLED, 0, 22, (RECT){10, 40, 60, 60}, (RECT){10, 40, 60, 60}, 5,
                       0, 0, "c2");
  HWND c3 = xp_foreign(dlg, WS_CHILD, 0, 23, (RECT){10, 70, 60, 90}, (RECT){10, 70, 60, 90}, 4, 0, 0, "c3");
  HWND group = xp_foreign(dlg, WS_CHILD | WS_VISIBLE, 0x20 /* WS_EX_TRANSPARENT */, 24, (RECT){100, 10, 250, 150},
                          (RECT){102, 12, 248, 148}, 7, 0, 0, "group");
  HWND under = xp_foreign(dlg, WS_CHILD | WS_VISIBLE, 0, 25, (RECT){110, 20, 160, 40}, (RECT){110, 20, 160, 40}, 1, 0, 0,
                          "under");
  CHECK(ChildWindowFromPoint(dlg, (POINT){15, 15}) == c1);
  CHECK(ChildWindowFromPoint(dlg, (POINT){15, 45}) == c2 && ChildWindowFromPointEx(dlg, (POINT){15, 45}, 2) == dlg);
  CHECK(ChildWindowFromPoint(dlg, (POINT){15, 75}) == c3 && ChildWindowFromPointEx(dlg, (POINT){15, 75}, 1) == dlg);
  CHECK(ChildWindowFromPoint(dlg, (POINT){120, 25}) == group && RealChildWindowFromPoint(dlg, (POINT){120, 25}) == under);
  CHECK(ChildWindowFromPointEx(dlg, (POINT){120, 25}, 4) == under);
  CHECK(ChildWindowFromPoint(dlg, (POINT){200, 160}) == dlg);   /* the client area, no child */
  CHECK(!ChildWindowFromPoint(dlg, (POINT){-1, 5}) && !ChildWindowFromPoint(dlg, (POINT){300, 5}));
  xp_free(under);
  xp_free(group);
  xp_free(c3);
  xp_free(c2);
  xp_free(c1);
  /* GetNextDlgGroupItem of another process's dialog: g1..g4 one group (g3
   * disabled), g5 the next; stacking order top first is the dialog order. */
  HWND g1 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE | WS_GROUP, 0, 31, (RECT){10, 10, 60, 20}, (RECT){10, 10, 60, 20}, 9, 0,
                       0, "g1");
  HWND g2 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE, 0, 32, (RECT){10, 30, 60, 40}, (RECT){10, 30, 60, 40}, 8, 0, 0, "g2");
  HWND g3 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE | WS_DISABLED, 0, 33, (RECT){10, 50, 60, 60}, (RECT){10, 50, 60, 60}, 7,
                       0, 0, "g3");
  HWND g4 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE, 0, 34, (RECT){10, 70, 60, 80}, (RECT){10, 70, 60, 80}, 6, 0, 0, "g4");
  HWND g5 = xp_foreign(dlg, WS_CHILD | WS_VISIBLE | WS_GROUP, 0, 35, (RECT){10, 90, 60, 100}, (RECT){10, 90, 60, 100}, 5,
                       0, 0, "g5");
  CHECK(GetNextDlgGroupItem(dlg, g1, 0) == g2 && GetNextDlgGroupItem(dlg, g2, 0) == g4 && GetNextDlgGroupItem(dlg, g4, 0) == g1);
  CHECK(GetNextDlgGroupItem(dlg, g1, 1) == g4 && GetNextDlgGroupItem(dlg, g4, 1) == g2 && GetNextDlgGroupItem(dlg, g5, 0) == g5);
  CHECK(GetNextDlgGroupItem(dlg, 0, 0) == g1 && GetNextDlgGroupItem(dlg, 0, 1) == g5);
  xp_free(g5);
  xp_free(g4);
  xp_free(g3);
  xp_free(g2);
  xp_free(g1);
  xp_free(dlg);
  SetLastError(0);
  CHECK(!ChildWindowFromPoint((HWND)(uintptr_t)0x7ff0, (POINT){1, 1}) && GetLastError() == 1400);
  discard();
  puts("TRACE fx-xprocwin round 3: a refused SetActiveWindow activates within the thread (WM_NCACTIVATE FALSE, WM_ACTIVATE, "
       "focus, no WM_ACTIVATEAPP) and the caption turns active when the desktop activates it; the menu loop is reported "
       "(DESK_FG_MENU); ChildWindowFromPoint(Ex), RealChildWindowFromPoint and GetNextDlgGroupItem of another process's "
       "dialog");
}
/* fx-xprocwin round 4 (lead decisions of 2026-11-23 03:45). Decision 1: a
 * captioned top-level window is framed as the desktop draws it at the
 * scheme's DPI (appearance.h ap_caption_frame over the desktop's record and
 * its DESK_INPUT_SKIN_CAPTION flag): CREATE and PLACE name the frame origin
 * the desktop puts the content under, CONFIGURE's content origin gives back
 * the same window rectangle, AdjustWindowRectEx and GetWindowRect are the
 * desktop's pixels, at 96, 120 and 144 DPI; a new record re-frames the
 * windows (rectangle kept, client area and surface follow, WM_SIZE), except
 * a new text size, which keeps the client area (round 5, decision 2).
 * Decision 2: SetActiveWindow asks quietly (DESK_V3_ACTIVATE_QUIET), the
 * activation of ShowWindow/SetWindowPos and SetForegroundWindow do not. */
#define XP4_OVERLAPPED (WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | 0x00020000u | 0x00010000u) /* WS_OVERLAPPEDWINDOW */
extern BOOL W32API GetWindowInfo(HWND, WINDOWINFO *);
struct xp4_entry {
  HWND h;
  UINT m;
  LPARAM lp;
};
static struct xp4_entry xp4_log[64];
static UINT xp4_logged;
static LRESULT W32API xp4_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if ((m == WM_SIZE || m == WM_NCCALCSIZE || m == WM_WINDOWPOSCHANGED) && xp4_logged < 64)
    xp4_log[xp4_logged++] = (struct xp4_entry){h, m, lp};
  return DefWindowProcA(h, m, wp, lp);
}
static int xp4_find(HWND h, UINT m, UINT from) {
  for (UINT i = from; i < xp4_logged; i++)
    if (xp4_log[i].h == h && xp4_log[i].m == m)
      return (int)i;
  return -1;
}
/* The desktop's record in four parts, as DESK_INPUT_STATE carries it. */
static void xp4_snapshot(const struct appearance *value, BOOL skin) {
  UINT serial = ++appearance_fixture_serial;
  for (UINT part = 0; part < DESK_APPEARANCE_PARTS; part++) {
    struct desk_packet p = appearance_half(value, serial, part);
    if (skin)
      p.flags |= DESK_INPUT_SKIN_CAPTION;
    u32_appearance_snapshot(&p);
  }
}
/* The skin's record (theme.c desk_win32_appearance): the 24 px band as iCaptionHeight 20 over the 3 px border. */
static void xp4_skin(struct appearance *a, UINT dpi) {
  ap_default(a, 0);
  a->dpi = (uint16_t)dpi;
  a->item[AP_ACTIVE_TITLE].size = a->item[AP_INACTIVE_TITLE].size = 20;
}
static const struct ciuki_message *xp4_sent(UINT from, UINT opcode, UINT wire) {
  const struct ciuki_message *found = 0;
  for (UINT i = from; i < outgoing_count; i++)
    if (outgoing[i].data[0] == 3 && outgoing[i].data[1] == opcode && desk_get32(outgoing[i].data + 8) == wire)
      found = &outgoing[i];
  return found;
}
static UINT xp4_activation(UINT from, UINT wire) {
  const struct ciuki_message *m = xp4_sent(from, DESK_V3_ACTIVATE, wire);
  return m ? desk_get32(m->data + 20) : 0xffffffffu;
}
static void test_xprocwin_round4(void) {
  discard();
  WNDCLASSA cls = {.lpfnWndProc = xp4_proc, .lpszClassName = "XprocR4"};
  CHECK(RegisterClassA(&cls));
  int border, band;
  u32_caption_frame(&border, &band);
  CHECK(border == 3 && band == 24); /* no record: Windows' 3 and 24 */
  /* A program's first window, before any call that reads the desktop's record: CreateWindowEx reads it
   * first (the desktop answers with the skin at 120 DPI), so the CREATE already has the desktop's frame. */
  {
    struct appearance first;
    xp4_skin(&first, 120);
    ap_encode(&first, snapshot_appearance);
    use_appearance_snapshot = 1;
    snapshot_skin_caption = 1;
    ui_kernel_pause(1100); /* the settings read is due again */
    UINT before = outgoing_count;
    HWND h = CreateWindowExA(0, "XprocR4", "First", XP4_OVERLAPPED | WS_VISIBLE, 100, 80, 300, 200, 0, 0, 0, 0);
    CHECK(h && u32_window(h)->wire);
    const struct ciuki_message *create = xp4_sent(before, DESK_CREATE_WINDOW, u32_window(h)->wire);
    CHECK(create && desk_get32(create->data + 28) == 100 && desk_get32(create->data + 32) == 80 &&
          desk_get32(create->data + 36) == 300 - 8 && desk_get32(create->data + 40) == 200 - 30 - 4);
    u32_caption_frame(&border, &band);
    CHECK(border == 4 && band == 30);
    CHECK(DestroyWindow(h));
    use_appearance_snapshot = 0;
    snapshot_skin_caption = 0;
    discard();
  }
  static const UINT dpis[3] = {96, 120, 144};
  for (UINT k = 0; k < 3; k++) {
    struct appearance skin;
    xp4_skin(&skin, dpis[k]);
    xp4_snapshot(&skin, 1);
    int b = ap_scale(&skin, 3), t = ap_scale(&skin, 24);
    u32_caption_frame(&border, &band);
    CHECK(border == b && band == t && (k || (b == 3 && t == 24)) && (k != 1 || (b == 4 && t == 30)) &&
          (k != 2 || (b == 5 && t == 36)));
    /* The skin's metrics add up to the band at these DPIs (SM_CYFRAME + SM_CYCAPTION = iCaptionHeight + 1). */
    CHECK(GetSystemMetrics(32) == b && GetSystemMetrics(33) == b && GetSystemMetrics(33) + GetSystemMetrics(4) == t);
    UINT before = outgoing_count;
    HWND h = CreateWindowExA(0, "XprocR4", "Four", XP4_OVERLAPPED | WS_VISIBLE, 100, 80, 300, 200, 0, 0, 0, 0);
    CHECK(h);
    struct u32_window *w = u32_window(h);
    CHECK(w && w->wire);
    const struct ciuki_message *create = xp4_sent(before, DESK_CREATE_WINDOW, w->wire);
    CHECK(create);
    /* CREATE: the frame origin and the content inside the desktop's frame (desktop.c desk_frame). */
    CHECK(desk_get32(create->data + 28) == 100 && desk_get32(create->data + 32) == 80 &&
          desk_get32(create->data + 36) == (UINT)(300 - 2 * b) && desk_get32(create->data + 40) == (UINT)(200 - t - b));
    RECT r, c;
    GetWindowRect(h, &r);
    GetClientRect(h, &c);
    CHECK(r.left == 100 && r.top == 80 && r.right == 400 && r.bottom == 280);
    CHECK(!c.left && !c.top && c.right == 300 - 2 * b && c.bottom == 200 - t - b);
    POINT o = {0, 0};
    ClientToScreen(h, &o);
    CHECK(o.x == 100 + b && o.y == 80 + t);
    RECT adjust = {0, 0, c.right, c.bottom};
    CHECK(AdjustWindowRectEx(&adjust, XP4_OVERLAPPED, 0, 0) && adjust.left == -b && adjust.top == -t &&
          adjust.right == c.right + b && adjust.bottom == c.bottom + b);
    WINDOWINFO info = {.cbSize = sizeof(info)};
    CHECK(GetWindowInfo(h, &info) && info.cxWindowBorders == (UINT)b);
    /* The desktop places the content (CONFIGURE: content origin and size): the same frame around it. */
    UINT moved[] = {(UINT)c.right, (UINT)c.bottom, 1, 0x4400 + k, (UINT)(130 + b), (UINT)(100 + t), 0, 0};
    event(w, DESK_CONFIGURE, moved, 8);
    u32_pump();
    GetWindowRect(h, &r);
    CHECK(r.left == 130 && r.top == 100 && r.right == 430 && r.bottom == 300);
    /* A move names the frame origin; nothing creeps (q3exec4). */
    before = outgoing_count;
    CHECK(SetWindowPos(h, 0, 150, 120, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
    const struct ciuki_message *place = xp4_sent(before, DESK_V3_PLACE, w->wire);
    CHECK(place && desk_get32(place->data + 16) == 150 && desk_get32(place->data + 20) == 120 &&
          desk_get32(place->data + 24) == (UINT)c.right && desk_get32(place->data + 28) == (UINT)c.bottom);
    /* A captionless pop-up keeps its exact frame at every DPI. */
    HWND tip = CreateWindowExA(0, "XprocR4", "", WS_POPUP | WS_BORDER | WS_VISIBLE, 10, 10, 50, 20, 0, 0, 0, 0);
    CHECK(tip);
    GetWindowRect(tip, &r);
    GetClientRect(tip, &c);
    CHECK(r.right - r.left == 50 && c.right == 48 && c.bottom == 18);
    CHECK(DestroyWindow(tip) && DestroyWindow(h));
    discard();
  }
  /* A classic scheme (sent without the flag here: since fx-xprocwin round 6 USER no longer reads it): the band is
   * border + iCaptionHeight + 1 as for every scheme (Windows Standard 1/18 at 120 DPI: 1 and 25, round 5: 23). */
  struct appearance classic;
  ap_builtin(&classic, 0);
  classic.dpi = 120;
  xp4_snapshot(&classic, 0);
  u32_caption_frame(&border, &band);
  CHECK(border == 1 && band == 25);
  /* Accessibility High Contrast: the scheme's own sizes, the same rule (High Contrast White (large): 7 and
   * 7 + 31 + 1 = 39 at 120 DPI: 9 and 49). */
  struct appearance skin;
  xp4_skin(&skin, 120);
  xp4_snapshot(&skin, 1);
  int large = hc_index("High Contrast White (large)");
  CHECK(large >= 0);
  u32_contrast_load(0x7f, (unsigned)large, 1);
  u32_caption_frame(&border, &band);
  CHECK(border == 9 && band == 49);
  u32_contrast_load(0x7e, 0, 1);
  u32_caption_frame(&border, &band);
  CHECK(border == 4 && band == 30);
  /* A new record re-frames the windows: the rectangle stays (the desktop keeps its frame), the client area
   * and the surface follow, the program hears WM_NCCALCSIZE, WM_WINDOWPOSCHANGED and WM_SIZE; no placement. */
  xp4_skin(&skin, 96);
  xp4_snapshot(&skin, 1);
  HWND h = CreateWindowExA(0, "XprocR4", "Live", XP4_OVERLAPPED | WS_VISIBLE, 100, 80, 300, 200, 0, 0, 0, 0);
  CHECK(h);
  struct u32_window *w = u32_window(h);
  CHECK(w && w->wire);
  UINT shown[] = {294, 173, 1, 0x4500, 103, 104, 0, 0};
  event(w, DESK_CONFIGURE, shown, 8);
  u32_pump();
  discard();
  RECT r, c;
  UINT before = outgoing_count, mark = xp4_logged = 0;
  /* fx-xprocwin round 5 (lead decision 2): a new text size keeps the client area (294 x 173) and the frame grows
   * around it from the same top left corner (5 and 36 at 144 DPI), as the desktop grows its frame
   * (desk_frames_follow): WM_NCCALCSIZE and WM_WINDOWPOSCHANGED, no WM_SIZE, no surface change, no placement. */
  xp4_skin(&skin, 144);
  xp4_snapshot(&skin, 1);
  GetWindowRect(h, &r);
  GetClientRect(h, &c);
  CHECK(r.left == 100 && r.top == 80 && r.right == 100 + 294 + 10 && r.bottom == 80 + 173 + 36 + 5 &&
        c.right == 294 && c.bottom == 173);
  int nc = xp4_find(h, WM_NCCALCSIZE, mark), changed = xp4_find(h, WM_WINDOWPOSCHANGED, mark),
      size = xp4_find(h, WM_SIZE, mark);
  CHECK(nc >= 0 && changed > nc && size < 0);
  CHECK(!xp4_sent(before, DESK_V3_RESIZE, w->wire) && !xp4_sent(before, DESK_V3_PLACE, w->wire));
  /* A scheme at the same text size (Windows Standard, 2 and 30 at 144 DPI, round 6) keeps the rectangle and the client
   * area follows (round 4; ReactOS SpiNotifyNCMetricsChanged): WM_SIZE and the surface, no placement. */
  before = outgoing_count; mark = xp4_logged;
  struct appearance standard;
  ap_builtin(&standard, 0);
  standard.dpi = 144;
  xp4_snapshot(&standard, 0);
  GetWindowRect(h, &r);
  GetClientRect(h, &c);
  CHECK(r.left == 100 && r.top == 80 && r.right == 404 && r.bottom == 294 && c.right == 304 - 4 && c.bottom == 214 - 30 - 2);
  nc = xp4_find(h, WM_NCCALCSIZE, mark); changed = xp4_find(h, WM_WINDOWPOSCHANGED, mark); size = xp4_find(h, WM_SIZE, mark);
  CHECK(nc >= 0 && changed > nc && size > changed && xp4_log[size].lp == (LPARAM)((182u << 16) | 300u));
  const struct ciuki_message *resize = xp4_sent(before, DESK_V3_RESIZE, w->wire);
  CHECK(resize && desk_get32(resize->data + 16) == 300 && desk_get32(resize->data + 20) == 182);
  CHECK(!xp4_sent(before, DESK_V3_PLACE, w->wire));
  /* The same record again changes nothing. */
  mark = xp4_logged;
  xp4_snapshot(&standard, 0);
  CHECK(xp4_find(h, WM_SIZE, mark) < 0 && xp4_find(h, WM_NCCALCSIZE, mark) < 0);
  xp4_snapshot(&skin, 1);
  /* Decision 2: SetActiveWindow asks quietly; ShowWindow's activation and SetForegroundWindow do not. */
  HWND other = CreateWindowExA(0, "XprocR4", "Other", XP4_OVERLAPPED, 140, 120, 200, 120, 0, 0, 0, 0);
  CHECK(other);
  struct u32_window *ow = u32_window(other);
  before = outgoing_count;
  ShowWindow(other, 5 /* SW_SHOW */);
  CHECK(ow->wire && xp4_activation(before, ow->wire) == 1);
  u32_activate(w, 1, 1);
  before = outgoing_count;
  CHECK(SetActiveWindow(other) == h && xp4_activation(before, ow->wire) == (1u | DESK_V3_ACTIVATE_QUIET));
  u32_activate(w, 1, 1);
  before = outgoing_count;
  CHECK(SetForegroundWindow(other) && xp4_activation(before, ow->wire) == 1);
  u32_activate(w, 1, 1);
  before = outgoing_count;
  CHECK(SetWindowPos(other, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER) &&
        xp4_activation(before, ow->wire) == 1);
  CHECK(DestroyWindow(other) && DestroyWindow(h));
  CHECK(UnregisterClassA("XprocR4", 0));
  /* No record: Windows' 3 and 24 again (the fixture's other windows go back with it). */
  u32_appearance_load("");
  u32_caption_frame(&border, &band);
  CHECK(border == 3 && band == 24);
  discard();
  puts("TRACE fx-xprocwin round 4: captioned windows framed as the desktop at 96/120/144 DPI (CREATE/PLACE frame "
       "origin, CONFIGURE, GetWindowRect, AdjustWindowRectEx, GetWindowInfo), classic and High Contrast records, "
       "pop-ups exact, a new text size keeps the client area (round 5), a scheme at the same size keeps the rectangle "
       "(WM_SIZE, surface); SetActiveWindow asks quietly, "
       "ShowWindow/SetWindowPos/SetForegroundWindow do not");
}
/* fx-xprocwin round 5. Decision 1: a SystemParametersInfo appearance write goes to the desktop
 * (DESK_APPEARANCE_SPI) with only what the program changed against what USER reported, in 96-DPI units of
 * the Win32 view; USER32 writes no file and answers the desktop's new record when the call returns.
 * Decision 2: a new text size keeps the restore rectangle's client area of a minimized or maximized window,
 * and a maximized window keeps filling its rectangle. */
static UINT xp5_setting_37;
static LRESULT W32API xp5_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == 0x1a && wp == 37)
    xp5_setting_37++;
  return xp4_proc(h, m, wp, lp);
}
static void test_xprocwin_round5(void) {
  discard();
  WNDCLASSA cls = {.lpfnWndProc = xp5_proc, .lpszClassName = "XprocR5"};
  CHECK(RegisterClassA(&cls));
  struct appearance skin;
  xp4_skin(&skin, 120);
  ap_encode(&skin, snapshot_appearance);
  use_appearance_snapshot = 1;
  snapshot_skin_caption = 1;
  xp4_snapshot(&skin, 1);
  uint8_t ncm[340] = {0};
  w32_put32(ncm, 340);
  CHECK(SystemParametersInfoA(41, 340, ncm, 0));
  CHECK(w32_u32(ncm + 4) == 4 && w32_u32(ncm + 20) == 25 && (int32_t)w32_u32(ncm + 24) == -17); /* at 120 DPI */
  /* Written back unchanged: the action and its flags, nothing else. */
  UINT writes = spi_fixture_requests;
  CHECK(SystemParametersInfoA(42, 340, ncm, 3));
  struct ap_spi q;
  CHECK(spi_fixture_requests == writes + 1 && ap_spi_decode(&q, spi_fixture_last, AP_SPI_BYTES) && q.action == 42 &&
        q.flags == 3 && !q.size_mask && !q.font_mask && !q.effect_mask);
  /* A 30-pixel caption (24 at 96 DPI), a 12-point caption font, Inconsolata for the message font; "Tahoma" for
   * the menu font names no face the desktop draws and is not sent. */
  w32_put32(ncm + 20, 30);
  w32_put32(ncm + 24, (DWORD)-20);
  strcpy((char *)ncm + 160 + 28, "Tahoma");
  strcpy((char *)ncm + 280 + 28, "Inconsolata");
  CHECK(SystemParametersInfoA(42, 340, ncm, 1));
  CHECK(ap_spi_decode(&q, spi_fixture_last, AP_SPI_BYTES) && q.action == 42 && q.flags == 1 &&
        q.size_mask == 1u << AP_SPI_TITLE && q.size[AP_SPI_TITLE] == 24 &&
        q.font_mask == ((1u << AP_SPI_FONT_CAPTION) | AP_SPI_FONT_FACE(AP_SPI_FONT_MESSAGE)) &&
        q.font[AP_SPI_FONT_CAPTION].points == 12 && q.font[AP_SPI_FONT_CAPTION].style == 1 &&
        q.font[AP_SPI_FONT_MESSAGE].face == AP_SPI_FACE_FIXED);
  /* The desktop's new record is in force when the call returns. */
  uint8_t back[340] = {0};
  w32_put32(back, 340);
  CHECK(SystemParametersInfoA(41, 340, back, 0) && w32_u32(back + 20) == 30 && (int32_t)w32_u32(back + 24) == -20 &&
        !strcmp((char *)back + 280 + 28, "Inconsolata") && !strcmp((char *)back + 160 + 28, "Inter"));
  /* A caption below Appearance's 18 pixels is refused before anything travels. */
  writes = spi_fixture_requests;
  w32_put32(back + 20, 10);
  CHECK(!SystemParametersInfoA(42, 340, back, 1) && GetLastError() == 87 && spi_fixture_requests == writes);
  /* SPIF_SENDCHANGE: this program's top-level windows hear the action (the desktop tells the others). */
  HWND h = CreateWindowExA(0, "XprocR5", "Five", XP4_OVERLAPPED | WS_VISIBLE, 100, 80, 300, 200, 0, 0, 0, 0);
  CHECK(h);
  discard();
  xp5_setting_37 = 0;
  CHECK(SystemParametersInfoA(37, 0, 0, 2) && ap_spi_decode(&q, spi_fixture_last, AP_SPI_BYTES) && q.action == 37 &&
        q.flags == 2 && q.effect_mask == AP_FULL_DRAG && !q.effects);
  MSG msg;
  for (UINT i = 0; i < 64 && PeekMessageA(&msg, 0, 0, 0, 1); i++)
    DispatchMessageA(&msg);
  CHECK(xp5_setting_37 == 1);
  CHECK(SystemParametersInfoA(37, 1, 0, 0));
  CHECK(DestroyWindow(h));
  /* Decision 2: a minimized and a maximized window at 96 DPI, then 144 DPI. */
  xp4_skin(&skin, 96);
  ap_encode(&skin, snapshot_appearance);
  xp4_snapshot(&skin, 1);
  HWND low = CreateWindowExA(0, "XprocR5", "Min", XP4_OVERLAPPED | WS_VISIBLE, 100, 80, 300, 200, 0, 0, 0, 0);
  HWND high = CreateWindowExA(0, "XprocR5", "Max", XP4_OVERLAPPED | WS_VISIBLE, 120, 90, 300, 200, 0, 0, 0, 0);
  CHECK(low && high);
  ShowWindow(low, 6 /* SW_MINIMIZE */);
  ShowWindow(high, 3 /* SW_MAXIMIZE */);
  CHECK(IsIconic(low) && IsZoomed(high));
  struct xp_placement pl = {.length = sizeof(pl)}, ph = {.length = sizeof(ph)}, al = {.length = sizeof(al)},
                      ah = {.length = sizeof(ah)};
  RECT zoomed, now;
  CHECK(GetWindowPlacement(low, &pl) && GetWindowPlacement(high, &ph) && GetWindowRect(high, &zoomed));
  xp4_skin(&skin, 144);
  xp4_snapshot(&skin, 1);
  CHECK(GetWindowPlacement(low, &al) && GetWindowPlacement(high, &ah) && GetWindowRect(high, &now));
  CHECK(al.normal.left == pl.normal.left && al.normal.top == pl.normal.top &&
        al.normal.right == pl.normal.right + 4 && al.normal.bottom == pl.normal.bottom + 14);
  CHECK(ah.normal.left == ph.normal.left && ah.normal.right == ph.normal.right + 4 && ah.normal.bottom == ph.normal.bottom + 14);
  CHECK(EqualRect(&now, &zoomed) && IsZoomed(high) && IsIconic(low));
  CHECK(DestroyWindow(low) && DestroyWindow(high));
  CHECK(UnregisterClassA("XprocR5", 0));
  use_appearance_snapshot = 0;
  snapshot_skin_caption = 0;
  u32_appearance_load("");
  discard();
  puts("TRACE fx-xprocwin round 5: SystemParametersInfo appearance writes go to the desktop with only the changed "
       "values (unchanged NONCLIENTMETRICS, caption, caption font, a family the desktop draws, an unknown face kept, "
       "refused sizes, SENDCHANGE); a new text size keeps minimized and maximized windows' restore client areas");
}
/* fx-xprocwin round 6 (lead decision 4): the title and menu are Windows' units in the desktop's record for every
 * scheme, so a program setting iCaptionHeight 24 or iMenuHeight 19 on the skin reads them back (round 5 read 20
 * and 18), and USER frames its windows with border + caption + 1 (28). */
static void test_xprocwin_round6(void) {
  discard();
  struct appearance skin;
  xp4_skin(&skin, 96);
  CHECK(skin.item[AP_MENU].size == 18);
  ap_encode(&skin, snapshot_appearance);
  use_appearance_snapshot = 1;
  snapshot_skin_caption = 1;
  xp4_snapshot(&skin, 1);
  int border, band;
  u32_caption_frame(&border, &band);
  CHECK(border == 3 && band == 24 && GetSystemMetrics(4) == 21 && GetSystemMetrics(15) == 19);
  uint8_t ncm[340] = {0};
  w32_put32(ncm, 340);
  CHECK(SystemParametersInfoA(41, 340, ncm, 0) && w32_u32(ncm + 20) == 20 && w32_u32(ncm + 156) == 18);
  w32_put32(ncm + 20, 24);
  w32_put32(ncm + 156, 19);
  struct ap_spi q;
  CHECK(SystemParametersInfoA(42, 340, ncm, 1));
  CHECK(ap_spi_decode(&q, spi_fixture_last, AP_SPI_BYTES) && q.size_mask == ((1u << AP_SPI_TITLE) | (1u << AP_SPI_MENU)) &&
        q.size[AP_SPI_TITLE] == 24 && q.size[AP_SPI_MENU] == 19);
  uint8_t back[340] = {0};
  w32_put32(back, 340);
  CHECK(SystemParametersInfoA(41, 340, back, 0) && w32_u32(back + 20) == 24 && w32_u32(back + 156) == 19);
  CHECK(GetSystemMetrics(4) == 25 && GetSystemMetrics(15) == 20 && GetSystemMetrics(33) + GetSystemMetrics(4) == 28);
  u32_caption_frame(&border, &band);
  CHECK(border == 3 && band == 28);
  /* Back to the skin's own figures. */
  w32_put32(back + 20, 20);
  w32_put32(back + 156, 18);
  CHECK(SystemParametersInfoA(42, 340, back, 1));
  u32_caption_frame(&border, &band);
  CHECK(band == 24 && GetSystemMetrics(4) == 21 && GetSystemMetrics(15) == 19);
  use_appearance_snapshot = 0;
  snapshot_skin_caption = 0;
  u32_appearance_load("");
  discard();
  puts("TRACE fx-xprocwin round 6: iCaptionHeight 24 and iMenuHeight 19 set on the skin read back (SM_CYCAPTION 25, "
       "SM_CYMENU 20, band 28 = SM_CYFRAME + SM_CYCAPTION), the skin's 20/18 again give 24");
}
/* Round 7: the cost of asking about another process's windows every frame
 * (fx-wormsplay measured ~350 w32srv round trips a second from Worms
 * Armageddon's front end, each with a 64 KiB reply buffer). A live window
 * is asked of w32srv every time, as its owner may change it at any moment
 * (Windows 98 reads USER's shared heap, there is nothing to keep); the
 * reply buffer is the record's size. A window its owner destroyed answers
 * as invalid without a round trip from the first answer on (w32srv never
 * reuses a handle); a handle w32srv has not issued yet is always asked. */
static void test_xprocwin_round7(void) {
  discard();
  HWND top = xp_foreign(0, WS_POPUP | WS_VISIBLE, 0, 0, (RECT){40, 30, 680, 510}, (RECT){40, 30, 680, 510}, 1, 0, 0,
                        "Round 7 front end");
  HWND control[6];
  for (UINT i = 0; i < 6; i++)
    control[i] = xp_foreign(top, WS_CHILD | WS_VISIBLE, 0, 1000 + i, (RECT){10, 10 + 40 * (LONG)i, 210, 40 + 40 * (LONG)i},
                            (RECT){10, 10 + 40 * (LONG)i, 210, 40 + 40 * (LONG)i}, 2 + i, 0, 0, "Button");
  exchange_window_get_cap = 0;
  UINT before = exchanges, rpcs = u32_directory_rpcs;
  for (UINT frame = 0; frame < 10; frame++)
    for (UINT i = 0; i < 6; i++)
      CHECK(IsWindow(control[i]) && IsWindowVisible(control[i]));
  UINT live = exchanges - before;
  printf("TRACE fx-xprocwin round 7: 10 frames x 6 live foreign controls (IsWindow + IsWindowVisible): %u w32srv "
         "exchanges (%u counted by USER), reply buffer %lu bytes (was %lu)\n",
         live, u32_directory_rpcs - rpcs, (unsigned long)exchange_window_get_cap, (unsigned long)W32R_MAX);
  /* One for IsWindow, two for IsWindowVisible (the control, then its
   * top-level parent). */
  CHECK(live == 10 * 6 * 3 && u32_directory_rpcs - rpcs == live);
  CHECK(exchange_window_get_cap == sizeof(struct w32r_reply) + sizeof(struct w32r_window) + W32R_NAME &&
        exchange_window_get_cap < 2048);
  /* The owner destroys the screen. */
  for (UINT i = 0; i < 6; i++)
    xp_free(control[i]);
  before = exchanges;
  for (UINT frame = 0; frame < 10; frame++)
    for (UINT i = 0; i < 6; i++) {
      RECT r;
      SetLastError(0);
      CHECK(!IsWindow(control[i]) && GetLastError() == 1400);
      CHECK(!IsWindowVisible(control[i]) && !GetWindowRect(control[i], &r) && !IsWindowEnabled(control[i]));
    }
  UINT gone = exchanges - before;
  printf("TRACE fx-xprocwin round 7: 10 frames x 6 controls another process destroyed: %u w32srv exchanges\n", gone);
  CHECK(gone == 6); /* the first IsWindow of each */
  /* A handle above every one w32srv has issued: asked each time (it may be
   * the next window's), and invalid until it exists. */
  HWND future = u32_hwnd_of(U32_PTR(control[5]) + 4096);
  before = exchanges;
  CHECK(!IsWindow(future) && !IsWindow(future) && exchanges - before == 2);
  /* The live frame is still asked (its owner may hide it at any time). */
  before = exchanges;
  CHECK(IsWindowVisible(top) && exchanges - before == 1);
  xp_free(top);
  CHECK(!IsWindow(top));
  before = exchanges;
  CHECK(!IsWindowVisible(top) && exchanges == before);
  discard();
  puts("TRACE fx-xprocwin round 7: foreign lookups cost one bounded record each, destroyed handles none");
}
static void test_xprocwin(void) {
  test_xprocwin_queries();
  test_xprocwin_requests();
  HWND h = 0;
  test_xprocwin_receiver(&h);
  test_xprocwin_receiver_round2(h);
  test_xprocwin_publication(h);
  test_xprocwin_round2();
  test_xprocwin_round3();
  test_xprocwin_round4();
  test_xprocwin_round5();
  test_xprocwin_round6();
  test_xprocwin_round7();
  puts("PASS fx-xprocwin another process's windows: window-server queries, requests to the owning thread, lazy "
       "publication");
}
