# fx-owned-dialogs-2: dialogs of dialogs, pop-up windows, Run > Browse

Directive: `docs/directives/fx-owned-dialogs-2.md`. Design: `docs/design/owned-windows.md`
(sections "Round 2"). Round 1: `docs/validation/fx-owned-dialogs.md`.
Host evidence only (no QEMU, no image); the lead runs the guest checks listed at the end.

## Sources (Microsoft documentation, checked 2026-11-10)

- Window Features, owned windows (above the owner, hidden and destroyed with it):
  https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features
- About Dialog Boxes (a dialog's owner; a dialog opened from a dialog procedure is owned by that
  dialog): https://learn.microsoft.com/en-us/windows/win32/dlgbox/about-dialog-boxes
- TrackPopupMenuEx: "The shortcut menu can appear anywhere on the screen"; the owner window
  receives the menu's messages; TPM_LEFTALIGN/TPM_RIGHTALIGN, TPM_TOPALIGN/TPM_BOTTOMALIGN and the
  excluded rectangle (TPMPARAMS) the menu is moved around when it cannot be shown at the point;
  the menu disappears when the user clicks outside it:
  https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-trackpopupmenuex
- WM_CANCELMODE: sent when the activation changes (a dialog or message box is displayed,
  EnableWindow); DefWindowProc "cancels internal menu processing, and releases the mouse capture":
  https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-cancelmode
- About Combo Boxes: the drop-down list is displayed when the icon is clicked and closes with
  CBN_CLOSEUP; Esc or selecting another control ends it (CBN_SELENDCANCEL); a single click picks an
  item and hides the list: https://learn.microsoft.com/en-us/windows/win32/controls/about-combo-boxes
- About Tooltip Controls: a tooltip is a WS_POPUP window (WS_EX_TOOLWINDOW, made topmost, shown
  with SWP_NOACTIVATE) that "appears near the pointer and disappears when the user clicks a mouse
  button, moves the pointer away from the tool, or simply waits"; the initial delay is the
  double-click time: https://learn.microsoft.com/en-us/windows/win32/controls/tooltip-controls
- OPENFILENAME: hwndOwner is the window that owns the dialog; OFN_OVERWRITEPROMPT "causes the Save
  As dialog box to generate a message box if the selected file already exists"; OFN_CREATEPROMPT
  and OFN_FILEMUSTEXIST/OFN_PATHMUSTEXIST warn "in a message box":
  https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea
- Round 1's sources (DialogBox, MessageBox, PropertySheet, Taskbar, WM_SETCURSOR) still apply.

## Decisions

1. **Dialog stack, current dialog in `u->dialog`.** The 300+ call sites keep reading and writing
   `u->dialog`; the dialogs below live in `u->dialog_stack` (4 deep). A dialog stacks when it is
   opened from the current dialog's own callbacks (Windows: called from its dialog procedure, so its
   owner is that dialog) or after `du_dialog_nest()`. Every other opening keeps the old replace
   semantics, so programs that close a dialog and open the next one, or show a result message after
   a progress dialog, behave as before. A dialog rebuilt with the same kind and id replaces itself
   and keeps its window (the Organize Favorites and File Types refresh pattern).
2. **Identity checks.** `finish()` and the dialog event loop compare the dialog's serial before and
   after application code: they never close or feed events to a parent that came back in place of
   the dialog whose callback closed or stacked on it. A callback that closed its own dialog still
   produces the `DU_EV_DIALOG` of a cleared dialog it produced before (WordPad's sheets rely on it).
3. **Pop-ups do not take the activation.** As Windows 98 (SWP_NOACTIVATE, the menu loop's capture),
   the owner keeps its active caption and the keyboard; the desktop routes a press on a pop-up to it
   and ends pop-ups on a press elsewhere (CLOSE_REQUEST), except a press on the owner's client area,
   which the program handles (it closes the menu and eats the press, as the menu loop does).
4. **Placement.** The toolkit asks for Windows' first place and its alternative (up/left of the point,
   above the title, left of the parent, above the combo box, above the pointer); the desktop, which
   alone knows the screen, picks one, clamps to the work area and reports the result in the pop-up's
   CONFIGURE; the toolkit's geometry (hit testing, cascades) follows it.
5. **Run > Browse** is a separate internal window owned by Run (GetOpenFileName with the Run dialog
   as hwndOwner); Run is not resized or retitled.
6. **Defect class: dialogs that set `dialog.box` in window coordinates** (round 1 laid out only
   dialogs placed by the toolkit): they now call the public `du_dialog_place()`; the box inside a
   window is identical to the old one.
7. **Kept:** round-1 behaviour and its tests; the in-window fallback (dialogs, parents and pop-ups
   drawn inside the window when the desktop refuses a window, and always without the glue); Setup's
   full-screen design.

## Audit of dialogs replaced in place

| Site | Before | Now |
| --- | --- | --- |
| Shell Run > Browse (`apps/desktop/run_ui.inc`) | Run window resized and retitled into Browse | Browse window owned by Run |
| libprint Print > Properties | private copy of Print, Properties drawn in its place | dialog stacked on Print |
| Files File Types > DDE | DDE replaced File Types, rebuilt after | stacked on File Types (callback), File Types rebuilt in place |
| Files Organize Favorites > Create Folder/Rename/Delete | the prompt replaced Organize | stacked on Organize (callback); Organize refreshed in place |
| File dialog prompts (overwrite, create, errors, new folder) | panels drawn over the dialog | message/input boxes owned by the file dialog (with the glue) |
| Files drive Properties > Check Now error | the error replaced the sheet | stacked on the sheet |
| CP Advanced Display Properties > Change adapter driver | sheet closed, Device Manager page | unchanged (limit: no driver wizard dialog) |
| Files drive Properties > Defragment Now / Disk Cleanup | sheet closed, tool dialog opened | unchanged (limit: Windows 98 starts the tool program) |
| Run command history list | grows the Run window | unchanged (limit) |
| Setup | full screen | unchanged (directive) |

## Host tests

See `build/codex/fx-owned-dialogs-2.md` for the commands and the numbers. New scenarios in
`tests/host/desktop/owned_dialogs_test.c` (production desktop, toolkit glue and Control Panel in one
process): three levels of dialogs, a context menu and its cascade outside the owner and at the screen
edge, a combo list outside its dialog and dropped up at the screen edge, tooltips and What's This?
text, the in-window stack. `tests/host/desktop/window_model_test.c` checks Browse owned by Run,
`tests/host/desktop/printers_test.c` Printer Properties stacked on Print.
Screens (review copies): `build/codex/fx-owned-dialogs-2/*.png`.
