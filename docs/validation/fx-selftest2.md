# fx-selftest2: the self-test checks the basics a working OS must keep

Directive: [fx-selftest2](../directives/fx-selftest2.md). Research and implementation
2026-10-30 (Claude Opus agent for the lead; Codex out of usage). Host evidence only: the
thresholds below come from the owner's real-hardware trial of image `bfb587cd` (hardware image
`74f361b1`, capture `legacy/local/physical/74f361b1/serial.log`, private, read in place) and must
be confirmed on the next real-hardware run. The check table, bounds and report format are in
[self-test](../design/self-test.md).

## What the trial showed, and what the self-test missed

The fx-selftest run reports each subsystem once, early. Everything the owner found broke later,
after the hardware paths had run:

- the Savage 3D probe refused with `state_unreadable`, the 3D owner quarantined the 2D engine,
  every later accelerator stop was refused, and from then on 125 desktop records read
  `caps=0 vram_rows=0 pointer=sw` ([fx-accellost](fx-accellost.md));
- a frozen hardware cursor stayed visible beside the software pointer;
- every later full-screen and Win32 lease mode set failed at `framebuffer-begin` with EIO
  (Quake III Demo: `mode=274` and `mode=273`, capture lines 99152-99231);
- every small Win32 read of the 46 MB Quake III Demo archive walked its whole FAT chain,
  160-340 ms each ([fx-chainwalk](fx-chainwalk.md));
- the 211 `[cpu]` windows of the capture: idle 0-782 per mille (776-782 while the desktop was
  idle), device 47-199 (median 126), IRQ 12-25, context switches 3,557-20,700 a second (median
  7,372); the boot log wrote 412,712,960 bytes in 12,595 writes over the session, about 32 KiB/s
  ([fx-t23noise](fx-t23noise.md)).

## Order (directive item 1)

Phase 2 now runs `display.3d_qualification` (forced, awaited), `display.gl_draw`,
`display.2d_engine`, the guest-less full screens 101h and 13h, `display.vbe_state`, the DOS box
with its 13h and 101h full screens, then **`display.win32_mode`**, **`display.accel_after`**,
**`display.pointer`** and **`desktop.frame_time`** (while the self-test's DOS box is still open:
it is the window that moves), `dos.return`, ..., `storage.ata`, **`storage.large_read`**,
`security.kdf`, **`system.idle`**, `serial.records`, `memory.end`. Phase 2 has 35 checks, so
`PHASE_MAX` is 40; the bounds add 114 s (713 s worst case, twelve minutes documented).

## 1. Acceleration survives the hardware paths

- **Win32-style mode set.** `display_present_selftest` (core/display_present.c) is the display
  half of `grant()`/`revoke()` without a client: the lease's `transfer` exclusion,
  `grants_display_suspend(true)` (retried 2 s while a desktop present is in flight),
  `fbdev_cursor_hide`, `display_set_for_present(desktop, mode, delegated=true)` (the same native
  provider or firmware path a lease takes), `render3d_native_prepare`, a 500 ms hold, the desktop
  mode back, resume and `display_present_returned()`. The directive names 1024x768x32, but
  `display_set_for_present` returns at once for the desktop's own layout (T23: 118h is the
  desktop), so the check takes the first listed mode that differs: 1024x768x32, then 640x480x32
  (112h) and 640x480x16 (111h), the two leases Quake III Demo was refused in the trial.
- **The evidence.** The failures were only `klog` text. `fbdev_selftest` (drivers/fbdev.c) now
  keeps counters, under the presenter: permanent blocks, quarantine latches, accelerator stop
  failures by continuation (`refused`, `refused-unsafe`, `abandon`, and the last errno), recovery
  attempts (scheduled, refused, the last trigger, reason and errno). `display_selftest_info` counts
  every `[display] mode_failure` and keeps the last mode, stage and errno. The bound driver's new
  optional `display_driver.evidence` hook adds its own: Savage reports its bounded stop resets
  (`stop_reset`, last error) and recoveries. `render3d_qualification_report` now carries the failed
  phase's `expected`/`actual`, which for `state_unreadable` are the MMIO register and its value.
- **The desktop's view.** The kernel cannot see the desktop's capability cache, VRAM rows or
  pointer owner, which were the visible damage. The desktop answers `accel-state` (a new reason
  of the existing device row `0x7F000`, the `registry-backup` hand-off) after two full-screen
  damage frames: every frame re-queries the engine and relearns the offscreen rows
  (compositor.c, f2-92), so a recovered engine is seen.
- **Verdict.** FAIL `abandoned`, `quarantined` (now), `stop_failed`, `mode_set_failed`,
  `quarantined_during_run` (a latch, block or recovery since the run began: a recovered engine
  still had a fault), `not_accelerated`, `no_desktop_answer`, `desktop_unaccelerated`,
  `no_vram_cache` (the kernel offers rows, the desktop has none), `software_pointer` (the engine
  offers the cursor, the desktop draws in software). The result line carries `stop_error` and
  `r3d=<reason>:<register>:<value>`; the Details carry the stop-reset error, the last mode failure
  and the last recovery attempt.

