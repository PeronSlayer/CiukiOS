# fx-animsmooth — window open/close animations every frame on time: host evidence (2026-11-23)

Directive: `docs/directives/fx-animsmooth.md`. Design: `docs/design/window-animations.md` section 17.
Worktree `wt/animsmooth` on the integration head 24aac5493 (upd12p). Host evidence only: no QEMU, no
image, nothing of this has run on the trial machine; the lead verifies there with the records of
section 5.

## 1. The trial evidence, attributed

`legacy/local/physical/upd12p/boot-000065-at-1500.log` (private, read in place; figures only), 22
`[desktop] animate` records. Per record (line), per frame: `composite_us`, `present_us` and `cpu_us` over
`frames`; wall `ms` over `frames`; the cause the fields point to.

| line | kind | frames / ms / fps | longest frame | wall / CPU / comp+pres a frame | staging `hold_us` | `extend_ms`, held | path, gpu | cause |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1551 | open Quake III console (547x478) | 11 / 416 / 26 | 42 ms | 37.8 / 16.5 / 12.3 ms | 59 ms | 233 | cpu | Quake III loading beside it (gaps 40 ms); the window re-composed in slices, end wait 233 ms |
| 2806, 9190 | open Quake III console | 12-15 / 352-416 / 34-36 | 29-37 ms (the commit) | 27.7-29.3 / 11.6-12.2 / 7.3-8.3 | 53-93 | 162-218 | cpu | as above; commit of the whole box with 1135 KiB of replayed WRITE records |
| 8843, 16059 | open Worms message box (342x177) | 12 / 260-267 / 44-46 | 59-67 ms | 21.7-22.2 / 14.4-14.8 / 5.9-5.9 | 68-69 | 45-52 | cpu | Worms polling its CD while the box opened (device-level work); slices of 1 us a pixel |
| 16686, 16834, 17208 | open Files (766x550) | 9 / 183-200 / 45-49 | 23-26 ms | 20.3-22.2 / 15.0-15.6 / 3.7-4.1 | 69-76 | 164-194 | cpu, cap 445-631 | capped image; the window re-composed in slices, end wait up to 194 ms; Files' icon worker in the same process |
| 16771 | open Calculator (445x327) | 13 / 232 / 56 | 22 ms | 17.8 / 14.9 / 7.1 | 44 | 45 | cpu, cap 918 | slices; Calculator starting at the compositor's level |
| 17460 | open StarCraft setup (603x461) | 14 / 235 / 59 | 17 ms | 16.8 / 13.2 / 6.5 | 58 | 86 | cpu, cap 528 | slices, end wait |
| 19495 | open StarCraft error box (426x127) | 12 / 196 / 61 | 21 ms | 16.3 / 14.2 / 4.9 | 12 | 0 | cpu | turn work and same-level contention |
| 16700, 16901, 20416 | close Files | 20-22 / 421-431 / 47-51 | 52-67 ms | 19.6-21.2 / 13.1-17.4 / 3.9-5.1 | 53-116 | 251-264, held 11-12 | blit, gpu=start (predicted 585 ms) | the scene behind staged in the frames: the image held 11-12 refreshes, then the 250 ms bound and one 52-67 ms frame; the 3D path off (calibration under load) |
| 16786 | close Calculator | 18 / 315 / 57 | 34 ms | 17.5 / 11.8 / 6.5 | 27 | 111, held 5 | cpu | the scene behind staged in the frames |
| 19366 | close StarCraft setup | 11 / 462 / 23 | 76 ms | 42.0 / 13.6 / 11.0 | 153 | 251, held 6 | blit, gpu=start (551 ms) | StarCraft starting beside it (gaps 57 ms) and the scene behind staged in the frames |
| 17513-17898 | licence sheet (448x329) | 6-19 / 111-403 / 41-54 | 19-49 ms | 18.5-24.0 / 12.3-18.2 / 5.8-9.3 | 12-83 | 0-268, held 0-14 | cpu, blit | the dialog re-composed in slices; the installer's file reads beside it |

