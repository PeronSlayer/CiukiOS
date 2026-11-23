# fx-gldemo2 — Graphics Demo in a window: the desktop and the pointer froze while the cube spun

Directive `docs/directives/fx-gldemo2.md` (owner 2026-11-23 20:49, trial upd12q). Host evidence only; the lead
verifies on the T23. Design: `docs/design/mesa-drm-port.md`, "fx-gldemo2 amendment".

## 1. Evidence (T23 upd12q boot 70, `boot-000070-at-2052.log`, private)

From the launch (`[launch-stage] name=gfxdemo pid=56`, line 20988):

- Graphics Demo starts on TinyGL (`automatic=software target=window reason=ram-composition`), the desktop grants
  its GPU window, and 0.25 s later the demo switches to the Savage's Mesa path
  (`automatic=qualified-3d target=gpu-window`, `[gl] path=render3d ... reason=qualified`, `[3d] runtime
  state=reserve ... heap_first=3145728 heap_bytes=12382208`: the 3D heap takes every off-screen row).
- Immediately: `desktop: present failed (errno=9)`, then `stall stage=render|idle ... display_error=9
  display=refused` every 500 ms, then `display-watchdog error=9 display=0 output=0 action=reset` after 3 s
  (grant and output surface both fine).
- For the rest of the log: the desktop composes 15 whole screens per 2 s (`frames=15 scene_px=11796480` =
  15 x 1024 x 768, `composite_ms` about 420) and presents almost nothing (`[desktop] accel ... presents=1`,
  `lfb_bytes` 0 to 1.1 MB of partial frames, `frame_max_us=0`: no frame completed); `pointer=hw
  pointer_retries=616 ... ptrack=off`.
- The cube keeps running at 20-38 fps (`[gl] draws ... hw=351..520 refused=0`); `gpu_window=swapping
  handle=1 boxes=0`: no published box at the first swap.
- CPU: `[cpu] window_ms=2001 idle_pm=0 ... top=display-#99:637k...,desktop#50:204k...,gfxdemo#142:92k`: the
  display worker executes the demo's DRM jobs (637 ms/2 s); the desktop spends 204 ms/2 s composing frames
  that never complete. Scheduling (desktop class 1 base 9, worker class 2 base 7) does not starve the desktop:
  the desktop runs, its frames are refused.
- The same `present failed (errno=9)` follows the windowed render3d switch in boot 40 (image dc333585), before
  fx-glqual and fx-hlcursor; boot 70's two earlier `present failed (errno=9)` stalls (lines 20745 and 20865,
  a Files window drag with flips and strip evictions) are the same reporting defect on another path (section 6).

## 2. Cause

1. **The claim is never given back.** A Mesa client's claim stays parked between its requests
   (`fbdev_render3d_park`: `accel_inflight` and the drawing claim kept) until the display worker releases it
   `SAVAGE3D_MESA_HOLD_US` (20 ms) after its last queued work, or until a windowed swap copy releases it
   (`R3D_WINDOW_RELEASE`, fx-anim3d round 4). The demo's controls come every frame (< 20 ms apart) and its
   swap copied nothing (no published box), so the claim was held for as long as it ran.
2. **Every desktop path to the screen refused it** (`fbdev.c`):
   - engine requests and batches (`accel_inflight`): correct, the engine state is the client's;
   - the desktop's CPU present: `grant_present` -> `fbdev_present` -> `fbdev_present_to` -> `present_begin`,
     which never borrowed a parked claim (round 4 added the borrow to `fbdev_present_native_rows/_spans` only);
   - the hardware pointer: `CURSOR_SET/MOVE/SHOW` and the tracker's `fbdev_cursor_track` passed a parked claim
     only during a lease (`lsc_parked_claim`, fx-hlcursor/fx-glqual): the desktop's pointer froze;
   - `CACHE_EPOCH` (a counter read) was refused with the rest, so the desktop kept copying from off-screen
     rows the 3D heap had taken.
