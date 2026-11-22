/* fx-t23logs: trial boot 58 (upd12n, away from the lab), Half-Life's
 * launcher. Its Ok/Cancel prompts are modeless dialogs (the [win32] ui
 * records say api=CreateDialog, created with no owner: "create ... class=
 * #32770 parent=0") that the launcher runs in its own message loop. Alt+F4
 * on the prompt reached it as the desktop's close request: WM_SYSCOMMAND
 * SC_CLOSE -> DefDlgProc WM_CLOSE -> posted IDCANCEL -> the program's
 * EndDialog(2) ("ui ... result=2"). The prompt was never destroyed (the
 * launcher's loop was busy) and USER hid only DialogBox dialogs, so it
 * stayed on the screen with the keyboard: the next two Alt+F4 went to the
 * same window (hwnd 29823 three times) and the third opened "This program
 * is not responding"; End Task killed the game.
 *
 * Windows ends every dialog box the same way, modal or modeless (Wine 10.0
 * dlls/user32/dialog.c EndDialog, "as done in Windows"): the owner is
 * enabled, the focus moves from a control to the dialog, SetWindowPos with
 * SWP_HIDEWINDOW hides it (the desktop learns it from the PLACE, state 2
 * hidden), the owner is activated, WM_NULL wakes the loop; DefDlgProc no
 * longer gives the focus back to a control (defdlg.c DEFDLG_RestoreFocus,
 * DF_END) nor changes the default button (DM_SETDEFID). */
