/* fx-pointprint c33: MessageBoxIndirect as Windows (Microsoft, MSGBOXPARAMS / MessageBoxIndirect; Wine 10.0
 * dlls/user32/msgbox.c MessageBoxIndirectA/W, MSGBOX_OnInit and MSGBOX_DlgProc): string-table ids for the text and the
 * caption (a caption that does not load is "Error", a text the empty text), MB_USERICON with the module's icon (by id
 * and by name; one that does not load leaves no icon), dwContextHelpId in the HELPINFO of the Help button, to
 * lpfnMsgBoxCallback when there is one and to the owner's WM_HELP otherwise, the W form, a wrong cbSize refused.
 * The module is the fixture's (mbi_find/mbi_bytes): RT_STRING block 2 (ids 16-31: 17 and 18), RT_GROUP_ICON 7 and
 * "CIUKI" over RT_ICON 1 (32x32, 1 bpp). The box runs modally; a WH_CBT hook sees it when WM_INITDIALOG focuses its
 * default button, records it and presses Enter through the desktop, as fx-instfocus does. */
#ifndef U32_TEST_EXTERNAL_MODULES
#define MBI_MODULE ((HANDLE)(uintptr_t)0x5a5a0000)
static uint8_t mbi_strings[256], mbi_group[6 + 14], mbi_image[40 + 8 + 128 + 128];
static DWORD mbi_strings_bytes;
static HANDLE mbi_find_fixture(HANDLE module, const void *name, const void *type) {
  if (module != MBI_MODULE) return 0;
  uintptr_t t = (uintptr_t)type, n = (uintptr_t)name;
  if (t == 6 && n == 2) return (HANDLE)0x7601;
  if (t == 14 && (n == 7 || (n >> 16 && !strcmp((const char *)name, "CIUKI")))) return (HANDLE)0x7602;
  if (t == 3 && n == 1) return (HANDLE)0x7603;
  return 0;
}
static const void *mbi_bytes_fixture(HANDLE resource, DWORD *size) {
  const void *p = resource == (HANDLE)0x7601 ? mbi_strings : resource == (HANDLE)0x7602 ? mbi_group :
                  resource == (HANDLE)0x7603 ? mbi_image : 0;
  DWORD n = resource == (HANDLE)0x7601 ? mbi_strings_bytes : resource == (HANDLE)0x7602 ? sizeof(mbi_group) :
            resource == (HANDLE)0x7603 ? sizeof(mbi_image) : 0;
  if (size) *size = n;
  return p;
}
static void mbi_resources(void) {
  /* the string block: sixteen counted UTF-16 strings, 17 and 18 set */
  static const char *const text[16] = {0, "Printer is offline", "HP LaserJet 4"};
  DWORD at = 0;
  for (unsigned i = 0; i < 16; i++) {
    unsigned n = text[i] ? (unsigned)strlen(text[i]) : 0;
    mbi_strings[at++] = (uint8_t)n; mbi_strings[at++] = 0;
    for (unsigned k = 0; k < n; k++) { mbi_strings[at++] = (uint8_t)text[i][k]; mbi_strings[at++] = 0; }
  }
  mbi_strings_bytes = at;
  /* GRPICONDIR (reserved 0, type 1, one entry) and its GRPICONDIRENTRY: 32x32, 2 colours, 1 bpp, the image's size, id 1 */
  static const uint8_t group[6 + 14] = {0, 0, 1, 0, 1, 0, 32, 32, 2, 0, 1, 0, 1, 0, 0x30, 0x01, 0, 0, 1, 0};
  memcpy(mbi_group, group, sizeof(group));
  /* the image: BITMAPINFOHEADER 32x64 (XOR and AND), 1 plane, 1 bpp; black and white; a checker of 8-pixel squares */
  memset(mbi_image, 0, sizeof(mbi_image));
  mbi_image[0] = 40; mbi_image[4] = 32; mbi_image[8] = 64; mbi_image[12] = 1; mbi_image[14] = 1;
  mbi_image[44] = mbi_image[45] = mbi_image[46] = 0xff;
  for (unsigned y = 0; y < 32; y++)
    for (unsigned b = 0; b < 4; b++) mbi_image[48 + y * 4 + b] = ((y / 8 + b) & 1) ? 0xff : 0;
}
static HWND mbi_box;
static char mbi_caption[64], mbi_text[64];
static HICON mbi_icon;
static int mbi_has_icon, mbi_help_action;
static unsigned mbi_callbacks, mbi_owner_helps;
static HELPINFO mbi_help;
static void W32API mbi_callback(void *p) { mbi_callbacks++; mbi_help = *(const HELPINFO *)p; }
static intptr_t W32API mbi_owner_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_HELP && lp) { mbi_owner_helps++; mbi_help = *(const HELPINFO *)lp; return 1; }
  return DefWindowProcA(h, m, wp, lp);
}
static intptr_t W32API mbi_cbt(int code, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (code == 9 /* HCBT_SETFOCUS */ && !mbi_box && wp) {
    HWND box = GetParent((HWND)wp);
    char klass[16] = "";
    if (box) GetClassNameA(box, klass, sizeof(klass));
    if (!strcmp(klass, "#32770") && GetDlgItem(box, 0xffff)) {
      mbi_box = box;
      GetWindowTextA(box, mbi_caption, sizeof(mbi_caption));
      GetWindowTextA(GetDlgItem(box, 0xffff), mbi_text, sizeof(mbi_text));
      HWND icon = GetDlgItem(box, 0x14);
      mbi_has_icon = icon != 0;
      mbi_icon = icon ? (HICON)SendMessageA(icon, STM_GETICON, 0, 0) : 0;
      if (mbi_help_action == 1) SendMessageA(box, WM_COMMAND, IDHELP, 0);   /* the Help button */
      UINT gain[2] = {1, 1};
      event(u32_window(box), DESK_V3_ACTIVATE, gain, 2);
      if (mbi_help_action == 2) ifx_key(box, 0x3b, 0);   /* c34: F1 (set-1 scancode 3Bh) on the focused button */
      ifx_key(box, 28, '\r');
    }
  }
  return 0;
}
static int mbi_run(const MSGBOXPARAMSA *a, const MSGBOXPARAMSW *w, int help) {
  mbi_box = 0; mbi_caption[0] = mbi_text[0] = 0; mbi_icon = 0; mbi_has_icon = -1; mbi_help_action = help;
  mbi_callbacks = mbi_owner_helps = 0; memset(&mbi_help, 0, sizeof(mbi_help));
  HANDLE cbt = SetWindowsHookExA(5, mbi_cbt, 0, u32_tid());
  CHECK(cbt);
  int result = a ? MessageBoxIndirectA(a) : MessageBoxIndirectW(w);
  CHECK(UnhookWindowsHookEx(cbt));
  CHECK(mbi_box && !IsWindow(mbi_box));
  return result;
}
static void test_msgboxindirect(void) {
  mbi_resources();
  mbi_find = mbi_find_fixture; mbi_bytes = mbi_bytes_fixture;
  /* 1. ids from the string table, the user icon by id */
  MSGBOXPARAMSA a = {sizeof(a), 0, MBI_MODULE, (const char *)(uintptr_t)17, (const char *)(uintptr_t)18,
                     MB_OK | 0x80 /* MB_USERICON */, (const char *)(uintptr_t)7, 0, 0, 0};
  CHECK(mbi_run(&a, 0, 0) == IDOK);
  CHECK(!strcmp(mbi_text, "Printer is offline") && !strcmp(mbi_caption, "HP LaserJet 4"));
  CHECK(mbi_has_icon == 1 && mbi_icon && mbi_icon != LoadIconA(0, (const char *)(uintptr_t)32516));
  /* 2. a caption id that does not load: "Error"; a text id that does not load: the empty text; by name, the icon */
  a.lpszText = (const char *)(uintptr_t)19; a.lpszCaption = (const char *)(uintptr_t)20; a.lpszIcon = "CIUKI";
  CHECK(mbi_run(&a, 0, 0) == IDOK);
  CHECK(!strcmp(mbi_text, "") && !strcmp(mbi_caption, "Error") && mbi_has_icon == 1 && mbi_icon);
  /* 3. a user icon the module does not have: no icon place, as the box without an icon */
  a.lpszText = "Paper out"; a.lpszCaption = "Printer"; a.lpszIcon = (const char *)(uintptr_t)99;
  CHECK(mbi_run(&a, 0, 0) == IDOK);
  CHECK(!strcmp(mbi_text, "Paper out") && mbi_has_icon == 0);
  /* 4. MB_HELP with dwContextHelpId: the Help button gives the callback the HELPINFO (the owner gets nothing) */
  WNDCLASSA c = {0}; c.lpfnWndProc = mbi_owner_proc; c.lpszClassName = "MBI owner";
  CHECK(RegisterClassA(&c));
  HWND owner = CreateWindowExA(0, "MBI owner", "Printers", WS_VISIBLE | WS_CAPTION, 20, 20, 300, 200, 0, 0, 0, 0);
  CHECK(owner);
  a.hwndOwner = owner; a.dwStyle = MB_OK | MB_HELP | MB_ICONEXCLAMATION; a.dwContextHelpId = 0x1234;
  a.lpfnMsgBoxCallback = mbi_callback;
  CHECK(mbi_run(&a, 0, 1) == IDOK);
  CHECK(mbi_callbacks == 1 && mbi_owner_helps == 0 && mbi_help.dwContextId == 0x1234 && mbi_help.iCtrlId == IDHELP &&
        mbi_help.iContextType == HELPINFO_WINDOW && mbi_help.cbSize == sizeof(HELPINFO) && mbi_has_icon == 1);
  /* without a callback: WM_HELP to the owner, with the same context id */
  a.lpfnMsgBoxCallback = 0;
  CHECK(mbi_run(&a, 0, 1) == IDOK);
  CHECK(mbi_callbacks == 0 && mbi_owner_helps == 1 && mbi_help.dwContextId == 0x1234 && mbi_help.iCtrlId == IDHELP);
  /* c34: F1 in a box WITHOUT MB_HELP is still a help event (Wine 10.0 MSGBOX_DlgProc): WM_HELP to the owner with the
   * box's context id and the focused (default) button as the item, then to the callback when there is one */
  a.dwStyle = MB_OKCANCEL | MB_ICONEXCLAMATION; a.dwContextHelpId = 0x4321;
  CHECK(mbi_run(&a, 0, 2) == IDOK);
  CHECK(mbi_callbacks == 0 && mbi_owner_helps == 1 && mbi_help.dwContextId == 0x4321 && mbi_help.iCtrlId == IDOK &&
        mbi_help.iContextType == HELPINFO_WINDOW && mbi_help.cbSize == sizeof(HELPINFO));
  a.lpfnMsgBoxCallback = mbi_callback;
  CHECK(mbi_run(&a, 0, 2) == IDOK);
  CHECK(mbi_callbacks == 1 && mbi_owner_helps == 0 && mbi_help.dwContextId == 0x4321 && mbi_help.iCtrlId == IDOK);
  a.lpfnMsgBoxCallback = 0;
  /* MessageBox (no MSGBOXPARAMS): F1 sends WM_HELP to the owner, context id 0 */
  mbi_box = 0; mbi_help_action = 2; mbi_callbacks = mbi_owner_helps = 0; memset(&mbi_help, 0, sizeof(mbi_help));
  {
    HANDLE cbt = SetWindowsHookExA(5, mbi_cbt, 0, u32_tid());
    CHECK(cbt);
    CHECK(MessageBoxA(owner, "Out of paper", "Printer", MB_OK) == IDOK);
    CHECK(UnhookWindowsHookEx(cbt));
  }
  CHECK(mbi_owner_helps == 1 && mbi_help.dwContextId == 0 && mbi_help.iCtrlId == IDOK);
  CHECK(IsWindowEnabled(owner) && DestroyWindow(owner));
  /* 5. the W form: ids and the icon by name */
  static const WCHAR name[] = {'C', 'I', 'U', 'K', 'I', 0};
  MSGBOXPARAMSW w = {sizeof(w), 0, MBI_MODULE, (const WCHAR *)(uintptr_t)17, (const WCHAR *)(uintptr_t)18,
                     MB_OKCANCEL | 0x80, name, 0, 0, 0};
  CHECK(mbi_run(0, &w, 0) == IDOK);
  CHECK(!strcmp(mbi_text, "Printer is offline") && !strcmp(mbi_caption, "HP LaserJet 4") && mbi_has_icon == 1 && mbi_icon);
  /* 6. a wrong cbSize: refused, no box */
  a.cbSize = 20;
  SetLastError(0);
  CHECK(MessageBoxIndirectA(&a) == 0 && GetLastError() == 87);
  mbi_find = 0; mbi_bytes = 0;
  discard();
  puts("PASS fx-pointprint c33 MessageBoxIndirect: string-table text and caption (missing: empty text, \"Error\"), "
       "MB_USERICON by id and by name (missing: no icon), dwContextHelpId to lpfnMsgBoxCallback or the owner's WM_HELP, "
       "the W form, cbSize");
  puts("PASS fx-pointprint c34 F1 in a message box without MB_HELP: WM_HELP to the owner (or the callback) with the box's "
       "context id, as Windows (Wine 10.0 MSGBOX_DlgProc)");
}
#else
static void test_msgboxindirect(void) {}
#endif
