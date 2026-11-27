# fx-owned-dialogs: native dialogs are separate owned top-level windows

- **Directive:** `docs/directives/fx-owned-dialogs.md` (2026-11-10). **Branch:** `wt/fx-owned-dialogs`
  (base `wt/beta-img34it`). **Design:** `docs/design/owned-windows.md`.
- **Defect (owner, real hardware):** every dialog of a native program, for example the Control
  Panel applets' dialogs, stayed confined inside its parent window.
- **Root cause:** `apps/libdeskui/dialog.c` placed every dialog (`du_message`, `du_input_box`,
  `du_file_dialog`/`du_file_open`, `du_progress`, `du_property_sheet`, `du_form_dialog`, the G16
  common dialogs, Help pop-ups) inside `u->canvas`, the opener's client surface, centred and clamped
  to it (`place()`), and drew its frame there (`du_draw_dialog`). The v2 desktop protocol of native
  programs had one window per connection, so a native dialog could not be a window of its own; the
  Win32 side (v3) already created owned windows.

## Sources (Microsoft documentation)

- Window Features, "Owned Windows" and "Window Visibility": an owned window is always above its
  owner, destroyed with it, hidden when the owner is minimised and shown when it is restored;
  dialog boxes and message boxes are owned windows by default.
  <https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features>
- About Dialog Boxes: owner window and z-order, automatic hide/destroy with the owner, modal
  dialog disables the owner ("neither the user nor the application can make the owner window
  active"), MessageBox disables its owner, modeless dialogs stay above the owner and do not
  disable it, the window menu's Close is `IDCANCEL`.
  <https://learn.microsoft.com/en-us/windows/win32/dlgbox/about-dialog-boxes>
- Dialog Box Programming Considerations: keyboard interface (Tab/Shift+Tab, Enter = default
  button, Esc = `IDCANCEL`, Alt+mnemonic), `WM_CLOSE` of a dialog posts `IDCANCEL`, focus restored on
  activation. <https://learn.microsoft.com/en-us/windows/win32/dlgbox/dlgbox-programming-considerations>
- Dialog Box Styles: `DS_CENTER` (centred in the work area), `DS_CONTEXTHELP` ("?" button,
  `WS_EX_CONTEXTHELP`, no minimise/maximise), `DS_MODALFRAME`.
  <https://learn.microsoft.com/en-us/windows/win32/dlgbox/dialog-box-styles>
- The Taskbar, "Managing Taskbar Buttons": the shell gives a button to unowned windows only.
  <https://learn.microsoft.com/en-us/windows/win32/shell/taskbar>
- `WM_SETCURSOR`: `DefWindowProc` beeps (`MessageBeep`) on a button press over `HTERROR`, the
  hit-test of a window disabled by a modal dialog.
  <https://learn.microsoft.com/en-us/windows/win32/menurc/wm-setcursor>
- DialogBox / MessageBox / PropertySheet / GetOpenFileName take the owner window (`hWndParent`,
  `hwndOwner`): <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-dialogboxa>,
  <https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-messagebox>,
  <https://learn.microsoft.com/en-us/windows/win32/controls/property-sheets>,
  <https://learn.microsoft.com/en-us/windows/win32/api/commdlg/ns-commdlg-openfilenamea>.
- Find and Replace are modeless (`FindText`, `ReplaceText`):
  <https://learn.microsoft.com/en-us/windows/win32/dlgbox/find-and-replace-dialog-boxes>.

These are Win32 window-manager rules; they hold for Windows 98 user32 (16- and 32-bit dialogs
alike) and are unrelated to DOS sessions.

## Decisions

1. **Protocol on the existing channel, not a new connection.** A native program has one desktop
   channel (inherited `--channel-fd`). Its owned windows share it, as a Win32 program's windows
   share its v3 transport: header byte 3 names the window (0 main, 1..8 owned), new opcode
   `DESK_OWNED_WINDOW = 108` reserves a window under an owner (main or another owned window) with
   `DESK_V3_MODAL` / `DESK_V3_CONTEXTHELP` / `DESK_V3_POPUP` and an optional owner-relative place.
   Byte 3 is accepted only on that window's own opcodes, so an owned window gets none of the
   program's privileges (Control Panel settings, Task Manager, launches).
2. **Desktop rules shared by native and Win32 owned windows:** z-order (`desk_v3_restack` owner
   before owned), no taskbar button, owner's task button active while its dialog is, hide/show
   with the minimised/restored owner (also Minimize All/Undo), destroy with the owner, modal
   activation redirect, beep (`SOUND_INFORMATION`, the scheme's default/asterisk sound; CiukiOS has
   no separate "Default Beep" event) and six 70 ms caption flashes on a click on the disabled owner.
3. **Placement:** native dialogs are centred on their owner and kept in the work area (directive);
   Help pop-ups appear at their owner-relative place. Win32 dialogs keep user32's placement
   (template coordinates relative to the owner's client area, `DS_CENTER` in the work area,
   clamped to the screen), which already matches Windows.
4. **Toolkit keeps the `du_*` API and the single `u->dialog`.** Programs read and write
   `u->dialog` directly in 300+ places; the glue reconciles one owned window per dialog instead of
   changing call sites. The dialog is laid out in its window's client coordinates (frame outside
   the canvas), its input and paint run in a dialog view, application callbacks always in the main
   view. Without the glue (host renders, the desktop process) nothing changes, so every pinned
   toolkit frame stays valid.
