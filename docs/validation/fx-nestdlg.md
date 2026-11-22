# fx-nestdlg: nested modal dialogs in libdeskui for every native program

Directive: `docs/directives/fx-nestdlg.md` (2026-11-22). Branch `wt/nestdlg`, base `08716d3a9`.
Design: `docs/design/owned-windows.md` (round 2 "dialogs of dialogs" and the fx-nestdlg section).
Host evidence only; no QEMU, no image (the lead runs them).

## Starting point

The directive describes one dialog per program (`u->dialog`). That was true before
fx-owned-dialogs-2 (`c386d3d41`), which is on this line: libdeskui already keeps a dialog stack
(`u->dialog_stack`, `DU_DIALOG_DEPTH` = 4 dialogs below the current one, so five levels in all),
stacks a dialog opened from the current dialog's callbacks or after `du_dialog_nest()`, gives every
level its own owned window owned by the level below (glue path), draws the parents inactive below
the current dialog without the glue, and restores the parent with its state. The desktop already
disables owners of a modal owned window, redirects activation to the last modal (taskbar, Alt+Tab,
clicks: `desk_focus` → `desk_modal_target`), beeps and flashes on a click on a disabled owner
(`desk_modal_alert`). fx-nestdlg therefore audits that model against Windows 98, closes the gaps
found, and converts the programs that still worked around a single dialog.

## Sources (checked 2026-11-22)

- DialogBoxParam: "displays the dialog box ..., disables the owner window, and starts its own message
  loop"; "When the dialog box procedure calls the EndDialog function, DialogBoxParam destroys the
  dialog box, ends the message loop, enables the owner window (if previously enabled), and returns the
  nResult parameter". https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dialogboxparama
- EndDialog: "does not destroy the dialog box immediately. Instead, it sets a flag and allows the
  dialog box procedure to return control to the system", which then "ends the message loop, destroys
  the dialog box, and uses the value in nResult as the return value from the function that created the
  dialog box" (so an inner modal loop returns to the outer one).
  https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enddialog
- Dialog Box Programming Considerations, default WM_ACTIVATE: "Restores the input focus to the control
  identified by the previously saved handle if the dialog box is activated. Otherwise, the procedure
  saves the handle to the control having the input focus." ENTER sends IDOK or the default push
  button's identifier, ESC sends IDCANCEL, WM_CLOSE posts IDCANCEL.
  https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgbox-programming-considerations
- GetLastActivePopup: "Determines which pop-up window owned by the specified window was most recently
  active." https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getlastactivepopup
- FlashWindow: "Flashes the specified window one time. It does not change the active state of the
  window"; repeated flashing uses a timer.
  https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-flashwindow
- WM_SETCURSOR (round 1 source): DefWindowProc beeps on a button press over HTERROR, the hit test of a
  window disabled by a modal dialog. https://learn.microsoft.com/en-us/windows/win32/menurc/wm-setcursor
- MessageBox: hWnd is "the owner window of the message box"; MB_APPLMODAL: "The user must respond to the
  message box before continuing work in the window identified by the hWnd parameter"; "If you create a
  message box while a dialog box is present, use a handle to the dialog box as the hWnd parameter."
  https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-messagebox
- PSN_KILLACTIVE: a page "handles this notification code to validate the information the user has
  entered"; "If the dialog box procedure sets DWL_MSGRESULT to TRUE, it should display a message box to
  explain the problem to the user." https://learn.microsoft.com/en-us/windows/win32/controls/psn-killactive
- Confirm Attribute Changes: Microsoft KB 326549 (Windows XP and Server 2003): "You have chosen to make
  the following attribute changes: ... Do you want to apply this change to this folder only, or do you
  want to apply it to all subfolders and files as well?", options "Apply changes to this folder only" /
  "Apply changes to this folder, subfolders, and files" (mirror of the KB text:
  https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/326/549.HTM). Its Windows 95/98/Me/
  2000 counterpart, KB 256614 ("Unable to remove Read-Only attribute from folder"), describes no such
  dialog (https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/256/614.HTM): the prompt is
  a Windows 2000/XP feature, as NTFS compression itself (fx-ntfswrite took XP as the reference).
- Windows 98 Resource Kit (`build/rskt`, searched for attribute and modal-dialog topics): no text on
  dialog modality or folder attribute prompts; the Win32 references above are the sources.

These are Win32 window-manager rules (identical for 16- and 32-bit dialogs in Windows 98 user32);
unrelated to DOS sessions.

