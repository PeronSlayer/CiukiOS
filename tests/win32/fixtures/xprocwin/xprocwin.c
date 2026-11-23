/* Authored two-process fixture (fx-xprocwin): one program looks at and
 * operates on another program's windows, as WinHelp's caller does with
 * WINHLP32, installers waiting for a dialog, automation and task switchers
 * do. On Windows every HWND is a system-wide handle (Microsoft Learn:
 * GetWindowRect, GetDlgItem, GetWindowLong, EnumChildWindows, SetWindowPos,
 * ShowWindow, PostMessage take any process's window; GetWindowText "If the
 * target window is owned by another process ... retrieves the window text"
 * without a message; DestroyWindow "A thread cannot use DestroyWindow to
 * destroy a window created by a different thread"; GetWindowLong of another
 * process's window procedure fails with ERROR_ACCESS_DENIED as in Wine 10.0
 * win32u/window.c get_window_long_size).
 *
 *   XPROCWIN.EXE          the caller: starts "XPROCWIN.EXE child", finds its
 *                         window, checks every query against the target's own
 *                         answer (the target reports its local values through
 *                         SendMessage), operates on it, closes it with a
 *                         posted WM_CLOSE, and writes C:\WINDOWS\TEMP\XPROCWIN.TXT
 *                         ("PASS ..." or the first "FAIL <n> ..."), exit 0/1.
 *   XPROCWIN.EXE child    the target: a top-level window with an edit
 *                         control 0x701, a button 1 "Accept", a password edit
 *                         3, a panel 0x700 with a button 5 "Inner"; answers
 *                         WM_APP+n with its own geometry and state.
 * No commercial bytes. SPDX-License-Identifier: MIT */
#include <w32/kernel32.h>
#include <w32/user32.h>
#include <w32/controls.h>
#include <w32/shell.h>
extern char *W32API GetCommandLineA(void);
extern void W32API ExitProcess(DWORD);
extern void W32API Sleep(DWORD);
extern HINSTANCE W32API GetModuleHandleA(const char *);
extern BOOL W32API GetExitCodeProcess(HANDLE, DWORD *);
extern HWND W32API GetAncestor(HWND, UINT);
extern int W32API GetDlgCtrlID(HWND);
#define WM_APP_ 0x8000u
#define Q_WINDOW_LT (WM_APP_ + 1)  /* the target's own GetWindowRect: MAKELONG(left, top) */
#define Q_WINDOW_RB (WM_APP_ + 2)  /* ... (right, bottom) */
#define Q_CONTROL_LT (WM_APP_ + 3) /* wParam: control id; its GetWindowRect */
#define Q_CONTROL_RB (WM_APP_ + 4)
#define Q_CLIENT (WM_APP_ + 5)     /* wParam: control id; its client size */
#define Q_ORIGIN (WM_APP_ + 6)     /* wParam: control id; ClientToScreen(0, 0) */
#define Q_POSTED (WM_APP_ + 7)     /* the sum of the posted WM_APP+8 parameters seen */
#define M_POSTED (WM_APP_ + 8)
#define Q_ENABLED (WM_APP_ + 9)    /* wParam: control id; IsWindowEnabled as the target sees it */
/* fx-xprocwin round 2 (lead decisions 2 and 5) */
#define Q_TAB (WM_APP_ + 10)       /* wParam: control id (0 none), lParam: previous; GetNextDlgTabItem's control id */
#define Q_ATOM (WM_APP_ + 11)      /* the target's own GetClassLong(GCW_ATOM) */
#define Q_USERDATA (WM_APP_ + 12)  /* the target's own GWL_USERDATA */
#define Q_POPUP (WM_APP_ + 13)     /* the target's own GetLastActivePopup (its activation history) */
/* fx-xprocwin round 3 (lead decision 6) */
#define Q_CHILD_AT (WM_APP_ + 14)  /* wParam: CWP_ flags, lParam: MAKELONG(x, y) client; ChildWindowFromPointEx */
#define Q_REAL_AT (WM_APP_ + 15)   /* lParam: MAKELONG(x, y) client; RealChildWindowFromPoint */
#define Q_GROUP (WM_APP_ + 16)     /* wParam: control id (0 none), lParam: previous; GetNextDlgGroupItem's control id */
extern HWND W32API GetNextDlgTabItem(HWND, HWND, BOOL);
extern HWND W32API GetNextDlgGroupItem(HWND, HWND, BOOL);
extern HWND W32API ChildWindowFromPoint(HWND, POINT);
extern HWND W32API ChildWindowFromPointEx(HWND, POINT, UINT);
extern HWND W32API RealChildWindowFromPoint(HWND, POINT);
extern HWND W32API GetLastActivePopup(HWND);
extern uintptr_t W32API GetClassLongA(HWND, int);
extern uintptr_t W32API SetClassLongA(HWND, int, intptr_t);
static unsigned errors, step;
static char report[512];
static unsigned report_n;
static void say(const char *s) {
  while (*s && report_n + 1 < sizeof(report)) report[report_n++] = *s++;
}
static void say_number(unsigned v) {
  char b[12];
  unsigned n = 0;
  do b[n++] = (char)('0' + v % 10); while ((v /= 10) && n < sizeof(b));
  while (n && report_n + 1 < sizeof(report)) report[report_n++] = b[--n];
}
#define CHECK(c, text) do { step++; if (!(c) && !errors++) { say("FAIL "); say_number(step); say(" " text "\r\n"); } } while (0)
static int equal(const char *a, const char *b) {
  while (*a && *a == *b) a++, b++;
  return *a == *b;
}
static int has(const char *line, const char *word) {
  for (; *line; line++) {
    unsigned i = 0;
    while (word[i] && line[i] == word[i]) i++;
    if (!word[i]) return 1;
  }
  return 0;
}
static void pump(void) {
  MSG m;
  while (PeekMessageA(&m, 0, 0, 0, 1)) {
    TranslateMessage(&m);
    DispatchMessageA(&m);
  }
}

