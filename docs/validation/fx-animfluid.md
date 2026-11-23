# fx-animfluid — logon motion, idle stall class, screen-change cost (2026-11-21)

Directive `docs/directives/fx-animfluid.md` (owner 11:04, clarification 11:08). Base `wt/beta-img53L`
(bf5440595), worktree `wt/animfluid`. Host evidence only; the runtime figures are the lead's trial-machine
run (section 5). Design: `docs/design/window-animations.md` section 11.

## 1. Evidence read (netlog, private, read in place)

`legacy/local/physical/unknown/net/boot-000045/47/48-*.log`, image d44cde08:

| Record | Figure | Meaning |
| --- | --- | --- |
| first logon frame, boot 48 | `wait_ms=3410 static_us=1073000 present_us=1167001 total_us=2936000`, `builds=2` | the static layer built in `main()` was thrown away by the first `surface_open` and rebuilt (contended boot CPU) |
| logon view change, boots 45/47/48 | `static_us=12744 view_us=2820 diff_us=9449 compose_us=1984 present_us=6392`, `damage_px=40290` | every screen change repainted and compared the whole 640x480 design (≈33 ms) to change 40k px |
| `[desktop] stall stage=idle ... work_pending=1`, boot 47 | 43 records, `no_frame_ms=501-1103` | 41 of them while Worms Armageddon (pid 27) held the full-screen present lease (`[display] present at=periodic path=convert ... dst=640x480x8` in the same seconds); 2 at session start between `[desktop] display start` and `[logon] screen hidden` |
| `[desktop] animate kind=close` | 8-20 frames, `present_us` up to 65000 | close bands over a window that leaves in one frame (item 1, not changed here) |

## 2. Changes and before/after (host)

