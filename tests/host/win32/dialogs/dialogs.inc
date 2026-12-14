/* f5-10C dialog manager, controls, message boxes and installer-style pages.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
static int du_x(int v, int base) { return (v * base * 2 + (v >= 0 ? 4 : -4)) / 8; }
static int du_y(int v, int base) { return (v * base * 2 + (v >= 0 ? 8 : -8)) / 16; }
static RECT child_rect(HWND dlg, HWND c) {
  RECT r;
  GetWindowRect(c, &r);
  POINT o = {0, 0};
  ClientToScreen(dlg, &o);
  OffsetRect(&r, -o.x, -o.y);
  return r;
}
static UINT commands[256], command_count, ctlcolor_static, init_focus_rule;
static HWND init_focus_target;
static intptr_t W32API record_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_INITDIALOG) {
    command_count = 0;
    if (init_focus_rule == 1) {
      init_focus_target = GetDlgItem(h, 102);
      SetFocus(init_focus_target);
      return 0;
    }
    if (GetDlgItem(h, 103))
      CheckRadioButton(h, 103, 105, 103);
    return 1;
  }
  if (m == WM_CTLCOLORSTATIC)
    ctlcolor_static++;
  if (m == WM_COMMAND) {
    if (command_count < 256)
      commands[command_count++] = (UINT)wp;
    UINT id = (UINT)(wp & 0xffff);
    if ((id == IDOK || id == IDCANCEL) && (wp >> 16) == BN_CLICKED) {
      EndDialog(h, id == IDOK ? 42 : IDCANCEL);
      return 1;
    }
  }
  return 0;
}
static BOOL got_command(UINT id, UINT code) {
  for (UINT i = 0; i < command_count; i++)
    if (commands[i] == (id | (code << 16)))
      return 1;
  return 0;
}
static void parse_checks(void) {
  struct u32_template *t = calloc(1, sizeof(*t));
  DWORD n;
  const uint8_t *d = resource(5, 100, &n);
  CHECK(u32_template_parse(d, n, t));
  CHECK(!t->extended && t->count == 12 && t->has_font && t->point == 8);
  CHECK(!strcmp(t->face, "MS Sans Serif") && !strcmp(t->title, "Setup Options"));
  CHECK(!strcmp(t->items[1].klass, "EDIT") && t->items[1].id == 101);
  CHECK(!strcmp(t->items[0].text, "&Name:") && (uint16_t)t->items[0].id == 0xffff);
  CHECK(!strcmp(t->items[5].klass, "BUTTON") && (t->items[5].style & 15) == 9);
  d = resource(5, 101, &n);
  CHECK(u32_template_parse(d, n, t));
  CHECK(t->extended && t->count == 27 && !strcmp(t->face, "MS Shell Dlg") &&
        t->weight == 400 && t->charset == 1 && (t->style & DS_CENTER));
  CHECK(!strcmp(t->items[17].klass, "LISTBOX") &&
        !strcmp(t->items[18].klass, "COMBOBOX") &&
        !strcmp(t->items[21].klass, "SCROLLBAR"));
  d = resource(5, 102, &n);
  CHECK(u32_template_parse(d, n, t) && !t->has_font && t->count == 2);
  /* Every truncation of every template is refused without reading past. */
  static const unsigned ids[] = {100, 101, 102, 103, 110, 111};
  UINT refused = 0;
  for (UINT k = 0; k < 6; k++) {
    d = resource(5, ids[k], &n);
    for (DWORD length = 0; length < n; length++) {
      uint8_t *copy = malloc(length ? length : 1);
      memcpy(copy, d, length);
      int ok = u32_template_parse(copy, length, t);
      free(copy);
      if (ok) {
        /* Trailing alignment padding of the last item is optional. */
        CHECK(length >= n - 3);
      } else
        refused++;
    }
  }
  d = resource(5, 100, &n);
  uint8_t *copy = malloc(n);
  memcpy(copy, d, n);
  w32_put16(copy + 8, 121);
  CHECK(!u32_template_parse(copy, n, t));
  memcpy(copy, d, n);
  for (DWORD i = 0; i + 4 <= n; i++)
    if (w32_u16(copy + i) == 0xffff && w32_u16(copy + i + 2) == 0x0081) {
      w32_put16(copy + i + 2, 0x0086);
      break;
    }
  CHECK(!u32_template_parse(copy, n, t));
  uint32_t seed = 77;
  for (UINT round = 0; round < 2000; round++) {
    memcpy(copy, d, n);
    seed = seed * 1103515245u + 12345u;
    copy[(seed >> 8) % n] ^= (uint8_t)(seed >> 20);
    u32_template_parse(copy, n, t);
  }
  free(copy);
  free(t);
  printf("TEMPLATES truncations refused=%u\n", refused);
}
static void test_templates(void) {
  parse_checks();
  HWND owner = owner_window("Owner", WS_CAPTION | 0x80000u, 600, 420);
  /* Dialog units: the System font and the MS Sans Serif 8 pt plan. */
  CHECK(GetDialogBaseUnits() == (LONG)(8 | (16 << 16)));
  HWND dlg = CreateDialogParamA(FIXTURE, (const char *)(uintptr_t)100, owner,
                                record_proc, 0);
  CHECK(dlg);
  drain(dlg);
  RECT r = {0, 0, 4, 8};
  CHECK(MapDialogRect(dlg, &r) && r.right == 6 && r.bottom == 13);
  RECT hundred = {0, 0, 100, 100};
  MapDialogRect(dlg, &hundred);
  CHECK(hundred.right == 150 && hundred.bottom == 163);
  RECT client;
  GetClientRect(dlg, &client);
  CHECK(client.right == du_x(220, 6) && client.bottom == du_y(140, 13));
  static const struct {
    int id, x, y, cx, cy;
  } layout[] = {{101, 50, 7, 163, 14},   {102, 50, 25, 163, 14},
                {103, 14, 57, 80, 10},   {106, 115, 57, 98, 10},
                {IDOK, 109, 119, 50, 14}, {IDCANCEL, 163, 119, 50, 14}};
  for (UINT i = 0; i < 6; i++) {
    RECT c = child_rect(dlg, GetDlgItem(dlg, layout[i].id));
    CHECK(c.left == du_x(layout[i].x, 6) && c.top == du_y(layout[i].y, 13));
    CHECK(c.right - c.left == du_x(layout[i].cx, 6) &&
          c.bottom - c.top == du_y(layout[i].cy, 13));
  }
  /* Position relative to the owner's client area. */
  RECT window;
  GetWindowRect(dlg, &window);
  POINT o = {0, 0};
  ClientToScreen(owner, &o);
  RECT adjusted = {0, 0, client.right, client.bottom};
  AdjustWindowRectEx(&adjusted, (DWORD)GetWindowLongA(dlg, GWL_STYLE), 0,
                     (DWORD)GetWindowLongA(dlg, GWL_EXSTYLE));
  CHECK(window.left == o.x + adjusted.left && window.top == o.y + adjusted.top);
  /* WM_INITDIALOG returning TRUE focuses the first tab stop, selected. */
  CHECK(GetFocus() == GetDlgItem(dlg, 101));
  CHECK(IsDlgButtonChecked(dlg, 103) == BST_CHECKED);
  CHECK(SendDlgItemMessageA(dlg, IDOK, WM_GETDLGCODE, 0, 0) ==
        (DLGC_BUTTON | DLGC_DEFPUSHBUTTON));
  CHECK(SendDlgItemMessageA(dlg, IDCANCEL, WM_GETDLGCODE, 0, 0) ==
        (DLGC_BUTTON | DLGC_UNDEFPUSHBUTTON));
  CHECK(SendDlgItemMessageA(dlg, 103, WM_GETDLGCODE, 0, 0) ==
        (DLGC_BUTTON | DLGC_RADIOBUTTON));
  CHECK(SendDlgItemMessageA(dlg, 101, WM_GETDLGCODE, 0, 0) ==
        (DLGC_WANTCHARS | DLGC_HASSETSEL | DLGC_WANTARROWS));
  CHECK(SendMessageA(dlg, DM_GETDEFID, 0, 0) == (LRESULT)(IDOK | (DC_HASDEFID << 16)));
  /* Item helpers. */
  CHECK(GetDlgCtrlID(GetDlgItem(dlg, 104)) == 104);
  CHECK(SetDlgItemTextA(dlg, 101, "Ciuki"));
  char text[32];
  CHECK(GetDlgItemTextA(dlg, 101, text, 32) == 5 && !strcmp(text, "Ciuki"));
  CHECK(SetDlgItemInt(dlg, 102, (UINT)-42, 1));
  BOOL ok = 0;
  CHECK((int)GetDlgItemInt(dlg, 102, &ok, 1) == -42 && ok);
  GetDlgItemInt(dlg, 102, &ok, 0);
  CHECK(!ok);
  SetDlgItemTextA(dlg, 102, "4294967296");
  GetDlgItemInt(dlg, 102, &ok, 0);
  CHECK(!ok);
  SetDlgItemTextA(dlg, 102, " 4294967295 ");
  CHECK(GetDlgItemInt(dlg, 102, &ok, 0) == 4294967295u && ok);
  CHECK(CheckRadioButton(dlg, 103, 105, 105));
  CHECK(IsDlgButtonChecked(dlg, 103) == 0 && IsDlgButtonChecked(dlg, 105) == 1);
  CHECK(CheckDlgButton(dlg, 106, BST_CHECKED) && IsDlgButtonChecked(dlg, 106));
  CHECK(!GetDlgItem(dlg, 999) && GetLastError() == 1421);
  /* DWL_* storage and WM_COMMAND/WM_CTLCOLOR routing to the procedure. */
  CHECK(SetWindowLongA(dlg, DWL_USER, 1234) == 0 &&
        GetWindowLongA(dlg, DWL_USER) == 1234);
  SetWindowLongA(dlg, DWL_MSGRESULT, 77);
  CHECK(GetWindowLongA(dlg, DWL_MSGRESULT) == 77);
  command_count = 0;
  SendDlgItemMessageA(dlg, 107, BM_CLICK, 0, 0);
  CHECK(got_command(107, BN_CLICKED) && IsDlgButtonChecked(dlg, 107));
  /* q3exec4: controls paint (and ask WM_CTLCOLORSTATIC) only while their
   * dialog is visible; this template has no WS_VISIBLE. */
  ctlcolor_static = 0;
  InvalidateRect(dlg, 0, 1);
  drain(dlg);
  CHECK(!ctlcolor_static);
  ShowWindow(dlg, 5 /* SW_SHOW */);
  drain(dlg);
  CHECK(ctlcolor_static >= 2);
  /* fx-hlrun: a visible text static paints at once when its text changes
   * (WM_CTLCOLORSTATIC during SetWindowText) and leaves nothing to repaint;
   * a hidden one does neither (Wine 10.0 dlls/user32/static.c
   * STATIC_TryPaintFcn; Half-Life's launcher relies on it). */
  HWND label = GetWindow(dlg, 5 /* GW_CHILD */);
  CHECK(label && (GetWindowLongA(label, GWL_STYLE) & 0x1f) == 0 /* SS_LEFT */);
  ctlcolor_static = 0;
  CHECK(SetWindowTextA(label, "&Nome:") && ctlcolor_static == 1 && !GetUpdateRect(label, 0, 0));
  ShowWindow(label, 0);
  drain(dlg);
  ctlcolor_static = 0;
  CHECK(SetWindowTextA(label, "&Name:") && !ctlcolor_static && !GetUpdateRect(label, 0, 0));
  ShowWindow(label, 5);
  drain(dlg);
  CHECK(ctlcolor_static >= 1);
  /* An unchanged show command changes nothing: no repaint, same answer
   * (Wine 10.0 dlls/win32u/window.c show_window). */
  drain(dlg);
  ctlcolor_static = 0;
  CHECK(ShowWindow(dlg, 1 /* SW_SHOWNORMAL */) && ShowWindow(dlg, 5) && ShowWindow(dlg, 8 /* SW_SHOWNA */) &&
        ShowWindow(label, 5));
  CHECK(!GetUpdateRect(dlg, 0, 0) && !GetUpdateRect(label, 0, 0));
  drain(dlg);
  CHECK(!ctlcolor_static);
  ShowWindow(label, 0);
  CHECK(!ShowWindow(label, 0));
  DestroyWindow(dlg);
  /* WM_INITDIALOG returning FALSE keeps the focus the procedure chose. */
  init_focus_rule = 1;
  dlg = CreateDialogParamA(FIXTURE, (const char *)(uintptr_t)100, owner,
                           record_proc, 0);
  init_focus_rule = 0;
  CHECK(dlg && GetFocus() == init_focus_target);
  DestroyWindow(dlg);
  /* No DS_SETFONT: System font units (8x16). */
  dlg = CreateDialogParamA(FIXTURE, (const char *)(uintptr_t)102, owner,
                           record_proc, 0);
  CHECK(dlg);
  r = (RECT){0, 0, 4, 8};
  CHECK(MapDialogRect(dlg, &r) && r.right == 8 && r.bottom == 16);
  GetClientRect(dlg, &client);
  CHECK(client.right == du_x(160, 8) && client.bottom == du_y(60, 16));
  DestroyWindow(dlg);
  /* DS_CENTER in the work area, at 640x480 and 800x600. */
  for (UINT mode = 0; mode < 2; mode++) {
    u32_screen_w = mode ? 800 : 640;
    u32_screen_h = mode ? 600 : 480;
    dlg = CreateDialogParamA(FIXTURE, (const char *)(uintptr_t)101, owner,
                             record_proc, 0);
    CHECK(dlg);
    GetWindowRect(dlg, &window);
    RECT work;
    SystemParametersInfoA(48, 0, &work, 0);
    int w = window.right - window.left, h = window.bottom - window.top;
    CHECK(window.left == work.left + (work.right - work.left - w) / 2);
    CHECK(window.top == work.top + (work.bottom - work.top - h) / 2);
    DestroyWindow(dlg);
  }
  u32_screen_w = 640;
  u32_screen_h = 480;
  /* Indirect creation, hostile size limit and the explicit-length entry. */
  DWORD n;
  const uint8_t *d = resource(5, 100, &n);
  dlg = CreateDialogIndirectParamA(FIXTURE, (const DLGTEMPLATE *)d, owner,
                                   record_proc, 0);
  CHECK(dlg && GetDlgItem(dlg, 107));
  DestroyWindow(dlg);
  CHECK(!w32_create_dialog(FIXTURE, d, 20, owner, record_proc, 0) &&
        GetLastError() == 1812);
  dlg = w32_create_dialog(FIXTURE, d, n, owner, record_proc, 0);
  CHECK(dlg);
  DestroyWindow(dlg);
  /* DS_CONTROL child page inside a WS_EX_CONTROLPARENT tab order. */
  HWND outer = CreateDialogParamA(FIXTURE, (const char *)(uintptr_t)110, owner,
                                  record_proc, 0);
  CHECK(outer);
  HWND page = CreateDialogParamA(FIXTURE, (const char *)(uintptr_t)103, outer,
                                 record_proc, 0);
  CHECK(page && (GetWindowLongA(page, GWL_STYLE) & WS_CHILD) &&
        (GetWindowLongA(page, GWL_EXSTYLE) & WS_EX_CONTROLPARENT));
  HWND edit = GetDlgItem(page, 301), browse = GetDlgItem(page, 302);
  HWND next = GetNextDlgTabItem(outer, edit, 0);
  CHECK(next == browse);
  HWND at = edit;
  BOOL saw_back = 0;
  for (UINT i = 0; i < 8; i++) {
    at = GetNextDlgTabItem(outer, at, 0);
    saw_back |= GetDlgCtrlID(at) == 3;
  }
  CHECK(saw_back);
  CHECK(GetNextDlgTabItem(outer, browse, 1) == edit);
  DestroyWindow(outer);
  CHECK(!IsWindow(page));
  /* RT_BITMAP resources and .BMP files through LoadBitmap/LoadImage, shown
   * by an SS_BITMAP static. */
  const struct u32_graphics *gr = u32_graphics();
  HANDLE bitmap = LoadBitmapA(FIXTURE, (const char *)(uintptr_t)400);
  CHECK(bitmap);
  uint8_t info[64];
  CHECK(gr->object(U32_PTR(bitmap), sizeof(info), info) &&
        w32_u32(info + 4) == 4 && w32_u32(info + 8) == 4);
  DWORD dibn;
  const uint8_t *dib = resource(2, 400, &dibn);
  char bmp[1024];
  CHECK(host_path("C:\\Program Files\\Sample\\CHECK.BMP", bmp, sizeof(bmp), 1));
  FILE *f = fopen(bmp, "wb");
  uint8_t header[14] = {'B', 'M'};
  w32_put32(header + 2, 14 + dibn);
  w32_put32(header + 10, 14 + 40);
  CHECK(f && fwrite(header, 1, 14, f) == 14 && fwrite(dib, 1, dibn, f) == dibn);
  fclose(f);
  HANDLE file = LoadImageA(0, "C:\\Program Files\\Sample\\CHECK.BMP", 0, 0, 0,
                           0x10);
  CHECK(file && LoadImageA(FIXTURE, (const char *)(uintptr_t)32516, 1, 0, 0, 0) == 0);
  CHECK(LoadImageA(0, (const char *)(uintptr_t)32516, 1, 0, 0, 0));
  HWND picture = CreateWindowExA(0, "STATIC", "", WS_CHILD | WS_VISIBLE | SS_BITMAP,
                                 4, 4, 8, 8, owner, (HANDLE)77, FIXTURE, 0);
  SendMessageA(picture, STM_SETIMAGE, 0, (LPARAM)bitmap);
  drain(0);
  struct u32_window *ow = u32_window(owner);
  POINT so = u32_surface_origin(ow), po = u32_origin(u32_window(picture));
  uint32_t corner = ((uint32_t *)((uint8_t *)ow->surface.pixels +
                                  (po.y - so.y) * ow->surface.pitch))[po.x - so.x];
  uint32_t neighbour = ((uint32_t *)((uint8_t *)ow->surface.pixels +
                                (po.y - so.y) * ow->surface.pitch))[po.x - so.x + 1];
  CHECK((corner & 0xffffff) != (neighbour & 0xffffff));
  gr->delete_object(U32_PTR(bitmap));
  gr->delete_object(U32_PTR(file));
  DestroyWindow(owner);
}

/* ---- keyboard rules of IsDialogMessage in a modal loop -------------------- */
static HWND keyboard_owner;
static void keyboard_script(HWND dlg, UINT why, UINT step) {
  CHECK(why == MSGF_DIALOGBOX);
  CHECK(!IsWindowEnabled(keyboard_owner));
  HWND focus = GetFocus();
  switch (step) {
  case 0:
    CHECK(focus == GetDlgItem(dlg, 101));
    key(VK_TAB);
    break;
  case 1:
    CHECK(focus == GetDlgItem(dlg, 102));
    key(VK_TAB);
    break;
  case 2:
    /* The group's first control (checked radio) receives the tab. */
    CHECK(GetDlgCtrlID(focus) == 103);
    key(VK_DOWN);
    break;
  case 3:
    CHECK(GetDlgCtrlID(focus) == 104 && IsDlgButtonChecked(dlg, 104) &&
          !IsDlgButtonChecked(dlg, 103));
    key(VK_DOWN);
    key(VK_DOWN);
    break;
  case 4:
    CHECK(GetDlgCtrlID(focus) == 103 && IsDlgButtonChecked(dlg, 103));
    key(VK_UP);
    break;
  case 5:
    CHECK(GetDlgCtrlID(focus) == 105);
    key(VK_TAB);
    break;
  case 6:
    CHECK(GetDlgCtrlID(focus) == 106);
    command_count = 0;
    key(VK_SPACE);
    break;
  case 7:
    CHECK(IsDlgButtonChecked(dlg, 106) && got_command(106, BN_CLICKED));
    /* Tab to Cancel: the default style moves to the focused push button. */
    for (HWND h = focus; GetDlgCtrlID(h) != IDCANCEL;) {
      h = GetNextDlgTabItem(dlg, h, 0);
      key(VK_TAB);
      if (GetDlgCtrlID(h) == IDCANCEL)
        break;
    }
    break;
  case 8:
    CHECK(GetDlgCtrlID(focus) == IDCANCEL);
    CHECK((GetWindowLongA(focus, GWL_STYLE) & 15) == BS_DEFPUSHBUTTON);
    CHECK((GetWindowLongA(GetDlgItem(dlg, IDOK), GWL_STYLE) & 15) ==
          BS_PUSHBUTTON);
    key_with(VK_SHIFT, VK_TAB);
    break;
  case 9:
    CHECK(GetDlgCtrlID(focus) == IDOK);
    key_with(VK_SHIFT, VK_TAB);
    break;
  case 10:
    /* Off the push buttons the dialog's default id is restored. */
    CHECK(GetDlgCtrlID(focus) == 107);
    CHECK((GetWindowLongA(GetDlgItem(dlg, IDOK), GWL_STYLE) & 15) ==
          BS_DEFPUSHBUTTON);
    CHECK((GetWindowLongA(GetDlgItem(dlg, IDCANCEL), GWL_STYLE) & 15) ==
          BS_PUSHBUTTON);
    chr('c');
    break;
  case 11:
    /* Plain character mnemonic on a control that wants no characters. */
    CHECK(GetDlgCtrlID(focus) == 104 && IsDlgButtonChecked(dlg, 104));
    syschr('s');
    break;
  case 12:
    CHECK(GetDlgCtrlID(focus) == 106 && !IsDlgButtonChecked(dlg, 106));
    syschr('f');
    break;
  case 13:
    /* A label's mnemonic focuses the next control in tab order. */
    CHECK(focus == GetDlgItem(dlg, 102));
    SendMessageA(focus, EM_SETSEL, 0, -1);
    chr('7');
    break;
  case 14: {
    char text[16];
    GetDlgItemTextA(dlg, 102, text, 16);
    CHECK(!strcmp(text, "7"));
    command_count = 0;
    key(VK_RETURN);
    break;
  }
  default:
    CHECK(!"keyboard script overran");
  }
}
static void escape_script(HWND dlg, UINT why, UINT step) {
  (void)why;
  if (step == 0)
    key(VK_ESCAPE);
  else
    CHECK(!IsWindow(dlg) || !"escape ignored");
}
static void defid_script(HWND dlg, UINT why, UINT step) {
  (void)why;
  if (step == 0) {
    CHECK(SendMessageA(dlg, DM_SETDEFID, IDCANCEL, 0));
    CHECK(SendMessageA(dlg, DM_GETDEFID, 0, 0) ==
          (LRESULT)(IDCANCEL | (DC_HASDEFID << 16)));
    CHECK((GetWindowLongA(GetDlgItem(dlg, IDCANCEL), GWL_STYLE) & 15) ==
          BS_DEFPUSHBUTTON);
    key(VK_RETURN);
  } else
    CHECK(!"enter ignored");
}
/* fx-tabnav: modeless installer keys, skip/wrap, key ownership and explicit
 * focus management, in addition to the modal keyboard script above. */
