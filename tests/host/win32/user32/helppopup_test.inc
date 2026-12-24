/* fx-hostred2c (release gate host-sweep, 2026-12-24): win32.wine.test_help_deployment
 * test_whole_viewers_on_confined_runtime found no HELP_CONTEXTPOPUP window after WinHelpA returned TRUE. Wine's
 * WINHLP32 creates the popup owned by its main window (programs/winhlp32/winhelp.c WINHELP_CreateHelpWindow:
 * CreateWindowExA(WS_EX_TOOLWINDOW, "MS_WINHELP", ..., owner = the active window)) and shows it; every MS_WINHELP
 * window runs WINHELP_CheckPopup, which destroys the popup on WM_ACTIVATE(WA_INACTIVE) unless lParam is the main
 * window, the popup or a window the main window owns. The window manager answers the popup's activation request
 * with DESK_V3_ACTIVATE focused 0 for the main window (same application thread) and then focused 1 for the popup,
 * before the RESULT (apps/desktop input.c desk_focus, modelled by hlfinish_test.inc hlf_focus_to). USER took them
 * one at a time and the main window's WM_ACTIVATE(WA_INACTIVE) carried lParam 0, which WINHLP32 reads as another
 * application taking the activation. On Windows the request is one activation: "If the low-order word of wParam
 * is WA_INACTIVE, lParam is the handle to the window being activated" (Microsoft Learn, WM_ACTIVATE), and Wine 10.0
 * dlls/win32u/input.c set_active_window sends WM_NCACTIVATE/WM_ACTIVATE to the previous window with the new one,
 * then to the new window with the previous one, then moves the focus. */
