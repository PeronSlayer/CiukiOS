/* fx-bksp (owner, trial machine upd12o, 2026-11-23): Backspace erased
 * nothing in Win16 and Win32 installers (StarCraft's "codice CD" dialog,
 * InstallShield, ...). The desktop's layout pass (apps/desktop/input.c,
 * fx-layouts 2026-10-29) turned the kernel's TEXT '\b' of scan 0x0E into
 * 0 for a Win32/Win16 window (or dropped it), and USER32 posted WM_DEADCHAR
 * 0 instead of WM_CHAR 8. Windows makes the character in TranslateMessage
 * from the key itself (Microsoft Learn "Using Keyboard Input", Processing
 * Character Messages: BACKSPACE, TAB, ENTER, ESC and Ctrl+ENTER generate
 * WM_CHAR 0x08 0x09 0x0D 0x1B 0x0A; US kbdus.c aVkToWch*, the CONTROL
 * column: Ctrl+Backspace 0x7f, Ctrl+A..Z 0x01..0x1a, Ctrl+[ \ ] 0x1b..0x1d,
 * Ctrl+Shift+6/- 0x1e/0x1f, Ctrl+Break 0x03; Wine 10.0 win32u/input.c
 * kbd_tables_vkey_to_wchar). Each case replays the three transport shapes
 * a key can arrive in: the kernel's TEXT, the 0 the old desktop sent, and
 * no TEXT at all (Esc and the keypad never had one). */
