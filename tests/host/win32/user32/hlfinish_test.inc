/* fx-hlfinish (release gate acc-hl, QEMU run 79aafa7d on the release candidate image 44d7c2bc, 2026-12-19): the
 * owner's Half-Life CD installer (InstallShield 5 engine) after the copy. Its components page "Selezione
 * componenti" (a modeless #32770 created hidden, shown with ShowWindow(SW_SHOW), checkbox, "< &Indietro",
 * default "&Avanti >", "Annulla") took Enter. The engine destroyed it (serial: event=destroy, then the desktop's
 * "focus ... window=8", the main window "Setup di Half-Life"), created the next page "Installazione completa"
 * hidden ("create ... class=#32770 shown=0"), its children, and showed it ("show hwnd=115 requested=5
 * effective=5 old=0"); the desktop focused the page. Enter on it then did nothing for 9 minutes; only Alt+F4
 * (WM_SYSCOMMAND SC_CLOSE -> IDCANCEL) closed it.
 *
 * This file replays that sequence with the desktop's own focus rules (apps/desktop input.c desk_focus: the
 * window losing the focus gets DESK_V3_ACTIVATE focused 0, the new one focused 1, before the RESULT of the
 * request that moved it; client.c: a focused window that is hidden (PLACE state 2), closed or deactivated hands
 * the focus to desk_next_window, the owner first when it closes), and the engine's loop (PeekMessage,
 * IsDialogMessage(current page), TranslateMessage, DispatchMessage). The keys come through the desktop's input
 * path (DESK_KEY + DESK_TEXT for the focused window), never a WM_KEYDOWN posted to the dialog.
 *
 * Result: on the unchanged USER every variant presses Fine (the earlier pages of the same run, "Benvenuti" after
 * the destroyed "Test di sistema" and "Contratto di licenza" after "Benvenuti", followed this pattern too and took
 * Enter). The page's only Enter in 79aafa7d was engine-exit's fallback key, sent 0.72 s after the runner's task-dump
 * request (QMP send-key Alt, Print, T, hold-time 100). QEMU times that request's releases on its virtual clock
 * (ui/input.c kbd_timer, QEMU_CLOCK_VIRTUAL; -icount shift=1 makes it follow the guest, 0.65 x host time then),
 * while the Enter of input-send-event bypasses the queue: Enter came after the Alt make QEMU re-sends when Print
 * is released and before the final Alt break. The desktop takes Alt+Enter on a Win32 window as its full-screen
 * shortcut and swallows it (apps/desktop/shell.c desk_shell_key: DESK_V3_LEASE_EVENT, alt_shortcut); had it reached
 * the installer it would press no default button on Windows either (the last case below). The fix is in the
 * runner (scripts/test/acceptance.py SYSRQ_QUEUE_GUEST_SECONDS) and the suite now answers the page itself
 * (tests/suites/acc-hl.json step finish). */
