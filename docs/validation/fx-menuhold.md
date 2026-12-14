# fx-menuhold: keys typed while the Start menu loads

Directive: `docs/directives/fx-menuhold.md` (in git history). Evidence: DOS calibration runs on beta-img10 (`43cc51c9`:
`759ddcbe`, `15cbee8e`, `5b6b6bad`, `7769f30e`, `8f3d3b24`, `f086675a`) and beta-img9 (`acc-t23`
`079d7832`, `1c42b8ae`, `b0443178`; passing `0004dd70`, `07a71eea`).

## Key sequence and cause

The harness (`scripts/test/dos_games.py`, `acceptance_case`) types, 1 s apart:
`menu-refresh` = Ctrl+Esc, P, (5 s), Esc, Esc; `launch` = Ctrl+Esc, P, G, Enter, T, Enter.
Host times in `759ddcbe/result.json`: 66.00, 67.01, 73.04, 73.31 | 73.58, 74.60, 75.62, 76.62, 77.64, 78.65.

1. Ctrl+Esc opens the Start menu; the open asks the `customize` worker for a new folder snapshot.
2. P arrives while the snapshot is pending: held (fx-verifyinput).
3. The snapshot lands; P is replayed and opens Programs. Building Programs sets `custom_refresh`
   (f2-95), and the fx-verifyinput predicate (`custom_snapshot_pending`: busy, pending, ready or
   `custom_refresh`) treated that second scan as pending too.
4. Esc, Esc arrive and are held behind it (`held=3`, `replayed=1`).
5. The launch step's Ctrl+Esc is handled by `desk_shell_key` before the menu branch, so it was never
   held: `toggle_start` closed the open Start menu out of order.
6. `desk_shell_menu_keys_service` found `levels==0` and discarded the two held Esc, writing
   `[desktop] menu snapshot ms=4720 held=3 replayed=1`.
7. P, G, Enter, T, Enter reached the desktop: icon type-ahead selected **Pictures** (P; "PG" and "PGT"
   match nothing within the 1 s type-ahead window) and each Enter opened it: two Files windows.

The host test reproduces the exact record and outcome on the unfixed code
(`held=3 replayed=1`, two `files` launches with the Pictures argument).

`ms=4720` is the time from the open to the Ctrl+Esc that closed the menu (7.58 s of host time; the
runs use `-icount shift=1,sleep=on`, so guest milliseconds run at about 0.62 of host time). Passing
runs end the same race the other way: the scan lands before the harness's Ctrl+Esc.

## C:\ "Cannot open the folder"

The Pictures icon (`icons_build`) points at `<profile Documents>/Pictures`. `pictures_exists` was set
to 1 for every profile at logon (`desktop.c`, G32, when the desktop's own `users_io.c` created
`Documents/Pictures`). Profiles now come from the accounts service, whose skeleton
(`apps/accounts/owner_kernel.c`) has `Documents` but no `Documents/Pictures`; the icon therefore
started Files on a missing folder. Files' first scan failed with ENOENT, the error box appeared and the
model kept its initial path `/` (`fm_init`) with no entries: an empty "C:\" that was never read.

## The 4.7 s snapshot

Each Start or folder menu open makes the `customize` worker rescan every Start-menu root (Start Menu,
Programs, the profile's Programs, Quick Launch, Links, Desktop, toolbars, Favorites). For each entry it
calls `stat`, resolves the own icon (`du_file_icon_resolve` reads the `.lnk` and may resolve the
target) and reads the `.lnk` again (`sh_shortcut_read`), then the `.order` files and the recent list.
Under icount TCG with three QEMUs that takes several guest seconds (the stall records show the shell
loop itself `wait=folder-service` for about 1.8 s with input pending). The serial log carries no
per-scan timing, so the split between queueing, scanning and publication could not be measured from
these runs; the record now carries `wait_ms`, `scan_ms` and `entries` (see below). Opening Programs used
to add a second full scan to the wait; that is removed.

## Windows 98 behaviour (sources)

- Microsoft, *Keyboard Input Overview*: the layout places each keystroke in the system message queue;
  the system removes them one at a time and posts them to the thread whose window has the keyboard
  focus, which receives all keyboard messages until the focus changes.
  https://learn.microsoft.com/en-us/windows/win32/inputdev/about-keyboard-input
- The same page, *Repeat Count*: under load key-downs are combined, not lost.
- Explorer builds the Start menu from the file system on the keystroke that opens it (fx-verifyinput
  sources: https://devblogs.microsoft.com/oldnewthing/20130605-00/?p=4163,
  https://devblogs.microsoft.com/oldnewthing/20130607-00/?p=4143).

Decision: type-ahead is serialised like the Windows 98 system queue. Keys apply in order to the menu
as it is shown when they apply; a key that closes or replaces the menu hands the following keys to
whatever then has the focus; nothing is dropped.

## Fix

- `apps/desktop/input.c`: `input()` keeps its statistics and calls `route_input()`, which offers every
  KEY and TEXT event to `desk_shell_typeahead()` before any shell shortcut; `desk_input_replay()`
  replays a held event through the same path. A RESYNC first delivers what is held.
- `apps/desktop/shell.c`: a key press into a menu whose snapshot is pending starts a hold; from then on
  every keyboard event (presses, releases, modifiers, text) is queued (128 deep) and replayed in
  order through `desk_input_replay`. The queue drains when the snapshot lands; past the 10 s bound, on
  overflow or on RESYNC it is delivered at once, never dropped. `desk_menu_open` no longer clears the
  queue. One record per open: `[desktop] menu snapshot ms held replayed passed capped wait_ms scan_ms
  entries` (`passed`: presses replayed after the menu closed, to the new focus).
- `apps/desktop/customize_runtime.inc`: generation rule. A Start or folder menu open requests
  generation N (`menu_gen`); the menu waits until a scan requested at or after its opening is published.
  A scan already running at the open no longer satisfies it, and the Programs refresh no longer extends
  the wait. The worker reports start/end times and entry count for the record.
- `apps/desktop/desktop.c`: the Pictures icon appears only when `<profile Documents>/Pictures` exists.
- `apps/files/app.c`: when the folder Files was started on cannot be read, the error stays and Files
  lists C:\ (Computer if C:\ fails too).

Other places that hold input: the gate FIFO in `desktop.c` (scripted input, held while a launched
program has no frame) keeps the whole stream and stops reading when full, so it never drops or
reorders; the Alt hold-back delivers the held Alt through `desk_route_key`; Win-chord releases are
swallowed by design. The pointer is not serialised with the keyboard: a click while keys are held acts
at once.

## Tests

- `tests/host/desktop/taskbar_custom_test.h` `fx_menuhold` (in `tests.host.desktop.test_taskbar`): the
  harness sequence with the snapshot pending throughout, the exact img10 signature with both predicates,
  held-or-not equivalence of a closing key followed by more keys, the generation rule, overflow and
  RESYNC delivery. `g20_type_ahead` counts presses (`snap_held`) and queued events (`held_count`).
- `tests/host/desktop/files_navigation_test.c` `missing_start_tests` (in
  `tests.host.desktop.test_deskui`): Files started on a missing folder shows the error and lists C:\.