static HWND hp_main, hp_popup;   /* hp_popup: the popup WINHELP_CheckPopup guards (0: no check) */
static UINT hp_released;          /* popups that check destroyed */
static HWND hp_shown;             /* the last popup created, for the traces */
static struct { HWND h; UINT m; WPARAM wp; LPARAM lp; } hp_log[48];
static UINT hp_n;
static LRESULT W32API hp_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if ((m == WM_NCACTIVATE || m == WM_ACTIVATE || m == WM_SETFOCUS || m == WM_KILLFOCUS) && hp_n < 48) {
    hp_log[hp_n].h = h;
    hp_log[hp_n].m = m;
    hp_log[hp_n].wp = wp;
    hp_log[hp_n++].lp = lp;
  }
  /* winhelp.c WINHELP_CheckPopup, case WM_ACTIVATE (run by WINHELP_MainWndProc for the main window and the popup). */
  if (m == WM_ACTIVATE && hp_popup && (wp & 0xffff) == 0 /* WA_INACTIVE */ && (HWND)lp != hp_main &&
      (HWND)lp != hp_popup && GetWindow((HWND)lp, 4 /* GW_OWNER */) != hp_main) {
    HWND popup = hp_popup;
    hp_popup = 0;
    hp_released++;
    DestroyWindow(popup);
    return 1;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static const char *hp_name(HWND h) {
  return !h ? "0" : h == hp_main ? "main" : h == hp_shown ? "popup" : "other";
}
static void hp_trace(const char *what) {
  char text[900] = "";
  for (UINT i = 0, at = 0; i < hp_n && at < 860; i++) {
    UINT m = hp_log[i].m;
    BOOL focus = m == WM_SETFOCUS || m == WM_KILLFOCUS;
    HWND other = focus ? (HWND)hp_log[i].wp : (HWND)hp_log[i].lp;
    at += (UINT)snprintf(text + at, sizeof(text) - at, "%s%s:%s(%u,%s)", i ? " " : "", hp_name(hp_log[i].h),
                         m == WM_NCACTIVATE ? "NCACT" : m == WM_ACTIVATE ? "ACT"
                         : m == WM_SETFOCUS ? "SETFOCUS" : "KILLFOCUS",
                         focus ? 0u : (UINT)(hp_log[i].wp & 0xffff), hp_name(other));
  }
  printf("TRACE fx-hostred2c %s: %s released=%u\n", what, text, hp_released);
}
/* The index of the first logged M to H with that low word of wParam and lParam, at or after FROM (hp_n: none). */
static UINT hp_find(UINT from, HWND h, UINT m, UINT state, HWND other) {
  for (UINT i = from; i < hp_n; i++)
    if (hp_log[i].h == h && hp_log[i].m == m && (hp_log[i].wp & 0xffff) == state && (HWND)hp_log[i].lp == other)
      return i;
  return hp_n;
}
/* One activation from OLD to NEW in the order of set_active_window: OLD's pair names NEW, NEW's pair names OLD,
 * no pair names 0, and the focus moves last. */
static BOOL hp_transfer(HWND old, HWND next) {
  UINT a = hp_find(0, old, WM_NCACTIVATE, 0, next), b = a < hp_n ? hp_find(a, old, WM_ACTIVATE, 0, next) : hp_n;
  UINT c = b < hp_n ? hp_find(b, next, WM_NCACTIVATE, 1, old) : hp_n;
  UINT d = c < hp_n ? hp_find(c, next, WM_ACTIVATE, 1, old) : hp_n;
  BOOL focus_last = 1;
  for (UINT i = 0; i < hp_n; i++)
    if (hp_log[i].m == WM_SETFOCUS && i < d)
      focus_last = 0;
  return d < hp_n && focus_last && hp_find(0, old, WM_ACTIVATE, 0, 0) == hp_n &&
         hp_find(0, old, WM_NCACTIVATE, 0, 0) == hp_n;
}
static BOOL hp_off_only;   /* the window manager deactivates the active window and activates nothing */
static void hp_desktop(const struct ciuki_message *sent, BOOL after_result) {
  if (hp_off_only && !after_result && sent->data[0] == 3 && sent->data[1] == DESK_V3_ACTIVATE &&
      desk_get32(sent->data + 16) && hlf_focus) {
    UINT lose[2] = {0, 1};
    event(u32_window(hlf_focus), DESK_V3_ACTIVATE, lose, 2);
    hlf_focus = 0;
    return;
  }
  hlf_desktop(sent, after_result);
}
static HWND hp_create_popup(void) {
  HWND popup = CreateWindowExA(WS_EX_TOOLWINDOW, "HP MS_WINHELP", "", WS_POPUP | WS_BORDER, 20, 20, 200, 100, hp_main,
                               0, 0, 0);
  CHECK(popup && !IsWindowVisible(popup));
  hp_shown = popup;
  return popup;
}
static void test_helppopup(void) {
  WNDCLASSA cls = {.lpfnWndProc = hp_proc, .lpszClassName = "HP MS_WINHELP"};
  CHECK(RegisterClassA(&cls));
  discard();
  void (*saved)(const struct ciuki_message *, BOOL) = desk_reply_hook;
  desk_reply_hook = hp_desktop;
  hp_main = CreateWindowExA(0, "HP MS_WINHELP", "Help", WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 0, 400, 300, 0, 0,
                            0, 0);
  CHECK(hp_main && IsWindowVisible(hp_main));
  struct u32_window *mw = u32_window(hp_main);
  *hlf_desk_shown(mw->wire, mw->generation) = 1;
  hlf_focus_to(hp_main);
  hlf_loop();
  CHECK(GetActiveWindow() == hp_main && GetFocus() == hp_main);
  /* 1. HELP_CONTEXTPOPUP: the popup is shown (ShowWindow -> the activation request) and stays. */
  HWND popup = hp_create_popup();
  hp_popup = popup;
  hp_n = hp_released = 0;
  ShowWindow(popup, 1 /* SW_SHOWNORMAL */);
  hp_trace("ShowWindow(popup)");
  CHECK(!hp_released && hp_popup == popup && IsWindow(popup) && IsWindowVisible(popup));
  CHECK(GetActiveWindow() == popup && GetFocus() == popup && hlf_focus == popup);
  CHECK(hp_transfer(hp_main, popup));
  hlf_loop();
  CHECK(IsWindow(popup) && !hp_released);
  /* 2. SetActiveWindow back to the main window: the popup's pair names it, so the check keeps the popup. */
  hp_n = 0;
  CHECK(SetActiveWindow(hp_main) == popup);
  hp_trace("SetActiveWindow(main)");
  CHECK(GetActiveWindow() == hp_main && IsWindow(popup) && !hp_released);
  CHECK(hp_transfer(popup, hp_main));
  /* 3. SetForegroundWindow of the popup: the same single activation. */
  hp_n = 0;
  CHECK(SetForegroundWindow(popup));
  hp_trace("SetForegroundWindow(popup)");
  CHECK(GetActiveWindow() == popup && IsWindow(popup) && !hp_released);
  CHECK(hp_transfer(hp_main, popup));
  /* 4. Another application takes the activation (second word 0), outside any request of this thread: lParam 0,
   * and WINHLP32 releases the popup, as on Windows. */
  hp_n = 0;
  UINT away[2] = {0, 0};
  event(u32_window(popup), DESK_V3_ACTIVATE, away, 2);
  hlf_focus = 0;
  hlf_loop();
  hp_trace("another application");
  CHECK(hp_released == 1 && !IsWindow(popup) && hp_find(0, popup, WM_ACTIVATE, 0, 0) < hp_n);
  hlf_loop();
  /* 5. A request answered with the deactivation alone: it is delivered as it came when the request ends. */
  hlf_focus_to(hp_main);
  hlf_loop();
  CHECK(GetActiveWindow() == hp_main);
  popup = hp_create_popup();
  hp_popup = 0;
  hp_off_only = 1;
  hp_n = 0;
  ShowWindow(popup, 1 /* SW_SHOWNORMAL */);
  hp_off_only = 0;
  hp_trace("deactivation alone");
  CHECK(hp_find(0, hp_main, WM_ACTIVATE, 0, 0) < hp_n && hp_find(0, popup, WM_ACTIVATE, 1, hp_main) == hp_n);
  CHECK(GetActiveWindow() != hp_main);
  CHECK(DestroyWindow(popup));
  hlf_loop();
  CHECK(DestroyWindow(hp_main));
  hlf_loop();
  hp_main = hp_shown = 0;
  hlf_focus = 0;
  hlf_recent_n = 0;
  hlf_desk_n = 0;
  hlf_refused = 0;
  desk_reply_hook = saved;
  activate_fixture_error = 0;
  CHECK(UnregisterClassA("HP MS_WINHELP", 0));
  discard();
  puts("PASS fx-hostred2c an activation the thread requests while another of its windows is active is one transfer "
       "(WM_ACTIVATE WA_INACTIVE names the new window): a WinHelp context popup survives ShowWindow, "
       "SetActiveWindow and SetForegroundWindow; another application's activation still names none");
}
