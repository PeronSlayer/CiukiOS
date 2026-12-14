# fx-savprobe: the Savage 3D qualification refused a working engine on wall time

Directive `docs/directives/fx-savprobe.md`, 2026-12-03. Host evidence only; the trial-machine records to look for are
listed at the end.

## Facts from the trial machine (Savage/IX-MV 5333:8c2e, private logs, read in place)

- Package upd13c, one boot: the boot-time qualification ends with error -110 in its minimum phase (one triangle, one
  copy, 24 packets, engine idle); the second run after the first mode change qualifies (three rounds, 70 packets).
- Package upd13d, two boots: every run ends with error -110.
  - Boot-time runs: after the first round, as on upd13c.
  - Runs after the mode change: after the third round's draw and copy (70 packets, three triangles, three copies), the
    first two rounds' results recorded without a failed check. The total read time (48.6 ms and 55.5 ms) is below the
    read time of the upd13c run that qualified (64.6 ms).
  - Run at the game's start (800x600, 16 bpp): the colour clear step takes 24.7 ms and completes (its event is
    observed, status idle, FIFO empty); the next step, the depth clear, is refused 2 us later with -110 before any word
    is written. Four packets in all.
- In every case the status register reads idle with an empty FIFO, the BCI event counter has advanced, no hang or
  reset is recorded, and the sampled pixels of the draw and the copy are right.

## Cause

The Savage 3D code is the same in both packages (`git diff db7d46ed6..9c0fdbf10` on `savage3d.c`, `savage3d_owner.c`
and `owner.c` changes no wait, bound or probe step). The refusals come from two wall-clock gates of CiukiOS, not from
the device:

1. `savage3d.c`, qualification CPU windows (`guards`, `probe_read`, `probe_sample`, `read_resource`, `sweep_sample`,
   `sweep_seed`): a window of at most 128 aperture or guard reads on a proven-idle engine returned `-ETIMEDOUT` when
   its wall time reached 1000 us, although every read had completed and every value had been checked. One interrupt,
   SMI or bus delay of a millisecond beside any of the about 770 windows of a run was enough. This is failure phase 8.
2. `savage3d.c` `packet()` and `draw_stream()`: a command was refused when 20 ms had passed since the job's engine
   window began, whatever the engine had completed meanwhile. A first clear of 24.7 ms after a mode change, completed
   and observed, made the next command a timeout. This is failure phase 3. `owner.c` `send_bci_domain()` in addition
   waited for a 3D packet's completion with the 20 ms bound of a 2D fill, so one wait of that length would have reset
   a working engine (the same file already records that defect for 3D streams, fixed there by `RENDER3D_WAIT_US`).

The gates were always marginal (upd13c fails its boot-time run the same way). On upd13d the desktop does more
engine and interrupt work around the run (resident primary, offscreen flips, the fullscreen black handoff), so a
late window or a slow first command is met on every run. Those paths do not share engine state with the probe:
`fbdev_render3d_enter()` takes the presenter, refuses while a change, batch or accelerated operation is in flight,
and waits for the 2D engine (`acceleration->sync`) before the probe's first word; the wait is charged to `enter_us`.

## Sources

- AGENTS.md, driver method rule 1: a device is refused on real faults (hangs, timeouts of the device itself, bus
  errors), not on measurements of a software model.
- Linux v6.1 `drivers/gpu/drm/savage/savage_bci.c` (local copy `third_party/linux-savage-drm/savage_bci.c`, lines
  43-44, 53-176): `SAVAGE_DEFAULT_USEC_TIMEOUT` 1 s for every FIFO wait, `SAVAGE_EVENT_USEC_TIMEOUT` 5 s for the event
  wait; each loop reads the status or event, then `udelay(1)`; a timeout is decided after the last read.
  <https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/drivers/gpu/drm/savage/savage_bci.c?h=v6.1.100>
- xf86-video-savage 2.3.9 (local copy `third_party/xf86-video-savage-2.3.9/upstream/src`): `savage_exa.c`
  `SavageEXASync` calls `WaitIdleEmpty`, after which the CPU reads and writes video memory with no clock;
  `savage_regs.h` line 210 `MAXLOOP 0xffffff` status reads per wait.
  <https://gitlab.freedesktop.org/xorg/driver/xf86-video-savage/-/tree/xf86-video-savage-2.3.9/src>

## Decisions

- A completed qualification CPU window that reached 1 ms is counted (`late_windows`, `late_window_us`) and the work
  continues with the next window (`savage3d.c` `cpu_window`). The checkpoint between windows still yields with every
  borrowed register restored and still applies the phase and total budgets. Guard values, tile-register readback and
  state restoration are checked as before. One window that used a whole hardware phase allowance
  (`SAVAGE3D_PROBE_PHASE_US`, 500 ms) is refused as a bus that does not answer.
- In a qualification a completed packet restarts the engine window (`packet()`), and the window between two commands
  is the phase allowance (`slice_expired`). A runtime job keeps its 20 ms window: it holds the presenter.
- A 3D packet's completion is waited for with the bound of a 3D stream, `RENDER3D_WAIT_US` (500 ms, inside upstream's
  1 s and 5 s), and one last read after the deadline; no yield or sleep inside it. An engine that never completes is
  contained by `render3d_hang` (CR66 reset) as before, after 500 ms instead of 20 ms.
