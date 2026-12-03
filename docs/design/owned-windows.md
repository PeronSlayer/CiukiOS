# Owned windows: native dialogs as separate top-level windows (fx-owned-dialogs)

Status: implemented on `wt/fx-owned-dialogs` (directive `docs/directives/fx-owned-dialogs.md`);
round 2 (dialog stack, pop-up windows, Run > Browse) on `wt/fx-owned-dialogs-2`
(directive `docs/directives/fx-owned-dialogs-2.md`).
Validation records: `docs/validation/fx-owned-dialogs.md`, `docs/validation/fx-owned-dialogs-2.md`.

## Problem

`apps/libdeskui/dialog.c` drew every dialog of a native program (message box, input box, file
Open/Save As, progress, property sheet, form, Font, Color, Browse for Folder, Find/Replace,
Help pop-ups) inside the opener's client surface. A dialog was clipped by its owner, could not
leave it, and an owner smaller than the dialog cut it. Windows 98 makes each of them a separate
top-level window owned by the opener.

## Windows 98 / Win32 model (sources in the validation record)

1. A dialog, message box, property sheet or common dialog is a pop-up window owned by the window
   that opened it (`CreateWindowEx` with an owner; dialog boxes and message boxes are owned windows
   by default). It has its own frame and caption: Close, and "?" with `DS_CONTEXTHELP`; a modal
   frame has no minimise or maximise button and no caption icon.
2. An owned window is always above its owner in the z-order, is hidden when its owner is minimised
   and shown again when it is restored, and is destroyed with it. The shell gives a taskbar button
   only to unowned windows.
3. A modal dialog disables its owner: neither the user nor the program can activate the owner while
   it is open; a click on the disabled owner beeps (`WM_SETCURSOR` with `HTERROR`) and the dialog is
   activated (its caption flashes). Activating the task (Alt+Tab, the taskbar button) brings the
   dialog forward. A modeless dialog (Find, Replace) leaves the owner usable and stays above it.
4. Ownership chains: a dialog opened from a dialog is owned by that dialog.
5. Keyboard: Tab/Shift+Tab, Enter is the default button, Esc and the window's Close are `IDCANCEL`,
   Alt+mnemonics.
6. Placement: dialog template coordinates are relative to the owner's client area; `DS_CENTER`
   centres in the work area. CiukiOS centres native dialogs on the owner and keeps them in the work
   area (the directive's rule, which is also what `DS_CENTER` guarantees for a large owner).

## Protocol: owned windows of a native (v2) client

Native programs speak the v2 protocol, one connection per program with one main window. Win32
programs (v3) already create owned windows with an owner on `CREATE` (`DESK_V3_MODAL`,
`DESK_V3_ORDER_OWNER`). fx-owned-dialogs gives v2 the same capability on the existing channel
(`apps/desktop/protocol.h`, `DESK_OWNED_WINDOW = 108`):

- Header byte 3 of every v2 message names the window it concerns: 0 the main window,
  1..`DESK_OWNED_MAX` (8) an owned window. `desk_parse` accepts byte 3 only on that window's own
  traffic: client `OWNED_WINDOW`, `CREATE_WINDOW`, `DAMAGE`, `MOVE`, `SET_TITLE`, `SET_CURSOR`,
  `TEXT_CARET`, `CLOSE`, `PONG`; desktop `CONFIGURE`, `FOCUS`, `KEY`, `MOTION`, `BUTTON`, `PING`,
  `CLOSE_REQUEST`, `CLOSED`, `DESK_V3_HELP` ("?" button).
- `OWNED_WINDOW` (byte 3 = n, 12 or 20 bytes): owner (0 the main window or another owned window:
  chains), style (`DESK_V3_MODAL`, `DESK_V3_CONTEXTHELP`, `DESK_V3_POPUP` for a frameless pop-up),
  optional x, y in the owner's client coordinates. The client then creates window n with the
  ordinary `CREATE_WINDOW` (byte 3 = n). A refused window gets `CLOSED` (byte 3 = n).
- Owned-window titles may be UTF-8 (translated dialog titles); main-window titles stay ASCII.
- The client takes a new window number for every new dialog window, so the `CLOSED` reply to a
  closed window never ends its successor.

## Desktop (window manager, `apps/desktop`)

- An owned window is a slot that shares its anchor's channel (`v3_peer`, as a Win32 program's
  windows do) with `owned_sub` = n; `desk_queue` sends its messages on the anchor's ring with
  byte 3; `desk_flush` retries its pending state replies and sets the kernel focus/input flags for
  the window a message names. Its privileges are never the program's (only the opcodes above).