The calibration of the session: `[desktop] anim3d calibrate box=547x478 px=261466 open_us=218000 probe_us=5000
fill_ps=18549 rate_ps=31549 result=ok error=0 load_us=11000 upload_ps_b=83923`, while Quake III loaded; the
kernel's own figures for that sample: `[3d] mesa cost transport=fake-dma submit_us=156 transfer_us=868`. The
desktop's 3D client was not affected by the games' fallback (`[gl] path=mmx-sse1 reason=target_unqualified`
is the GL clients' own selection; the desktop's OPEN succeeded, `[3d] mesa heaps ... agp=desktop`), but its
calibrated rates made every large close `gpu=start` and every maximised one `gpu=slow`.

Every duration in the records is a multiple of 1000 us: the desktop's clock is CLOCK_MONOTONIC, which counts
whole milliseconds on CiukiOS (`src/kernel/proc/clock.c file_clock_now`, `sdk/libciuki/time.c clock_getres`).

## 2. What changed

| layer | files | what |
| --- | --- | --- |
| ABI | `src/kernel/include/ciuki/abi.h`, `tests/host/abi_layout_test.c`, `docs/developer-api.md` | `CIUKI_PRIORITY_FRAME` (2: an operation of call 104, `CIUKI_SYS_PRIORITY`) and `CIUKI_PRIORITY_FRAME_MAX_MS` (100); no new syscall number, record or message |
| kernel | `include/ciuki/task.h`, `core/task.c`, `core/sync.c`, `proc/thread.c` | `task_frame_boost`: the compositor thread at `SCHED_HIGH` for a bounded time (own field, own timer kind 3, cancelled at exit and reap); `proc_priority_call` operation FRAME for the session compositor's own thread only |
| desktop | `precise_clock.h` (new), `desktop.c`, `desktop.h`, `client.c`, `compositor.c`, `accel_backend.c`, `anim3d.c`, `anim3d.h` | the sub-millisecond clock; the frame boost while a motion runs; an open's or sheet's held scene from its image (`desk_hold_cpu_cover`, `desk_hold_prefill`) with an exact last frame; the scene behind staged ahead for every focused animated window and adopted by every closing hold; part-wise restaging of holds with off-screen rows; the buffer pool; the 14/16 cap budget; the calibration's best of three samples; the `[desktop] animate-time` record |
| tests | `tests/host/desktop/deskaccel_test.c`, `test_deskaccel.py`, `precise_clock_test.c` (new), `tests/host/scheduler_priorities_test.c`, `tests/host/proc/proc_test.c` | section 3 |

## 3. Host evidence

### 3.1 The logged cases on the T23 model (`deskaccel_test.c` `animsmooth`)

