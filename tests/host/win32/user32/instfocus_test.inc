/* fx-instfocus (acc-installers inno2/inno3, 2026-11-20): an installer's first
 * MessageBox ("This will install Inno Setup. Do you wish to continue?") and
 * the Enter the user presses on it. Windows 98 / Wine 10.0 (dlls/user32
 * msgbox.c MSGBOX_OnInit, dialog.c DIALOG_CreateIndirect and
 * IsDialogMessageW, win32u/input.c set_active_window/set_focus_window): the
 * box is created by the dialog manager, becomes the active window of its
 * thread, its default button holds the keyboard focus, and a key the
 * desktop delivers to the box's top-level window reaches that button, so
 * Enter presses the default button and Esc presses Cancel only when the box
 * has one. Each case replays what the guest does: the box is created, the
 * desktop activates its top-level window (DESK_V3_ACTIVATE, as desk_focus
 * does when it names the window in its "[desktop] focus" record) and
 * delivers the keys addressed to that window (DESK_KEY + DESK_TEXT, as the
 * acceptance wizard's QMP "ret" arrives), and MessageBox returns.
 * The owners are the shapes of the installer engines' first boxes:
 *   none                    Inno Setup 2/3 loader, NSIS 2/3 (MB_OK errors),
 *                           Wise, IExpress prompts (MessageBox(NULL, ...));
 *   hidden owner            Delphi's TApplication window (Inno Setup 5,
 *                           InstallShield 5/6 setup.exe stubs);
 *   visible main window     InstallShield 3 / Wise / MSI UI frames;
 *   dialog with a DS_CONTROL page whose edit has the focus
 *                           NSIS 2/3 wizard (the box over its own window,
 *                           the focus returns to the page's edit). */
static HWND ifx_box;           /* the box, seen by HCBT_SETFOCUS on its default button */
static HWND ifx_focus_at_key;  /* GetFocus() when the desktop's Enter arrived */
static HWND ifx_active_at_key; /* GetActiveWindow() at that moment */
static UINT ifx_keys;          /* key-down records the hooks saw */
static int ifx_focus_id;       /* its control ID, while it exists */
static HWND ifx_focus_parent;  /* and its parent */
static UINT ifx_script;        /* 0: Enter; 1: Esc then Enter; 2: Esc */
static void ifx_key(HWND box, UINT scancode, UINT ch) {
  struct u32_window *w = u32_window(box);
  CHECK(w && w->wire);
  input_event(w, CIUKI_INPUT_KEY, scancode, 1);
  if (ch) input_event(w, CIUKI_INPUT_TEXT, ch, 0);
  input_event(w, CIUKI_INPUT_KEY, scancode, 0);
}
/* The box exists (with its desktop window) once WM_INITDIALOG moves the
 * focus to its default button: HCBT_SETFOCUS for a child of a #32770 that
 * has MessageBox's text label. The desktop then focuses that top-level
 * window (DESK_V3_ACTIVATE) and the user's keys follow. */
