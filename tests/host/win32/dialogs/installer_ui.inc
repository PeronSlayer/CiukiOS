/* Specification-based installer UI, using real USER/GDI and the shared
 * document model. No proprietary installer code or captured media.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static const char install_license[] =
    "{\\rtf1\\ansi{\\fonttbl{\\f0 Arial;}}\\f0\\fs22 "
    "\\b License agreement\\b0\\par Please read before continuing.}";
static BOOL install_agreed, install_finished;
static UINT install_resets;
static intptr_t W32API install_page(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_INITDIALOG) {
    PROPSHEETPAGEA *p = (void *)l;
    SetWindowLongA(h, DWL_USER, p->lParam);
    if (!p->lParam) {
      HWND rich = CreateWindowExA(WS_EX_CLIENTEDGE, "RichEdit20A", "",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE |
          ES_READONLY, 10, 10, 350, 140, h, (HANDLE)710, FIXTURE, 0);
      CHECK(rich && SetWindowTextA(rich, install_license));
      char text[100]; CHECK(GetWindowTextA(rich, text, sizeof(text)) == 49);
      CHECK(!strcmp(text, "License agreement\r\nPlease read before continuing."));
      CreateWindowExA(0, "Button", "I &accept the agreement",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
          10, 158, 300, 24, h, (HANDLE)711, FIXTURE, 0);
    } else {
      CreateWindowExA(0, "Static", "Destination folder:", WS_CHILD | WS_VISIBLE,
          10, 14, 300, 22, h, (HANDLE)712, FIXTURE, 0);
      CreateWindowExA(WS_EX_CLIENTEDGE, "Edit", "C:\\Program Files\\Ciuki Fixture",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
          10, 40, 350, 24, h, (HANDLE)713, FIXTURE, 0);
    }
    return 1;
  }
  if (m == WM_COMMAND && (UINT)(w & 65535) == 711) {
    install_agreed = SendDlgItemMessageA(h, 711, BM_GETCHECK, 0, 0) == BST_CHECKED;
    SendMessageA(GetParent(h), PSM_SETWIZBUTTONS, 0,
                 install_agreed ? PSWIZB_NEXT : 0);
    return 1;
  }
  if (m == WM_NOTIFY) {
    PSHNOTIFY *n = (void *)l;
    UINT index = (UINT)GetWindowLongA(h, DWL_USER);
    intptr_t answer = 0;
    if (n->hdr.code == PSN_SETACTIVE)
      PostMessageA(GetParent(h), PSM_SETWIZBUTTONS, 0,
          index ? PSWIZB_BACK | PSWIZB_FINISH : install_agreed ? PSWIZB_NEXT : 0);
    if (n->hdr.code == PSN_WIZNEXT && !install_agreed) answer = -1;
    if (n->hdr.code == PSN_WIZFINISH) {
      char text[260]; GetDlgItemTextA(h, 713, text, sizeof(text));
      answer = strncmp(text, "C:\\", 3) != 0;
      if (!answer) install_finished = 1;
    }
    if (n->hdr.code == PSN_RESET) install_resets++;
    SetWindowLongA(h, DWL_MSGRESULT, answer);
    return 1;
  }
  return 0;
}
static int W32API install_sheet_callback(HWND h, UINT m, LPARAM l) {
  (void)l;
  if (m == PSCB_INITIALIZED)
    SendMessageA(h, PSM_SETWIZBUTTONS, 0, 0);
  return 0;
}
static void test_installer_contract(void) {
  CHECK(CiukiRichEditRegister());
  HWND owner = owner_window("Installer contract fixture", WS_CAPTION | WS_SYSMENU,
                            410, 270);
  /* WM_SETTEXT accepts RTF even in a read-only control and resets undo,
   * modification and selection. EM_REPLACESEL remains literal text. */
  const char *classes[] = {"RICHEDIT", "RichEdit20A", "RichEdit20W"};
  for (UINT i = 0; i < 3; i++) {
    printf("TRACE installer Rich Edit class=%s\n", classes[i]);
    HWND edit = CreateWindowExA(0, classes[i], "", WS_CHILD | ES_MULTILINE |
                                ES_READONLY, 0, 0, 300, 180, owner,
                                (HANDLE)(uintptr_t)(720 + i), FIXTURE, 0);
    CHECK(edit);
    SendMessageA(edit, EM_LIMITTEXT, 4, 0);
    SendMessageA(edit, EM_EXLIMITTEXT, 0, -1);
    CHECK(SendMessageA(edit, EM_GETLIMITTEXT, 0, 0) == 4);
    CHECK(SetWindowTextA(edit, "Plain license text"));
    char plain[64]; GetWindowTextA(edit, plain, sizeof(plain));
    CHECK(!strcmp(plain, "Plain license text"));
    CHECK(SendMessageA(edit, WM_SETTEXT, 0, (LPARAM)install_license));
    CHECK(SendMessageA(edit, EM_GETLIMITTEXT, 0, 0) == 4);
    char text[128]; GetWindowTextA(edit, text, sizeof(text));
    CHECK(!strcmp(text, "License agreement\r\nPlease read before continuing."));
    CHECK(!SendMessageA(edit, EM_GETMODIFY, 0, 0));
    CHECK(!SendMessageA(edit, EM_CANUNDO, 0, 0));
    SendMessageA(edit, EM_SETSEL, 0, 7);
    if (i == 2) {
      CHARFORMATW fmt = {.cbSize = sizeof(fmt)};
      CHECK(SendMessageW(edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&fmt) & CFM_BOLD);
      CHECK(fmt.dwEffects & CFE_BOLD);
    } else {
      CHARFORMATA fmt = {.cbSize = sizeof(fmt)};
      CHECK(SendMessageA(edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&fmt) & CFM_BOLD);
      CHECK(fmt.dwEffects & CFE_BOLD);
    }
    CHECK(SendMessageA(edit, WM_SETTEXT, 0, (LPARAM)"{\\urtf1\\ansi \\b Notice}"));
    GetWindowTextA(edit, text, sizeof(text)); CHECK(!strcmp(text, "Notice"));
    /* The raw ASCII signature is recognized before the class's Unicode
     * interpretation; plain Unicode is still treated as UTF-16. */
    if (i == 2) {
      CHECK(SendMessageW(edit, WM_SETTEXT, 0, (LPARAM)install_license));
      GetWindowTextA(edit, text, sizeof(text)); CHECK(text[0] == 'L');
      const WCHAR unicode[] = {'C', 0x03a9, 0};
      CHECK(SetWindowTextW(edit, unicode));
      WCHAR out[8]; CHECK(GetWindowTextW(edit, out, 8) == 2 && out[1] == 0x03a9);
    }
    static const char streamed[] = "Read the complete license before continuing.";
    struct rich_stream_test source = {.in = (const uint8_t *)streamed,
                                     .size = sizeof(streamed) - 1, .chunk = 1};
    EDITSTREAM input = {(uintptr_t)&source, 0, rich_read_test};
    CHECK(SendMessageA(edit, EM_STREAMIN, SF_TEXT, (LPARAM)&input) == sizeof(streamed) - 1);
    CHECK(!input.dwError && SendMessageA(edit, EM_GETLIMITTEXT, 0, 0) == 4);
    GetWindowTextA(edit, text, sizeof(text)); CHECK(!strcmp(text, streamed));
    SendMessageA(edit, EM_LIMITTEXT, 65536, 0);
    CHECK(SetWindowTextA(edit, "before"));
    if (i != 0) {
      SETTEXTEX set = {ST_SELECTION | ST_KEEPUNDO, 1252};
      SendMessageA(edit, EM_SETSEL, 0, -1);
      CHECK(SendMessageA(edit, EM_SETTEXTEX, (WPARAM)&set, (LPARAM)"after") == 5);
      CHECK(SendMessageA(edit, EM_GETMODIFY, 0, 0));
      CHECK(SendMessageA(edit, EM_UNDO, 0, 0));
      GetWindowTextA(edit, text, sizeof(text)); CHECK(!strcmp(text, "before"));
      set = (SETTEXTEX){0, 1200};
      SendMessageA(edit, EM_SETMODIFY, 0, 0);
      CHECK(SendMessageA(edit, EM_SETTEXTEX, (WPARAM)&set, (LPARAM)install_license) == 1);
      CHECK(!SendMessageA(edit, EM_GETMODIFY, 0, 0) && !SendMessageA(edit, EM_CANUNDO, 0, 0));
      GetWindowTextA(edit, text, sizeof(text)); CHECK(text[0] == 'L');
    }
    DestroyWindow(edit);
  }
  static struct { DLGTEMPLATE dialog; uint16_t menu, klass, title; } templates[2];
  PROPSHEETPAGEA pages[2];
  memset(templates, 0, sizeof(templates)); memset(pages, 0, sizeof(pages));
  for (UINT i = 0; i < 2; i++) {
    templates[i].dialog = (DLGTEMPLATE){WS_CHILD | DS_CONTROL, 0, 0, 0, 0, 210, 110};
    pages[i] = (PROPSHEETPAGEA){.dwSize = sizeof(pages[i]), .dwFlags = PSP_DLGINDIRECT,
        .hInstance = FIXTURE, .pResource = &templates[i], .pfnDlgProc = install_page, .lParam = i};
  }
  PROPSHEETHEADERA sheet = {.dwSize = sizeof(sheet), .dwFlags = PSH_MODELESS | PSH_WIZARD |
      PSH_PROPSHEETPAGE | PSH_USECALLBACK, .hwndParent = owner, .hInstance = FIXTURE,
      .pszCaption = "Setup: License and destination", .nPages = 2, .ppsp = pages,
      .pfnCallback = install_sheet_callback};
  for (UINT run = 0; run < 3; run++) {
    install_agreed = install_finished = 0; install_resets = 0;
    unsigned held = allocations;
    HWND wizard = (HWND)PropertySheetA(&sheet); CHECK(IsWindow(wizard));
    HWND license = (HWND)SendMessageA(wizard, PSM_GETCURRENTPAGEHWND, 0, 0);
    CHECK(!IsWindowEnabled(GetDlgItem(wizard, ID_WIZNEXT)));
    drain(wizard);
    SendMessageA(wizard, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
    drain(wizard);
    CHECK((HWND)SendMessageA(wizard, PSM_GETCURRENTPAGEHWND, 0, 0) == license);
    SendDlgItemMessageA(license, 711, BM_CLICK, 0, 0);
    CHECK(install_agreed && IsWindowEnabled(GetDlgItem(wizard, ID_WIZNEXT)));
    char name[80]; snprintf(name, sizeof(name), "installer-contract-%ux%u", u32_screen_w, u32_screen_h);
    if (run != 1) frame(name);
    SendMessageA(wizard, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
    HWND destination = (HWND)SendMessageA(wizard, PSM_GETCURRENTPAGEHWND, 0, 0);
    CHECK(destination && destination != license);
    CHECK(SetDlgItemTextA(destination, 713, "invalid"));
    SendMessageA(wizard, PSM_PRESSBUTTON, PSBTN_FINISH, 0); CHECK(!install_finished);
    CHECK((HWND)SendMessageA(wizard, PSM_GETCURRENTPAGEHWND, 0, 0) == destination);
    SendMessageA(wizard, PSM_PRESSBUTTON, PSBTN_BACK, 0);
    drain(wizard);
    CHECK(SendDlgItemMessageA(license, 711, BM_GETCHECK, 0, 0) == BST_CHECKED);
    SendMessageA(wizard, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
    drain(wizard);
    if (run == 1) {
      SendMessageA(wizard, PSM_PRESSBUTTON, PSBTN_CANCEL, 0);
      CHECK(install_resets == 2 && !install_finished);
      CHECK(SendMessageA(wizard, PSM_GETRESULT, 0, 0) == 0);
    } else {
      CHECK(SetDlgItemTextA(destination, 713, "C:\\Games\\Fixture"));
      SendMessageA(wizard, PSM_PRESSBUTTON, PSBTN_FINISH, 0);
      CHECK(install_finished && SendMessageA(wizard, PSM_GETRESULT, 0, 0) == IDOK);
    }
    DestroyWindow(wizard); drain(0); CHECK(IsWindowEnabled(owner));
    CHECK(allocations == held);
    if (run == 1) { u32_screen_w = 800; u32_screen_h = 600; }
  }
  u32_screen_w = 640; u32_screen_h = 480;
  DestroyWindow(owner); drain(0);
  puts("TRACE installer contract: RTF text, ANSI/Unicode/legacy, read-only, "
       "formatting, undo/count/modify; license veto/accept, destination veto, Back, Finish, Cancel");
}
