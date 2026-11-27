# fx-redfix4: host suites green on the integration branch

Lead glue directive (2026-11-19), branch `wt/redfix4` from `wt/beta-img53L` at `c6262a3e0`.
No QEMU, no image, no research-driven behaviour change: every item is either a defect fix or a
re-pin after comparing the old and the new frame and naming the deliberate change.

## Environment (not defects)

The lane worktree lacked the SDK, the icon inventory and the emoji atlases:

- `build/tools/ciuki-sdk` is a link to the integration build's SDK (`CIUKI_SDK_ROOT` / `CIUKI_SDK`).
- `scripts/build_emoji.py` regenerates `build/apps/emoji` (test_emoji).
- `apps/desktop/build_desktop.py` builds `build/apps/desktop/libdeskui.a`, which the i686 LOGON_UI
  link of `tests/host/security/test_logon_frames.py` requires.

## Defects fixed in code

| Item | Cause | Fix |
| --- | --- | --- |
| Accessibility sub-page OK stayed disabled (`access_control_test.c`) | fx-cpia3 (3fd690550) added `CP_WALL_PATTERN=2001`, the id of `C_AC_OK`. The shared `sync()` disables the wallpaper pattern combo (`du_get(u, CP_WALL_PATTERN)`) whenever the wallpaper is a file and the mode is not Center, so on the Accessibility settings pages the page's OK button was disabled. | `CP_WALL_PATTERN=1999` (free; checked against `access.inc` 2000-2111, `CP_SETTINGS_*` 2010-2014, `CP_ICON_*` 1990-1996, `G_GAME` 2200+). |
| Start menu "Keyboard" and the Control Panel Keyboard applet used two icons | fx-cpia3 switched the applet to Tango `preferences-desktop-keyboard-shortcuts` (design note `control-panel-taxonomy.md`, "readable contrast") but `icon_map.c` `settings:keyboard` kept `input-keyboard`; the "one icon per object" test found it. | `icon_map.c` `settings:keyboard` now maps to `preferences-desktop-keyboard-shortcuts`. |
| Icon inventory stale | the tray speaker per volume level (`audio-volume-low/medium`, fx-deskurgent) and the keyboard icon were not in `assets/icons/inventory.json`. | regenerated with `apps/desktop/system_icons.py --prepare`. |

Consequence of the first fix: `tests/host/desktop/control-ui-goldens.json` pins 32 frames (8 Accessibility
sub-page frames x 4 scheme/language fixtures: `control-access-action2004/2006/2008`, `tab1-action2010`,
`tab2-action2013/2016`, `tab3-action2018`, `tab4-action2078`) that showed the sub-page OK button greyed out.
Rendered with the old id (all 2256 frames equal the old goldens) and with the new id: the only pixel
difference is the OK button (629,509)-(647,520), greyed before, enabled after. Re-recorded.

## Stale tests updated (cause named, deliberate change)

| Test | Old | New | Cause |
| --- | --- | --- | --- |
| `test_memory_footprint` fixture `footprint_stat` | asserted every stat is the Desktop folder | answers `-ENOENT` for `/system/settings/files.undo` | Files Edit > Undo journal probe (fx-explorer3); the other desktop fixtures already did (fx-redfix3). |
| `test_memory_footprint` BOOT_GOLDENS (9 frames) | 32 px bar, two-line clock, icons from y=44 | 24 px top bar with the Start tab, one-line clock `12:00 1/1/70`, speaker/network tray, icons 8 px higher | fx-startbar (2c4a1a73a). Old frame rendered from the parent of that commit and the new frame viewed; the pixel differences are the bar, the clock, the tray and the vertical shift of the wallpaper and icons. |
| `test_telnet` `telnet-preferences` | label "Blinking Cursor", underline caret drawn at the login line | label "Blinking Text", caret not drawn behind the modal Preferences dialog | fx-caretblink (ac75d75a5): the cursor blink is the system caret rate; the dialog option now means blinking text attributes. Old frame from b6a472f15, diff limited to two regions (7x2 caret, label text). |
| `test_dosbox_ui` `program-hidden` | `3a77...` | `3610...` | The golden was recorded on the fx-startbar branch, which predates fx-caretblink, then merged. The integrated code draws the caret of the focused Program field (on phase), exactly the older golden `3610...`. Frames compared at 2c4a1a73a and at the integration head: one 2x15 px caret column. |
| `control-completion-goldens.json` `cp-certificates-personal` | no caret in the focused import-password field | caret drawn | fx-caretblink merge (f69e71813): passes at 3adff6b34 and fails from f69e71813; the diff is one 2x17 px caret column at x=296. |
| `test_icons` / `test_system_icons` applet count | 21 | 31 | fx-cpia/cpia3 one topic per applet: Desktop Themes, Visual Effects, Fonts, Printers, Accessibility Wizard, Desktop Web, Default Programs, Device Manager, Drivers, Performance. |
| `test_icons` object label | "Sounds and Audio" | "System Sounds" | fx-cpia renamed the CP_SOUNDS applet; same icon `audio-card`. |
| `native_update_model_test.c` budget names | 26 names for 33 Control Panel pages (UBSan index out of bounds) | 33 names plus a `_Static_assert` against `CP_PAGES` | pages added by fx-cpia/cpia3 (Themes, Effects, Desktop Web, Printers, Performance, Default Programs, Accessibility Wizard). |
| `runtime_protocol_test.c` first-logon budget | account re-reads `< 100` (86 measured) | `< 108` (102 measured; registry requests 11 -> 15, bound `<= 17` unchanged) | fx-inst-sysfacts (6d49fe322) seeds `RunServices`/`RunServicesOnce` in every hive (Windows 9x, KB 179365); the two startup scans that ended at a missing key now open, size and close it. Bisected: 86 at 37fdd9cce, 102 at bbed407dc. The bound still excludes the 152-call streaming regression the test guards. |

## Native layout census

`config/native-layout-classes.json`: 200 new hits classified and 12 stale fingerprints replaced with
the classes the file already uses for the same kind of line: registry/COM module paths under
`C:\WINDOWS\SYSTEM` are `view COMPAT_SYSTEM`; Windows version/registry keys and `C:\WINDOWS` are
`view COMPAT_WINDOWS`; `/system/licenses/...` payload backing is `move LICENSES`; `/WINDOWS/SYSTEM/`
image staging is the builder placement boundary; desktop/command vocabulary in comments, `.lnk`
extension handling and Windows documentation references are `reference SYSTEM`. No path string
violated the layout, so no code changed for it.

## Not changed

- `credentials_test.c` already probes operation 19 (496259d50); the suite passes.
- `CP_SAVER_*` (1980-1995) and `CP_ICON_*` (1990-1996) overlap numerically. They live on different
  Control Panel pages and no generic `sync()` looks either up, so nothing misbehaves; recorded here
  for the next renumbering.