enum { BK_KERNEL, BK_ZERO, BK_NONE };
static const char *const bk_mode_name[] = {"kernel TEXT", "TEXT 0", "no TEXT"};
static WPARAM bk_chars[128];
static UINT bk_char_count, bk_sys_count, bk_dead_count;
static WPARAM bk_sys[16];
static WNDPROC bk_edit_proc;
static intptr_t W32API bk_subclass(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_CHAR && bk_char_count < 128) bk_chars[bk_char_count++] = wp;
  if (m == WM_SYSCHAR && bk_sys_count < 16) bk_sys[bk_sys_count++] = wp;
  if (m == 0x103 /* WM_DEADCHAR */ || m == 0x107 /* WM_SYSDEADCHAR */) bk_dead_count++;
  return CallWindowProcA(bk_edit_proc, h, m, wp, lp);
}
static void bk_reset(void) { bk_char_count = bk_sys_count = bk_dead_count = 0; }
static void bk_edge(HWND top, UINT scan, UINT value) {
  struct u32_window *w = u32_window(top);
  CHECK(w && w->wire);
  input_event(w, CIUKI_INPUT_KEY, scan, value);
}
/* A key as the desktop forwards it: down, its TEXT in `mode`, up. */
static void bk_key(HWND top, UINT scan, UINT ch, UINT mode) {
  struct u32_window *w = u32_window(top);
  CHECK(w && w->wire);
  input_event(w, CIUKI_INPUT_KEY, scan, 1);
  if (mode == BK_KERNEL && ch) input_event(w, CIUKI_INPUT_TEXT, ch, 0);
  else if (mode == BK_ZERO) input_event(w, CIUKI_INPUT_TEXT, 0, 0);
  input_event(w, CIUKI_INPUT_KEY, scan, 0);
}
static UINT bk_scan(char c) {
  static const char row1[] = "qwertyuiop", row2[] = "asdfghjkl", row3[] = "zxcvbnm";
  if (c >= '1' && c <= '9') return 2u + (UINT)(c - '1');
  if (c == '0') return 0x0b;
  for (UINT i = 0; row1[i]; i++) if (row1[i] == c) return 0x10 + i;
  for (UINT i = 0; row2[i]; i++) if (row2[i] == c) return 0x1e + i;
  for (UINT i = 0; row3[i]; i++) if (row3[i] == c) return 0x2c + i;
  if (c == '[') return 0x1a;
  if (c == ' ') return 0x39;
  CHECK(0);
  return 0;
}
static void bk_type(HWND top, const char *s) {
  for (; *s; s++) bk_key(top, bk_scan(*s), (unsigned char)*s, BK_KERNEL);
}
/* Ctrl (or another modifier) held around one key. */
static void bk_chord(HWND top, UINT modifier, UINT scan, UINT ch, UINT mode) {
  bk_edge(top, modifier, 1);
  bk_key(top, scan, ch, mode);
  bk_edge(top, modifier, 0);
}
/* The program's own loop: GetMessage/TranslateMessage/DispatchMessage. */
static void bk_pump(void) {
  MSG msg;
  for (UINT i = 0; i < 4000 && PeekMessageA(&msg, 0, 0, 0, 1); i++) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
}
static void bk_text(HWND edit, const char *expect, const char *what) {
  char text[64] = "";
  GetWindowTextA(edit, text, sizeof(text));
  if (strcmp(text, expect))
    fprintf(stderr, "fx-bksp %s: \"%s\", expected \"%s\"\n", what, text, expect);
  CHECK(!strcmp(text, expect));
}
static void bk_chars_are(const WPARAM *expect, UINT n, const char *what) {
  BOOL same = bk_char_count == n && !bk_dead_count;
  for (UINT i = 0; same && i < n; i++) same = bk_chars[i] == expect[i];
  if (!same) {
    fprintf(stderr, "fx-bksp %s: %u WM_CHAR, %u WM_DEADCHAR:", what, bk_char_count, bk_dead_count);
    for (UINT i = 0; i < bk_char_count; i++) fprintf(stderr, " %02x", (unsigned)bk_chars[i]);
    fprintf(stderr, "\n");
  }
  CHECK(bk_char_count == n && !bk_dead_count);
  for (UINT i = 0; i < n; i++) CHECK(bk_chars[i] == expect[i]);
}
static void bk_numlock(HWND top, BOOL on) {
  bk_pump();
  if (!!(GetKeyState(0x90) & 1) != !!on) { bk_key(top, 0x45, 0, BK_NONE); bk_pump(); }
  CHECK(!!(GetKeyState(0x90) & 1) == !!on);
}
/* A plain and a subclassed edit in a top-level window, the program's loop. */
static void bk_window_cases(void) {
  HWND frame = CreateWindowExA(0, "USER fixture", "Setup", WS_VISIBLE | WS_CAPTION, 20, 20, 320, 200, 0, 0, 0, 0);
  CHECK(frame);
  UINT gain[2] = {1, 1};
  event(u32_window(frame), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard();
  HWND edit = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, 5, 5, 200, 20, frame, (HMENU)1, 0, 0);
  CHECK(edit);
  SetFocus(edit);
  CHECK(GetActiveWindow() == frame && GetFocus() == edit);
  /* The exact input.backspace sequence. Ctrl+A is SOH, ignored by the
   * classic EDIT (Wine EDIT_WM_Char); Shift+Home must still select abc. */
  bk_type(frame, "abcx"); bk_key(frame, 0x0e, '\b', BK_KERNEL); bk_pump();
  bk_chord(frame, 0x1d, 0x1e, 'a', BK_KERNEL); bk_pump();
  bk_chord(frame, 0x2a, 0x147, 0, BK_NONE); bk_pump();
  bk_chord(frame, 0x1d, 0x2e, 'c', BK_KERNEL); bk_pump();
  bk_key(frame, 0x14f, 0, BK_NONE); bk_pump();
  bk_chord(frame, 0x1d, 0x2f, 'v', BK_KERNEL); bk_pump();
  bk_text(edit, "abcabc", "input.backspace copy/paste");
  bk_numlock(frame,1);
  bk_key(frame,0x4f,0,BK_NONE);bk_key(frame,0x50,0,BK_NONE);bk_key(frame,0x51,0,BK_NONE);bk_pump();
  bk_text(edit,"abcabc123","input.backspace keypad");
  bk_numlock(frame,0);
  for (UINT mode = BK_KERNEL; mode <= BK_NONE; mode++) {
    SetWindowTextA(edit, "");
    bk_type(frame, "ab");
    bk_key(frame, 0x0e, '\b', mode);
    bk_type(frame, "c");
    bk_pump();
    bk_text(edit, "ac", bk_mode_name[mode]);
    /* A selection: Backspace removes it (EDIT_WM_Char VK_BACK). */
    SetWindowTextA(edit, "hello");
    SendMessageA(edit, EM_SETSEL, 1, 4);
    bk_key(frame, 0x0e, '\b', mode);
    bk_pump();
    bk_text(edit, "ho", bk_mode_name[mode]);
    /* Held Backspace: the press and two autorepeats erase three. */
    SetWindowTextA(edit, "");
    bk_type(frame, "12345");
    struct u32_window *w = u32_window(frame);
    input_event(w, CIUKI_INPUT_KEY, 0x0e, 1);
    if (mode == BK_KERNEL) input_event(w, CIUKI_INPUT_TEXT, '\b', 0);
    for (UINT k = 0; k < 2; k++) {
      input_event(w, CIUKI_INPUT_KEY, 0x0e, 2);
      if (mode == BK_KERNEL) input_event(w, CIUKI_INPUT_TEXT, '\b', 0);
      if (mode == BK_ZERO) input_event(w, CIUKI_INPUT_TEXT, 0, 0);
    }
    input_event(w, CIUKI_INPUT_KEY, 0x0e, 0);
    bk_pump();
    bk_text(edit, "12", bk_mode_name[mode]);
  }
  /* The subclassed edit (an installer's CD-key field) sees one WM_CHAR 8,
   * never a WM_DEADCHAR, in every transport shape. */
  bk_edit_proc = (WNDPROC)(uintptr_t)SetWindowLongA(edit, -4 /* GWL_WNDPROC */, (LONG)(uintptr_t)bk_subclass);
  CHECK(bk_edit_proc);
  for (UINT mode = BK_KERNEL; mode <= BK_NONE; mode++) {
    SetWindowTextA(edit, "");
    bk_reset();
    bk_type(frame, "ab");
    bk_key(frame, 0x0e, '\b', mode);
    bk_pump();
    static const WPARAM seq[] = {'a', 'b', 8};
    bk_chars_are(seq, 3, bk_mode_name[mode]);
    bk_text(edit, "a", bk_mode_name[mode]);
  }
  /* The control-character class, as Windows TranslateMessage types it. */
  for (UINT mode = BK_KERNEL; mode <= BK_NONE; mode++) {
    bk_reset();
    bk_key(frame, 0x0f, '\t', mode);               /* Tab 0x09 */
    bk_chord(frame, 0x2a, 0x0f, '\t', mode);       /* Shift+Tab 0x09 */
    bk_chord(frame, 0x1d, 0x0f, '\t', mode);       /* Ctrl+Tab: none */
    bk_key(frame, 0x1c, '\r', mode);               /* Enter 0x0d */
    bk_key(frame, 0x11c, 0, mode);                 /* keypad Enter 0x0d */
    bk_chord(frame, 0x1d, 0x1c, '\r', mode);       /* Ctrl+Enter 0x0a */
    bk_key(frame, 0x01, 0, mode);                  /* Esc 0x1b */
    bk_chord(frame, 0x2a, 0x01, 0, mode);          /* Shift+Esc 0x1b */
    bk_chord(frame, 0x1d, 0x0e, '\b', mode);       /* Ctrl+Backspace 0x7f */
    bk_chord(frame, 0x1d, 0x146, 0, mode);         /* Ctrl+Break 0x03 */
    bk_pump();
    static const WPARAM seq[] = {9, 9, 13, 13, 10, 0x1b, 0x1b, 0x7f, 3};
    bk_chars_are(seq, 9, bk_mode_name[mode]);
  }
  /* Ctrl+letters 0x01..0x1a (the TEXT is the letter, as the desktop sends
   * it), Ctrl+[ 0x1b, Ctrl+Shift+6 0x1e, Ctrl+Shift+- 0x1f, Ctrl+1 none,
   * Ctrl+Space a space. */
  uintptr_t layout = ActivateKeyboardLayout(0x04090409u, 0); /* the kbdus.c rows */
  CHECK(layout);
  bk_pump();
  bk_reset();
  bk_edge(frame, 0x1d, 1);
  for (char c = 'a'; c <= 'z'; c++) bk_key(frame, bk_scan(c), (unsigned char)c, BK_KERNEL);
  bk_key(frame, 0x1a, '[', BK_KERNEL);
  bk_key(frame, 0x02, '1', BK_KERNEL);
  bk_key(frame, 0x39, ' ', BK_KERNEL);
  bk_edge(frame, 0x2a, 1);
  bk_key(frame, 0x07, '6', BK_KERNEL);
  bk_key(frame, 0x0c, '-', BK_KERNEL);
  bk_edge(frame, 0x2a, 0);
  bk_edge(frame, 0x1d, 0);
  bk_pump();
  {
    WPARAM seq[31];
    for (UINT i = 0; i < 26; i++) seq[i] = i + 1;
    seq[26] = 0x1b; seq[27] = ' '; seq[28] = 0x1e; seq[29] = 0x1f;
    bk_chars_are(seq, 30, "Ctrl chords");
  }
  /* Italian layout: Ctrl+letters are the same control characters; the è
   * key (US [) has no Ctrl character; AltGr+è still types [. */
  CHECK(ActivateKeyboardLayout(0x04100410u, 0));
  bk_pump();
  bk_reset();
  bk_chord(frame, 0x1d, 0x1e, 'a', BK_KERNEL);
  bk_chord(frame, 0x1d, 0x1a, '[', BK_KERNEL);
  bk_edge(frame, 0x138, 1);
  bk_key(frame, 0x1a, '[', BK_KERNEL);
  bk_edge(frame, 0x138, 0);
  bk_pump();
  {
    static const WPARAM seq[] = {1, '['};
    bk_chars_are(seq, 2, "Italian Ctrl/AltGr");
  }
  CHECK(ActivateKeyboardLayout(layout, 0));
  bk_pump();
  /* Ctrl+C in an edit copies (EDIT_WM_Char 0x03), it no longer types "c";
   * Ctrl+Z undoes. */
  SetWindowTextA(edit, "xy");
  SendMessageA(edit, EM_SETSEL, 0, -1);
  bk_chord(frame, 0x1d, 0x2e, 'c', BK_KERNEL);
  bk_pump();
  bk_text(edit, "xy", "Ctrl+C");
  /* Alt+Backspace is WM_SYSCHAR 8 (the edit's undo chord). */
  bk_reset();
  bk_chord(frame, 0x38, 0x0e, '\b', BK_KERNEL);
  bk_pump();
  CHECK(bk_sys_count == 1 && bk_sys[0] == 8 && !bk_char_count && !bk_dead_count);
  /* The keypad (no TEXT ever): digits with NumLock, the operators always,
   * nothing with NumLock off, with Ctrl or with Alt (Alt+keypad codes are
   * the desktop's). A CD key typed on the keypad. */
  SetWindowTextA(edit, "");
  bk_numlock(frame, 1);
  bk_reset();
  static const UINT pad[] = {0x52, 0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0x48, 0x49, 0x53, 0x37, 0x4e, 0x4a, 0x135};
  for (UINT i = 0; i < sizeof(pad) / sizeof(pad[0]); i++) bk_key(frame, pad[i], 0, BK_NONE);
  bk_chord(frame, 0x1d, 0x4f, 0, BK_NONE);
  bk_pump();
  {
    static const WPARAM seq[] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '.', '*', '+', '-', '/'};
    bk_chars_are(seq, 15, "keypad");
  }
  bk_text(edit, "0123456789.*+-/", "keypad");
  bk_numlock(frame, 0);
  bk_reset();
  bk_key(frame, 0x4f, 0, BK_NONE);   /* End */
  bk_key(frame, 0x37, 0, BK_NONE);   /* keypad * still types */
  bk_pump();
  {
    static const WPARAM seq[] = {'*'};
    bk_chars_are(seq, 1, "keypad, NumLock off");
  }
  /* Typing goes on after many keys nobody translates (a game, or the
   * dialog manager's Tab/Enter/Esc): their pending text is dropped. */
  for (UINT k = 0; k < 80; k++) bk_key(frame, 0x0e, '\b', BK_KERNEL);
  discard();   /* retrieves the keys without TranslateMessage */
  SetWindowTextA(edit, "");
  bk_type(frame, "ok");
  bk_key(frame, 0x0e, '\b', BK_KERNEL);
  bk_pump();
  bk_text(edit, "o", "after 80 untranslated keys");
  CHECK(u32_thread()->text_count <= 1);
  SetWindowLongA(edit, -4, (LONG)(uintptr_t)bk_edit_proc);
  CHECK(DestroyWindow(frame));
  discard();
}
/* The StarCraft "codice CD" dialog shape: a modal dialog with the owner's
 * name, three CD-key edits (subclassed, as installers do), OK; the user
 * types, corrects with Backspace, moves with Tab and confirms with Enter,
 * through DialogBox's IsDialogMessage loop. */
