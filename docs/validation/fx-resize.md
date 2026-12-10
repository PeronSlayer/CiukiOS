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
    (the size-move loop's track limits);
  - round 2: `dlls/comctl32/status.c:967-988` (`STATUSBAR_WMNCHitTest` answers HTBOTTOMRIGHT for the status bar's
    last `SM_CXVSCROLL` pixels while the parent is not maximised: the whole grip sizes the window);
    `dlls/win32u/window.c:4492` (`window_min_maximize` sets SWP_STATECHANGED when the window becomes maximised) and
    `dlls/win32u/defwnd.c:499` (`handle_window_pos_changed` sends WM_SIZE when the client size changed *or*
    SWP_STATECHANGED is set: a maximise that keeps the size still sends SIZE_MAXIMIZED).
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
| Size grip at the right end of a bottom status bar of a sizable, not maximised window; none on the frame | `du_status_grip`, `draw_grip` (Wine DFCS_SCROLLSIZEGRIP, three ridges at 12, 8, 4 px); `apps/desktop/compositor.c` window_draw draws no frame grip; round 2: the frame corner that sizes the window covers the whole grip, `DESK_BORDER + DESK_CLIENT_GRIP` (16 px, `apps/desktop/input.c desk_resize_hit`) | SBARS_SIZEGRIP; the Guidelines' "never both"; Wine `STATUSBAR_WMNCHitTest` (HTBOTTOMRIGHT across the grip) |
| Maximised state reaches the program (to hide the grip) | `DESK_CONFIGURE_MAXIMIZED` (flag 2 of a resize proposal, `apps/desktop/protocol.h`), sent by `apps/desktop/client.c configure`, accepted by `protocol.c desk_parse`, stored by `apps/libdeskui/client.c`; round 2: the desktop's send queue treats only `DESK_CONFIGURE_COMMITTED` as a commit (`configure_is_commit`), and a maximise or restore that leaves the frame unchanged still sends a proposal with the new state (`desk_zoom`) | SIZE_MAXIMIZED / SIZE_RESTORED of WM_SIZE, also with SWP_STATECHANGED alone |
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
| Control Panel pages (32 applet pages in the same window) | applet property sheets (fixed) | resizable window; pages kept their content at the top left (most controls had no rule) | pages grow: `du_auto_anchor(DU_AUTO_SCALE)` on the sheet's tab frame, lists fill, bottom bands and rows follow the bottom, painted pictures keep their labels beside them (System, Display Settings), the Date/Time clock and the Fonts preview follow their controls | see the decision below | `control` (Home and 32 applet pages: 33 cases) |
| Fonts page | Fonts folder | resizable when reached from Home; list fixed at 66 px | the font list fills, the preview stays under it, the buttons keep the top left; round 2: the preview is placed from the list's own box, also when Control Panel opens at a remembered size | list fills | `control-fonts`, `control-fonts-remembered` (opens at 800x600) |
| Printers (`apps/printers`) | Printers folder | fixed 660x430 | resizable, minimum 660x430 | printer list stretches, queue fills, job buttons and status follow the bottom, Properties keeps the corner; Add Printer fields stretch | `printers` (folder; Add Printer page) |
| Mail and News (`apps/mail`) | Outlook Express | fixed 640x460 | resizable, minimum 640x400 | folder pane keeps its width, list keeps its height, preview fills, toolbar packed left, status spans with grip; round 2: the HTML view follows the pane past 1024 px | `mail` (`mail-inbox`: three messages, one shown; `mail-html-1280`: an HTML view maximised on a 1280x1024 display) |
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
- `NOTEPAD.EXE` and `WRITE.EXE` are the fx-stockapps launchers (7ae45afbf, 2026-12-02, `config/stockapps.json`):
  they start the native CiukNote and WordPad, so these accessories reflow as the native `ciuknote` and `wordpad`
  cases show; no Wine-derived accessory is involved. fx-resize only verified this; it changes no launcher,
  association or printing code.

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
- `tests/host/abi_layout_test.c`: `du_widget` +12 bytes (`span_set`, `span[4]` appended), `du_ui` +1216 (100
  embedded widgets, every offset after them +1200; `design_width`, `design_height`, `sizable`, `zoomed` appended
  after `dialog_only`), `du_window` +8 (`request_zoomed`, `old_zoomed` appended after `dialog_fallback_pending`); new
  asserts for each field and constant (`DU_SPAN_FULL`, `DU_AXIS_*`, `DU_AUTO_*`, `DESK_CONFIGURE_MAXIMIZED`). No
  syscall or message number added; `src/kernel/include/ciuki/abi.h` unchanged. `docs/developer-api.md` regenerated
  (`python3 scripts/gen_api_reference.py`).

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

## Round 1 verification (commit ead87c77c)

Merged from the round 1 report (formerly `docs/validation/fx-resize-report.md`). All runs:
`nice -n 19 chrt --idle 0 ionice -c3 timeout 900 <command>` from the worktree root, one at a time. "Base" is the
same command on an untouched `git archive` copy of 949537be1.

Tests added: `tests/host/desktop/resize_audit.h` (the shared audit) and `tests/host/desktop/test_resize.py` with 24
cases (`resize_*_test.c`; `games` covers three windows, `layout` the toolkit itself): layout, tasks, ciuknote,
wordpad, paint, regedit, music, mplayer, help, logview, quickview, viewer, briefcase, sysmon, sysinfo, ciukide,
terminal, control (Home and 32 applet pages), printers (folder, Add Printer), files (Details with Italian names, My
Computer), mail (account, three messages), games (Solitaire deal, FreeCell #1, Hearts pass, with card-on-table,
overlap, margin-balance and hit-test checks), serial (a BBS session), schedtask (folder with three tasks, five
wizard pages, three property tabs, Advanced, two Maintenance pages, three pages built while maximised and restored).

| Command | Exit | Notes |
| --- | --- | --- |
| `python3 -m unittest tests.host.desktop.test_resize` (24 cases) | 0 | 777 s |
| `tests.host.desktop.test_games.GamesTests.test_{solitaire,freecell,hearts,serial}` | 0 | default renders pinned, unchanged |
| `tests.host.desktop.test_schedtask`, `test_ciuknote`, `test_tasks`, `test_mail.MailNewsTests.test_window`, `test_control_incremental` | 0 | |
| `tests.host.desktop.test_control_ui` | 0 | 2348 frames (a first Fonts offset change was caught and fixed) |
| `tests.host.win32.user32.test_user32` | 0 | the per-step message order (`rz_full_drag`) |
| `tests.host.desktop.test_window_model`, `test_taskbar`, `test_window_resize` | 0 | desktop lane set |
| `tests.host.desktop.test_desktop.DesktopTests.<each of 38>` | 0 | run per method (the module exceeds 15 min) |
| `test_desktop.AppCaseReplayTests` files, shell, shell firmware order, usb shell, usb slow poll | 0 | |
| `test_desktop.AppCaseReplayTests.test_ciuknote_case_replay`, `test_tasks_case_replay` | 1 | base: 1 with identical counters |
| `tests.host.desktop.test_deskui.DeskuiTests.<each of 51>` | 0 | per method |
| every other `tests/host/desktop/test_*.py` (153 modules) | 0 for 139 | the 14 listed under "Pre-existing failures" fail identically on the base |
| `test_compositor_performance`, `test_interaction`, `test_v3`, `test_start_orb` | 0 | after the reviewed re-pins |
| the 52 suites outside `tests/host/desktop` that compile the changed sources | 0 for 48 | `net.test_smb`, `security.test_logon_frames`, `test_image_payloads`: environment; `test_desktop_gate`: base 1, same failures |
| `bash scripts/test/host_kernel_tests.sh --abi` | 0 | 5467 checks |
| `python3 scripts/gen_api_reference.py` | 0 | |
| i686 `ciuki-cc -O2 -Wall -Wextra -Werror -Wframe-larger-than=4096 ...` on the 22 touched app and toolkit C files | 0 | |

## Decisions needed (owner or lead)

1. **Control Panel applet pages grow inside a resizable window.** On Windows 98 each applet is a fixed property
   sheet; CiukiOS shows the pages inside the resizable Control Panel window, so they now scale
   (`du_auto_anchor DU_AUTO_SCALE`). Alternative: make the window fixed while an applet page is shown. The review
   asks the lead to put this to the owner.
2. **Scheduled Tasks wizard and property pages** are hosted in the resizable folder window (on Windows 98 they are
   fixed dialogs); they follow the window. Same alternative as 1.
3. **Network Neighborhood and Sharing** (`apps/netshare`) stays fixed as the Network property sheet, although its
   third tab browses the network as the resizable folder does.
4. **Find People** stays fixed: its Windows 98 resizability was not confirmed from a primary source.
5. **Disk Management** (`apps/systools/diskmgmt_main.c`) stays fixed (no Windows 98 counterpart).
6. **libdeskui ABI**: `du_widget`, `du_ui` and `du_window` grew (fields appended); every native program is rebuilt
   from this tree by the canonical build.
7. **Desktop protocol**: `DESK_CONFIGURE_MAXIMIZED` is flag 2 of the existing resize proposal.
8. **Mail audit exception**: the toolbar's "Addresses" button is excluded from the stranding rule (`ra_skip`), as
   Outlook Express packs its toolbar to the left.
9. Round 2: **the embedded NetSurf view's size limit** (HTML Help, Mail) is raised from 1024x768 to the desktop's
   surface limit (2048 per side, `CIUKI_SURFACE_DIMENSION_MAX`); the standalone browser window keeps 1024x768.

## Remaining

- **Telnet** (`apps/serial/telnet_view.c`): resizable, not audited; maximised, its 80 x 24 grid stays in the corner,
  and the 320x200 minimum cuts the grid where Windows 98 would show scroll bars. Windows 98 Telnet's maximum track
  size needs a source first.
- **Clipboard Viewer, Graphics Demo**: resizable, not audited.
- **Dial-Up Networking, Find: Computer** (`apps/files/network_objects.inc`): fixed; Find becomes resizable on
  Windows 98 once results show.
- **Fonts opened directly** (`control --fonts`) stays fixed; reached from Home it grows.
- **NetSurf** (the standalone browser window) keeps its 1024x768 limit (`sdk/netsurf/port/surface.c allocate`,
  `nsfb_surface.c geometry`): maximised on a display larger than 1024x768 it does not fill the work area. HTML Help
  (`sdk/win32/help/help_browser.c:444`) still asks its embedded view for at most 1024x768.
- **CiukiGram**: a private Win32 payload, not a native window; its reflow is its own WM_SIZE.
- The Control Panel fixture has no font store: the maximised Fonts page is audited with an empty list.
- libdeskui nits from the review (F7): `du_auto_anchor`'s `DU_AUTO_CLIENT` mode (function-static widget, id 0
  collision, current-canvas reference; no caller), widgets hidden at `du_auto_anchor` time get no rule (latent: pages
  rebuild on visibility changes), dead `dx`/`dy` in `du_resize`. Not changed in round 2 (not in the lead's list).

## Round 2 (review fixes, 2026-12-10)

The lead's round 2 list (`docs/directives/fx-resize.md`, "Round 2") against the review below. Each new host check
fails on the parent ead87c77c (its sources with only the new tests copied in) and passes on this tree.

| Finding | Fix | Test | Parent ead87c77c |
| --- | --- | --- | --- |
| F1: a maximised proposal (flag `DESK_CONFIGURE_MAXIMIZED`, 2) was taken for a commit acknowledgement by the send queue | `apps/desktop/client.c:1543` `configure_is_commit` tests `DESK_CONFIGURE_COMMITTED`; used by `owned_queue` (`:1556`), the overflow paths (`:1631`, `:1640`), the backpressure path (`:1677`) and the normal path (`:1687`); coalescing (`:1650`, `:1653`) merges any proposal that is not a commit, maximised or not | `tests/host/desktop/desktop_test.c:507` scenario A (maximise with the 64-message queue full: one maximised proposal at the new serial, no commit) and B (a commit acknowledgement pending under backpressure, then a maximise: the acknowledgement for its serial is still sent, then the proposal) | A: `proposals=0 maximised=0 acks=0 wrong commits=1` and `configure_pending` unset; B: `acks=0` (the acknowledgement lost) |
| F2: the Fonts preview was placed from `canvas.height - design_height`, wrong when Control Panel opens at a remembered size | `apps/control/fonts.c:386` `cp_fonts_preview_area` places the status line and the preview 6 px below the font list's own box (it follows the client area's growth, `DU_SPAN_FULL`); paint and both invalidations use it | `tests/host/desktop/resize_control_test.c` `fonts_check` (renders the page without and with the Fonts paint; the changed pixels must lie below the list and meet no control) on `control-fonts` and the new `control-fonts-remembered` (opens at 800x600, then minimum, maximised, restored) | `preview {24,235,751,115} painted over the font list {24,145,752,230}` at 800x600, the same maximised |
| F3: Mail's HTML view capped at 1024x768 left the right of a pane wider than 1024 px unpainted and resent the size on every layout | `apps/mail/mail_html.c:119` `mail_html_limit` clamps to `CIUKI_SURFACE_DIMENSION_MAX` (2048), the embedded NetSurf limit `CIUKI_HELP_VIEW_MAX` (`sdk/netsurf/port/help_embed.h:14`, used by `help_embed.c:41`, `surface.c:48`, `nsfb_surface.c:369`); `mail_html_resize` sends nothing when the clamped size is unchanged (`mail_html.c:205`); `mail_view.c:240` compares clamped sizes; `html_paint` (`mail_view.c:1405`) fills the part of the pane the view's surface does not yet cover with the view's background | `tests/host/desktop/resize_mail_test.c` `mail-html-1280`: Mail maximised on a 1280x1024 display (client 1274x941, pane 1104x653) with a view whose last surface is 1024 wide | `view asked for 1024x653, pane 1104x653`; `1 size request(s) on an unchanged layout`; `pixel 1194,266 right of the view is not its background` |
| F4: `native_layout_inventory --check-classes` failed | `config/native-layout-classes.json` refreshed (reference hits for the new comment and code lines, the stale `mail_main.c` fingerprint replaced, the three older hits from 0277acd85 and a25367630 classified) | `python3 scripts/native_layout_inventory.py --check-classes` (unclassified 0, stale 0); `tests.host.test_native_layout_inventory` | exit 1 (the review's `inventory.err`) |
| F5: only the frame's 12 px corner sized the window, not the grip's outer ridge | `apps/desktop/input.c:680` the corner is `DESK_BORDER + DESK_CLIENT_GRIP` (16 px; `DESK_CLIENT_GRIP` 13 = libdeskui `DU_GRIP`, `apps/desktop/desktop.h:79`), as Wine's `STATUSBAR_WMNCHitTest` answers HTBOTTOMRIGHT across the grip | `desktop_test.c:466` (16 px from the corner sizes, 17 px is client area) | `desk_resize_hit(c,f.x+f.w-16,f.y+f.h-16)==10` fails |
| F6: maximise or restore that left the frame unchanged sent no proposal, so the program never learned the state | `apps/desktop/client.c:3095` `desk_zoom` bumps the resize serial and proposes the same size with the new state when the frame did not change (Wine 10.0 `window.c:4492` SWP_STATECHANGED, `defwnd.c:499` WM_SIZE for it) | `desktop_test.c:545` (a window sized to the work area, maximised then restored: one proposal each, flag MAXIMIZED then 0) | the serial is not bumped (assertion at line 554 of the parent copy) |
| F8: documentation | the round 1 copy `docs/validation/fx-resize-report.md` is merged into this record ("Round 1 verification") and removed; the NOTEPAD.EXE/WRITE.EXE paragraph ("Win32 programs") states they are the fx-stockapps launchers (7ae45afbf) that fx-resize only verified; the control count is "Home and 32 applet pages" | — | — |

Round 2 verification, all runs `nice -n 19 [chrt --idle 0 ionice -c3] timeout 900 <command>` from the worktree root,
one at a time. "Parent" is the same command on a `git archive ead87c77c` copy with only the new tests copied in
(the F1 and F6 counters there come from the same copy with the earlier failing assertions disabled one at a time).

| Command | Exit | Parent | Notes |
| --- | --- | --- | --- |
| `python3 -m unittest tests.host.desktop.test_desktop.DesktopTests.test_resize_window_manager` | 0 | 1 | F5 first; then F1 A, F1 B, F6 as in the table above |
| `RESIZE_CONTROL_PAGE=control-fonts-remembered python3 -m unittest tests.host.desktop.test_resize.ResizeTests.test_control` | 0 | 1 | F2: 3 failures (default, maximised, restored) |
| `python3 -m unittest tests.host.desktop.test_resize.ResizeTests.test_mail` | 0 | 1 | F3: 3 failures at 1274x941 |
| `python3 scripts/native_layout_inventory.py --check-classes` | 0 | 1 | F4: unclassified 0, stale 0 |
| `python3 -m unittest tests.host.test_native_layout_inventory` | 0 | | 11 tests |
| `python3 -m unittest tests.host.desktop.test_resize.ResizeTests.<each of 24>` | 0 (24/24) | | every case after the last change |
| `tests.host.desktop.test_desktop.DesktopTests.test_native_production_model` | 0 | | the whole `desktop_test.c` model |
| `tests.host.desktop.test_window_resize`, `test_window_model`, `test_taskbar`, `test_interaction`, `test_v3`, `test_compositor_performance` | 0 each | | pinned frames unchanged (the 16 px corner changes hit testing only) |
| `tests.host.desktop.test_control_ui`, `test_control_incremental` | 0, 0 | | the Fonts preview at the default size unchanged |
| `tests.host.desktop.test_mail` | 0 | | after re-pinning `mail-html-blocked` (below); one earlier run aborted in the fake IMAP server's `out()` send (`mail_test.c:31`), not reproduced in the three other runs on this tree |
| `tests.host.netsurf.test_surface`; `test_netgaps.NetworkGapsTests.test_browser_pac_failover_and_offline_restart` | 0; 0 | | the embedded limit in `surface.c`, `nsfb_surface.c`, `help_embed.c` (host browser relinked) |
| `bash scripts/test/host_kernel_tests.sh --abi`; `python3 scripts/gen_api_reference.py --check` | 0; 0 | | 5467 checks; no ABI header or public SDK header changed in round 2, no syscall or message number added |
| i686 `ciuki-cc -O2 -Wall -Wextra -Werror -Wframe-larger-than=4096 ...` on `apps/control/fonts.c`, `apps/desktop/{client,compositor,input}.c`, `apps/libdeskui/widgets.c`, `apps/mail/{mail_html,mail_view}.c`, `sdk/netsurf/port/{help_embed,surface,nsfb_surface}.c` (the NetSurf units with the cached `netsurf-target` include tree; `nsfb_surface.c` from a staged copy as `test_surface.py` does) | 0 for all 10 | | no kernel file touched |

Pinned frame changed in round 2: `tests/host/desktop/test_mail.py` `mail-html-blocked.xrgb`. The scripted view's
surface (200 px wide) is smaller than the HTML pane; the uncovered part was the window face colour (220,228,236)
and is now the view's background (`DU_WINDOW`): 46500 pixels in the box 170,288-640,438, reviewed frame by frame
against the parent's.

The new `tests.host.desktop.test_desktop.DesktopTests.test_resize_window_manager` runs `desktop_test.c`'s
`test_resize` alone (`DESKTOP_TEST_ONLY=resize`, about 1 minute) so these cases need not wait for the whole model.
Not changed in round 2: F7 (libdeskui nits, under "Remaining") and the `dev_diary/` entry the review asks for (the
lead's: implementers do not edit the diary).

## Review

The independent review of ead87c77c (`build/codex/resizerev-review.md` in the worktree, verbatim below with its
headings demoted). Its probe sources and logs (`build/codex/resizerev/`) were the reviewer's local scratch. Every
finding the lead listed for round 2 (F1 to F6, F8) is fixed as recorded in "Round 2" above; F7 is listed under
"Remaining".

### Review of ead87c77c (fx-resize), branch wt/resize

Reviewer: independent Claude session, read-only, 2026-12-10. No QEMU, no image build, no tracked file edited.
Scratch: `build/codex/resizerev/` (probe sources, logs).

**Verdict: SHIP WITH FIXES.** Fix F1, F2 and F4 before merging; F3 should be fixed or bounded. F1 is a crash-class
regression this commit introduces (a program loses its desktop connection when it is maximised under load). The
fix is mechanical. The rest of the change is careful work: the layout arithmetic, the ABI rows, the golden re-pins
and the Win32 order check all hold up.

#### Findings, by severity

##### F1 (important, CONFIRMED by probe): the desktop's send queue treats a MAXIMIZED proposal as COMMITTED

- **Where:** `apps/desktop/client.c:1547, 1622, 1631, 1641, 1644, 1668, 1678`. Each of these decides "committed"
  with `desk_get32(m->data+16)` being nonzero. Since `client.c:1695` now puts `DESK_CONFIGURE_MAXIMIZED` (2) in
  that field on a proposal, every maximised proposal is classified as a commit acknowledgement.
- **Scenario A (`build/codex/resizerev/desktop_probe.c`, `PROBE=1`):**
  - A resizable libdeskui window's 64-slot ring is full when the user maximises it. Example: a busy program with
    the pointer moving over it; until the ring is full, every motion is a separate message.
  - `desk_zoom` → `configure(...,0)` takes the full-ring branch and sets `commit_pending=1`, not
    `configure_pending`.
  - When the ring drains, `desk_flush` (`:1854`) sends `CONFIGURE 320x240 serial=0 flags=COMMITTED`. Probe output:
    `proposals=0 commits=1`.
  - libdeskui `client.c:1318` rejects a COMMITTED message while no swap is in flight (`!w->swap_sent`) →
    `protocol_error` → `connection_lost` (`w->closed=1`). The program's window closes and any unsaved document
    is lost.
- **Scenario B (probe, `PROBEB=1`):**
  - A commit acknowledgement is left pending under backpressure (`commit_pending=1`). A slot opens and the user
    maximises.
  - The normal path at `:1678` clears `commit_pending` because the MAXIMIZED proposal looks like a commit. The ack
    for serial 1 is never sent (`commits for serial 1 = 0`).
  - libdeskui keeps `swap_sent=1`, so `replacement()` (`client.c:296`) never runs again. The window stays at its
    old surface size inside a maximised frame and can never resize until it is closed.
- **Also:** `:1641/1644` no longer coalesce maximised proposals with other unsent proposals. The `:1622` overflow
  path clears the wrong pending flag.
- **Fix:**
  - Test `desk_get32(m->data+16) & DESK_CONFIGURE_COMMITTED` at all seven sites.
  - Coalesce on `!(flags & DESK_CONFIGURE_COMMITTED)`.
  - Add both probe cases to `desktop_test.c` `test_resize`, beside the existing "Backpressure remembers a commit
    and the latest proposal separately" block, with the window zoomed.
  - The existing backpressure test only uses unzoomed proposals, which is why it did not catch this.

##### F2 (important, CONFIRMED by probe): the Fonts preview is drawn over the font list when Control Panel opens at its remembered size

- **Where:** `apps/control/fonts.c:386`, `int grown = a->ui->canvas.height - a->ui->design_height;`.
- **Why it breaks:** `design_height` is the `du_init` height. Control Panel opens at `panel_size()`, the size
  saved by `remember_size()` (`apps/control/main.c:2174-2177`), not at `CP_HEIGHT`. But `build()` lays every page
  out for `CP_WIDTH x CP_HEIGHT` and relays it with `du_relayout(u, CP_WIDTH, CP_HEIGHT)` (`app.c:3576`). The list
  grows by `canvas.height - CP_HEIGHT` while the preview moves by `canvas.height - design_height`.
- **Scenario (`build/codex/resizerev/fonts_probe.c`, run with `run_fonts_probe.py`):**
  - The user resized Control Panel to 800x600 in an earlier session, then opens Home → Fonts.
  - The list is {24,145,752,230} (bottom 375). The status line is drawn at y=236 and the preview well at 258,
    inside the list. Pixel (400,258) is the well's colour.
  - The paint callback runs after the widgets (`widgets.c:2350`), so the preview overwrites list rows.
  - Opening at the default size and resizing in-session places them correctly (y=400, well 422). That is the
    only path `resize_control_test.c` covers.
- **Fix:** `int grown = a->ui->canvas.height - CP_HEIGHT;`, since pages are always built for `CP_HEIGHT`. Add an
  audit case that calls `du_init` at a non-default size (for example 800x600) before `cp_attach`.

##### F3 (medium, by code reading): maximised Mail wider than about 1194 px leaves the HTML preview unpainted at the right and resends a resize on every layout

- **Where:** `apps/mail/mail_html.c:201` caps the helper at 1024x768. `mail_html_paint` (`:355`) copies at most
  `geometry.width` columns. `mail_view.c:240` compares the uncapped box width with the capped `h->width`, so they
  never match.
- **Scenario:**
  - At 1280x1024 the maximised client is 1274 wide and the preview pane is 1274-168-2 = 1104 px.
  - An HTML message shows 1024 px of content and an 80 px strip the helper never paints.
  - Every `layout()` (now each `du_resize` step through `resize_layout`, plus mode changes) sends another
    `mail_html_resize` to the helper.
  - This is new: Mail was fixed at 640x460 before this commit. The audit's maximised size (1018x685, the
    1024x768 work area) cannot show it. 1280x1024 is a common display on the 2002 desktop baseline.
- **Fix:**
  - Compare against the capped size in `mail_view.c:240`.
  - Either fill the uncovered part of `MV_HTML` with `DU_WINDOW` in `html_paint`, or lift the cap to the largest
    supported mode.
  - Audit Mail at a 1280x1024 work area.

##### F4 (medium, CONFIRMED): enforced host check `native_layout_inventory --check-classes` fails on lines this commit added

- **Result:**
  - `python3 scripts/native_layout_inventory.py --check-classes` exits 1 (`build/codex/resizerev/inventory.err`).
  - 8 unclassified hits and 1 stale fingerprint come from ead87c77c: `apps/control/fonts.c:244`,
    `apps/control/regional.inc:140`, `apps/libdeskui/deskui.h:905,907`, `apps/libdeskui/widgets.c:466,1560`,
    `apps/mail/mail_main.c:141` (and its stale `db29255ba80a`), `apps/desktop/protocol.h:437`.
  - Three hits are older (`config/cd-components.json:102,103` from 0277acd85, `apps/w32srv/hardware.inc:68` from
    a25367630).
- **Impact:** `tests/host/test_native_layout_inventory.py` (`test_cli_reproducible_from_another_directory`) and
  `scripts/test/host_kernel_tests.sh` group `native_layout` run this check. The report's verification table does
  not list it.
- **Fix:** refresh `config/native-layout-classes.json` (all are `reference` comment/code hits) as the lead did
  after the upd13t merges.

##### F5 (low): the grip's outer ridge does not size the window

- **Where:** `apps/desktop/input.c:675` sizes only from the frame's 12 px corner, which is 9 px of client area.
  The grip box is 13 px (`widgets.c` `DU_GRIP`).
- **Scenario:** a press on the outermost ridge (client offsets 9 to 12 from the corner) goes to the status bar,
  and the cursor stays an arrow there. Wine's `STATUSBAR_WMNCHitTest` (`comctl32/status.c:966-985`) returns
  `HTBOTTOMRIGHT` for the whole `SM_CXVSCROLL` width.
- **Fix:** widen the corner test to `DESK_BORDER + 13` (16 px, Windows' grip width), or forward a press inside
  `du_status_grip` to the desktop as a size-move start.

##### F6 (low): the maximised state is not delivered when maximise or restore leaves the frame unchanged

- **Where:** `desk_zoom` flips `c->zoomed` (`client.c:3085`), but `desk_resize` returns early when the limited
  frame equals the current one (`:1929`), so no proposal carries the new flag.
- **Scenario:** a window the user sized exactly to the work area, or one whose maximum track size clamps the
  maximised frame to its current size. It shows the grip while maximised (or hides it after restore). Windows
  still sends WM_SIZE with SIZE_MAXIMIZED or SIZE_RESTORED in this case.
- **Fix:** in `desk_zoom`, when the frame is unchanged, bump `resize_serial` and call `configure(d,i,0)` anyway.

##### F7 (nits, libdeskui)

- `du_auto_anchor` (`widgets.c:444`) uses a function-static `struct du_widget client` (2.6 KB), so it is not
  reentrant. `DU_AUTO_CLIENT` (0) collides with a real widget id 0. That mode also takes the current canvas,
  which is wrong for pages built in design coordinates (as Control Panel's are). It has no caller today; drop it
  or pass the design size.
- Widgets hidden when `du_auto_anchor` runs get no rule (`:458`). If a page later shows them without rebuilding,
  they stay at the built place while their neighbours scaled. Control Panel pages rebuild on visibility changes
  today (`game_properties.inc:290-291`), so this is latent.
- `du_resize` keeps dead `dx`/`dy` with `(void)` casts (`widgets.c:587, 602`).

##### F8 (process and documentation)

- No `dev_diary/` entry for an owner decision that grows the libdeskui ABI and adds a protocol flag. AGENTS.md
  requires one, in Italian. `docs/directives/fx-resize.md` is still untracked (`git status`).
- `docs/validation/fx-resize-report.md` is a verbatim copy of the scratch report. It says "nothing committed; the
  diff is the working tree", and cites the worktree path and `build/codex/...` artifacts that will be deleted.
  Keep `docs/validation/fx-resize.md` as the record and drop or trim the copy.
- The commit message says "NOTEPAD.EXE and WRITE.EXE start CiukNote and WordPad". That is pre-existing
  fx-stockapps behaviour (7ae45afbf, `config/stockapps.json`) that this commit only verified. No stub,
  association or printing code is touched (item 5 below).
- "33 Control Panel pages" counts Home: the audit has 33 entries including `control-home`, i.e. 32 applet pages.

##### Decision to escalate (not a defect)

Control Panel applet pages and the Scheduled Tasks property pages now scale (`du_auto_anchor DU_AUTO_SCALE`). The
directive's Windows 98 model says property sheets are fixed. The implementer lists this as decisions 1 and 2. Per
AGENTS.md, the lead should put the alternative to the owner (a fixed window while an applet page is shown) rather
than pick one silently.

#### The six requested checks

1. **Layout layer: OK apart from F2 and F7.**
   - `span_offset` rounds each edge once from the `du_init` reference in 64-bit arithmetic, and `relayout` applies
     differences. A drag cannot drift, and minimum → maximum → restore is exact (unit test
     `resize_layout_test.c`, re-run: OK).
   - `du_share` gives monotonic lo ≤ hi.
   - `auto_pm` is clamped to [cl, cr] and ordered.
   - The cluster pass assigns one shared edge.
   - No negative sizes at or above the minimum track sizes. Every new resizable window's minimum equals its
     design size; Mail's `layout()` is absolute.
   - `du_auto_anchor` is O(n³) with n ≤ 64 (about 0.3 M simple steps) and runs only on page builds, never per
     configure.
   - Following WM_SIZE semantics is right for the Explorer-style windows. The property-sheet case is the
     escalation above.
2. **ABI: OK.**
   - `abi_layout_test` covers the new fields, sizes, extents and constants. `host_kernel_tests.sh --abi` re-run:
     PASS (5467 checks).
   - libdeskui is static. Every cached consumer re-keys on the change: `build_desktop.py` hashes `apps/libdeskui`;
     NetSurf hashes `apps/libdeskui`, `apps/desktop` and `apps/libprint`; logon and setup hash `libdeskui.a`;
     tcc hashes the desktop manifest and installs the headers into the target SDK. user32 and the Win32 shell
     compile only `v3.c` and `iconx.c`, fresh each build.
   - No other `deskui.h` copy exists in the tree.
   - `sizeof` uses (`regedit/app.c:561`, `dialog.c:1213`) are size-agnostic. No stale hard-coded 2656, 273052 or
     10108 outside the ABI test.
   - `gen_api_reference.py --check` re-run: exit 0.
3. **Grip, MAXIMIZED flag and Win32: OK apart from F1, F5 and F6.**
   - The grip follows Wine `DFCS_SCROLLSIZEGRIP` with theme colours (`DU_HILITE`/`DU_SHADOW`) in both control
     styles, sits in logical pixels (the surface handles DPI), and is hidden while maximised (comctl32
     `status.c:253`).
   - `discard_replacement` restores `old_zoomed` correctly.
   - The DOS box, demo and NetSurf ignore the configure flags.
   - Win32 order: `rz_full_drag` now asserts SIZING < WINDOWPOSCHANGING < GETMINMAXINFO < NCCALCSIZE <
     WINDOWPOSCHANGED < SIZE at each step. Existing checks cover GETMINMAXINFO before ENTERSIZEMOVE, EXITSIZEMOVE
     at release, and outline mode's EXITSIZEMOVE before its single WM_SIZE. This matches Wine 10.0 `defwnd.c` and
     `window.c`.
4. **Goldens: verified on samples.**
   - `v3-goldens.json`: all 10 changed entries. Each base PNG in `build/codex/review` hashes (as XRGB) to the old
     pin and each new PNG to the new pin. Every difference is exactly 12 pixels per window (the old frame grip's
     three ridges) inside an 11x11 box at 293,238 or 313,262.
   - `transfers-goldens.json`: all 8 entries match their old and new pins. The diff is 72 px confined to the 13x13
     box at 747,507 (the new status grip).
   - `interaction` `maximize-outline`: 118 px in the 24x21 box at 691,506, the scaled old ridges.
5. **NOTEPAD.EXE/WRITE.EXE: unchanged.** The commit touches no stub, `config/stockapps.json`, association or
   printing code. CiukNote changes only its Find/Replace bar layout. Only the commit-message wording is wrong (F8).
6. **Performance: no relayout storm.**
   - Per configure step: one O(n) `relayout` plus the app's own `layout` callback.
   - The compositor lost its per-frame grip loop.
   - `du_auto_anchor` runs only at page build.
   - Mail's per-step `mail_html_resize` is coalesced by the NetSurf helper (`sdk/netsurf/port/surface.c:593-596`
     keeps only the newest wanted size). The only extra traffic is F3's repeated resend past 1024 px.
   - The desktop already coalesces unsent proposals, and libdeskui builds one replacement per committed frame.

#### Commands run (nice -n 19, one at a time)

- Desktop model probe built from `desktop_test.c`'s recipe: `build/codex/resizerev/build.sh`, then `PROBE=1` and
  `PROBEB=1`. Results as quoted in F1.
- Control Panel Fonts probe through `test_resize.py`'s control recipe: `python3 build/codex/resizerev/run_fonts_probe.py`.
  Result as quoted in F2.
- `bash scripts/test/host_kernel_tests.sh --abi`: exit 0 (`build/codex/resizerev/abi.log`).
- `python3 -m unittest tests.host.desktop.test_resize.ResizeTests.test_layout`: OK (25 s).
- `python3 scripts/gen_api_reference.py --check`: exit 0.
- `python3 scripts/native_layout_inventory.py --check-classes`: exit 1 (F4).
- Golden verification: a scratch Python script that re-hashes the review PNGs as XRGB against the old and new
  pins and computes the diff boxes.