static HWND ifx_activated; /* HCBT_ACTIVATE saw the box */
static intptr_t W32API ifx_cbt(int code, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (code == 5 /* HCBT_ACTIVATE */ && ifx_box && (HWND)wp == ifx_box) ifx_activated = ifx_box;
  if (code == 9 /* HCBT_SETFOCUS */ && !ifx_box && wp) {
    HWND box = GetParent((HWND)wp);
    char klass[16] = "";
    if (box) GetClassNameA(box, klass, sizeof(klass));
    if (!strcmp(klass, "#32770") && GetDlgItem(box, 0xffff)) {   /* MessageBox's text label */
      ifx_box = box;
      UINT gain[2] = {1, 1};
      event(u32_window(ifx_box), DESK_V3_ACTIVATE, gain, 2);
      if (ifx_script >= 1) ifx_key(ifx_box, 1, 27);    /* Esc */
      if (ifx_script <= 1) ifx_key(ifx_box, 28, '\r'); /* Enter */
    }
  }
  return 0;
}
static intptr_t W32API ifx_keyboard(int code, WPARAM wp, LPARAM lp) {
  if (code == 0 && !(lp & 0x80000000) && (wp == 13 || wp == 27)) {
    ifx_keys++;
    if (wp == 13) {
      ifx_focus_at_key = GetFocus(); ifx_active_at_key = GetActiveWindow();
      ifx_focus_id = GetDlgCtrlID(ifx_focus_at_key); ifx_focus_parent = GetParent(ifx_focus_at_key);
    }
  }
  return 0;
}
/* One MessageBox under the hooks; returns its result. */
static int ifx_run(HWND owner, const char *text, UINT type, UINT script) {
  ifx_box = ifx_focus_at_key = ifx_active_at_key = ifx_activated = 0;
  ifx_keys = 0; ifx_script = script; ifx_focus_id = 0; ifx_focus_parent = 0;
  HANDLE cbt = SetWindowsHookExA(5, ifx_cbt, 0, u32_tid());
  HANDLE keyboard = SetWindowsHookExA(2, ifx_keyboard, 0, u32_tid());
  CHECK(cbt && keyboard);
  int result = MessageBoxA(owner, text, "Setup", type);
  CHECK(UnhookWindowsHookEx(cbt) && UnhookWindowsHookEx(keyboard));
  CHECK(ifx_box && !IsWindow(ifx_box) && ifx_activated == ifx_box);
  return result;
}
static intptr_t W32API ifx_page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)h; (void)wp; (void)lp;
  return m == WM_INITDIALOG ? 1 : 0;
}
static void test_instfocus(void) {
  /* 1. No owner (Inno Setup 2.0.19 / 3.0.x SetupLdr): MB_YESNO |
   * MB_ICONQUESTION; Enter presses Yes (IDYES). */
  int r = ifx_run(0, "This will install Inno Setup. Do you wish to continue?", MB_YESNO | MB_ICONQUESTION, 0);
  CHECK(r == IDYES);
  CHECK(ifx_active_at_key == ifx_box && ifx_focus_at_key && ifx_focus_parent == ifx_box);
  CHECK(ifx_focus_id == IDYES && ifx_keys == 1);
  /* MB_DEFBUTTON2: the focus and Enter are on No. */
  r = ifx_run(0, "Overwrite the existing file?", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2, 0);
  CHECK(r == IDNO && ifx_focus_id == IDNO);
  /* No Cancel button: Esc does nothing (IsDialogMessage sends IDCANCEL,
   * which MessageBox ignores), then Enter presses Yes. */
  r = ifx_run(0, "Continue?", MB_YESNO, 1);
  CHECK(r == IDYES && ifx_keys == 2);
  /* 2. Hidden owner (Delphi TApplication: WS_POPUP, never shown). */
  HWND app = CreateWindowExA(0, "USER fixture", "Setup", WS_POPUP | WS_CAPTION, 0, 0, 0, 0, 0, 0, 0, 0);
  CHECK(app && !IsWindowVisible(app));
  r = ifx_run(app, "Setup is preparing the installation.", MB_OKCANCEL | 0x40 /* MB_ICONINFORMATION */, 0);
  CHECK(r == IDOK && ifx_active_at_key == ifx_box && ifx_focus_id == IDOK);
  r = ifx_run(app, "Exit Setup?", MB_OKCANCEL | MB_ICONQUESTION, 2);
  CHECK(r == IDCANCEL);
  CHECK(IsWindowEnabled(app));
  CHECK(DestroyWindow(app));
  /* 3. Visible main window (InstallShield 3 / Wise / MSI frame): the owner
   * is disabled while the box runs, enabled and active again after. */
  HWND frame = CreateWindowExA(0, "USER fixture", "InstallShield Wizard", WS_VISIBLE | WS_CAPTION, 20, 20, 300, 200, 0, 0, 0, 0);
  CHECK(frame);
  UINT gain[2] = {1, 1};
  event(u32_window(frame), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard();
  CHECK(GetActiveWindow() == frame);
  r = ifx_run(frame, "The setup needs 12 MB of free disk space.", MB_OK | MB_ICONEXCLAMATION, 0);
  CHECK(r == IDOK && ifx_focus_id == IDOK && ifx_active_at_key == ifx_box);
  /* The box's desktop window closed while focused: the desktop focuses its
   * owner (desk_drop_client) and activates it. */
  event(u32_window(frame), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard();
  CHECK(IsWindowEnabled(frame) && GetActiveWindow() == frame);
  /* 4. NSIS 2/3: the wizard dialog with a DS_CONTROL child page whose edit
   * holds the focus; the box over it takes the keys, and the focus returns
   * to the edit when the wizard is active again (DefDlgProc WM_ACTIVATE
   * restores the saved focus control, Wine dialog.c DEFDLG_RestoreFocus). */
  static const struct { DLGTEMPLATE t; uint16_t menu, klass, title; } wizard_t = {
      .t = {.style = WS_POPUP | WS_CAPTION | WS_VISIBLE | DS_MODALFRAME | WS_SYSMENU, .x = 10, .y = 10, .cx = 200, .cy = 120}};
  static const struct { DLGTEMPLATE t; uint16_t menu, klass, title; } page_t = {
      .t = {.style = WS_CHILD | WS_VISIBLE | DS_CONTROL, .x = 0, .y = 0, .cx = 200, .cy = 90}};
  HWND wizard = CreateDialogIndirectParamA(0, &wizard_t.t, frame, ifx_page_proc, 0);
  CHECK(wizard);
  HWND page = CreateDialogIndirectParamA(0, &page_t.t, wizard, ifx_page_proc, 0);
  CHECK(page && GetParent(page) == wizard);
  HWND edit = CreateWindowExA(0, "EDIT", "C:\\Program Files\\NSIS", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER,
                              10, 10, 150, 20, page, (HMENU)1019, 0, 0);
  CHECK(edit);
  event(u32_window(wizard), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard();
  SetFocus(edit);
  CHECK(GetActiveWindow() == wizard && GetFocus() == edit);
  r = ifx_run(wizard, "The directory already exists. Install anyway?", MB_YESNO | MB_ICONQUESTION, 0);
  CHECK(r == IDYES && ifx_active_at_key == ifx_box && ifx_focus_id == IDYES);
  event(u32_window(wizard), DESK_V3_ACTIVATE, gain, 2);
  u32_pump(); discard();
  CHECK(IsWindowEnabled(wizard) && GetActiveWindow() == wizard && GetFocus() == edit);
  CHECK(DestroyWindow(wizard));
  CHECK(DestroyWindow(frame));
  discard();
  puts("PASS fx-instfocus MessageBox focus and keys: no owner (Inno 2/3), hidden owner (Delphi), visible frame "
       "(InstallShield/Wise/MSI), NSIS wizard page; the box is active, its default button takes Enter, Esc only "
       "with Cancel, the owner's focus returns");
}