static HWND hlf_focus;            /* the desktop's focused window */
static HWND hlf_recent[16];       /* the desktop's focus order (desk_next_window: the most recent first) */
static UINT hlf_recent_n;
static struct { UINT wire, generation; BOOL shown; } hlf_desk[32];
static UINT hlf_desk_n;
static BOOL hlf_refused;          /* an activation of a hidden window: -EINVAL (client.c DESK_V3_ACTIVATE) */
static BOOL *hlf_desk_shown(UINT wire, UINT generation) {
  for (UINT i = 0; i < hlf_desk_n; i++)
    if (hlf_desk[i].wire == wire && hlf_desk[i].generation == generation)
      return &hlf_desk[i].shown;
  CHECK(hlf_desk_n < 32);
  hlf_desk[hlf_desk_n].wire = wire;
  hlf_desk[hlf_desk_n].generation = generation;
  hlf_desk[hlf_desk_n].shown = 0;
  return &hlf_desk[hlf_desk_n++].shown;
}
static struct u32_window *hlf_window(UINT wire, UINT generation) {
  for (UINT i = 0; i < U32_WINDOWS; i++)
    if (u32_windows[i].handle && u32_windows[i].wire == wire && u32_windows[i].generation == generation)
      return &u32_windows[i];
  return 0;
}
static BOOL hlf_usable(HWND h) {
  struct u32_window *w = u32_window(h);
  return w && w->wire && !w->destroying && *hlf_desk_shown(w->wire, w->generation);
}
static void hlf_focus_to(HWND next) {
  if (next == hlf_focus)
    return;
  struct u32_window *old = hlf_focus ? u32_window(hlf_focus) : 0;
  if (old && old->wire) {
    UINT lose[2] = {0, 1};   /* the same application thread keeps the application active */
    event(old, DESK_V3_ACTIVATE, lose, 2);
  }
  hlf_focus = next;
  if (!next)
    return;
  UINT k = 0;
  for (UINT i = 0; i < hlf_recent_n; i++)
    if (hlf_recent[i] != next)
      hlf_recent[k++] = hlf_recent[i];
  hlf_recent_n = k < 15 ? k : 15;
  hlf_recent[hlf_recent_n++] = next;
  UINT gain[2] = {1, 1};
  event(u32_window(next), DESK_V3_ACTIVATE, gain, 2);
}
/* desk_next_window: the most recently focused shown window other than EXCLUDED; a closing owned window hands
 * the focus to its owner when that one is shown (client.c desk_drop_client). */
static HWND hlf_next(HWND excluded, BOOL closing) {
  struct u32_window *w = u32_window(excluded);
  if (closing && w && w->owner && hlf_usable(w->owner))
    return w->owner;
  for (UINT i = hlf_recent_n; i-- > 0;)
    if (hlf_recent[i] != excluded && hlf_usable(hlf_recent[i]))
      return hlf_recent[i];
  return 0;
}
static void hlf_desktop(const struct ciuki_message *sent, BOOL after_result) {
  if (sent->data[0] != 3)
    return;
  if (after_result) {
    activate_fixture_error = 0;
    return;
  }
  UINT op = sent->data[1], wire = desk_get32(sent->data + 8), generation = desk_get32(sent->data + 12);
  struct u32_window *w = hlf_window(wire, generation);
  if (op == DESK_CREATE_WINDOW) {
    UINT title = desk_get32(sent->data + 16 + 32), state = desk_get32(sent->data + 16 + 40 + title);
    *hlf_desk_shown(wire, generation) = state != 2;
    b4_configure(wire, generation, state);   /* the desktop's answer to the creation, before its RESULT */
  } else if (op == DESK_V3_PLACE) {
    UINT state = desk_get32(sent->data + 16 + 20);
    *hlf_desk_shown(wire, generation) = state == 0 || state == 3;
    b4_configure(wire, generation, state);   /* and to every placement (client.c v3_place, v3_configure) */
    if (!*hlf_desk_shown(wire, generation) && w && hlf_focus == w->handle)
      hlf_focus_to(hlf_next(w->handle, 0));
  } else if (op == DESK_V3_ACTIVATE && w) {
    if (desk_get32(sent->data + 16)) {
      if (!*hlf_desk_shown(wire, generation)) {
        activate_fixture_error = -22;
        hlf_refused = 1;
      } else
        hlf_focus_to(w->handle);
    } else if (hlf_focus == w->handle)
      hlf_focus_to(hlf_next(w->handle, 0));
  } else if (op == DESK_CLOSE && w) {
    *hlf_desk_shown(wire, generation) = 0;
    if (hlf_focus == w->handle)
      hlf_focus_to(hlf_next(w->handle, 1));
    for (UINT i = 0; i < hlf_recent_n; i++)
      if (hlf_recent[i] == w->handle)
        hlf_recent[i] = 0;
  }
}
/* The engine. */
static HWND hlf_page;             /* the page its loop passes to IsDialogMessage */
static UINT hlf_pressed;          /* the button its page procedure saw (WM_COMMAND BN_CLICKED) */
static UINT hlf_keys_seen;        /* key downs of Enter its loop retrieved */
static HWND hlf_key_hwnd;         /* the window the last one was addressed to */
static UINT hlf_init_mode;        /* 0: WM_INITDIALOG returns TRUE; 1: it focuses the default button and returns FALSE */
static LRESULT W32API hlf_main_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  return DefWindowProcA(h, m, wp, lp);
}
static UINT hlf_loop_mode;        /* 0: IsDialogMessage(the page it created); 1: IsDialogMessage(the dialog its
                                   * WM_ACTIVATE named, Microsoft KB 71450 "Using One IsDialogMessage Call for Many
                                   * Modeless Dialogs") */