static UINT nav_requested, nav_keys;
static LRESULT W32API nav_control(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_GETDLGCODE) return nav_requested;
  if (m == WM_KEYDOWN) { nav_keys++; return 0; }
  return DefWindowProcA(h,m,wp,lp);
}
static intptr_t W32API nav_dialog(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_INITDIALOG) { CheckRadioButton(h,103,105,103); return 1; }
  if (m == WM_COMMAND) { if (command_count < 256) commands[command_count++]=(UINT)wp; return 1; }
  return 0;
}
static void nav_send(HWND dlg, HWND target, UINT m, WPARAM wp) {
  MSG msg={.hwnd=target,.message=m,.wParam=wp}; CHECK(IsDialogMessageA(dlg,&msg));
}
static void test_tabnav_modeless(void) {
  HWND dlg=CreateDialogParamA(FIXTURE,(const char *)(uintptr_t)100,0,nav_dialog,0); CHECK(dlg);
  HWND name=GetDlgItem(dlg,101), edit=GetDlgItem(dlg,102), radio=GetDlgItem(dlg,103);
  HWND second=GetDlgItem(dlg,104), check=GetDlgItem(dlg,106);
  SetWindowTextA(edit,"destination");
  EnableWindow(edit,0);
  SendMessageA(dlg,WM_NEXTDLGCTL,(WPARAM)name,1); CHECK(GetFocus()==name);
  nav_send(dlg,name,WM_KEYDOWN,VK_TAB); CHECK(GetFocus()==radio);
  command_count=0; nav_send(dlg,radio,WM_KEYDOWN,VK_DOWN);
  CHECK(GetFocus()==second && got_command(104,BN_CLICKED));
  CHECK((GetWindowLongA(second,GWL_STYLE)&WS_TABSTOP) && !(GetWindowLongA(radio,GWL_STYLE)&WS_TABSTOP));
  nav_send(dlg,second,WM_KEYDOWN,VK_TAB); CHECK(GetFocus()==check);
  uint8_t keys[256]={0}; keys[VK_SHIFT]=0x80; CHECK(SetKeyboardState(keys));
  nav_send(dlg,check,WM_KEYDOWN,VK_TAB); CHECK(GetFocus()==second);
  memset(keys,0,sizeof(keys)); CHECK(SetKeyboardState(keys));
  CHECK(GetNextDlgGroupItem(dlg,radio,1)==GetDlgItem(dlg,105));
  CHECK(GetNextDlgGroupItem(dlg,GetDlgItem(dlg,105),0)==radio);
  ShowWindow(second,0); CHECK(GetNextDlgTabItem(dlg,name,0)==check); ShowWindow(second,5);
  EnableWindow(edit,1); nav_send(dlg,check,WM_SYSCHAR,'f'); CHECK(GetFocus()==edit);
  DWORD lo=99,hi=99; SendMessageA(edit,EM_GETSEL,(WPARAM)&lo,(LPARAM)&hi); CHECK(lo==0 && hi>0);
  SendMessageA(dlg,DM_SETDEFID,IDCANCEL,0);
  CHECK(SendMessageA(dlg,DM_GETDEFID,0,0)==(LRESULT)(IDCANCEL|(DC_HASDEFID<<16)));
  command_count=0; nav_send(dlg,edit,WM_KEYDOWN,VK_RETURN); CHECK(got_command(IDCANCEL,BN_CLICKED));
  command_count=0; nav_send(dlg,edit,WM_KEYDOWN,VK_ESCAPE); CHECK(got_command(IDCANCEL,BN_CLICKED));
  HWND last=GetDlgItem(dlg,IDCANCEL); CHECK(GetNextDlgTabItem(dlg,last,0)==name);
  CHECK(GetNextDlgTabItem(dlg,name,1)==last);
  CHECK(GetNextDlgGroupItem(dlg,0,1)==last);
  EnableWindow(last,0); CHECK(GetNextDlgGroupItem(dlg,0,1)==GetDlgItem(dlg,IDOK));
  command_count=0; nav_send(dlg,edit,WM_KEYDOWN,VK_RETURN); CHECK(!command_count);
  EnableWindow(last,1);
  HWND group=CreateWindowExA(0,"BUTTON","&Extra",WS_CHILD|WS_VISIBLE|BS_GROUPBOX,1,1,40,40,dlg,(HMENU)801,FIXTURE,0);
  HWND no_tab=CreateWindowExA(0,"EDIT","",WS_CHILD|WS_VISIBLE,2,2,20,20,dlg,(HMENU)802,FIXTURE,0);
  HWND tab=CreateWindowExA(0,"EDIT","",WS_CHILD|WS_VISIBLE|WS_TABSTOP,3,3,20,20,dlg,(HMENU)803,FIXTURE,0);
  CHECK(group && no_tab && tab); nav_send(dlg,edit,WM_SYSCHAR,'e'); CHECK(GetFocus()==tab);
  DestroyWindow(group); DestroyWindow(no_tab); DestroyWindow(tab);
  WNDCLASSA cls={.lpfnWndProc=nav_control,.hInstance=FIXTURE,.lpszClassName="Tab requester"}; CHECK(RegisterClassA(&cls));
  HWND own=CreateWindowExA(0,"Tab requester","",WS_CHILD|WS_VISIBLE|WS_TABSTOP,1,1,20,20,dlg,(HMENU)800,FIXTURE,0); CHECK(own);
  SetFocus(own); nav_keys=0; nav_requested=DLGC_WANTTAB;
  nav_send(dlg,own,WM_KEYDOWN,VK_TAB); CHECK(GetFocus()==own && nav_keys==1);
  nav_requested=DLGC_WANTALLKEYS; command_count=0;
  nav_send(dlg,own,WM_KEYDOWN,VK_RETURN); nav_send(dlg,own,WM_KEYDOWN,VK_ESCAPE);
  CHECK(GetFocus()==own && nav_keys==3 && !command_count);
  nav_requested=0; nav_send(dlg,own,WM_KEYDOWN,VK_TAB); CHECK(GetFocus()==name);
  DestroyWindow(dlg); CHECK(UnregisterClassA("Tab requester",FIXTURE));
}
static void test_keyboard(void) {
  keyboard_owner = owner_window("Owner", WS_CAPTION | 0x80000u, 600, 420);
  script(keyboard_script);
  intptr_t r = DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)100,
                               keyboard_owner, record_proc, 0);
  CHECK(r == 42 && got_command(IDOK, BN_CLICKED));
  CHECK(IsWindowEnabled(keyboard_owner) && seen(WM_ENTERIDLE));
  script(escape_script);
  r = DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)100, keyboard_owner,
                      record_proc, 0);
  CHECK(r == IDCANCEL);
  script(defid_script);
  r = DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)100, keyboard_owner,
                      record_proc, 0);
  CHECK(r == IDCANCEL);
  /* A missing template fails with -1. */
  CHECK(DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)999, keyboard_owner,
                        record_proc, 0) == -1);
  script(0);
  DestroyWindow(keyboard_owner);
  test_tabnav_modeless();
}

/* ---- EDIT ------------------------------------------------------------- */
static UINT edit_changes, edit_maxtext;
static LRESULT W32API edit_parent(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_COMMAND && (wp >> 16) == EN_CHANGE)
    edit_changes++;
  if (m == WM_COMMAND && (wp >> 16) == EN_MAXTEXT)
    edit_maxtext++;
  return DefWindowProcA(h, m, wp, lp);
}
static HWND make_edit(HWND parent, DWORD style, int id, int w, int h) {
  HWND e = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                           WS_CHILD | WS_VISIBLE | style, 8, 8 + (id % 10) * 30,
                           w, h, parent, (HANDLE)(uintptr_t)id, FIXTURE, 0);
  CHECK(e);
  return e;
}
static void type(HWND e, const char *s) {
  for (; *s; s++)
    SendMessageA(e, WM_CHAR, (uint8_t)*s, 1);
}
static unsigned context_count, context_idle, context_command, context_disabled;
static LPARAM context_position;
static WPARAM context_target;
static WNDPROC context_edit_previous;
static HMENU context_active_menu;
static LRESULT W32API context_probe(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if (m==WM_CONTEXTMENU) { context_count++; context_position=lp; context_target=wp; return 0; }
  return DefWindowProcA(h,m,wp,lp);
}
static LRESULT W32API context_edit_probe(HWND h,UINT m,WPARAM wp,LPARAM lp) {
  if (m==WM_CONTEXTMENU) { context_count++; context_position=lp; context_target=wp; }
  if (m==WM_INITMENU) context_active_menu=(HMENU)wp;
  if (m==WM_ENTERIDLE) {
    CHECK(context_idle++==0);
    HMENU menu=context_active_menu;
    CHECK(menu && GetMenuItemCount(menu)==6);
    for (unsigned i=1;i<=6;i++) if(context_disabled&(1u<<i))
      CHECK(GetMenuState(menu,i,MF_BYCOMMAND)&MF_GRAYED);
    if (context_command) {
      MENUITEMINFOA item={.cbSize=sizeof(item),.fMask=MIIM_STATE};
      CHECK(GetMenuItemInfoA(menu,context_command,0,&item));
      if (item.fState&MF_GRAYED) fprintf(stderr,"context command disabled: %u state=%u\n",context_command,item.fState);
      CHECK(!(item.fState&MF_GRAYED));
      /* Mnemonics select the command through the real modal menu loop. */
      static const char mnemonic[]={'u','t','c','p','d','a'};
      PostMessageA(h,WM_CHAR,mnemonic[context_command-1],1);
    } else PostMessageA(h,WM_KEYDOWN,VK_ESCAPE,1);
    return 0;
  }
  return CallWindowProcA(context_edit_previous,h,m,wp,lp);
}
static void context_key(HWND h,unsigned scan,int down,UINT message,UINT vk) {
  struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=(int)scan,.value=down,.monotonic_ns=9000000000ull};
  u32_input(u32_window(h),&e);
  MSG msg; CHECK(PeekMessageA(&msg,h,WM_KEYDOWN,WM_SYSKEYUP,PM_REMOVE));
  CHECK(msg.message==message && msg.wParam==vk);
  CHECK(((msg.lParam>>16)&255)==(scan&255));
  CHECK(!!(msg.lParam&(1u<<24))==!!(scan&0x100));
  DispatchMessageA(&msg);
}
static void test_context_keys(void) {
  WNDCLASSA wc={.lpfnWndProc=context_probe,.lpszClassName="Context probe"};
  CHECK(RegisterClassA(&wc));
  HWND h=CreateWindowExA(0,wc.lpszClassName,"Context",WS_VISIBLE|WS_CAPTION,0,0,300,200,0,0,FIXTURE,0);
  CHECK(h);SetFocus(h);discard();u32_clear_input();context_count=0;
  /* Reused Wine comctl32 EDIT loads USER's EDITMENU with these positions
   * and dispatches these six message IDs from TrackPopupMenu's return. */
  HMENU edit_resource=LoadMenuA(FIXTURE,"EDITMENU");
  HMENU edit_popup=GetSubMenu(edit_resource,0);CHECK(edit_popup && GetMenuItemCount(edit_popup)==8);
  static const UINT positions[]={0,2,3,4,5,7},ids[]={EM_UNDO,0x300,0x301,0x302,0x303,EM_SETSEL};
  for(unsigned i=0;i<6;i++) CHECK(GetMenuItemID(edit_popup,positions[i])==ids[i]);
  CHECK(DestroyMenu(edit_resource));
  context_key(h,0x15d,1,WM_KEYDOWN,VK_APPS);CHECK(!context_count);
  context_key(h,0x15d,0,WM_KEYUP,VK_APPS);
  CHECK(context_count==1 && context_position==(LPARAM)-1 && context_target==(WPARAM)h);
  context_key(h,0x2a,1,WM_KEYDOWN,VK_SHIFT);
  context_key(h,0x44,1,WM_SYSKEYDOWN,VK_F10);
  CHECK(context_count==2 && context_position==(LPARAM)-1);
  context_key(h,0x44,0,WM_SYSKEYUP,VK_F10);context_key(h,0x2a,0,WM_KEYUP,VK_SHIFT);
  HWND e=make_edit(h,ES_AUTOHSCROLL,1,200,24);
  context_edit_previous=(WNDPROC)(uintptr_t)(DWORD)SetWindowLongA(e,GWL_WNDPROC,(LONG)(uintptr_t)context_edit_probe);
  CHECK(context_edit_previous);SetFocus(e);discard();
  const unsigned commands[]={6,3,2,1,5,1,4};
  SetWindowTextA(e,"alpha");
  for (unsigned k=0;k<sizeof(commands)/sizeof(commands[0]);k++) {
    context_command=commands[k];context_idle=0;
    if (context_command==4 || context_command==5) SendMessageA(e,EM_SETSEL,0,-1);
    context_key(e,0x15d,1,WM_KEYDOWN,VK_APPS);
    context_key(e,0x15d,0,WM_KEYUP,VK_APPS);
    CHECK(context_position==(LPARAM)-1 && context_target==(WPARAM)e && context_idle==1);
    char text[32];GetWindowTextA(e,text,sizeof(text));
    CHECK(!strcmp(text,context_command==2 || context_command==5 ? "" : "alpha"));
  }
  context_command=0;context_idle=0;
  SendMessageA(e,WM_RBUTTONUP,0,5|(7<<16));CHECK(context_idle==1 && context_position!=(LPARAM)-1);
  SendMessageA(e,EM_SETREADONLY,1,0);SendMessageA(e,EM_SETSEL,0,-1);
  context_disabled=(1u<<1)|(1u<<2)|(1u<<4)|(1u<<5);context_idle=0;
  SendMessageA(e,WM_CONTEXTMENU,(WPARAM)e,-1);CHECK(context_idle==1);
  SendMessageA(e,EM_SETREADONLY,0,0);SendMessageA(e,EM_SETPASSWORDCHAR,'*',0);
  context_disabled=(1u<<2)|(1u<<3);context_idle=0;
  SendMessageA(e,WM_CONTEXTMENU,(WPARAM)e,-1);CHECK(context_idle==1);
  context_disabled=0;EnableWindow(e,0);context_idle=0;
  SendMessageA(e,WM_CONTEXTMENU,(WPARAM)e,-1);CHECK(!context_idle);
  DestroyWindow(h);u32_clear_input();discard();
  puts("PASS fx-keys2 VK_APPS scan/down/up, Shift+F10 context sequence, EDIT six commands and right-click menu");
}
static void test_edit(void) {
  test_context_keys();
  WNDCLASSA c = {.lpfnWndProc = edit_parent,
                 .hbrBackground = (HBRUSH)(uintptr_t)(COLOR_BTNFACE + 1),
                 .lpszClassName = "Edit Parent"};
  CHECK(RegisterClassA(&c));
  HWND parent = CreateWindowExA(0, "Edit Parent", "Edits",
                                WS_CAPTION | WS_VISIBLE, 20, 40, 400, 360, 0, 0,
                                FIXTURE, 0);
  CHECK(parent);
  const struct u32_graphics *g = u32_graphics();
  struct u32_logfont lf = {0};
  lf.height = -11;
  strcpy(lf.face, "MS Sans Serif");
  HFONT font = (HFONT)(uintptr_t)g->font_indirect(&lf);
  const struct u32_font_info *f = u32_font_info(font);
  CHECK(f->measured && f->height == 13);
  HWND e = make_edit(parent, ES_AUTOHSCROLL | WS_TABSTOP, 1, 200, 21);
  SendMessageA(e, WM_SETFONT, (WPARAM)font, 0);
  SetFocus(e);
  edit_changes = 0;
  type(e, "Hello");
  char text[256];
  GetWindowTextA(e, text, sizeof(text));
  CHECK(!strcmp(text, "Hello") && edit_changes == 5);
  POINT caret;
  CHECK(GetCaretPos(&caret));
  RECT format;
  SendMessageA(e, EM_GETRECT, 0, (LPARAM)&format);
  CHECK(caret.x == format.left + u32_text_width(f, "Hello", 5));
  CHECK(caret.y == format.top);
  /* fx-caretblink: the production caret inverter follows the setting,
   * restarts even at an unchanged position, and stops when deactivated. */
  CHECK(SetForegroundWindow(parent));u32_activate(u32_window(parent),1,1);SetFocus(e);
  CHECK(GetForegroundWindow()==parent && GetFocus()==e);
  /* Finish the initial page before checking its published caret pixels.
   * First-show backing deliberately keeps queued control paints private. */
  drain(parent);u32_flush_now();
  CHECK(!u32_root(u32_window(e))->paint_first_show);
  UINT saved_blink=GetCaretBlinkTime();
  CHECK(SetCaretBlinkTime(100));CHECK(GetCaretBlinkTime()==100);
  CHECK(SetCaretPos(caret.x,caret.y));
  struct u32_window *caret_root=u32_root(u32_window(e));
  POINT caret_origin=u32_origin(u32_window(e)),caret_surface=u32_surface_origin(caret_root);
  uint32_t *caret_pixel=(uint32_t *)((uint8_t *)caret_root->surface.pixels+
      (caret_origin.y-caret_surface.y+caret.y)*caret_root->surface.pitch)+caret_origin.x-caret_surface.x+caret.x;
  uint32_t caret_visible=*caret_pixel;
  ui_kernel_pause(100);u32_caret_sync();CHECK(*caret_pixel!=caret_visible);
  CHECK(SetCaretPos(caret.x,caret.y));CHECK(*caret_pixel==caret_visible);
  CHECK(SetCaretBlinkTime(0xffffffffu));ui_kernel_pause(1000);u32_caret_sync();
  CHECK(GetCaretBlinkTime()==0xffffffffu && *caret_pixel==caret_visible);
  SetFocus(parent);u32_caret_sync();CHECK(*caret_pixel!=caret_visible);
  SetFocus(e);CHECK(SetCaretBlinkTime(saved_blink));
  puts("TRACE caret blink: configured interval, same-position restart, steady and focus suppression");

  /* Shift+Left selects; typing replaces; one-step undo. */
  uint8_t keys[256] = {0};
  keys[VK_SHIFT] = 0x80;
  SetKeyboardState(keys);
  SendMessageA(e, WM_KEYDOWN, VK_LEFT, 1);
  SendMessageA(e, WM_KEYDOWN, VK_LEFT, 1);
  keys[VK_SHIFT] = 0;
  SetKeyboardState(keys);
  DWORD a = 0, b = 0;
  SendMessageA(e, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
  CHECK(a == 3 && b == 5);
  type(e, "p!");
  GetWindowTextA(e, text, sizeof(text));
  CHECK(!strcmp(text, "Help!"));
  CHECK(SendMessageA(e, EM_CANUNDO, 0, 0));
  SendMessageA(e, EM_UNDO, 0, 0);
  GetWindowTextA(e, text, sizeof(text));
  CHECK(!strcmp(text, "Help"));
  /* Home/End, Delete, Backspace and the clipboard. */
  SendMessageA(e, WM_KEYDOWN, VK_HOME, 1);
  SendMessageA(e, WM_KEYDOWN, VK_DELETE, 1);
  SendMessageA(e, WM_KEYDOWN, VK_END, 1);
  SendMessageA(e, WM_CHAR, VK_BACK, 1);
  GetWindowTextA(e, text, sizeof(text));
  CHECK(!strcmp(text, "el"));
  SendMessageA(e, EM_SETSEL, 0, -1);
  SendMessageA(e, 0x301, 0, 0);
  SendMessageA(e, EM_SETSEL, 2, 2);
  SendMessageA(e, 0x302, 0, 0);
  GetWindowTextA(e, text, sizeof(text));
  CHECK(!strcmp(text, "elel"));
  /* EM_LIMITTEXT and EN_MAXTEXT. */
  SendMessageA(e, EM_LIMITTEXT, 6, 0);
  edit_maxtext = 0;
  SendMessageA(e, EM_SETSEL, 4, 4);
  type(e, "xyz");
  GetWindowTextA(e, text, sizeof(text));
  CHECK(!strcmp(text, "elelxy") && edit_maxtext == 1);
  CHECK(SendMessageA(e, EM_GETLIMITTEXT, 0, 0) == 6);
  /* Password, read-only and number edits. */
  HWND pass = make_edit(parent, ES_PASSWORD | ES_AUTOHSCROLL, 2, 200, 21);
  type(pass, "secret");
  GetWindowTextA(pass, text, sizeof(text));
  CHECK(!strcmp(text, "secret") && SendMessageA(pass, EM_GETPASSWORDCHAR, 0, 0) == '*');
  HWND ro = make_edit(parent, ES_READONLY | ES_AUTOHSCROLL, 3, 200, 21);
  SetWindowTextA(ro, "fixed");
  type(ro, "zz");
  GetWindowTextA(ro, text, sizeof(text));
  CHECK(!strcmp(text, "fixed"));
  SendMessageA(ro, EM_SETREADONLY, 0, 0);
  type(ro, "!");
  HWND number = make_edit(parent, ES_NUMBER | ES_AUTOHSCROLL, 4, 200, 21);
  type(number, "a1b2");
  GetWindowTextA(number, text, sizeof(text));
  CHECK(!strcmp(text, "12"));
  /* Without ES_AUTOHSCROLL a single-line edit refuses text that does not fit. */
  HWND narrow = make_edit(parent, 0, 5, 40, 21);
  SendMessageA(narrow, WM_SETFONT, (WPARAM)font, 0);
  type(narrow, "abcdefghijklmnop");
  CHECK(GetWindowTextLengthA(narrow) < 16 && GetWindowTextLengthA(narrow) > 2);
  /* Multi-line: line arithmetic, CR LF, scrolling. */
  HWND multi = make_edit(parent, ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN |
                                     WS_VSCROLL,
                         6, 200, 60);
  SendMessageA(multi, WM_SETFONT, (WPARAM)font, 0);
  SetWindowTextA(multi, "line one\r\nline two\r\nthird");
  CHECK(SendMessageA(multi, EM_GETLINECOUNT, 0, 0) == 3);
  CHECK(SendMessageA(multi, EM_LINEINDEX, 1, 0) == 10);
  CHECK(SendMessageA(multi, EM_LINELENGTH, 10, 0) == 8);
  CHECK(SendMessageA(multi, EM_LINEFROMCHAR, 21, 0) == 2);
  char line[16];
  w32_put16(line, sizeof(line));
  CHECK(SendMessageA(multi, EM_GETLINE, 2, (LPARAM)line) == 5);
  line[5] = 0;
  CHECK(!strcmp(line, "third"));
  SendMessageA(multi, EM_SETSEL, 26, 26);
  SendMessageA(multi, WM_CHAR, '\r', 1);
  type(multi, "4");
  for (UINT i = 5; i < 12; i++) {
    SendMessageA(multi, WM_CHAR, '\r', 1);
    SendMessageA(multi, WM_CHAR, '0' + i % 10, 1);
  }
  CHECK(SendMessageA(multi, EM_GETLINECOUNT, 0, 0) == 11);
  CHECK(SendMessageA(multi, EM_GETFIRSTVISIBLELINE, 0, 0) > 0);
  SCROLLINFO s = {sizeof(s), SIF_ALL, 0, 0, 0, 0, 0};
  CHECK(GetScrollInfo(multi, SB_VERT, &s) && s.nMax == 10 && s.nPage >= 3);
  RECT mc;
  GetClientRect(multi, &mc);
  CHECK(mc.right == 200 - 4 - 16);
  /* Caret follows focus. */
  SetFocus(multi);
  CHECK(GetCaretPos(&caret));
  SetFocus(e);
  drain(0);
  DestroyWindow(parent);
  g->delete_object(U32_PTR(font));
}

/* ---- LISTBOX / COMBOBOX / SCROLLBAR ------------------------------------ */
static UINT list_notifications[64], list_notification_count, drawitems,
    measured;
static MEASUREITEMSTRUCT last_measure;
static DRAWITEMSTRUCT last_draw, last_list_draw; /* round 6: the last one of a list item */
static UINT list_drawitems;
static BOOL measure_destroys; /* fx-claude-w32ui review P1: WM_MEASUREITEM destroys its own window */
static LRESULT W32API list_parent(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_COMMAND && list_notification_count < 64)
    list_notifications[list_notification_count++] = (UINT)wp;
  if (m == WM_DRAWITEM) {
    last_draw = *(const DRAWITEMSTRUCT *)lp;
    drawitems++;
    if (!(last_draw.itemState & 0x1000u /* ODS_COMBOBOXEDIT */))
      last_list_draw = last_draw, list_drawitems++;
  }
  if (m == WM_MEASUREITEM && measure_destroys) {
    measured++;
    DestroyWindow(h);
    return 1;
  }
  if (m == WM_MEASUREITEM) {
    MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)lp;
    /* itemID -1 (a fixed-height measure at creation) counts as item 0. */
    mi->itemHeight = 20 + (mi->itemID == (UINT)-1 ? 0 : mi->itemID % 3);
    last_measure = *mi;
    measured++;
    return 1;
  }
  if (m == WM_HSCROLL && list_notification_count < 64)
    list_notifications[list_notification_count++] = 0xa0000u | (UINT)(wp & 0xffff);
  return DefWindowProcA(h, m, wp, lp);
}
static BOOL notified(UINT id, UINT code) {
  for (UINT i = 0; i < list_notification_count; i++)
    if (list_notifications[i] == (id | (code << 16)))
      return 1;
  return 0;
}
/* fx-bc-w32q: CBN_EDITCHANGE/CBN_EDITUPDATE and EN_CHANGE report user
 * actions. Programmatic text (WM_SETTEXT on a multiline edit or on a
 * combo's edit, the combo's own CB_SETCURSEL synchronisation) notifies
 * nothing: Microsoft EN_CHANGE/CBN_EDITCHANGE remarks; Wine 10.0
 * edit.c EDIT_WM_SetText, combo.c CBUpdateEdit/CBF_NOEDITNOTIFY. The
 * parent reacts as Wine COMDLG32's ChooseFont does (CFn_WMCommand): an
 * exact match typed in the edit selects the list entry with CB_SETCURSEL.
 * Before the fix this reentered CBN_EDITCHANGE without bound (an 8 MiB
 * stack overflow in the Font dialog); the guard bounds the old failure. */
