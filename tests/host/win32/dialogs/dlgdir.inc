/* fx-dlgdir: authored Win32 directory picker over production USER and GDI.
 * Application policy owns breadcrumbs, readable labels and path-edit sync;
 * USER owns raw DDL strings, notifications, keyboard behavior and clipping.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "dlgdir-icons.h"
BOOL DlgDirSelectExW(HWND, WCHAR *, int, int);
BOOL DlgDirSelectComboBoxExW(HWND, WCHAR *, int, int);
enum { DD_PATH = 810, DD_FOLDERS, DD_DRIVES };
static HICON dd_folder, dd_disk, dd_cd;
static UINT dd_draws, dd_measures, dd_empty, dd_disabled;
static BOOL dd_check_clip;

static void dd_refresh(HWND dlg) {
  HWND list = GetDlgItem(dlg, DD_FOLDERS);
  char pattern[260] = "*.*", subs[64][260];
  CHECK(DlgDirListA(dlg, pattern, DD_FOLDERS, 0, 0x8010));
  int count = (int)SendMessageA(list, LB_GETCOUNT, 0, 0);
  CHECK(count <= 64);
  for (int i = 0; i < count; i++) SendMessageA(list, LB_GETTEXT, i, (LPARAM)subs[i]);
  SendMessageA(list, LB_RESETCONTENT, 0, 0);
  char path[260]; snprintf(path, sizeof(path), "%s", host_cwd);
  char root[4] = {path[0], ':', '\\', 0};
  SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)root);
  SendMessageA(list, LB_SETITEMDATA, 0, 0x10000);
  UINT level = 0;
  for (char *p = path + 3; *p;) {
    char *end = strchr(p, '\\');
    if (end) *end = 0;
    int at = (int)SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)p);
    SendMessageA(list, LB_SETITEMDATA, at, 0x10000 | ++level);
    if (!end) break;
    p = end + 1;
  }
  SendMessageA(list, LB_SETCURSEL, level, 0);
  for (int i = 0; i < count; i++) {
    int at = (int)SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)subs[i]);
    SendMessageA(list, LB_SETITEMDATA, at, level + 1);
  }
  char drive[6] = {'[', '-', (char)(host_cwd[0] + 'a' - 'A'), '-', ']', 0};
  SendDlgItemMessageA(dlg, DD_DRIVES, CB_SELECTSTRING, -1, (LPARAM)drive);
}
static void dd_navigate(HWND dlg, const char *path) {
  CHECK(fake_set_dir(path));
  dd_refresh(dlg);
  SetDlgItemTextA(dlg, DD_PATH, host_cwd);
}
static LRESULT W32API dd_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_MEASUREITEM) {
    MEASUREITEMSTRUCT *d = (void *)lp;
    CHECK(d->CtlType == 2 || d->CtlType == 3);
    d->itemHeight = 18;
    dd_measures++;
    return 1;
  }
  if (m == WM_DRAWITEM) {
    DRAWITEMSTRUCT *d = (void *)lp;
    const struct u32_graphics *g = u32_graphics();
    dd_draws++;
    CHECK(d->CtlID == (UINT)wp);
    RECT clip;
    CHECK(g->clip_box(U32_PTR(d->hDC), &clip));
    CHECK(clip.left >= d->rcItem.left && clip.top >= d->rcItem.top &&
          clip.right <= d->rcItem.right && clip.bottom <= d->rcItem.bottom);
    if (d->itemID == (UINT)-1) { dd_empty++; return 1; }
    if (d->itemState & 4) dd_disabled++;
    if (dd_check_clip) {
      RECT huge = {-500, -500, 1500, 1500};
      FillRect(d->hDC, &huge, GetSysColorBrush(COLOR_HIGHLIGHT));
      /* A callback can alter its DC state; USER restores it for the next item. */
      g->text_color(U32_PTR(d->hDC), 0xff00ff);
      return 1;
    }
    char raw[260], text[300];
    SendMessageA(d->hwndItem, d->CtlType == 3 ? CB_GETLBTEXT : LB_GETTEXT,
                 d->itemID, (LPARAM)raw);
    HICON icon = dd_folder;
    UINT level = d->CtlType == 2 ? d->itemData & 0xffff : 0;
    if (d->CtlType == 3) {
      char root[4] = {raw[2], ':', '\\', 0}, label[260];
      CHECK(raw[0] == '[' && raw[1] == '-');
      CHECK(fake_volume(root, label, sizeof(label), 0, 0, 0, 0, 0));
      snprintf(text, sizeof(text), "%c: [%s]", raw[2], label);
      icon = fake_drive_type(root) == 5 ? dd_cd : dd_disk;
      CHECK(d->hwndItem == GetDlgItem(h, DD_DRIVES));
    } else if (raw[0] == '[') {
      raw[strlen(raw) - 1] = 0;
      snprintf(text, sizeof(text), "%s", raw + 1);
    } else snprintf(text, sizeof(text), "%s", raw);
    FillRect(d->hDC, &d->rcItem, GetSysColorBrush(COLOR_WINDOW));
    RECT label = d->rcItem;
    label.left += (int)level * 8 + 18;
    if (d->itemState & 1) FillRect(d->hDC, &label, GetSysColorBrush(COLOR_HIGHLIGHT));
    g->bk_mode(U32_PTR(d->hDC), 1);
    g->text_color(U32_PTR(d->hDC), GetSysColor(d->itemState & 1 ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    g->draw_text(U32_PTR(d->hDC), text, -1, &label, 0x824, 0, 0);
    CHECK(DrawIconEx(d->hDC, d->rcItem.left + (int)level * 8, d->rcItem.top,
                     icon, 16, 16, 0, 0, 3));
    if (d->itemState & 16) DrawFocusRect(d->hDC, &label);
    return 1;
  }
  if (m == WM_COMMAND && (UINT)(wp & 65535) == DD_DRIVES && (UINT)(wp >> 16) == CBN_SELCHANGE) {
    char drive[260];
    CHECK(DlgDirSelectComboBoxExA(h, drive, sizeof(drive), DD_DRIVES));
    dd_navigate(h, drive);
    return 1;
  }
  if (m == WM_COMMAND && (UINT)(wp & 65535) == DD_FOLDERS && (UINT)(wp >> 16) == LBN_DBLCLK) {
    HWND list = GetDlgItem(h, DD_FOLDERS);
    int at = (int)SendMessageA(list, LB_GETCURSEL, 0, 0);
    char path[260] = "", name[260];
    if (SendMessageA(list, LB_GETITEMDATA, at, 0) & 0x10000) {
      for (int i = 0; i <= at; i++) {
        SendMessageA(list, LB_GETTEXT, i, (LPARAM)name);
        if (i > 1) strcat(path, "\\");
        strcat(path, name);
      }
    } else CHECK(DlgDirSelectExA(h, path, sizeof(path), DD_FOLDERS));
    dd_navigate(h, path);
    return 1;
  }
  return DefWindowProcA(h, m, wp, lp);
}
static void dd_mkdir(const char *relative) {
  char path[800]; snprintf(path, sizeof(path), "%s/%s", drive_dir, relative);
  CHECK(!mkdir(path, 0755));
}
static void test_dlgdir(void) {
  dd_folder = CreateIconFromResourceEx(dlgdir_folder_bits, sizeof(dlgdir_folder_bits), 1, 0x30000, 16, 16, 0);
  dd_disk = CreateIconFromResourceEx(dlgdir_disk_bits, sizeof(dlgdir_disk_bits), 1, 0x30000, 16, 16, 0);
  dd_cd = CreateIconFromResourceEx(dlgdir_cd_bits, sizeof(dlgdir_cd_bits), 1, 0x30000, 16, 16, 0);
  CHECK(dd_folder && dd_disk && dd_cd);
  is5_drives = dlgdir_drives = 1;
  dd_mkdir("SIERRA"); dd_mkdir("SIERRA/Half-Life"); dd_mkdir("SIERRA/HIDDEN");
  dd_mkdir("SIERRA/SYSTEM"); dd_mkdir("SIERRA/HIDDEN_SYSTEM");
  dd_mkdir("D"); dd_mkdir("D/Games"); dd_mkdir("E");
  WNDCLASSA cls = {.lpfnWndProc = dd_proc, .hbrBackground = (HBRUSH)(uintptr_t)(COLOR_BTNFACE + 1),
                   .lpszClassName = "Directory picker fixture"};
  CHECK(RegisterClassA(&cls));
  for (UINT italian = 0; italian < 2; italian++) {
    HWND dlg = CreateWindowExA(0, cls.lpszClassName, italian ? "Scelta cartella" : "Choose Folder",
        WS_VISIBLE | WS_CAPTION | WS_SYSMENU, 150, 80, 295, 300, 0, 0, FIXTURE, 0);
    CHECK(dlg);
    CreateWindowExA(0, "STATIC", italian ? "Selezionare la cartella per l'installazione." :
        "Select the folder for installation.", WS_VISIBLE | WS_CHILD, 12, 10, 265, 18, dlg, 0, FIXTURE, 0);
    CreateWindowExA(0, "STATIC", italian ? "Percorso:" : "Path:", WS_VISIBLE | WS_CHILD, 12, 34, 220, 18, dlg, 0, FIXTURE, 0);
    HWND edit = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "C:\\SIERRA\\Half-Life", WS_VISIBLE | WS_CHILD | ES_AUTOHSCROLL | WS_TABSTOP,
        12, 52, 265, 22, dlg, (HANDLE)DD_PATH, FIXTURE, 0);
    CreateWindowExA(0, "STATIC", italian ? "Cartella:" : "Folders:", WS_VISIBLE | WS_CHILD, 12, 82, 180, 18, dlg, 0, FIXTURE, 0);
    HWND list = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "", WS_VISIBLE | WS_CHILD | WS_TABSTOP | WS_VSCROLL |
        LBS_NOTIFY | LBS_HASSTRINGS | LBS_OWNERDRAWFIXED | LBS_DISABLENOSCROLL,
        12, 101, 175, 114, dlg, (HANDLE)DD_FOLDERS, FIXTURE, 0);
    CreateWindowExA(0, "BUTTON", "OK", WS_VISIBLE | WS_CHILD | WS_TABSTOP, 200, 101, 77, 24, dlg, (HANDLE)1, FIXTURE, 0);
    CreateWindowExA(0, "BUTTON", italian ? "Annulla" : "Cancel", WS_VISIBLE | WS_CHILD | WS_TABSTOP,
        200, 132, 77, 24, dlg, (HANDLE)2, FIXTURE, 0);
    CreateWindowExA(0, "STATIC", italian ? "Unit\xe0:" : "Drives:", WS_VISIBLE | WS_CHILD, 12, 222, 175, 18, dlg, 0, FIXTURE, 0);
    HWND combo = CreateWindowExA(0, "COMBOBOX", "", WS_VISIBLE | WS_CHILD | WS_TABSTOP |
        CBS_DROPDOWNLIST | CBS_HASSTRINGS | CBS_OWNERDRAWFIXED, 12, 240, 175, 100, dlg, (HANDLE)DD_DRIVES, FIXTURE, 0);
    CHECK(edit && list && combo);
    struct u32_logfont lf = {.height = -11, .weight = 400};
    strcpy(lf.face, "MS Sans Serif");
    const struct u32_graphics *graphics = u32_graphics();
    HFONT font = (HFONT)(uintptr_t)graphics->font_indirect(&lf);
    CHECK(font);
    for (HWND child = GetWindow(dlg, 5 /* GW_CHILD */); child; child = GetWindow(child, 2 /* GW_HWNDNEXT */))
      SendMessageA(child, WM_SETFONT, (WPARAM)font, 1);
    char mask[260] = "*.*";
    CHECK(DlgDirListComboBoxA(dlg, mask, DD_DRIVES, 0, 0xc000));
    CHECK(SendMessageA(combo, CB_GETCOUNT, 0, 0) == 3);
    /* Independent A/W selection behavior, including no-selection preservation. */
    WCHAR wide[260] = {'k', 'e', 'e', 'p', 0};
    CHECK(!DlgDirSelectExW(dlg, wide, 260, DD_FOLDERS) && wide_is(wide, "keep"));
    SendMessageA(combo, CB_SETCURSEL, -1, 0);
    CHECK(!DlgDirSelectComboBoxExW(dlg, wide, 260, DD_DRIVES) && wide_is(wide, "keep"));
    drain(0); CHECK(dd_empty);
    CHECK(fake_set_dir("C:\\SIERRA"));
    /* Hidden/system bits survive DlgDirList's directory pass for both A/W. */
    const UINT attrs[] = {0x8010, 0x8012, 0x8014, 0x8016};
    const int expected[] = {1, 2, 2, 4};
    for (UINT i = 0; i < 4; i++) {
      WCHAR spec[] = {'*', '.', '*', 0};
      CHECK(DlgDirListW(dlg, spec, DD_FOLDERS, 0, attrs[i]));
      CHECK(SendMessageA(list, LB_GETCOUNT, 0, 0) == expected[i]);
    }
    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)"[Half-Life]");
    SendMessageA(list, LB_SETCURSEL, 0, 0);
    struct { WCHAR text[3]; WCHAR guard; } bounded = {{0}, 0x1234};
    CHECK(DlgDirSelectExW(dlg, bounded.text, 3, DD_FOLDERS) &&
          wide_is(bounded.text, "Ha") && bounded.guard == 0x1234);
    struct { char text[3]; char guard; } ansi = {{0}, 'k'};
    CHECK(DlgDirSelectExA(dlg, ansi.text, 3, DD_FOLDERS) &&
          !strcmp(ansi.text, "Ha") && ansi.guard == 'k');
    bounded.text[0] = 'k';
    CHECK(DlgDirSelectExW(dlg, bounded.text, 0, DD_FOLDERS) && bounded.text[0] == 'k');
    CHECK(DlgDirSelectExW(dlg, bounded.text, 1, DD_FOLDERS) && !bounded.text[0]);
    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)"README");
    SendMessageA(list, LB_SETCURSEL, 0, 0);
    CHECK(!DlgDirSelectExW(dlg, wide, 260, DD_FOLDERS) && wide_is(wide, "README."));
    char long_item[302]; long_item[0] = '[';
    memset(long_item + 1, 'x', 299); long_item[300] = ']'; long_item[301] = 0;
    SendMessageA(list, LB_RESETCONTENT, 0, 0);
    SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)long_item);
    SendMessageA(list, LB_SETCURSEL, 0, 0);
    WCHAR long_out[320];
    CHECK(DlgDirSelectExW(dlg, long_out, 320, DD_FOLDERS) &&
          long_out[298] == 'x' && long_out[299] == '\\' && !long_out[300]);
    CHECK(fake_set_dir("D:\\Games"));
    dd_navigate(dlg, "C:\\SIERRA\\Half-Life");
    SetFocus(list);
    char shot[40]; snprintf(shot, sizeof(shot), "dlgdir-%s", italian ? "it" : "en"); frame(shot);
    /* Keyboard up + double-click opens the path ancestor. */
    SendMessageA(list, WM_KEYDOWN, VK_UP, 1);
    SendMessageA(list, WM_LBUTTONDBLCLK, 0, (LPARAM)(4 | (20 << 16)));
    CHECK(!strcmp(host_cwd, "C:\\SIERRA"));
    char value[260]; GetWindowTextA(edit, value, sizeof(value)); CHECK(!strcmp(value, host_cwd));
    SendMessageA(combo, CB_SETCURSEL, 0, 0);
    SendMessageA(combo, WM_KEYDOWN, VK_DOWN, 1);
    CHECK(!strcmp(host_cwd, "D:\\Games"));
    SendMessageA(combo, WM_KEYDOWN, VK_DOWN, 1);
    CHECK(!strcmp(host_cwd, "E:\\"));
    SendMessageA(combo, WM_KEYDOWN, VK_HOME, 1);
    CHECK(!strcmp(host_cwd, "C:\\SIERRA"));
    SetFocus(combo); SendMessageA(combo, CB_SHOWDROPDOWN, 1, 0);
    snprintf(shot, sizeof(shot), "dlgdir-drives-%s", italian ? "it" : "en"); frame(shot);
    SendMessageA(combo, WM_KEYDOWN, VK_ESCAPE, 1);
    /* A non-existent destination belongs to the installer, not DlgDirList. */
    SetWindowTextA(edit, "C:\\New parent\\Half-Life");
    GetWindowTextA(edit, value, sizeof(value)); CHECK(!strcmp(value, "C:\\New parent\\Half-Life"));
    CHECK(!fake_set_dir(value) && !strcmp(host_cwd, "C:\\SIERRA"));
    /* Oversized callback fill must remain within the item; check the unused
     * list area and combo arrow pixels, and disabled-state delivery. */
    dd_check_clip = 1;
    EnableWindow(combo, 0);
    InvalidateRect(dlg, 0, 1); RedrawWindow(dlg, 0, 0, 0x185);
    drain(0);
    CHECK(dd_disabled);
    HDC dc = GetDC(list); RECT client; GetClientRect(list, &client);
    CHECK(GDI(DWORD(W32API *)(HDC,int,int), GetPixel)(dc, client.right - 2, client.bottom - 2) != GetSysColor(COLOR_HIGHLIGHT));
    ReleaseDC(list, dc);
    dc = GetWindowDC(list); RECT full; GetWindowRect(list, &full);
    CHECK(GDI(DWORD(W32API *)(HDC,int,int), GetPixel)(dc, full.right - full.left - 6, 45) != GetSysColor(COLOR_HIGHLIGHT));
    ReleaseDC(list, dc);
    dc = GetDC(combo); GetClientRect(combo, &client);
    CHECK(GDI(DWORD(W32API *)(HDC,int,int), GetPixel)(dc, client.right - 5, client.bottom / 2) != GetSysColor(COLOR_HIGHLIGHT));
    ReleaseDC(combo, dc);
    dd_check_clip = 0;
    DestroyWindow(dlg);
    graphics->delete_object(U32_PTR(font));
  }
  CHECK(dd_draws > 12 && dd_measures >= 6);
  DestroyIcon(dd_folder); DestroyIcon(dd_disk); DestroyIcon(dd_cd);
  is5_drives = dlgdir_drives = 0; strcpy(host_cwd, "C:\\");
  puts("PASS dlgdir navigation filtering selection clipping A/W");
}