static HWND hlf_current;          /* mode 1: the active modeless dialog, NULL when none is active */
static struct { HWND h; BOOL on; } hlf_acts[16];   /* the pages' WM_ACTIVATE, in order */
static UINT hlf_act_n;
static intptr_t W32API hlf_page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_ACTIVATE) {
    if (hlf_act_n < 16) {
      hlf_acts[hlf_act_n].h = h;
      hlf_acts[hlf_act_n++].on = (wp & 0xffff) != 0;
    }
    hlf_current = (wp & 0xffff) ? h : 0;
    return 0;
  }
  if (m == WM_INITDIALOG) {
    HWND run = GetDlgItem(h, 0x5f5);
    if (run)
      SendMessageA(run, BM_SETCHECK, BST_CHECKED, 0);   /* "Eseguire %p ora." checked */
    if (hlf_init_mode == 1) {
      SetFocus(GetDlgItem(h, 1));
      return 0;
    }
    return 1;
  }
  if (m == WM_COMMAND && (wp >> 16) == BN_CLICKED && ((wp & 0xffff) == 1 || (wp & 0xffff) == 9 || (wp & 0xffff) == 12)) {
    hlf_pressed = (UINT)(wp & 0xffff);
    return 1;
  }
  return 0;
}
static UINT hlf_syskeys;          /* WM_SYSKEYDOWN/UP and WM_SYSCHAR its loop retrieved */
static UINT hlf_sys_return;       /* of them, WM_SYSKEYDOWN VK_RETURN (Enter with Alt held) */
static void hlf_loop(void) {
  MSG msg;
  for (UINT i = 0; i < 400 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); i++) {
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
      hlf_keys_seen++;
      hlf_key_hwnd = msg.hwnd;
    }
    if (msg.message == WM_SYSKEYDOWN || msg.message == WM_SYSKEYUP || msg.message == WM_SYSCHAR)
      hlf_syskeys++;
    if (msg.message == WM_SYSKEYDOWN && msg.wParam == VK_RETURN)
      hlf_sys_return++;
    HWND dialog = hlf_loop_mode ? hlf_current : hlf_page;
    if (!dialog || !IsWindow(dialog) || !IsDialogMessageA(dialog, &msg)) {
      TranslateMessage(&msg);
      DispatchMessageA(&msg);
    }
  }
}
/* Enter as the desktop delivers it to its focused window: key down, its TEXT, key up. */
static void hlf_enter(void) {
  struct u32_window *w = u32_window(hlf_focus);
  CHECK(w && w->wire);
  input_event(w, CIUKI_INPUT_KEY, 28, 1);
  input_event(w, CIUKI_INPUT_TEXT, '\r', 0);
  input_event(w, CIUKI_INPUT_KEY, 28, 0);
}
/* The runner's task-dump request (scripts/test/acceptance.py _begin_timeout_dump: QMP send-key alt, print, t,
 * hold-time 100) as the program receives it. QEMU hw/input/ps2.c ps2_keyboard_event sends Print with the left
 * Alt held as b8 38 54 (Alt break, Alt make, SysRq) and its release as d4 b8 38; the kernel withholds T
 * (fx-hungdump), the desktop consumes Alt+SysRq (shell.c: the window goes to the clipboard, Alt counts as used)
 * and hands every other lone Alt tap to the program (shell.c desk_shell_key: "a lone Alt tap reaches the
 * program"): two taps, Alt down then up, no character. */