static UINT combo_edit_changes, combo_edit_updates, combo_edit_depth,
    combo_edit_max_depth;
static LRESULT W32API combo_edit_parent(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_COMMAND && (wp & 0xffff) == 41 && (wp >> 16) == 6)
    combo_edit_updates++;
  if (m == WM_COMMAND && (wp & 0xffff) == 41 && (wp >> 16) == CBN_EDITCHANGE) {
    combo_edit_changes++;
    if (++combo_edit_depth > combo_edit_max_depth)
      combo_edit_max_depth = combo_edit_depth;
    if (combo_edit_depth < 8) {
      char typed[64], item[64];
      GetWindowTextA((HWND)lp, typed, sizeof(typed));
      LRESULT at = SendMessageA((HWND)lp, CB_FINDSTRING, (WPARAM)-1, (LPARAM)typed);
      if (at != CB_ERR) {
        SendMessageA((HWND)lp, CB_GETLBTEXT, (WPARAM)at, (LPARAM)item);
        if (!strcmp(item, typed)) {
          SendMessageA((HWND)lp, CB_SETCURSEL, (WPARAM)at, 0);
          SendMessageA((HWND)lp, CB_SETEDITSEL, 0, -1);
        }
      }
    }
    combo_edit_depth--;
    return 0;
  }
  if (m == WM_COMMAND && (wp & 0xffff) == 42 && (wp >> 16) == EN_CHANGE)
    edit_changes++;
  return DefWindowProcA(h, m, wp, lp);
}
static void test_programmatic_edit_notifications(void) {
  WNDCLASSA c = {.lpfnWndProc = combo_edit_parent,
                 .hbrBackground = (HBRUSH)(uintptr_t)(COLOR_BTNFACE + 1),
                 .lpszClassName = "Combo Edit Parent"};
  CHECK(RegisterClassA(&c));
  HWND parent = CreateWindowExA(0, "Combo Edit Parent", "Font", WS_CAPTION | WS_VISIBLE,
                                20, 40, 400, 300, 0, 0, FIXTURE, 0);
  CHECK(parent);
  for (int pass = 0; pass < 2; pass++) {
    DWORD style = pass ? CBS_SIMPLE : CBS_DROPDOWN;
    HWND combo = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | style,
                                 8, 8, 160, 120, parent, (HANDLE)41, FIXTURE, 0);
    CHECK(combo && GetDlgItem(combo, 1001));
    SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"Arial");
    SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"Courier");
    combo_edit_changes = combo_edit_updates = combo_edit_max_depth = 0;
    CHECK(SendMessageA(combo, CB_SETCURSEL, 1, 0) == 1);
    CHECK(SendMessageA(combo, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)"Ari") == 0);
    CHECK(SetWindowTextA(combo, "Courier"));
    CHECK(SetWindowTextA(GetDlgItem(combo, 1001), "Arial"));
    SendMessageA(combo, CB_RESETCONTENT, 0, 0);
    CHECK(combo_edit_changes == 0 && combo_edit_updates == 0);
    SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"Arial");
    SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"Courier");
    SetWindowTextA(combo, "");
    /* Typing is a user action: one notification per character, including
     * the final one whose exact match makes the parent select the item. */
    HWND edit = GetDlgItem(combo, 1001);
    SetFocus(edit);
    type(edit, "Arial");
    char text[64];
    GetWindowTextA(combo, text, sizeof(text));
    CHECK(combo_edit_changes == 5 && combo_edit_updates == 5);
    CHECK(combo_edit_max_depth == 1);
    CHECK(SendMessageA(combo, CB_GETCURSEL, 0, 0) == 0 && !strcmp(text, "Arial"));
    DestroyWindow(combo);
  }
  /* WM_SETTEXT: single-line edits notify; multiline edits do not. */
  HWND single = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                8, 140, 160, 21, parent, (HANDLE)42, FIXTURE, 0);
  edit_changes = 0;
  CHECK(SetWindowTextA(single, "one line") && edit_changes == 1);
  DestroyWindow(single);
  HWND multi = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | ES_MULTILINE,
                               8, 170, 160, 60, parent, (HANDLE)42, FIXTURE, 0);
  edit_changes = 0;
  CHECK(SetWindowTextA(multi, "first\r\nsecond") && edit_changes == 0);
  SetFocus(multi);
  type(multi, "x");
  CHECK(edit_changes == 1);
  DestroyWindow(multi);
  DestroyWindow(parent);
}
/* fx-bc-w32q: GetComboBoxInfo (Windows 98 USER; Wine 10.0 user32
 * combo.c COMBO_GetComboBoxInfo), which Wine COMCTL32 ComboBoxEx uses to
 * reach its combo box parts. */
typedef struct {
  DWORD cbSize;
  RECT rcItem, rcButton;
  DWORD stateButton;
  HWND hwndCombo, hwndItem, hwndList;
} test_comboboxinfo;
BOOL W32API GetComboBoxInfo(HWND, test_comboboxinfo *);
DWORD W32API GetListBoxInfo(HWND);
UINT W32API RealGetWindowClassA(HWND, char *, UINT);
HANDLE W32API SetWindowsHookA(int, HOOKPROC);
BOOL W32API UnhookWindowsHook(int, HOOKPROC);
int W32API DdeCmpStringHandles(uintptr_t, uintptr_t);
/* DdeInitializeA, DdeCreateStringHandleA and DdeUninitialize are declared
 * by the production USER replay this harness includes (user32_test.c). */
static void *W32API cmp_dde_callback(UINT a, UINT b, void *c, uintptr_t d, uintptr_t e,
                                     void *f, uintptr_t g, uintptr_t h) {
  (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h;
  return 0;
}
static unsigned old_hook_creates;
static LRESULT W32API old_cbt_hook(int code, WPARAM wp, LPARAM lp) {
  (void)wp; (void)lp;
  if (code == 3 /* HCBT_CREATEWND */)
    old_hook_creates++;
  return 0;
}
static void test_combo_box_info(void) {
  WNDCLASSA c = {.lpfnWndProc = DefWindowProcA,
                 .hbrBackground = (HBRUSH)(uintptr_t)(COLOR_BTNFACE + 1),
                 .lpszClassName = "Combo Info Parent"};
  CHECK(RegisterClassA(&c));
  HWND parent = CreateWindowExA(0, "Combo Info Parent", "Info", WS_CAPTION | WS_VISIBLE,
                                20, 40, 400, 300, 0, 0, FIXTURE, 0);
  HWND drop = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWN,
                              8, 8, 160, 120, parent, (HANDLE)51, FIXTURE, 0);
  HWND simple = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_SIMPLE,
                                180, 8, 160, 120, parent, (HANDLE)52, FIXTURE, 0);
  HWND list = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                              8, 150, 160, 120, parent, (HANDLE)53, FIXTURE, 0);
  CHECK(parent && drop && simple && list);
  SendMessageA(drop, CB_ADDSTRING, 0, (LPARAM)"one");
  test_comboboxinfo info = {.cbSize = sizeof(info)};
  CHECK(GetComboBoxInfo(drop, &info));
  RECT client;
  GetClientRect(drop, &client);
  CHECK(info.hwndCombo == drop && info.hwndItem == GetDlgItem(drop, 1001));
  /* fx-bc-w32q round 5: the drop-down list window exists before the first
   * drop (Wine 10.0 combo.c COMBO_Create) and stays after it, hidden. */
  CHECK(info.rcButton.right <= client.right && info.rcButton.left > info.rcItem.left &&
        info.rcItem.right <= info.rcButton.left && info.stateButton == 0 && info.hwndList &&
        IsWindow(info.hwndList) && !IsWindowVisible(info.hwndList));
  SendMessageA(drop, CB_SHOWDROPDOWN, 1, 0);
  CHECK(GetComboBoxInfo(drop, &info) && info.hwndList && info.stateButton == 0x0008u);
  SendMessageA(drop, CB_SHOWDROPDOWN, 0, 0);
  CHECK(GetComboBoxInfo(simple, &info) && info.stateButton == 0x8000u &&
        info.hwndItem && IsRectEmpty(&info.rcButton));
  CHECK(GetComboBoxInfo(list, &info) && !info.hwndItem && info.hwndCombo == list);
  info.cbSize = 0;
  SetLastError(0);
  CHECK(!GetComboBoxInfo(list, &info) && GetLastError() == 87);
  info.cbSize = sizeof(info);
  CHECK(!GetComboBoxInfo(parent, &info));
  /* The other Windows 98 USER exports the upstream conformance programs
   * import: GetListBoxInfo, RealGetWindowClassA, the Windows 3.x hook calls
   * and DdeCmpStringHandles. */
  HWND box = CreateWindowExA(0, "LISTBOX", "", WS_CHILD | WS_VISIBLE, 180, 150, 120, 100,
                             parent, (HANDLE)54, FIXTURE, 0);
  CHECK(box);
  int item = (int)SendMessageA(box, LB_GETITEMHEIGHT, 0, 0);
  RECT inside;
  GetClientRect(box, &inside);
  CHECK(item > 0 && GetListBoxInfo(box) == (DWORD)(inside.bottom / item) && !GetListBoxInfo(parent));
  char name[32];
  CHECK(RealGetWindowClassA(drop, name, sizeof(name)) == 8 && !strcmp(name, "ComboBox"));
  HANDLE hook = SetWindowsHookA(5 /* WH_CBT */, old_cbt_hook);
  CHECK(hook != NULL);
  HWND hooked = CreateWindowExA(0, "BUTTON", "hooked", WS_CHILD, 0, 0, 10, 10, parent, 0, FIXTURE, 0);
  CHECK(hooked && old_hook_creates == 1);
  CHECK(UnhookWindowsHook(5, old_cbt_hook) && !UnhookWindowsHook(5, old_cbt_hook));
  DestroyWindow(hooked);
  hooked = CreateWindowExA(0, "BUTTON", "unhooked", WS_CHILD, 0, 0, 10, 10, parent, 0, FIXTURE, 0);
  CHECK(hooked && old_hook_creates == 1);
  DWORD dde = 0;
  CHECK(DdeInitializeA(&dde, cmp_dde_callback, 0x10 /* APPCMD_CLIENTONLY */, 0) == 0);
  uintptr_t alpha = DdeCreateStringHandleA(dde, "Alpha", 0), beta = DdeCreateStringHandleA(dde, "beta", 0);
  CHECK(alpha && beta && DdeCmpStringHandles(alpha, beta) == -1 &&
        DdeCmpStringHandles(beta, alpha) == 1 && DdeCmpStringHandles(alpha, alpha) == 0 &&
        DdeCmpStringHandles(0, alpha) == -1 && DdeCmpStringHandles(alpha, 0) == 1);
  CHECK(DdeUninitialize(dde));
  DestroyWindow(parent);
}
/* fx-bc-w32q round 2: Windows 98 synthesized input (keybd_event,
 * SendInput), WinEvents (SetWinEventHook/UnhookWinEvent and the events USER
 * raises) and GetMenuBarInfo. */
