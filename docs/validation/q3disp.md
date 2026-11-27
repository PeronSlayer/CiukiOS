# fx-q3disp: display worker busy-polling the GPU under a GL lease

Date: 2026-11-19. Build under test: trial build 5d2ebc6c (integration
752b97107); worktree branch `wt/q3disp` at the integration head (with the
fx-hlmenu `INPUT_LEASE_ROUTE` dispatch fix).

## Evidence (trial-machine serial log, private, read in place)

Quake III on a hardware GL lease, 800x600x16, SuperSavage (5333:8c2e),
COB of 32768 entries, `present_overlap=1`, AGP texture heap on:

- `[3d] cpu ... display_us=446717-759555` in every gameplay second;
  `[3d] tasks ... k:display-#108:0/486-674` (kernel time of the display
  worker, `display-watchdog`, which runs the Win32 3D/DRM jobs:
  `display_worker_task()` in `core/display.c`).
- `[3d] driver ... submit_us=430000-620000 fifo_wait_us=330000-473000
  fence_poll_us=100000-220000`; in the menu seconds (47-50 fps)
  `fence_poll_us=390000-611000`.
- `[3d] queue transport=pio ring=7-10 ring_max=10 fifo_avg=32655-32784
  fifo_max=32812-32821 stalls=18880-58762 cob_entries=32768`.
- `[3d] gpu ... busy_us=860971-1020907 bound=gpu`, frames 15-21 a second
  with steady intervals (48.9 ms or 66.3 ms): the engine is the limit.
- The game's thread is blocked in `Render3D` (op 514.12) meanwhile
  (`[win32] activity ... blocked_ms=741 longest=Render3D:514:12`).

The same shape is already in the older `q3-upd11-1146.log` (display_us
average 287 ms/s, `k:display-#95:0/535`): it is not a regression of the
night's flip/vblank merges. No vertical-retrace wait is on the GL path:
Mesa 7.11.2 savage has none (`savageioctl.c` `savageSwapBuffers` waits only
the previous swap's event), the swap is the X.Org EXA copy queued in the
BCI stream (`present method=blit reason=drm-swap`), and the lease flip
(`fbdev_flip_*`, `display_present.c`) is refused for 3D leases
(`present flip=refused method=vbe error=-16`, once per lease grant, not per
frame). `transport=pio` is the existing fake-DMA transport (Linux
`savage_fake_dma_flush`, BCI writes through the COB), unchanged since
fx-savagecob; no change moved it.

## Root cause

`src/kernel/drivers/video/s3savage/owner.c` waits for GPU backpressure by
reading MM48C60 or the event tag every `POLL_US` (5 us) with a TSC delay in
between, and yields the presenter only after 20 ms of a wait:

- `fifo_space` (credit for the BCI + COB): with the COB full it found a
  few free entries per read and refilled them, polling for the whole
  GPU-bound frame (tens of thousands of `stalls` a second);
- `savage2d_drm_wait` (the swap event Mesa waits on, ring-full waits);
- `wait_idle_budget` (the final idle of a stream or `savage2d_drm_finish`).

Linux v6.1 does the same busy loops (`savage_bci.c`
`savage_bci_wait_fifo_s4`, `savage_bci_wait_event_reg`: `DRM_UDELAY(1)`),
but there it is the game's own ioctl in a preemptible kernel. Here it is a
separate kernel task on the single CPU beside the game's other thread, the
desktop (mouse while the route is not armed), audio and input, so the GPU
time became display-worker CPU time.

## Fix (whole class: every runtime Savage 3D wait, every leased game)

Sources: Linux `Documentation/timers/delay_sleep_functions.rst` (formerly
`timers-howto.txt`: udelay only for microsecond waits, usleep_range/msleep
for longer ones,
https://docs.kernel.org/timers/delay_sleep_functions.html); i915
`wait_for()` (drivers/gpu/drm/i915/i915_utils.h: a short atomic spin, then
`usleep_range` with exponential backoff); Linux v6.1 `savage_bci.c` for the
admission threshold (`used <= cob_size + 32 - n`) and the bounds
(`SAVAGE_DEFAULT_USEC_TIMEOUT`, `SAVAGE_EVENT_USEC_TIMEOUT`), unchanged.

- New engine hook `stream_sleep` (savage2d.h), set only together with
  `stream_yield` by the runtime jobs (`savage3d.c` `draw_stream` runtime
  path and `savage3d_mesa_queue` setup, cleared where `stream_yield` is
  cleared). The 3D owner's `job_sleep` calls the new
  `fbdev_render3d_sleep()` (`drivers/fbdev.c`): like
  `fbdev_render3d_yield` it releases only the presenter (drawing claim and
  `accel_inflight` kept), then `task_sleep_ms(1)`.
- `fifo_space`: when a runtime wait finds the queue more than half full
  (only possible with a COB), it sleeps one tick per read until the queue
  has drained to half, then returns and the stream refills in one burst
  (low-water mark held at most 50 ms, then any credit is taken). Half a
  COB is 16400 words, at least 13 ms of engine work at the fastest rate the
  trial log shows, so the engine never starves across a tick.
- `savage2d_drm_wait` and the untimed `wait_idle_budget`: 200 us of the
  old polling (a frame about to finish is not delayed), then one sleep per
  tick.
- Everything else is unchanged: the same deadlines (`RENDER3D_WAIT_US`
  from the queue call or batch), read caps, final observation and
  `render3d_hang` containment. Qualification, probes and 2D waits never
  sleep (no hook). A hook that refuses, or a clock that did not move, falls
  back to the old `POLL_US` pacing (host fixtures without fbdev).
- New periodic record per Mesa client second:
  `[3d] sleep pid=N fifo_sleeps=A fence_sleeps=B idle_sleeps=C sleep_us=D`.

Other families: the ported Linux DRM waits of Rage 128 (CCE, `DRM_UDELAY`
loops), and the i810/SiS/MGA/UniChrome glue are not changed here; they use
real DMA rings and none of them is the trial machine's chip. They are the
next members of this class if their `[3d] cpu display_us` shows the same
shape.

## Also fixed

`tests/host/savage2d_test.c` and `tests/host/display_present_frames_test.c`
still used the fbdev flip state's old name `flip` (renamed `lease_flip` by
the q3gl16/hlsoft merge, ceeb5f6ad): the savage2d fixture, and with it
`test_mesa_savage.py`'s FIFO and COB tests, did not build on the
integration head.

## Tests

- `tests/host/savage_cob_test.c` `sleep_model` (timed bus/GPU model,
  production `owner.c`): GPU-bound (90 ms GPU), trial-like (45 ms) and
  fence-bound (30 ms) frames keep their frame time within 2 % + 1 tick,
  and the busy poll falls from 25-74 % of the run to under 5 %
  (model figures: gpu_bound poll 1231002 us -> 8098 us, trial_like
  248338 -> 6600, fence_bound 192839 -> 6953); CPU-bound frames never
  sleep; a refusing hook keeps the old poll; a GPU that never drains is
  still contained (`render3d_hang`) at the 3D bound. It does not build on
  the old code (no `stream_sleep`).
- `tests/host/mesa_perf_records_test.c`: the `[3d] sleep` record and its
  bases.
- `tests/host/savage3d_owner_test.c`: the production owner registers
  `job_sleep` with `job_yield`.