static void hlf_alt_taps(UINT taps) {
  for (UINT i = 0; i < taps; i++) {
    struct u32_window *w = u32_window(hlf_focus);
    CHECK(w && w->wire);
    input_event(w, CIUKI_INPUT_KEY, 0x38, 1);
    input_event(w, CIUKI_INPUT_KEY, 0x38, 0);
    hlf_loop();
  }
}
/* What acc-hl 79aafa7d's fallback Enter became: QEMU had not yet delivered the final Alt break of the dump
 * request (its send-key events wait on the virtual clock, the Enter of input-send-event does not), so Enter came
 * between the Alt make re-sent at Print's release and that break. The desktop swallowed that Alt+Enter (its
 * full-screen shortcut for a Win32 window); this case gives the program the keys as Windows would (Alt, Enter,
 * its character, the Alt break, the Enter break) to show that the page would not take them either. */
static void hlf_alt_enter(void) {
  struct u32_window *w = u32_window(hlf_focus);
  CHECK(w && w->wire);
  input_event(w, CIUKI_INPUT_KEY, 0x38, 1);
  input_event(w, CIUKI_INPUT_KEY, 28, 1);
  input_event(w, CIUKI_INPUT_TEXT, '\r', 0);
  input_event(w, CIUKI_INPUT_KEY, 0x38, 0);
  input_event(w, CIUKI_INPUT_KEY, 28, 0);
}
/* A page: the template's items in order, IS5's control IDs (1 Next/Finish, 9 Cancel, 12 Back). */
struct hlf_item { const char *klass_text; UINT style, id; const char *text; };
static const DLGTEMPLATE *hlf_template(uint16_t *words, UINT cap, BOOL visible, const char *title,
                                        const struct hlf_item *items, UINT n) {
  memset(words, 0, cap * sizeof(*words));
  DLGTEMPLATE header = {.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | (visible ? WS_VISIBLE : 0),
                        .cdit = (uint16_t)n, .x = 30, .y = 30, .cx = 280, .cy = 180};
  memcpy(words, &header, 18);
  UINT at = 9;
  words[at++] = 0;   /* no menu */
  words[at++] = 0;   /* #32770 */
  for (const char *p = title; *p; p++)
    words[at++] = (uint16_t)(uint8_t)*p;
  words[at++] = 0;
  for (UINT i = 0; i < n; i++) {
    if (at & 1)
      at++;
    DLGITEMTEMPLATE item = {.style = WS_CHILD | WS_VISIBLE | items[i].style, .x = (int16_t)(10 + 60 * (i % 4)),
                            .y = (int16_t)(20 + 30 * (i / 4)), .cx = 55, .cy = 14, .id = (uint16_t)items[i].id};
    memcpy(words + at, &item, 18);
    at += 9;
    words[at++] = 0xffff;
    words[at++] = (uint16_t)(items[i].klass_text[0] == 'B' ? 0x0080 : 0x0082);   /* BUTTON or STATIC */
    for (const char *p = items[i].text; *p; p++)
      words[at++] = (uint16_t)(uint8_t)*p;
    words[at++] = 0;
    words[at++] = 0;   /* no creation data */
    CHECK(at < cap);
  }
  return (const DLGTEMPLATE *)words;
}
static const struct hlf_item hlf_components[] = {
    {"S", 0, 0xffff, "Selezionare i componenti da installare."},
    {"B", BS_AUTOCHECKBOX | WS_TABSTOP, 0x5f4, "Opzione1"},
    {"B", BS_PUSHBUTTON | WS_TABSTOP, 12, "< &Indietro"},
    {"B", BS_DEFPUSHBUTTON | WS_TABSTOP, 1, "&Avanti >"},
    {"B", BS_PUSHBUTTON | WS_TABSTOP, 9, "Annulla"},
};
static const struct hlf_item hlf_finish[] = {
    {"B", BS_AUTOCHECKBOX | WS_TABSTOP, 0x5f4, "Visualizzare il file Leggimi."},
    {"B", BS_AUTOCHECKBOX | WS_TABSTOP, 0x5f5, "Eseguire %p ora."},
    {"B", BS_PUSHBUTTON | WS_TABSTOP | WS_DISABLED, 12, "< &Indietro"},
    {"B", BS_DEFPUSHBUTTON | WS_TABSTOP, 1, "Fine"},
    {"S", 0, 0xffff, "L'installazione di %p sul computer in dotazione e' terminata."},
};
static uint16_t hlf_words[2][512];
/* One run of the sequence. PUMP_BETWEEN: the engine pumps between destroying the components page and
 * creating the finish page. Returns the finish page's button pressed by Enter (0: none). */