void W32API keybd_event(uint8_t, uint8_t, DWORD, uintptr_t);
UINT W32API SendInput(UINT, const void *, int);
typedef void(W32API *test_wineventproc)(HANDLE, DWORD, HWND, LONG, LONG, DWORD, DWORD);
HANDLE W32API SetWinEventHook(DWORD, DWORD, HINSTANCE, test_wineventproc, DWORD, DWORD, DWORD);
BOOL W32API UnhookWinEvent(HANDLE);
typedef struct { DWORD cbSize; RECT rcBar; HMENU hMenu; HWND hwndMenu; DWORD flags; } test_menubarinfo;
BOOL W32API GetMenuBarInfo(HWND, LONG, LONG, test_menubarinfo *);
static DWORD win_events[64], win_event_count;
static HWND win_event_window[64];
static void W32API record_win_event(HANDLE hook, DWORD event, HWND h, LONG object, LONG child,
                                    DWORD thread, DWORD time) {
  (void)hook; (void)object; (void)child; (void)thread; (void)time;
  if (win_event_count < 64) {
    win_event_window[win_event_count] = h;
    win_events[win_event_count++] = event;
  }
}
static BOOL saw_win_event(DWORD event, HWND h) {
  for (DWORD i = 0; i < win_event_count; i++)
    if (win_events[i] == event && win_event_window[i] == h)
      return 1;
  return 0;
}
static void drain_input(void) {
  MSG msg;
  while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
}
static void test_win98_input_and_events(void) {
  WNDCLASSA c = {.lpfnWndProc = DefWindowProcA,
                 .hbrBackground = (HBRUSH)(uintptr_t)(COLOR_BTNFACE + 1),
                 .lpszClassName = "Input Parent"};
  CHECK(RegisterClassA(&c));
  HANDLE hook = SetWinEventHook(1, 0x7fffffff, 0, record_win_event, 0, 0, 0);
  CHECK(hook != NULL);
  CHECK(!SetWinEventHook(10, 5, 0, record_win_event, 0, 0, 0) && GetLastError() == 1426);
  HWND parent = CreateWindowExA(0, "Input Parent", "Input", WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                                20, 40, 400, 300, 0, 0, FIXTURE, 0);
  /* OUTOFCONTEXT events are dispatched by the registering message loop. */
  drain_input();
  CHECK(parent && saw_win_event(0x8000, parent));
  HWND edit = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE, 8, 8, 200, 22, parent,
                              (HANDLE)61, FIXTURE, 0);
  drain_input();
  CHECK(edit && saw_win_event(0x8000, edit));
  SetActiveWindow(parent);
  SetFocus(edit);
  drain_input();
  CHECK(saw_win_event(0x8005, edit));
  drain_input();
  /* keybd_event: 'C' down/up (VK and scan code); SendInput: 'I' and a
   * KEYEVENTF_UNICODE character. */
  keybd_event('C', 0, 0, 0);
  keybd_event('C', 0, 2 /* KEYUP */, 0);
  uint8_t inputs[4 * 28] = {0};
  w32_put32(inputs, 1); inputs[4] = 'I';
  w32_put32(inputs + 28, 1); inputs[32] = 'I'; w32_put32(inputs + 36, 2);
  w32_put32(inputs + 56, 1); w32_put16(inputs + 62, '!'); w32_put32(inputs + 64, 4 /* UNICODE */);
  w32_put32(inputs + 84, 1); w32_put16(inputs + 90, '!'); w32_put32(inputs + 92, 6 /* UNICODE | KEYUP */);
  CHECK(SendInput(4, inputs, 28) == 4);
  CHECK(SendInput(1, inputs, 24) == 0 && GetLastError() == 87);
  uint8_t invalid[28]; memcpy(invalid,inputs+56,sizeof(invalid));
  w32_put16(invalid+4,'A');
  CHECK(!SendInput(1,invalid,28) && GetLastError()==87); /* Unicode requires vk=0. */
  w32_put16(invalid+4,0); w32_put32(invalid+8,5);
  CHECK(!SendInput(1,invalid,28) && GetLastError()==87); /* No EXTENDEDKEY combination. */
  MSG msg;
  CHECK(!PeekMessageA(&msg,0,WM_CHAR,WM_CHAR,PM_NOREMOVE));
  unsigned packet_down=0,packet_up=0;
  while (PeekMessageA(&msg,0,0,0,PM_REMOVE)) {
    if (msg.wParam==0xe7 && msg.message==WM_KEYDOWN) packet_down++;
    if (msg.wParam==0xe7 && msg.message==WM_KEYUP) packet_up++;
    TranslateMessage(&msg); DispatchMessageA(&msg);
  }
  CHECK(packet_down==1 && packet_up==1);
  char text[32];
  GetWindowTextA(edit, text, sizeof(text));
  if (strcmp(text,"ci!")) fprintf(stderr,"synthesized edit text: '%s'\n",text);
  CHECK(!strcmp(text, "ci!"));
  win_event_count = 0;
  CHECK(SetWindowTextA(parent, "Renamed"));
  drain_input(); CHECK(saw_win_event(0x800C, parent));
  CHECK(SetWindowPos(parent, 0, 30, 50, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  drain_input(); CHECK(saw_win_event(0x800B, parent));
  /* GetMenuBarInfo, fx-syscolor round 5: the Windows results Wine 10.0
   * dlls/user32/tests/menu.c test_getmenubarinfo records, its todo_wine check
   * included. Without a menu, with an unknown object or an item out of range
   * the call fails and leaves the last error alone; a wrong cbSize is
   * ERROR_INVALID_PARAMETER; OBJID_CLIENT on a window that is not a popup
   * menu is ERROR_INVALID_MENU_HANDLE; a bar without items is (0,0)-(0,0). */
  test_menubarinfo info = {.cbSize = sizeof(info)};
  SetLastError(0xdeadbeef);
  CHECK(!GetMenuBarInfo(parent, -3, 0, &info) && GetLastError() == 0xdeadbeef);
  HMENU bar = CreateMenu();
  CHECK(bar && SetMenu(parent, bar));
  SetLastError(0xdeadbeef);
  CHECK(!GetMenuBarInfo(0, -4, 0, &info) && GetLastError() == 1400);
  SetLastError(0xdeadbeef);
  CHECK(!GetMenuBarInfo(parent, -4, 0, &info) && GetLastError() == 1401);
  SetLastError(0xdeadbeef);
  CHECK(!GetMenuBarInfo(parent, -3, -1, &info) && GetLastError() == 0xdeadbeef);
  info.cbSize = 1000;
  SetLastError(0xdeadbeef);
  CHECK(!GetMenuBarInfo(parent, -3, 0, &info) && GetLastError() == 87);
  info.cbSize = sizeof(info);
  SetLastError(0xdeadbeef);
  CHECK(!GetMenuBarInfo(parent, 123, 0, &info) && GetLastError() == 0xdeadbeef);
  CHECK(GetMenuBarInfo(parent, -3, 0, &info) && info.hMenu == bar && !info.rcBar.left && !info.rcBar.top &&
        !info.rcBar.right && !info.rcBar.bottom && !info.flags);
  CHECK(AppendMenuA(bar, MF_STRING, 1, "&File") && AppendMenuA(bar, MF_STRING, 2, "&Edit"));
  CHECK(SetMenu(parent, bar));
  SetLastError(0xdeadbeef);
  CHECK(!GetMenuBarInfo(parent, -3, 200, &info) && GetLastError() == 0xdeadbeef);
  SetLastError(0xdeadbeef);
  CHECK(!GetMenuBarInfo(parent, -3, 3, &info) && GetLastError() == 0xdeadbeef);
  /* Item 0: the first item's top and bottom (the bar's 1-pixel top line,
   * Wine win32u/menu.c calc_menu_bar_size, excluded), from its left edge to
   * the window's right edge less the same offset. */
  RECT frame, first, second;
  CHECK(GetMenuBarInfo(parent, -3, 0, &info) && info.hMenu == bar && !info.hwndMenu && !info.flags);
  CHECK(GetWindowRect(parent, &frame) && GetMenuItemRect(parent, bar, 0, &first));
  CHECK(info.rcBar.left == first.left && info.rcBar.top == first.top && info.rcBar.bottom == first.bottom &&
        info.rcBar.right == frame.right - first.left + frame.left);
  /* fx-syscolor round 3: one row of SM_CYMENU - 1 below the line, so the row
   * ends at the client area's top and its right edge is the client's. */
  RECT client;
  POINT corner = {0, 0};
  CHECK(info.rcBar.bottom - info.rcBar.top == GetSystemMetrics(15) - 1);
  CHECK(GetClientRect(parent, &client) && ClientToScreen(parent, &corner) &&
        info.rcBar.bottom == corner.y && info.rcBar.right == corner.x + client.right);
  /* Item 2 equals GetMenuItemRect of item 1. */
  CHECK(GetMenuBarInfo(parent, -3, 2, &info) && GetMenuItemRect(parent, bar, 1, &second) &&
        EqualRect(&info.rcBar, &second) && info.hMenu == bar && !info.flags);
  CHECK(second.top == first.top && second.bottom == first.bottom && second.left >= first.right);
  CHECK(!GetMenuBarInfo(edit, -3, 0, &info));
  win_event_count = 0;
  CHECK(DestroyWindow(edit));
  drain_input(); CHECK(saw_win_event(0x8001, edit));
  CHECK(UnhookWinEvent(hook) && !UnhookWinEvent(hook));
  win_event_count = 0;
  DestroyWindow(parent);
  CHECK(win_event_count == 0);
}
/* fx-bc-w32q round 3: a child's WM_NCCALCSIZE decides its client area
 * (Microsoft "WM_NCCALCSIZE"; Wine win32u calc_ncsize), and a process can
 * have more than 16 top-level windows (DESK_CLIENT_SLOTS). */
static LRESULT W32API custom_frame_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_NCCALCSIZE) {
    RECT *r = wp ? &((NCCALCSIZE_PARAMS *)lp)->rgrc[0] : (RECT *)lp;
    r->left += 3; r->top += 7; r->right -= 5; r->bottom -= 2;
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
/* fx-bc-w32q round 4: the Windows 98 system metrics USER lacked, as Wine
 * 10.0 win32u/sysparams.c get_system_metrics answers them; a WS_BORDER
 * rebar adds SM_CYEDGE above and below its bands (rebar.c REBAR_ForceResize;
 * the strict comctl32 gate's rebar test_resize checks the window). */
/* fx-bc-w32q round 5: Windows window rules the strict Wine gate found
 * missing (creation, activation, ownership, properties, controls). */
static UINT r5_log[64], r5_count, r5_activate_depth, r5_focus_in_activate;
static LRESULT W32API r5_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_GETMINMAXINFO || m == WM_NCACTIVATE || m == WM_ACTIVATE || m == WM_ACTIVATEAPP ||
      m == 0x030F /* WM_QUERYNEWPALETTE */ || m == WM_SETFOCUS)
    if (r5_count < 64)
      r5_log[r5_count++] = m;
  if (m == WM_SETFOCUS && r5_activate_depth)
    r5_focus_in_activate = 1;
  if (m == WM_ACTIVATE) {
    r5_activate_depth++;
    LRESULT r = DefWindowProcA(h, m, wp, lp);
    r5_activate_depth--;
    return r;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static LRESULT W32API r5_bare_nccreate(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  return m == WM_NCCREATE ? 1 : DefWindowProcA(h, m, wp, lp);
}
static int r5_index(UINT m) {
  for (UINT i = 0; i < r5_count; i++)
    if (r5_log[i] == m)
      return (int)i;
  return -1;
}
static void test_round5_window_rules(void) {
  WNDCLASSA c = {.lpfnWndProc = r5_proc, .lpszClassName = "R5 Window"};
  WNDCLASSA b = {.lpfnWndProc = r5_bare_nccreate, .lpszClassName = "R5 Bare"};
  CHECK(RegisterClassA(&c) && RegisterClassA(&b));
  /* Created size held to the tracking size; top-level implicit styles;
   * one WM_GETMINMAXINFO, before the window is shown. */
  r5_count = 0;
  HWND top = CreateWindowExA(0, "R5 Window", "r5", WS_CAPTION | WS_SYSMENU | WS_VISIBLE, 0, 0, 100, 100,
                             0, 0, FIXTURE, 0);
  CHECK(top);
  RECT r;
  CHECK(GetWindowRect(top, &r) && r.right - r.left == GetSystemMetrics(34) && r.bottom - r.top == 100);
  CHECK(r5_index(WM_GETMINMAXINFO) == 0);
  UINT minmax = 0;
  for (UINT i = 0; i < r5_count; i++)
    minmax += r5_log[i] == WM_GETMINMAXINFO;
  CHECK(minmax == 1);
  CHECK((GetWindowLongA(top, GWL_STYLE) & WS_CLIPSIBLINGS) && (GetWindowLongA(top, GWL_EXSTYLE) & 0x100));
  CHECK(SetWindowLongA(top, GWL_STYLE, WS_CAPTION | WS_VISIBLE) &&
        (GetWindowLongA(top, GWL_STYLE) & WS_CLIPSIBLINGS));
  HWND overlapped = CreateWindowExA(0, "R5 Window", "o", 0, 0, 0, 200, 100, 0, 0, FIXTURE, 0);
  CHECK(overlapped && (GetWindowLongA(overlapped, GWL_STYLE) & WS_CAPTION) == WS_CAPTION);
  /* Activation: WM_QUERYNEWPALETTE, WM_ACTIVATEAPP, WM_NCACTIVATE,
   * WM_ACTIVATE, and the focus from DefWindowProc's WM_ACTIVATE. */
  r5_count = 0;
  r5_focus_in_activate = 0;
  /* The desktop's focus events (the stand-in desktop does not send them):
   * the application loses, then regains, the foreground. */
  u32_activate(u32_window(top), 0, 0);
  u32_activate(u32_window(top), 1, 1);
  int pal = -1, app = -1, nca = -1, act = -1, focus = -1;
  for (UINT i = 0; i < r5_count; i++)
    if (r5_log[i] == 0x030F)
      pal = (int)i, app = nca = act = focus = -1;
    else if (pal >= 0 && r5_log[i] == WM_ACTIVATEAPP && app < 0)
      app = (int)i;
    else if (pal >= 0 && r5_log[i] == WM_NCACTIVATE && nca < 0)
      nca = (int)i;
    else if (pal >= 0 && r5_log[i] == WM_ACTIVATE && act < 0)
      act = (int)i;
    else if (pal >= 0 && r5_log[i] == WM_SETFOCUS && focus < 0)
      focus = (int)i;
  CHECK(GetActiveWindow() == top && pal >= 0 && nca > pal && act > nca && focus > act);
  CHECK(app < 0 || (app > pal && app < nca));
  CHECK(r5_focus_in_activate && GetFocus() == top);
  /* A pop-up created with a child as its parent is owned by the child's
   * top-level window and outlives the child. */
  HWND child = CreateWindowExA(0, "R5 Window", "", WS_CHILD | WS_VISIBLE, 0, 0, 50, 50, top, 0, FIXTURE, 0);
  HWND popup = CreateWindowExA(0, "R5 Window", "", WS_POPUP, 0, 0, 30, 30, child, 0, FIXTURE, 0);
  CHECK(child && popup && GetWindow(popup, 4 /* GW_OWNER */) == top && GetParent(popup) == top);
  CHECK(DestroyWindow(child) && IsWindow(popup) && DestroyWindow(popup));
  /* Properties are named by global atoms: string and atom name the same one. */
  struct w32r_reply rr;
  CHECK(SetPropA(top, "R5 Prop", (HANDLE)(uintptr_t)7));
  CHECK(u32_directory(W32R_ATOM_FIND, 0, 0, 0, 0, "R5 Prop", 0, 0, &rr, 0, 0) && rr.key);
  CHECK(GetPropA(top, (const char *)(uintptr_t)rr.key) == (HANDLE)(uintptr_t)7);
  CHECK(GetPropA(top, "r5 PROP") == (HANDLE)(uintptr_t)7);
  CHECK(u32_directory(W32R_ATOM_ADD, 0, 0, 0, 0, "R5 Atom", 0, 0, &rr, 0, 0) && rr.key);
  CHECK(SetPropA(top, (const char *)(uintptr_t)rr.key, (HANDLE)(uintptr_t)9));
  CHECK(GetPropA(top, "R5 Atom") == (HANDLE)(uintptr_t)9);
  CHECK(RemovePropA(top, "R5 Atom") == (HANDLE)(uintptr_t)9 && !GetPropA(top, (const char *)(uintptr_t)rr.key));
  CHECK(RemovePropA(top, "R5 Prop") == (HANDLE)(uintptr_t)7);
  /* A combo box's list style: CBS_DISABLENOSCROLL is not LBS_EXTENDEDSEL;
   * the button messages answer TRUE. */
  HWND combo = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | CBS_DROPDOWN | 0x800 | CBS_HASSTRINGS,
                               0, 0, 120, 100, top, (HANDLE)61, FIXTURE, 0);
  CHECK(combo && SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"a") == 0 &&
        SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"b") == 1);
  CHECK(SendMessageA(combo, CB_SETCURSEL, 1, 0) == 1 && SendMessageA(combo, CB_GETCURSEL, 0, 0) == 1);
  CHECK(SendMessageA(combo, WM_LBUTTONUP, 0, 0) == 1);
  /* The text limit binds typing, not WM_SETTEXT. */
  HWND edit = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE, 0, 0, 80, 20, top, (HANDLE)62, FIXTURE, 0);
  SendMessageA(edit, EM_LIMITTEXT, 5, 0);
  CHECK(edit && SetWindowTextA(edit, "longer text") && GetWindowTextLengthA(edit) == 11);
  /* A scroll bar keeps no font. */
  HWND bar = CreateWindowExA(0, "SCROLLBAR", "", WS_CHILD | WS_VISIBLE, 0, 30, 80, 16, top, (HANDLE)63, FIXTURE, 0);
  SendMessageA(bar, WM_SETFONT, (WPARAM)(uintptr_t)0x1234, 0);
  CHECK(bar && !SendMessageA(bar, WM_GETFONT, 0, 0));
  /* A tool-window pop-up without a caption has no caption; round 6: its
   * WS_BORDER is a 1-pixel captionless frame. */
  HWND tool = CreateWindowExA(WS_EX_TOOLWINDOW, "R5 Window", "", WS_POPUP | WS_BORDER, 10, 10, 50, 20,
                              top, 0, FIXTURE, 0);
  CHECK(tool && GetClientRect(tool, &r) && r.right == 48 && r.bottom == 18);
  /* The window text is DefWindowProc's WM_NCCREATE work. */
  HWND bare = CreateWindowExA(0, "R5 Bare", "title", WS_POPUP, 0, 0, 20, 20, 0, 0, FIXTURE, 0);
  CHECK(bare && GetWindowTextLengthA(bare) == 0 && GetWindowTextLengthA(top) == 2);
  /* WM_SETREDRAW FALSE makes a window invisible, TRUE visible again. */
  HWND kid = CreateWindowExA(0, "R5 Window", "", WS_CHILD | WS_VISIBLE, 0, 60, 40, 40, top, 0, FIXTURE, 0);
  SendMessageA(kid, WM_SETREDRAW, 0, 0);
  CHECK(!IsWindowVisible(kid) && !(GetWindowLongA(kid, GWL_STYLE) & WS_VISIBLE));
  SendMessageA(kid, WM_SETREDRAW, 1, 0);
  CHECK(IsWindowVisible(kid));
  DestroyWindow(bare);
  DestroyWindow(tool);
  DestroyWindow(overlapped);
  DestroyWindow(top);
}
static void test_system_metrics_complete(void) {
  CHECK(GetSystemMetrics(45) == 2 && GetSystemMetrics(46) == 2);    /* SM_CXEDGE, SM_CYEDGE */
  CHECK(GetSystemMetrics(68) == 4 && GetSystemMetrics(69) == 4);    /* SM_CXDRAG, SM_CYDRAG */
  CHECK(GetSystemMetrics(67) == 0 && GetSystemMetrics(63) == 3);    /* SM_CLEANBOOT, SM_NETWORK */
  CHECK(GetSystemMetrics(71) == 13 && GetSystemMetrics(72) == 13);  /* SM_CXMENUCHECK, SM_CYMENUCHECK */
  CHECK(GetSystemMetrics(53) == GetSystemMetrics(51) - 1);          /* SM_CYSMSIZE */
  /* fx-syscolor round 3: the caption, small-caption and menu metrics are those of
   * SPI_GETNONCLIENTMETRICS as Wine 10.0 sysparams.c get_system_metrics answers
   * them (Microsoft Learn GetSystemMetrics, NONCLIENTMETRICS): SM_CYCAPTION and
   * SM_CYSMCAPTION add the SM_CYBORDER line to iCaptionHeight/iSmCaptionHeight,
   * SM_CYMENU (the single-line menu bar) adds it to iMenuHeight; SM_CXSMSIZE,
   * SM_CYSMSIZE, SM_CXMENUSIZE and SM_CYMENUSIZE are the button sizes. Without a
   * desktop these are Windows Standard's: 16, 15 x 15, 19, 18 x 18. */
  uint8_t ncm[340] = {0};
  w32_put32(ncm, sizeof(ncm));
  CHECK(SystemParametersInfoA(41, sizeof(ncm), ncm, 0));
  CHECK(GetSystemMetrics(4) == (int)w32_u32(ncm + 20) + 1);
  /* fx-syscolor round 4: SM_CXSIZE/SM_CYSIZE are iCaptionWidth/iCaptionHeight (Wine get_system_metrics). */
  CHECK(GetSystemMetrics(30) == (int)w32_u32(ncm + 16) && GetSystemMetrics(31) == (int)w32_u32(ncm + 20));
  CHECK(GetSystemMetrics(30) == 18 && GetSystemMetrics(31) == 20);
  CHECK(GetSystemMetrics(51) == (int)w32_u32(ncm + 88) + 1 && GetSystemMetrics(52) == (int)w32_u32(ncm + 84) &&
        GetSystemMetrics(53) == (int)w32_u32(ncm + 88));
  CHECK(GetSystemMetrics(15) == (int)w32_u32(ncm + 156) + 1 && GetSystemMetrics(54) == (int)w32_u32(ncm + 152) &&
        GetSystemMetrics(55) == (int)w32_u32(ncm + 156));
  CHECK(GetSystemMetrics(51) == 16 && GetSystemMetrics(52) == 15 && GetSystemMetrics(53) == 15);
  CHECK(GetSystemMetrics(15) == 19 && GetSystemMetrics(54) == 18 && GetSystemMetrics(55) == 18);
  /* AdjustWindowRectEx adds SM_CYMENU for a menu (Wine adjust_window_rect: iMenuHeight + 1). */
  RECT plain = {0, 0, 100, 100}, with_menu = plain;
  CHECK(AdjustWindowRectEx(&plain, WS_CAPTION | WS_SYSMENU, 0, 0) &&
        AdjustWindowRectEx(&with_menu, WS_CAPTION | WS_SYSMENU, 1, 0));
  CHECK(plain.top - with_menu.top == GetSystemMetrics(15) && plain.bottom == with_menu.bottom);
  CHECK(GetSystemMetrics(56) == 8);                                 /* SM_ARRANGE: ARW_HIDE */
  CHECK(GetSystemMetrics(78) == GetSystemMetrics(0) && GetSystemMetrics(79) == GetSystemMetrics(1) &&
        !GetSystemMetrics(76) && !GetSystemMetrics(77) && GetSystemMetrics(81) == 1);
}
static void test_custom_nonclient_and_window_count(void) {
  WNDCLASSA c = {.lpfnWndProc = DefWindowProcA, .lpszClassName = "NC Parent",
                 .hbrBackground = (HBRUSH)(uintptr_t)(COLOR_BTNFACE + 1)};
  WNDCLASSA f = {.lpfnWndProc = custom_frame_proc, .lpszClassName = "Custom Frame"};
  CHECK(RegisterClassA(&c) && RegisterClassA(&f));
  HWND parent = CreateWindowExA(0, "NC Parent", "NC", WS_CAPTION | WS_VISIBLE, 20, 40, 400, 300, 0, 0, FIXTURE, 0);
  HWND child = CreateWindowExA(0, "Custom Frame", "", WS_CHILD | WS_VISIBLE, 10, 20, 100, 50, parent, 0, FIXTURE, 0);
  CHECK(parent && child);
  RECT client, window;
  CHECK(GetClientRect(child, &client) && client.right == 92 && client.bottom == 41);
  POINT origin = {0, 0};
  CHECK(ClientToScreen(child, &origin) && GetWindowRect(child, &window) &&
        origin.x == window.left + 3 && origin.y == window.top + 7);
  /* A resize asks again (wParam TRUE) and keeps the custom insets. */
  CHECK(SetWindowPos(child, 0, 0, 0, 120, 60, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  CHECK(GetClientRect(child, &client) && client.right == 112 && client.bottom == 51);
  CHECK(SendMessageA(child, WM_NCHITTEST, 0, (LPARAM)((uint16_t)(window.left + 1) | ((uint32_t)(uint16_t)(window.top + 1) << 16))) != HTCLIENT);
  CHECK(SendMessageA(child, WM_NCHITTEST, 0, (LPARAM)((uint16_t)(origin.x + 2) | ((uint32_t)(uint16_t)(origin.y + 2) << 16))) == HTCLIENT);
  DestroyWindow(parent);
  /* fx-bc-w32q round 4: at least 256 top-level windows in one process
   * (Windows 98 keeps hundreds). Once the desktop answered CREATE, USER
   * keeps only the surface's mapping: no descriptor per window, so the
   * process's 128 descriptors do not bound its windows. A resize hands the
   * replacement surface over the same way. */
  static HWND tops[256];
  UINT made = 0, released = released_descriptors;
  for (; made < 256; made++)
    if (!(tops[made] = CreateWindowExA(0, "NC Parent", "top", WS_POPUP, 0, 0, 20, 20, 0, 0, FIXTURE, 0)))
      break;
  CHECK(made == 256);
  CHECK(released_descriptors - released == 256);
  for (UINT i = 0; i < made; i++)
    CHECK(u32_window(tops[i])->surface.fd == -1 && u32_window(tops[i])->surface.pixels);
  /* The size the desktop configured (here set directly): a new surface. */
  released = released_descriptors;
  struct u32_window *grown = u32_window(tops[0]);
  grown->rect.right = grown->rect.left + 64;
  grown->rect.bottom = grown->rect.top + 48;
  if (!grown->serial)
    grown->serial = 1; /* the desktop's configure serial that asks for the size */
  CHECK(u32_resize(grown));
  CHECK(grown->surface.fd == -1 && grown->surface.width == 64 && released_descriptors - released == 1);
  for (UINT i = 0; i < made; i++)
    DestroyWindow(tops[i]);
}
/* fx-bc-w32q round 3: window scroll bars as Wine 10.0 (dlls/win32u/scroll.c
 * set_scroll_info, dlls/win32u/defwnd.c handle_nc_calc_size). A scroll bar
 * takes client room only when it fits; SetScrollInfo shows or hides a bar
 * only when the call changed its values, and a page-only change never shows
 * one. A riched20 window 0 pixels wide recursed until its stack overflowed
 * on the old rules (Wine riched20 editor test, MoveWindow to 0 x 30). */
static UINT scroll_size_changes, scroll_noclient;
static LRESULT W32API scroll_frame_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_WINDOWPOSCHANGED) {
    scroll_size_changes++;
    if (((WINDOWPOS *)lp)->flags & 0x0800u /* SWP_NOCLIENTSIZE */)
      scroll_noclient++;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static void test_scroll_bar_rules(void) {
  WNDCLASSA c = {.lpfnWndProc = scroll_frame_proc, .lpszClassName = "Scroll Rules"};
  CHECK(RegisterClassA(&c));
  int cx = GetSystemMetrics(2 /* SM_CXVSCROLL */), cy = GetSystemMetrics(3 /* SM_CYHSCROLL */);
  /* 1. Narrower than the vertical bar: only the horizontal bar takes room. */
  HWND narrow = CreateWindowExA(0, "Scroll Rules", "", WS_POPUP | WS_VSCROLL | WS_HSCROLL, 0, 0,
                                cx - 6, 30, 0, 0, FIXTURE, 0);
  CHECK(narrow);
  RECT r;
  CHECK(GetClientRect(narrow, &r) && r.right == cx - 6 && r.bottom == 30 - cy);
  /* Hiding the vertical bar there changes no client size: SWP_NOCLIENTSIZE. */
  scroll_size_changes = scroll_noclient = 0;
  CHECK(ShowScrollBar(narrow, SB_VERT, 0));
  CHECK(scroll_size_changes == 1 && scroll_noclient == 1);
  CHECK(!(GetWindowLongA(narrow, GWL_STYLE) & WS_VSCROLL));
  /* Too short for the horizontal bar (height not above SM_CYHSCROLL). */
  CHECK(MoveWindow(narrow, 0, 0, 100, cy, 0));
  CHECK(GetClientRect(narrow, &r) && r.right == 100 && r.bottom == cy);
  DestroyWindow(narrow);
  /* 2. SetScrollInfo with unchanged values keeps what ShowScrollBar chose. */
  HWND w = CreateWindowExA(0, "Scroll Rules", "", WS_POPUP, 0, 0, 200, 120, 0, 0, FIXTURE, 0);
  CHECK(w);
  /* A standard scroll bar's default range is 0 through 100 (GetScrollRange). */
  int low = -1, high = -1;
  CHECK(GetScrollRange(w, SB_HORZ, &low, &high) && low == 0 && high == 100);
  SCROLLINFO si = {.cbSize = sizeof(si), .fMask = SIF_RANGE | SIF_PAGE, .nMin = 0, .nMax = 99, .nPage = 10};
  SetScrollInfo(w, SB_VERT, &si, 0);
  CHECK(GetWindowLongA(w, GWL_STYLE) & WS_VSCROLL);
  CHECK(ShowScrollBar(w, SB_VERT, 0) && !(GetWindowLongA(w, GWL_STYLE) & WS_VSCROLL));
  scroll_size_changes = 0;
  SetScrollInfo(w, SB_VERT, &si, 0);
  CHECK(!(GetWindowLongA(w, GWL_STYLE) & WS_VSCROLL) && !scroll_size_changes);
  /* A page-only change never shows the bar. */
  si.fMask = SIF_PAGE;
  si.nPage = 20;
  SetScrollInfo(w, SB_VERT, &si, 0);
  CHECK(!(GetWindowLongA(w, GWL_STYLE) & WS_VSCROLL));
  /* A changed range does. */
  si.fMask = SIF_RANGE;
  si.nMax = 199;
  SetScrollInfo(w, SB_VERT, &si, 0);
  CHECK(GetWindowLongA(w, GWL_STYLE) & WS_VSCROLL);
  /* Unchanged values do not hide a bar the program showed (a page larger
   * than the range is stored clamped, so it would count as a change). */
  si.fMask = SIF_RANGE | SIF_PAGE;
  si.nMax = 5;
  si.nPage = 6;
  SetScrollInfo(w, SB_VERT, &si, 0);
  CHECK(!(GetWindowLongA(w, GWL_STYLE) & WS_VSCROLL));
  CHECK(ShowScrollBar(w, SB_VERT, 1) && (GetWindowLongA(w, GWL_STYLE) & WS_VSCROLL));
  SetScrollInfo(w, SB_VERT, &si, 0);
  CHECK(GetWindowLongA(w, GWL_STYLE) & WS_VSCROLL);
  /* SIF_DISABLENOSCROLL disables instead of hiding and never shows. */
  CHECK(ShowScrollBar(w, SB_HORZ, 0));
  si.fMask = SIF_RANGE | SIF_PAGE | SIF_DISABLENOSCROLL;
  si.nMax = 3;
  SetScrollInfo(w, SB_HORZ, &si, 0);
  CHECK(!(GetWindowLongA(w, GWL_STYLE) & WS_HSCROLL));
  DestroyWindow(w);
}
static void test_lists(void) {
  WNDCLASSA c = {.lpfnWndProc = list_parent,
                 .hbrBackground = (HBRUSH)(uintptr_t)(COLOR_BTNFACE + 1),
                 .lpszClassName = "List Parent"};
  CHECK(RegisterClassA(&c));
  HWND parent = CreateWindowExA(0, "List Parent", "Lists",
                                WS_CAPTION | WS_VISIBLE, 20, 40, 500, 400, 0, 0,
                                FIXTURE, 0);
  HWND list = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "",
                              WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY |
                                  LBS_SORT,
                              8, 8, 150, 100, parent, (HANDLE)10, FIXTURE, 0);
  CHECK(list);
  static const char *const fruit[] = {"pear", "apple", "fig", "Banana"};
  for (UINT i = 0; i < 4; i++)
    SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)fruit[i]);
  char text[32];
  SendMessageA(list, LB_GETTEXT, 0, (LPARAM)text);
  CHECK(!strcmp(text, "apple"));
  SendMessageA(list, LB_GETTEXT, 1, (LPARAM)text);
  CHECK(!strcmp(text, "Banana"));
  CHECK(SendMessageA(list, LB_FINDSTRING, (WPARAM)-1, (LPARAM) "f") == 2);
  CHECK(SendMessageA(list, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM) "PEAR") == 3);
  CHECK(SendMessageA(list, LB_SELECTSTRING, (WPARAM)-1, (LPARAM) "ba") == 1);
  CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == 1);
  list_notification_count = 0;
  SetFocus(list);
  SendMessageA(list, WM_KEYDOWN, VK_DOWN, 1);
  CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == 2 &&
        notified(10, LBN_SELCHANGE));
  SendMessageA(list, WM_CHAR, 'p', 1);
  CHECK(SendMessageA(list, LB_GETCURSEL, 0, 0) == 3);
  for (UINT i = 0; i < 30; i++) {
    snprintf(text, sizeof(text), "item %02u", i);
    SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)text);
  }
  SCROLLINFO s = {sizeof(s), SIF_ALL, 0, 0, 0, 0, 0};
  CHECK(GetScrollInfo(list, SB_VERT, &s) && s.nMax == 33);
  RECT client;
  GetClientRect(list, &client);
  CHECK(client.right == 150 - 4 - 16);
  CHECK(s.nPage == (UINT)(client.bottom / SendMessageA(list, LB_GETITEMHEIGHT, 0, 0)));
  SendMessageA(list, WM_VSCROLL, SB_PAGEDOWN, 0);
  CHECK(SendMessageA(list, LB_GETTOPINDEX, 0, 0) == (LRESULT)s.nPage);
  CHECK(SendMessageA(list, LB_DELETESTRING, 0, 0) == 33);
  /* Extended selection with Shift and Ctrl clicks. */
  HWND multi = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "",
                               WS_CHILD | WS_VISIBLE | LBS_EXTENDEDSEL |
                                   LBS_NOTIFY,
                               170, 8, 150, 120, parent, (HANDLE)11, FIXTURE,
                               0);
  for (UINT i = 0; i < 6; i++) {
    snprintf(text, sizeof(text), "row %u", i);
    SendMessageA(multi, LB_ADDSTRING, 0, (LPARAM)text);
  }
  int h = (int)SendMessageA(multi, LB_GETITEMHEIGHT, 0, 0);
  SendMessageA(multi, WM_LBUTTONDOWN, 1, (LPARAM)((h * 1 + 2) << 16));
  SendMessageA(multi, WM_LBUTTONUP, 0, (LPARAM)((h * 1 + 2) << 16));
  SendMessageA(multi, WM_LBUTTONDOWN, 1 | 4, (LPARAM)((h * 3 + 2) << 16));
  SendMessageA(multi, WM_LBUTTONUP, 0, (LPARAM)((h * 3 + 2) << 16));
  SendMessageA(multi, WM_LBUTTONDOWN, 1 | 8, (LPARAM)((h * 5 + 2) << 16));
  SendMessageA(multi, WM_LBUTTONUP, 0, (LPARAM)((h * 5 + 2) << 16));
  int items[8];
  CHECK(SendMessageA(multi, LB_GETSELCOUNT, 0, 0) == 4);
  CHECK(SendMessageA(multi, LB_GETSELITEMS, 8, (LPARAM)items) == 4 &&
        items[0] == 1 && items[2] == 3 && items[3] == 5);
  CHECK(SendMessageA(multi, LB_SETCURSEL, 0, 0) == LB_ERR);
  /* Owner-drawn fixed and variable lists. */
  drawitems = measured = 0;
  HWND owner = CreateWindowExA(0, "LISTBOX", "",
                               WS_CHILD | WS_VISIBLE | LBS_OWNERDRAWVARIABLE |
                                   LBS_HASSTRINGS,
                               330, 8, 150, 120, parent, (HANDLE)12, FIXTURE, 0);
  for (UINT i = 0; i < 3; i++)
    SendMessageA(owner, LB_ADDSTRING, 0, (LPARAM) "drawn");
  CHECK(measured == 3 && SendMessageA(owner, LB_GETITEMHEIGHT, 1, 0) == 21);
  drain(0);
  CHECK(drawitems >= 3);
  /* fx-claude-w32ui: a fixed-height owner-drawn list box is measured once
   * at creation (ODT_LISTBOX, its ID, itemID -1), never per item, and keeps
   * that height through WM_SETFONT (Windows 98 USER; Wine 10.0
   * dlls/user32/listbox.c LISTBOX_Create, LISTBOX_SetFont: an owner-drawn
   * list keeps its item height). comdlg32's Windows 3.1-style file dialog
   * (Half-Life's InstallShield "Choose Folder") answers 16 for its
   * 16x16 folder and drive icons; rows at the font height overlapped. */
  measured = drawitems = 0;
  HWND fixed = CreateWindowExA(0, "LISTBOX", "",
                               WS_CHILD | WS_VISIBLE | LBS_OWNERDRAWFIXED |
                                   LBS_HASSTRINGS,
                               330, 8, 150, 120, parent, (HANDLE)17, FIXTURE, 0);
  CHECK(fixed && measured == 1 && last_measure.CtlType == 2 &&
        last_measure.CtlID == 17 && last_measure.itemID == (UINT)-1);
  CHECK(SendMessageA(fixed, LB_GETITEMHEIGHT, 0, 0) == 20);
  for (UINT i = 0; i < 2; i++)
    SendMessageA(fixed, LB_ADDSTRING, 0, (LPARAM) "fixed");
  CHECK(measured == 1 && SendMessageA(fixed, LB_GETITEMHEIGHT, 1, 0) == 20);
  SendMessageA(fixed, WM_SETFONT,
               (WPARAM)GDI(DWORD(W32API *)(int), GetStockObject)(17), 1);
  RECT second;
  CHECK(SendMessageA(fixed, LB_GETITEMHEIGHT, 0, 0) == 20 &&
        SendMessageA(fixed, LB_GETITEMRECT, 1, (LPARAM)&second) != LB_ERR &&
        second.top == 20 && second.bottom == 40);
  drain(0);
  CHECK(drawitems >= 2 && last_draw.CtlType == 2 && last_draw.CtlID == 17 &&
        last_draw.hwndItem == fixed);
  /* An owner-drawn combo box: the creation measure names ODT_COMBOBOX and
   * the combo's ID; its drop-down list (a popup ComboLBox owned by the
   * combo) draws through the combo's parent, the DRAWITEMSTRUCT naming
   * ODT_COMBOBOX, the combo's ID and the combo as hwndItem (Wine 10.0
   * dlls/user32/combo.c COMBO_WndProc WM_DRAWITEM/WM_MEASUREITEM forward
   * to the owner). The drive list of the Windows 3.1-style file dialog
   * dropped down blank without it. */
  measured = drawitems = 0;
  HWND odcombo = CreateWindowExA(0, "COMBOBOX", "",
                                 WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST |
                                     CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                                 170, 300, 150, 120, parent, (HANDLE)18, FIXTURE, 0);
  CHECK(odcombo && measured >= 1 && last_measure.CtlType == 3 &&
        last_measure.CtlID == 18);
  for (UINT i = 0; i < 3; i++)
    SendMessageA(odcombo, CB_ADDSTRING, 0, (LPARAM) "drive");
  CHECK(SendMessageA(odcombo, CB_GETITEMHEIGHT, 0, 0) == 20);
  CHECK(SendMessageA(odcombo, CB_SETCURSEL, 1, 0) == 1);
  drain(0);
  CHECK(drawitems >= 1 && last_draw.CtlType == 3 && last_draw.CtlID == 18 &&
        last_draw.hwndItem == odcombo && (last_draw.itemState & 0x1000u));
  SetFocus(odcombo);
  CHECK(SendMessageA(odcombo, CB_SHOWDROPDOWN, 1, 0));
  HWND odpopup = FindWindowA("ComboLBox", 0);
  CHECK(odpopup && IsWindowVisible(odpopup));
  drawitems = list_drawitems = 0;
  drain(0);
  /* fx-bc-w32q round 6: the topmost list paints before the combo box's
   * own field (Windows paints top of the z-order first), so the last
   * WM_DRAWITEM may be the field's; the list's items are counted apart. */
  CHECK(list_drawitems >= 3 && last_list_draw.CtlType == 3 && last_list_draw.CtlID == 18 &&
        last_list_draw.hwndItem == odcombo);
  CHECK(SendMessageA(odcombo, CB_SHOWDROPDOWN, 0, 0));
  DestroyWindow(odcombo);
  DestroyWindow(fixed);
  /* fx-claude-w32ui review P1: a WM_MEASUREITEM handler that destroys the
   * parent (and so the combo or list being created) leaves the creation
   * with no control to touch: CreateWindowEx fails cleanly, nothing freed
   * is read (ASan). Both the combo's creation measures and the fixed list's
   * measure are covered. */
  for (UINT kind = 0; kind < 2; kind++) {
    HWND victim = CreateWindowExA(0, "List Parent", "Victim", WS_CAPTION | WS_VISIBLE,
                                  30, 50, 300, 200, 0, 0, FIXTURE, 0);
    CHECK(victim);
    measure_destroys = 1;
    measured = 0;
    HWND dead = kind == 0
                    ? CreateWindowExA(0, "COMBOBOX", "",
                                      WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST |
                                          CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                                      8, 8, 150, 120, victim, (HANDLE)19, FIXTURE, 0)
                    : CreateWindowExA(0, "LISTBOX", "",
                                      WS_CHILD | WS_VISIBLE | LBS_OWNERDRAWFIXED |
                                          LBS_HASSTRINGS,
                                      8, 8, 150, 120, victim, (HANDLE)19, FIXTURE, 0);
    measure_destroys = 0;
    CHECK(measured == 1 && !IsWindow(victim) && (!dead || !IsWindow(dead)));
    drain(0);
  }
  /* Drop-down list combo box: popup list window, keyboard, notifications. */
  HWND combo = CreateWindowExA(0, "COMBOBOX", "",
                               WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST |
                                   WS_VSCROLL,
                               8, 140, 150, 120, parent, (HANDLE)13, FIXTURE, 0);
  CHECK(combo);
  RECT field;
  GetWindowRect(combo, &field);
  CHECK(field.bottom - field.top == u32_font_info(0)->height + 8);
  for (UINT i = 0; i < 5; i++) {
    snprintf(text, sizeof(text), "Choice %u", i);
    CHECK(SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)text) == (LRESULT)i);
  }
  CHECK(SendMessageA(combo, CB_SETCURSEL, 1, 0) == 1);
  list_notification_count = 0;
  SetFocus(combo);
  CHECK(SendMessageA(combo, CB_SHOWDROPDOWN, 1, 0));
  CHECK(SendMessageA(combo, CB_GETDROPPEDSTATE, 0, 0) == 1 &&
        notified(13, CBN_DROPDOWN));
  HWND popup = FindWindowA("ComboLBox", 0);
  CHECK(popup && IsWindowVisible(popup) &&
        !(GetWindowLongA(popup, GWL_STYLE) & WS_CHILD));
  drain(0);
  SendMessageA(combo, WM_KEYDOWN, VK_DOWN, 1);
  SendMessageA(combo, WM_KEYDOWN, VK_RETURN, 1);
  /* fx-bc-w32q round 5: closing hides the list window, which lives as long
   * as the combo box (Wine 10.0 combo.c CBRollUp). */
  CHECK(!SendMessageA(combo, CB_GETDROPPEDSTATE, 0, 0) && IsWindow(popup) && !IsWindowVisible(popup));
  CHECK(SendMessageA(combo, CB_GETCURSEL, 0, 0) == 2);
  CHECK(notified(13, CBN_SELENDOK) && notified(13, CBN_SELCHANGE) &&
        notified(13, CBN_CLOSEUP));
  GetWindowTextA(combo, text, sizeof(text));
  CHECK(!strcmp(text, "Choice 2"));
  SendMessageA(combo, WM_KEYDOWN, VK_DOWN, 1);
  CHECK(SendMessageA(combo, CB_GETCURSEL, 0, 0) == 3);
  /* Drop-down with an edit field and a simple combo box. */
  HWND dropdown = CreateWindowExA(0, "COMBOBOX", "",
                                  WS_CHILD | WS_VISIBLE | CBS_DROPDOWN,
                                  170, 140, 150, 120, parent, (HANDLE)14,
                                  FIXTURE, 0);
  SendMessageA(dropdown, CB_ADDSTRING, 0, (LPARAM) "alpha");
  SendMessageA(dropdown, CB_ADDSTRING, 0, (LPARAM) "beta");
  SendMessageA(dropdown, CB_SETCURSEL, 1, 0);
  GetWindowTextA(dropdown, text, sizeof(text));
  CHECK(!strcmp(text, "beta"));
  SetWindowTextA(dropdown, "gamma");
  GetWindowTextA(dropdown, text, sizeof(text));
  CHECK(!strcmp(text, "gamma") && GetDlgItem(dropdown, 1001));
  HWND simple = CreateWindowExA(0, "COMBOBOX", "",
                                WS_CHILD | WS_VISIBLE | CBS_SIMPLE, 330, 140,
                                150, 100, parent, (HANDLE)15, FIXTURE, 0);
  CHECK(SendMessageA(simple, CB_SHOWDROPDOWN, 1, 0) &&
        !SendMessageA(simple, CB_GETDROPPEDSTATE, 0, 0));
  /* SCROLLBAR control and window scroll bars. */
  HWND bar = CreateWindowExA(0, "SCROLLBAR", "", WS_CHILD | WS_VISIBLE | SBS_HORZ,
                             8, 280, 200, 16, parent, (HANDLE)16, FIXTURE, 0);
  SCROLLINFO info = {sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS, 0, 100, 10,
                     500, 0};
  CHECK(SendMessageA(bar, SBM_SETSCROLLINFO, 1, (LPARAM)&info) == 91);
  CHECK(GetScrollPos(bar, SB_CTL) == 91);
  CHECK(SetScrollPos(bar, SB_CTL, 20, 1) == 91 && GetScrollPos(bar, SB_CTL) == 20);
  list_notification_count = 0;
  SendMessageA(bar, WM_KEYDOWN, VK_RIGHT, 1);
  CHECK(list_notification_count >= 2 && list_notifications[0] == (0xa0000u | SB_LINEDOWN));
  int lo, hi;
  CHECK(GetScrollRange(bar, SB_CTL, &lo, &hi) && lo == 0 && hi == 100);
  RECT before;
  GetClientRect(parent, &before);
  UINT sw = u32_window(parent)->surface.width;
  SCROLLINFO window = {sizeof(window), SIF_RANGE | SIF_PAGE, 0, 999, 100, 0, 0};
  SetScrollInfo(parent, SB_VERT, &window, 1);
  CHECK(GetWindowLongA(parent, GWL_STYLE) & WS_VSCROLL);
  RECT after;
  GetClientRect(parent, &after);
  CHECK(after.right == before.right - 16 &&
        u32_window(parent)->surface.width == sw);
  window.nMax = 50;
  SetScrollInfo(parent, SB_VERT, &window, 1);
  CHECK(!(GetWindowLongA(parent, GWL_STYLE) & WS_VSCROLL));
  window.fMask |= SIF_DISABLENOSCROLL;
  SetScrollInfo(parent, SB_VERT, &window, 1);
  /* fx-bc-w32q round 3: SIF_DISABLENOSCROLL disables an unneeded bar and
   * never shows a hidden one (Wine 10.0 win32u/scroll.c set_scroll_info;
   * ReactOS ntuser/scrollbar.c co_IntSetScrollInfo); a shown bar stays. */
  CHECK(!(GetWindowLongA(parent, GWL_STYLE) & WS_VSCROLL));
  CHECK(ShowScrollBar(parent, SB_VERT, 1));
  SetScrollInfo(parent, SB_VERT, &window, 1);
  CHECK(GetWindowLongA(parent, GWL_STYLE) & WS_VSCROLL);
  CHECK(EnableScrollBar(parent, SB_VERT, ESB_DISABLE_BOTH));
  CHECK(ShowScrollBar(parent, SB_VERT, 0) &&
        !(GetWindowLongA(parent, GWL_STYLE) & WS_VSCROLL));
  drain(0);
  DestroyWindow(parent);
}