5. **Find/Replace are modeless**, everything else keeps its modality. **Help pop-ups** become
   frameless modeless windows that close when deactivated.
6. **Fallback:** a refused window (no slot, owner gone) puts the dialog back inside the main window.
7. **Titles:** owned-window titles are UTF-8 (translated dialog titles); Italian and English texts
   are unchanged. Native dialog windows have no caption icon (modal frame).

## Inventory (309 dialog call sites in 74 files, all converted through the toolkit)

Every site below calls a `du_*` dialog (or `help_popup`) on a `du_ui` opened with
`du_window_open`, so each is now a separate owned window without a change at the site.
`(kind)` is the toolkit call.

- `apps/accessories/briefcase_main.c`: 52 (message)
- `apps/accessories/briefcase_view.c`: 19, 63, 112, 124, 127, 130 (message), 110, 117 (folder_dialog), 114 (file_dialog)
- `apps/accessories/calc_view.c`: 296 (property_sheet), 337, 351, 354 (message)
- `apps/accessories/charmap_view.c`: 202 (message)
- `apps/accessories/clipbrd_main.c`: 187 (file_dialog), 190, 199 (message)
- `apps/accessories/clock_view.c`: 176 (message)
- `apps/accessories/dcc_view.c`: 96, 153 (message)
- `apps/accessories/help_main.c`: 62, 71, 88, 94 (message)
- `apps/accessories/help_navigation.c`: 71, 98, 199, 247 (help_popup: frameless owned pop-up)
- `apps/accessories/help_render.c`: 195 (message), 254 (message turned into the pop-up)
- `apps/accessories/help_view.c`: 227, 332, 530, 551, 564 (message), 556 (file_dialog)
- `apps/accessories/logview_view.c`: 144 (message)
- `apps/accessories/mixer_view.c`: 237 (message)
- `apps/accessories/msconfig_view.c`: 207, 212, 243, 289 (message), 257 (input_box)
- `apps/accessories/quickview_view.c`: 341, 350 (message)
- `apps/accessories/recorder.c`: 216, 324 (message), 254, 290, 302, 305 (file_dialog)
- `apps/accessories/recorder_main.c`: 91 (message)
- `apps/accessories/scandisk_view.c`: 145, 158, 199 (message)
- `apps/accessories/viewer_main.c`: 57 (message)
- `apps/accessories/viewer_view.c`: 207, 219, 227, 393, 560, 599, 635, 660, 672, 689 (message), 559 (file_open), 622, 657, 716 (input_box), 668 (color_dialog), 676 (file_dialog)
- `apps/ciukide/app.c`: 24 (message), 241, 243 (input_box)
- `apps/ciukide/main.c`: 69, 78, 106, 111 (message)
- `apps/ciuknote/app.c`: 62 (message), 423 (file_open), 491 (input_box), 503 (font_dialog)
- `apps/ciuknote/main.c`: 62, 117, 122 (message)
- `apps/control/app.c`: 378, 710, 909, 1330, 1485, 1747, 2069, 2132, 2153 (message), 877, 1250, 1360, 1768 (file_dialog), 883, 888, 898, 997, 1273, 1783 (input_box), 1154 (property_sheet: Advanced Display Properties), 1590 (file_open)
- `apps/control/certificates.inc`: 40 (message), 115, 121 (file_dialog)
- `apps/control/codecs_ui.inc`: 56, 82, 96, 114 (message), 98 (input_box, file_dialog), 103 (file_dialog)
- `apps/control/display.c`: 300 (message)
- `apps/control/driver_pack_ui.c`: 28, 42, 66, 78 (message), 75 (input_box)
- `apps/control/fonts.c`: 322 (file_open), 335, 339 (message)
- `apps/control/hardware.inc`: 114, 566, 750 (property_sheet), 172, 277, 278, 303, 305, 794 (message), 293, 773, 777, 880 (input_box)
- `apps/control/internet.inc`: 52, 81 (property_sheet)
- `apps/control/multimedia.inc`: 70, 77 (message), 72 (file_dialog)
- `apps/control/network_admin.inc`: 26 (property_sheet)
- `apps/control/power.inc`: 285 (input_box), 299 (message)
- `apps/control/ratings_ui.inc`: 94 (message), 97 (file_dialog)
- `apps/control/setup_ui.inc`: 58, 70, 101, 128, 140 (message)
- `apps/control/users.inc`: 136 (message)
- `apps/files/app.c`: 280, 290, 1220, 2037, 2188, 2603, 2783, 2803, 2808, 2818, 2837, 2911, 3114, 3123, 3222, 3413, 3462, 3719 (message), 2509, 2567 (property_sheet)
- `apps/files/disk_ui.inc`: 129, 527, 541 (progress), 210, 298, 444 (property_sheet), 315, 467, 479, 490, 563, 566, 585, 591 (message)
- `apps/files/explorer_bars.inc`: 599, 741 (form_dialog), 641 (folder_dialog), 706, 711 (input_box), 722, 793 (message)
- `apps/files/maintenance_ui.inc`: 158 (property_sheet), 220, 222, 236 (message)
- `apps/files/network_objects.inc`: 596 (message)
- `apps/files/network_ui.inc`: 48 (property_sheet)
- `apps/files/operations_ui.inc`: 107, 206, 237, 346 (message), 385 (input_box), 390 (folder_dialog), 432 (file_dialog)
- `apps/files/search_ui.inc`: 46 (message)
- `apps/files/sendto_ui.inc`: 70, 72, 117 (message)
- `apps/files/transfer_ui.h`: 18, 41 (progress), 157 (message)
- `apps/games/freecell_view.c`: 115, 118, 176, 186, 188 (message), 181 (input_box)
- `apps/games/hearts_view.c`: 151, 213, 216, 218 (message)
- `apps/games/mines_view.c`: 198, 209, 265, 280, 282 (message), 275 (input_box)
- `apps/games/solitaire_view.c`: 156, 209, 211 (message)
- `apps/hwreport/main.c`: 144 (message)
- `apps/libdeskui/dialog.c`: 786 (`du_file_dialog` wraps `du_file_open`)
- `apps/libprint/dialog.c`: 22, 56 (message; Print and Page Setup of CiukNote, WordPad, Paint)
- `apps/mplayer/main.c`: 183, 185 (file_dialog)
- `apps/music/view.c`: 170, 178 (file_open), 172 (input_box), 188 (message)
- `apps/paint/main.c`: 21, 47 (message)
- `apps/paint/paint.c`: 739, 1197, 2075, 2256, 2327, 2383 (message), 2169 (color_dialog), 2239 (file_open)
- `apps/printers/main.c`: 378, 380 (input_box), 384 (message)
- `apps/regedit/app.c`: 15, 191, 212, 351 (message), 204, 209, 215, 218 (input_box), 237 (file_open)
- `apps/serial/serial_main.c`: 81 (message)
- `apps/serial/serial_view.c`: 133, 161, 167, 267 (message), 161 (file_dialog), 229 (input_box), 239, 252 (folder_dialog), 249 (file_open)
- `apps/systools/diskmgmt_view.c`: 133 (message)
- `apps/systools/schedtask_ui.c`: 360 (message)
- `apps/systools/sysinfo_view.c`: 240 (file_dialog)
- `apps/systools/sysmon_view.c`: 217, 268 (property_sheet), 289 (input_box), 333 (file_dialog)
- `apps/systools/sysui.h`: 18 (message)
- `apps/tasks/tasks.c`: 27, 128 (message), 220 (input_box)
- `apps/terminal/commands.c`: 296 (message)
- `apps/wordpad/app.c`: 86 (message), 1483 (file_open), 1568 (property_sheet), 1697 (font_dialog), 2092 (file_dialog)
- `apps/wordpad/main.c`: 172, 179 (message)