- Placement: centred on the owner, inside the work area; a pop-up at its owner-relative place.
- Z-order: `desk_v3_restack` already sorts owners before owned windows; it now runs whenever any
  window has an owner.
- Taskbar: no button for any owned window (`desk_task_visible`), the shell's own message boxes
  owned by a program window included; the owner's button shows active while its dialog is
  active (`desk_task_active`), and a click minimises the active task with its dialogs or brings an
  inactive one forward (the dialog takes the focus).
- Modality: `desk_modal_target` (activation redirect) applies to modal owned windows only; a
  modeless one leaves the owner usable. A click on a disabled owner beeps and flashes the dialog's
  caption (`desk_modal_alert`, six 70 ms toggles) and activates it — for Win32 dialogs too.
- Minimise/restore: `desk_owned_show` hides every window owned (transitively) by a minimised
  window and shows them again on restore, without telling the program (Win32 keeps its show
  state); Minimize All and its Undo carry owned windows of every kind.
- Close: the owner's slot takes its owned windows (`desk_drop_client`); the dialog's Close button
  sends it `CLOSE_REQUEST`, which the toolkit treats as `IDCANCEL`.
- Native dialog windows have no caption icon (modal frame).

## Toolkit (`apps/libdeskui`)

The programs keep the `du_*` API and the single `u->dialog` record (apps read and write it
directly in 300+ places). With the window glue (`du_window_open` sets `u->dialog_owned`):

- `place()` lays the dialog out in its own window's client coordinates: its box sits at
  (-border, -title), so the body starts at (0, 0) and the frame the desktop draws lies outside
  the canvas. Every existing layout relative to `dialog.box` is unchanged.
- `client.c` reconciles one owned window per dialog every turn (`owned_sync`): a new dialog
  (`dialog_serial`), a new size or style closes the old window and opens a new one; a title change
  is sent as `SET_TITLE`. The window has its own surface, back buffer (DPI-scaled like the main
  window), damage, cursor and text caret.
- Input and paint of that window run in the dialog's view (`du_view_enter`): its canvas, pointer,
  capture and active state. Application code (event handler, sheet `changed`, `accept`, Find
  callback) always runs in the main window's view (`DU_APP_CALL`, `du_emit`), so its
  invalidations and canvas are the main window's.
- `du_render` never draws an owned dialog, its pop-up menu or its overlays on the main canvas;
  `du_render_dialog` paints the dialog window whole (the glue presents only changed pixels).
- Modal: input that still reaches the main window goes to the dialog (keys) or is dropped
  (pointer). Modeless (`du_find_dialog` sets `dialog.modeless`): the main window keeps working.
- Help pop-ups (a dialog without controls and with `on_draw`) become frameless modeless owned
  windows at their owner-relative place and close when deactivated (WinHelp pop-up behaviour).
