/* fx-syscolor: Win32 windows under the CiukiOS appearance schemes.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * CIUKI_SYSCOLOR_SCHEMES lists "tag=hex;..." appearance records produced by the
 * desktop's own mapping (apps/desktop/settings.c cfg_win32_appearance, through
 * tests/host/desktop/syscolor_dump.c), exactly what the desktop sends USER. For
 * each scheme USER loads the record as from the desktop snapshot, and the
 * frames show a Notepad-class window (menu bar, multi-line edit with a
 * selection and a scroll bar), the dialog with every standard control, and a
 * tabbed property sheet. The desktop draws top-level frames itself; this
 * harness's stand-in (desktop_frame) uses the scheme's caption colours here. */
static HWND scheme_notepad(void) {
  HWND w = owner_window("Untitled - Notepad", WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | 0x00030000u /* WS_MINIMIZEBOX | WS_MAXIMIZEBOX */, 420, 260);
  HMENU bar = CreateMenu();
  static const char *const names[] = {"&File", "&Edit", "&Search", "&Help"};
  for (UINT i = 0; i < 4; i++) {
    HMENU popup = CreatePopupMenu();
    CHECK(popup && AppendMenuA(popup, MF_STRING, 100 + i, "&New") &&
          AppendMenuA(popup, MF_STRING | MF_GRAYED, 200 + i, "&Undo"));
    CHECK(AppendMenuA(bar, MF_POPUP, (uintptr_t)popup, names[i]));
  }
  CHECK(SetMenu(w, bar));
  RECT client;
  CHECK(GetClientRect(w, &client));
  HWND edit = CreateWindowExA(0, "Edit", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL,
                              0, 0, client.right, client.bottom, w, (HMENU)(uintptr_t)15, FIXTURE, 0);
  CHECK(edit);
  static char text[2048];
  text[0] = 0;
  for (UINT i = 0; i < 24; i++) {
    char line[96];
    snprintf(line, sizeof(line), "Line %u: Classic computing, one woof at a time.\r\n", i + 1);
    strcat(text, line);
  }
  CHECK(SetWindowTextA(edit, text));
  SendMessageA(edit, EM_SETSEL, 8, 60);
  SetFocus(edit);
  drain(0);
  return w;
}
static intptr_t W32API scheme_page_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  (void)w;
  if (m == WM_INITDIALOG) {
    PROPSHEETPAGEA *p = (void *)l;
    CreateWindowExA(0, "Button", "&Show window contents while dragging", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                    12, 12, 260, 18, h, (HMENU)(uintptr_t)30, FIXTURE, 0);
    CreateWindowExA(WS_EX_CLIENTEDGE, "Edit", p->lParam ? "Ciuki Blue" : "Windows Standard", WS_CHILD | WS_VISIBLE,
                    12, 40, 200, 22, h, (HMENU)(uintptr_t)31, FIXTURE, 0);
    CreateWindowExA(0, "Button", "Sample", WS_CHILD | WS_VISIBLE | BS_GROUPBOX, 12, 70, 260, 60, h,
                    (HMENU)(uintptr_t)32, FIXTURE, 0);
    SendDlgItemMessageA(h, 30, BM_SETCHECK, BST_CHECKED, 0);
    return 1;
  }
  return 0;
}
static HWND scheme_sheet(HWND owner) {
  static struct { DLGTEMPLATE dialog; uint16_t menu, klass, title; } templates[2];
  static PROPSHEETPAGEA pages[2];
  memset(templates, 0, sizeof(templates));
  memset(pages, 0, sizeof(pages));
  for (UINT i = 0; i < 2; i++) {
    templates[i].dialog = (DLGTEMPLATE){WS_CHILD | DS_CONTROL, 0, 0, 0, 0, 200, 110};
    pages[i] = (PROPSHEETPAGEA){.dwSize = sizeof(pages[i]), .dwFlags = PSP_DLGINDIRECT | PSP_USETITLE,
                                .hInstance = FIXTURE, .pResource = &templates[i],
                                .pszTitle = i ? "Appearance" : "Effects", .pfnDlgProc = scheme_page_proc, .lParam = i};
  }
  PROPSHEETHEADERA header = {.dwSize = sizeof(header), .dwFlags = PSH_PROPSHEETPAGE | PSH_MODELESS,
                             .hwndParent = owner, .hInstance = FIXTURE, .pszCaption = "Display",
                             .nPages = 2, .ppsp = pages, .nStartPage = 1};
  HWND h = (HWND)PropertySheetA(&header);
  CHECK(h && h != (HWND)(intptr_t)-1 && IsWindow(h));
  drain(0);
  return h;
}
static void test_scheme_frames(void) {
  const char *list = getenv("CIUKI_SYSCOLOR_SCHEMES");
  CHECK(list && *list);
  static char copy[8192];
  CHECK(strlen(list) < sizeof(copy));
  strcpy(copy, list);
  frame_scheme = 1;
  UINT schemes = 0;
  for (char *item = strtok(copy, ";"); item; item = strtok(0, ";")) {
    char *hex = strchr(item, '=');
    CHECK(hex && strlen(hex + 1) == AP_HEX_BYTES + 2 && hex[1 + AP_HEX_BYTES] == ':');
    *hex++ = 0;
    /* fx-xprocwin round 4: the record's DESK_INPUT_SKIN_CAPTION flag, as the desktop sends it. */
    BOOL skin_caption = hex[AP_HEX_BYTES + 1] == '1';
    hex[AP_HEX_BYTES] = 0;
    u32_appearance_load_caption(hex, skin_caption);
    drain(0);
    struct appearance expected;
    CHECK(ap_decode(&expected, hex));
    for (int k = 0; k < 29; k++) {
      uint32_t c = ap_colour(&expected, k);
      CHECK(GetSysColor(k) == (((c & 255) << 16) | (c & 0xff00) | (c >> 16)));
    }
    printf("SCHEME %s face=%06x window=%06x highlight=%06x menu=%06x\n", item, rgb(GetSysColor(15)),
           rgb(GetSysColor(5)), rgb(GetSysColor(13)), rgb(GetSysColor(4)));
    u32_screen_w = 640;
    u32_screen_h = 480;
    char name[96];
    HWND notepad = scheme_notepad();
    snprintf(name, sizeof(name), "scheme-%s-notepad", item);
    frame(name);
    DestroyWindow(notepad);
    drain(0);
    HWND owner = owner_window("Ciuki Sample", WS_CAPTION | 0x80000u | 0x40000u, 576, 384);
    script(capture_script);
    snprintf(frame_name, sizeof(frame_name), "scheme-%s-controls", item);
    idle_count = 0;
    DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)101, owner, gallery_proc, 0);
    HWND sheet = scheme_sheet(owner);
    snprintf(name, sizeof(name), "scheme-%s-property-sheet", item);
    frame(name);
    DestroyWindow(sheet);
    DestroyWindow(owner);
    drain(0);
    schemes++;
  }
  frame_scheme = 0;
  u32_appearance_load("");
  drain(0);
  CHECK(schemes >= 3);
  printf("PASS schemes %u schemes, %u frames\n", schemes, schemes * 3);
}