Hosts that are not windows of the desktop, kept as they are:

- `apps/setup/app.c`: 53, 431, 505, 510, 596, 664, 838, 892, 909, 1025 (message): Setup owns the
  whole screen (`apps/setup/setup.c:29`, no desktop, no window manager); its dialogs are on that
  screen already.
- `apps/desktop/run_ui.inc`: 105, 129 (file_dialog): the shell's Run window (an internal desktop
  window) turns into its Browse dialog in place. Run, Shut Down, the shell's message boxes, About,
  End Task and the power dialogs are already separate desktop windows (`DESK_INTERNAL_*`, owned
  ones with `owner_id`). Windows 98 opens Browse as a separate window owned by Run: follow-up.
- `apps/dosbox/loading.h:46` `dosbox_panel_framed`: the DOS window's own placeholder screen
  (loading, stop notices) drawn where the DOS screen will appear, not a dialog of a program.

Transient pop-ups that stay inside the window that opened them: menus and context menus
(`apps/libdeskui/menu.c`), combo-box lists and tooltips (`controls.c`), What's This? text, and the
file dialog's own confirmation/name panels (`dialog.c` `sub_open`, drawn inside the dialog window).
In Windows 98 these are pop-up windows of their own; a follow-up directive can move them onto the
same owned-window path (`DESK_V3_POPUP` with an owner-relative place is already in the protocol).