static UINT t23_cancels, t23_oks;
static intptr_t W32API t23_prompt_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_INITDIALOG)
    return 1;
  if (m == WM_COMMAND && (wp & 0xffff) == IDCANCEL) {
    t23_cancels++;
    EndDialog(h, 2);   /* the launcher only ends it; its loop destroys it later */
    return 1;
  }
  if (m == WM_COMMAND && (wp & 0xffff) == IDOK) {
    t23_oks++;
    EndDialog(h, 1);
    return 1;
  }
  return 0;
}
/* An Ok/Cancel prompt: "&Ok" (IDOK, default) and "&Cancel" (IDCANCEL). */
static const DLGTEMPLATE *t23_prompt_template(void) {
  static uint16_t words[256];
  memset(words, 0, sizeof(words));
  unsigned at = 0;
  DLGTEMPLATE header = {.style = WS_POPUP | WS_CAPTION | WS_VISIBLE | DS_MODALFRAME, .cdit = 2,
                        .x = 10, .y = 10, .cx = 160, .cy = 60};
  memcpy(words, &header, 18);
  at = 9;
  words[at++] = 0;   /* no menu */
  words[at++] = 0;   /* default class */
  words[at++] = 0;   /* no title, as the launcher's prompts */
  static const char *const labels[2] = {"&Ok", "&Cancel"};
  for (unsigned i = 0; i < 2; i++) {
    if (at & 1)
      at++;
    DLGITEMTEMPLATE item = {.style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (i ? BS_PUSHBUTTON : BS_DEFPUSHBUTTON),
                            .x = (int16_t)(20 + 70 * i), .y = 36, .cx = 50, .cy = 14,
                            .id = (uint16_t)(i ? IDCANCEL : IDOK)};
    memcpy(words + at, &item, 18);
    at += 9;
    words[at++] = 0xffff;
    words[at++] = 0x0080;   /* BUTTON */
    for (const char *p = labels[i]; *p; p++)
      words[at++] = (uint16_t)*p;
    words[at++] = 0;
    words[at++] = 0;        /* no creation data */
  }
  CHECK(at < sizeof(words) / sizeof(words[0]));
  return (const DLGTEMPLATE *)words;
}
/* PLACE packets of WIRE with the given state (0 normal, 2 hidden). */
static UINT t23_places(UINT from, UINT wire, UINT state) {
  UINT n = 0;
  for (UINT i = from; i < outgoing_count; i++)
    if (outgoing[i].data[0] == 3 && outgoing[i].data[1] == DESK_V3_PLACE &&
        desk_get32(outgoing[i].data + 8) == wire && desk_get32(outgoing[i].data + 36) == state)
      n++;
  return n;
}
/* The launcher's own loop: IsDialogMessage on the prompt, then dispatch. */
static void t23_pump(HWND prompt) {
  MSG msg;
  for (UINT i = 0; i < 100 && PeekMessageA(&msg, 0, 0, 0, PM_REMOVE); i++)
    if (!IsWindow(prompt) || !IsDialogMessageA(prompt, &msg)) {
      TranslateMessage(&msg);
      DispatchMessageA(&msg);
    }
}
static void test_t23logs_modeless_end(void) {
  const DLGTEMPLATE *tpl = t23_prompt_template();
  HWND shell = CreateWindowExA(0, "USER fixture", "Half-Life", WS_VISIBLE | WS_CAPTION, 0, 0, 320, 240, 0, 0, 0, 0);
  CHECK(shell);
  ValidateRect(shell, 0);
  /* 1. The unowned prompt ended through the desktop's close request. */
  t23_cancels = t23_oks = 0;
  HWND prompt = CreateDialogIndirectParamA(0, tpl, 0, t23_prompt_proc, 0);
  CHECK(prompt && IsWindowVisible(prompt));
  HWND ok = GetDlgItem(prompt, IDOK), cancel = GetDlgItem(prompt, IDCANCEL);
  CHECK(ok && cancel);
  SetFocus(ok);
  t23_pump(prompt);
  struct u32_window *pw = u32_window(prompt);
  CHECK(pw && pw->wire);
  UINT wire = pw->wire, before = outgoing_count;
  event(pw, DESK_CLOSE_REQUEST, 0, 0);
  t23_pump(prompt);
  printf("TRACE fx-t23logs unowned prompt after Alt+F4: cancels=%u exists=%d visible=%d hidden_places=%u acks=%u\n",
         t23_cancels, IsWindow(prompt), IsWindowVisible(prompt), t23_places(before, wire, 2), close_acks(before, wire));
  CHECK(t23_cancels == 1 && !t23_oks);
  CHECK(IsWindow(prompt));                    /* the program has not destroyed it */
  CHECK(!IsWindowVisible(prompt));            /* but it is off the screen, as on Windows */
  CHECK(t23_places(before, wire, 2) == 1);    /* the desktop is told: its focus moves on */
  HWND focus = GetFocus();
  CHECK(focus != ok && focus != cancel);      /* no control of the ended prompt keeps the keyboard */
  /* DefDlgProc never gives the focus back to a control of an ended dialog
   * (DF_END), nor changes its default button. */
  SendMessageA(prompt, WM_SETFOCUS, 0, 0);
  focus = GetFocus();
  CHECK(focus != ok && focus != cancel);
  CHECK((SendMessageA(prompt, DM_GETDEFID, 0, 0) & 0xffff) == IDOK);
  SendMessageA(prompt, DM_SETDEFID, IDCANCEL, 0);
  CHECK((SendMessageA(prompt, DM_GETDEFID, 0, 0) & 0xffff) == IDOK);
  /* A second EndDialog (the launcher's IDOK path) keeps it hidden and sends no second PLACE. */
  before = outgoing_count;
  CHECK(EndDialog(prompt, 1));
  t23_pump(prompt);
  CHECK(!IsWindowVisible(prompt) && !t23_places(before, wire, 0));
  CHECK(DestroyWindow(prompt));
  /* 2. An owned modeless prompt: the owner, disabled by the program for the
   * prompt, is enabled again by EndDialog (Wine: GWLP_HWNDPARENT). */
  prompt = CreateDialogIndirectParamA(0, tpl, shell, t23_prompt_proc, 0);
  CHECK(prompt && IsWindowVisible(prompt));
  EnableWindow(shell, 0);
  CHECK(!IsWindowEnabled(shell));
  pw = u32_window(prompt);
  wire = pw->wire;
  before = outgoing_count;
  t23_cancels = 0;
  event(pw, DESK_CLOSE_REQUEST, 0, 0);
  t23_pump(prompt);
  CHECK(t23_cancels == 1 && IsWindow(prompt) && !IsWindowVisible(prompt));
  CHECK(IsWindowEnabled(shell) && t23_places(before, wire, 2) == 1);
  CHECK(DestroyWindow(prompt));
  CHECK(DestroyWindow(shell));
  puts("PASS fx-t23logs EndDialog: an ended modeless prompt (Half-Life's launcher) hides at once and tells the desktop, "
       "its controls lose the keyboard, DF_END keeps focus and default, an owned prompt re-enables its owner");
}
