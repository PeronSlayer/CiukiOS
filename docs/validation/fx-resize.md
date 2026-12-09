# fx-resize: window contents follow a resize as on Windows 98

Directive: `docs/directives/fx-resize.md` (owner request 2026-12-09: "all of them; they must grow as in Windows
98"). Branch `wt/resize`, base `wt/upd13t` 949537be1. Host evidence only (no QEMU, no image).

## Sources

- Microsoft, *The Windows Interface Guidelines for Software Design* (Microsoft Press, 1995), chapter 6 "Windows",
  "Size Grip": "if you include a status bar in the window, display the size grip at the far corner of the status
  bar instead. Never display the size grip in both locations at the same time."
- Microsoft Learn, window messages: WM_SIZE
  (<https://learn.microsoft.com/windows/win32/winmsg/wm-size>), WM_SIZING
  (<https://learn.microsoft.com/windows/win32/winmsg/wm-sizing>), WM_GETMINMAXINFO
  (<https://learn.microsoft.com/windows/win32/winmsg/wm-getminmaxinfo>), WM_WINDOWPOSCHANGING / WM_WINDOWPOSCHANGED,
  WM_ENTERSIZEMOVE / WM_EXITSIZEMOVE.
- Wine 10.0 (local copy `build/external/wine-10.0`):
  - `dlls/comctl32/status.c:253-255`, `969-970`: the status bar draws its SBARS_SIZEGRIP only while the parent is
    not WS_MAXIMIZE;
  - `dlls/win32u/window.c:3369` (WM_WINDOWPOSCHANGING), `3519` (WM_NCCALCSIZE), `3868` (WM_WINDOWPOSCHANGED): the
    order of one `set_window_pos`;
  - `dlls/win32u/defwnd.c:472-485` (`handle_window_pos_changing` asks WM_GETMINMAXINFO and clamps to
    ptMinTrackSize), `503-508` (WM_SIZE with SIZE_MAXIMIZED / SIZE_RESTORED from WM_WINDOWPOSCHANGED), `711-733`
    (the size-move loop's track limits).
- *Microsoft Windows 98 Resource Kit* (local text `build/rskt`): `wrkc11_1.htm` (the Printers folder, "a central
  place ... for running the wizard and for managing printing processes"), `wrkc11_3.htm` (the Fonts folder "lets you
  view fonts, compare fonts by similarity, and install new fonts"), `wrkc25_6.htm` ("Whenever you maximize an
  application, Windows 98 resizes the window so it does not cover the taskbar"), `wrkc26_9.htm` (System Monitor's
  toolbar, status bar and title bar). These folders are Explorer windows, resizable, their lists filling the client
  area.

## Windows 98 model applied

- A window with a sizing border (WS_THICKFRAME) lays its contents out again on WM_SIZE: lists, trees and edit
  controls fill; toolbars, address bars and status bars span the width; the status bar stays at the bottom with the
  size grip at its far corner (none while maximised); command buttons stay at their edge; splitters keep their
  position.
- Dialogs, property sheets and message boxes have no sizing border and no Maximize button.
- Maximised means the work area (the screen minus the taskbar, RSKT `wrkc25_6.htm`). On the default 1024x768 shell
  that is a 1018x685 client area (top bar 24, taskbar 32, 3 px border, 24 px caption): the audit's maximised size.

## Common layer (libdeskui and the desktop)

| Rule | Where | Windows 98 equivalent |
| --- | --- | --- |
| Anchors (left/top/right/bottom, both = stretch) | `struct du_widget anchors`, applied by `relayout` in `apps/libdeskui/widgets.c` (`du_resize`) | the WM_SIZE handler moving a control with an edge |
| Proportional edges: each edge follows a share (thousandths) of the growth since `du_init`, rounded once from the fixed reference so a drag never drifts | `du_span`, `du_share` (a row or column of controls sharing the growth as built), `du_follow` (a control taking its group box's edges), `du_anchor` | a WM_SIZE handler dividing the new width between panes |
| A page laid out once as a dialog template is anchored automatically: lists, trees and text reaching the bottom take the new height; controls at the container's right edge move or stretch; a bottom band set apart from the form (≥ 48 px) follows the bottom; a row moves together; a group box's controls go with it; `DU_AUTO_SCALE` keeps controls' proportions across | `du_auto_anchor` | the same handler written per dialog |
| A program that rebuilds its widgets after a resize places them for the current size | `du_relayout` | — |
| Minimum track size | `du_window_open_resizable(..., min_w, min_h)` | WM_GETMINMAXINFO ptMinTrackSize |
| Size grip at the right end of a bottom status bar of a sizable, not maximised window; none on the frame | `du_status_grip`, `draw_grip` (Wine DFCS_SCROLLSIZEGRIP, three ridges at 12, 8, 4 px); `apps/desktop/compositor.c` window_draw draws no frame grip | SBARS_SIZEGRIP; the Guidelines' "never both" |
| Maximised state reaches the program (to hide the grip) | `DESK_CONFIGURE_MAXIMIZED` (flag 2 of a resize proposal, `apps/desktop/protocol.h`), sent by `apps/desktop/client.c configure`, accepted by `protocol.c desk_parse`, stored by `apps/libdeskui/client.c` | SIZE_MAXIMIZED of WM_SIZE |
| Fixed windows have neither sizing hit area nor Maximize | existing: `desk_can_zoom` (`apps/desktop/desktop.h`), `input.c` resize hit tests only for `resizable` | dialog styles without WS_THICKFRAME / WS_MAXIMIZEBOX |

## Inventory

"Before" is `wt/upd13t` 949537be1; "after" is this branch. Tests: `tests/host/desktop/test_resize.py` (one case
per window, each at its minimum, default, maximised 1018x685 and restored size: nothing cut, no overlapping
controls, nothing stranded away from the edge it hugged, the grip rule, the default layout restored pixel for pixel).

### Resizable on Windows 98

| Window (program) | Windows 98 counterpart | Before | After | Layout on WM_SIZE | Test case |
| --- | --- | --- | --- | --- | --- |
| Files: Explorer, My Computer, folders (`apps/files`) | Explorer, My Computer | resizable | unchanged, verified | toolbar, address bar, status bar span; tree keeps its width; list fills; grip | `files` (Details with Italian long names; My Computer in Large Icons) |
| Control Panel, Home (`apps/control`) | Control Panel folder | resizable | unchanged | category tree keeps its width, item list fills | `control` (`control-home`) |
| Control Panel pages (32 applet pages in the same window) | applet property sheets (fixed) | resizable window; pages kept their content at the top left (most controls had no rule) | pages grow: `du_auto_anchor(DU_AUTO_SCALE)` on the sheet's tab frame, lists fill, bottom bands and rows follow the bottom, painted pictures keep their labels beside them (System, Display Settings), the Date/Time clock and the Fonts preview follow their controls | see the decision below | `control` (33 pages) |
| Fonts page | Fonts folder | resizable when reached from Home; list fixed at 66 px | the font list fills, the preview stays under it, the buttons keep the top left | list fills | `control-fonts` |
| Printers (`apps/printers`) | Printers folder | fixed 660x430 | resizable, minimum 660x430 | printer list stretches, queue fills, job buttons and status follow the bottom, Properties keeps the corner; Add Printer fields stretch | `printers` (folder; Add Printer page) |
| Mail and News (`apps/mail`) | Outlook Express | fixed 640x460 | resizable, minimum 640x400 | folder pane keeps its width, list keeps its height, preview fills, toolbar packed left, status spans with grip | `mail` (three messages, one shown) |
| Task Manager (`apps/tasks`) | Close Program (fixed); NT 4 Task Manager (resizable) | resizable; Performance page fixed | Performance: CPU meter and history take the height, history the width, memory groups and totals share the width at the bottom | `tasks` (three pages) |
| CiukNote (`apps/ciuknote`) | Notepad | resizable; Find/Replace bar cut below about 522 px | the bar's fields shrink (150 to 64 px) so it fits down to the 440 px minimum | text fills, bar and status at the bottom | `ciuknote` (document; Replace bar) |
| WordPad, Paint, Registry Editor, Help, Quick View, Imaging viewer, Log Viewer, Briefcase, System Monitor, System Information, Music Player, Media Player, Terminal, CiukIDE | the same Windows 98 programs (or their closest) | resizable | unchanged, verified | their own WM_SIZE layout | `wordpad`, `paint`, `regedit`, `help`, `quickview`, `viewer`, `logview`, `briefcase`, `sysmon`, `sysinfo`, `music`, `mplayer`, `terminal`, `ciukide` |
| Solitaire, FreeCell, Hearts (`apps/games`) | SOL.EXE, FREECELL.EXE, MSHEARTS.EXE | fixed 600x384 | resizable, minimum 600x384: the columns spread, the extra width shared evenly by the margins and the gaps (the default places unchanged), the tableau gets the height, Hearts keeps the hands at their edges and the trick and Pass button centred; cards keep their size; clicks follow | table fills, status spans | `games` (also checks every card on the table, no overlaps, hit tests) |
| Clipboard Viewer, Telnet, Graphics Demo | Clipboard Viewer, Telnet | resizable | unchanged | — | not audited (remaining) |
| Serial Terminal (`apps/serial`) | HyperTerminal | fixed | resizable, minimum = default (the 80 x 24 grid needs it) | the terminal view grows (black, the 80 x 24 cells at its top left, as HyperTerminal's emulator keeps its size), the status bar follows the bottom with the grip | `serial` (a BBS session through the screen emulator) |
| Network Neighborhood and Sharing (`apps/netshare`) | Network properties and File and Print Sharing (fixed property sheet); the Network Neighborhood folder itself is a Files folder (resizable, `files` case) | fixed | unchanged (fixed, as the property sheet) | — | decision: its third tab browses the network as the folder does |
| Dial-Up Networking, Find: Computer (`apps/files/network_objects.inc`) | Dial-Up Networking folder; Find (resizable once results show) | fixed | unchanged | — | remaining |
| Scheduled Tasks (`apps/systools/schedtask_*`) | Scheduled Tasks folder, opened from My Computer (RSKT `wrkc27_2.htm`: "Double-click My Computer, and then double-click Scheduled Tasks. Your tasks appear in the Scheduled Tasks window") | fixed 640x380 (folder, wizard and properties in one window) | resizable, minimum 640x380; the Maintenance Wizard started with `--maintenance` stays fixed (a wizard dialog) | task list fills, status spans with grip; the wizard and property pages hosted in the same window keep their command buttons in the bottom right corner, the rule above them and the banner down to it, the property tabs scale their controls (`du_auto_anchor`), the Advanced page's Repeat band follows the bottom; a page built while maximised lands where it would at the default size after a restore | `schedtask` (folder with three tasks, five wizard pages, three property tabs and Advanced, two Maintenance pages) |
| Find People (`apps/files/files.c`) | Find People (WAB); it grows a results list, resizability not confirmed from a primary source | fixed | unchanged | — | to verify |
| Control Panel opened directly on Display, Adapter or Fonts | Display Properties (fixed); Fonts folder (resizable) | fixed | unchanged | — | Fonts opened directly stays fixed (remaining) |

### Fixed on Windows 98 (no sizing border, no Maximize): unchanged and correct

Calculator, Character Map, Clock and Calendar (Date/Time), Volume Control, Sound Recorder, ScanDisk, System
Configuration Utility, Resource Meter, Welcome, CiukiOS Update, Direct Cable Connection, Dial-Up Server,
Minesweeper, Hardware Report and Collect Logs, the Music Player's "Opening MIDI sequence" progress, the Registry
Editor's export progress, the Control Panel opened on Display or Adapter, the desktop's Run and Shut
Down dialogs and message boxes (internal windows), every libdeskui dialog in an owned window, Setup and Logon
(full screen), the Area Self-Test. The MS-DOS window keeps its own rule (zoom between font sizes,
`desk_can_zoom`).

### Win32 programs

- `sdk/win32/user32` delivers one WM_SIZING (WMSZ_ edge), WM_WINDOWPOSCHANGING, WM_GETMINMAXINFO, WM_NCCALCSIZE,
  WM_WINDOWPOSCHANGED and WM_SIZE per step of a drag, in Wine 10.0's order; `tests/host/win32/user32/
  w32resize_test.inc` (`rz_full_drag`) now checks that order at every step, beside the existing checks
  (WM_GETMINMAXINFO before WM_ENTERSIZEMOVE, one WM_SIZE and one publication per step, no black surface, the
  outline mode's single placement after WM_EXITSIZEMOVE when "Show window contents while dragging" is off).
- The track limits are applied in `sdk/win32/user32/windows.c:600-601` and `desktop.c:537`, covered by
  `tests/host/win32/user32/winpos_test.inc`.
- `NOTEPAD.EXE` and `WRITE.EXE` are stubs that start the native CiukNote and WordPad (`config/stockapps.json`), so
  the accessories reflow as the native cases above show; no Wine-derived accessory is involved.

## Screenshots

`build/codex/resize-shots/<case>-<size>-<w>x<h>.png` (regenerated by running `test_resize.py` with
`CIUKI_RESIZE_SHOTS=<folder>`): each window at default, minimum, maximised (1018x685) and restored size. The
maximised Control Panel pages were reviewed one by one; the defects found there (labels drifting away from the
painted portrait and monitor, Network's and Display's Refresh left mid-page, the Fonts list not growing, a
scattered button row) were fixed and re-reviewed.
The games, Serial Terminal and Scheduled Tasks frames were reviewed the same way: the first maximised Serial frame
left the 80 x 24 grid in a corner of a grey window (the terminal view now fills it), the first FreeCell and
Solitaire spread pushed every gap's growth to the right margin (now shared by margins and gaps), and the
Scheduled Tasks Advanced page left its Repeat band mid-page (now with the bottom row). `test_control_ui` caught a
first Fonts change that moved the unresized preview up by 20 px; the preview now moves only by the client area's
growth, and the 2348 Control Panel frames match the base's.

## Pinned frames changed

- `tests/host/desktop/transfers-goldens.json` (Files transfer worker, eight 760x520 frames through the real client
  path): the size grip now drawn at the status bar's far corner. Old/new comparison: the difference is confined to
  the 13x13 box at 747,507.
- Removing the frame grip changes the bottom right corner of every sizable window's frame. Each suite pinning such
  frames was run on this tree and on an untouched copy of the base (`git archive HEAD`), the frames compared region by
  region (connected difference boxes): `test_compositor_performance` (2 scenes, the 11x11 box at 633,652),
  `test_interaction` (35 of 36 frames, 11x11 boxes; 24x21 in `maximize-outline`, where the animation scales the
  frame), `test_v3` (10 of 44 frames, 11x11 boxes), `test_start_orb` (24 of 564 frames, 11x11 boxes). Every
  difference is the old grip's ridges; the goldens were re-recorded and a note added beside each.
- `tests/host/desktop/desktop_test.c` `test_resize_protocol`: flag 2 of a resize proposal is now
  `DESK_CONFIGURE_MAXIMIZED` (accepted); COMMITTED together with MAXIMIZED and unknown bits stay rejected.

## Pre-existing failures (identical on the base tree)

Also failing identically on the base copy (same assertion lines): `test_animhw2` (the frozen-parent build of
`deskaccel_test.c`), `test_control_completion`, `test_control_system_tools`, `test_deskstall2`, `test_deskurgent`,
`test_emoji` (stale atlases), `test_gfxdemo_performance`, `test_iconaudit`, `test_interaction_benchmark`,
`test_memory_footprint`, `test_rescue_fsck` and `test_startup_disk` (checker output path), `test_system_icons`,
`test_wordpad` (its frames identical to the base's).

`tests/host/desktop/test_desktop.py` `AppCaseReplayTests.test_ciuknote_case_replay` (late-start model) and
`test_tasks_case_replay` (declared and late-start models) fail with the same counters on an untouched
`git archive HEAD` copy of 949537be1 as on this branch (the replay clock is simulated, so the runs are
deterministic); they are not caused by fx-resize.