## 2. Pointer integrity

- **Source.** X.Org `savage_cursor.c` `SavageHideCursor`/`SavageShowCursor`: CR45 bit 0 enables
  the hardware cursor; `savage2d.c` `cursor_show` already writes that bit and reads it back
  ([fx-accellost](fx-accellost.md) "Sources and decisions"). S3
  [Savage4 Registers RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf): CR38/CR39
  are the register lock keys `start_chip_config` writes (48h/A0h).
- **Decision.** No new register: the Savage `evidence` hook reads CR45 bit 0 with the driver's
  own `port_cr_read`, under the presenter (which excludes the desktop's cursor requests). With its
  VGA port lease (an activation, or a 3D quarantine that still owes the hide) that is
  `cursor_show`'s read. Without it (the engine abandoned or stopped) the colour ports are claimed
  for the read alone, like `stop_reset`; an owner's conflict leaves them alone (`-EBUSY`, SKIP
  `cursor_unreadable`). Since a firmware mode set may have locked the extensions again, that path
  saves CR38/CR39, sets the keys as at start and restores them, as
  `savage2d_hardware_sweep` does. A mode change, an engine request between its slices, a 3D
  preparation or a batch owner keeps the read out (`-EBUSY`). Drivers without the hook SKIP
  `no_readback`.