## Windows 98 behaviour and where it is implemented

| Behaviour | Owned windows (glue) | Inside the window (no glue / refused window) | Test |
| --- | --- | --- | --- |
| A dialog of a dialog is owned by it, the owner keeps controls and state | existing (round 2) | existing | `five-levels` both paths |
| Owner disabled while its child runs | desktop modal rule (existing) | input outside the current dialog never reaches it (existing) | both |
| Press on a disabled owner beeps and flashes the modal | `desk_modal_alert` (existing) | **new**: `modal_alert()` beeps (MessageBeep(MB_OK), `SOUND_INFORMATION`) and flashes the caption 6 × 70 ms like `desk_modal_alert` | `flash-inverted`, `flash-done`, owned five levels |
| Focus returns to the control that had it | the parent's saved `focus` (existing) | same | focus on Next... (mouse/keyboard) and on a field after a program-opened child |
| Enter / Esc go to the innermost dialog | key routing to `u->dialog` (existing) | same | Enter on level 5, Esc unwinding 4 → 1 |
| Modal loops nest; the inner end returns to the outer | `finish()` + `du_dialog_close()` (existing) | same | events after each close |
| Taskbar / Alt+Tab show and activate the topmost modal | `desk_focus` → `desk_modal_target` (existing) | n/a (one window) | `desk_modal_target == level 5` for owner and every level |
| A child's result handled by its owner | **new**: `on_result` runs as the owner's callback (`FROM_DIALOG`), so what it opens stacks on the owner | same | `on_result runs for the owner` |
| A progress window raising an error keeps running below it | **new**: `du_progress` with the id of a progress window below the current dialog updates it in place (window repainted) | same (stack redrawn) | `progress-prompt` both paths, Files Retry/Replace |
| Validation errors in a message box owned by the dialog | **new**: `du_dialog_alert()` / `du_dialog_problem()` | same | Files, Control, WordPad, DUN Server tests |

Depth: five levels (the current dialog and four owners). The chains named by the directive need two or
three (a Properties sheet > Confirm Attribute Changes; Save As > overwrite prompt; a progress window >
error box; Display Properties > Advanced > Color); the deepest chain in the native programs found by
the audit is Files Properties > Change Icon > its error box (three). Opening one more from a full stack replaces the current dialog as before;
`du_dialog_alert` refuses instead (beep, -1) so an error never destroys the dialog it explains.

Memory (host x86-64 measurement, `nested_dialogs_test`, malloc wrapped): one heap level per owner,
`sizeof(struct du_dialog_level)` = 102 624 bytes, four levels = 410 496 bytes, all freed when the stack
unwinds (counted to zero). The current dialog stays inside `du_ui` (285 536 bytes, unchanged layout
except two fields appended at the end). Nothing is copied on the stack (4 KiB i686 frames).

## Decisions

1. **Keep the existing stack; fill the gaps.** The model already matches DialogBox/EndDialog; this round
   adds the in-window beep/flash, `on_result` in the owner's context, progress updates below a prompt,
   and the owned error box API.
2. **Errors of a dialog are message boxes owned by it** (`du_dialog_alert(u, icon, title, text)`,
   `du_dialog_problem(u, icon, format, ...)`, title NULL = the dialog's title, no `DU_EV_DIALOG`
   reported, -1 when the stack is full). The dialog keeps its text; callers set the focus on the bad
   field before returning, as `SetFocus` before `MessageBox` in a PSN_KILLACTIVE handler.
3. **Confirm Attribute Changes only for Compress.** Windows 98 has no such prompt (KB 256614); Windows
   XP asks it for every attribute (KB 326549). Files' Read-only/Hidden/Archive/System keep the Windows
   98 behaviour (the folder itself, no prompt); the XP-only Compress attribute (fx-ntfswrite) asks it,
   as a modal form owned by the sheet with the two XP radio buttons ("this folder, subfolders and
   files" preselected, as fx-ntfswrite's default). Cancel returns to the sheet with nothing applied;
   OK applies the whole sheet with the choice; Apply keeps the sheet. Extending the prompt to the
   Windows 98 attributes is a lead/owner decision (report).
4. **Progress windows own their prompts in Files.** Retry/Cancel errors and Confirm File/Folder Replace
   stack on Files' progress window (`du_dialog_nest` when it is current), which stays below, disabled,
   and is the same window again after the answer.
5. **Kept as panels:** the file dialog's own prompts without the glue stay panels over the dialog (the
   pinned common-dialog frames of ten suites); with the glue they are owned windows since round 2.