/* ---- message boxes ---------------------------------------------------------- */
static HWND box_owner;
static UINT box_kind;
static void box_script(HWND dlg, UINT why, UINT step) {
  CHECK(why == MSGF_DIALOGBOX && dlg);
  if (box_kind == 0) {
    CHECK(step == 0);
    CHECK(GetDlgItem(dlg, IDYES) && GetDlgItem(dlg, IDNO) &&
          GetDlgItem(dlg, IDCANCEL) && GetDlgItem(dlg, 0x14));
    CHECK(GetFocus() == GetDlgItem(dlg, IDNO));
    CHECK((GetWindowLongA(GetDlgItem(dlg, IDNO), GWL_STYLE) & 15) ==
          BS_DEFPUSHBUTTON);
    CHECK(!IsWindowEnabled(box_owner));
    char caption[64];
    GetWindowTextA(dlg, caption, sizeof(caption));
    CHECK(!strcmp(caption, "Question"));
    key(VK_RETURN);
  } else if (box_kind == 1) {
    CHECK(step == 0);
    key(VK_ESCAPE);
  } else if (box_kind == 2) {
    if (step == 0)
      key(VK_ESCAPE);
    else if (step == 1) {
      CHECK(IsWindow(dlg));
      chr('y');
    } else
      CHECK(!"mnemonic ignored");
  } else if (box_kind == 3) {
    CHECK(step == 0);
    chr('r');
  } else if (box_kind == 5) {
    /* G15 MB_HELP: the Help button and F1 send WM_HELP to the owner. */
    CHECK(step == 0);
    HWND help = GetDlgItem(dlg, IDHELP);
    CHECK(help && GetDlgItem(dlg, IDOK) && GetDlgItem(dlg, IDCANCEL));
    owner_help_count = 0;
    SendMessageA(dlg, WM_COMMAND, IDHELP | (BN_CLICKED << 16), (LPARAM)help);
    CHECK(IsWindow(dlg) && owner_help_count == 1 && owner_help.iContextType == HELPINFO_WINDOW &&
          owner_help.iCtrlId == IDHELP && owner_help.hItemHandle == help && owner_help.cbSize == sizeof(HELPINFO));
    SendMessageA(GetFocus(), WM_KEYDOWN, VK_F1, 0);
    CHECK(IsWindow(dlg) && owner_help_count == 2);
    key(VK_ESCAPE);
  } else if (box_kind == 4) {
    CHECK(step == 0);
    HWND label = GetDlgItem(dlg, 0xffff);
    CHECK(GetWindowTextLengthA(label) > 300);
    RECT r;
    GetWindowRect(dlg, &r);
    CHECK(r.right - r.left <= (LONG)u32_screen_w * 5 / 8 + 40);
    char caption[16];
    GetWindowTextA(dlg, caption, sizeof(caption));
    CHECK(!strcmp(caption, "Error"));
    CHECK(GetWindowLongA(dlg, GWL_EXSTYLE) & WS_EX_TOPMOST);
    key(VK_ESCAPE);
  }
}
/* An ownerless task-modal box sends no WM_ENTERIDLE; a message for another
 * window, dispatched by the box's loop, drives it instead. */
