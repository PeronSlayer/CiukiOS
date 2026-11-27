# fx-gq3: Quake III hang at the first match frame (T23, image dc333585)

Directive: [fx-gq3](../directives/fx-gq3.md). Record written 2026-11-20 (date
taken with `date` before writing). The private trial logs are read in place
and are not reproduced here beyond the record fields quoted below.

## Evidence

Hang log: boot 40, identity `dc333585`, commit `1dd6a41d7`. Comparison: boot
36, identity `a71d0ddb`, commit `cc274f922` (61 commits earlier), the last
image on which Quake III played. Both: Quake III demo, 640x480x16 lease
(mode 273), Mesa savage DRM client, `agp=on`, `present_overlap=1`.

`[3d] second frames=` of the Quake III process, phase by phase:

| Phase | Boot 36 (played) | Boot 40 (hung) |
| --- | --- | --- |
| Menu | 22 23 24 14 58 55 49 45 | 10 32 2 18 24 22 31 55 33 |
| Level load | 0 0 0 1 0 0 4 1 0 0 0 0 | 0 0 2 3 0 0 0 0 0 |
| Level-start tail | 1 4 7 8 4 2 | 1 10 4 8 3 |
| First match frame: texture burst | 2 (`transfer_us=352261`, `upload_bytes=12228608`, `controls=1003`, `display_us=359652`, DRM controls `514.12` x1392 in one second) | the log ends inside it: last `[3d] cpu` window has `514.12` x495 in 273 ms, `display_us=190248` |
| Match | 14 14 22 14 10 11 ... median 15 over 97 s | never reached |

- The "3-8 frames/s, `bound=cpu`, `fence_poll_us` ~100 ms/s" of the hang
  log is the level-start tail. Boot 36 shows the same figures at the same
  point (`fence_poll_us` 89-107 ms/s). No frame-rate regression is
  evidenced before the hang; the match itself was never reached.
- The last line is `[storage] barrier ... start_ms=1224807`; the receiver
  closed with `missing=0`, and netlog reported `queued=0` seconds earlier.
  The records due next (Quake III thread activity after 1225474 ms, the
  `[3d] cpu` window ending 1225756 ms) never arrived: the machine stopped
  between about 1224.8 s and 1225.7 s of uptime, inside the burst.
- Half-Life (pid 160) was alive but its lease had been revoked before
  Quake III started; after that it produced only `[win32] activity`
  records. It never opened a DRM client, so it did not compete for the 3D
  engine. A second DRM client is refused (`drm.c` OPEN: `-EBUSY` while a
  client exists; host test `drm_framework_test`).

## What can stop the T23 without a record

- A panic flushes the netlog synchronously (`output.c` `panic` →
  `netlog_panic_flush`) and draws the fatal screen: not observed.
- A same-owner kmutex relock panics at once (`sync.c` `mutex_acquire`),
  a cycle after one second: not a silent hang.
- The kernel is not preemptible in kernel mode (`arch/trap.c`); a kernel
  task looping without a scheduling point stops netlog's thread. The
  scheduler watchdog then keeps its record in RAM only (fx-sessionr3,
  lead decision of 2026-11-20). Interrupts left off stop the PIT too.
- A CPU access the Savage never completes (a full command FIFO, a register
  or memory cycle behind a hung engine or a stuck AGP transaction) freezes
  the CPU itself.

## Candidates checked

Code read against the hang image; upstream sources read from the pinned
copies in `build/downloads/savage` (xf86-video-savage 2.3.9) and
`build/downloads/linux-savage-drm` (Linux v6.1 savage DRM).

1. Quake III's own kernel path is unchanged between the two images:
   `CIUKI_DRM_UPLOAD` → `mesa_transfer` → `savage3d_mesa_transfer` /
   `ciuki_agp_write`; `mesa_present_from` changed only for windowed swaps;
   `native_eligible` is false while a DRM client exists, so the glperf2
   native ring, `scanout_native`, `present_copy`, `capture` and `maintain`
   never run for it. The only per-frame additions are fx-gamecursor2's
   exclude/include around a Mesa PRESENT, the transport's job retention and
   `drm_live`, all bounded and none touching the chip.