/* ---- the target ----------------------------------------------------------- */
static unsigned posted_sum;
static HWND target;
static LRESULT pack(int a, int b) { return (LRESULT)(((DWORD)(uint16_t)a) | ((DWORD)(uint16_t)b << 16)); }
static HWND control(WPARAM id) {
  if (id == 5) return GetDlgItem(GetDlgItem(target, 0x700), 5);
  return GetDlgItem(target, (int)id);
}
static LRESULT W32API target_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  RECT r;
  POINT p = {0, 0};
  switch (m) {
  case Q_WINDOW_LT: GetWindowRect(h, &r); return pack(r.left, r.top);
  case Q_WINDOW_RB: GetWindowRect(h, &r); return pack(r.right, r.bottom);
  case Q_CONTROL_LT: GetWindowRect(control(w), &r); return pack(r.left, r.top);
  case Q_CONTROL_RB: GetWindowRect(control(w), &r); return pack(r.right, r.bottom);
  case Q_CLIENT: GetClientRect(control(w), &r); return pack(r.right, r.bottom);
  case Q_ORIGIN: ClientToScreen(control(w), &p); return pack(p.x, p.y);
  case Q_POSTED: return (LRESULT)posted_sum;
  case M_POSTED: posted_sum += (unsigned)w + (unsigned)l; return 0;
  case Q_ENABLED: return IsWindowEnabled(control(w));
  case Q_TAB: {
    HWND next = GetNextDlgTabItem(h, w ? control(w) : 0, l != 0);
    return next ? GetDlgCtrlID(next) : -1;
  }
  case Q_ATOM: return (LRESULT)GetClassLongA(h, -32);
  case Q_CHILD_AT: return (LRESULT)ChildWindowFromPointEx(h, (POINT){(int16_t)l, (int16_t)(l >> 16)}, (UINT)w);
  case Q_REAL_AT: return (LRESULT)RealChildWindowFromPoint(h, (POINT){(int16_t)l, (int16_t)(l >> 16)});
  case Q_GROUP: {
    HWND next = GetNextDlgGroupItem(h, w ? control(w) : 0, l != 0);
    return next ? GetDlgCtrlID(next) : -1;
  }
  case Q_USERDATA: return GetWindowLongA(h, GWL_USERDATA);
  case Q_POPUP: return (LRESULT)GetLastActivePopup(h);
  case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcA(h, m, w, l);
}
static int child_main(void) {
  WNDCLASSA c = {0};
  c.lpfnWndProc = target_proc;
  c.hInstance = GetModuleHandleA(0);
  c.lpszClassName = "XprocTarget";
  c.style = 8;        /* CS_DBLCLKS */
  c.cbClsExtra = 4;   /* round 2: class and window extra bytes */
  c.cbWndExtra = 8;
  if (!RegisterClassA(&c)) return 2;
  target = CreateWindowExA(0, "XprocTarget", "Xproc target", WS_POPUP | WS_CAPTION | WS_VISIBLE, 100, 80, 400, 300,
                           0, 0, c.hInstance, 0);
  if (!target) return 3;
  SetWindowLongA(target, GWL_USERDATA, 0x1234abcd);
  SetWindowLongA(target, 4, 0x55);
  SetClassLongA(target, 0, 0x77);
  HWND edit = CreateWindowExA(0, "EDIT", "Styled title", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE, 10, 10, 200,
                              60, target, (HANDLE)(uintptr_t)0x701, c.hInstance, 0);
  HWND accept = CreateWindowExA(0, "BUTTON", "Accept", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 220, 10, 90, 24, target,
                                (HANDLE)(uintptr_t)1, c.hInstance, 0);
  HWND secret = CreateWindowExA(0, "EDIT", "hunter2", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_PASSWORD, 10, 80, 120, 22,
                                target, (HANDLE)(uintptr_t)3, c.hInstance, 0);
  HWND panel = CreateWindowExA(WS_EX_CONTROLPARENT, "STATIC", "Panel", WS_CHILD | WS_VISIBLE, 10, 120, 300, 100, target,
                               (HANDLE)(uintptr_t)0x700, c.hInstance, 0);
  HWND inner = CreateWindowExA(0, "BUTTON", "Inner", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 20, 30, 80, 24, panel,
                               (HANDLE)(uintptr_t)5, c.hInstance, 0);
  if (!edit || !accept || !secret || !panel || !inner) return 4;
  /* An owned pop-up activated last: GetLastActivePopup of the target. */
  HWND popup = CreateWindowExA(0, "XprocTarget", "Xproc popup", WS_POPUP | WS_CAPTION | WS_VISIBLE, 150, 120, 200, 100,
                               target, 0, c.hInstance, 0);
  if (!popup) return 5;
  SetActiveWindow(popup);
  MSG m;
  while (GetMessageA(&m, 0, 0, 0) > 0) {
    TranslateMessage(&m);
    DispatchMessageA(&m);
  }
  return 0;
}

