# dlgkeys: dialog keys with a read-only multiline Edit or Rich Edit in focus

Defect (QEMU, integration image fef740258, Half-Life Italian installer,
InstallShield 5): on the licence page (`#32770`, a scrolling read-only Edit
first in tab order, buttons "< Indietro", "Si" default, "No") Enter and Alt+S
did nothing. The previous page, whose focus is a push button, accepted Enter.

## Sources

- Wine 10.0 `dlls/user32/edit.c`: `EDIT_WM_KeyDown` VK_RETURN (forward to the
  `DM_GETDEFID` button unless ES_MULTILINE+ES_WANTRETURN, not with Ctrl),
  VK_ESCAPE (multiline: `WM_CLOSE` to the dialog), VK_TAB (multiline:
  `WM_NEXTDLGCTL`); `WM_GETDLGCODE` (multiline returns `DLGC_WANTALLKEYS`).
- Wine 10.0 `dlls/riched20/txthost.c`: `handle_dialog_enter`, dialog-mode
  VK_ESCAPE and VK_TAB in `TxWindowProc`.
- Wine 10.0 `dlls/user32/dialog.c` `IsDialogMessageW`: Enter, Escape and
  `WM_SYSCHAR` mnemonics handled by the dialog manager.
- Microsoft Learn, "Edit Control Styles", ES_WANTRETURN: without it Enter in a
  multiline edit in a dialog acts as the default push button.

## Root cause

`IsDialogMessageA` already did the right thing, but only for loops that call
it. The licence page's loop delivered the keys straight to the focused
control (plain GetMessage/DispatchMessage, or a dialog test that does not match
the page's loop). Our Edit and Rich Edit ignored VK_RETURN and VK_ESCAPE in
that case (read-only: the WM_CHAR beeps), and `DefWindowProc` WM_SYSCHAR only
fed the menu bar, so Alt+mnemonic reached nobody. A push button focus works
because the default button clicks itself on the key.

## Decision

- `dialog.c u32_dialog_control_key`: Enter presses `DM_GETDEFID` (IDOK when
  none) exactly as `IsDialogMessageA`; Escape posts `WM_CLOSE` (DefDlgProc turns
  it into IDCANCEL). Ctrl+Enter and ES_WANTRETURN keep the key for the control.
- `controls.c` Edit and `richedit.c` Rich Edit WM_KEYDOWN call it when the
  control is in a dialog; Rich Edit Tab also moves to the next tab stop.
- `classic.c` WM_SYSCHAR: inside a dialog without a menu bar the dialog
  manager's mnemonic search runs before the menu (`u32_dialog_sysmnemonic`).
  Real Windows needs IsDialogMessage for this; the fallback only acts when a
  mnemonic matches and is hardening for installer engines with their own loop.
- IsDialogMessage loops are unchanged and consume the key first, so there is
  no double press.

## Tests

`tests/host/win32/dialogs/dlgkeys.inc` (mode `dlgkeys`): read-only multiline
Edit and Rich Edit with focus, default button, Enter, Alt+S, Alt+N, Escape,
Tab and the raw scan-code path, each with an IsDialogMessage loop and a plain
loop; ES_WANTRETURN keeps Enter. Fails on the old code at the plain-loop Enter
(Edit and Rich Edit) and Alt+S.