## Tests (host only)

- New: `tests/host/desktop/test_owned_dialogs.py` builds `owned_dialogs_test.c` (production desktop
  + shell + compositor + the real Control Panel + production libdeskui glue, ASan/UBSan, one
  in-process channel, shared surface mappings) and checks: message box ownership, modality,
  centring, no taskbar button, owner pixels untouched, beep/flash, Tab/Enter/Alt+mnemonic, focus
  restored; the Control Panel's Advanced Display Properties dragged outside its owner and composed
  unclipped; minimise/restore and Minimize All/Undo; Close = Cancel and "?" = What's This?;
  modeless Find; Help pop-up; Win32 owned windows; nested ownership chain; refusal; owner close.
  It cannot build on the old tree (no owned windows in the protocol, toolkit or desktop).
- `tests/host/desktop/desktop_test.c`: byte 3 is now refused only above `DESK_OWNED_MAX`.
- `deskui_test.c` (in-window progress repaint pinned with `dialog_owned = 0`), `files_transfer_test.c`
  (the fixture acknowledges the owned progress window and bounds its damage; pinned frames captured
  in the in-window form), `interaction_test.c` + `interaction-goldens.json` (`modal-owner`: the
  active task minimises with its modal dialog; the shell's owned message box has no taskbar button).
- Results: desktop host suite 381 tests (380 OK at once; the adapted transfer fixture OK on rerun),
  related top-level host tests 36 OK, `scripts/l10n.py check` and `lint` clean.
- Screens (review copies, never evidence): `build/codex/fx-owned-dialogs/` (`control-display.png`,
  `advanced-centred.png`, `advanced-dragged-outside.png`).

QEMU/hardware evidence still needed: see `build/codex/fx-owned-dialogs.md`.