Each case on a fresh desktop at 1024x768 with the calibrated T23 profile (`t23hw`: composition 95 ns a pixel,
replayed WRITE 32 ns a byte, row present 7.46 ns a byte), the write-combined off-screen rows of the trial
kernel, a wallpaper and two windows behind; every frame compared with the software scene. The window sizes
come from the records (`sprite_px_max`, `cap`, the calibration's box). Trial conditions: the turn's work
before each frame 1.5 ms, device-level bursts 1.5 ms every 15 ms, the starting program at the compositor's
level 10 ms of every 20 ms unless the frame boost is granted; the code before this lane (HEAD 24aac5493,
built from `git archive` with the same harness) with the 1 ms clock.

| case | before | after | after, the kernel refusing the boost |
| --- | --- | --- | --- |
| open Quake III console 547x478 | 12 fr / 41 fps / 36.0 ms, extend 27, commit 21.0 | 14 / 64 / 12.7 ms, commit 1.8 | 11 / 46 / 24.2 ms |
| open message box 342x177 | 13 / 64 / 13.0 ms | 14 / 64 / 4.1 ms | 14 / 63 / 13.6 ms |
| open Files 766x550 | 16 / 49 / 23.0 ms, extend 86, cap 599 | 13 / 63 / 14.7 ms, cap 854 | 12 / 54 / 20.9 ms |
| close Files (ring hold) | 19 / 55 / 20.0 ms, extend 118, held 7, cap 449 | 14 / 63 / 14.4 ms, held 1, cap 691 | 13 / 58 / 18.8 ms |
| open Calculator 445x327 | 12 / 54 / 19.0 ms | 14 / 64 / 7.7 ms | 14 / 61 / 17.7 ms |
| close Calculator | 12 / 58 / 20.0 ms | 13 / 64 / 8.1 ms | 13 / 59 / 13.4 ms |
| open StarCraft setup 603x461 | 14 / 50 / 25.0 ms, extend 46, cap 759 | 14 / 64 / 13.4 ms | 10 / 48 / 24.2 ms |
| close StarCraft setup | 16 / 56 / 22.0 ms, extend 69, held 4 | 13 / 63 / 13.9 ms | 13 / 59 / 18.7 ms |
| open message box 426x127 | 13 / 64 / 13.0 ms | 14 / 64 / 3.8 ms | 14 / 63 / 13.3 ms |
| licence sheet 448x329 | 9 / 54 / 21.0 ms, extend 13 | 9 / 67 / 7.4 ms | 9 / 56 / 7.9 ms |

Without contention or the 1 ms clock (the counted work alone, `TABLE animsmooth ... model`): staging of the
opens 26-58 ms before, 0.5-1.6 ms after; their commits 6.8-12 ms before, 0.9-1.8 ms after; no end wait; the
closes adopt 144,000-419,000 pixels staged ahead and stage 0.8-1.6 ms in their frames (15-58 ms before).

Two more rows (`paints`): the Quake III console and Files opens whose program paints new pixels in the open's
own turn and again at the motion's third frame; every frame equals the software scene (the image taken at the
open never stays where the window changed): 14 frames / 63 fps / 11.2 ms and 13 / 63 / 14.5 ms.

The `[desktop] animate-time` lines of the after column (`deskaccel_test.c`, `RECORD`), for instance the Files
open: `frames=13 busy_us=129395 stage_us=1609 stage_max_us=1609 sprite_us=115299 sprite_max_us=14697 wait_us=3
late=0 worst_us=5580/9131/0/14697/0 boost=1` (the image's scaling and row present make the longest frame;
`clock_mhz=0` in the model, which has no counter).

### 3.2 The 3D calibration under load

`SMOOTH_CALIBRATION=1`: the first calibration sample 2.56 times slow (another task holding the CPU), an
800x600 window maximised, 61 s of idle turns, then its close.

| | rate after the first sample | after 61 s | the maximised close |
| --- | --- | --- | --- |
| before (one sample a session) | 31,990 ps (trial: 31,549) | 31,990 ps | `gpu=slow`, no image, 10 frames, 46 fps |
| after (best of three, 30 s apart) | 31,990 ps | 20,164 ps | `path=3d gpu=on`, image moved, 14 frames, 62 fps, longest 16.5 ms |

### 3.3 The scheduler (`tests/host/scheduler_priorities_test.c` `frame_boost_test`, production `task.c`)

A 60 Hz compositor frame of 9 ms beside a CPU-bound thread of the focused process (NORMAL step: 7 + 2 = 9):
before, worst dispatch 10 ms and the frame 19 ms (round robin at the same level); with the frame boost the
compositor runs at 13, dispatch 0 ms, the frame 9 ms. The boost expires after its ticks, a refresh is not a new
episode, focus changes do not end it, 0 ends it, a zombie task is ignored. `tests/host/proc/proc_test.c`: the
operation is EINVAL for another scope, a thread id, an encoding, a negative value or more than 100 ms, EPERM
for a thread that is not the system compositor class (a configured level included), and passes the bounded
value to the scheduler.

