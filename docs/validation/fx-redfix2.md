# fx-redfix2: host suites red on the integration head

Scope: the six reported failures on `wt/beta-img53L` after the dosfromwin and threadprio merges.
No OS image, QEMU run or runner test was used. Each frame was looked at before any pin was kept.

## 1. Native layout census (`scripts/native_layout_inventory.py --check-classes`)

Cause: lines added since the last reclassification (display and Savage "desktop" comments, `startup`,
`command` locals in the Win16 host and kernel32 spawn code, `GetWindowsDirectoryA`/`GetSystemDirectoryA`
in the Win16 host, `C:\System\Win32\is5boot.exe`) had no entry; five entries described lines that were
edited or removed.

Decision, each hit read in context:
- "desktop", "command", "startup" used as plain words or C identifiers: `reference` SYSTEM, same reason as
  the existing lexical entries (not a physical location).
- `GetWindowsDirectoryA`/`GetSystemDirectoryA` in `sdk/win16/host`: `view` COMPAT_WINDOWS, PROFILE, as the
  existing Win16 export entries (the API resolves through the committed folder/OWNER bindings).
- `is5boot.exe` path (win16 host README and `main.c`): `move` WIN32, as the existing kernel `is5boot.h` entry.
- Stale fingerprints removed. Result: unclassified=0, stale=0 (move 2689, reference 12673, retain 314,
  view 976). No rule or gate relaxed. The file is written with the exact serializer of the existing
  format (byte-identical round trip checked before editing).

## 2. Win16 `test_protected_dos_files`

Cause: `dos_file_api_test.c` includes `dos/layoutfind_test.inc` and `dos/device_paths_test.inc`
(fx-dosquakeL), which need `nl_namespace_*`/`native_layout_bind`; the Win16 test linked its own unit list
without `fs/native_namespace.c` (the main DOS file-API runner already has it). Fix: add the unit.

## 3. `channel_donation_test.c`

Cause: `channel.c` calls `security_subject_ssh_profile` (SSH profile accounts channel rule); the harness stubs
the security API one by one. Fix: stub returning false (the fixture has no SSH session).
While running `test_kernel_latency` end to end two more harness drifts were found and fixed:
- `t23_vm_clock_test.c`, `t23_fullscreen_return_test.c`: `ciuki/abi.h` (now reachable through the production
  headers) defines `SEGV_MAPERR`, `ILL_ILLOPC`, `_SC_*` as macros, which break `<signal.h>`/`<unistd.h>` when
  those are included after it. System headers are included first and `-Wmacro-redefined` is silenced.
- `t23_fullscreen_return_test.c`: the sliced production `dosvm_fullscreen_checkpoint` now touches
  `v->ticks/clock_ms/parked_ms` and calls `dosvm_audio_suspend` (fx-duke3daudio); the fixture struct and a
  stub gained them.

## 4. `test_kernel32_search_and_spawn_exit_races` leak check

Cause (harness, not product): `proc_update_image_used` (fx-updateux) records the basename of every image the
Win32 loader opens in the caller's update-holder list until the process exits, by design. The first spawn of
`/console.exe` in the allocation-failure loop therefore adds one `kzalloc` block (`blk 39/38`, constant for all
later iterations; the failing call itself rolled back exactly: pages, objects and handles equal).
Fix: one warm-up spawn of `/console.exe` before the baselines are taken, so only a rollback leak moves them.
Verified by instrumenting the failure hook: the delta appeared only on the first iteration that got as far as the
loader open, and never grew.

## 5. `test_dialogs` (3 pixel pins and one USER style check)

Frames: `dialog-classic`, `controls-edit-focus` (640x480 and 800x600) and `mpr-map-masked` differed by one
1x13 pixel column, the text caret. Viewed side by side (pinned versus new): the pinned frames show the caret
of the focused edit, the new ones do not.
Cause: fx-caretblink made the Win32 caret draw only while its window is the foreground window with the
focus (`caret_active`), as Windows does. The frame harness composes a desktop but never made the top-most
captioned window foreground. Decision: harness. `frame()` now activates the top-most captioned window, as the
desktop does for its own frames; the pinned images and hashes are unchanged (the old frames were correct).

USER style check (`dialogs.inc:2722`): a `WS_POPUP|WS_BORDER` window carried `DESK_V3_NOICON`.
Cause: fx-orbz set NOICON on every window without `WS_SYSMENU`. NOICON is defined as "caption without
WS_SYSMENU" and the compositor ignores it for popups (no caption icon). Decision: product, `u32_style` sets it
only for captioned frames; popups carry only their exact frame, restoring the wire value the style tests pin.
The fx-orbz check (captioned window loses the icon without WS_SYSMENU) still holds.

## 6. `test_dosbox_ui.test_properties_frames`

Frame `program-hidden` differed by the caret in "Command line" (1x14). Rebuilt the harness from the parent of
fx-caretblink to reproduce the pinned digest, then compared: only the caret column differs.
Cause: `struct dosbox_window` now draws a caret only when `caret_focused && caret_on`; `dosbox_settings` arms
both when the sheet opens. The harness never did. Decision: harness arms them after `db_properties`
(`caret_focused=1`, `db_caret_restart`); all eleven pins unchanged.
