# fx-animhw: window animations at the display refresh on real hardware

Directive: `docs/directives/fx-animhw.md`. Written 2026-11-20. Report: `build/codex/animhw-report.md` in the
lane worktree. Design record: `docs/design/window-animations.md` section 10.

## 1. Evidence (T23 upd12j, identity dc333585, build 1dd6a41d74fe)

Private files, read in place, figures only: `legacy/local/physical/upd12j/AREAREPORT.TXT` and the boot netlog
`legacy/local/physical/unknown/net/boot-000040-dc333585-40b6a4072311767a.log`.

193 `[desktop] animate` records: 95 held opens, 93 held closes, 5 without a hold. Medians:

| kind | n | fps | frame_max_us | commit_us | frames | composite_us / frame | present_us / frame | rest / frame |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| open, hold in video memory (engine_ops>0) | 48 | 41.5 | 28,000 | 7,000 | 8 | 600 | 2,845 | - |
| open, no video memory (engine_ops=0) | 47 | 37 | 28,000 | 25,000 | 8 | 667 | 5,111 | - |
| open, all held | 95 | 38 | 28,000 | 19,000 | 8 | 625 | 4,200 | 18,375 |
| close, all held | 93 | 36 | 33,000 | 11,000 | 7 | 1,600 | 4,000 | 20,000 |

"rest": span (ms) less composite, present and commit, per frame. The composite and present stages explain
about 5 ms of each 26-30 ms frame. In 42 of the 48 engine opens and 76 of the 83 engine closes, the
longest frame is not the commit.

Rates fitted on the same log (least squares, scratch scripts not kept):

- Composition. 29 `[desktop] interact kind=menu` records (engine_ops=0) give composite_us/scene_px from
  89 to 143 ns. The fit is **95 ns a pixel** (R² 0.79). The fx-deskmotion calibration (upd12e drag) was
  43.2 ns.
- Batch present of CPU-replayed WRITE records. damage_us against replay bytes gives **32 ns a byte**
  (R² 0.58). With the request count as a second variable the fit is 44 ns a byte plus 266 µs a request
  (R² 0.99). The kernel's own row present runs at 6.33 ns a byte.
- CPU contention during the self-test. The `[cpu] top=` windows logged during the area test put the
  self-test's own shell process first: `ciuki-sh#99` at 542, 386 and 474 permille (log lines 1759, 2394
  and 5823). The desktop helper processes come next at 119-316 permille, and idle is 42-135 permille. The
  shell writes the BMP screenshots: `[storage] barrier task=ciuki-shell#99 ... bytes=833024`. The desktop
  runs at the normal priority (`[cpu] task=desktop#.. class=2 base=7`). Its minimum share is 25 %
  (`task.c` SHARE_PERMILLE), and `[sched] desktop_share group_pm` reads 236-388.

## 2. Where the time goes (call chain, this tree)

**Frame.** `desktop.c` loop → `client.c desk_animation_tick` → `compositor.c desk_redraw → redraw_frame`.
Its frame time is `end - frame_begin`, and `frame_begin` comes before `hold_frame`. `composite_ns` and
`present_ns` start only after `hold_frame`, so the hold's work is in `frame_max_us` and in no stage field.

**Hold slice** (`hold_frame → hold_stage`):

1. `scene_body` composes the next slice of the window's scene into `next`, on the CPU at about 95 ns a
   pixel on the T23.
2. `hold_upload` → `accel_call(CIUKI_ACCEL_WRITE)` → kernel `grants.c accel_write`. This copies the rows
   into **one 4 KiB staging page** a band at a time. A band is one row for any window wider than 512
   pixels. Each band then goes through:
   - `copy_from_user` and `kpreempt_point`;
   - `fbdev.c fbdev_accel_write_epoch`: presenter lock, `present_begin`, `verify_writes`, `swdib_convert`;
   - `s3savage/owner.c write_rect` → `ddx.c savage_ddx_upload`. This made one upstream
     `SavageUploadToScreen` call **per row**: `exaWaitSync` (= `SavageAccelSync`), a BCI rectangle
     command, then each pixel as one uncached MMIO store (`port_bci_bulk` → `port_write`);
   - finally `savage_ddx_sync` (`SavageEXASync` = WaitIdleEmpty).

   That is a full engine idle wait per row, and one more per band.

**Bands and released pieces.** `region_each → present_box_raw → present_box_commands`. The Savage
advertises MONO, INVERT and KEYED, so this builds a batch → `fbdev_batch_execute → batch.c
display_batch_execute`:

- FILL, COPY and MONO are native. Each ends in `savage_ddx_sync`, and the batch syncs again after the
  record.
- A WRITE is refused, then `ops->sync`, `swdib_execute` (`rows_execute`, `rep movsl` into the
  write-combined frame buffer), and `batch_tile` every row. Every 0.5 ms that releases the presenter and
  calls `kpreempt_point`. Under the self-test's load, other tasks get the CPU at these points.

**Commit** (`hold_commit`):

- `hold_commit_early` queues marked COPYs from the hold's video-memory rows.
- The `next` box is `memcpy`'d into the RAM frame.
- `present_hold` copies the clean rows with the engine. Rows without video memory go to
  `present_box_raw`, which means CPU WRITE replays.

**Why the host model missed it.** The deskopen T23 profile priced the hold's ACCEL_WRITE as one request at
7.46 ns a byte. It priced composition at 43.2 ns a pixel and replays at 6.33 ns a byte. It had no per-band
cost and no competing load. On those terms every frame came out under 16.7 ms. On the hardware, during the
self-test, the same work ran at the rates of section 1. Each frame also composed its slice whatever the
slice cost (`budget = left / frames_left`), and a close or minimise front-loaded its slices into
DESK_HOLD_ASAP_FRAMES (4) refreshes.

## 3. Sources (researched 2026-11-20)

- Microsoft Learn, DrawAnimatedRects:
  https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-drawanimatedrects. The
  IDANI_CAPTION caption animates from lprcFrom to lprcTo, "similar to minimizing or maximizing a window".
  An older reference (https://techshelps.github.io/Win32/html/nh615y.htm) calls idAni reserved. No
  source documents frames or timing. Windows 98 draws a caption, not the window's content. CiukiOS's
  caption bands are this form already (window-animations.md section 3): no window image is scaled or
  redrawn per frame. **So the outline-versus-content question does not apply. The cost is the hold
  (fx-deskopen: zoom before show, one-piece window), which the owner's rules keep.**
- The Windows 98 Resource Kit (`build/rskt`, searched for "animat" and "minimiz") has no statement on the
  minimise animation's drawing. Its pages mention the boot logo, Active Desktop and DirectAnimation. Wine
  stubs DrawAnimatedRects (FIXME), as noted in window-animations.md section 2.
- xf86-video-savage 2.3.9 `src/savage_exa.c` SavageUploadToScreen (433-561):
  - one `exaWaitSync`;
  - `WaitQueue(psav, 6)` for the six command words only;
  - then every row of the box in **one** BCI rectangle command;
  - `BCI_RESET` at 120 KiB;
  - `exaMarkSync` at the end, with no idle wait (`/*exaWaitSync(...)*/` commented out upstream).
  Kernel copy: `third_party/xf86-video-savage-2.3.9/ciuki/entrypoints.inc` 5838-5965.
- xorg-server 1.7.7 `exa/exa.c` exaMarkSync/exaWaitSync (1058-1085): the driver syncs only before CPU
  access. `exa/exa_migration_classic.c` exaMemcpyBox (48-63): the CPU row copy that EXA falls back to.
- Linux v6.1 `drivers/gpu/drm/savage/savage_bci.c` savage_bci_wait_fifo_s4: waits for FIFO space, not for
  idle, per packet. This is cited in `s3savage/owner.c`, which bounds its own FIFO waits the same way.
- Microsoft Learn "Multimedia Class Scheduler Service" and "Scheduling Priorities" (already cited in
  `task.c` f1-101) say how Windows keeps a compositor or audio feeder ahead of normal threads. That is
  relevant to decision 1 below.

## 4. Changes

1. **Slices bounded by measured time** (`compositor.c` hold_fit, hold_rate, `desk_hold_pending`):
   - Each frame composes and uploads only what fits in DESK_HOLD_FRAME_NS (13/16 of a refresh) beside the
     frame's other work.
   - "Other work" is the frames' total less their slice, smoothed; before any frame is measured it is
     the first frame's own damage at the slice rate.
   - The slice rate is measured in wall time on the machine (stage plus upload), so preemption is
     included. It is learned across holds and seeded at 260 ns a pixel.
   - A zoom whose slices are not done waits at its end position, one frame a refresh, for at most
     DESK_ANIM_EXTEND_NS (250 ms). `desk_frame_due` and `desktop.c desktop_pause_ns` schedule those
     slice-only frames.
   - The commit stays one frame. Nothing reaches the screen early.
2. **Video memory for the hold in 16-row steps, not eighths** (`hold_vram`). A 656x477 box now fits
   whole. Its commit is one engine copy (model 9.7 → 5.8 ms).
3. **Savage upload as EXA calls it** (`s3savage/ddx.c savage_ddx_upload`). Rows that are whole DWORDs
   from an aligned source go to UploadToScreen several at a time: one rectangle command and one
   exaWaitSync for up to 1024 words, as `grants.c`'s 4 KiB band already sends for a 1024-pixel row.
   Before, each row had its own command and its own idle wait. Other rows keep the padded row path.
   This helps uploads narrower than 512 pixels. Wider rows were one row a band already.
4. **Record**: `[desktop] animate ... hold_us= gap_max_us= cpu_us= extend_ms=`. These are the slices with
   their upload, the longest gap between two frames, the desktop process's CPU time over the record
   (CLOCK_PROCESS_CPUTIME_ID), and the zoom's wait for its slices.

## 5. Host model calibrated with the T23 figures (`deskaccel_test.c` t23hw profile)

Profile: composition 95 ns a pixel and replay 32 ns a byte (section 1). ACCEL_WRITE costs 40 ns a byte of
host data plus 30 µs per 4 KiB band, modelled as `grants.c` cuts the request. The last two are fitted:
on HEAD 27dbd0c44 they reproduce the self-test's close of a program window (the 656x477 CiukNote window of
the upd12j shots) at 50 fps with 28.8 ms frames. Hardware: 36 fps, 33 ms. The model's opens stay faster
than the hardware's (62 against 38 fps). The model has no competing process. On the hardware the opened
program's own start-up and the harness share the CPU (section 1).