### 3.4 The clock (`tests/host/desktop/precise_clock_test.c`)

A 1 kHz coarse clock and a 1,004 MHz counter that drops to 733 MHz halfway, read at irregular moments: the
clock never goes back, never leaves its coarse step, stays within 43 us of the true time once calibrated
(bound 100 us), measures a 16.40 ms frame as 16.401 ms (the coarse clock: 16 ms), follows the rate change,
survives a counter reset.

## 4. Verification

On the final code (2026-11-23), `nice -n 19`, one at a time, exit 0 each: `tests/host/desktop/test_deskaccel.py`
(7 tests, ASan/UBSan: every earlier gate of the T23 model, the 3D path's, the logged cases under the trial
conditions with the negative control without the boost, the calibration under load, the clock);
`tests.host.desktop` `test_window_model` (12,873 frames equal to a full redraw over five presenters),
`test_interaction` (goldens unchanged), `test_deskopen`, `test_v3`, `test_desktop` (44 tests, 3 skipped),
`test_deskurgent`, `test_idle_minute`, `test_occlusion` (6,019 frames identical to the full composite),
`test_memory_footprint`, `test_t23_cpu_model`, `test_gpu_window`; `tests/host/test_thread_priority.py`;
`test_kernel_latency.KernelLatencyTests.test_scheduler_and_sampler`; `tests/host/proc/proc_test.c`; the i686
compiles of the touched desktop files (`ciuki-cc`, 4 KiB frames) and kernel files (`build_kernel.py` flags);
`scripts/gen_api_reference.py --check`.

fx-animhw's rows, HEAD's desktop against this lane's on the same harness flags: with the current kernel's
write-combined off-screen writes every row meets the refresh before and after, each row's longest frame equal
or lower after (minimise 800x600 14.5 -> 12.6 ms, close 800x600 16.1 -> 14.9 ms); the report-only rows of the
kernel before fx-animfluid round 4 (`DESKACCEL_WC=0`) miss identically before and after (close and minimise
800x600 22.5 ms, restore 800x600 18.4 ms).

`scripts/test/host_abi_tests.sh` stops at a static assertion that fails at HEAD 24aac5493 as well
(`abi_layout_test.c:1214`, `DESK_AT_LAST` after fx-t23verify's `DESK_AT_DESKTOP`); with that assertion
adjusted in a temporary copy the layout check passes (4,879 checks, `CIUKI_PRIORITY_FRAME` and `_MAX_MS`
included). Commands and exit codes: `build/codex/animsmooth-report.md`.

## 5. What the lead reads on the trial machine

- `[desktop] animate ...` as before; with the sub-millisecond clock its figures are no longer multiples of
  1000 us. Expected: `extend_ms` 0 for opens and closes of windows that were on the screen 100 ms or more
  (closes: `prestaged_px` close to the box), opens' `commit_us` a few ms, `frame_max_us` under 16,667.
- `[desktop] animate-time ... late= worst_us= boost= clock_mhz=` right after it: `boost=1` (the kernel granted
  the frame boost), `clock_mhz` near the CPU's clock (1,004 on AC, 733 on battery), `late=0`; a late frame's
  split names its stage (composite/present/stage/image/waits); a frame whose split is much smaller than its
  length was preempted by device-level work.
- `[desktop] anim3d calibrate ... sample=1..3 sample_open_us= sample_upload_ps_b=`: three samples 30 s apart
  while a window larger than the CPU image budget is on the screen; `fill_ps`, `open_us` and `upload_ps_b` the
  best of them.
- The scheduler's `[cpu]` window records are unchanged; a `frame_granted` counter exists in the scheduler's
  statistics but is not printed.

## 6. Limits

As `docs/design/window-animations.md` section 17.6.
