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