| Item | Before | After | Evidence |
| --- | --- | --- | --- |
| Logon screen changes | abrupt redraw | 216 ms dissolve with 8 px drift, 13 frames at 60 Hz, exact final frame | `test_logon_frames.test_motion`: `kind=screen from=welcome/list to=welcome/password frames=13 ms=200 frame_max_us=16667` |
| Console comes back (boot, lock, log off) | content drawn with the frame | bare card at once, content dissolves in | `kind=show from=console to=locked/password frames=14 ms=216` |
| Back / Esc | — | dissolves downwards; input mid-dissolve restarts from the shown image (`interrupted=1`) | test_motion "back and restart" |
| Session-end continuation | — | ENDING/POWER after a RESYNC do not dissolve (identical to the desktop's card) | test_motion "hand-offs"; `test_sessionend_screens` handover unchanged |
| Progress screens (starting, loading) | static text | 60 Hz marquee, only its track repainted (< 20,000 physical px a frame) | test_motion "progress screen"; goldens `starting`, `loading` re-recorded |
| Loop pacing | sleep 20 ms visible | 60 Hz frame deadline while animating, 8 ms input poll otherwise | test_motion `pause_ms` checks |
| First logon frame | static layer built twice | built once (no rebuild on the first surface) | test_motion `static_builds==0` after the first step |
| Screen-change repaint | 307,200 design px painted and compared | 139,662 (old ∪ new content bounds, bar and card separately) | `test_repaint_areas`: `REPAINT view-change painted_px=139662` (was 307200) |
| Dissolve frame cost, T23 model | — | largest 9.2 ms of 16.7 ms (60,483 damaged px) | test_motion `T23 model` line |
| Desktop stall record under a full-screen lease | `work_pending=1` stall every 0.5 s | lease-held damage is not frame debt; a real blocked turn is still reported; retained damage reaches the display at the lease's end | `test_deskstall2` case `lease`: `false_stalls=0 recovery_presents=1 real_stall_detected=1` |
| Self-test | no logon check | `core.logon_motion` (kind `logon`), row SS-1 | `test_area_selftest` (model unit test `test_logon`) |

## 3. Sources

- AnimateWindow (`AW_BLEND`, 200 ms typical): <https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-animatewindow>
- Material Design 1 duration and easing (deceleration for entering elements, ~225 ms):
  <https://m1.material.io/motion/duration-easing.html>, <https://m1.material.io/motion/movement.html>
- Fluent timing and easing: <https://learn.microsoft.com/en-us/windows/uwp/design/motion/timing-and-easing>
- Windows 98 Resource Kit, logon dialog box (`build/rskt/wrkc09_4.htm`, `wrkc18_2.htm`): behaviour only.
- The full-screen lease rule: `apps/desktop/desktop.h` (fx-q3msg, "the desktop composes nothing" while a
  program holds the lease), `apps/desktop/compositor.c` `desk_redraw` (`if (d->v3_lease_state) return 0;`).

## 4. Open (decisions and remaining work)

1. **Logon → desktop hand-off.** Still a cut. The desktop composes its first frame concealed
   (`logon_session.c` readiness) and LOGON activates the session; LOGON_UI is concealed at that moment. A
   whole-screen crossfade costs ≈30 ms a frame on the T23 CPU path. Options for the lead: (a) the desktop
   reveals its first frame in 12 horizontal slices over 200 ms (constant ~65k px a frame, engine uploads);
   (b) LOGON_UI dissolves its card to the bare background before LOGON activates (adds ≈216 ms to the logon);
   (c) leave the cut.
2. **Item 1, window animations carrying the window image** (open, close, minimise, restore, maximise,
   sheets): not implemented in this lane. The Savage 2D engine (BCI) has stretch blits and ROPs but no alpha;
   a scaled fade needs the Savage 3D engine (the ported Mesa savage driver) or a CPU path whose upload of an
   800x600 window costs ≈19 ms a frame at 100 MB/s. Needs the lead's choice of path and its own directive slice.
3. **Item 2, the two session-start stall records** (boot 47 lines 927-928, `wait=unknown`, between the
   desktop's display start and LOGON's activation): not reproduced on the host; the desktop is concealed by
   design then. Needs the trial machine's records with the self-test to confirm the class.
4. **Item 3 other screens** (Control Panel, Files, Start menu first frames, wallpaper/picture decode records):
   not measured in this lane.

## 5. What the lead runs on the trial machine

After the image with this lane: boot (automatic logon), lock (Start > Lock), unlock, log off and log on again
through the Welcome tiles (a key and a click on a tile, Esc back), then over SSH:
`ciuki-areatest start only=core.logon_motion` followed by `ciuki-areatest report`, and
`grep "\[logon\] transition" BOOT.LOG`. Pass: every complete record `frames=12..14`, `frame_max_us<20000`,
screen changes `first_us<50000`; no `[desktop] stall` record while a full-screen game holds the display.

## 6. Round 2 (lead decisions 2026-11-21 12:10): items 1, 2 and 3 completed (2026-11-21 14:20)

Design: `docs/design/window-animations.md` section 12 (sources, motion specification, implementation, figures,
limits). Host evidence only; nothing has run on the trial machine or in QEMU.

### 6.1 Item 1 — window animations carry the window

| Item | Before (f66a717ae) | After |
| --- | --- | --- |
| Close, minimise | two caption bands zoom; the window stays whole, then vanishes in one frame | the window's image (as the screen shows it) shrinks into its centre / taskbar button over the scene behind it, uncovered as it shrinks, fading over the second half, gone at the last frame |
| Open, restore, maximise | bands, then the window appears | the window's image grows out of the clicked icon (or its centre) / the taskbar button / the old frame, fading in over the first 40 %; the real window takes its place at the end |
| Sheets | bands unroll | the dialog's image slides out of the owner's title bar and back |
| Launch feedback | bands from the pointer before the window exists | none drawn (no image yet; the AppStarting pointer); the window grows out of the clicked box |
| Savage 2D stretch | assumed in round 1 | absent: xf86-video-savage 2.3.9 `savage_bci.h` 52-61 (no stretch command), `savage_exa.c` 174 (no Composite); no driver implements `stretch_rect`; CPU path everywhere |
| T23 model, self-test windows (t23hw) | bands: 12.3-15.5 ms worst frames | image: 12.9-15.8 ms worst frames, 59-62 fps, 15-17 frames (1-3 refreshes waiting for staging) |
| 800x600 windows (t23hw) | bands: close 18.9 ms, maximise 35.9 ms | close, minimise, maximise: no image (above the frame budget), the hold alone composes in slices and shows the change in one frame; open/restore 19-21 ms commit frame |

Sources: section 12.1 of the design (Savage DDX, kernel batch stretch, AnimateWindow, Material/Fluent easing,
Aqua HIG). T23 rates: fx-deskmotion row present 6.33 ns a byte; fx-animhw calibration (95 ns composition, 32 ns a
byte batch replay, 40 ns a byte host-data upload).

### 6.2 Item 1 of the lead's list — logon → desktop hand-off

Option (a): the desktop rises out of LOGON_UI's last frame in 13 strips over 216 ms (section 12.4). Host:
`[desktop] reveal frames=13 ms=200 interval_max_us=16666 refused=4 screen=800x600`; animations off: one frame.
The kernel paints nothing at activation (`src/kernel/proc/grants.c` grants_console_activate; the neutral black
frame belongs to a concealment), so LOGON's last frame is what the rows above the strip show.

### 6.3 Item 2 — idle stalls and render cost (implemented by a parallel Claude lane, notes merged here)

- **The two session-start stall records** (boot 47 lines 927-928, `stage=idle wait=unknown no_frame_ms=549/1098`):
  the desktop thread had not reached its first turn; it was inside `desk_recovery_start()` in a synchronous
  `rc_daily("")`, the Registry Checker daily backup (registry operation 36, `RB_CHECKER_DAILY`), answered after
  1005 ms (line 929 `[registry] slow-request op=36 ms=1005`). Windows 98 Resource Kit chapter 27
  (`build/rskt/wrkc27_2.htm`): "Registry Checker backs up the registry each day following a successful Windows 98
  system startup" — after the start. Fix (`apps/desktop/recovery.c`): a detached worker 5 s after the first
  presented frame (`[desktop] registry-daily ms= made= result= thread=worker`); a blocked start is reported as
  `stage=startup wait=<step>` (`apps/desktop/desktop.c`). Host: `recovery_daily_test.c` 300 ms inside
  `desk_recovery_start` before, 0 ms after.
- **Render cost** (`turn-cost ... render=220ms/49`, line 1461 and others): no redundant recompose on idle, hover or
  clock turns (host interaction benchmark). Proven redundancy fixed: every Start or folder menu opening asked for a
  scan and each answer repainted the whole screen even when unchanged (786,432 px, 136 ms in the T23 model, the
  trial's `interact kind=menu ... frame_max_us=130000`): an identical answer now draws nothing
  (`apps/desktop/customize_runtime.inc`; deskstall2 case `menu-rescan`: 76,800 px → 0 at 320x240). `turn-cost`
  gains `frames= scene_px= lfb_bytes= composite_ms= present_ms= frame_max_us=`. The `render=220ms/49` sample itself
  is 4.5 ms a frame while a game's windows appear (not redundancy).
- Found, not changed (decision): `desk_taskbar_raise()` (client.c) and `desk_focus()` (input.c line 235) damage the
  whole taskbar (32,768 px) on every Start menu open and close; `desk_stack_damage()` already covers the overlap.

### 6.4 Item 3 — screens beyond the logon (parallel lane, notes merged)

- New records: `[desktop] startup entry_ms= shell_ms= services_ms= display_ms= recovery_ms= total_ms=`,
  `[desktop] session first-frame ms= concealed=`, `[desktop] wallpaper source=preload|miss|cache|decode ms= bytes=`,
  `[desktop] start-menu first-frame ms= items= scene_px= composite_us= present_us= scan_pending=`,
  `[files] startup-detail`, `[control] startup`, `[deskui] account-picture name= size= source= decode_us=`.
- Wallpaper: already decoded once and cached on disk (path, size, mtime, geometry, mode, colour); a preload hit
  cancels the worker: no second decode. Account pictures: per-process cache of small stored conversions; the
  repeated `account picture query` records are account-service queries, not decodes; no cross-process cache
  without a figure (the decode record supplies it).
- Self-test kind `session`, check `shell.session_fluid` (`idle_stall`, `startup_blocked`, `daily_on_desktop`,
  `start_menu_slow` >= 100 ms, `files_slow`/`control_slow` >= 1000 ms); `animate` gains `anim_frames_low`
  (`duration_ms`), `anim_cap`; kind `logon` gains `reveal_frames_low`/`reveal_frame_slow`.
- Not done: Files' 362 ms widget phase, the first Start-menu scan (2.6 s on boot 47: fx-menuhold waits for a scan
  requested at the opening, by design), progressive drawing.

### 6.5 What the lead runs on the trial machine

1. Boot (automatic logon): the desktop rises out of the logon screen. Lock (Start > Lock) and unlock: the same.
2. Open, minimise, restore, maximise (a small window), close CiukNote and Files; open About and a message box
   (sheets from an owned dialog where available); close an 800x600 window (no image: it goes in one frame once the scene behind is composed).
3. Open the Start menu twice and Control Panel once by hand.
4. `ciuki-areatest start only=core.logon_motion,shell.session_fluid,shell.menu,shell.files,shell.about` then
   `ciuki-areatest report`.
5. Netlog: `\[desktop\] animate` (pass: `fps>=55`, `frame_max_us<16700` for the self-test windows, `frames` >=
   `duration_ms*60/1000-1`, `held_frames` small, `sprite_px_max` under about 356,000), `\[desktop\] reveal` (13
   frames, `frame_max_us`/`interval_max_us` < 20000), `\[logon\] transition` (round 1), `\[desktop\] stall` (none
   with `stage=idle input_pending=0`; no `stage=startup`), `\[desktop\] registry-daily .* thread=worker`,
   `\[desktop\] startup`, `\[desktop\] start-menu first-frame` (< 100 ms), `\[desktop\] wallpaper source=preload`.
   Record the T23 figures in window-animations.md section 12.5.

## 7. Round 3 (lead decisions 2026-11-21 17:29)

Design: `docs/design/window-animations.md` section 13. Host evidence only; nothing ran on the trial machine or in
QEMU. Items 4 and 5 (Start menu, Files and Control Panel first frames, the first menu scan, the shared account-picture
cache) were implemented by a parallel Claude lane in this worktree: section 7.4.

### 7.1 Item 0: the logon's first transition on the trial machine (upd12m bc230d58, boot 52)

| Figure | Trial (boot 52) | Host replay, LOGON_UI at 7 (reproduction) | Host replay, at 13 (after) |
| --- | --- | --- | --- |
| first frame after the trigger (`first_us`) | 755,001 | 546,496 | 46,496 |
| largest frame cost (`cost_max_us`) | 111,000 | 101,909 | 1,909 |
| frames of the dissolve | 2 | 2 with the pre-round-3 clock; 9 with the round-3 clock | 15 |
| largest interval (`frame_max_us`) | 172,000 | 118,493 | 18,493 |

Cause: LOGON_UI at level 7 (`[cpu] task=logon-ui#44 class=2 base=7`) beside the starting desktop's compositor at 9
ran only on the 100 ms starvation boost; every stage of its first frame ran 20-25 times slower than its counted
work (`compose_us=139000` for 786,432 pixels, `present_us=482001`). The SHOW clock started before that frame's
present. Fixes: LOGON_UI in the high class (level 13, `supervisor.c`; Microsoft Learn: HIGH_PRIORITY_CLASS base 13,
"must respond quickly when called by the user, regardless of the load"), the SHOW clock starts after its first frame
is presented, a late frame advances the dissolve by at most two periods. Tests: `scheduler_priorities_test.c`
`logon_ui_class_test` (level 7 waits 100 ms a turn, 4 frames in 2 s; level 13 waits 0 ms, 118 frames),
`logon_motion_test.c` "T23 session start replay".

Boot-52 records accounted for (they ran round 1 only: build 22b79d987 contains f66a717ae, not 81797d53d):
- `[desktop] animate kind=open frames=12 ... frame_max_us=18000 present_us=26000 hold_us=52000`: round 1's caption
  bands; round 2 replaced them (section 6.1); round 3's large-window figures: 7.2.
- `[desktop] stall stage=idle ... no_frame_ms=553|1085 work_pending=1`: both precede `[registry] slow-request op=36
  ms=1016`, the synchronous Registry Checker daily backup round 2 moved to a worker (section 6.3).
- `turn-cost window_ms=2088 turns=78 busy_ms=405 render=198ms/78`: 2.5 ms a turn while windows open (round 2's audit,
  section 6.3).
- `[desktop] first-frame name=AutoPlay pid=0 window=1 process_ms=1364 ... present_ms=204`: the AutoPlay prompt of
  drive D after its probe (`autoplay probe drive=D entries=22`) at session start; the 204 ms present ran in the
  same start-up contention. Not changed in this round.

### 7.2 Item 1: large windows (host T23 model `t23hw`)

| motion | before (round 2) frames / fps / frame_max_us / commit_us | after |
| --- | --- | --- |
| open 800x600 | 23 / 59 / 18,949 / 18,949 | 23 / 61 / 15,280 / 8,525 |
| restore 800x600 | 25 / 59 / 20,902 / 20,902 | 25 / 60 / 18,358 / 9,751 |
| maximise 800x600 | 18 / 56 / 35,927 / 35,927 | 18 / 60 / 13,482 / 13,482 |
| restore from maximise | 18 / 57 / 30,504 / 30,504 | 18 / 60 / 13,482 / 13,482 |
| close, minimise 800x600 | 6-7 / 27-31 / 19,000 (no image) | unchanged |
| self-test windows (656x477, 608x455) | unchanged | unchanged |

Change: the rows of a hold's commit that video memory does not hold go as the kernel's row present instead of
CPU-replayed batch WRITE records; maximise upscaling is bilinear. The large close/minimise analysis (no 2D path fits
on this kernel: the first frame must present the whole box, 19.5 ms at the T23's rates; restoring the ring by BCI
copies pays only with a write-combined CPU upload into off-screen rows and the RAM frame synchronised at the commit)
and the 3D design for maximised windows: design sections 13.2 and 13.4. Sources: xf86-video-savage 2.3.9
`src/savage_exa.c` 120 (EXA `memoryBase` = linear aperture), 181 (`DownloadFromScreen` under `#if 0`), 351-427
(`SavagePrepareCopy`, `SavageCopy`: the kernel's COPY, `s3savage/ddx.c` `savage_ddx_copy`); Mesa 7.11.2
`savage_xmesa.c` 428-438 (2048x2048 textures); Linux `savage_drm.h` 138-144 (command stream).

### 7.3 Lead decisions 2 and 3

Decision 2 (dragging across a closing window) and the image above all windows: accepted, unchanged. Maximise
upscaling: bilinear (design 13.3), every frame within a refresh in the T23 model (maximise 400x300 worst frame 15.61 →
14.27 ms; 17 → 19 frames, 266.7 → 300.0 ms: two refreshes more waiting for the slices). Interaction golden
`maximize-outline` re-recorded after viewing the frame. Ctrl+Alt+Del return as a cut: accepted.

### 7.4 Items 4 and 5 (parallel lane; notes `build/codex/animfluid-r3-lane-notes.md`)

| Item | Result |
| --- | --- |
| Whole-taskbar repaint on Start menu open/close | removed (`desk_taskbar_raise`, `desk_focus`): 25,600 px less a step at 800x600, 32,768 at 1024x768; ten steps 962,184 → 770,248 composed px, every frame equal to a full redraw (`taskbar_test.c start_menu_damage`) |
| Thresholds | Start menu 100 ms; Files and Control Panel 500 ms (`AT_SESSION_WINDOW_MS`); source fetched 2026-11-21: J. Nielsen, "Response Times: The 3 Important Limits", <https://www.nngroup.com/articles/response-times-3-important-limits/> ("0.1 second is about the limit for having the user feel that the system is reacting instantaneously"; "1.0 second is about the limit for the user's flow of thought to stay uninterrupted"); 500 ms is the lead's figure, not the article's |
| Files first frame (937 ms on boot 47; widgets 362 ms) | the widget phase is ~20 ms of CPU, the rest file reads: the Places pane's Pictures/Music/Videos icons were outside the start-up atlas (5 extra reads + 3 QOI decodes a start); the atlas now holds them and five more first-window icons (`icon_reads` 10 → 5, decodes 3 → 0). 500 ms not provable on the host (no start-up cost model: ELF read, handshake and present are kernel/disk times) |
| Control Panel first frame (median 644 ms) | ~300 ms constant in `cp_attach` before the first paint; new record `[control] startup-detail` (seven steps) to find which step; deferral not made blind (the first frame's status line depends on the inventory) |
| First Start-menu scan (2.6 s) | directory watches on the snapshot's roots (`CIUKI_DIR_WATCH`, no ABI change): a menu whose watches are silent asks for no scan and holds no key; a change is scanned 1 s after its first sign; a changed answer repaints the menus and the bar, not the screen; record `[desktop] start-scan`; design `taskbar-start-customization.md` "Snapshot currency and the menu hold" (sources: FindFirstChangeNotification, SHChangeNotify) |
| Shared account-picture cache logon → desktop | not built: LOGON_UI decodes 96 px pictures from the master `.qoi`, the desktop reads the stored 16-48 px conversions on its icon worker: no common key; host decode 12-270 us; a cache file would not save the read |

## 8. Round 4 (lead decisions 2026-11-21 21:41)

### 8.1 Trial-machine evidence read before the change (boot 57, image 70a5bc3c, build dc66d4e46c32)

Private netlog `legacy/local/physical/unknown/net/boot-000057-70a5bc3c-*.log`, read in place,
figures only. Build dc66d4e46 contains round 2 (81797d53d), not round 3 (0ed6d7e58).
- `[logon] transition kind=show ... frames=2 ms=196 frame_max_us=196000 cost_max_us=138001
  first_us=789001`, `[cpu] task=logon-ui#44 class=2 base=7`: the boot-52 failure again, on round-2
  code; round 3's high class for LOGON_UI is the fix to verify (7.1).
- `[desktop] reveal frames=3 ms=249 frame_max_us=137000 interval_max_us=144000`: the hand-off strips
  ran at 137 ms a frame (the self-test needs 10 frames under 20 ms). Not addressed by rounds 3-4; to
  be read again on a round-3 image (the session start's load is the same one that starved LOGON_UI).
- No `[desktop] stall` record in the whole boot (13,921 lines): round 2's idle-stall fix holds on
  the machine.
- Six `[desktop] animate` records (round 2's window image): opens 7-19 frames, 31-49 fps,
  `frame_max_us` 28,000-111,000, the largest frames being commits (32,000-111,000) after
  `extend_ms` 198-248 (the 250 ms bound on waiting for the hold's slices: the rest is staged in the
  commit frame); closes 9-12 frames, 56 fps, 36,000-39,000. Per-frame CPU of the 19-frame open:
  `cpu_us=343000` over 19 frames, 18 ms a frame; composition 92 ns a pixel (`composite_us=42000`,
  `scene_px=457455`, the model's 95). The host model (`t23hw`, 13.5 of window-animations.md)
  predicts 15-16 ms frames and commits of 8.5-19 ms for these motions: the slices take longer on the
  machine than the model's budget lets them, so the motion reaches the 250 ms bound and its commit
  composes the remainder. Round 3's commits as rows and this round's write-combined slice upload
  both shorten that path; the machine's figures of a round-3/4 image decide whether the bound must
  change (the alternative, staging the rest over further refreshes, lengthens the motion).

### 8.2 Item 1: large windows (host T23 model `t23hw`, every frame checked against the software scene)

Implementation: `docs/design/window-animations.md` section 14, `docs/design/framebuffer-write-combining.md`
amendment of this round. Before = round 3; after = this round on a kernel with the write-combined
off-screen rows (`DESKACCEL_ONLY=animhw`, `DESKACCEL_WC=1`, the default).

| motion | before | after |
| --- | --- | --- |
| close 800x600 | 6 frames / 27-31 fps / 19,000 us, no image | 17 / 65 / 13,472, image from 0.56 scale, 262,164 px a frame by engine copies |
| minimise 800x600 | 7 / 31 / 19,000, no image | 21 / 62 / 12,303, image from 0.57 scale |
| open 800x600 | 23 / 61 / 15,280 | 17 / 61 / 15,141 |
| restore 800x600 | 25 / 60 / 18,358 | 18 / 62 / 15,871 |
| maximise / restore from maximise 800x600 | 18 / 60 / 13,482 | 9 / 61 / 13,482 |
| self-test windows | 15-17 / 61-67 / 12,868-15,826 | unchanged |

### 8.3 Items 3-8

- Item 2 (3D path for maximised windows): the lead's own directive (design 13.4).
- Item 3 (bilinear maximise): kept.
- Items 4, 5, 7 (Control Panel deferral, Files warm/cold, AutoPlay's first prompt): parallel lane,
  `build/codex/animfluid-r4-lane-notes.md`, summary in the report.
- Item 6 (account-picture cache): not built, confirmed.
- Item 8: suites and the trial checks in `build/codex/animfluid-report.md`.

## 9. Round 5 (lead decisions 2026-11-22 02:44)

Design: `docs/design/window-animations.md` section 15. Every figure below is from host models; the trial
machine's checks are in `build/codex/animfluid-report.md`.

### 9.1 The reveal (decision 1, first half)

Before (trial boots 57 and 59, round-2 code, private netlogs read in place): `[desktop] reveal frames=3
ms=249|257 frame_max_us=137000 interval_max_us=144000|147000 refused=0`; `[security] console restored
ms=138`. Cause (15.1): no frame was composed while concealed (the refusal comes at the pointer sync, before
the composition, `refused=0`), so the first strip was the desktop's first composition, with its
whole-screen background cache, render and glyph caches and first-touched pages; the refresh was timed
inside the reveal (`[display] refresh ... source=retrace` between the records); `desk_accel_reset`'s damage
could escape the strip cut; the time-based clock then ended the reveal at its third frame. After an unlock
the reveal never armed.

After (T23 model, `deskaccel_test.c` `reveal_hw`): 10 refused frames compose 786,432 pixels under LOGON's
screen (74.7 ms modelled); 13 strips over 202 ms, the largest 11.53 ms, nothing composed after the
activation, the final scanout equal to the software scene. `deskopen_test.c` `reveal_concealed`: the
same through the production refusal path and `desk_input` RESYNC, for a logon, an unlock and animations off.

### 9.2 Window opens (decision 1, second half)

- Model corrected first: RAM copies are counted as bytes read plus written (8 a pixel) at all five sites
  that counted 4 (`DESK_COPY_BYTES_PX`).
- Corrected model, round-4 code: one gated row over a refresh, the 656x477 restore's commit (17,220 us),
  because a partial hold copied its whole box into the RAM frame. Round 5 copies only what the commit
  presents: 16,114 us. Table in design 15.3.
- Maximise commit (the gated 400x300 maximise of the `deskmotion` profile failed `test_deskaccel` at
  16.77 ms with the corrected copies; the `t23hw` 800x600 row 16.75 ms): the hold now takes the largest
  number of off-screen rows that fits (512 instead of 498), 16.34 / 16.32 ms. `DESKACCEL_ONLY=animhw`:
  `missed=0`, every row at or under 16,320 us (`build/codex/r5-logs/animhw-after-vramfit.log`).
- Boot 57's commits (75-111 ms after `extend_ms` 198-248) are round 2's remainder composed and uploaded
  at about 255 ns a pixel in one frame (290,000-435,000 pixels); in the corrected model the motion's
  frames stage 624-816 pixels each and the extension 85,000-131,000 a refresh.
- `DESK_ANIM_EXTEND_NS` stays 250 ms: corrected-model extensions 16-133 ms, a maximised box about 135 ms;
  rationale in design 15.3.

### 9.3 Decisions 3 and 4

- First-frame records (`[desktop] first-frame`, `first-show image=1`) end at the open motion's first frame
  (`deskopen_test.c` launched-window and launch-zoom cases still pass).
- AutoPlay: the 5 s launch-feedback hold is gone (`autoplay.c` `input_owner`); `autoplay_test.c`
  `test_session_launch_feedback`: the prompt opens while a program is still starting, a shell dialog still
  holds it (`held=shell-window`).
- Per-page Control Panel loads: not done (decision: only if the machine still shows a slow step; no trial
  record of `[control] startup-detail` exists yet).
- `reg_hold`/`reg_release`: `firstboot_games.c` (four values a game) and `welcome_main.c` (three values);
  kept in `<ciuki/registry.h>`, documented in the registry contract and `sdk/README.md`.
- `vmm_replace_framebuffer_extent` removed (`vmm.c`, `mm.h`), `replace_mmio` back to its round-3 form.

### 9.4 Suites (2026-11-22, 04:45-05:25)

Host suites ran one at a time (`build/codex/r5-logs/suites.sh`). All exit 0: `test_deskopen`, `test_area_selftest`,
`test_autoplay`, `test_firstboot`, `test_deskurgent`, `test_logon`, `test_desktop`, `test_v3`, `test_t23_cpu_model`,
`test_accel`, `test_occlusion`, `test_deskstall2`, `test_interaction`, `test_registry`, `test_deskaccel`,
`test_window_model`. The exception is `test_logon_frames.test_i686`, which needs the prepared SDK and `libdeskui.a` in
the worktree; its desktop sources compile with the main checkout's `ciuki-cc`.

Changes this needed:
- `deskurgent-audit-goldens.json`: `copy_bytes` of four rows, the model correction of 9.2. The window moves doubled;
  `window_open_close_animation` went from 15,937,708 to 17,932,796.
- `hang_close_test.h` and `shell_launch_test.c`: fx-q3stab's End Task driver test guarded out of the
  `DESK_FOOTPRINT_TEST` build, whose missing `areatest_shots_test.h` helpers broke `test_deskstall2`'s compile.