static UINT hlf_case(UINT loop_mode, UINT init_mode, BOOL pump_between, UINT alt_taps, BOOL alt_enter) {
  hlf_init_mode = init_mode;
  hlf_loop_mode = loop_mode;
  hlf_page = hlf_current = 0;
  hlf_act_n = 0;
  HWND main = CreateWindowExA(0, "HLF setup", "Setup di Half-Life", WS_POPUP | WS_CAPTION | WS_VISIBLE, 0, 0, 640,
                              480, 0, 0, 0, 0);
  CHECK(main && IsWindowVisible(main));
  struct u32_window *mw = u32_window(main);
  *hlf_desk_shown(mw->wire, mw->generation) = 1;
  hlf_focus_to(main);
  hlf_loop();
  CHECK(GetActiveWindow() == main && GetFocus() == main);
  /* 1. The components page: created hidden by the dialog manager and shown (WS_VISIBLE template). */
  const DLGTEMPLATE *ta = hlf_template(hlf_words[0], 512, 1, "Selezione componenti", hlf_components, 5);
  HWND a = CreateDialogIndirectParamA(0, ta, main, hlf_page_proc, 0);
  CHECK(a && IsWindowVisible(a));
  hlf_page = a;
  hlf_loop();
  CHECK(hlf_focus == a && GetActiveWindow() == a && IsChild(a, GetFocus()));
  hlf_pressed = hlf_keys_seen = 0;
  hlf_alt_taps(alt_taps);
  hlf_enter();
  hlf_loop();
  printf("TRACE fx-hlfinish components alt_taps=%u keys=%u pressed=%u\n", alt_taps, hlf_keys_seen, hlf_pressed);
  CHECK(hlf_keys_seen == 1 && hlf_pressed == 1);   /* Enter works on that page */
  /* 2. The engine destroys it and builds the finish page hidden, then shows it. */
  CHECK(DestroyWindow(a));
  hlf_page = 0;
  if (pump_between)
    hlf_loop();
  const DLGTEMPLATE *tb = hlf_template(hlf_words[1], 512, 0, "Installazione completa", hlf_finish, 5);
  HWND b = CreateDialogIndirectParamA(0, tb, main, hlf_page_proc, 0);
  CHECK(b && !IsWindowVisible(b));
  hlf_page = b;
  HWND fine = GetDlgItem(b, 1);
  CHECK(fine && (SendMessageA(b, DM_GETDEFID, 0, 0) & 0xffff) == 1);
  HWND focus_created = GetFocus(), active_created = GetActiveWindow();
  ShowWindow(b, 5 /* SW_SHOW */);
  HWND focus_shown = GetFocus(), active_shown = GetActiveWindow();
  hlf_loop();
  HWND focus_before = GetFocus(), active_before = GetActiveWindow();
  /* 3. Enter on the finish page, through the desktop's input path. */
  hlf_pressed = hlf_keys_seen = hlf_syskeys = 0;
  hlf_key_hwnd = 0;
  CHECK(hlf_focus == b);
  hlf_alt_taps(alt_taps);
  if (alt_enter) {
    /* Windows: IsDialogMessage presses the default button for WM_KEYDOWN VK_RETURN only (Wine 10.0
     * dlls/user32/dialog.c IsDialogMessageW: no WM_SYSKEYDOWN case); Alt+Enter is WM_SYSKEYDOWN, and
     * DefWindowProc's WM_SYSCHAR '\r' restores only an iconic window, otherwise it is a menu mnemonic (Wine 10.0
     * dlls/win32u/defwnd.c default_window_proc, dlls/win32u/menu.c track_keyboard_menu_bar: no item, a beep). The
     * page stays. */
    hlf_sys_return = 0;
    hlf_alt_enter();
    hlf_loop();
    printf("TRACE fx-hlfinish Alt+Enter on the finish page: keydowns=%u sys_return=%u pressed=%u\n", hlf_keys_seen,
           hlf_sys_return, hlf_pressed);
    CHECK(hlf_pressed == 0 && hlf_keys_seen == 0 && hlf_sys_return == 1);
  }
  hlf_enter();
  hlf_loop();
  UINT pressed = hlf_pressed;
  char acts[160] = "";
  for (UINT i = 0, at = 0; i < hlf_act_n && at < 140; i++)
    at += (UINT)snprintf(acts + at, sizeof(acts) - at, "%s%s%s", i ? "," : "",
                         hlf_acts[i].h == a ? "A" : hlf_acts[i].h == b ? "B" : "?", hlf_acts[i].on ? "+" : "-");
  printf("TRACE fx-hlfinish loop=%u init=%u pump=%u alt=%u syskeys=%u: page WM_ACTIVATE %s; created focus=%s active=%s; shown focus=%s active=%s; "
         "before Enter focus=%s active=%s (page=%u main=%u fine=%u) keys=%u key_hwnd=%s pressed=%u refused=%u\n",
         loop_mode, init_mode, pump_between, alt_taps, hlf_syskeys, acts,
         !focus_created ? "0" : focus_created == main ? "main" : IsChild(b, focus_created) ? "page-child" : focus_created == b ? "page" : "other",
         !active_created ? "0" : active_created == main ? "main" : active_created == b ? "page" : "other",
         !focus_shown ? "0" : focus_shown == main ? "main" : IsChild(b, focus_shown) ? "page-child" : focus_shown == b ? "page" : "other",
         !active_shown ? "0" : active_shown == main ? "main" : active_shown == b ? "page" : "other",
         !focus_before ? "0" : focus_before == main ? "main" : IsChild(b, focus_before) ? "page-child" : focus_before == b ? "page" : "other",
         !active_before ? "0" : active_before == main ? "main" : active_before == b ? "page" : "other",
         U32_PTR(b), U32_PTR(main), U32_PTR(fine), hlf_keys_seen,
         !hlf_key_hwnd ? "0" : hlf_key_hwnd == main ? "main" : hlf_key_hwnd == b ? "page" : IsChild(b, hlf_key_hwnd) ? "page-child" : "other",
         pressed, hlf_refused);
  hlf_page = 0;
  CHECK(DestroyWindow(b));
  hlf_loop();
  CHECK(DestroyWindow(main));
  hlf_loop();
  hlf_focus = 0;
  hlf_recent_n = 0;
  hlf_desk_n = 0;
  hlf_refused = 0;
  return pressed;
}
static void test_hlfinish(void) {
  WNDCLASSA cls = {.lpfnWndProc = hlf_main_proc, .lpszClassName = "HLF setup"};
  CHECK(RegisterClassA(&cls));
  discard();
  void (*saved)(const struct ciuki_message *, BOOL) = desk_reply_hook;
  desk_reply_hook = hlf_desktop;
  UINT bad = 0;
  for (UINT loop = 0; loop < 2; loop++)
    for (UINT init = 0; init < 2; init++)
      for (UINT pump = 0; pump < 2; pump++)
        for (UINT alt = 0; alt < 3; alt += 2)
          bad += hlf_case(loop, init, pump, alt, 0) != 1;
  bad += hlf_case(1, 0, 0, 2, 1) != 1;   /* the 79aafa7d input: two Alt taps, Alt+Enter, then a plain Enter */
  desk_reply_hook = saved;
  activate_fixture_error = 0;
  CHECK(UnregisterClassA("HLF setup", 0));
  discard();
  CHECK(!bad);
  puts("PASS fx-hlfinish Enter presses Fine on a hidden-then-shown modeless page after the previous page was destroyed "
       "(16 focus/loop variants, with and without the dump request's Alt taps); Alt+Enter does not, as on Windows");
}