2. Every loop on the display worker's 3D path is bounded by a poll count
   and a TSC deadline (`owner.c` `fifo_space`, `wait_idle_budget`,
   `savage2d_drm_wait`/`finish`; `savage3d.c` transfers and guards); no
   loop runs with interrupts disabled; the worst CPU hold under the
   presenter without dispatch is one 500 ms event bound, or about 0.4 s of
   CR66 pulses. No unbounded loop was added in the 61 commits.
3. New CPU accesses to the Savage during a lease (fx-gamecursor hardware
   cursor CR45-CR4F through MMIO 0x83d4/0x83d5, the software pointer's
   framebuffer writes, the 3D exclude/include) are all refused while a
   Mesa claim is retained or parked (`accel_inflight`, `drawing ==
   PRESENT_BUSY`, `present_begin`); a claim is released only after
   `savage2d_drm_finish` proved the ring complete and the engine idle.
   Upstream `savage_cursor.c` waits for nothing before cursor writes on the
   SuperSavage (`waitHSync` and the post-load status read apply to the
   Savage4 series only, `savage_regs.h` `S3_SAVAGE4_SERIES`); CiukiOS
   follows it.
4. Pre-existing overlaps, unchanged in range: `present_guards` reads 8
   guard pages through the framebuffer with later batches in the ring
   (fx-agpport Part B); the frame-record screen read at frames 1, 2, 60
   and every 600th. Reads, not writes; the good image did the same.
5. The remaining mechanism: the engine stops during the burst (the AGP
   texture path is the riskiest part of it, fx-agpport section 9), the
   event wait times out after 500 ms while the worker still sleeps between
   polls (netlog keeps running), then `render3d_hang` resets the chip with
   the CR66 pulses of X.Org `SavageGEReset(from_timeout=1)` while the
   presenter's preemption hold keeps every other task off the CPU, and its
   fault record waits for the presenter. If the reset or the idle read
   after it never completes, the log ends exactly as observed. This is
   consistent with the evidence but not proven by it: the log contains no
   engine record either way.

## Change (detectability, driver rule 1)

`owner.c`: a runtime 3D job (the Mesa ring, a native ring or a render3d
stream: the jobs that already have the `stream_sleep` hook) now names

- `[accel] savage event-late ticket= done= tail= ring= observed= event=
  status= waited_us= bound_us=500000` once per wait that passes half the
  event bound, while the wait is still running, and
- `[accel] savage 3d-hang reason= status= event= expected= ring= done=
  tail= stage= target= scanout_pending= reset=next` before the CR66 reset,

through the new `stream_notice` hook. `fbdev_render3d_notice` logs the line
with the presenter and its preemption hold released and the job's claim
(`drawing`, `accel_inflight`) kept, as every backpressure sleep does, then
sleeps 100 scheduler ticks (one at a time) so netlog's thread and the boot
log writer send it before the chip is touched again. Qualification and
probes have no hook and are unchanged; the containment that follows
(reset, idle check, quarantine, fault record) is unchanged.

## T23 records to check on the next image

- A clean run: Quake III reaches the match; `[3d] second frames=` median
  near 15 at 640x480x16 (boot 36: 15; boot 30: 19), ten minutes without a
  hang; no `[accel] savage event-late` or `3d-hang`.
- If the machine stops again, the last lines decide the class:
  `3d-hang ... reset=next` as the last record = the engine hung and the
  reset wedged the bus (next step: AGP off in `display3d.cfg` for the same
  run, then the reset path); `event-late` without `3d-hang` = the engine
  stopped and the CPU froze inside the wait (bus); neither = not the 3D
  engine (collect the disk boot log and black box of that boot).
