# Owned windows: native dialogs as separate top-level windows (fx-owned-dialogs)

Status: implemented on `wt/fx-owned-dialogs` (directive `docs/directives/fx-owned-dialogs.md`).
Validation record: `docs/validation/fx-owned-dialogs.md`.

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

## Limits

- `du_ui` holds one dialog at a time; a dialog opened from a dialog replaces it as before (now as a
  new window owned by the main window). The protocol and the desktop support chains (tested with a
  nested window); stacking dialogs in `du_ui` would change the replace semantics 300+ call sites
  rely on and is left to a follow-up directive.
- Menus, combo-box lists, tooltips and What's This? text stay inside the window that opened them
  (Windows 98 shows them as pop-up windows that may extend past it).
- The shell's Run dialog turns itself into its Browse dialog in place (an internal window); Windows
  98 opens Browse as a separate window owned by Run.