- **Verdict.** The desktop's `pointer` (or, without an answer and without the cursor capability,
  necessarily software). FAIL `hw_cursor_visible` for a software or `hiding` pointer with the
  cursor enabled (the trial's frozen copy); FAIL `hw_cursor_hidden` for a shown hardware pointer
  with it disabled (no pointer at all).

## 3. Desktop frame time

- **Script.** `apps/desktop/selftest_frames.c` (the `frame-test` reason): four full-screen damage
  frames, then the topmost ordinary window moved 24 pixels a frame across the wider free side for
  up to 16 frames and put back. The figures are per-frame means of the compositor's own
  `desk_frame_stats` deltas (`composite_ns`, `present_ns`, `accel_copies`, `lfb_bytes`), the same
  counters as the `[desktop] accel` record. A script ends after 10 s (`complete=0`). The answer fits
  `sys_debug_write`'s 240 bytes.
- **Figures from the trial.** The only accelerated windows of the capture: 58 frames, composite
  228 ms and present 272 ms, 3.9 + 4.7 ms per frame (the directive's "about 4 ms"), 32 kpx per
  frame; 11 start-up frames at 354 kpx: 40.5 + 24.6 ms. Composition ran at 8.2 px/us with the
  engine and 8.5 px/us without it (fx-accellost), so a full 1024x768 frame costs about 96 ms of
  CPU composition on both paths; software upload ran at 22-65 MB/s (about 64-140 ms for the
  3.1 MB frame). The software full frame is therefore about 200 ms; an accelerated one is still
  composition-bound unless its rows come from the VRAM cache.
- **Move bound: 16,667 us per frame** (composite plus present; `DESK_FRAME_NS`, the desktop's own
  60 Hz budget, against which it counts overruns). With the engine a move is one screen copy plus
  the exposed strip (trial: 8.6 ms per frame for mixed frames; host model: 28 KB uploaded per frame
  for a 166x147 window). In software both outer boxes are uploaded again (host model: 126 KB per
  frame, 4.4 times as much; fx-26's T23 model: 34-71 ms per frame for an 800x560 drag), so the bound
  sits about twice above the healthy figure and twice below the software one.
- **Full-frame bound: 0.5 us per pixel** (393 ms at 1024x768). Composition dominates both paths,
  so a full frame cannot separate them; the bound catches a full-frame path at twice the software
  cost (a lost write-combining mapping, a per-pixel present).

## 4. Large-file read cost

- **File.** The largest file on `C:`, found by a depth-first walk (four levels, 6,000 entries,
  5 s): `\WINDOWS\SYSTEM\FluidR3_GM.sf2`, 148,398,306 bytes (36,231 clusters of 4 KiB) in the
  canonical image (`build-manifest.json` payloads). No temporary file is written. A disk without a
  1 MiB file SKIPs `no_large_file`.
- **Paths.** Native: `px_open_locked` (kernel subject) on the namespace root, `file_io_locked`
  positioned read, `file_description_close`: the description path of native read, Win32
  `ReadFile` and the section endpoint, where fx-chainwalk shares runs per `px_node`. DOS, in a run
  whose `dos.window` started a VM: `vfs_open`/`vfs_seek`/`vfs_read`/`vfs_close` on a kernel
  `vfs_table`, the legacy table path that serves the DOS VM's INT 21h 3Fh and the unified IFS
  (`read_impl`; `tests/host/fs/chaincache_paths.c` drives it the same way). The guest itself is not
  involved.
- **Measure.** 48 open, seek, 28-byte read (the trial's Warcraft II read) and close cycles, 4 KiB
  apart backwards from the end. Chain steps are the read's own FAT link decodes: the check enters a
  request scope with its `fs_read_evidence` around the read only, so the open's directory walk is
  not counted (fx-chaincache, `fs_read_chain_step`). The first cycle may learn the chain
  (`*_cold_steps`).
- **Bounds.** A reopen above **32 steps** fails (`*_reopen_walk`): fx-chainwalk round 1 leaves a
  contiguous file at 0 steps on the native path; round 2 (`wt/fx-chainwalk2`, in progress) bounds a
  DOS/IFS reopen of a regular file at 2 and of a fragmented file at one 32-cluster checkpoint
  stride (`POINT_WALK`). A read above **100 ms** fails (`*_slow_read`): the trial's broken reads
  took 160-340 ms; a bounded walk plus one uncached cluster on the IBM-DJSA-220 is about 20 ms.
  Two reopens over the bound stop that path (a whole-chain walk costs up to 340 ms each).
- **Expected now.** With round 1 only, the DOS path still walks the whole chain on every reopen,
  so `storage.large_read` FAILs `dos_reopen_walk` until round 2 is merged; that is the class the
  directive asks to see.

## 5. Idle cost

- **Source of the figures.** `cpu_totals_snapshot` (core/cpustat.c) returns the cumulative sums
  of the very counters the `[cpu]` window record publishes (class cycles of `charge()`, IRQ cycles,
  switches), adding each closed window at the reset in `cpu_emit` and the open window's partial.
  The check takes two snapshots 10 s apart, after the boot log's queue drained (at most 5 s) and
  2 s of quiet; the boot-log bytes are `bootlog_stats.bytes_written`.
- **Reference.** Windows 98 Resource Kit, chapter 26 (System Monitor, `wrkc26_9.htm`, read in place
  from the owner's media): "If values for Kernel: Processor Usage (%) are high even when the user is
  not working, check to see which application might be keeping it busy." Microsoft's
  [Windows 2000 Resource Kit](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-2000-server/cc938613(v%3Dtechnet.10))
  calls 300 context switches a second per processor moderate and 1,000 or more high.
- **Bounds.**
  - idle at least **850 per mille** (trial 776-782 idle);
  - device work at most **50 per mille** (trial median 126; one of 211 windows had 47; the
    fx-t23noise quiet hour is 422 aligned writes, about 1.4 per mille of barrier time);
  - at most **3,000 switches a second** (every trial window had 3,557 or more, the idle ones about
    7,300; three times Microsoft's "high", so a FAIL is a defect, not a tuning question; the idle
    desktop's own 10 ms service wait is about 200 a second, f2-86);
  - at most **64 KiB of boot log in the window** (trial about 320 KiB per 10 s; the fx-t23noise quiet
    hour is 2.38 MB, about 6.6 KB per 10 s in 4 KiB-aligned writes).

  Every exceeded bound is named in the reason (`device_work,switch_rate,log_volume,idle_low` for
  the trial).

## 6. Summary

The notice keeps its form and counts the new checks; `selftest_report.py` adds one line,
`Basics: <id> PASS|FAIL|SKIP (<reason>)` for the six checks, under the totals.

## Safety

No new file is written (the large file is read, deny none). `display.win32_mode` restores the
exact desktop layout like the other mode checks. `desktop.frame_time` moves only the self-test's
DOS box and puts it back. The cursor read-back writes only the extension keys it restores, and
only when it had to claim the ports. Nothing powers off.

## Host evidence

- `selftest_checks_test.c`: T23 profile 39 PASS and 1 SKIP of 40; bare machine 36 SKIP; the whole
  table in the trial's state (each basic FAILs with its reason; `TRIAL.LOG` feeds the parser);
  40 trial, threshold and skip cases at the edges (16,667/16,668 us; 393,216/393,217 us; 32/33 steps;
  100/101 ms; 850/849, 50/51, 3,000/3,001, 65,536/65,537); the DOS path after a DOS VM run.
- `savage_accellost_test.c` (production fbdev + Savage + register model): the read-back sees the
  owed cursor enabled beside a software pointer, 0 after the desktop's hide, `-EBUSY` during a
  mode change; after the abandon it claims the ports, restores CR38/CR39 (68h/A8h, the T23 read
  values) and gives the ports back, and leaves another owner's ports alone; the abandon, block,
  latch, refused recovery and stop-reset counters.
- `display_present_modes_test.c`: `display_present_selftest` through the real lease, display
  service and fbdev transactions (native 111h set and restore, repaint request, refusals before
  any step).
- `selftest_frames_test.c`: the desktop scripts through the production compositor.

## Open

- The thresholds of items 3 and 5 are from the broken trial and models; the next real-hardware
  run gives the healthy accelerated figures.
- The DOS file path is driven from the kernel through the legacy table, not by a DOS guest.
- `storage.large_read` FAILs on the DOS path until fx-chainwalk round 2 merges.
