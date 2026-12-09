# fx-resize report: window contents follow a resize as on Windows 98

Directive `docs/directives/fx-resize.md`. Worktree `/home/peronslayer/Desktop/CiukiDEV/CiukiOS-wt-resize`, branch
`wt/resize`, base `wt/upd13t` 949537be1 (nothing committed; the diff is the working tree). Host evidence only: no
QEMU, no image build. Written 2026-12-09 to 2026-12-10 (timestamps from `date`). The validation record with the full inventory
and the sources is `docs/validation/fx-resize.md`; this report summarises it and adds the verification.

## Sources (primary)

- *The Windows Interface Guidelines for Software Design* (Microsoft Press, 1995), chapter 6 "Windows", "Size Grip":
  the grip goes at the far corner of a status bar when there is one, "Never display the size grip in both locations
  at the same time."
- Microsoft Learn: WM_SIZE, WM_SIZING, WM_GETMINMAXINFO, WM_WINDOWPOSCHANGING/CHANGED, WM_ENTERSIZEMOVE/EXITSIZEMOVE.
- Wine 10.0 (`build/external/wine-10.0`): `dlls/comctl32/status.c:253-255, 969-970` (no SBARS_SIZEGRIP while the
  parent is WS_MAXIMIZE); `dlls/win32u/window.c:3369, 3519, 3868` (WM_WINDOWPOSCHANGING, WM_NCCALCSIZE,
  WM_WINDOWPOSCHANGED in one `set_window_pos`); `dlls/win32u/defwnd.c:472-485, 503-508, 711-733` (min/max track
  clamp, WM_SIZE from WM_WINDOWPOSCHANGED, the size-move loop).
- *Windows 98 Resource Kit* (`build/rskt`): `wrkc11_1.htm` (Printers folder), `wrkc11_3.htm` (Fonts folder),
  `wrkc25_6.htm` (maximise does not cover the taskbar), `wrkc26_9.htm` (System Monitor bars), `wrkc27_2.htm`
  (Scheduled Tasks is a folder opened from My Computer: "Your tasks appear in the Scheduled Tasks window").

## Common layer (libdeskui and the desktop)

| Rule | Code | Windows 98 equivalent |
| --- | --- | --- |
| Anchors (existing), applied by `relayout` | `apps/libdeskui/widgets.c:262` (`du_resize` `:535`) | a WM_SIZE handler moving a control with an edge |
| Proportional edges in thousandths of the growth since `du_init`, rounded from the fixed reference (no drift over a drag) | `du_span` `:212`, `du_share` `:228`, `du_follow` `:247`, `du_anchor` `:255`, `span_offset` `:201`; fields `du_widget.span_set/span[4]` (`deskui.h:495`) | a WM_SIZE handler dividing the width between panes |
| Dialog-template pages anchored automatically: edge controls move/stretch, lists reaching the bottom take the height, bottom bands (≥ 48 px apart) and rows follow the bottom, group contents follow their box; `DU_AUTO_SCALE` keeps proportions across | `du_auto_anchor` `:392`, `auto_bottom_rows` `:343` | the same handler written per dialog |
| A page rebuilt after a resize is placed for the current size | `du_relayout` `:285` | — |
| Minimum track size | `du_window_open_resizable(..., min_w, min_h)` (existing) | WM_GETMINMAXINFO ptMinTrackSize |
| Size grip at the far corner of a bottom status bar of a sizable, not maximised window; none on the frame | `du_status_grip` `:1562`, `draw_grip` `:1571`; `apps/desktop/compositor.c:1558` (frame grip removed) | SBARS_SIZEGRIP; the Guidelines' "never both" |
| The maximised state reaches the program | `DESK_CONFIGURE_MAXIMIZED` (`apps/desktop/protocol.h:439`, flag 2 of a resize proposal), sent by `apps/desktop/client.c:1695`, validated by `protocol.c:1357-1358` (never with COMMITTED), stored by `apps/libdeskui/client.c:1326, 314, 291`; `du_ui.sizable` from `client.c:229` | SIZE_MAXIMIZED |
| Fixed windows have no sizing border or Maximize | existing (`desk_can_zoom`, `input.c` hit tests only for `resizable`), verified | dialog styles without WS_THICKFRAME |

## Inventory, before and after

Full table with the per-window layout rules: `docs/validation/fx-resize.md` "Inventory". Summary:

| Window | Before | After | Main change (file:line) |
| --- | --- | --- | --- |
| Files / Explorer / My Computer | resizable | unchanged, audited | — |
| Control Panel Home | resizable | unchanged, audited | — |
| Control Panel pages (33 audited) | resizable window, page content stranded top left | pages grow | `apps/control/app.c:3569-3576` (`du_auto_anchor` + `du_relayout`), System `:2849`, Display Settings `:3206`, `datetime.inc:411, 498`, `regional.inc:140`, `fonts.c:242, 384` |
| Printers | fixed 660x430 | resizable, min 660x430 | `apps/printers/main.c:36, 1571, 1623` |
| Mail and News | fixed 640x460 | resizable, min 640x400 | `apps/mail/mail_main.c:139`, `mail_view.c:260`, `mail.h` |
| Task Manager Performance page | fixed content | grows | `apps/tasks/view.c:125` |
| CiukNote Find/Replace bar | cut below ~522 px | fits to 440 px | `apps/ciuknote/app.c:188` |
| Solitaire, FreeCell, Hearts | fixed 600x384 | resizable, min 600x384; columns spread (extra shared by margins and gaps), hands at their edges, trick centred, clicks follow | `apps/games/solitaire_view.c:16-25`, `freecell_view.c:15-24`, `hearts_view.c:14-35`, `*_main.c` |
| Serial Terminal | fixed | resizable, min = default; terminal view grows (black, cells top left), status bottom | `apps/serial/serial_view.c:59, 136-142`, `serial_main.c:71` |
| Scheduled Tasks | fixed 640x380 | resizable folder (min 640x380); wizard/property/maintenance pages hosted in it follow; `--maintenance` stays fixed | `apps/systools/schedtask_ui.c:309-336` (`fit`), calls at `:356, 598, 798, 854, 1024`, banner `:1106`; `schedtask_main.c:114` |
| WordPad, Paint, Regedit, Help, Quick View, Imaging, Log Viewer, Briefcase, System Monitor, System Information, Music, Media Player, Terminal, CiukIDE | resizable | unchanged, audited (all pass) | — |
| Fixed dialogs (Calculator, Character Map, Date/Time, Volume, Sound Recorder, ScanDisk, MSConfig, Resource Meter, Welcome, Update, DCC, Dial-Up Server, Minesweeper, Hardware Report, Run, Shut Down, message boxes, Setup, Logon...) | fixed | unchanged (correct) | — |
| Win32 user32 | message order | per-step order checked | `tests/host/win32/user32/w32resize_test.inc` (`rz_full_drag`) |

## Tests added