3. **The desktop escalated every refusal** (`apps/desktop/compositor.c`): an engine request refused `EBUSY`
   inside a frame called `engine_failed`/`screen_copy`'s recovery: whole-screen damage, retried, refused
   again (the T23's 15 whole screens per 2 s). Typing glyphs also matched as a scroll (an engine copy).
4. **The frame reported an older call's errno.** `redraw_frame` returns -1 without setting `errno` for an
   engine refusal (the SDK returns `-errno` directly), so `desktop: present failed (errno=9)`,
   `display_error=9` and the display watchdog (fx-picfreeze, 7a67baba1) saw a stale `EBADF`. The watchdog
   took it for a hard error and reset to a whole-screen CPU frame (`display_repaint`): a 3 MiB present
   tiled in 4 KiB pieces that the client's next job interrupts, so it never completed.

Regression attribution: no single commit. The defect is latent since the windowed hardware path
(fx-gldemo 72f096f00, 2026-11-13; glwindow c1f65e20f, 2026-11-20); fx-anim3d round 4 (f926110e0) fixed the
swap-copy case only; fx-picfreeze (7a67baba1, 2026-11-23) made it permanent (the watchdog's whole-screen
reset on a stale errno). fx-glqual (48a1438de) and fx-hlcursor (53d346129) did not cause it: boot 40
(dc333585) shows the same refusal before them; fx-glqual's QUERY retry can make the demo reach the hardware
path more reliably.

## 3. Fix

Kernel (`src/kernel/drivers/fbdev.c`, `src/kernel/proc/grants.c`, `src/kernel/include/ciuki/fbdev.h`):

- `render3d_claim_parked()`: the pointer's requests (desktop or lease) and the tracker pass any parked claim;
  `lsc_parked_claim()` is the lease case of it. `CACHE_EPOCH` is answered through any claim.
- `fbdev_present_to` borrows a parked claim with the round-4 proof (`present_begin_cpu`), no engine sync.
- `fbdev_render3d_claimed()`; `grant_present` waits for a running 3D job, one tick at a time, up to
  `GRANT_PRESENT_CLAIM_WAIT_MS` = 20 ms a present (breaks on signal, exit, concealment, suspension, mode
  change), instead of failing the tile.

Desktop (`apps/desktop/compositor.c`, `accel_backend.c`, `desktop.h`):

- `engine_busy_frame`: `OFFSCREEN` (asked every frame by `vram_query`) answering `EBUSY` makes the frame a CPU
  frame (`restore_cpu_frame`; scroll plans, move copies and lazy-move settling also stop in a CPU frame).
- `engine_busy_refused`: an `EBUSY` refusal inside a frame keeps the frame's damage for a CPU retry instead
  of the whole-screen recovery (not for a move or a flip, which keep it).
- `vram_write`: a busy upload is not a failure (three busy refusals used to end the caches for the session).
- `desk_redraw`: the frame's error is `present_error`, then the new `engine_error` (the latest engine refusal or
  error of the frame), then `errno`, else `EIO`, so a busy engine is reported `EBUSY` and the watchdog stays
  out. `errno` is not cleared before the frame: host fixtures (`gfxdemo_frame_test.c`) refuse presents with -1
  and no `errno`, and clearing it turned their soft retries into hard recoveries.
- Record `[desktop] engine-busy window_ms= runs= cpu_frames= refusals= busy=` at most every 2 s.
- Pre-existing build break fixed: `output_recreate` called `desk_fd_guard/unguard` behind address tests that
  gcc `-Werror=address` refuses since 11635e6d1 made them weak definitions in the same file
  (`tests/host/desktop/test_desktop.py` did not build).

## 4. Host evidence (T23 model)