## Audit: workarounds of the single-dialog limit

| Site | Before | Now |
| --- | --- | --- |
| Files Properties, folder Compress (fx-ntfswrite) | second check box "Apply the change to subfolders and files too" | Confirm Attribute Changes dialog owned by the sheet |
| Files copy/move/delete progress: Retry/Cancel error, Confirm File/Folder Replace | replaced the progress window, rebuilt after the answer | owned by the progress window, which stays below (`du_progress` updates it) |
| Files Properties apply error ("Cannot apply changes") | appended to the sheet's page text | owned error box |
| Files Properties > Sharing launch error | replaced the sheet's text | owned error box |
| Files Folder Options save error | replaced the sheet's text | owned error box |
| Files Script page seconds, shortcut Change Icon index | replaced the dialog text | owned warning box |
| Files Create Shortcut wizard, My Documents Properties | error in the instruction label | owned box, instruction kept |
| Files Open With, File Types (remove/read/save), Edit Action (5 checks) | replaced the dialog text | owned boxes |
| Files Backup (3), Disk Cleanup, Format (3) validation | replaced the dialog text | owned warning boxes |
| Files Map Network Drive (2), Briefcase folder | replaced the dialog text | owned boxes |
| WordPad Paragraph, Tabs (3), Page Setup (2), Insert Object (2), Object Properties scale | replaced the dialog text | owned boxes (focus on the bad field) |
| Files Customize this Folder (4), File Types > New/Edit Action extension check | replaced the dialog text | owned boxes |
| Control Panel Virtual Memory (5), Hardware Profiles (2) | replaced the dialog text | owned boxes |
| Control Panel Internet Options: Colors, Languages (2), Accessibility (2), Content Advisor, Secure proxy | error in a reserved status label | owned warning boxes |
| Control Panel Network: WINS, Client for Microsoft Networks | error in a reserved status label | owned warning boxes |
| Control Panel Advanced Display: refresh rate gone, acceleration save, font save | status line of the dialog | owned boxes |
| Dial-Up Server: password mismatch (2), RAS type | error label in the dialog | owned warning boxes |
| `du_find_status` (Find "Cannot find" line) | documented as the workaround | no caller left (CiukNote, WordPad already stack a message box on Find); comment updated |
| Kept: Control Advanced Display "Waiting for settings to finish saving..." and the acceleration retry result | transient status of the dialog, not an error of the input | unchanged |
| Kept: Print dialog status, Find status line, the Display countdown, network password prompt text | Windows 98 shows these inside the dialog too | unchanged |
| Kept: Control Panel main-window status lines (`text(a, C_STATUS, ...)`, Display labels) | main window, not a dialog | unchanged |
| Gap: desktop folder windows' copy progress (`apps/desktop/folder.c`) | Retry/Replace replace the progress in the desktop's internal transfer window, which is sized to the current dialog | unchanged (needs that window to show a stack; report) |
| Gap: file dialog prompts without the glue | panels | unchanged (decision 5) |
| Limits recorded by round 2 (Change adapter driver, Defragment Now / Disk Cleanup from drive Properties, Run history) | unchanged | unchanged |

## Host tests

Commands and exit codes are in the implementer report (`build/codex/nestdlg-report.md`). New:
`tests/host/desktop/nested_dialogs_test.c` (`test_deskui.DeskuiTests.test_nested_dialogs`, frames pinned
in `NESTDLG_FRAMES` after review as PNG: five levels, caption flash inverted and done, progress window
below its error box) and `test_five_levels` in `owned_dialogs_test.c` (captures `five-levels`,
`progress-prompt`, reviewed). Updated: Files Properties (Confirm Attribute Changes, owned error
boxes), Files Explorer second pass and transfer worker (Retry/Replace owned by the progress window),
Files parity, UI frames (`files-replace-prompt` re-pinned after review), disk tools, My Documents,
file operations, Control system tools and extensions (`cp-network-client` re-pinned after review),
WordPad, Dial-Up Server.

## Guest checks for the lead

On the canonical image: Files > folder on an NTFS volume > Properties > Compress > OK shows Confirm
Attribute Changes over the sheet; a copy onto a full disk shows the error over the still visible
"Copying..." window; a click on the Control Panel window behind Virtual Memory's error beeps and
flashes the error box.
