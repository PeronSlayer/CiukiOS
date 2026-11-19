# fx-deskurgent: volume notification icon, desktop graphics audit, brightness slider, shortcut names, update list

Owner's urgent items on upd12a (2026-11-18) and the lead's amendments. Rules of
`AGENTS.md` (research first, host tests with real data, no QEMU). All numbers
below are produced by `tests/host/desktop/deskperf_test.c` (the production
compositor, the pinned Tango store and Ciuki portrait, 1024x768, four
overlapping clients) and pinned in `tests/host/desktop/deskurgent-audit-goldens.json`.

## 1. Volume notification icon

Root cause: `desk_shell_notify(..., SH_NOTIFY_VOLUME)` posts the level toast
with the freedesktop category `device`. `nv_icon_name` (shell_notify.h) tried
the category before the kind, and `device` maps to `drive-removable-media`, so
the toast showed the USB-stick icon instead of the speaker. The kind's own icon
(`audio-volume-high`) was never reached.

Fix, for the whole class:

* `nv_icon_name`: a shell kind that has its own icon (volume, network, media,
  update, device, power, print, ScanDisk) uses it before the category; warning
  and error dialog icons still win.
* `desk_volume_icon_name(volume, muted)` (shell.c) gives Tango's four states
  (`audio-volume-muted/low/medium/high`, status/ in Tango 0.8.90, already in the
  store and in `icon_map.c`), muted first, then thirds (1..33, 34..66, 67..100).
  The toast sets it as its sender icon, so a level change updates the icon in
  place, and the tray speaker uses the same function (it showed only high/muted).
* Brightness has its own OSD (`draw_osd`) with its own label and glyph; Tango
  has no brightness icon, so the existing sun glyph stays.

Test: `deskurgent_test.c` renders each state with the real store and compares
the icon slot with the same panel carrying the named icon, requires the four to
differ and to differ from the removable-media icon, checks every shell kind
keeps its icon, and the tray speaker changes with the level. It fails on the
old code (`same(shown[k], want[k])`). Frames pinned in `deskurgent-goldens.json`.

## 2. Desktop graphics audit

Harness: each interaction is driven through `desk_input` and the shell service
turn; after every redraw the RAM frame is compared with a from-scratch
composition of the same state (a partial or incomplete frame is any difference
or any damage left pending). The compositor already composes the whole damage
into the RAM frame before any present, so a half-drawn frame is never presented;
the audit confirms `partial=0` everywhere. Note: an idle `desk_redraw` returns
before it resets `frame_stats`, so the harness reads `d->stats` deltas (reading
`frame_stats` after an idle redraw repeats the previous frame's numbers).

Columns: `scene_px` composed, `damage_px` presented, `copy_bytes` of RAM copies,
`full` frames composing >= 3/4 of the screen, `outside_px` damage outside what
the interaction changes.

| interaction | before | after |
| --- | --- | --- |
| window move, full drag (10 motions) | scene 252,280 px, copy 3.2 MB | unchanged (already a copy plus the exposed strips) |
| window move, window repainting inside itself (picture, thumbnails) | scene 1,622,988 px, **copy 0** | scene 472,476 px, copy 4.8 MB |
| window move, outline drag | scene 1,815,846 px, outside 1,309,497 px | scene 354,038 px, outside 0 |
| window resize (7 frames) | scene 1,034,054 px | unchanged: the client repaints on a new size |
| tray battery flyout: open, drag slider, keys, Fn-key OSD, two idle seconds | (new scenario) | 15 real frames in 143 turns, 742,600 px, partial 0, idle after the OSD |
| desktop menu, caption menu, Start menu, tray popups, rubber band, tooltip, animation | bounded, no full repaint | unchanged |
| client scroll without 2D engine | 1,177,600 px | unchanged (the engine's `scroll_plan` copy applies on hardware) |
| theme switch, screen saver exit | full (necessary) | unchanged |

Defects found and fixed:

1. Outline drag (`geometry_preview`) and Win32 outline damaged the whole box;
   they paint a 3 px ring. New `desk_damage_outline` adds the four strips
   (input.c, client.c). 1.3 Mpx of needless recomposition removed.
2. A window that keeps repainting inside itself never used the move copy:
   `desk_move` required a clean source (`clean`), so a picture viewer, Files
   thumbnails, an animated icon made every motion a software recomposition of both
   outer boxes. The compositor already cuts the damage (and the same box shifted
   by the move) out of the copy (`region_cut`), exactly Windows 98's BitBlt plus
   invalid region, so the gate is relaxed for new copies: allowed while the damage covers at most half
   of the carried rectangle (above that, a playing video or a full repaint, copy plus cut
   pieces cost more than composing: `accel_test` 101-video uploads twice the pixels
   otherwise, so the old rule applies). A move that continues a copy planned earlier in
   the frame keeps its rule. Parity with a full
   composition holds (`partial=0`).

Copies that would benefit from the 2D engine (for the `fx-deskaccel` lane): the
window move copy (`copy_each`, 3.2-4.8 MB per ten motions in software), the
exposed-strip recompositions after it, `scroll_plan` copies of scrolled content,
and the save-under restores of the software pointer.

## 3. Brightness slider

Already present from fx-powerdisp: the tray power flyout slider (drag, Left/Right)
and Control Panel > Power Schemes sliders per power source, same writes as the Fn
keys (`want_backlight = level + 1`), persisted per user in `desktop.cfg`
(`power_brightness_ac/dc`), absent without a controllable backlight. Added: Up,
Down, Page Up, Page Down, Home, End in the flyout (tested in `desktop_test.c`).
Control Panel has no separate Display page slider: the Power page is the one the
amendment allows ("Display or Power").

## 4. Shortcut names (.lnk)

Windows 98 never shows `.lnk` (the `lnkfile` class has NeverShowExt). The Start
menu scan (`sh_folder_scan`) and Files (`fm_hidden_extension`) already hid it;
the desktop did not. The icon keeps the file name in `label` (it keys the saved
position and the rename) and draws `icon_shown()`: label, tooltip, type-ahead,
and the rename editor (edits without `.lnk`; the typed name gets it back; a
typed `.lnk` is not doubled). Tests: `desktop_folder_test.c` (label pixels equal
those of a plain file with the same name, rename in and out), `shell_launch_test.c`
(Start menu scan), `deskurgent_test.c` (Files, with Hide file extensions off).
Twelve desktop frame goldens in `desktop-transfers-goldens.json` changed only in
that label (reviewed: "New Shortcut").

## 5. CiukiOS Update

* The Available updates list shows only what can be installed (`upd_listed`:
  ready and staged). Applied, emptied, foreign and newer-agent packages are not
  listed, are dropped from a scan (they used the 32 slots) and a Browse of one
  says why (`upd_unlisted_text`).
* The activity headline was `"%s: %.63s  %.47s"`: after "Installed. No restart
  is needed." it gave `...needed.: CiukiOS Update 1.0.0-...` with the raw build
  string. `upd_activity_text` omits the colon after a sentence, uses one space
  and drops build metadata after `+`.
Tests: `update_test.c` (40 applied + emptied + foreign + newer packages list
only the ready one; Browse messages; headline strings; the done phase in both
languages). Update frame goldens re-recorded (24 frames, reviewed). Italian
strings in `apps/accessories/po/it.po`.