`tests/host/desktop/deskaccel_test.c gldemo` (`DESKACCEL_ONLY=gldemo`, `test_deskaccel.py test_gldemo`):
production compositor and accel backend on the T23-priced model (`t23hw_profile_begin`), a held 3D claim
(engine refused always, the client's job 2 ms of each 33.3 ms, off-screen rows taken), a glyph typed every
50 ms with a pointer motion, 40 times.

| desktop | kernel | glyphs not shown in 2 s | glyph worst / avg | pointer not moved in 2 s | whole-screen frames | watchdog actions | frame errors |
| --- | --- | --- | --- | --- | --- | --- | --- |
| HEAD 77c515c46 | before | 39 / 40 | - | 39 / 40 | 475 | 1 | 22 hard |
| HEAD 77c515c46 | fx-gldemo2 | 20 / 40 | 929 ms / 878 ms | 20 / 40 | 414 | 19 | 435 hard |
| fx-gldemo2 | before | 39 / 40 | - | 39 / 40 | 0 | 0 | 786 EBUSY |
| fx-gldemo2 | fx-gldemo2 | 0 | 3.2 ms / 1.2 ms | 0 | 0 | 0 | none |

Both halves are needed. The fx-anim3d round-4 foreign-GL typing case (`test_anim3d`) improved with them:
worst glyph 16.7 ms -> 5.7 ms (round-4 kernel model), 214.5 ms with every glyph shown (round-3 kernel model,
before: 39 of 40 not shown).

Kernel: `tests/host/fbdev_test.c gldemo_desktop_tests` (desktop cursor MOVE/SHOW/SET and the tracker through
a parked claim, epoch read, `OFFSCREEN`/fill refused, `fbdev_present` borrowed without sync, refused when not
proven or while the job runs, ordinary present after the leave); `tests/host/proc/desktop_test.c
test_gldemo_present_wait` (production `grant_present`: waits 3 ticks for a job that then parks and writes the
tile without syncing the client's engine; a job that never parks: exactly 20 ticks, `EBUSY`; no 3D claim: no
wait).

## 5. T23 steps (lead)

1. Boot the image; open Graphics Demo (Automatic, windowed); wait for `automatic=qualified-3d target=gpu-window`.
2. While the cube spins: move the pointer in circles over the desktop and over the demo window; drag another
   window; type in CiukNote; open the Start menu. Expected: the pointer follows at once, the desktop redraws.
3. Log: no `desktop: present failed`, no `stall ... display=refused`, no `display-watchdog`; `[desktop]
   engine-busy ... cpu_frames=N busy=1` every 2 s while the claim is held; `turn-cost` with `scene_px` the size
   of the damage, not 786,432 a frame; `accel ... pointer_retries` small.
4. Close the demo: `engine-busy` stops, the engine caches return (`accel ... cache_rows>0` on later drags).

## 6. Remaining

- The release on contention (DRI1 `_DRM_LOCK_CONT`: the holder gives the lock back when the server waits) is
  not added: the desktop draws with the CPU while the claim is held, including window drags (RAM move and CPU
  present, not the engine's copy). If the T23 shows drags beside a spinning cube too slow, the next step is a
  contention flag that makes `savage3d_mesa_poll` release a parked claim with an empty queue at once.
- Why the demo's region had no published box (`boxes=0`) was not established from the log (no publish record);
  once the desktop's frames complete again it publishes at every frame start, and the swap copies then give
  the engine back (round 4). Worth a look on the T23 (`[display] drawable=` records).
- Boot 70's two earlier stalls during a Files drag (lines 20745-20886: flips, strip evictions) were refused
  frames reported as `EBADF` by the same stale-errno path; if an engine request refused them, their record now
  names it (`engine_error`); a failure that sets neither a present error nor an engine error still reports
  whatever `errno` holds. Their cause is not analysed here.

## 7. Merge with the integration line (round 2, 2026-11-23 23:13)

The lead's `git merge --no-commit wt/beta-img53L` brought in fx-picfreeze round 3 (`4b5e13827`). That
round answers the same upd12q frames from the refusal side: `engine_note` keeps the frame's last refused
drawing request (`engine_error`, `engine_op`, `engine_record`), every refused engine frame sets
`restore_cpu_frame` and `engine_refused`, and `frame_outcome`'s `engine_recover` writes an
`engine-recover` record, starts a quiet window of CPU frames (250 ms, doubled per consecutive refused
frame up to 4 s), and resets the engine state at once on a hard error. The two rounds overlap, so they now
share one CPU frame path:

- **One flag.** `restore_cpu_frame` is the only CPU frame flag. fx-gldemo2 sets it from the per-frame
  `OFFSCREEN` probe (`engine_busy_frame`) and from an in-frame `EBUSY` (`engine_busy_refused`).
  fx-picfreeze sets it from `engine_failed`, `screen_copy`, `present_box_raw`, the stream flush and its
  quiet window. The old desktop field `engine_busy` stays as an observation for the `engine-busy` record and
  the tests. It is not a second path.
- **One error.** fx-gldemo2's `engine_error` and `accel_draws` are dropped; fx-picfreeze's `engine_note`
  (a superset that also names the operation and the batch record) feeds `engine_error`. `desk_redraw`
  takes fx-picfreeze's `errno=0` and also clears `engine_error`, `engine_op` and `engine_record` at the
  frame's start, because cache uploads between frames (`desk_accel_cache_step` → `vram_write`) can set
  them. The frame's error order stays: present refusal, then engine refusal, then `errno`, then `EIO`.
  Round 1's note that `errno` must not be cleared (section 3) is superseded. The failure it described was
  the fixture's: `gfxdemo_frame_test.c` `output()` refused a present with -1 and no `errno`. Real
  `ciuki_present` always reports -1 with `errno`. The fixture passed only by reading a stale soft `errno`;
  with `errno` cleared, the refusal became `EIO` (hard), and the output check reached `ciuki_surface_info`
  on a descriptor the fixture does not model (assertion in `resize_transport.c:79`). The integration line's
  desktop alone fails the same way (checked with `MERGE_HEAD`'s desktop). The fixture now sets
  `errno=EBUSY`, and `test_gfxdemo_performance` passes on the merged tree.
- **In-frame `EBUSY` goes to `engine_recover`.** `engine_busy_refused` now also sets `engine_refused`, so a
  claim taken in the middle of a frame gets fx-picfreeze's record and quiet window (`EBUSY` is never hard:
  no reset). It still keeps the frame's own damage instead of the whole screen, except for a move or a
  flip.
- **A frame the probe sent to the CPU** clears `frame_engine_allowed`. The engine did not serve it, so its
  success does not end a run of refused engine frames (`engine_streak`).
- `scroll_plan`'s own `restore_cpu_frame` test is removed. Its only caller already excludes CPU frames
  (fx-picfreeze).
- `accel_backend.c` `desk_accel_settle`: the two sides made the same change; the comments are merged.
- Test model (`deskaccel_test.c` `service`): fx-gldemo2's pointer and epoch admission through a parked claim
  comes first, then fx-picfreeze's `refuse_engine` counting. The new `refuse_probe` says whether the claim
  was already held at the frame's `OFFSCREEN` query (1) or was taken after it (0). fx-picfreeze's
  `ebusy-claim` case keeps `refuse_probe=0`, so it still tests the refusal path with its assertions
  unchanged. The new case `ebusy-claim-held` (`refuse_probe=1`) checks that a claim held from the start
  costs no refused request, no failed frame and no `engine-recover`, and leaves an `engine-busy ...
  refusals=0` record. Without the split, the probe served fx-picfreeze's EBUSY case before any request was
  refused, and its assertion `engine_recovered>=1` failed.

T23 model, `DESKACCEL_ONLY=gldemo` (same case as section 4), desktop side after the merge:

| desktop | kernel | glyphs not shown in 2 s | glyph worst / avg | refused frames | engine fallbacks | whole-screen frames | watchdog actions |
| --- | --- | --- | --- | --- | --- | --- | --- |
| integration (`MERGE_HEAD`, fx-picfreeze r3) | before | 39 / 40 | - | 786 (EBUSY) | 3 | 0 | 0 |
| integration (`MERGE_HEAD`, fx-picfreeze r3) | fx-gldemo2 | 0 | 15.3 ms / 2.0 ms | 4 (EBUSY) | 3 | 0 | 0 |
| merged | before | 39 / 40 | - | 786 (EBUSY) | 0 | 0 | 0 |
| merged | fx-gldemo2 | 0 | 3.2 ms / 1.2 ms | 0 | 0 | 0 | 0 |

The kernel half is still required: without it, either desktop stays frozen. On the integration desktop, each
end of the quiet window tries the engine again and the held claim refuses it: one refused frame and one
fallback each time (`engine-recover ... quiet_ms=250, 500, 2000`). The probe prevents that.

Addition to the T23 steps (section 5, step 3) after the merge: while the cube spins, expect `[desktop]
engine-busy ... busy=1` every 2 s. A rare `engine-recover op=<copy|batch> error=16 frame=refused
action=cpu-frame` (the claim was taken during a frame) is expected. `action=reset`, `error=9` and
`display-watchdog` are not.

## Sources

- Linux DRM legacy hardware lock, `drivers/gpu/drm/drm_lock.c` (Linux 6.1): `drm_lock_take` marks a held lock
  contended (`new = old | _DRM_LOCK_CONT;`, and `_DRM_LOCK_CONT` when more than one waiter exists), so its
  holder gives it back through the kernel; `drm_legacy_idlelock_take` lets the kernel take it to wait for
  the GPU's idle. https://sources.debian.org/src/linux/6.1.8-1/drivers/gpu/drm/drm_lock.c ;
  `include/uapi/drm/drm.h`: `_DRM_LOCK_CONT 0x40000000U /**< Hardware lock is contended */`,
  https://tangled.org/tjh.dev/kernel/blob/v6.4/include/uapi/drm/drm.h
- Microsoft Windows 98 Resource Kit, chapter 24 (local `build/rskt/wrkc24_3.htm`): display minidrivers "use
  the DIB engine for all in-memory graphics operations and on-screen operations that do not pass to the
  adapter for hardware acceleration"; chapter 26 (`wrkc26_5.htm`): hardware cursor (`SwCursor`) and
  acceleration levels are separate settings.
- Windows 95 DDK, "Using the DIB Engine", https://techshelps.github.io/MSDN/WIN95DDK/HTML/S27C7.HTM ; "Cursor
  Support", https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2807.HTM
- xf86-video-savage 2.3.9 `savage_cursor.c` (cursor = CRTC registers and its own image area), as cited by
  fx-hlcursor in `fbdev.c`.