static LRESULT W32API box_helper(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_USER + 77) {
    CHECK(!IsWindowEnabled(box_owner));
    key(VK_RETURN);
    return 0;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static void test_msgbox(void) {
  box_owner = owner_window("Owner", WS_CAPTION | 0x80000u, 600, 420);
  script(box_script);
  box_kind = 0;
  CHECK(MessageBoxA(box_owner, "Save changes before closing?", "Question",
                    MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDNO);
  CHECK(IsWindowEnabled(box_owner));
  box_kind = 1;
  idle_count = 0;
  CHECK(MessageBoxA(box_owner, "Done.", "Setup", MB_OK | MB_ICONASTERISK) ==
        IDOK);
  box_kind = 2;
  idle_count = 0;
  CHECK(MessageBoxA(box_owner, "Overwrite?", "Setup", MB_YESNO) == IDYES);
  box_kind = 3;
  idle_count = 0;
  CHECK(MessageBoxA(box_owner, "Disk error.", "Setup",
                    MB_ABORTRETRYIGNORE | MB_ICONHAND) == IDRETRY);
  box_kind = 4;
  idle_count = 0;
  char text[600];
  for (UINT i = 0; i < 599; i++)
    text[i] = i % 7 == 6 ? ' ' : 'a' + i % 26;
  text[599] = 0;
  CHECK(MessageBoxExA(box_owner, text, 0,
                      MB_OKCANCEL | MB_ICONEXCLAMATION | MB_SYSTEMMODAL,
                      0) == IDCANCEL);
  /* G15: without MB_HELP, F1 in a box reaches nobody. */
  box_kind = 5;
  idle_count = 0;
  CHECK(MessageBoxA(box_owner, "Help me.", "Setup", MB_OKCANCEL | MB_HELP) == IDCANCEL);
  CHECK(owner_help_count == 2);
  /* Task-modal without an owner disables the thread's top-level windows. */
  HWND other = owner_window("Second", WS_CAPTION, 200, 100);
  box_owner = other;
  WNDCLASSA hc = {.lpfnWndProc = box_helper, .lpszClassName = "Box Helper"};
  CHECK(RegisterClassA(&hc));
  HWND helper = CreateWindowExA(0, "Box Helper", "", 0, 0, 0, 10, 10, 0, 0,
                                FIXTURE, 0);
  CHECK(helper && PostMessageA(helper, WM_USER + 77, 0, 0));
  CHECK(MessageBoxA(0, "Task modal", "Setup", MB_OK | MB_TASKMODAL) == IDOK);
  DestroyWindow(helper);
  CHECK(IsWindowEnabled(other));
  script(0);
  DestroyWindow(other);
}

/* fx-t23follow: capture the production USER wire record before sending it
 * through validation and the real kernel diagnostic sink. */
static struct ciuki_w32_ui_diagnostic ui_records[64];
static unsigned ui_record_count;
static int32_t ui_capture_call(void *record,uint32_t bytes) {
  struct ciuki_w32_header *h=record;
  if(h->operation==W32_DIAGNOSTIC && ((struct ciuki_w32_diagnostic *)record)->kind==CIUKI_W32_DIAG_UI) {
    CHECK(ui_record_count<64);
    memcpy(&ui_records[ui_record_count++],((struct ciuki_w32_diagnostic *)record)->payload,sizeof(ui_records[0]));
  }
  return ui_kernel_call(record,bytes);
}
static void test_ui_evidence(void) {
  u32_backend.call=ui_capture_call;
  struct u32_template *t=u32_alloc(sizeof(*t));CHECK(t);memset(t,0,sizeof(*t));
  t->cx=200;t->cy=100;t->count=4;t->style=WS_CAPTION;
  strcpy(t->title,"Evidence\nTitle");
  for(unsigned i=0;i<4;i++) {t->items[i].style=WS_CHILD|WS_VISIBLE;t->items[i].id=10+i;t->items[i].cx=40;t->items[i].cy=10;}
  strcpy(t->items[0].klass,"STATIC");strcpy(t->items[0].text,"before init");
  strcpy(t->items[1].klass,"EDIT");strcpy(t->items[1].text,"PASSWORD_MUST_NOT_APPEAR");t->items[1].style|=ES_PASSWORD;
  strcpy(t->items[2].klass,"STATIC");t->items[2].style|=SS_ICON;
  strcpy(t->items[3].klass,"BUTTON");t->items[3].id=IDYES;strcpy(t->items[3].text,"Yes");
  HWND dlg=u32_dialog_create(FIXTURE,t,0,0,0,0);CHECK(dlg);u32_free(t);
  char long_text[401];memset(long_text,'L',400);long_text[400]=0;CHECK(SetDlgItemTextA(dlg,10,long_text));
  unsigned first=ui_record_count;ShowWindow(dlg,5 /* SW_SHOW */);unsigned shown=ui_record_count;
  CHECK(shown==first+2); /* window identity and dialog contents */
  CHECK(ui_records[first].event==CIUKI_W32_UI_SHOW && !strcmp(ui_records[first].text,"#32770"));
  CHECK(ui_records[first+1].event==CIUKI_W32_UI_CREATE && ui_records[first+1].result==0);
  CHECK(ui_records[first+1].buttons==(1u<<IDYES));
  for(unsigned i=0;i<160;i++)CHECK(ui_records[first+1].text[i]=='L');
  ShowWindow(dlg,5 /* SW_SHOW */);CHECK(ui_record_count==shown);
  CHECK(EndDialog(dlg,-7));CHECK(ui_records[ui_record_count-1].result==(UINT)-7);
  CHECK(DestroyWindow(dlg));
  unsigned destroys=0;for(unsigned i=0;i<ui_record_count;i++)if(ui_records[i].event==CIUKI_W32_UI_DESTROY && ui_records[i].hwnd==U32_PTR(dlg))destroys++;
  CHECK(destroys==1);
  /* boot38's blank modeless Ok/Cancel dialog can initialize labels after
   * it becomes visible. Record that first static label, never the edit. */
  t=u32_alloc(sizeof(*t));CHECK(t);memset(t,0,sizeof(*t));
  t->cx=200;t->cy=100;t->count=2;t->style=WS_CAPTION;
  for(unsigned i=0;i<2;i++){t->items[i].style=WS_CHILD|WS_VISIBLE;t->items[i].id=10+i;t->items[i].cx=80;t->items[i].cy=10;}
  strcpy(t->items[0].klass,"STATIC");strcpy(t->items[1].klass,"EDIT");t->items[1].style|=ES_PASSWORD;
  dlg=u32_dialog_create(FIXTURE,t,0,0,0,0);CHECK(dlg);u32_free(t);
  ShowWindow(dlg,5);shown=ui_record_count;
  CHECK(!ui_records[shown-1].text[0]);
  CHECK(SetDlgItemTextA(dlg,11,"SECRET_MUST_NOT_APPEAR") && ui_record_count==shown);
  CHECK(SetDlgItemTextA(dlg,10,"Initialized after show"));
  CHECK(ui_record_count==shown+1 && !strcmp(ui_records[shown].text,"Initialized after show"));
  CHECK(SetDlgItemTextA(dlg,10,"Updated again") && ui_record_count==shown+1);
  DestroyWindow(dlg);
  u32_backend.call=ui_kernel_call;
  test_msgbox();
  puts("PASS UI diagnostics: hidden/modeless show, class/title, long static text, password exclusion, repeat show, result and destroy");
}

/* ---- installer-style pages (authored; not NSIS) --------------------------- */
static HWND pages[3];
static UINT page_at;
static intptr_t W32API page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_INITDIALOG)
    return 0;
  if (m == WM_COMMAND && (wp & 0xffff) == 1034) {
    HWND outer = GetParent(h);
    EnableWindow(GetDlgItem(outer, IDOK),
                 IsDlgButtonChecked(h, 1034) == BST_CHECKED);
    return 1;
  }
  return 0;
}
static void show_page(HWND outer, UINT at) {
  for (UINT i = 0; i < 3; i++)
    if (pages[i])
      ShowWindow(pages[i], i == at ? 5 : 0);
  page_at = at;
  static const char *const titles[][2] = {
      {"License Agreement", "Please review the license terms."},
      {"Choose Install Location", "Choose the folder in which to install Ciuki Sample."},
      {"Installing", "Install actions are stubbed in this fixture (f5-15)."}};
  SetDlgItemTextA(outer, 1037, titles[at][0]);
  SetDlgItemTextA(outer, 1038, titles[at][1]);
  SetDlgItemTextA(outer, IDOK, at == 2 ? "&Finish" : at == 1 ? "&Install" : "&Next >");
  EnableWindow(GetDlgItem(outer, 3), at > 0);
  EnableWindow(GetDlgItem(outer, IDOK),
               at != 0 || IsDlgButtonChecked(pages[0], 1034) == BST_CHECKED);
  HWND first = GetNextDlgTabItem(pages[at], 0, 0);
  u32_dialog_focus(outer, first ? first : GetDlgItem(outer, IDOK));
}
static intptr_t W32API outer_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_INITDIALOG) {
    RECT r = {15, 35, 0, 0};
    MapDialogRect(h, &r);
    pages[0] = CreateDialogParamA(FIXTURE, (const char *)(uintptr_t)111, h,
                                  page_proc, 0);
    pages[1] = CreateDialogParamA(FIXTURE, (const char *)(uintptr_t)103, h,
                                  page_proc, 0);
    pages[2] = 0;
    for (UINT i = 0; i < 2; i++)
      SetWindowPos(pages[i], 0, r.left, r.top, 0, 0, 0x15);
    SetDlgItemTextA(pages[0], 1000,
                    "CIUKI SAMPLE LICENSE\r\n\r\nThis fixture authors an "
                    "installer-style page sequence for the dialog manager. "
                    "It is not the NSIS installer of the census.");
    SetDlgItemTextA(pages[1], 301, "C:\\Program Files\\Ciuki Sample");
    show_page(h, 0);
    return 0;
  }
  if (m == WM_COMMAND && (wp >> 16) == BN_CLICKED) {
    UINT id = (UINT)(wp & 0xffff);
    if (id == IDCANCEL) {
      EndDialog(h, IDCANCEL);
      return 1;
    }
    if (id == 3 && page_at > 0) {
      show_page(h, page_at - 1);
      return 1;
    }
    if (id == IDOK) {
      if (page_at == 1) {
        RECT r = {15, 35, 236, 90};
        MapDialogRect(h, &r);
        pages[2] = CreateWindowExA(0, "STATIC", "Extracting files (stubbed).",
                                   WS_CHILD, r.left, r.top, r.right, r.bottom,
                                   h, (HANDLE)(uintptr_t)1100, FIXTURE, 0);
        if (pages[2])
          SendMessageA(pages[2], WM_SETFONT,
                       SendMessageA(h, WM_GETFONT, 0, 0), 0);
        show_page(h, 2);
        return 1;
      }
      if (page_at == 2) {
        EndDialog(h, IDOK);
        return 1;
      }
      show_page(h, page_at + 1);
      return 1;
    }
  }
  return 0;
}
static char chosen_folder[260];
static void installer_script(HWND dlg, UINT why, UINT step) {
  (void)why;
  switch (step) {
  case 0:
    CHECK(page_at == 0 && !IsWindowEnabled(GetDlgItem(dlg, IDOK)));
    CHECK(IsChild(dlg, GetFocus()));
    key(VK_TAB);
    break;
  case 1:
    CHECK(GetDlgCtrlID(GetFocus()) == 1034);
    key(VK_SPACE);
    break;
  case 2:
    CHECK(IsWindowEnabled(GetDlgItem(dlg, IDOK)));
    key(VK_RETURN);
    break;
  case 3:
    CHECK(page_at == 1 && GetFocus() == GetDlgItem(pages[1], 301));
    chr('X');
    break;
  case 4:
    GetDlgItemTextA(pages[1], 301, chosen_folder, sizeof(chosen_folder));
    CHECK(!strcmp(chosen_folder, "X"));
    syschr('b');
    break;
  case 5:
    CHECK(page_at == 0);
    key(VK_RETURN);
    break;
  case 6:
    CHECK(page_at == 1);
    key(VK_RETURN);
    break;
  case 7:
    CHECK(page_at == 2);
    key(VK_RETURN);
    break;
  default:
    CHECK(!"installer script overran");
  }
}
static void test_installer(void) {
  HWND owner = owner_window("Owner", WS_CAPTION | 0x80000u, 600, 420);
  script(installer_script);
  CHECK(DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)110, owner,
                        outer_proc, 0) == IDOK);
  printf("INSTALLER pages license -> directory (%s) -> back -> finish\n",
         chosen_folder);
  script(0);
  DestroyWindow(owner);
}

/* ---- pinned frames ---------------------------------------------------------- */
static char frame_name[64];
static UINT capture_key = VK_ESCAPE;
static void capture_script(HWND dlg, UINT why, UINT step) {
  (void)dlg, (void)why;
  if (step == 0) {
    frame(frame_name);
    key(capture_key);
  } else if (step > 3)
    CHECK(!"capture did not close");
}
static void gallery_fill(HWND dlg) {
  SendDlgItemMessageA(dlg, 204, BM_SETCHECK, BST_CHECKED, 0);
  SendDlgItemMessageA(dlg, 205, BM_SETCHECK, BST_INDETERMINATE, 0);
  SendDlgItemMessageA(dlg, 206, BM_SETCHECK, BST_CHECKED, 0);
  SetDlgItemTextA(dlg, 214, "Editable");
  SetDlgItemTextA(dlg, 215, "secret");
  SetDlgItemTextA(dlg, 216, "Read-only");
  SetDlgItemTextA(dlg, 217, "Multi-line edit\r\nsecond line\r\nthird line\r\nfourth");
  static const char *const rows[] = {"Alpha", "Bravo", "Charlie", "Delta",
                                     "Echo", "Foxtrot"};
  for (UINT i = 0; i < 6; i++) {
    SendDlgItemMessageA(dlg, 218, LB_ADDSTRING, 0, (LPARAM)rows[i]);
    SendDlgItemMessageA(dlg, 219, CB_ADDSTRING, 0, (LPARAM)rows[i]);
    SendDlgItemMessageA(dlg, 220, CB_ADDSTRING, 0, (LPARAM)rows[i]);
    SendDlgItemMessageA(dlg, 221, CB_ADDSTRING, 0, (LPARAM)rows[i]);
  }
  SendDlgItemMessageA(dlg, 218, LB_SETCURSEL, 2, 0);
  SendDlgItemMessageA(dlg, 219, CB_SETCURSEL, 1, 0);
  SendDlgItemMessageA(dlg, 220, CB_SETCURSEL, 3, 0);
  SCROLLINFO s = {sizeof(s), SIF_ALL, 0, 100, 20, 30, 0};
  SendDlgItemMessageA(dlg, 222, SBM_SETSCROLLINFO, 1, (LPARAM)&s);
  SendDlgItemMessageA(dlg, 223, SBM_SETSCROLLINFO, 1, (LPARAM)&s);
  SendDlgItemMessageA(dlg, 225, STM_SETICON,
                      (WPARAM)LoadIconA(0, (const char *)(uintptr_t)32516), 0);
}
static intptr_t W32API gallery_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_INITDIALOG) {
    gallery_fill(h);
    if (lp == 1) {
      HWND e = GetDlgItem(h, 214);
      u32_dialog_focus(h, e);
      SendMessageA(e, EM_SETSEL, 2, 6);
      return 0;
    }
    return 1;
  }
  return record_proc(h, m, wp, lp);
}
static void dropped_script(HWND dlg, UINT why, UINT step) {
  (void)why;
  if (step == 0) {
    SendDlgItemMessageA(dlg, 219, CB_SHOWDROPDOWN, 1, 0);
    return;
  }
  if (step == 1) {
    frame(frame_name);
    SendDlgItemMessageA(dlg, 219, CB_SHOWDROPDOWN, 0, 0);
    key(VK_ESCAPE);
    return;
  }
  if (step > 4)
    CHECK(!"dropped frame did not close");
}
static void frames_at(UINT width, UINT height) {
  u32_screen_w = width;
  u32_screen_h = height;
  char suffix[16];
  snprintf(suffix, sizeof(suffix), "%ux%u", width, height);
  HWND owner = owner_window("Ciuki Sample", WS_CAPTION | 0x80000u | 0x40000u,
                            (int)width - 64, (int)height - 96);
  script(capture_script);
  snprintf(frame_name, sizeof(frame_name), "dialog-classic-%s", suffix);
  DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)100, owner, record_proc, 0);
  snprintf(frame_name, sizeof(frame_name), "dialog-system-font-%s", suffix);
  idle_count = 0;
  DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)102, owner, record_proc, 0);
  snprintf(frame_name, sizeof(frame_name), "controls-gallery-%s", suffix);
  idle_count = 0;
  DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)101, owner, gallery_proc, 0);
  snprintf(frame_name, sizeof(frame_name), "controls-edit-focus-%s", suffix);
  idle_count = 0;
  DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)101, owner, gallery_proc, 1);
  script(dropped_script);
  snprintf(frame_name, sizeof(frame_name), "combo-dropped-%s", suffix);
  DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)101, owner, gallery_proc, 0);
  script(capture_script);
  static const struct {
    const char *name, *text, *caption;
    UINT type;
  } boxes[] = {
      {"msgbox-ok-information", "Setup has finished installing Ciuki Sample.",
       "Ciuki Sample Setup", MB_OK | MB_ICONASTERISK},
      {"msgbox-okcancel-exclamation",
       "The destination folder already exists.\nDo you want to continue?",
       "Warning", MB_OKCANCEL | MB_ICONEXCLAMATION},
      {"msgbox-yesnocancel-question", "Save changes to Untitled?", "CiukNote",
       MB_YESNOCANCEL | MB_ICONQUESTION},
      {"msgbox-abortretryignore-hand",
       "Cannot read from drive E:.\nThe disc may be missing or unreadable.",
       "Error", MB_ABORTRETRYIGNORE | MB_ICONHAND | MB_DEFBUTTON2}};
  capture_key = VK_RETURN;
  for (UINT i = 0; i < 4; i++) {
    snprintf(frame_name, sizeof(frame_name), "%s-%s", boxes[i].name, suffix);
    idle_count = 0;
    MessageBoxA(owner, boxes[i].text, boxes[i].caption, boxes[i].type);
  }
  capture_key = VK_ESCAPE;
  menus_frames(owner, suffix);
  script(0);
  DestroyWindow(owner);
}
static void test_frames(void) {
  frames_at(640, 480);
  frames_at(800, 600);
  CHECK(frame_count >= 20);
}