- `tests/host/desktop/resize_audit.h`: the shared audit. Each window is built on real data and checked at its
  default, minimum, maximised (1018x685, the 1024x768 work area's client) and restored size: nothing cut, no
  overlapping controls, nothing stranded from the edge it hugged, the grip rule (shown only sizable and not
  maximised), the default layout restored pixel for pixel; optional per-window checks of what it paints.
- `tests/host/desktop/test_resize.py` with 24 cases (`resize_*_test.c`; `games` covers three windows, `layout` the toolkit itself): layout, tasks, ciuknote, wordpad, paint,
  regedit, music, mplayer, help, logview, quickview, viewer, briefcase, sysmon, sysinfo, ciukide, terminal,
  control (33 pages), printers (folder, Add Printer), files (Details with Italian names, My Computer), mail
  (account, three messages), games (Solitaire deal, FreeCell #1, Hearts pass, with card-on-table, overlap,
  margin-balance and hit-test checks), serial (a BBS session), schedtask (folder with three tasks, five wizard
  pages, three property tabs, Advanced, two Maintenance pages, three pages built while maximised and restored).
- Screenshots: `build/codex/resize-shots/<case>-<size>-<w>x<h>.png` (`CIUKI_RESIZE_SHOTS=<folder>`), one log per
  case. Every maximised frame of the changed windows was looked at; the defects found were fixed and re-checked
  (see the validation record).

## Pinned data changed

- `tests/host/desktop/transfers-goldens.json`: the eight Files transfer frames now show the size grip at the status
  bar's far corner (old/new diff confined to the 13x13 box at 747,507; note in `test_deskui.py`).
- The frame without a grip: `test_compositor_performance.py` GOLDENS (2 scenes), `interaction-goldens.json` (35
  frames), `v3-goldens.json` (10 frames), `start-orb-goldens.json` (24 frames). Each re-pin was preceded by a
  region review (this tree against the base copy, `build/codex/review/`): every difference an 11x11 box at a
  window's bottom right frame corner (24x21 in the `maximize-outline` animation frame). A note sits beside each pin.
- `tests/host/desktop/desktop_test.c` `test_resize_protocol`: flag 2 accepted as MAXIMIZED; COMMITTED|MAXIMIZED and
  bit 4 rejected.
- `tests/host/abi_layout_test.c`: `du_widget` +12 bytes (span_set, span[4] appended), `du_ui` +1216 (100 embedded
  widgets, every offset after them +1200; design_width, design_height, sizable, zoomed appended after
  dialog_only), `du_window` +8 (request_zoomed, old_zoomed appended after dialog_fallback_pending); new asserts
  for each field and constant (`DU_SPAN_FULL`, `DU_AXIS_*`, `DU_AUTO_*`, `DESK_CONFIGURE_MAXIMIZED`). No syscall or
  message number added; `src/kernel/include/ciuki/abi.h` unchanged.
- `docs/developer-api.md` regenerated (`python3 scripts/gen_api_reference.py`, exit 0).

## Verification

All runs: `nice -n 19 chrt --idle 0 ionice -c3 timeout 900 <command>` from the worktree root, one at a time, the
output capped to a file under `build/codex/runs/` (summaries: `runs/summary.txt`, `runs/q2`…`runs/q10/summary.txt`,
`runs/desk/summary.txt`). "Base" = the same command on an untouched `git archive HEAD` copy of 949537be1 in
`build/codex/base` (deleted at the end).

| Command | Exit | Notes |
| --- | --- | --- |
| `python3 -m unittest tests.host.desktop.test_resize` (24 cases) | 0 | "Ran 24 tests in 777 s, OK": the final run after the last change; each case also passed individually after its own last change |
| `python3 -m unittest tests.host.desktop.test_games.GamesTests.test_{solitaire,freecell,hearts,serial}` | 0, 0, 0, 0 | default renders pinned; unchanged |
| `python3 -m unittest tests.host.desktop.test_schedtask` | 0 | 19 pinned renders unchanged |
| `python3 -m unittest tests.host.desktop.test_ciuknote` | 0 | |
| `python3 -m unittest tests.host.desktop.test_tasks` / `test_mail.MailNewsTests.test_window` / `test_control_incremental` | 0 / 0 / 0 | |
| `python3 -m unittest tests.host.desktop.test_control_ui` | 0 | 2348 frames; after the Fonts offset fix (first run: 16 Fonts frames off, fixed) |
| `python3 -m unittest tests.host.win32.user32.test_user32` | 0 | the per-step message order (`rz_full_drag`) |
| `python3 -m unittest tests.host.desktop.test_window_model` / `test_taskbar` / `test_window_resize` | 0 / 0 / 0 | desktop lane set |
| `python3 -m unittest tests.host.desktop.test_desktop.DesktopTests.<each of 38>` | 0 (38/38) | the module as a whole exceeds 15 min; run per method |
| `python3 -m unittest tests.host.desktop.test_desktop.AppCaseReplayTests.test_{files,shell,shell_case_firmware_input_order,usb_shell,usb_shell_slow_poll_misses_start}_case_replay` | 0 | |
| `python3 -m unittest tests.host.desktop.test_desktop.AppCaseReplayTests.test_ciuknote_case_replay` | 1 | late-start model; base: 1, identical counters (simulated clock) |
| `python3 -m unittest tests.host.desktop.test_desktop.AppCaseReplayTests.test_tasks_case_replay` | 1 | declared and late-start; base: 1, identical |
| `python3 -m unittest tests.host.desktop.test_deskui.DeskuiTests.<each of 51>` | 0 (51/51) | module over 15 min; per method; `test_files_transfer_worker` after the re-pin |
| `python3 -m unittest tests.host.desktop.<module>` for every other `tests/host/desktop/test_*.py` (153 modules) | 0 for 139 | the 14 others: see below |
| `python3 -m unittest tests.host.desktop.test_compositor_performance` / `test_interaction` / `test_v3` / `test_start_orb` | 0 / 0 / 0 / 0 | after re-pinning the frame-grip corner (region review: base copy vs this tree, every difference an 11x11 grip box; 24x21 in one animation frame) |
| `test_animhw2`, `test_control_completion`, `test_control_system_tools`, `test_deskstall2`, `test_deskurgent`, `test_emoji`, `test_gfxdemo_performance`, `test_iconaudit`, `test_interaction_benchmark`, `test_memory_footprint`, `test_rescue_fsck`, `test_startup_disk`, `test_system_icons`, `test_wordpad` | 1 | base: 1 with the same assertion lines (pre-existing; environment: stale emoji atlases, checker path, frozen parent build) |
| the 52 suites outside `tests/host/desktop` that compile the changed sources (`l10n`, `security`, `net`, `netsurf`, printing, stock apps...) | 0 for 48 | `net.test_smb` (shipped shlwapi fixture missing), `security.test_logon_frames` ("build the desktop first"), `test_image_payloads` (checker path): environment; `test_desktop_gate`: base 1 with the same failures (a `clock_gettime` clock assertion in its harness) |
| `bash scripts/test/host_kernel_tests.sh --abi` | 0 | "abi layout: PASS (5467 target/native contract checks)", native -m32 |
| `python3 scripts/gen_api_reference.py` | 0 | `docs/developer-api.md` +94 lines, current |
| i686: `ciuki-cc -O2 -Wall -Wextra -Werror -Wframe-larger-than=4096 -I sdk/sysroot-overlay/include -I src/kernel/include -I apps/desktop -I apps/libdeskui -I apps/files -I sdk/win32/include -c <file>` | 0 for all 22 touched app/toolkit C files (the Control Panel's `datetime.inc` and `regional.inc` through `app.c`), each compiled after its last edit | list and results in `build/codex/i686.txt`; no warnings (empty logs). No kernel file touched |


## Decisions needed (owner or lead)

1. **Control Panel applet pages grow inside a resizable window.** On Windows 98 each applet is a fixed property
   sheet; CiukiOS shows the pages inside the resizable Control Panel window, so they now scale
   (`du_auto_anchor DU_AUTO_SCALE`). Alternative: make the window fixed while a page is shown.
2. **Scheduled Tasks wizard and property pages** are hosted in the resizable folder window (on Windows 98 they are
   fixed dialogs); they follow the window. Same alternative as 1.
3. **Network Neighborhood and Sharing** (`apps/netshare`) stays fixed as the Network property sheet, although its
   third tab browses the network as the (resizable) folder does.
4. **Find People** stays fixed: its Windows 98 resizability was not confirmed from a primary source.
5. **Disk Management** (`apps/systools/diskmgmt_main.c`) stays fixed (no Windows 98 counterpart).
6. **libdeskui ABI**: `struct du_widget`, `du_ui` and `du_window` grew (fields appended, recorded in
   `abi_layout_test.c`); programs built against the old header must be rebuilt (all native apps are built from this
   tree by the canonical build).
7. **Desktop protocol**: `DESK_CONFIGURE_MAXIMIZED` (flag 2 of the existing resize proposal) is a new value in an
   existing message; old clients that rejected unknown flags are the ones in this tree, updated.
8. **Mail audit exception**: the toolbar's "Addresses" button is excluded from the stranding rule (`ra_skip`), as
   Outlook Express packs its toolbar to the left.

## Remaining

- **Telnet** (`apps/serial/telnet_view.c`): resizable since before, not audited. Maximised, its 80 x 24 grid stays
  in the corner (the Serial fix does not transfer as is: its default window can be wider than the grid, so the
  pinned renders would change), and the 320x200 minimum cuts the grid where Windows 98 would show scroll bars.
  Windows 98 Telnet's maximum track size needs a source first.
- **Clipboard Viewer, Graphics Demo**: resizable, not audited.
- **Dial-Up Networking, Find: Computer** (`apps/files/network_objects.inc`): fixed; Find becomes resizable on
  Windows 98 once results show.
- **Fonts opened directly** (`control --fonts`) stays fixed; reached from Home it grows.
- **CiukiGram**: a private Win32 payload, not a native window; its reflow is its own WM_SIZE (Win32 order verified).
- The Control Panel resize fixture has no font store, so the maximised Fonts page is audited with an empty list
  (the layout rules are covered; the real fonts are covered at the default size by `test_control_ui`).
- Mail's list selection highlight looked absent in the audit frames (seen before the change; not investigated).
- The status bar grip has low contrast on the default theme (drawn as Wine's DFCS_SCROLLSIZEGRIP ridges).
- `AppCaseReplayTests.test_ciuknote_case_replay` (late-start) and `test_tasks_case_replay` fail identically on the
  untouched base tree (pre-existing; not caused by this change).