/* ---- the caller ----------------------------------------------------------- */
static LRESULT ask(HWND h, UINT m, WPARAM w) {
  uintptr_t r = 0;
  return SendMessageTimeoutA(h, m, w, 0, 2 /* SMTO_ABORTIFHUNG */, 5000, &r) ? (LRESULT)r : (LRESULT)0x7fff7fff;
}
static LRESULT ask_with(HWND h, UINT m, WPARAM w, LPARAM l) {
  uintptr_t r = 0;
  return SendMessageTimeoutA(h, m, w, l, 2 /* SMTO_ABORTIFHUNG */, 5000, &r) ? (LRESULT)r : (LRESULT)0x7fff7fff;
}
static int same_rect(HWND h, const RECT *got, UINT lt, UINT rb, WPARAM id) {
  return ask(h, lt, id) == pack(got->left, got->top) && ask(h, rb, id) == pack(got->right, got->bottom);
}
static HWND enum_seen[8];
static unsigned enum_count;
static BOOL W32API enum_child(HWND h, LPARAM l) {
  (void)l;
  if (enum_count < 8) enum_seen[enum_count] = h;
  enum_count++;
  return 1;
}
static void caller_main(void) {
  char line[] = "\"D:\\XPROCWIN.EXE\" child";
  struct shell_startup si = {0};
  struct shell_process pi = {0};
  si.size = sizeof(si);
  CHECK(CreateProcessA("D:\\XPROCWIN.EXE", line, 0, 0, 0, 0, 0, "D:\\", &si, &pi), "child started");
  HWND h = 0;
  for (unsigned i = 0; i < 3000 && !h; i++) {
    pump();
    h = FindWindowA("XprocTarget", "Xproc target");
    if (!h) Sleep(10);
  }
  CHECK(h, "FindWindow finds the other process's window");
  if (!h) return;
  /* Its control may still be in creation: wait for the last one. */
  HWND panel = 0, inner = 0;
  for (unsigned i = 0; i < 3000 && !inner; i++) {
    panel = GetDlgItem(h, 0x700);
    inner = panel ? GetDlgItem(panel, 5) : 0;
    if (!inner) Sleep(10);
  }
  DWORD pid = 0;
  CHECK(GetWindowThreadProcessId(h, &pid) && pid == pi.pid, "GetWindowThreadProcessId names the other process");
  HWND edit = GetDlgItem(h, 0x701), accept = GetDlgItem(h, 1), secret = GetDlgItem(h, 3);
  CHECK(edit && accept && secret && panel && inner, "GetDlgItem across processes");
  CHECK(GetDlgCtrlID(edit) == 0x701 && GetDlgCtrlID(inner) == 5, "GetDlgCtrlID");
  char text[128];
  CHECK(GetClassNameA(edit, text, sizeof(text)) && (equal(text, "Edit") || equal(text, "EDIT")), "GetClassName");
  CHECK(GetWindowTextA(accept, text, sizeof(text)) == 6 && equal(text, "Accept"), "GetWindowText of a button");
  CHECK(GetWindowTextA(h, text, sizeof(text)) && equal(text, "Xproc target"), "GetWindowText of the window");
  text[0] = 'x';
  CHECK(GetWindowTextA(secret, text, sizeof(text)) == 0 && !text[0], "a password edit's text is not published");
  uintptr_t copied = 0;
  CHECK(SendMessageTimeoutA(edit, WM_GETTEXT, sizeof(text), (LPARAM)text, 2, 5000, &copied) && copied &&
        has(text, "Styled title"), "WM_GETTEXT across processes");
  DWORD style = (DWORD)GetWindowLongA(edit, GWL_STYLE);
  CHECK((style & WS_CHILD) && (style & ES_MULTILINE) && GetWindowLongA(edit, GWL_ID) == 0x701, "GetWindowLong");
  SetLastError(0);
  CHECK(!GetWindowLongA(edit, GWL_WNDPROC) && GetLastError() == 5, "GetWindowLong(GWL_WNDPROC) refused");
  /* Geometry: the window server's answer is the target's own. */
  RECT r;
  CHECK(GetWindowRect(h, &r) && same_rect(h, &r, Q_WINDOW_LT, Q_WINDOW_RB, 0), "GetWindowRect of the window");
  CHECK(GetWindowRect(edit, &r) && same_rect(h, &r, Q_CONTROL_LT, Q_CONTROL_RB, 0x701), "GetWindowRect of a control");
  CHECK(GetWindowRect(inner, &r) && same_rect(h, &r, Q_CONTROL_LT, Q_CONTROL_RB, 5), "GetWindowRect of a grandchild");
  CHECK(GetClientRect(edit, &r) && !r.left && !r.top && ask(h, Q_CLIENT, 0x701) == pack(r.right, r.bottom),
        "GetClientRect");
  POINT p = {0, 0};
  CHECK(ClientToScreen(inner, &p) && ask(h, Q_ORIGIN, 5) == pack(p.x, p.y), "ClientToScreen");
  POINT q = p;
  CHECK(ScreenToClient(inner, &q) && !q.x && !q.y, "ScreenToClient");
  /* The tree. */
  enum_count = 0;
  EnumChildWindows(h, enum_child, 0);
  CHECK(enum_count == 5 && enum_seen[0] == edit && enum_seen[1] == accept && enum_seen[2] == secret &&
        enum_seen[3] == panel && enum_seen[4] == inner, "EnumChildWindows depth first in stacking order");
  CHECK(FindWindowExA(h, 0, "Button", "Accept") == accept && FindWindowExA(panel, 0, 0, "Inner") == inner,
        "FindWindowEx in another process's window");
  CHECK(GetWindow(h, 5 /* GW_CHILD */) == edit && GetWindow(edit, 2 /* GW_HWNDNEXT */) == accept,
        "GetWindow over another process's children");
  CHECK(GetParent(inner) == panel && GetAncestor(inner, 2 /* GA_ROOT */) == h && IsChild(h, inner), "parents");
  CHECK(IsWindowVisible(inner) && IsWindowEnabled(accept), "visible and enabled");
  /* Operations run by the target's thread. */
  CHECK(SetWindowPos(h, 0, 130, 95, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) && GetWindowRect(h, &r) &&
        r.left == 130 && r.top == 95 && same_rect(h, &r, Q_WINDOW_LT, Q_WINDOW_RB, 0),
        "SetWindowPos of another process's window, seen at once");
  CHECK(MoveWindow(accept, 230, 40, 100, 30, 1) && GetWindowRect(accept, &r) &&
        same_rect(h, &r, Q_CONTROL_LT, Q_CONTROL_RB, 1) && r.right - r.left == 100, "MoveWindow of a control");
  EnableWindow(accept, 0);
  CHECK(!IsWindowEnabled(accept) && !ask(h, Q_ENABLED, 1), "EnableWindow(FALSE)");
  EnableWindow(accept, 1);
  CHECK(IsWindowEnabled(accept) && ask(h, Q_ENABLED, 1), "EnableWindow(TRUE)");
  CHECK(ShowWindow(inner, 0 /* SW_HIDE */) && !IsWindowVisible(inner), "ShowWindow(SW_HIDE)");
  CHECK(!ShowWindow(inner, 5 /* SW_SHOW */) && IsWindowVisible(inner), "ShowWindow(SW_SHOW)");
  CHECK(SetWindowLongA(inner, GWL_ID, 9) == 5 && GetDlgCtrlID(inner) == 9 && SetWindowLongA(inner, GWL_ID, 5) == 9,
        "SetWindowLong(GWL_ID)");
  SetLastError(0);
  CHECK(!SetWindowLongA(edit, GWL_WNDPROC, 0x401000) && GetLastError() == 5, "SetWindowLong(GWL_WNDPROC) refused");
  SetLastError(0);
  CHECK(!DestroyWindow(edit) && GetLastError() == 5 && IsWindow(edit), "DestroyWindow refused");
  /* Round 2 (lead decision 2): instance data and extra bytes, as Windows 98 and Wine answer them. */
  CHECK(GetWindowLongA(h, GWL_USERDATA) == 0x1234abcd && ask(h, Q_USERDATA, 0) == 0x1234abcd, "GetWindowLong(GWL_USERDATA)");
  CHECK(GetWindowLongA(h, 4) == 0x55, "GetWindowLong of an extra-byte offset");
  SetLastError(0);
  CHECK(!GetWindowLongA(h, 8) && GetLastError() == 1413, "an offset past the extra bytes: ERROR_INVALID_INDEX");
  CHECK(SetWindowLongA(h, GWL_USERDATA, 0x600d) == 0x1234abcd && ask(h, Q_USERDATA, 0) == 0x600d,
        "SetWindowLong(GWL_USERDATA) by the window's thread");
  /* Round 2 (lead decision 5): GetClassLong, GetNextDlgTabItem, GetLastActivePopup. */
  CHECK(GetClassLongA(h, -32) == (uintptr_t)ask(h, Q_ATOM, 0) && GetClassLongA(h, -26) == 8 &&
        GetClassLongA(h, -18) == 8 && GetClassLongA(h, -20) == 4 && GetClassLongA(h, 0) == 0x77, "GetClassLong");
  SetLastError(0);
  CHECK(!GetClassLongA(h, -14) && GetLastError() == 6, "GetClassLong(GCL_HICON) of another process: invalid handle");
  {
    static const int ids[] = {0, 0x701, 1, 3, 5};
    int same = 1;
    for (unsigned k = 0; k < sizeof(ids) / sizeof(ids[0]); k++)
      for (int back = 0; back < 2; back++) {
        HWND from = !ids[k] ? 0 : ids[k] == 5 ? inner : GetDlgItem(h, ids[k]);
        HWND next = GetNextDlgTabItem(h, from, back);
        uintptr_t own = 0;
        SendMessageTimeoutA(h, Q_TAB, (WPARAM)ids[k], back, 2, 5000, &own);
        if (!next || GetDlgCtrlID(next) != (int)(intptr_t)own) same = 0;
      }
    CHECK(same && GetNextDlgTabItem(h, edit, 0) == accept && GetNextDlgTabItem(h, secret, 0) == inner &&
          GetNextDlgTabItem(h, edit, 1) == inner, "GetNextDlgTabItem equals the target's own");
  }
  HWND popup = 0;
  for (unsigned i = 0; i < 300 && !(popup && GetLastActivePopup(h) == popup); i++) {
    popup = FindWindowA("XprocTarget", "Xproc popup");
    if (!popup || GetLastActivePopup(h) != popup) Sleep(10);
  }
  CHECK(popup && GetLastActivePopup(h) == popup && (HWND)ask(h, Q_POPUP, 0) == popup, "GetLastActivePopup");
  /* Round 3 (lead decision 6): ChildWindowFromPoint(Ex), RealChildWindowFromPoint and GetNextDlgGroupItem of
   * another process's window equal the target's own answers. */
  {
    static const POINT points[] = {{20, 20}, {240, 50} /* accept, moved above */, {50, 150}, {35, 155}, {5, 5}, {390, 5}, {-1, 5}, {900, 900}};
    int same = 1;
    for (unsigned k = 0; k < sizeof(points) / sizeof(points[0]); k++) {
      LPARAM at = pack(points[k].x, points[k].y);
      for (UINT flags = 0; flags < 8; flags++)
        if ((LRESULT)ChildWindowFromPointEx(h, points[k], flags) != ask_with(h, Q_CHILD_AT, flags, at)) same = 0;
      if ((LRESULT)RealChildWindowFromPoint(h, points[k]) != ask_with(h, Q_REAL_AT, 0, at)) same = 0;
    }
    CHECK(same && ChildWindowFromPoint(h, points[0]) == edit && ChildWindowFromPoint(h, points[1]) == accept &&
          ChildWindowFromPoint(h, points[2]) == panel && ChildWindowFromPoint(h, points[4]) == h &&
          !ChildWindowFromPoint(h, points[6]), "ChildWindowFromPoint(Ex) and RealChildWindowFromPoint equal the target's own");
    EnableWindow(accept, 0);
    CHECK(ChildWindowFromPoint(h, points[1]) == accept && ChildWindowFromPointEx(h, points[1], 2 /* CWP_SKIPDISABLED */) == h &&
          ask_with(h, Q_CHILD_AT, 2, pack(points[1].x, points[1].y)) == (LRESULT)h, "CWP_SKIPDISABLED");
    EnableWindow(accept, 1);
    static const int ids[] = {0, 0x701, 1, 3, 5};
    same = 1;
    for (unsigned k = 0; k < sizeof(ids) / sizeof(ids[0]); k++)
      for (int back = 0; back < 2; back++) {
        HWND from = !ids[k] ? 0 : ids[k] == 5 ? inner : GetDlgItem(h, ids[k]);
        HWND next = GetNextDlgGroupItem(h, from, back);
        if (!next || GetDlgCtrlID(next) != (int)ask_with(h, Q_GROUP, (WPARAM)ids[k], back)) same = 0;
      }
    CHECK(same && GetNextDlgGroupItem(h, edit, 0) == accept && GetNextDlgGroupItem(h, edit, 1) == inner,
          "GetNextDlgGroupItem equals the target's own");
  }
  /* Round 2 (lead decision 1): SetForegroundWindow of another process's window; H1 gives each process its own
   * desktop, so there is no lock to refuse it (apps/desktop's lock: tests/host/desktop/v3_test.c). */
  CHECK(SetForegroundWindow(h), "SetForegroundWindow of another process's window");
  /* Posted messages reach the target's queue. */
  CHECK(PostMessageA(h, M_POSTED, 3, 4) && PostMessageA(h, M_POSTED, 5, 0), "PostMessage across processes");
  LRESULT sum = 0;
  for (unsigned i = 0; i < 500 && sum != 12; i++) {
    sum = ask(h, Q_POSTED, 0);
    if (sum != 12) Sleep(10);
  }
  CHECK(sum == 12, "posted messages dispatched by the target");
  /* WM_CLOSE posted: the target destroys its window and ends. */
  CHECK(PostMessageA(h, WM_CLOSE, 0, 0), "PostMessage(WM_CLOSE)");
  DWORD waited = 1, code = 99;
  for (unsigned i = 0; i < 1000 && waited; i++) {
    pump();
    waited = WaitForSingleObject(pi.process, 10);
  }
  CHECK(!waited && GetExitCodeProcess(pi.process, &code) && code == 0, "the target ended after WM_CLOSE");
  CHECK(!IsWindow(h) && !IsWindow(edit), "its windows are gone");
}
int W32API entry(void) {
  const char *command = GetCommandLineA();
  if (has(command, " child")) ExitProcess((DWORD)child_main());
  caller_main();
  if (!errors) {
    say("PASS xprocwin ");
    say_number(step);
    say(" checks\r\n");
  }
  HANDLE f = CreateFileA("C:\\WINDOWS\\TEMP\\XPROCWIN.TXT", 0x40000000u, 0, 0, 2, 128, 0);
  DWORD done;
  if (f != K32_INVALID) {
    WriteFile(f, report, report_n, &done, 0);
    CloseHandle(f);
  }
  ExitProcess(errors ? 1 : 0);
  return 0;
}
