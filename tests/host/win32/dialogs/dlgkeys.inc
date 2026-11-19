/* dlgkeys: Enter, Escape and Alt+mnemonic on a dialog whose focus is a
 * read-only multiline Edit or Rich Edit (an InstallShield licence page).
 * Wine 10.0 dlls/user32/edit.c EDIT_WM_KeyDown (VK_RETURN, VK_ESCAPE,
 * VK_TAB) and dlls/riched20/txthost.c handle_dialog_enter forward the keys
 * to the dialog when the program's loop does not call IsDialogMessage;
 * dlls/user32/dialog.c IsDialogMessageW does the same for loops that do.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/richedit.h>
static UINT dk_cmds[32], dk_count;
static intptr_t W32API dk_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  (void)h; (void)lp;
  if (m == WM_COMMAND && (wp >> 16) == BN_CLICKED && dk_count < 32)
    dk_cmds[dk_count++] = (UINT)(wp & 0xffff);
  return 0;
}
static UINT dk_last(void) { return dk_count ? dk_cmds[dk_count - 1] : 0; }
static HWND dk_dialog(BOOL rich, HWND *edit) {
#pragma pack(push, 2)
  static const struct { DWORD style, ex; uint16_t cdit; int16_t x, y, cx, cy; uint16_t menu, cls, title; } tpl =
      {WS_POPUP | WS_CAPTION | WS_VISIBLE, 0, 0, 0, 0, 260, 140, 0, 0, 0};
#pragma pack(pop)
  HWND dlg = CreateDialogIndirectParamA(FIXTURE, (const DLGTEMPLATE *)&tpl, 0, dk_proc, 0);
  CHECK(dlg);
  *edit = rich
      ? CreateWindowExA(WS_EX_CLIENTEDGE, "RichEdit20A", "Licence text",
                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                        8, 8, 240, 70, dlg, (HANDLE)(uintptr_t)200, FIXTURE, 0)
      : CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "Licence text",
                        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY,
                        8, 8, 240, 70, dlg, (HANDLE)(uintptr_t)200, FIXTURE, 0);
  CHECK(*edit);
  CHECK(CreateWindowExA(0, "BUTTON", "< &Indietro", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                        8, 90, 70, 22, dlg, (HANDLE)(uintptr_t)IDRETRY, FIXTURE, 0));
  CHECK(CreateWindowExA(0, "BUTTON", "&Si", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                        100, 90, 70, 22, dlg, (HANDLE)(uintptr_t)IDYES, FIXTURE, 0));
  CHECK(CreateWindowExA(0, "BUTTON", "&No", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                        180, 90, 60, 22, dlg, (HANDLE)(uintptr_t)IDNO, FIXTURE, 0));
  SendMessageA(dlg, DM_SETDEFID, IDYES, 0);
  SetFocus(*edit);
  CHECK(GetFocus() == *edit);
  drain(0);
  return dlg;
}
static void test_dlgkeys_one(BOOL rich, BOOL dialog_loop) {
  HWND edit, dlg = dk_dialog(rich, &edit);
  HWND loop = dialog_loop ? dlg : 0;
  /* Enter presses the default button, not the focused control. */
  dk_count = 0;
  key(VK_RETURN);
  drain(loop);
  CHECK(dk_count == 1 && dk_last() == IDYES);
  SetFocus(edit);
  /* Alt+S is the mnemonic of "Si". */
  dk_count = 0;
  syschr('s');
  drain(loop);
  CHECK(dk_count == 1 && dk_last() == IDYES);
  SetFocus(edit);
  dk_count = 0;
  syschr('n');
  drain(loop);
  CHECK(dk_count == 1 && dk_last() == IDNO);
  SetFocus(edit);
  /* Escape cancels. */
  dk_count = 0;
  key(VK_ESCAPE);
  drain(loop);
  CHECK(dk_count == 1 && dk_last() == IDCANCEL);
  /* Tab leaves the multiline control for the next tab stop. */
  SetFocus(edit);
  key(VK_TAB);
  drain(loop);
  CHECK(GetFocus() != edit);
  /* The raw desktop path: scan code 0x1c is Enter. */
  SetFocus(edit);
  dk_count = 0;
  raw_key(dlg, 0x1c, 1);
  raw_key(dlg, 0x1c, 0);
  drain(loop);
  CHECK(dk_count == 1 && dk_last() == IDYES);
  /* A focused push button keeps its own Enter: it is the default there. */
  DestroyWindow(dlg);
}
static void test_dlgkeys(void) {
  CHECK(CiukiRichEditRegister());
  for (UINT rich = 0; rich < 2; rich++)
    for (UINT loop = 0; loop < 2; loop++)
      test_dlgkeys_one(rich, loop);
  /* ES_WANTRETURN keeps Enter for the control. */
  HWND dlg, edit;
  dlg = dk_dialog(0, &edit);
  SetWindowLongA(edit, GWL_STYLE, GetWindowLongA(edit, GWL_STYLE) | ES_WANTRETURN);
  dk_count = 0;
  key(VK_RETURN);
  drain(dlg);
  CHECK(dk_count == 0);
  drain(0);
  CHECK(dk_count == 0);
  DestroyWindow(dlg);
}
