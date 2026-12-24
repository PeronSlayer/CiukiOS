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
 * then to the new window with the previous one, then moves the focus.
 *
 * Round 2 (review rv-hostred2c): every file-scope name here starts with hpop_ (hlpaint3_test.inc has its own hp_
 * names in the same translation unit). A change the window manager starts itself between two top-level windows of
 * the thread (a click, Alt+Tab: the 12-byte events {focused, active, thread}, the deactivation naming this thread)
 * is one activation too: Wine 10.0 set_foreground_window calls set_active_window(hwnd) when the new window belongs to
 * the calling thread (dlls/win32u/input.c lines 2145-2146), and only a change to another thread passes 0 (lines
 * 2136-2140). The cases a-j below cover that hold, its bound (the end of the read that brought it) and every way it
 * ends. */
static HWND hpop_main, hpop_popup;   /* hpop_popup: the popup WINHELP_CheckPopup guards (0: no check) */
static UINT hpop_released;           /* popups that check destroyed */
static HWND hpop_shown;              /* the last popup created, for the traces */
static HWND hpop_side, hpop_hidden;  /* round 2: another top-level window of the thread, and a hidden one */
static struct { HWND h; UINT m; WPARAM wp; LPARAM lp; } hpop_log[96];
static UINT hpop_n;
static UINT hpop_sent_at;            /* hpop_n when the window manager received the last activation request */
static HWND hpop_nest_from, hpop_nest_to; /* g: HPOP_NEST_FROM's WM_ACTIVATE(WA_ACTIVE) calls SetActiveWindow(TO) */
static HWND hpop_nest_target;        /* the thread's request target right after that nested call returned */
static HWND hpop_clobber;            /* j: this window's WM_ACTIVATE(WA_INACTIVE) sets another last error */
static LRESULT W32API hpop_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if ((m == WM_NCACTIVATE || m == WM_ACTIVATE || m == WM_SETFOCUS || m == WM_KILLFOCUS || m == WM_ACTIVATEAPP) &&
      hpop_n < 96) {
    hpop_log[hpop_n].h = h;
    hpop_log[hpop_n].m = m;
    hpop_log[hpop_n].wp = wp;
    hpop_log[hpop_n++].lp = lp;
  }
  if (m == WM_ACTIVATE && h == hpop_clobber && (wp & 0xffff) == 0)
    SetLastError(1234);   /* a window procedure's own failed call */
  if (m == WM_ACTIVATE && h == hpop_nest_from && (wp & 0xffff) != 0 && hpop_nest_to) {
    HWND to = hpop_nest_to;
    hpop_nest_to = 0;
    SetActiveWindow(to);
    struct u32_thread *t = u32_existing_thread(u32_tid());
    hpop_nest_target = t ? t->transfer_target : (HWND)(uintptr_t)1;
    return 0;   /* not DefWindowProc: its SetFocus would activate this window again */
  }
  /* winhelp.c WINHELP_CheckPopup, case WM_ACTIVATE (run by WINHELP_MainWndProc for the main window and the popup). */
  if (m == WM_ACTIVATE && hpop_popup && (wp & 0xffff) == 0 /* WA_INACTIVE */ && (HWND)lp != hpop_main &&
      (HWND)lp != hpop_popup && GetWindow((HWND)lp, 4 /* GW_OWNER */) != hpop_main) {
    HWND popup = hpop_popup;
    hpop_popup = 0;
    hpop_released++;
    DestroyWindow(popup);
    return 1;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static const char *hpop_name(HWND h) {
  return !h ? "0" : h == hpop_main ? "main" : h == hpop_shown ? "popup" : h == hpop_side ? "side"
                  : h == hpop_hidden ? "hidden" : "other";
}
static void hpop_trace(const char *what) {
  char text[1800] = "";
  for (UINT i = 0, at = 0; i < hpop_n && at < 1740; i++) {
    UINT m = hpop_log[i].m;
    BOOL focus = m == WM_SETFOCUS || m == WM_KILLFOCUS;
    HWND other = focus ? (HWND)hpop_log[i].wp : (HWND)hpop_log[i].lp;
    if (m == WM_ACTIVATEAPP) {
      at += (UINT)snprintf(text + at, sizeof(text) - at, "%s%s:APP(%u)", i ? " " : "", hpop_name(hpop_log[i].h),
                           (UINT)hpop_log[i].wp);
      continue;
    }
    at += (UINT)snprintf(text + at, sizeof(text) - at, "%s%s:%s(%u,%s)", i ? " " : "", hpop_name(hpop_log[i].h),
                         m == WM_NCACTIVATE ? "NCACT" : m == WM_ACTIVATE ? "ACT"
                         : m == WM_SETFOCUS ? "SETFOCUS" : "KILLFOCUS",
                         focus ? 0u : (UINT)(hpop_log[i].wp & 0xffff), hpop_name(other));
  }
  printf("TRACE fx-hostred2c %s: %s released=%u\n", what, text, hpop_released);
}
/* The index of the first logged M to H with that low word of wParam and lParam, at or after FROM (hpop_n: none). */
static UINT hpop_find(UINT from, HWND h, UINT m, UINT state, HWND other) {
  for (UINT i = from; i < hpop_n; i++)
    if (hpop_log[i].h == h && hpop_log[i].m == m && (hpop_log[i].wp & 0xffff) == state &&
        (HWND)hpop_log[i].lp == other)
      return i;
  return hpop_n;
}
/* The index of the first logged M to H (0: any window) with that low word of wParam, whatever lParam. */
static UINT hpop_first(HWND h, UINT m, UINT state) {
  for (UINT i = 0; i < hpop_n; i++)
    if ((!h || hpop_log[i].h == h) && hpop_log[i].m == m && (hpop_log[i].wp & 0xffff) == state)
      return i;
  return hpop_n;
}
static UINT hpop_count(HWND h, UINT m, UINT state) {
  UINT n = 0;
  for (UINT i = 0; i < hpop_n; i++)
    n += hpop_log[i].h == h && hpop_log[i].m == m && (hpop_log[i].wp & 0xffff) == state;
  return n;
}
/* One activation from OLD to NEW in the order of set_active_window: OLD's pair names NEW, NEW's pair names OLD,
 * no pair names 0, and the focus moves last. */
static BOOL hpop_transfer(HWND old, HWND next) {
  UINT a = hpop_find(0, old, WM_NCACTIVATE, 0, next), b = a < hpop_n ? hpop_find(a, old, WM_ACTIVATE, 0, next) : hpop_n;
  UINT c = b < hpop_n ? hpop_find(b, next, WM_NCACTIVATE, 1, old) : hpop_n;
  UINT d = c < hpop_n ? hpop_find(c, next, WM_ACTIVATE, 1, old) : hpop_n;
  BOOL focus_last = 1;
  for (UINT i = 0; i < hpop_n; i++)
    if (hpop_log[i].m == WM_SETFOCUS && i < d)
      focus_last = 0;
  return d < hpop_n && focus_last && hpop_find(0, old, WM_ACTIVATE, 0, 0) == hpop_n &&
         hpop_find(0, old, WM_NCACTIVATE, 0, 0) == hpop_n;
}
/* The deactivation of H as it came: its pair names no window (another thread, or nothing activated). */
static BOOL hpop_alone(HWND h) {
  UINT a = hpop_find(0, h, WM_NCACTIVATE, 0, 0);
  return a < hpop_n && hpop_find(a, h, WM_ACTIVATE, 0, 0) < hpop_n && hpop_count(h, WM_ACTIVATE, 0) == 1;
}
static struct u32_thread *hpop_thread(void) { return u32_existing_thread(u32_tid()); }
/* Nothing is held and no request of the thread waits. */
static BOOL hpop_settled(void) {
  struct u32_thread *t = hpop_thread();
  return t && !t->transfer_leaving && !t->transfer_target;
}
static DWORD hpop_me, hpop_other;    /* this thread's id; a thread of another application */
/* How the fake window manager answers the thread's activation request of a shown window while another one has its
 * focus (hlf_desktop otherwise: focused 0, focused 1, the 8-byte form). */
enum { HPOP_DEFAULT, HPOP_OFF_ONLY, HPOP_WIDE, HPOP_AWAY, HPOP_AWAY8, HPOP_LATE, HPOP_REFUSE };
static UINT hpop_mode;
/* The window manager moves its focus to NEXT inside this thread, as desk_focus does for two Win32 windows: focused 0
 * for its focused window naming NEXT's thread, focused 1 for NEXT naming the old window's thread (the 12-byte form);
 * KEYS: a held Shift routed to NEXT between the two (desk_focus's held modifiers). */
static void hpop_focus_wide(HWND next, BOOL keys) {
  struct u32_window *old = hlf_focus ? u32_window(hlf_focus) : 0;
  if (old && old->wire) {
    UINT lose[3] = {0, 1, hpop_me};
    event(old, DESK_V3_ACTIVATE, lose, 3);
  }
  if (keys)
    input_event(u32_window(next), CIUKI_INPUT_KEY, 0x2a, 2);
  hlf_focus = next;
  UINT k = 0;
  for (UINT i = 0; i < hlf_recent_n; i++)
    if (hlf_recent[i] != next)
      hlf_recent[k++] = hlf_recent[i];
  hlf_recent_n = k < 15 ? k : 15;
  hlf_recent[hlf_recent_n++] = next;
  UINT gain[3] = {1, 1, hpop_me};
  event(u32_window(next), DESK_V3_ACTIVATE, gain, 3);
}
static void hpop_desktop(const struct ciuki_message *sent, BOOL after_result) {
  BOOL request = !after_result && sent->data[0] == 3 && sent->data[1] == DESK_V3_ACTIVATE &&
                 desk_get32(sent->data + 16);
  struct u32_window *target = request ? hlf_window(desk_get32(sent->data + 8), desk_get32(sent->data + 12)) : 0;
  if (request)
    hpop_sent_at = hpop_n;
  struct u32_window *old = hlf_focus ? u32_window(hlf_focus) : 0;
  if (target && hpop_mode != HPOP_DEFAULT && old && old != target && *hlf_desk_shown(target->wire, target->generation)) {
    if (hpop_mode == HPOP_OFF_ONLY) {   /* the deactivation alone, 8-byte form */
      UINT lose[2] = {0, 1};
      event(old, DESK_V3_ACTIVATE, lose, 2);
      hlf_focus = 0;
    } else if (hpop_mode == HPOP_WIDE) {
      hpop_focus_wide(target->handle, 0);
    } else if (hpop_mode == HPOP_AWAY || hpop_mode == HPOP_AWAY8) {
      /* another application's deactivation, then this thread's activation (HPOP_AWAY8: the 8-byte form) */
      UINT away[3] = {0, 0, hpop_other}, gain[3] = {1, 1, hpop_other}, words = hpop_mode == HPOP_AWAY ? 3 : 2;
      event(old, DESK_V3_ACTIVATE, away, words);
      event(target, DESK_V3_ACTIVATE, gain, words);
      hlf_focus = target->handle;
    } else if (hpop_mode == HPOP_LATE) {   /* focused 1 comes only after the RESULT, in a later read */
      UINT lose[3] = {0, 1, hpop_me};
      event(old, DESK_V3_ACTIVATE, lose, 3);
      hlf_focus = target->handle;
    } else {   /* HPOP_REFUSE: a deactivation naming this thread read before the refusal (-EACCES) */
      UINT lose[3] = {0, 1, hpop_me};
      event(old, DESK_V3_ACTIVATE, lose, 3);
      activate_fixture_error = -13;
      hlf_focus = 0;
    }
    return;
  }
  hlf_desktop(sent, after_result);
}
/* One DESK_V3_ACTIVATE for H read now, through the production decoder and USER's event path, outside any pump:
 * WIDE the 12-byte form naming thread TID, else the 8-byte form. */
static void hpop_dispatch(HWND h, UINT focused, UINT active, DWORD tid, BOOL wide) {
  struct u32_window *w = u32_window(h);
  CHECK(w && w->wire);
  struct ciuki_message m;
  struct desk_packet p;
  desk_v3_message(&m, DESK_V3_ACTIVATE, wide ? 12 : 8, 0, w->wire, w->generation);
  desk_put32(m.data + 16, focused);
  desk_put32(m.data + 20, active);
  if (wide)
    desk_put32(m.data + 24, tid);
  CHECK(desk_parse(&m, 0, 0, &p) && p.focused == focused && p.index == (wide ? tid : 0));
  U32_GUARD;
  u32_event(&p);
}
/* The window manager activates H (the 8-byte form) and the thread's state follows. */
static void hpop_activate(HWND h) {
  hlf_focus_to(h);
  hlf_loop();
  if (GetActiveWindow() != h) {   /* the window manager's focus was already H (a background activation since) */
    UINT gain[2] = {1, 1};
    event(u32_window(h), DESK_V3_ACTIVATE, gain, 2);
    hlf_loop();
  }
  CHECK(GetActiveWindow() == h && GetFocus() == h && hpop_settled());
  hpop_n = 0;
}
static HWND hpop_cbt_refuse, hpop_cbt_seen, hpop_cbt_active;
static LRESULT W32API hpop_cbt(int code, WPARAM wp, LPARAM lp) {
  if (code == 5 /* HCBT_ACTIVATE */ && (HWND)wp == hpop_cbt_refuse) {
    const struct { BOOL mouse; HWND active; } *cbt = (const void *)lp;
    hpop_cbt_seen = (HWND)wp;
    hpop_cbt_active = cbt->active;
    return 1;
  }
  return CallNextHookEx(0, code, wp, lp);
}
static HWND hpop_create_popup(void) {
  HWND popup = CreateWindowExA(WS_EX_TOOLWINDOW, "HP MS_WINHELP", "", WS_POPUP | WS_BORDER, 20, 20, 200, 100,
                               hpop_main, 0, 0, 0);
  CHECK(popup && !IsWindowVisible(popup));
  hpop_shown = popup;
  return popup;
}
static HWND hpop_create_shown(const char *title, int x) {
  HWND h = CreateWindowExA(0, "HP MS_WINHELP", title, WS_CAPTION | WS_SYSMENU | WS_VISIBLE, x, 40, 160, 120, 0, 0,
                           0, 0);
  CHECK(h && IsWindowVisible(h));
  struct u32_window *w = u32_window(h);
  *hlf_desk_shown(w->wire, w->generation) = 1;
  return h;
}
/* CIUKI_HELPPOPUP_CASES (the negative controls run one case at a time): a comma-separated list of the cases to run;
 * a letter alone selects every case with it (d: d1 and d2), r1 the round-1 cases. Every case when unset. Each case
 * sets up the state it needs. */
static BOOL hpop_case(const char *id) {
  const char *only = getenv("CIUKI_HELPPOPUP_CASES");
  if (!only)
    return 1;
  for (const char *at = only; *at;) {
    size_t n = strcspn(at, ",");
    if ((n == strlen(id) && !strncmp(at, id, n)) || (n == 1 && *at == *id))
      return 1;
    at += n + (at[n] == ',');
  }
  return 0;
}
/* Round 2 (review rv-hostred2c findings 2-4): activations the window manager starts inside the thread, the bound
 * of their hold, every way a hold ends, and the last error of a refused request. MAIN is shown (round 1 leaves it
 * inactive; CIUKI_HELPPOPUP_CASES without r1 leaves it active). */
static void hpop_round2(void) {
  struct u32_thread *t = hpop_thread();
  CHECK(t && hpop_settled());
  hpop_me = u32_tid();
  hpop_other = hpop_me + 4093;
  CHECK(hpop_me == t->id && !u32_existing_thread(hpop_other));
  hpop_released = 0;
  UINT lose_me[3] = {0, 1, hpop_me}, gain_me[3] = {1, 1, hpop_me};
  HWND main = hpop_main, popup = hpop_create_popup();
  hpop_side = hpop_create_shown("side", 240);
  hpop_hidden = CreateWindowExA(0, "HP MS_WINHELP", "hidden", WS_POPUP, 0, 0, 50, 50, 0, 0, 0, 0);
  CHECK(hpop_hidden && !IsWindowVisible(hpop_hidden));
  hpop_activate(main);
  ShowWindow(popup, 1 /* SW_SHOWNORMAL */);   /* the round-1 request: one transfer */
  hlf_loop();
  CHECK(GetActiveWindow() == popup && hpop_transfer(main, popup) && hpop_settled());
  if (hpop_case("a")) {
    /* a. Activation changes the window manager starts between the WinHelp windows (Alt+Tab), no request (its
     * 12-byte pair, one read): the popup survives WINHELP_CheckPopup's WM_ACTIVATE path and each WM_ACTIVATE names
     * the other window (a button-down outside the popup still releases it in winhlp32, as on Windows). Then main -> popup with a held
     * modifier routed between the two events, as desk_focus does. */
    hpop_popup = popup;
    hpop_n = hpop_released = 0;
    hpop_focus_wide(main, 0);
    hlf_loop();
    hpop_trace("a click popup->main");
    CHECK(!hpop_released && IsWindow(popup) && hpop_popup == popup);
    CHECK(GetActiveWindow() == main && GetFocus() == main && hpop_transfer(popup, main) && hpop_settled());
    hpop_n = 0;
    hpop_focus_wide(popup, 1);
    hlf_loop();
    input_event(u32_window(popup), CIUKI_INPUT_KEY, 0x2a, 0);   /* the Shift is released */
    hlf_loop();
    hpop_trace("a click main->popup");
    CHECK(!hpop_released && IsWindow(popup) && hpop_popup == popup);
    CHECK(GetActiveWindow() == popup && GetFocus() == popup && hpop_transfer(main, popup) && hpop_settled());
    hpop_popup = 0;   /* the cases below read the traces */
  }
  if (hpop_case("b")) {
    /* b. A deactivation naming another thread (the activation leaves this thread): delivered at once, lParam 0
     * (Wine: set_active_window(0) or WM_WINE_SETACTIVEWINDOW, never this thread's next window). */
    hpop_activate(popup);
    hpop_dispatch(popup, 0, 1, hpop_other, 1);
    hpop_trace("b another thread");
    CHECK(hpop_alone(popup) && GetActiveWindow() == 0 && GetFocus() == 0 && hpop_settled());
    hlf_focus = 0;
    hlf_loop();
  }
  if (hpop_case("c1")) {
    /* c. A deactivation naming this thread alone: held for the activation that would follow in the same read,
     * then delivered as it came (lParam 0) when the pump that read it ends. c1 reads it outside a pump, c2 in one. */
    hpop_activate(main);
    hpop_dispatch(main, 0, 1, hpop_me, 1);
    CHECK(!hpop_n && GetActiveWindow() == main && t->transfer_leaving == main);
    u32_pump();
    hpop_trace("c1 held, the pump ends");
    CHECK(hpop_alone(main) && GetActiveWindow() == 0 && GetFocus() == 0 && hpop_settled());
    hlf_focus = 0;
  }
  if (hpop_case("c2")) {
    hpop_activate(main);
    event(u32_window(main), DESK_V3_ACTIVATE, lose_me, 3);
    hlf_focus = 0;
    hlf_loop();
    hpop_trace("c2 alone in a read");
    CHECK(hpop_alone(main) && GetActiveWindow() == 0 && hpop_settled());
  }
  if (hpop_case("d1")) {
    /* d. The activation that follows does not take place: a hidden window (d1), a WH_CBT HCBT_ACTIVATE refusal
     * (d2). The held deactivation is delivered as it came right then, not at the end of the pump. The hook sees
     * the held window as the active one (CBTACTIVATESTRUCT hWndActive: Wine set_active_window, cbt.hWndActive =
     * previous). */
    hpop_activate(main);
    hpop_dispatch(main, 0, 1, hpop_me, 1);
    hpop_dispatch(hpop_hidden, 1, 1, hpop_me, 1);
    hpop_trace("d1 hidden");
    CHECK(hpop_alone(main) && hpop_first(hpop_hidden, WM_ACTIVATE, 1) == hpop_n && GetActiveWindow() == 0);
    CHECK(hpop_settled());
    hlf_focus = 0;
    hlf_loop();
  }
  if (hpop_case("d2")) {
    hpop_activate(main);
    HANDLE hook = SetWindowsHookExA(5, hpop_cbt, 0, u32_tid());
    CHECK(hook);
    hpop_cbt_refuse = popup;
    hpop_cbt_seen = hpop_cbt_active = 0;
    hpop_dispatch(main, 0, 1, hpop_me, 1);
    hpop_dispatch(popup, 1, 1, hpop_me, 1);
    hpop_trace("d2 WH_CBT refusal");
    CHECK(UnhookWindowsHookEx(hook));
    hpop_cbt_refuse = 0;
    CHECK(hpop_cbt_seen == popup && hpop_cbt_active == main);
    CHECK(hpop_alone(main) && hpop_first(popup, WM_ACTIVATE, 1) == hpop_n && GetActiveWindow() == 0 && hpop_settled());
    hlf_focus = 0;
    hlf_loop();
  }
  if (hpop_case("e")) {
    /* e. Another deactivation while one is held (another application takes the activation): the held one is
     * delivered first, as it came, once, and nothing stays held; then the application's WM_ACTIVATEAPP(FALSE). */
    hpop_activate(main);
    hpop_dispatch(main, 0, 1, hpop_me, 1);
    hpop_dispatch(main, 0, 0, hpop_other, 1);
    CHECK(hpop_alone(main) && hpop_settled());
    hlf_focus = 0;
    hlf_loop();
    hpop_trace("e another deactivation");
    UINT act = hpop_find(0, main, WM_ACTIVATE, 0, 0), app = hpop_first(0, WM_ACTIVATEAPP, 0);
    CHECK(hpop_alone(main) && act < app && app < hpop_n && !t->app_active && hpop_settled());
  }
  if (hpop_case("f")) {
    /* f. The 8-byte form (no thread id: the H1 adapter, older clients) with no request: unchanged, each event at
     * once, the new window's pair naming none. */
    hpop_activate(main);
    hpop_dispatch(main, 0, 1, 0, 0);
    CHECK(hpop_alone(main) && GetActiveWindow() == 0 && hpop_settled());
    hpop_dispatch(popup, 1, 1, 0, 0);
    hpop_trace("f 8-byte form");
    CHECK(hpop_find(0, popup, WM_ACTIVATE, 1, 0) < hpop_n && GetActiveWindow() == popup && hpop_settled());
    hlf_focus = popup;
    hlf_loop();
  }
  if (hpop_case("g1")) {
    /* g1. The thread's own request while a deactivation is held: transfer_begin delivers it before the request
     * goes out. g2. A request nested in the new window's WM_ACTIVATE: its own transfer, and the outer request's
     * target is restored when it returns (the window manager answers with the 12-byte pair). */
    hpop_activate(main);
    hpop_dispatch(main, 0, 1, hpop_me, 1);
    hpop_sent_at = ~0u;
    CHECK(SetActiveWindow(popup) == main);
    hpop_trace("g1 request while held");
    CHECK(hpop_alone(main) && hpop_find(0, main, WM_ACTIVATE, 0, 0) < hpop_sent_at && hpop_sent_at < hpop_n);
    CHECK(GetActiveWindow() == popup && hpop_settled());
  }
  if (hpop_case("g2")) {
    hpop_activate(main);
    hpop_mode = HPOP_WIDE;
    hpop_nest_from = popup;
    hpop_nest_to = hpop_side;
    hpop_nest_target = (HWND)(uintptr_t)1;
    CHECK(SetActiveWindow(popup) == main);
    hpop_mode = HPOP_DEFAULT;
    hpop_nest_from = 0;
    hpop_trace("g2 nested request");
    CHECK(!hpop_nest_to && hpop_nest_target == popup);
    CHECK(hpop_transfer(main, popup) && hpop_transfer(popup, hpop_side));
    CHECK(GetActiveWindow() == hpop_side && GetFocus() == hpop_side && hpop_settled());
    hlf_loop();
  }
  if (hpop_case("h1")) {
    /* h. Another application's deactivation while the request waits: delivered with lParam 0, never paired with
     * the activation that follows it. h1 names the other application's thread; h2 is the 8-byte form, where only
     * the second word (0) says that the activation left the application. */
    hpop_activate(main);
    hpop_mode = HPOP_AWAY;
    CHECK(SetActiveWindow(popup) == main);
    hpop_mode = HPOP_DEFAULT;
    hpop_trace("h1 another application during the request");
    CHECK(hpop_alone(main) && hpop_find(0, popup, WM_ACTIVATE, 1, 0) < hpop_n);
    CHECK(GetActiveWindow() == popup && hpop_settled());
    hlf_loop();
  }
  if (hpop_case("h2")) {
    hpop_activate(main);
    hpop_mode = HPOP_AWAY8;
    CHECK(SetActiveWindow(popup) == main);
    hpop_mode = HPOP_DEFAULT;
    hpop_trace("h2 another application during the request, 8-byte form");
    CHECK(hpop_alone(main) && hpop_find(0, popup, WM_ACTIVATE, 1, 0) < hpop_n);
    CHECK(GetActiveWindow() == popup && hpop_settled());
    hlf_loop();
  }
  if (hpop_case("i1")) {
    /* i. The target's activation deferred to a later read. i1: the request ends first, and its end delivers the
     * held deactivation as it came. i2: no request, the pair split across two reads (the hold ends with the
     * first). */
    hpop_activate(main);
    hpop_mode = HPOP_LATE;
    CHECK(SetActiveWindow(popup) == main);
    hpop_mode = HPOP_DEFAULT;
    UINT returned = hpop_n;
    CHECK(hpop_alone(main) && hpop_first(popup, WM_ACTIVATE, 1) == hpop_n && GetActiveWindow() == 0 &&
          hpop_settled());
    event(u32_window(popup), DESK_V3_ACTIVATE, gain_me, 3);
    hlf_loop();
    hpop_trace("i1 activation after the request");
    CHECK(hpop_find(returned, popup, WM_ACTIVATE, 1, 0) < hpop_n && hpop_count(main, WM_ACTIVATE, 0) == 1);
    CHECK(GetActiveWindow() == popup && hpop_settled());
  }
  if (hpop_case("i2")) {
    hpop_activate(main);
    event(u32_window(main), DESK_V3_ACTIVATE, lose_me, 3);
    hlf_loop();
    CHECK(hpop_alone(main) && GetActiveWindow() == 0 && hpop_settled());
    event(u32_window(popup), DESK_V3_ACTIVATE, gain_me, 3);
    hlf_focus = popup;
    hlf_loop();
    hpop_trace("i2 pair split across two reads");
    CHECK(hpop_find(0, popup, WM_ACTIVATE, 1, 0) < hpop_n && hpop_count(main, WM_ACTIVATE, 0) == 1);
    CHECK(GetActiveWindow() == popup && hpop_settled());
  }
  if (hpop_case("j1")) {
    /* j. Refused by the foreground lock (-EACCES, last error 5) while a deactivation is held whose window
     * procedure sets another last error. j1 SetActiveWindow: the refused path still activates the window in the
     * background and the caller's last error is kept. j2 SetForegroundWindow: zero, with the caller's last error. */
    hpop_activate(main);
    hpop_mode = HPOP_REFUSE;
    hpop_clobber = main;
    SetLastError(0x77);
    HWND previous = SetActiveWindow(popup);
    DWORD error = GetLastError();
    hpop_mode = HPOP_DEFAULT;
    hpop_clobber = 0;
    hpop_trace("j1 SetActiveWindow refused");
    printf("TRACE fx-hostred2c j1 returned=%s last error=%lu active=%s\n", hpop_name(previous), (unsigned long)error,
           hpop_name(GetActiveWindow()));
    CHECK(previous == main && error == 0x77 && GetActiveWindow() == popup && GetFocus() == popup);
    CHECK(hpop_alone(main) && hpop_find(0, popup, WM_ACTIVATE, 1, 0) < hpop_n && hpop_settled());
  }
  if (hpop_case("j2")) {
    hpop_activate(main);
    hpop_mode = HPOP_REFUSE;
    hpop_clobber = main;
    SetLastError(0x78);
    BOOL foreground = SetForegroundWindow(popup);
    DWORD error = GetLastError();
    hpop_mode = HPOP_DEFAULT;
    hpop_clobber = 0;
    hpop_trace("j2 SetForegroundWindow refused");
    printf("TRACE fx-hostred2c j2 returned=%d last error=%lu\n", foreground, (unsigned long)error);
    CHECK(!foreground && error == 0x78 && hpop_alone(main) && hpop_settled());
    hlf_loop();
  }
  hlf_focus = 0;
  CHECK(DestroyWindow(hpop_hidden) && DestroyWindow(hpop_side) && DestroyWindow(popup));
  hlf_loop();
  hpop_side = hpop_hidden = 0;
  if (!getenv("CIUKI_HELPPOPUP_CASES"))
    puts("PASS fx-hostred2c round 2 an activation the window manager starts inside the thread is one transfer "
         "(WM_ACTIVATE keeps the popup on an Alt+Tab between the WinHelp windows); the hold ends with its read, another thread's or "
         "application's deactivation, a hidden or refused activation and the thread's own request, and keeps a "
         "refused request's last error");
  else
    printf("TRACE fx-hostred2c round 2 cases %s passed\n", getenv("CIUKI_HELPPOPUP_CASES"));
}
static void test_helppopup(void) {
  WNDCLASSA cls = {.lpfnWndProc = hpop_proc, .lpszClassName = "HP MS_WINHELP"};
  CHECK(RegisterClassA(&cls));
  discard();
  void (*saved)(const struct ciuki_message *, BOOL) = desk_reply_hook;
  desk_reply_hook = hpop_desktop;
  hpop_main = CreateWindowExA(0, "HP MS_WINHELP", "Help", WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 0, 400, 300, 0, 0,
                              0, 0);
  CHECK(hpop_main && IsWindowVisible(hpop_main));
  struct u32_window *mw = u32_window(hpop_main);
  *hlf_desk_shown(mw->wire, mw->generation) = 1;
  hlf_focus_to(hpop_main);
  hlf_loop();
  CHECK(GetActiveWindow() == hpop_main && GetFocus() == hpop_main);
  if (hpop_case("r1")) {
    /* 1. HELP_CONTEXTPOPUP: the popup is shown (ShowWindow -> the activation request) and stays. */
    HWND popup = hpop_create_popup();
    hpop_popup = popup;
    hpop_n = hpop_released = 0;
    ShowWindow(popup, 1 /* SW_SHOWNORMAL */);
    hpop_trace("ShowWindow(popup)");
    CHECK(!hpop_released && hpop_popup == popup && IsWindow(popup) && IsWindowVisible(popup));
    CHECK(GetActiveWindow() == popup && GetFocus() == popup && hlf_focus == popup);
    CHECK(hpop_transfer(hpop_main, popup));
    hlf_loop();
    CHECK(IsWindow(popup) && !hpop_released);
    /* 2. SetActiveWindow back to the main window: the popup's pair names it, so the check keeps the popup. */
    hpop_n = 0;
    CHECK(SetActiveWindow(hpop_main) == popup);
    hpop_trace("SetActiveWindow(main)");
    CHECK(GetActiveWindow() == hpop_main && IsWindow(popup) && !hpop_released);
    CHECK(hpop_transfer(popup, hpop_main));
    /* 3. SetForegroundWindow of the popup: the same single activation. */
    hpop_n = 0;
    CHECK(SetForegroundWindow(popup));
    hpop_trace("SetForegroundWindow(popup)");
    CHECK(GetActiveWindow() == popup && IsWindow(popup) && !hpop_released);
    CHECK(hpop_transfer(hpop_main, popup));
    /* 4. Another application takes the activation (second word 0), outside any request of this thread: lParam 0,
     * and WINHLP32 releases the popup, as on Windows. */
    hpop_n = 0;
    UINT away[2] = {0, 0};
    event(u32_window(popup), DESK_V3_ACTIVATE, away, 2);
    hlf_focus = 0;
    hlf_loop();
    hpop_trace("another application");
    CHECK(hpop_released == 1 && !IsWindow(popup) && hpop_find(0, popup, WM_ACTIVATE, 0, 0) < hpop_n);
    hlf_loop();
    /* 5. A request answered with the deactivation alone: it is delivered as it came when the request ends. */
    hlf_focus_to(hpop_main);
    hlf_loop();
    CHECK(GetActiveWindow() == hpop_main);
    popup = hpop_create_popup();
    hpop_popup = 0;
    hpop_mode = HPOP_OFF_ONLY;
    hpop_n = 0;
    ShowWindow(popup, 1 /* SW_SHOWNORMAL */);
    hpop_mode = HPOP_DEFAULT;
    hpop_trace("deactivation alone");
    CHECK(hpop_find(0, hpop_main, WM_ACTIVATE, 0, 0) < hpop_n && hpop_find(0, popup, WM_ACTIVATE, 1, hpop_main) == hpop_n);
    CHECK(GetActiveWindow() != hpop_main);
    CHECK(DestroyWindow(popup));
    hlf_loop();
    puts("PASS fx-hostred2c an activation the thread requests while another of its windows is active is one transfer "
         "(WM_ACTIVATE WA_INACTIVE names the new window): a WinHelp context popup survives ShowWindow, "
         "SetActiveWindow and SetForegroundWindow; another application's activation still names none");
  }
  hpop_round2();
  CHECK(DestroyWindow(hpop_main));
  hlf_loop();
  hpop_main = hpop_shown = 0;
  hlf_focus = 0;
  hlf_recent_n = 0;
  hlf_desk_n = 0;
  hlf_refused = 0;
  desk_reply_hook = saved;
  activate_fixture_error = 0;
  CHECK(UnregisterClassA("HP MS_WINHELP", 0));
  discard();
}