- Fallback: if the desktop refuses the window, the dialog is moved back inside the main window
  and drawn there as before. Without the glue (host renders, the desktop's in-process users) the
  in-window path is unchanged, so every pinned toolkit frame stays valid.

## Round 2: dialogs of dialogs (fx-owned-dialogs-2)

Windows 98: a dialog procedure that calls `DialogBox`, `MessageBox`, `PropertySheet` or a common
dialog passes its own window as the owner; the parent stays, disabled, with its controls and state,
and is active again when the child ends. The toolkit now keeps a stack of dialogs:

- `u->dialog` is always the current (top) dialog, so the 300+ call sites that read and write it are
  unchanged; the dialogs below it live in `u->dialog_stack` (`DU_DIALOG_DEPTH` = 4 below the top).
- Every dialog has an identity (`du_dialog.serial`). A dialog opened while the application callback
  of the current dialog runs (`changed`, `accept`, `on_event`, `on_key`, `on_press`, the Find
  callback) stacks on it; `du_dialog_nest()` does the same from anywhere else. Opening a dialog with
  the same kind and id as the current one rebuilds it in place (a refreshed list, a dialog brought
  back after its child) and keeps its window. Any other opening replaces the current dialog, as
  before: a program that closes a dialog and opens the next one keeps its behaviour.
- `du_dialog_close()` closes the current dialog and brings the parent back as it was;
  `du_dialog_close_all()` empties the stack. `finish()` and the event loop never act on a parent
  that came back in place of the dialog whose callback closed or stacked on it.
- `du_dialog.on_result` sends a dialog's result to the toolkit instead of `DU_EV_DIALOG`; the file
  dialog uses it for its prompts (the Save As overwrite prompt, `OFN_CREATEPROMPT`, the error
  messages and the new folder name are message or input boxes owned by the file dialog, as
  `OFN_OVERWRITEPROMPT` "causes the Save As dialog box to generate a message box"). Without the
  window glue they stay panels over the file dialog (pinned frames unchanged).
- Window glue: each dialog of the stack keeps its own owned window (`w->owned_levels`), each owned
  by the window of the dialog below it (the first by the main window); a parent's window is painted
  again when its activation changes (`du_render_dialog_level`). Inside the window (no glue, or the
  desktop refused a window) the parents are drawn below the current dialog, inactive.

## Round 2: menus, combo lists, tooltips and What's This? text as pop-up windows

Windows 98 shows menus (`#32768`), combo box lists (`ComboLBox`), tooltips (`tooltips_class32`)
and WinHelp context pop-ups as `WS_POPUP` windows owned by the window they belong to, shown with
`SWP_NOACTIVATE`: they may extend past the owner, they are kept on the screen, the owner keeps its
active caption and the keyboard, and a press outside them ends them (the menu loop's capture and
`WM_CANCELMODE`, `CBN_CLOSEUP`).

- Protocol: `DESK_OWNED_NOACTIVATE` (with `DESK_V3_POPUP`) on `OWNED_WINDOW`, whose 28-byte form adds
  the place the pop-up takes when it does not fit in the work area (alt-x, alt-y); the pop-up's
  CONFIGURE has 28 bytes and reports where the desktop put it in the owner's client coordinates.
  `DESK_OWNED_MAX` is 32.
- Desktop: a no-activate pop-up is created above its owner without taking the activation (no open
  or close sound, no window record); a press on it is routed to it without activating it (its
  release and drag follow it, `routed_popup`); `desk_focus` of a pop-up activates its owner; a
  press anywhere outside every pop-up and outside the pop-up owner's client area sends the pop-up
  CLOSE_REQUEST (`desk_popups_dismiss`). Placement: at x, y of the owner's client area; if it
  leaves the work area on the right or at the bottom, its alternative x or y when that fits; then
  clamped to the work area.
- Toolkit: with `u->popup_windows` (set by the window glue) menu boxes, the combo list and tips are
  not clamped to the canvas; each asks for Windows' first place with its alternative: a context
  menu at the point (up and left of it), a menu bar drop-down below its title (above it), a cascade
  right of its parent item (left of the parent), a combo list below the box (above it), a tooltip
  21 px below the pointer (above it), What's This? text below the click (above it). `du_popups()`
  lists the open pop-ups, `du_render_popup()` paints one at a canvas origin, `du_popup_placed()`
  records where the desktop put it, and the geometry (hit testing, cascades) follows that place.
  The main window and the dialog windows no longer draw them.
- Glue: one pop-up window per open menu level, combo list, tooltip and What's This? text
  (`w->owned_popups`, `DU_POPUPS` = 8), owned by the window of the view they belong to; their input
  is translated to that view's coordinates and handled by the view (the menu loop sees it as with
  Windows' capture); CLOSE_REQUEST ends them; a refused pop-up window puts all of them back inside
  the windows (the old clamped drawing).

## Round 2: Run > Browse and the other dialogs replaced in place

- The shell's Run dialog no longer turns into its Browse dialog: Browse is a separate internal
  window (`DESK_INTERNAL_RUN_BROWSE`) owned by Run (modal: Run beeps and flashes Browse when
  clicked), centred on Run inside the work area; Run keeps its size, title and command; closing
  Browse is Cancel; closing Run takes Browse with it.
- Print > Properties (libprint) used a private copy of the Print dialog and drew Printer Properties
  in its place; it is now a dialog stacked on Print (`du_dialog_nest`).
- File Types > DDE (Files) now stacks on File Types (opened from its callback).
- Dialogs that set `dialog.box` themselves in window coordinates (libprint, Paint, Serial Terminal,
  Files: Recycle Bin properties, Find, Briefcase, Open With, File Types, DDE) now size themselves
  with the public `du_dialog_place()`, so they are laid out correctly in their own windows (round 1
  drew them offset in the owned window); inside a window the box is the same as before.

## fx-nestdlg: the stack completed (docs/validation/fx-nestdlg.md)

- Inside the window, a press outside the current modal dialog (on the window or a dialog below it)
  beeps and flashes the dialog's caption six 70 ms phases, as `desk_modal_alert` does for owned windows.
- `du_dialog.on_result` runs as a callback of the owner (current again): a dialog it opens stacks on it.
- `du_progress` with the id of a progress window below the current dialog updates that window in place
  (repainted in its own window, or the stack inside the window); the prompt stays current.
- `du_dialog_alert` / `du_dialog_problem`: a message box owned by the current dialog for its validation or
  apply errors, answer not reported; refused (beep, -1) when the stack is full.
- Files: Confirm Attribute Changes (Compress of a folder) is owned by the Properties sheet; copy errors
  and Confirm File/Folder Replace are owned by the progress window. About forty in-dialog error texts of
  Files, WordPad, Control Panel and Dial-Up Server are owned message boxes now.
- Round 2: with `DU_DIALOG_DEPTH` owners below the current dialog, a dialog that would stack on it is
  refused (DialogBox's -1): a beep (and the caption flash inside the window), every constructor returns
  `DU_DIALOG_REFUSED` (-EBUSY), the current dialog is never replaced. The refused dialog is built in a
  scratch (`du_ui.dialog_parked` holds the open one) that the toolkit discards at the end of the
  callback that asked or before its next input, tick or paint, so a caller that ignores the result
  cannot write into the open dialog.
- Round 2: the desktop's own copy (`apps/desktop/folder.c`) shows its Retry/Cancel error and Confirm
  File/Folder Replace in a built-in window `DESK_INTERNAL_TRANSFER_PROMPT` owned by the Copying window
  (disabled below it), sized from the message box and centred on the owner in the work area, as Run's
  Browse; Close, Alt+F4 or the window going is Cancel.

## fx-bc-ax8: persistent tool windows (floating control bars)

Windows 98 programs float their control bars in `WS_EX_TOOLWINDOW` mini-frames owned by the frame (MFC
`CMiniDockFrameWnd`). Sources and decisions: `docs/validation/fx-bc-ax8.md` section 7.

- **Protocol.** `DESK_OWNED_WINDOW` accepts style `DESK_V3_TOOL` (not with modal, "?", pop-up or no-activate bits).
  The window has the small caption with Close only and no taskbar button. Its CONFIGURE has the 28-byte form (the
  frame's place in the owner's client area), sent again when the user ends moving it. A caption double-click sends
  `DESK_OWNED_CAPTION` (109, empty, desktop to client) instead of maximising.
- **Toolkit.** `du_tool_open(window, slot, tool_ui, width, height, x, y, title, id)` shows a program-built widget tree
  in such a window; up to `DU_TOOLS` (4) per window. Its combo lists and tooltips are owned pop-ups of the tool
  window. The main ui receives `DU_EV_ACTIVATE` with `id` (index 0 Close, 1 window refused or lost, 2 caption
  double-click) and `DU_EV_CHANGE` after a move (`du_tool_place`). `du_tool_close` closes it without a notification.

## fx-extractprogress round 2: a detached window and its promoted dialogs

Explorer runs a long file operation (SHFileOperation, the Compressed Folders extraction) under a progress window of its
own: closing the folder window never hides or blocks it (IProgressDialog,
<https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nn-shlobj_core-iprogressdialog>). Files is one process
with one main window per desktop channel, and the desktop drops the whole connection when that window closes, so a
program that must outlive its window asks for the same effect with `DU_WINDOW_DETACHED` (wire flag
`DESK_NATIVE_DETACHED` = 8 of `DESK_SET_WINDOW_FLAGS`, valid with the band flags):

- the window is neither drawn, hit, focused nor listed (task button, Alt+Tab, `desk_next_window`);
- each first-level dialog it owns (owner = the window itself, not a pop-up) is *promoted*: a top-level window with its
  own task button; a dialog opened later is promoted at creation; a dialog owned by a promoted one shares its task;
  `owner_root` stops at a promoted window, its task button brings it forward, its Close box is the dialog's Cancel;
- clearing the flag restores the window and takes the activation back; a dialog cannot detach itself;
- the program closes the window (`DESK_CLOSE`, the connection ends) when the operation has ended or been cancelled.

Files uses it in `files_close_request` for copy, move, delete, recycle and Extract All (not for the Properties size
count, which keeps the question): the progress dialog is shown at once, Cancel stops the operation cleanly, and the
program closes by itself afterwards. A toolkit that cannot set the flag keeps the question "Cancel the current
operation and close Files?". Host test: `tests/host/desktop/owned_dialogs_test.c` `test_detached`, and the Files side in
`files_extract_test.c` and `files_transfer_test.c`.

## Limits

- Setup keeps its full-screen design (no desktop).
- The Run dialog's command history is still a list that grows the Run window, not a pop-up.
- Control Panel > Advanced Display Properties > "Change adapter driver..." closes the sheet and
  shows the Device Manager page; Windows 98 opens the Update Device Driver Wizard owned by the
  sheet. Files' drive Properties > "Defragment Now" / "Disk Cleanup" close the sheet before the
  tool opens (Windows 98 starts the tool program with the sheet still open).
- Pop-up windows take desktop client slots (16 in all); when none is left the toolkit draws the
  pop-ups inside the window again.
