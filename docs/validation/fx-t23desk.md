# fx-t23desk: desktop fluidity on the trial machine

Directive: `docs/directives/fx-t23desk.md`. Written on 2026-11-15 (clock checked). Base: `wt/beta-img52`, image 8cb3289c.

Trial machine: Pentium III, S3 SuperSavage IX/MV 5333:8c2e, 1024x768x32. Evidence: the serial log of the current boot, read in place and not quoted here. Host work only. The QEMU and hardware checks are listed in section 6.

## 1. Sources

- Microsoft Learn, [Priority Boosts](https://learn.microsoft.com/en-us/windows/win32/procthread/priority-boosts):
  - the foreground process's priority class is raised;
  - the thread that owns a window gets a boost when that window receives input.

  In Windows 98 the window manager has no separate process. A window drag runs in the moving application's own thread (the DefWindowProc move loop), so it runs at the foreground priority plus the input boost. The CiukiOS compositor does that work for every window, so it must never sit below the foreground application.
- Microsoft Learn, [Scheduling Priorities](https://learn.microsoft.com/en-us/windows/win32/procthread/scheduling-priorities): the balance-set anti-starvation boost raises any variable-priority thread that has been starved, whatever its class.
- Microsoft Learn, [SetAdditionalForegroundBoostProcesses](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-setadditionalforegroundboostprocesses): the foreground boost is extended to the helper processes of a foreground application.
- X.Org XAA offscreen pixmap cache (xf86-video-savage 2.3.9 over XAA). Cache contents are invalidated when they are written. The cache is never re-read periodically, and the GPU copy is taken only after the cache is known to be valid.
- Earlier CiukiOS records:
  - `docs/validation/f1-98-reservation-boost-desktop-share.md`: the scheduler was measured with the compositor at P_INTERACTIVE, priority 9.
  - `docs/validation/f2-92-desktop-2d-engine.md`: the offscreen caches.
  - `docs/validation/fx-deskstall2.md`: the stall record's worker labels are worker states, not waits of the UI thread.

## 2. What the trial log shows

- **2D acceleration is enabled.** The log has `bci_test result=ok`, `init_result=0 caps=3`, the notice "2D acceleration: YES", and `pointer=hw`. The desktop uses the engine: `fills=95 copies=121 cache_rows=941`. The Savage driver has no native batch commands (`savage2d.c` has no `command_bits`), so the desktop uses the per-request path (`present_box_raw`).
- **The compositor runs below every focused application.** The session desktop's input/compositor thread is `class=2 base=7`, while the focused Files thread is `base=9` with input boost 11, and `hl.exe` threads are at 9 to 16. Every window where the desktop works shows `interactive_pm=0`.
  - Cause: the logon session launches the desktop through `proc_security_launch_prepare` (`src/kernel/proc/spawn.c`, sec-k01). That path never applied the compositor class that the interim desktop gets in `src/kernel/proc/supervisor.c:222` (`task_set_class(..., P_INTERACTIVE)`).
  - Effect: the foreground boost (`src/kernel/core/task.c:351`) puts every focused application at 9 and its input boost at 11, both above the compositor at 7.
- **The 180 ms per frame of composition is preemption, not pixel work.** `composite_us` is wall time around `scene()`.
  - The `frames=2 composite_us=367000 scene_px=68700` window ran while `hl.exe` used 567 to 683 per mille with `idle_pm=0` and the desktop got 32 per mille. That is after the full-screen lease was revoked, with the desktop on screen.
  - The `stall stage=render` records (500 to 1100 ms) fall in the same windows.
  - `hl.exe#125` also held an inherited level 15 from w32srv (`[sched] inherit ... level=15 reason=channel`). Levels of 15 and above are dispatched before the desktop's minimum share (`task.c:873` comes before `share_pick` at `task.c:877`). Only the 100 ms starvation dispatch could still run the compositor.
- **Composition is cheap when the compositor is not preempted.**
  - Steady window: 46 frames took 62 ms of composition and 139 ms of presentation over 397 requests.
  - Rates per frame derived from the `first-stats` and `accel` records:
    - about 0.085 us per composed pixel;
    - about 70 to 130 us per engine or present request (synchronous BCI completion, `savage2d.c:609`);
    - about 35 to 55 MB/s of CPU upload to the LFB.
- **Directory compare and settings read already run on worker threads** (fx-deskstall2). The labels in the stall record describe those workers. The UI thread was not running.

## 3. Defects found in the source and fixed (whole class)

1. **Compositor priority class.** The session desktop's initial thread now gets P_INTERACTIVE, the class the interim desktop already has.
   - Change: `proc_compositor_class` (`src/kernel/proc/thread.c:170`), called from `spawn.c:794` for `CIUKI_SECURITY_LAUNCH_DESKTOP`.
   - The desktop's later worker threads stay P_NORMAL. With an application focused they are at 7 and the compositor is at 9.
2. **Starvation dispatch for user compositor threads.** In the old code, P_INTERACTIVE excluded a thread from the 100 ms starvation dispatch. A compositor of that class beside a CPU-bound thread at an inherited level 15 would therefore never run.
   - Change: `starvation_eligible` (`task.c:663`) admits P_NORMAL threads and P_INTERACTIVE user threads. This is the Windows rule: all variable-priority threads.
   - Kernel P_INTERACTIVE tasks keep their old behaviour.
3. **The offscreen window cache was re-read in full.** The old `vram_check` (compositor.c:2346 at HEAD) ran every 500 ms on the UI thread. It converted and compared every cached window, then re-uploaded a changed window from its first row.
   - Now the rows of a window that the compositor repaints, or that client damage reports, mark a check box (`vram_client_changed`). Each idle turn compares at most 65,536 pixels of that box (`vram_window_step`), and only rows that differ are uploaded again.
   - `vram_check` (compositor.c:2452) now only assigns placement and reads no pixels.
   - `vram_lookup` still serves a row only after an exact comparison, so a late check can never show stale pixels.
4. **Scroll planning cost scaled with the client table, not the damage.** `scroll_plan` tries up to 256 translations per damaged window. Each try rebuilt the copy region by walking every client slot and every shell overlay, and cut the whole content rectangle.
   - The occluder list is now built once per window (`copy_occluders`, compositor.c:2185).
   - Each candidate is clipped to the damage before the cuts (`copy_region_boxes`, compositor.c:2225). `(R - cuts) & D` equals `(R & D) - cuts`, so the plans are identical.
5. **Evidence for the trial.** A new record, `[desktop] interact kind=drag|menu`, is written when each drag or menu session ends (`desk_interaction_line`, compositor.c:3082). It reports:
   - frames, duration and frames per second;
   - the worst frame;
   - the longest gap between frames (descheduling);
   - the worst input-to-screen latency;
   - composition and presentation time, requests, engine operations, LFB bytes and composed pixels.

## 4. Host measurements (production compositor, 1024x768x32, counting engine)

Command: `nice -n 19 python3 tests/host/desktop/test_interaction_benchmark.py --benchmark`. It builds with -O2 and without SSE, Platinum theme; Ciuki Blue gives the same results to within 10 %. The "before" run is the old algorithm with only the `cache_check_px` counter added. The trial-machine model uses the rates in section 2, plus 40 ns per compared pixel (16 bytes at 400 MB/s).

| Scenario | Before | After |
| --- | --- | --- |
| Idle desktop, 5 s of 1 ms turns: compared pixels | 1,000,000 (10 full checks, model 40 ms) | **0** |
| Idle turn, worst host cycles | 83,580 | 24,360 |
| Caret blink in WordPad (2x16 px, 20 changes in 10 s): cache pixels compared | 2,944,000 (model 118 ms) | **640** |
| Caret frame, host cycles per frame | 456,096 | **113,505** |
| Window drag 760x520, host cycles per frame | 316,569 | 309,576 |
| Window drag, model per frame (unchanged: engine copy + exposures) | 3.96 ms, 10.4 requests | 3.96 ms, 10.4 requests |
| Turns between drag frames: worst host cycles / compared pixels | 528,738 / 300,000, each check a whole window in one turn | 378,336 / 486,318 spread over turns, at most 65,536 per turn |
| Start menu open + 8 hovers + close, host cycles per frame | 863,730 | 759,986 |
| Start menu, model per frame | 11.1 ms, 37.9 requests | 11.1 ms, 37.9 requests |

On the trial machine the fixes in points 3 and 4 remove periodic UI-thread hitches. Before, a full check of two cached windows cost 4 to 20 ms twice a second, and every small client update spent several milliseconds in pixman cuts.

The fixes in points 1 and 2 remove the case recorded in the log. That case was the compositor at 7 losing the CPU to the focused application or the game, which produced the 500 to 1100 ms frame gaps.

## 5. Not changed here (lead decision)

- **Engine request cost (menus).** About 23 engine copies of about 500 pixels each per menu frame. Each request completes synchronously (`savage2d.c` `send_bci_domain` → `wait_idle`). X.Org queues BCI commands (WaitQueue) and synchronises only before a CPU access to the framebuffer (XAA Sync). Two options, both needing a hardware check:
  - an asynchronous BCI;
  - a minimum area for an engine request in `present_box_raw`.

  The second option changes the 101-b engine-copy expectations in `tests/host/desktop/accel_test.c` (`copies>100` for line-doubled video), so it was not done here.
- **Inherited level 15 to a CPU-bound game thread.** The `w32srv` channel inheritance keeps it for seconds. Levels at or above `SCHED_BOOST_CAP` precede the desktop share. This fix keeps only the 100 ms starvation dispatch for the compositor. A bound on channel inheritance is a separate scheduler decision.
- **Storage contention.** The Files readdir of drive D (4910 ms) overlapped Half-Life reads of the same drive. It is a storage matter, not a desktop one.

## 6. Hardware and QEMU evidence still needed

- On the next trial boot:
  - the task id of `[desktop] worker role=input-compositor-shell` must appear as `[cpu] task=desktop#N class=1 base=9` (before: `class=2 base=7`);
  - `interactive_pm` must be greater than 0 in windows where the desktop draws.
- `[desktop] interact kind=drag ...` for a window drag on an idle system. Target:
  - `fps` of at least 50;
  - `interval_max_us` of at most 40000;
  - `input_lag_max_us` of at most 33000.

  With a busy focused application, at least 30 fps.
- `[desktop] interact kind=menu ...` when the Start menu is opened and moved through. Target: `frame_max_us` of at most 20000.
- No `[desktop] stall stage=render` while the desktop is on screen (no lease, no `display=refused`) beside a background game.
- QEMU (lead): the boot smoke, `acc-desktop-cd`, and the `acc-t23` desktop cases, to confirm that the class change does not disturb logon or DOS-window timing.