static HWND bk_dialog;
static char bk_name[32], bk_key1[32], bk_key2[32];
static UINT bk_dialog_mode;
/* The user types the next field once Tab has moved the focus there (the
 * keys of one batch are addressed to the focus of their arrival). */
static HWND bk_key1_h, bk_key2_h;
static UINT bk_step;
static intptr_t W32API bk_focus_hook(int code, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (code != 9 /* HCBT_SETFOCUS */ || !bk_dialog) return 0;
  if (bk_step == 0 && (HWND)wp == bk_key1_h) {
    bk_step = 1;
    bk_type(bk_dialog, "12");
    bk_key(bk_dialog, 0x0e, '\b', bk_dialog_mode);
    bk_type(bk_dialog, "34");
    bk_key(bk_dialog, 0x0f, '\t', bk_dialog_mode);
  } else if (bk_step == 1 && (HWND)wp == bk_key2_h) {
    bk_step = 2;
    bk_type(bk_dialog, "9");
    bk_key(bk_dialog, 0x0e, '\b', bk_dialog_mode);
    bk_key(bk_dialog, 0x0e, '\b', bk_dialog_mode);   /* on an empty field: nothing */
    bk_type(bk_dialog, "56");
    bk_key(bk_dialog, 0x1c, '\r', bk_dialog_mode);
  }
  return 0;
}
static intptr_t W32API bk_dialog_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_INITDIALOG) {
    bk_dialog = h;
    HWND name = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP, 10, 10, 150, 20, h, (HMENU)101, 0, 0);
    HWND key1 = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_NUMBER, 10, 40, 60, 20, h, (HMENU)102, 0, 0);
    HWND key2 = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_NUMBER, 80, 40, 60, 20, h, (HMENU)103, 0, 0);
    HWND ok = CreateWindowExA(0, "BUTTON", "&OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 10, 70, 60, 20, h, (HMENU)IDOK, 0, 0);
    CHECK(name && key1 && key2 && ok);
    bk_edit_proc = (WNDPROC)(uintptr_t)SetWindowLongA(key1, -4, (LONG)(uintptr_t)bk_subclass);
    SetWindowLongA(key2, -4, (LONG)(uintptr_t)bk_subclass);
    SetFocus(name);
    UINT gain[2] = {1, 1};
    event(u32_window(h), DESK_V3_ACTIVATE, gain, 2);
    bk_key1_h = key1; bk_key2_h = key2; bk_step = 0;
    bk_type(h, "jo");
    bk_key(h, 0x0e, '\b', bk_dialog_mode);
    bk_type(h, "e");
    bk_key(h, 0x0f, '\t', bk_dialog_mode);
    return 0;
  }
  if (m == WM_COMMAND && (wp & 0xffff) == IDOK) {
    GetDlgItemTextA(h, 101, bk_name, sizeof(bk_name));
    GetDlgItemTextA(h, 102, bk_key1, sizeof(bk_key1));
    GetDlgItemTextA(h, 103, bk_key2, sizeof(bk_key2));
    EndDialog(h, IDOK);
    return 1;
  }
  if (m == WM_COMMAND && (wp & 0xffff) == IDCANCEL) {
    EndDialog(h, IDCANCEL);
    return 1;
  }
  return 0;
}
static void bk_dialog_cases(void) {
  static const struct { DLGTEMPLATE t; uint16_t menu, klass, title; } cdkey_t = {
      .t = {.style = WS_POPUP | WS_CAPTION | WS_VISIBLE | DS_MODALFRAME | WS_SYSMENU, .x = 10, .y = 10, .cx = 200, .cy = 100}};
  for (UINT mode = BK_KERNEL; mode <= BK_NONE; mode++) {
    bk_dialog_mode = mode;
    bk_name[0] = bk_key1[0] = bk_key2[0] = 0;
    bk_reset();
    bk_dialog = 0;
    HANDLE hook = SetWindowsHookExA(5, bk_focus_hook, 0, u32_tid());
    CHECK(hook);
    intptr_t r = DialogBoxIndirectParamA(0, &cdkey_t.t, 0, bk_dialog_proc, 0);
    CHECK(UnhookWindowsHookEx(hook));
    CHECK(bk_step == 2);
    if (r != IDOK || strcmp(bk_name, "je") || strcmp(bk_key1, "134") || strcmp(bk_key2, "56"))
      fprintf(stderr, "fx-bksp dialog %s: r=%d name=\"%s\" key=\"%s\"-\"%s\"\n", bk_mode_name[mode], (int)r, bk_name, bk_key1, bk_key2);
    CHECK(r == IDOK && !strcmp(bk_name, "je") && !strcmp(bk_key1, "134") && !strcmp(bk_key2, "56"));
    /* The subclassed key fields saw 1 2 BS 3 4, then 9 BS BS 5 6. */
    static const WPARAM seq[] = {'1', '2', 8, '3', '4', '9', 8, 8, '5', '6'};
    bk_chars_are(seq, 10, bk_mode_name[mode]);
    CHECK(!IsWindow(bk_dialog));
  }
}
/* RichEdit 2.0 (InstallShield's licence and readme panes, WordPad):
 * WM_CHAR 8 erases. */