/* ---- G15: WM_HELP, F1 and What's This? ----
 * Windows 98: F1 sends WM_HELP (HELPINFO_WINDOW, the control, its help id,
 * the pointer) to the focused control and DefWindowProc passes it to the
 * parent; Shift+F1 is SC_CONTEXTHELP: the help arrow until the next click,
 * which sends WM_HELP for the window under the pointer and is not delivered;
 * Esc ends the mode. */
static void raw_input(HWND h, UINT type, UINT code, UINT value, UINT value2) {
  struct u32_window *root = u32_root(u32_window(h));
  UINT data[10] = {0, 0, 0, type, 0, 0, code, value, value2, 0};
  event(root, type == CIUKI_INPUT_MOTION ? DESK_MOTION : type == CIUKI_INPUT_BUTTON ? DESK_BUTTON : DESK_KEY, data, 10);
}
static void pump_all(void) {
  MSG m;
  for (UINT i = 0; i < 400 && PeekMessageA(&m, 0, 0, 0, 1); i++) {
    TranslateMessage(&m);
    DispatchMessageA(&m);
  }
}
static void raw_key(HWND h, UINT scan, UINT down) {
  raw_input(h, CIUKI_INPUT_KEY, scan, down, 0);
  pump_all();
}
static void raw_click(HWND owner, HWND target) {
  RECT r;
  GetWindowRect(target, &r);
  POINT so = u32_surface_origin(u32_window(owner));
  raw_input(owner, CIUKI_INPUT_MOTION, 0, (UINT)(r.left + 4 - so.x), (UINT)(r.top + 4 - so.y));
  pump_all();
  raw_input(owner, CIUKI_INPUT_BUTTON, 1, 1, 0);
  pump_all();
  raw_input(owner, CIUKI_INPUT_BUTTON, 1, 0, 0);
  pump_all();
}
static void test_help(void) {
  HWND owner = owner_window("Help owner", WS_CAPTION | 0x80000u, 300, 200);
  UINT activate[2] = {1, 1};
  event(u32_window(owner), DESK_V3_ACTIVATE, activate, 2);
  pump_all();
  HWND edit = CreateWindowExA(0, "EDIT", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 10, 10, 120, 22,
                              owner, (HANDLE)(uintptr_t)41, FIXTURE, 0);
  HWND button = CreateWindowExA(0, "BUTTON", "OK", WS_CHILD | WS_VISIBLE, 10, 50, 80, 24,
                                owner, (HANDLE)(uintptr_t)42, FIXTURE, 0);
  CHECK(edit && button);
  pump_all();
  /* Window help ids: SetWindowContextHelpId / GetWindowContextHelpId. */
  CHECK(SetWindowContextHelpId(edit, 7001) && GetWindowContextHelpId(edit) == 7001 &&
        GetWindowContextHelpId(button) == 0);
  CHECK(!SetWindowContextHelpId(0, 1) && GetLastError() == 1400 && GetWindowContextHelpId(0) == 0);
  CHECK(!u32_help_mode());
  /* F1 with the edit focused: HELPINFO_WINDOW for the edit, delivered to its parent. */
  SetFocus(edit);
  owner_help_count = 0;
  raw_key(owner, 0x3b, 1);
  raw_key(owner, 0x3b, 0);
  POINT cursor;
  GetCursorPos(&cursor);
  CHECK(owner_help_count == 1 && owner_help.cbSize == sizeof(HELPINFO) && owner_help.iContextType == HELPINFO_WINDOW &&
        owner_help.iCtrlId == 41 && owner_help.hItemHandle == edit && owner_help.dwContextId == 7001 &&
        owner_help.MousePos.x == cursor.x && owner_help.MousePos.y == cursor.y);
  /* The button has no help id and reports its own id. */
  SetFocus(button);
  raw_key(owner, 0x3b, 1);
  raw_key(owner, 0x3b, 0);
  CHECK(owner_help_count == 2 && owner_help.iCtrlId == 42 && owner_help.hItemHandle == button && owner_help.dwContextId == 0);
  /* F1 with Ctrl or Alt is not help. */
  raw_key(owner, 0x1d, 1);
  raw_key(owner, 0x3b, 1);
  raw_key(owner, 0x3b, 0);
  raw_key(owner, 0x1d, 0);
  raw_key(owner, 0x38, 1);
  raw_key(owner, 0x3b, 1);
  raw_key(owner, 0x3b, 0);
  raw_key(owner, 0x38, 0);
  CHECK(owner_help_count == 2 && !u32_help_mode());
  /* A window nobody answers ignores WM_HELP (there is no WinHelp engine); a child passes it up. */
  WNDCLASSA plain = {.lpfnWndProc = DefWindowProcA, .lpszClassName = "Help plain"};
  CHECK(RegisterClassA(&plain));
  HWND top = CreateWindowExA(0, "Help plain", "p", 0, 0, 0, 10, 10, 0, 0, FIXTURE, 0);
  HWND leaf = CreateWindowExA(0, "Help plain", "c", WS_CHILD, 0, 0, 5, 5, top, (HANDLE)(uintptr_t)3, FIXTURE, 0);
  CHECK(top && leaf);
  HELPINFO hi = {sizeof(hi), HELPINFO_WINDOW, 3, leaf, 0, {0, 0}};
  CHECK(SendMessageA(leaf, WM_HELP, 0, (LPARAM)&hi) == 0 && SendMessageA(top, WM_HELP, 0, (LPARAM)&hi) == 0);
  DestroyWindow(top);
  /* Shift+F1: the help arrow until the click. */
  HCURSOR before = GetCursor();
  SetFocus(edit);
  raw_key(owner, 0x2a, 1);
  raw_key(owner, 0x3b, 1);
  raw_key(owner, 0x3b, 0);
  raw_key(owner, 0x2a, 0);
  CHECK(u32_help_mode() && GetCursor() == (HCURSOR)(uintptr_t)32651u && owner_help_count == 2);
  /* The click is the help request for the button under it, not a click. */
  owner_last_command = 0;
  HWND focus_before = GetFocus();
  raw_click(owner, button);
  CHECK(!u32_help_mode());
  CHECK(GetCursor() == before);
  CHECK(owner_help_count == 3);
  CHECK(owner_help.hItemHandle == button && owner_help.iCtrlId == 42);
  CHECK(owner_last_command == 0 && GetFocus() == focus_before);
  /* Esc ends the mode without delivering the key. */
  raw_key(owner, 0x2a, 1);
  raw_key(owner, 0x3b, 1);
  raw_key(owner, 0x3b, 0);
  raw_key(owner, 0x2a, 0);
  CHECK(u32_help_mode());
  raw_key(owner, 0x01, 1);
  MSG m;
  CHECK(!u32_help_mode() && GetCursor() == before && !PeekMessageA(&m, edit, WM_KEYDOWN, WM_KEYDOWN, 0) &&
        owner_help_count == 3);
  raw_key(owner, 0x01, 0);
  /* The mode ends after one click, a normal click works again, and the edit gets the id of its own help. */
  SendMessageA(owner, WM_SYSCOMMAND, SC_CONTEXTHELP, 0);
  CHECK(u32_help_mode());
  raw_click(owner, edit);
  CHECK(!u32_help_mode() && owner_help_count == 4 && owner_help.hItemHandle == edit && owner_help.dwContextId == 7001);
  raw_click(owner, edit);
  CHECK(owner_help_count == 4 && GetFocus() == edit);
  /* WS_EX_CONTEXTHELP puts the "?" caption button on the window (v3 style bit), also for a
   * template with DS_CONTEXTHELP; the desktop's HELP message starts What's This?. */
  UINT before_create = outgoing_count;
  HWND helper = CreateWindowExA(WS_EX_CONTEXTHELP, "Help plain", "dialog", WS_CAPTION | WS_VISIBLE, 0, 0, 200, 100, 0, 0, FIXTURE, 0);
  CHECK(helper && (u32_window(helper)->exstyle & WS_EX_CONTEXTHELP));
  UINT created_style = 0xffffffffu;
  for (UINT i = before_create; i < outgoing_count; i++)
    if (outgoing[i].data[1] == DESK_CREATE_WINDOW && desk_get32(outgoing[i].data + 8) == u32_window(helper)->wire)
      created_style = desk_get32(outgoing[i].data + 16);
  CHECK(created_style != 0xffffffffu && (created_style & DESK_V3_CONTEXTHELP));
  CHECK(!(u32_style(u32_window(owner)) & DESK_V3_CONTEXTHELP) && (u32_style(u32_window(helper)) & DESK_V3_CONTEXTHELP));
  CHECK(!u32_help_mode());
  event(u32_window(helper), DESK_V3_HELP, 0, 0);
  pump_all();
  CHECK(u32_help_mode());
  raw_key(helper, 0x01, 1);
  raw_key(helper, 0x01, 0);
  CHECK(!u32_help_mode());
  DestroyWindow(helper);
  #pragma pack(push, 2)
  static const struct { DWORD style, ex; uint16_t cdit; int16_t x, y, cx, cy; uint16_t menu, cls, title; } tpl =
      {WS_POPUP | WS_CAPTION | DS_CONTEXTHELP, 0, 0, 0, 0, 100, 50, 0, 0, 0};
  #pragma pack(pop)
  HWND dlg = CreateDialogIndirectParamA(FIXTURE, (const DLGTEMPLATE *)&tpl, 0, 0, 0);
  CHECK(dlg && (GetWindowLongA(dlg, GWL_EXSTYLE) & WS_EX_CONTEXTHELP));
  DestroyWindow(dlg);
  DestroyWindow(owner);
}

/* ---- q3exec2: Installer VISE wizard pages ------------------------------- */
/* The Quake III Arena demo installer (MindVision Installer VISE 3.x) shows
 * each wizard page as its own modal dialog owned by a full-screen background
 * window. A page saves its screen position on WM_DESTROY (GetWindowRect,
 * then ClientToScreen of GetParent) and the next page restores it in
 * WM_INITDIALOG (ScreenToClient of GetParent, MoveWindow); the first page is
 * centred on its parent, or on the desktop when the parent is hidden
 * (vise32ex.dll 0x10049be0, 0x1001e080, 0x1002b150). VISE takes every
 * DialogBoxParam result except Cancel (2) and Back (12) as Next, so a page
 * the desktop cannot show is skipped without a trace. */
static POINT vise_saved;
static HWND vise_background;
static UINT vise_pages, vise_visible[4], vise_owner_visible[4];
static RECT vise_rects[4];
static DWORD vise_page_wire, vise_page_generation, vise_close_pings;
/* q3exec3: the desktop pings its windows every second. A PING it queued
 * for the Welcome page (and one for the background) just before it read
 * the page's DESK_CLOSE reaches USER in the same batch as the RESULT and
 * the DESK_CLOSED answer, while DestroyWindow waits; the page's PING must
 * not be answered (its wire id is gone), the background's must be. */
static void vise_push(UINT op, DWORD wire, DWORD generation, UINT n, DWORD value) {
  CHECK(in_tail - in_head < 256);
  struct ciuki_message *m = &incoming[in_tail++ % 256];
  desk_v3_message(m, op, n, 0, wire, generation);
  if (n)
    desk_put32(m->data + 16, value);
}
/* q3exec4: the production desktop answers CREATE and PLACE with
 * DESK_CONFIGURE (apps/desktop/client.c v3_place, v3_configure): the frame
 * sits at the x,y it was sent and the content, which CONFIGURE reports,
 * at x + 3, y + 24 (default frame border and title) unless the window is a
 * popup. Each page then must stay where USER placed it. */
static BOOL vise_configure;
static void vise_configure_reply(const struct ciuki_message *sent) {
  UINT op = sent->data[1];
  if (sent->data[0] != DESK_V3_VERSION || (op != DESK_V3_PLACE && op != DESK_CREATE_WINDOW))
    return;
  const uint8_t *b = sent->data + 16;
  DWORD x, y, w, h, scale, state, style;
  if (op == DESK_V3_PLACE)
    x = desk_get32(b), y = desk_get32(b + 4), w = desk_get32(b + 8), h = desk_get32(b + 12),
    scale = desk_get32(b + 16), state = desk_get32(b + 20), style = desk_get32(b + 24);
  else
    style = desk_get32(b), x = desk_get32(b + 12), y = desk_get32(b + 16), w = desk_get32(b + 20),
    h = desk_get32(b + 24), scale = desk_get32(b + 28), state = 0;
  if (state == 3)
    return;
  BOOL popup = (style & 3) == DESK_V3_POPUP;
  CHECK(in_tail - in_head < 256);
  struct ciuki_message *m = &incoming[in_tail++ % 256];
  desk_v3_message(m, DESK_CONFIGURE, 32, 0, desk_get32(sent->data + 8), desk_get32(sent->data + 12));
  DWORD v[8] = {w, h, scale ? scale : 1, 1, x + (popup ? 0 : 3), y + (popup ? 0 : 24), state, style};
  for (UINT k = 0; k < 8; k++)
    desk_put32(m->data + 16 + k * 4, v[k]);
}
static void vise_close_hook(const struct ciuki_message *sent, BOOL after_result) {
  if (after_result && vise_configure)
    vise_configure_reply(sent);
  if (sent->data[0] != DESK_V3_VERSION || sent->data[1] != DESK_CLOSE ||
      desk_get32(sent->data + 8) != vise_page_wire ||
      desk_get32(sent->data + 12) != vise_page_generation)
    return;
  if (!after_result) {
    struct u32_window *b = u32_window(vise_background);
    CHECK(b && b->wire);
    vise_push(DESK_PING, vise_page_wire, vise_page_generation, 4, 0x51);
    vise_push(DESK_PING, b->wire, b->generation, 4, 0x52);
    vise_close_pings++;
  } else
    vise_push(DESK_CLOSED, vise_page_wire, vise_page_generation, 0, 0);
}
HWND GetDesktopWindow(void);
static void vise_center(HWND dlg) {
  HWND parent = GetParent(dlg);
  if (!parent || !IsWindowVisible(parent))
    parent = GetDesktopWindow();
  RECT p, d;
  GetWindowRect(parent, &p);
  GetWindowRect(dlg, &d);
  int w = d.right - d.left, h = d.bottom - d.top;
  MoveWindow(dlg, p.left + ((p.right - p.left) - w) / 2,
             p.top + ((p.bottom - p.top) - h) / 2, w, h, 0);
}
static intptr_t W32API vise_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_INITDIALOG) {
    HFONT font = (HFONT)SendMessageA(h, WM_GETFONT, 0, 0);
    for (HWND c = GetWindow(h, 5); c; c = GetWindow(c, 2))
      SendMessageA(c, WM_SETFONT, (WPARAM)font, 0);
    SetWindowTextA(h, lp ? "Software License Agreement" : "Welcome");
    if (lp) {
      static char text[10240];
      for (UINT i = 0; i + 1 < sizeof(text); i++)
        text[i] = i % 72 == 71 ? '\n' : i % 72 == 70 ? '\r' : (char)('A' + i % 26);
      SetDlgItemTextA(h, 1200, text);
    }
    EnableWindow(GetDlgItem(h, 12), lp != 0);
    if (!lp) {
      struct u32_window *page = u32_window(h);
      CHECK(page && page->wire && page->generation);
      vise_page_wire = page->wire, vise_page_generation = page->generation;
    }
    if (vise_saved.x == 0x8000 && vise_saved.y == 0x8000)
      vise_center(h);
    else {
      POINT at = vise_saved;
      RECT r;
      ScreenToClient(GetParent(h), &at);
      GetWindowRect(h, &r);
      MoveWindow(h, at.x, at.y, r.right - r.left, r.bottom - r.top, 1);
    }
    return 1;
  }
  if (m == WM_DESTROY) {
    RECT r;
    GetWindowRect(h, &r);
    vise_saved = (POINT){r.left, r.top};
    ClientToScreen(GetParent(h), &vise_saved);
    return 0;
  }
  if (m == WM_COMMAND && ((wp & 0xffff) == IDOK || (wp & 0xffff) == IDCANCEL ||
                          (wp & 0xffff) == 12)) {
    EndDialog(h, wp & 0xffff);
    return 1;
  }
  return 0;
}
static LRESULT W32API vise_background_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_ENTERIDLE) /* the harness drives modal loops from the owner */
    return owner_proc(h, m, wp, lp);
  if (m == WM_CREATE)
    EnableMenuItem(GetSystemMenu(h, 0), SC_CLOSE, MF_GRAYED);
  if (m == WM_SYSCOMMAND && wp == SC_CLOSE)
    return 0;
  return DefWindowProcA(h, m, wp, lp);
}
static void vise_page_script(HWND dlg, UINT why, UINT step) {
  (void)why;
  if (step)
    return;
  CHECK(vise_pages < 4);
  vise_visible[vise_pages] = IsWindowVisible(dlg);
  GetWindowRect(dlg, &vise_rects[vise_pages]);
  vise_owner_visible[vise_pages] = IsWindowVisible(vise_background);
  vise_pages++;
  /* Let the page's frame updates reach the desktop, then the real input
   * path: the desktop's key press, its text and the release. */
  ui_kernel_pause(50);
  MSG m;
  while (PeekMessageA(&m, 0, 0, 0, 1))
    if (!IsDialogMessageA(dlg, &m)) {
      TranslateMessage(&m);
      DispatchMessageA(&m);
    }
  ui_kernel_pause(50);
  raw_input(dlg, CIUKI_INPUT_KEY, 0x1c, 1, 0);
  raw_input(dlg, CIUKI_INPUT_TEXT, '\r', 0, 0);
  raw_input(dlg, CIUKI_INPUT_KEY, 0x1c, 0, 0);
}
/* q3exec4: the Choose Destination Location page (template 108) fills its
 * edit control 1006 in WM_INITDIALOG and reads the folder back in WM_DESTROY
 * (vise32ex.dll 0x1000bbc2: GetDlgItemTextA(hDlg, 1006) when Next ended the
 * page); WM_DESTROY reaches a dialog while its controls still exist. */
static char vise_dest[260];
static BOOL vise_dest_next;
static intptr_t W32API vise_dest_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_INITDIALOG) {
    SetDlgItemTextA(h, 1006, "c:\\Q3Ademo");
    vise_dest_next = 0;
    return 1;
  }
  if (m == WM_DESTROY && vise_dest_next) {
    CHECK(GetDlgItem(h, 1006) && IsWindow(GetDlgItem(h, 1006)));
    GetDlgItemTextA(h, 1006, vise_dest, 0x103);
    return 0;
  }
  if (m == WM_COMMAND && (wp & 0xffff) == IDOK) {
    vise_dest_next = 1;
    EndDialog(h, 1);
    return 1;
  }
  return 0;
}
/* q3exec4: the Finished page (template 12033) hides each of its three
 * option check boxes whose label the script leaves empty (all three in the
 * Quake III demo script) with ShowWindow(SW_HIDE) in WM_INITDIALOG
 * (0x1000feff). A hidden control must leave no pixels on the page. */
static UINT vise_ink[4];
static UINT vise_control_ink(HWND dlg, int id) {
  struct u32_window *root = u32_window(dlg), *c = u32_window(GetDlgItem(dlg, id));
  CHECK(root && c && root->surface.pixels);
  POINT a = u32_origin(c), b = u32_surface_origin(root);
  RECT r;
  GetClientRect(c->handle, &r);
  const uint32_t *px = root->surface.pixels;
  UINT pitch = root->surface.pitch / 4, ink = 0;
  int x0 = a.x - b.x, y0 = a.y - b.y;
  CHECK(x0 >= 2 && y0 >= 0);
  uint32_t background = px[y0 * pitch + x0 - 2] & 0xffffff;
  for (int y = 0; y < r.bottom; y++)
    for (int x = 0; x < r.right; x++)
      if ((UINT)(x0 + x) < root->surface.width && (UINT)(y0 + y) < root->surface.height)
        ink += (px[(y0 + y) * pitch + x0 + x] & 0xffffff) != background;
  return ink;
}
static intptr_t W32API vise_finish_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)lp;
  if (m == WM_INITDIALOG) {
    SetWindowTextA(h, "Finished");
    SetDlgItemTextA(h, 901, "Setup is complete and Quake 3 Arena Demo is now installed!");
    SetDlgItemTextA(h, 902, "Click Close to end the Setup");
    for (int id = 1023; id <= 1025; id++)
      ShowWindow(GetDlgItem(h, id), 0 /* SW_HIDE */);
    return 1;
  }
  if (m == WM_COMMAND && (wp & 0xffff) == IDOK) {
    EndDialog(h, 1);
    return 1;
  }
  return 0;
}
static void vise_finish_script(HWND dlg, UINT why, UINT step) {
  (void)why;
  if (step)
    return;
  ui_kernel_pause(50);
  MSG m;
  while (PeekMessageA(&m, 0, 0, 0, 1))
    if (!IsDialogMessageA(dlg, &m)) {
      TranslateMessage(&m);
      DispatchMessageA(&m);
    }
  for (int k = 0; k < 3; k++) {
    CHECK(!IsWindowVisible(GetDlgItem(dlg, 1023 + k)));
    vise_ink[k] = vise_control_ink(dlg, 1023 + k);
  }
  vise_ink[3] = vise_control_ink(dlg, 901);
  /* Hiding a painted control later exposes the page beneath it. */
  ShowWindow(GetDlgItem(dlg, 902), 0 /* SW_HIDE */);
  while (PeekMessageA(&m, 0, 0, 0, 1))
    if (!IsDialogMessageA(dlg, &m)) {
      TranslateMessage(&m);
      DispatchMessageA(&m);
    }
  vise_ink[2] += vise_control_ink(dlg, 902);
  raw_input(dlg, CIUKI_INPUT_KEY, 0x1c, 1, 0);
  raw_input(dlg, CIUKI_INPUT_TEXT, '\r', 0, 0);
  raw_input(dlg, CIUKI_INPUT_KEY, 0x1c, 0, 0);
}
/* Every packet must pass the desktop's own parser against the surface its
 * window has there, and nothing may follow a window's DESK_CLOSE: the
 * desktop drops the connection for a refused packet (desk_v3_receive), every
 * window of the program with it. Surfaces are tracked from CREATE/RESIZE. */