`DESKACCEL_ONLY=animhw`, fps / frame_max_us of each record:

| animation | HEAD 27dbd0c44 | this change | gate |
| --- | --- | --- | --- |
| open 656x477 | 62 / 11,902 | 63 / 12,280 | yes |
| close 656x477 | 50 / 28,825 | 61 / 15,539 | yes |
| minimise 656x477 | 47 / 35,454 | 59 / 13,653 | yes |
| restore 656x477 | 57 / 18,282 | 60 / 13,198 | yes |
| open 608x455 | 64 / 12,246 | 64 / 12,246 | yes |
| close 608x455 | 50 / 26,305 | 61 / 15,246 | yes |
| open 800x600 | 58 / 22,003 | 59 / 18,949 | reported |
| close 800x600 | 36 / 42,453 | 55 / 18,949 | reported |
| minimise 800x600 | 38 / 47,098 | 57 / 13,454 | reported |
| restore 800x600 | 53 / 22,003 | 56 / 18,949 | reported |
| maximise | 44 / 41,556 | 53 / 35,927 | reported |
| restore from maximise | 41 / 36,263 | 55 / 30,504 | reported |

Gate (`PASS fx-animhw calibrated T23 profile`): fps ≥ 55 and every frame ≤ 16.7 ms for the gated rows.
HEAD misses 4 of the 6 gated rows. In the 800x600 rows every frame but the commit is within a refresh.
The commit presents with the CPU the box rows that the 512 free off-screen rows beside the locked
wallpaper cannot hold (decision 2).

## 6. Expected T23 records

- Self-test program windows (up to about 660x500): `[desktop] animate kind=open|close ... fps=55-63
  frame_max_us<=16700 held=1 commit_us=4000-10000 hold_us≈100000 extend_ms=0-100`.
- Under the harness's load, the measured slice rate rises. The zoom then waits longer (`extend_ms`)
  instead of making frames longer. `cpu_us` against `ms`, and `gap_max_us`, show how much of the span
  the desktop was not running.
- 800x600 and maximise: commit frames of 19-36 ms until decision 2.

## 7. Decisions needed (lead)

1. **Desktop scheduling during an animation.** The self-test's shell (screenshots) and the program being
   opened run at the desktop's priority, and the desktop is guaranteed only 25 %. Windows keeps its
   compositor ahead through MMCSS and priority boosts. A bounded boost for the desktop while an animation
   runs would be a kernel `task.c` change on the model of the f1-101 audio producer boost. The
   alternative is a harness that does not write screenshots while it measures an animation.
2. **Boxes taller than the free off-screen rows** (800x600 windows, maximise). The options:
   - lend the locked wallpaper's rows to the hold and re-upload the wallpaper lazily afterwards;
   - give the hold a CPU write-combined path into off-screen video memory (exaMemcpyBox, about 4×
     cheaper than BCI host data per byte);
   - accept 19-36 ms commit frames for those.
3. **Extension.** The zoom may wait up to 250 ms at its end (DESK_ANIM_EXTEND_NS). The animate record's
   `ms` and `fps` include those frames.