static void bk_richedit_case(void) {
  HWND frame = CreateWindowExA(0, "USER fixture", "Readme", WS_VISIBLE | WS_CAPTION, 20, 20, 320, 200, 0, 0, 0, 0);
  CHECK(frame);
  UINT gain[2] = {1, 1};
  event(u32_window(frame), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard();
  BOOL W32API CiukiRichEditRegister(void); /* riched20.dll's DllMain registration */
  CHECK(CiukiRichEditRegister());
  HWND rich = CreateWindowExA(0, "RichEdit20A", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 5, 5, 200, 60, frame, (HMENU)2, 0, 0);
  CHECK(rich);
  SetFocus(rich);
  for (UINT mode = BK_KERNEL; mode <= BK_NONE; mode++) {
    SetWindowTextA(rich, "");
    bk_type(frame, "ab");
    bk_key(frame, 0x0e, '\b', mode);
    bk_type(frame, "c");
    bk_pump();
    bk_text(rich, "ac", bk_mode_name[mode]);
  }
  CHECK(DestroyWindow(frame));
  discard();
}
/* fx-bksp round 2 (Codex review of a4742a343, 2026-11-23): the five
 * conformance defects and the SendInput gap, each against the Windows rule
 * (Microsoft PeekMessage, ToUnicodeEx; kbdus.c; Wine 10.0 win32u/input.c
 * kbd_tables_vkey_to_wchar). */
UINT W32API SendInput(UINT, const void *, int);
static WPARAM bk_all[32];
static UINT bk_all_count;
static UINT bk_all_message[32];
static WNDPROC bk_edit2_proc;
static intptr_t W32API bk_record(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if ((m == WM_CHAR || m == 0x103 /* WM_DEADCHAR */) && bk_all_count < 32) {
    bk_all_message[bk_all_count] = m;
    bk_all[bk_all_count++] = wp;
  }
  return CallWindowProcA(bk_edit2_proc, h, m, wp, lp);
}
/* Ctrl (and Shift) held around keys of the active layout, in one transport
 * shape; the characters the program's loop gets. */
static void bk_ctrl_keys(HWND top, BOOL shift, const UINT *scans, UINT n, UINT mode) {
  bk_edge(top, 0x1d, 1);
  if (shift) bk_edge(top, 0x2a, 1);
  for (UINT i = 0; i < n; i++) bk_key(top, scans[i], 'x', mode);
  if (shift) bk_edge(top, 0x2a, 0);
  bk_edge(top, 0x1d, 0);
}
/* A round-2 expectation: a failure names its review finding and the run
 * goes on, so one run shows every finding that fails; the case fails at
 * its end. */
static UINT bk_failures;
#define BK_EXPECT(finding, cond)                                                              \
  do {                                                                                        \
    if (!(cond)) {                                                                            \
      fprintf(stderr, "fx-bksp round 2 finding %d FAILED line %d: %s\n", finding, __LINE__, #cond); \
      bk_failures++;                                                                          \
    }                                                                                         \
  } while (0)
static void bk_text_r2(int finding, HWND edit, const char *expect, const char *what) {
  char text[64] = "";
  GetWindowTextA(edit, text, sizeof(text));
  if (strcmp(text, expect)) {
    /* bytes as hex: the harness reads the output as UTF-8 */
    fprintf(stderr, "fx-bksp round 2 finding %d %s:", finding, what);
    for (const char *c = text; *c; c++) fprintf(stderr, " %02x", (unsigned char)*c);
    fprintf(stderr, ", expected");
    for (const char *c = expect; *c; c++) fprintf(stderr, " %02x", (unsigned char)*c);
    fprintf(stderr, "\n");
  }
  BK_EXPECT(finding, !strcmp(text, expect));
}
static void bk_round2_cases(void) {
  HWND frame = CreateWindowExA(0, "USER fixture", "Setup", WS_VISIBLE | WS_CAPTION, 20, 20, 320, 200, 0, 0, 0, 0);
  CHECK(frame);
  UINT gain[2] = {1, 1};
  event(u32_window(frame), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard();
  HWND e1 = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, 5, 5, 200, 20, frame, (HMENU)1, 0, 0);
  HWND e2 = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, 5, 30, 200, 20, frame, (HMENU)2, 0, 0);
  CHECK(e1 && e2);
  MSG msg;
  /* 1. A filtered PeekMessage translates a later key (B, for e2) while an
   * earlier one (A, for e1) is still unread: A keeps its character. */
  {
    SetWindowTextA(e1, ""); SetWindowTextA(e2, "");
    SetFocus(e1);
    bk_key(frame, bk_scan('a'), 'a', BK_KERNEL);
    u32_pump();   /* A is queued for e1 */
    SetFocus(e2);
    bk_key(frame, bk_scan('b'), 'b', BK_KERNEL);
    u32_pump();
    CHECK(PeekMessageA(&msg, e2, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE) && msg.wParam == 'B');
    BK_EXPECT(1, TranslateMessage(&msg));
    DispatchMessageA(&msg);
    bk_pump();
    bk_text_r2(1, e1, "a", "filtered retrieval, earlier key");
    bk_text_r2(1, e2, "b", "filtered retrieval, later key");
  }
  /* 4. Two Backspace presses of one millisecond (same hwnd, time and
   * lParam): translating the first posts one WM_CHAR 8 and leaves the
   * second key's character to the second key, so a loop that does not
   * translate the second erases one character. */
  bk_edit2_proc = (WNDPROC)(uintptr_t)SetWindowLongA(e1, -4, (LONG)(uintptr_t)bk_record);
  CHECK(bk_edit2_proc);
  SetFocus(e1);
  for (UINT mode = BK_KERNEL; mode <= BK_NONE; mode++) {
    SetWindowTextA(e1, "abc");
    SendMessageA(e1, EM_SETSEL, 3, 3);
    bk_all_count = 0;
    bk_key(frame, 0x0e, '\b', mode);
    bk_key(frame, 0x0e, '\b', mode);
    u32_pump();
    MSG downs[2];
    UINT n = 0;
    while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_KEYDOWN && n < 2) {
        downs[n] = msg;
        if (!n) CHECK(TranslateMessage(&msg));
        n++;
      }
      DispatchMessageA(&msg);
    }
    CHECK(n == 2 && downs[0].time == downs[1].time && downs[0].lParam == downs[1].lParam &&
          downs[0].hwnd == downs[1].hwnd);
    if (bk_all_count != 1) fprintf(stderr, "fx-bksp same-ms Backspace %s: %u WM_CHAR\n", bk_mode_name[mode], bk_all_count);
    BK_EXPECT(4, bk_all_count == 1 && bk_all[0] == 8 && bk_all_message[0] == WM_CHAR);
    bk_text_r2(4, e1, "ab", "same-ms Backspace, second untranslated");
    /* Both translated: one character each, in order. */
    bk_all_count = 0;
    bk_key(frame, 0x0e, '\b', mode);
    bk_key(frame, 0x0e, '\b', mode);
    u32_pump();
    n = 0;
    while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_KEYDOWN) {
        UINT before = bk_all_count;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
        MSG c;
        while (PeekMessageA(&c, 0, WM_CHAR, WM_CHAR, PM_REMOVE)) DispatchMessageA(&c);
        BK_EXPECT(4, bk_all_count == before + 1);   /* exactly this key's character */
        n++;
        continue;
      }
      DispatchMessageA(&msg);
    }
    BK_EXPECT(4, n == 2 && bk_all_count == 2);
    bk_text_r2(4, e1, "", "same-ms Backspace, both translated");
  }
  /* 2. Italian layout: a Ctrl chord takes the US CONTROL column of the
   * key's virtual key (Wine kbd_tables_vkey_to_wchar): ù (VK_OEM_5) 0x1c,
   * \ (VK_OEM_2) none, ' (VK_OEM_4) 0x1b, ì (VK_OEM_6) 0x1d, < (VK_OEM_102)
   * 0x1c, è (VK_OEM_1) none, Ctrl+Shift+- (VK_OEM_MINUS) 0x1f, Ctrl+Shift+6
   * 0x1e, whatever TEXT the transport sends. */
  uintptr_t original = ActivateKeyboardLayout(0x04100410u, 0);
  CHECK(original);
  uintptr_t it = GetKeyboardLayout(0);
  bk_pump();
  for (UINT mode = BK_KERNEL; mode <= BK_NONE; mode++) {
    bk_all_count = 0;
    static const UINT plain[] = {0x2b, 0x29, 0x0c, 0x0d, 0x56, 0x1a};
    static const UINT shifted[] = {0x35, 0x07};
    bk_ctrl_keys(frame, 0, plain, 6, mode);
    bk_ctrl_keys(frame, 1, shifted, 2, mode);
    bk_pump();
    static const WPARAM expect[] = {0x1c, 0x1b, 0x1d, 0x1c, 0x1f, 0x1e};
    BOOL same = bk_all_count == 6;
    for (UINT i = 0; same && i < 6; i++) same = bk_all[i] == expect[i] && bk_all_message[i] == WM_CHAR;
    if (!same) {
      fprintf(stderr, "fx-bksp Italian Ctrl %s:", bk_mode_name[mode]);
      for (UINT i = 0; i < bk_all_count; i++) fprintf(stderr, " %02x", (unsigned)bk_all[i]);
      fprintf(stderr, "\n");
    }
    BK_EXPECT(2, same);
  }
  {
    uint8_t keys[256] = {0};
    WCHAR out[2] = {0};
    keys[17] = keys[162] = 0x80;
    BK_EXPECT(2, ToUnicodeEx(0xdc, 0x2b, keys, out, 2, 0, it) == 1 && out[0] == 0x1c);   /* ù */
    BK_EXPECT(2, ToUnicodeEx(0xbf, 0x29, keys, out, 2, 0, it) == 0);                     /* \ */
    BK_EXPECT(2, ToUnicodeEx(0xdb, 0x0c, keys, out, 2, 0, it) == 1 && out[0] == 0x1b);   /* ' */
    BK_EXPECT(2, ToUnicodeEx(0xba, 0x1a, keys, out, 2, 0, it) == 0);                     /* è */
    keys[16] = keys[160] = 0x80;
    BK_EXPECT(2, ToUnicodeEx(0xbd, 0x35, keys, out, 2, 0, it) == 1 && out[0] == 0x1f);
    BK_EXPECT(2, ToUnicodeEx('6', 0x07, keys, out, 2, 0, it) == 1 && out[0] == 0x1e);
  }
  /* 5. A keypad character meets a pending dead key as any character does:
   * dead ^ (Shift+ì), keypad 1, a gives WM_DEADCHAR ^, then ^ 1 a, as
   * ToUnicodeEx composes the same keys. */
  bk_numlock(frame, 1);
  {
    SetWindowTextA(e1, "");
    bk_all_count = 0;
    bk_chord(frame, 0x2a, 0x0d, '^', BK_KERNEL);
    bk_key(frame, 0x4f, 0, BK_NONE);   /* keypad 1: never a TEXT */
    bk_key(frame, bk_scan('a'), 'a', BK_KERNEL);
    bk_pump();
    static const UINT messages[] = {0x103, WM_CHAR, WM_CHAR, WM_CHAR};
    static const WPARAM chars[] = {'^', '^', '1', 'a'};
    BOOL same = bk_all_count == 4;
    for (UINT i = 0; same && i < 4; i++) same = bk_all[i] == chars[i] && bk_all_message[i] == messages[i];
    if (!same) {
      fprintf(stderr, "fx-bksp dead key + keypad:");
      for (UINT i = 0; i < bk_all_count; i++) fprintf(stderr, " %03x:%02x", bk_all_message[i], (unsigned)bk_all[i]);
      fprintf(stderr, "\n");
    }
    BK_EXPECT(5, same);
    bk_text_r2(5, e1, "^1a", "dead key + keypad");
  }
  {
    uint8_t keys[256] = {0};
    WCHAR out[2] = {0};
    keys[16] = keys[160] = 0x80;
    BK_EXPECT(5, ToUnicodeEx(0xdd, 0x0d, keys, out, 2, 0, it) == -1 && out[0] == '^');
    keys[16] = keys[160] = 0;
    keys[0x90] = 1;
    BK_EXPECT(5, ToUnicodeEx(0x61, 0x4f, keys, out, 2, 0, it) == 2 && out[0] == '^' && out[1] == '1');
    BK_EXPECT(5, ToUnicodeEx('A', 0x1e, keys, out, 2, 0, it) == 1 && out[0] == 'a');
  }
  CHECK(ActivateKeyboardLayout(0x04090409u, 0));   /* the kbdus.c rows */
  bk_pump();
  /* 3. Shift+Ctrl is modification 3: only '2', '6' and VK_OEM_MINUS have
   * a character there (kbdus.c aVkToWch4); Backspace, Enter, Space and
   * [ make none; letters stay 0x01..0x1a (Wine). */
  for (UINT mode = BK_KERNEL; mode <= BK_NONE; mode++) {
    bk_all_count = 0;
    static const UINT keys3[] = {0x0e, 0x1c, 0x39, 0x1a, 0x1e, 0x03, 0x07, 0x0c};
    bk_ctrl_keys(frame, 1, keys3, 8, mode);
    bk_pump();
    static const WPARAM expect[] = {0x01, 0x00, 0x1e, 0x1f};
    BOOL same = bk_all_count == 4;
    for (UINT i = 0; same && i < 4; i++) same = bk_all[i] == expect[i] && bk_all_message[i] == WM_CHAR;
    if (!same) {
      fprintf(stderr, "fx-bksp Ctrl+Shift %s:", bk_mode_name[mode]);
      for (UINT i = 0; i < bk_all_count; i++) fprintf(stderr, " %02x", (unsigned)bk_all[i]);
      fprintf(stderr, "\n");
    }
    BK_EXPECT(3, same);
  }
  {
    uint8_t keys[256] = {0};
    WCHAR out[2] = {0};
    uintptr_t hkl = GetKeyboardLayout(0);
    keys[17] = keys[162] = keys[16] = keys[160] = 0x80;
    BK_EXPECT(3, ToUnicodeEx(0x08, 0x0e, keys, out, 2, 0, hkl) == 0);
    BK_EXPECT(3, ToUnicodeEx(0x0d, 0x1c, keys, out, 2, 0, hkl) == 0);
    BK_EXPECT(3, ToUnicodeEx(0x20, 0x39, keys, out, 2, 0, hkl) == 0);
    BK_EXPECT(3, ToUnicodeEx('A', 0x1e, keys, out, 2, 0, hkl) == 1 && out[0] == 1);
    BK_EXPECT(3, ToUnicodeEx('2', 0x03, keys, out, 2, 0, hkl) == 1 && out[0] == 0);
    keys[16] = keys[160] = 0;
    BK_EXPECT(3, ToUnicodeEx(0x08, 0x0e, keys, out, 2, 0, hkl) == 1 && out[0] == 0x7f);
    BK_EXPECT(3, ToUnicodeEx(0x0d, 0x1c, keys, out, 2, 0, hkl) == 1 && out[0] == '\n');
    BK_EXPECT(3, ToUnicodeEx(0x20, 0x39, keys, out, 2, 0, hkl) == 1 && out[0] == ' ');
    BK_EXPECT(3, ToUnicodeEx('2', 0x03, keys, out, 2, 0, hkl) == 0);
  }
  /* 6. After more than 64 keys retrieved untranslated (a game, the dialog
   * manager), SendInput KEYEVENTF_UNICODE still types: no error 1816. */
  for (UINT k = 0; k < 80; k++) bk_key(frame, 0x0e, '\b', BK_KERNEL);
  discard();
  SetWindowTextA(e1, "");
  uint8_t inputs[2 * 28] = {0};
  w32_put32(inputs, 1); w32_put16(inputs + 6, 0xe9); w32_put32(inputs + 8, 4 /* UNICODE */);
  w32_put32(inputs + 28, 1); w32_put16(inputs + 34, 0xe9); w32_put32(inputs + 36, 6 /* UNICODE | KEYUP */);
  for (UINT k = 0; k < 3; k++) {
    SetLastError(0);
    UINT sent = SendInput(2, inputs, 28);
    if (sent != 2) fprintf(stderr, "fx-bksp SendInput Unicode: error %u\n", (unsigned)GetLastError());
    BK_EXPECT(6, sent == 2);
  }
  bk_pump();
  bk_text_r2(6, e1, "\xe9\xe9\xe9", "SendInput Unicode after 80 untranslated keys");
  SetWindowLongA(e1, -4, (LONG)(uintptr_t)bk_edit2_proc);
  CHECK(ActivateKeyboardLayout(original, 0));
  bk_pump();
  CHECK(DestroyWindow(frame));
  discard();
  CHECK(!bk_failures);
  puts("PASS fx-bksp round 2: filtered retrieval keeps unread text, same-ms keys paired by sequence, "
       "Italian Ctrl by virtual key, Shift+Ctrl modification 3, keypad through dead keys, SendInput Unicode after 64 stale keys");
}
static void cxkeys_filtered_text(HWND frame, HWND a, HWND b) {
  MSG msg;
  UINT failures = bk_failures;
  SetFocus(a); bk_key(frame, bk_scan('a'), 'a', BK_KERNEL); u32_pump();
  SetFocus(b);
  for (UINT i = 0; i < 32; i++) bk_key(frame, bk_scan('b'), 'b', BK_KERNEL);
  u32_pump();
  CHECK(PeekMessageA(&msg, b, WM_KEYDOWN, WM_KEYDOWN, PM_NOREMOVE));
  CHECK(PeekMessageA(&msg, b, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE));
  CHECK(TranslateMessage(&msg));
  CHECK(PeekMessageA(&msg, a, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE));
  CHECK(TranslateMessage(&msg));
  while (PeekMessageA(&msg, a, WM_CHAR, WM_CHAR, PM_REMOVE)) DispatchMessageA(&msg);
  bk_text_r2(4, a, "a", "fx-cxkeys unread text beyond key log");
  discard(); u32_clear_input();
  if (bk_failures == failures) puts("PASS fx-cxkeys finding 4: filtered retrieval preserves unread text beyond 32 keys");
}
static int32_t (*cxkeys_forward)(void *, DWORD);
static int32_t cxkeys_refuse_key(void *record, DWORD bytes) {
  struct ciuki_w32_header *h = record;
  if (h->operation == W32_MESSAGE) {
    struct ciuki_w32_message_args *a = record;
    if (a->action == W32_MSG_POST && a->message.message == WM_KEYDOWN) {
      a->error = 1816;
      return 0;
    }
  }
  return cxkeys_forward(record, bytes);
}
static void cxkeys_unicode_text(HWND frame, HWND a) {
  MSG msg;
  UINT failures = bk_failures;
  /* Each accepted packet must yield its own character, including beyond
   * both former fixed limits. Distinct letters also check order/pairing. */
  SetFocus(a); SetWindowTextA(a, "");
  uint8_t packet[28] = {0};
  w32_put32(packet, 1); w32_put32(packet + 8, 4 /* UNICODE */);
  char expected[130];
  for (UINT i = 0; i < 129; i++) {
    expected[i] = (char)('a' + i % 26);
    w32_put16(packet + 6, (uint16_t)expected[i]);
    CHECK(SendInput(1, packet, 28) == 1);
  }
  expected[129] = 0;
  UINT count = 0;
  while (PeekMessageA(&msg, a, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE)) {
    CHECK(msg.wParam == 0xe7); CHECK(TranslateMessage(&msg)); count++;
  }
  CHECK(count == 129);
  char actual[130] = {0};
  count = 0;
  while (PeekMessageA(&msg, a, WM_CHAR, WM_CHAR, PM_REMOVE)) {
    if (count < 129) actual[count] = (char)msg.wParam;
    count++;
  }
  if (count != 129 || strcmp(actual, expected)) fprintf(stderr,"fx-cxkeys Unicode: %u characters, expected 129 in order\n",count);
  BK_EXPECT(5, count == 129 && !strcmp(actual, expected));
  /* Refused storage must not publish a packet; previously accepted text
   * must survive a failed growth, including the second text allocation. */
  for (UINT fail = 1; fail <= 3; fail++) {
    u32_clear_input();
    unsigned before = allocations;
    heap_fail_after = fail;
    SetLastError(0);
    CHECK(!SendInput(1, packet, 28) && GetLastError() == 8);
    CHECK(!heap_fail_after);
    CHECK(!PeekMessageA(&msg, a, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE));
    u32_clear_input();
    CHECK(allocations == before);
  }
  for (UINT i = 0; i < 32; i++) CHECK(SendInput(1, packet, 28) == 1);
  heap_fail_after = 1;
  CHECK(!SendInput(1, packet, 28));
  CHECK(!heap_fail_after);
  count = 0;
  while (PeekMessageA(&msg, a, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE)) {
    CHECK(TranslateMessage(&msg)); count++;
  }
  CHECK(count == 32);
  count = 0;
  while (PeekMessageA(&msg, a, WM_CHAR, WM_CHAR, PM_REMOVE)) {
    CHECK(msg.wParam == packet[6]); count++;
  }
  CHECK(count == 32);
  /* Rejected physical keydowns must not strand dynamic records either. */
  u32_clear_input();
  cxkeys_forward = u32_backend.call;
  u32_backend.call = cxkeys_refuse_key;
  struct ciuki_input_event down = {.type=CIUKI_INPUT_KEY,.code=0x0e,.value=1};
  for (UINT i=0;i<80;i++) u32_input(u32_window(frame), &down);
  u32_backend.call = cxkeys_forward;
  CHECK(!u32_thread()->key_log_count && !u32_thread()->text_count);
  CHECK(!PeekMessageA(&msg, a, WM_KEYDOWN, WM_KEYDOWN, PM_REMOVE));
  if (bk_failures == failures) puts("PASS fx-cxkeys finding 5: 129 accepted Unicode packets retain all characters; allocation failures preserve prior input");
}
static void cxkeys_unread_text(void) {
  HWND frame = CreateWindowExA(0, "USER fixture", "Input", WS_VISIBLE | WS_CAPTION, 20, 20, 320, 200, 0, 0, 0, 0);
  CHECK(frame);
  UINT gain[2] = {1, 1};
  event(u32_window(frame), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard(); u32_clear_input();
  HWND a = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 5, 5, 250, 20, frame, 0, 0, 0);
  HWND b = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 5, 30, 250, 20, frame, 0, 0, 0);
  CHECK(a && b);
  UINT failures = bk_failures;
  cxkeys_filtered_text(frame, a, b);
  cxkeys_unicode_text(frame, a);
  CHECK(DestroyWindow(frame)); discard(); u32_clear_input();
  CHECK(bk_failures == failures);
}
static void test_bksp(void) {
  cxkeys_unread_text();
  bk_window_cases();
  bk_dialog_cases();
  bk_richedit_case();
  bk_round2_cases();
  puts("PASS fx-bksp Backspace/Tab/Enter/Esc/Ctrl/keypad WM_CHAR: plain, subclassed and RichEdit edits, "
       "CD-key dialog through IsDialogMessage, kernel TEXT / TEXT 0 / no TEXT");
}
