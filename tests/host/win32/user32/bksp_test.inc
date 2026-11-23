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
static void test_bksp(void) {
  bk_window_cases();
  bk_dialog_cases();
  bk_richedit_case();
  puts("PASS fx-bksp Backspace/Tab/Enter/Esc/Ctrl/keypad WM_CHAR: plain, subclassed and RichEdit edits, "
       "CD-key dialog through IsDialogMessage, kernel TEXT / TEXT 0 / no TEXT");
}