- A timed idle wait (`wait_idle_budget`) ends on a last status read taken after its bound, never on the clock alone.
- New record after the cost records of every run: `[3d] probe windows late=<n> max_us=<us> limit_us=1000
  refused_at_us=500000`. `apps/hwreport/log_schema.inc` is regenerated for it.
- Changed test expectations: `savage3d_transport_test.c` `clear_completion` (a 3D clear that completes after 20005 us,
  25 ms or 499995 us is admitted; 505 ms and never are contained hangs; the bounds of the failing cases follow
  `RENDER3D_WAIT_US`).

## Host evidence

- New regression `tests/host/savage3d_savprobe.inc` (backend test, mode `savprobe`; `test_render3d.py`
  `test_savprobe_wall_time_is_not_a_fault`), production `owner.c` and `savage3d.c`, paced as the worker:
  one guard window of 1100 us, one aperture window of 4551 us, 25 ms after a completed clear, and every clear busy for
  25 ms all qualify with three draws and copies; a clear that never completes is a contained hang (-5); a guard
  window of 501 ms is refused (-110) without quarantine.
- On the driver sources of `9c0fdbf10` the first case ends with -110 and no draw (the test stops there).
- Suite results are in the implementation report of the lane.

## Still to confirm on the trial machine

- `[3d] probe result=qualified reason=command_completion_guards_restore error=0 hardware=1 phase=0` after the first
  mode change, and `[3d] probe windows late=... max_us=...` with it (a non-zero `late` is the event that used to refuse).
- At the game's start: `[gl] mesa phase=open result=opened` and `[display] present_lease=first-frame ... path=direct`.
- The boot-time run is expected to qualify as well; if it still ends blocked, its `phase`, `error` and the
  `probe windows` record say which gate remains.

## Trial machine, package upd13e (fx-savprobe2, lead fix, 2026-12-04)

Facts from the boot after the installation (boot 120, identity 1b411ea3, private logs read in place):

- The boot-time run overran its minimum phase by boot contention (1.91 s, of which 1.90 s in two yields at P_IDLE),
  was classified as contention, cleared its marker and was deferred (`retry_ms=10000`). No late window.
- The retry ran 10 s later while sshd, the log reader started by the deploy tool and the desktop's link scan were
  running. Its minimum phase took 639 ms: engine 373 ms (370 ms of it in the first register step of the job, a
  single MMIO save, so preemption of the P_IDLE worker, not engine time), reads 251 ms, 41 yields of 47 ms in all,
  14 late windows (longest 141 ms, counted, none refused). It ended `blocked reason=budget_phase marker=retained`.
- The engine was idle with the event counter advanced, and the sampled draw and copy pixels were right.

Cause:

1. `savage3d_owner.c` `probe_retried` was set by the first deferral and never reset: one deferred retry served
   the whole boot, every mode included, so the retry's overrun was final.
2. An overrun counted as contention only if half the phase time had been given away in the probe's own yields
   (`phase_yield_us*2`). Preemption by other runnable tasks is not a yield, so an overrun of a P_IDLE worker that
   was simply not scheduled was treated as a possible device stall, and its marker was kept.
3. A BEGIN left by an earlier attempt (`marker_retained`) was never cleared, even by an attempt that qualified;
   the existing comment at `marker_retryable` already records that a marker left behind after a clean outcome
   refuses 3D on every later boot.

Decisions (AGENTS.md driver rule 1: the code ran to the end on a restored, idle engine, so nothing froze and
nothing hung; the device is judged on its own waits and on the restore, not on the scheduler):

- Every phase overrun is a contention candidate; it is contention when the attempt ends with the engine restored
  and idle (`engine_restored()`), no hang detected, the device neither lost nor refused. Contention always clears
  the marker.
- A contended attempt is retried up to `SAVAGE3D_PROBE_RETRIES` (6) times, 10 s apart, per worker; the counter is
  reset when a worker starts, and every mode change starts a worker. After the last retry the result is
  `blocked` with the marker cleared, so the next mode or boot probes again.
- An attempt that qualifies, or is contended on a restored engine, also clears a BEGIN kept by an earlier attempt.
- The contention record now names the retry it schedules (`retry=<n>`, 0 when none is left);
  `apps/hwreport/log_schema.inc` is regenerated.
- Unchanged: a hang (`hang_gate`), a lost or refused device and a total-budget overrun keep their outcomes and
  markers; the 20 s total budget still bounds a stalled probe.

Host evidence: `savage3d_owner_test.c` variant 15 (every attempt overruns its phase by 600 ms while a marker is
present) now runs 1 + 6 attempts, each clearing its marker, 6 retry sleeps, final marker absent; variant 2 (a BEGIN
from an earlier attempt, minimum qualified) asserts the BEGIN is cleared. Variants 28 and 64 (one contended
overrun, the retry qualifies) are unchanged.

To confirm on the trial machine: `[3d] probe result=qualified ... hardware=1` within the first minute after the
desktop appears (a `phase=contended ... retry=<n>` line before it is expected under load), and at the game's start
`[gl] mesa phase=open result=opened` with `path=direct`.