static void vise_check_wire(UINT from) {
  struct vise_surface { DWORD wire, generation, w, h, closed; } sizes[64];
  UINT known = 0;
  for (UINT i = from; i < outgoing_count; i++) {
    const struct ciuki_message *m = &outgoing[i];
    if (m->data[0] != DESK_V3_VERSION)
      continue;
    struct desk_packet p;
    DWORD wire = desk_get32(m->data + 8), generation = desk_get32(m->data + 12);
    /* A per-window message names a live window: never window 0. */
    CHECK(m->data[1] == DESK_HELLO || m->data[1] == DESK_V3_CLIPBOARD ||
          m->data[1] == DESK_INPUT_SETTINGS || (wire && generation));
    struct ciuki_surface_info info = {sizeof(info), 0, 0, 0, CIUKI_SURFACE_XRGB8888, 0};
    UINT k = 0;
    while (k < known && (sizes[k].wire != wire || sizes[k].generation != generation))
      k++;
    if (m->data[1] == DESK_CREATE_WINDOW || m->data[1] == DESK_V3_RESIZE) {
      CHECK(k < 64);
      if (k == known)
        sizes[known++] = (struct vise_surface){wire, generation, 0, 0, 0};
      sizes[k].w = desk_get32(m->data + (m->data[1] == DESK_CREATE_WINDOW ? 36 : 16));
      sizes[k].h = desk_get32(m->data + (m->data[1] == DESK_CREATE_WINDOW ? 40 : 20));
    }
    if (k < known) {
      CHECK(!sizes[k].closed);
      info.width = sizes[k].w, info.height = sizes[k].h;
      if (m->data[1] == DESK_CLOSE)
        sizes[k].closed = 1;
    }
    /* fx-exeicons: a WINDOW_ICON carries its own size x size icon surface. */
    if (m->data[1] == DESK_V3_WINDOW_ICON && m->fd_count)
      info.width = info.height = desk_get32(m->data + 16);
    info.stride = info.width * 4;
    info.allocation_bytes = (info.stride * info.height + 4095u) & ~4095u;
    CHECK(desk_parse(m, 1, &info, &p));
  }
}
static void test_vise(void) {
  WNDCLASSA c = {.style = 3, .lpfnWndProc = vise_background_proc,
                 .hbrBackground = (HBRUSH)(uintptr_t)(COLOR_WINDOW + 1),
                 .lpszClassName = "VISE background"};
  CHECK(RegisterClassA(&c));
  UINT from = outgoing_count;
  vise_background = CreateWindowExA(0, "VISE background", "Quake 3 Arena Demo Setup",
                                     0x00cf0000, (int)0x80000000, (int)0x80000000,
                                     (int)0x80000000, (int)0x80000000, 0, 0, FIXTURE, 0);
  CHECK(vise_background);
  ShowWindow(vise_background, 3); /* SW_SHOWMAXIMIZED */
  UpdateWindow(vise_background);
  drain(0);
  vise_saved = (POINT){0x8000, 0x8000};
  script(vise_page_script);
  desk_reply_hook = vise_close_hook;
  vise_configure = 1;
  CHECK(DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)140, vise_background, vise_proc, 0) == IDOK);
  CHECK(vise_close_pings == 1);
  {
    struct u32_window *b = u32_window(vise_background);
    UINT pongs = 0;
    for (UINT i = from; i < outgoing_count; i++)
      if (outgoing[i].data[0] == DESK_V3_VERSION && outgoing[i].data[1] == DESK_PONG) {
        CHECK(desk_get32(outgoing[i].data + 8) == b->wire &&
              desk_get32(outgoing[i].data + 12) == b->generation &&
              desk_get32(outgoing[i].data + 16) == 0x52);
        pongs++;
      }
    CHECK(pongs == 1);
  }
  UpdateWindow(vise_background);
  script(vise_page_script);
  CHECK(DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)141, vise_background, vise_proc, 1) == IDOK);
  script(0);
  /* q3exec4: the license page reopens exactly where the welcome page was,
   * after the desktop's CONFIGURE answers (no creeping placement). */
  CHECK(vise_rects[1].left == vise_rects[0].left && vise_rects[1].top == vise_rects[0].top);
  CHECK(vise_pages == 2 && vise_visible[0] && vise_visible[1] && vise_owner_visible[0] && vise_owner_visible[1]);
  /* The license page opens where the welcome page was. */
  RECT r;
  CHECK(vise_saved.x != 0x8000 && GetWindowRect(vise_background, &r));
  /* q3exec4: Next on the destination page keeps the folder it shows. */
  script(vise_page_script);
  CHECK(DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)142, vise_background, vise_dest_proc, 0) == 1);
  CHECK(vise_pages == 3 && !strcmp(vise_dest, "c:\\Q3Ademo"));
  /* q3exec4: the Finished page shows its message and none of the three
   * hidden option check boxes. */
  script(vise_finish_script);
  CHECK(DialogBoxParamA(FIXTURE, (const char *)(uintptr_t)143, vise_background, vise_finish_proc, 0) == 1);
  script(0);
  desk_reply_hook = 0;
  vise_configure = 0;
  CHECK(vise_ink[3] > 0 && !vise_ink[0] && !vise_ink[1] && !vise_ink[2]);
  /* A visible window destroyed right after painting: its last frame update
   * must not follow its DESK_CLOSE (the race that took the installer's
   * windows away). */
  HWND w = CreateWindowExA(0, "STATIC", "Starting setup", WS_POPUP | WS_CAPTION | WS_VISIBLE,
                           10, 10, 200, 100, 0, 0, FIXTURE, 0);
  drain(0);
  InvalidateRect(w, 0, 1);
  UpdateWindow(w);
  ui_kernel_pause(100);
  DestroyWindow(w);
  vise_check_wire(from);
  DestroyWindow(vise_background);
  printf("VISE wizard: welcome -> license -> destination (%s) -> finished, owner visible, close-time PING answered for the live window only, hidden options drawn nowhere, %u packets valid for the desktop\n",
         vise_dest, outgoing_count - from);
}
/* fx-bc-w32q round 6 (lead decisions 2026-11-11): child z-order at creation
 * and the tab order, WM_NCPAINT with its update region, the erase rule for
 * windows under an unpainted parent, the parent's exposed area after a
 * child moves, window DCs and GetDCEx regions, a NULL window procedure and
 * the desktop styles of captionless pop-ups (Wine 10.0 win32u/window.c,
 * win32u/dce.c, server/window.c; Wine's comctl32 listview, pager and
 * animate tests). */
static UINT r6_log[128], r6_count;
static HWND r6_who[128];
static WPARAM r6_wp[128];
static BOOL r6_skip_ncpaint;
static LRESULT W32API r6_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if ((m == WM_PAINT || m == 0x0085 || m == WM_ERASEBKGND) && r6_count < 128)
    r6_who[r6_count] = h, r6_wp[r6_count] = wp, r6_log[r6_count++] = m;
  if (m == 0x0085 && r6_skip_ncpaint)
    return 0;
  return DefWindowProcA(h, m, wp, lp);
}
static int r6_find(HWND h, UINT m, UINT from) {
  for (UINT i = from; i < r6_count; i++)
    if (r6_who[i] == h && r6_log[i] == m)
      return (int)i;
  return -1;
}
static void test_round6_paint_rules(void) {
  WNDCLASSA c = {.lpfnWndProc = r6_proc, .lpszClassName = "R6 Window"};
  CHECK(RegisterClassA(&c));
  HWND top = CreateWindowExA(0, "R6 Window", "r6", WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_VISIBLE, 0, 0, 300, 220,
                             0, 0, FIXTURE, 0);
  CHECK(top);
  /* 1. A new child goes to the bottom: creation order is the z-order from
   * the top, and WS_TABSTOP navigation follows it. */
  HWND a = CreateWindowExA(0, "R6 Window", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER, 10, 10, 60, 40,
                           top, (HMENU)1, FIXTURE, 0);
  HWND b = CreateWindowExA(0, "R6 Window", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 80, 10, 60, 40,
                           top, (HMENU)2, FIXTURE, 0);
  HWND d = CreateWindowExA(0, "R6 Window", "", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 150, 10, 60, 40,
                           top, (HMENU)3, FIXTURE, 0);
  CHECK(a && b && d && GetWindow(top, 5 /* GW_CHILD */) == a && GetWindow(a, 2) == b && GetWindow(b, 2) == d);
  CHECK(GetNextDlgTabItem(top, a, 0) == b && GetNextDlgTabItem(top, b, 0) == d && GetNextDlgTabItem(top, a, 1) == d);
  /* A window raised is above; SetParent puts a window on top of its new siblings. */
  CHECK(SetWindowPos(d, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) && GetWindow(top, 5) == d);
  CHECK(SetWindowPos(d, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) && GetWindow(top, 5) == a);
  drain(0);
  /* 2. The children of an invalidated parent get WM_NCPAINT (whole window:
   * wParam 1) from BeginPaint, after the parent's WM_PAINT and before their
   * WM_ERASEBKGND; a client-only invalidation sends none. */
  r6_count = 0;
  InvalidateRect(top, 0, 1);
  UpdateWindow(top);
  int pa = r6_find(top, WM_PAINT, 0), ca = r6_find(a, WM_PAINT, 0), na = r6_find(a, 0x0085, 0),
      ea = r6_find(a, WM_ERASEBKGND, 0);
  CHECK(pa >= 0 && ca > pa && na > ca && ea > na && r6_wp[na] == 1);
  CHECK(r6_find(b, 0x0085, 0) > 0 && r6_find(d, 0x0085, 0) > 0);
  drain(0);
  r6_count = 0;
  InvalidateRect(a, 0, 1);
  UpdateWindow(a);
  CHECK(r6_find(a, WM_PAINT, 0) >= 0 && r6_find(a, 0x0085, 0) < 0);
  /* RDW_FRAME invalidates the frame; RDW_UPDATENOW paints it now. */
  r6_count = 0;
  CHECK(RedrawWindow(a, 0, 0, 0x1 | 0x4 | 0x400 | 0x100 /* INVALIDATE ERASE FRAME UPDATENOW */));
  CHECK((na = r6_find(a, 0x0085, 0)) >= 0 && r6_wp[na] == 1);
  /* Part of a child's frame: wParam is that update region, in screen
   * coordinates (here the strip of A's left border the parent repaints). */
  drain(0);
  r6_count = 0;
  RECT strip = {10, 10, 11, 50}, wa;
  InvalidateRect(top, &strip, 1);
  UpdateWindow(top);
  CHECK((na = r6_find(a, 0x0085, 0)) >= 0 && r6_wp[na] > 1);
  /* The region was deleted after the message; the box was A's left column. */
  GetWindowRect(a, &wa);
  (void)wa;
  /* A window procedure that answers WM_NCPAINT itself owns its frame;
   * DispatchMessage sends a frame left pending by a WM_PAINT handler that
   * did not call BeginPaint. */
  drain(0);
  /* 3. Erasing waits for a parent that does not clip its children and still
   * has to paint: a grandchild moved inside B sends B no WM_ERASEBKGND or
   * WM_NCPAINT while TOP is unpainted (comctl32 pager set_child_seq). */
  HWND leaf = CreateWindowExA(0, "R6 Window", "", WS_CHILD | WS_VISIBLE, 0, 0, 20, 20, b, 0, FIXTURE, 0);
  CHECK(leaf);
  drain(0);
  InvalidateRect(top, 0, 1);
  InvalidateRect(b, 0, 1);
  r6_count = 0;
  CHECK(SetWindowPos(leaf, 0, 5, 5, 30, 30, SWP_NOZORDER | SWP_NOACTIVATE));
  CHECK(r6_find(b, WM_ERASEBKGND, 0) < 0 && r6_find(b, 0x0085, 0) < 0 && r6_find(leaf, WM_ERASEBKGND, 0) < 0);
  drain(0);
  /* With the parent painted, the erase happens now. */
  InvalidateRect(b, 0, 1);
  r6_count = 0;
  CHECK(SetWindowPos(leaf, 0, 0, 0, 20, 20, SWP_NOZORDER | SWP_NOACTIVATE));
  CHECK(r6_find(b, WM_ERASEBKGND, 0) >= 0);
  drain(0);
  /* 4. A child moved 10 pixels to the right uncovers a 10-pixel strip of
   * its parent, not its whole old rectangle (Wine expose_window). */
  ValidateRect(top, 0);
  CHECK(SetWindowPos(d, 0, 160, 10, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE));
  RECT u;
  CHECK(GetUpdateRect(top, &u, 0) && u.left == 150 && u.right == 160 && u.top == 10 && u.bottom == 50);
  drain(0);
  /* 5. A window DC covers the window rectangle with its origin at the
   * window's corner; GetDCEx clips by a screen-coordinate region with
   * DCX_INTERSECTRGN and removes it with DCX_EXCLUDERGN. */
  RECT box;
  HDC wdc = GetWindowDC(a);
  CHECK(wdc && GDI(int(W32API *)(HDC, RECT *), GetClipBox)(wdc, &box) && box.left == 0 && box.top == 0 &&
        box.right == 60 && box.bottom == 40);
  ReleaseDC(a, wdc);
  HDC cdc = GetDC(a);
  CHECK(cdc && GDI(int(W32API *)(HDC, RECT *), GetClipBox)(cdc, &box) && box.right == 58 && box.bottom == 38);
  ReleaseDC(a, cdc);
  POINT co = {0, 0};
  ClientToScreen(a, &co);
  HANDLE rgn = GDI(HANDLE(W32API *)(int, int, int, int), CreateRectRgn)(co.x + 5, co.y + 6, co.x + 25, co.y + 16);
  CHECK(rgn);
  HDC idc = GetDCEx(a, rgn, 0x80 /* DCX_INTERSECTRGN */);
  CHECK(idc && GDI(int(W32API *)(HDC, RECT *), GetClipBox)(idc, &box) && box.left == 5 && box.top == 6 &&
        box.right == 25 && box.bottom == 16);
  ReleaseDC(a, idc);
  rgn = GDI(HANDLE(W32API *)(int, int, int, int), CreateRectRgn)(co.x + 5, co.y + 6, co.x + 25, co.y + 16);
  HDC xdc = GetDCEx(a, rgn, 0x40 /* DCX_EXCLUDERGN */);
  CHECK(xdc && GDI(int(W32API *)(HDC, RECT *), GetClipBox)(xdc, &box) && box.left == 0 && box.top == 0 &&
        box.right == 58 && box.bottom == 38);
  ReleaseDC(a, xdc);
  rgn = GDI(HANDLE(W32API *)(int, int, int, int), CreateRectRgn)(co.x + 5, co.y + 6, co.x + 25, co.y + 16);
  HDC wrdc = GetDCEx(a, rgn, 0x81 /* DCX_WINDOW | DCX_INTERSECTRGN */);
  CHECK(wrdc && GDI(int(W32API *)(HDC, RECT *), GetClipBox)(wrdc, &box) && box.left == 6 && box.top == 7 &&
        box.right == 26 && box.bottom == 17);
  ReleaseDC(a, wrdc);
  /* 6. SetWindowLong(GWL_WNDPROC, 0) keeps the procedure and returns it,
   * without an error (comctl32 animate test; user32 test_SetWindowLong). */
  SetLastError(0xdeadbeef);
  LONG proc = GetWindowLongA(b, GWL_WNDPROC);
  CHECK(SetWindowLongA(b, GWL_WNDPROC, 0) == proc && GetWindowLongA(b, GWL_WNDPROC) == proc &&
        GetLastError() == 0xdeadbeef);
  CHECK(SetWindowLongW(b, GWL_WNDPROC, 0) && IsWindowUnicode(b));
  CHECK(SetWindowLongA(b, GWL_WNDPROC, 0) && !IsWindowUnicode(b) && GetWindowLongA(b, GWL_WNDPROC) == proc);
  r6_count = 0;
  SendMessageA(b, WM_PAINT, 0, 0);
  CHECK(r6_find(b, WM_PAINT, 0) >= 0);
  /* 7. Captionless pop-ups: a desktop POPUP with the frame of its style,
   * a tool pop-up never on the taskbar, a captioned one unchanged. */
  HWND thin = CreateWindowExA(0, "R6 Window", "", WS_POPUP | WS_BORDER, 0, 0, 50, 30, 0, 0, FIXTURE, 0);
  HWND dlg = CreateWindowExA(0, "R6 Window", "", WS_POPUP | WS_DLGFRAME, 0, 0, 50, 30, 0, 0, FIXTURE, 0);
  HWND size = CreateWindowExA(0, "R6 Window", "", WS_POPUP | WS_THICKFRAME, 0, 0, 50, 30, 0, 0, FIXTURE, 0);
  HWND tip = CreateWindowExA(WS_EX_TOOLWINDOW, "R6 Window", "", WS_POPUP | WS_BORDER, 0, 0, 50, 30, 0, 0,
                             FIXTURE, 0);
  CHECK(thin && dlg && size && tip);
  CHECK(u32_style(u32_window(thin)) == (DESK_V3_POPUP | DESK_V3_FRAME_EXACT | (1u << DESK_V3_FRAME_SHIFT)));
  CHECK(u32_style(u32_window(dlg)) == (DESK_V3_POPUP | DESK_V3_FRAME_EXACT | (3u << DESK_V3_FRAME_SHIFT)));
  CHECK(u32_style(u32_window(size)) == (DESK_V3_POPUP | DESK_V3_FRAME_EXACT | (3u << DESK_V3_FRAME_SHIFT) | DESK_V3_SIZING));
  CHECK(u32_style(u32_window(tip)) == (DESK_V3_POPUP | DESK_V3_FRAME_EXACT | (1u << DESK_V3_FRAME_SHIFT) | DESK_V3_NOTASK));
  /* lead 2026-12-10: a captioned window carries WS_THICKFRAME, WS_MINIMIZEBOX and WS_MAXIMIZEBOX to the
   * desktop (r6's top has a sizing border but neither button); a message box (WS_POPUP|WS_CAPTION|
   * WS_SYSMENU|DS_MODALFRAME) can be neither sized nor minimised nor maximised, as on Windows 98; an
   * overlapped window keeps all three. */
  CHECK(u32_style(u32_window(top)) == (DESK_V3_OVERLAPPED | DESK_V3_NOMINBOX | DESK_V3_NOMAXBOX));
  {
    HWND box98 = CreateWindowExA(WS_EX_DLGMODALFRAME, "R6 Window", "m", WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME,
                                 0, 0, 120, 80, 0, 0, FIXTURE, 0);
    HWND full = CreateWindowExA(0, "R6 Window", "o", WS_OVERLAPPEDWINDOW, 0, 0, 120, 80, 0, 0, FIXTURE, 0);
    CHECK(box98 && full);
    CHECK(u32_style(u32_window(box98)) == (DESK_V3_OVERLAPPED | DESK_V3_FIXED | DESK_V3_NOMINBOX | DESK_V3_NOMAXBOX));
    CHECK(u32_style(u32_window(full)) == DESK_V3_OVERLAPPED);
    DestroyWindow(box98);
    DestroyWindow(full);
  }
  CHECK(GetClientRect(thin, &box) && box.right == 48 && box.bottom == 28);
  CHECK(GetClientRect(dlg, &box) && box.right == 44 && box.bottom == 24);
  CHECK(GetClientRect(size, &box) && box.right == 44 && box.bottom == 24);
  DestroyWindow(thin);
  DestroyWindow(dlg);
  DestroyWindow(size);
  DestroyWindow(tip);
  /* 8. A group box repaints its frame and label only, never its interior
   * (Wine GB_Paint): what lies inside it (its contents, below it in the
   * z-order) survives its own repaint. */
  HWND gb = CreateWindowExA(0, "BUTTON", "Group", WS_CHILD | WS_VISIBLE | BS_GROUPBOX, 10, 60, 120, 80, top,
                            (HMENU)9, FIXTURE, 0);
  CHECK(gb);
  drain(0);
  HDC pdc = GetDC(top);
  HANDLE red = GDI(HANDLE(W32API *)(DWORD), CreateSolidBrush)(0x0000ff);
  RECT mark = {40, 100, 50, 110};
  CHECK(pdc && red && FillRect(pdc, &mark, red));
  ReleaseDC(top, pdc);
  InvalidateRect(gb, 0, 1);
  UpdateWindow(gb);
  pdc = GetDC(top);
  CHECK(pdc && GDI(DWORD(W32API *)(HDC, int, int), GetPixel)(pdc, 45, 105) == 0x0000ff);
  ReleaseDC(top, pdc);
  GDI(BOOL(W32API *)(HANDLE), DeleteObject)(red);
  (void)r6_skip_ncpaint;
  DestroyWindow(top);
  UnregisterClassA("R6 Window", FIXTURE);
}
