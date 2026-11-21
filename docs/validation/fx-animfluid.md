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
