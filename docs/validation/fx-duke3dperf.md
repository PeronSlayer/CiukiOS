# fx-duke3dperf: Duke Nukem 3D lag spikes and audio underruns on the trial machine

Research and host implementation: 2026-11-29 (host only). Directive:
`docs/directives/fx-duke3dperf.md`. Evidence: `build/codex/boot93-duke3d-s1.log`
(first session, boot log lines 9403-10600) and `build/codex/boot93-duke3d-s2.log`
(second session, Setup then the game, lines 10714-14470), update upd12x, boot 93.
The full boot 93 log was read in place for one record outside the excerpts
(the session-start halt, section 2); nothing of it is copied here.
The trial-machine confirmation belongs to the lead (section 6).

## 1. The chain, area by area (numbers from the excerpts)

Line numbers are those of the excerpt files. "n" is the 5 s `vm_perf` window.

| Area | Gameplay numbers (s2, full screen, mode 13h) | Spike? |
| --- | --- | --- |
| CPU share of the VM | `vm_perf_share` n=12/24/36/48: guest 708/678/707/684 permille, monitor 127/123/117/125, off CPU 821-990 ms per 5 s (lines 1069, 1840, 2684, 3363) | steady |
| VM exits | n=24: gp=7929 pf=4 timer=4159 other=960 pm=12101; costs: `timer` 4159 exits 339845 us (82 us each), `host_irq` 960 / 95744 us, `switch` 852 / 23350 us, `io` 1290 / 20858 us, `pm_flags` 1947 / 19068 us, `pit_pic` 888 / 11001 us (lines 1845-1867) | steady (12 % monitor) |
| PM interrupt reflection | n=24: `pm_int` 521 exits, 7871 us; the 41956 PM INT 21h AX=2C00 calls of s1 n=3 (line 126, 187 ms) are the game's start-up, before full screen | no |
| SB DMA/IRQ cadence | `[vm-audio] cadence` per 10 s: 214-215 blocks, `underruns=0`, `irq_latency_avg_us` 530-610, max 1.5-6 ms, except 37280 us (line 1334) and 50067 us (line 3588) | two spikes |
| Audio transport | lead 8 periods x 5.33 ms = 42.7 ms (188 periods/s at 48 kHz); `error-halt` at lines 1272, 3497, 3561, 3573, each `task=desktop stretch_ms=39-40` | four spikes |
| IRQ 0 delivery | `vm_perf_irqlat` n=24: 7214 deliveries (120 Hz), avg 567 us, max 37655 us, bins 3871/3199/132/11/1 (line 1879); n=36/48: max 5.6/6.0 ms, last bin 0 | one spike |
| Scheduler | `vm_perf_sched` n=24: run 740/798/850 permille, 46091 preemptions per 60 s, ready wait max 41 ms (line 1878); n=36/48: max 9/5 ms. `[cpu]`: 7092-8093 switches and 175-178 starvation boosts per 2 s; top: dosvm 757-790, audio-refill 53-57, desktop#53 35-40, device-work 30-37 permille (lines 874-876, 1625-1627, 2485-2487, 3163-3165) | at the halts only |
| Other tasks | storage-writer barriers 0-11 ms; `desktop#59` barriers 19-853 ms (waits, lines 1251, 1257, 1266, 3555, 3564, 3572); netlog, hangdiag and registry records periodic and small | no |
| VM paging | `vm_perf_page`: 3633 -> 3788 demand-zero pages over 36 windows, no swap in/out, wait max 2221 us (set at start-up) | no |
| Firmware-video full screen | `vm_perf_vga fullscreen=1 exits=0`; the guest writes the adapter directly. `vm_perf_frames gap_max_ms` 110-133 is the sampler's cadence (display watchdog, priority 7, about 19 samples/s under a priority-9 VM), not presentation | no |

The QEMU acceptance run of the same game (img24 `acc-dos-duke3d` run
`2b21376a`, `docs/validation/fx-26-dukeaudio.md`) shows the same SB path:
215 DMA blocks per window, zero late ACKs, merged blocks and underruns, no
IRQ 0 loss. The trial's cadence matches it outside the two halts, so the
spikes come from outside the VM's own devices.

Session 1 (33 s in full screen, s1 lines 486-1033) has no shortcut-watch rebuild
and no halt: `cadence irq_latency_max_us` 2106-6871 after the first window,
`[kernel] stretch_max_ms=2` (line 926). Its only underruns (`underruns=35`,
line 511) are the start of play, while the VM was parked for the full-screen
switch (`parked_ms=2637`, line 509).

## 2. Cause: the desktop rebuilt its shortcut-folder watches, and arming a subtree watch is one long non-preemptible system call

### Evidence

- Every audio transport error-halt of boot 93 (6 of 6) follows a desktop
  `links-watch` worker by one record: s2 lines 1267/1272, 3492/3497,
  3560/3561, 3570/3573, and once at session start in the full boot log
  (`[user 79] ... links-watch` then `transport late-grow ... error-halt ...
  task=desktop stretch_ms=40`). Each carries `task=desktop stretch_ms=39-40`:
  a desktop thread ran 39-40 ms without a task switch (`cpustat.c`
  `stretch_end`). The transport lead is 42.7 ms.
- The same windows hold the VM's only large latencies: IRQ 0 37655 us
  (line 1879), SB 37280 us and 50067 us (lines 1334, 3588), ready wait
  41 ms (line 1878).
- The set: `[desktop] links watch roots=6 watched=6 unwatched=0 wide=0
  ancestors=1` (lines 1262, 1328, 3558, 3568, 3578): one shortcut root does
  not exist and is watched through its nearest existing ancestor. Before
  this change every signal of that ancestor set `links_watch_stale` and
  rebuilt the six watches (`desktop.c` `links_watch_result`,
  `links_watch_work`), among them C:/Games, C:/Programs and both Start menu
  Programs trees as subtrees. Three rebuilds came within 2.5 s at
  lines 3555-3578, each followed by a forced shortcut scan; one such scan
  took 15478 ms of wall time during play (line 1418).
- Arming a subtree watch (`vfs_watch_add_locked`, `vfs.c`) read every entry
  of up to 64 directories in the caller's `CIUKI_DIR_WATCH` call with no
  preemption point: cached directory steps are "bounded by work and never
  reach a preemption point" (`fat.c`), and the kernel is not preemptible
  between preemption points (`task.c`, `execution-abi.md`). A starving
  normal-priority thread is boosted after 100 ms ready (`task.c`
  `starvation_eligible`, 175-178 boosts per 2 s in the trial) with a 2 ms
  slice, but a slice cannot end inside a system call: the desktop's worker
  kept the CPU, ahead of the priority-9 VM and the audio refill, for the
  whole walk. The walk also held drive C's guard, so a C: read of the VM
  waited for all of it.
- The new host model of a Games folder of 24 titles (49-51 directories,
  1558 entries, read once before as the shortcut scan does) reaches 0-1
  preemption points in the whole walk on the old code
  (`tests/host/fs/test_fsnotify.c`).

The `stretch_max_ms` record never named these stretches: cpustat emits a
window at most once a minute and the windows in between were discarded
(the emitted windows, lines 878, 1629, 2489 and 3167, show `stretch_max_ms=2`).

### Windows 98, Windows 3.x DDK and Linux

- Windows 3.1 DDK, *Virtual Device Adaptation Guide*
  (https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/), chapter 16.5.1
  and chapter 24: "The enhanced Windows VMM is a single-threaded,
  non-reentrant operating system"; "Task switches take place when a VxD
  makes an explicit call to the scheduler", nested execution, or touching
  demand-paged memory. Ring-0 work is not preempted, so it has to be short
  or call the scheduler. The time slicer runs VMs by foreground/background
  time-slice priority, and `Time_Critical_Boost` is what "VPICD uses ... when
  simulating hardware interrupts": the DOS VM that receives the Sound Blaster
  or timer interrupt runs ahead of the System VM, where the shell runs.
  These are 386 enhanced mode/9x sources, not NTVDM.
- Linux kernel hacking guide
  (https://www.kernel.org/doc/html/latest/kernel-hacking/hacking.html):
  "If you're doing longer computations: first think userspace. If you
  really want to do it in kernel you should regularly check if you need to
  give up the CPU" (`cond_resched()`).
- inotify(7) (https://man7.org/linux/man-pages/man7/inotify.7.html):
  "Inotify monitoring of directories is not recursive"; the program adds one
  watch per subdirectory, each a short system call, and "this can take a
  significant amount time for large directory trees" - spread over many
  calls, never one.
- `FindFirstChangeNotification`
  (https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstchangenotificationa):
  after a wait is satisfied the application "can continue monitoring the
  directory by calling the FindNextChangeNotification function": the shell
  re-arms the handle that signalled and leaves the others alone.

### Decision and implementation

1. Kernel, `src/kernel/fs/vfs.c`: the FAT and fs_ro subtree arming walks
   offer a preemption point every `VFS_WATCH_SCAN_SERVICE` (16) entries with
   nothing held, as `warm_sector`'s bounded-section yield (f1-93b): namespace
   and drive reservation released, a lifetime pin keeps the volume attached,
   `fs_service`, readmission of the caller's drives. `fs_service` under the
   namespace would not do: its 2 ms bookkeeping deferral restarts at every
   namespace retake, i.e. after every directory step. After the yield the
   walk stops if the volume went away or the watch widened, and restarts at
   the same slot if the directory it walked left the set (a removal moves
   the last directory into its slot); a directory created meanwhile was
   added by its own event, as before. Counters: `vfs_watch.scan_entries/
   scan_services`, `vfs.watch_scan_entries/services/run_max`.
2. Kernel, `src/kernel/proc/dirwatch.c`: one watch per description even when
   two threads arm it during a walk's yield (the later one is dropped); the
   `[storage] vfs_watch_arm pid= dirs= entries= checkpoints= wide= ms=` record
   for walks of 256 entries or more.
3. Desktop, `apps/desktop/links_watch.h` (pure functions, used by
   `desktop.c`): a root's own watch re-arms itself and paces a scan, as
   before; an ancestor's signal probes only the missing roots it serves (one
   `open` each, no arming); a root that now exists gets its own watch, the
   others keep theirs, armed; an ended watch (POLLERR/POLLHUP/POLLNVAL, a
   failed re-arm) re-arms only its roots; the whole set is built only at
   session start and when the Programs folder changes. A scan is forced only
   when a new watch was armed. The record becomes
   `[desktop] links watch roots= watched= unwatched= wide= ancestors=
   reason=full|probe|ended kept= probed= armed= closed= ms=`.
4. Diagnostic, `src/kernel/core/cpustat.c`: `[kernel] stretch_peak ms= task=
   eip= windows= over20=` in every emitted window: the longest stretch of all
   windows since the previous emitted one, with its task and EIP, how many
   windows were folded and how many had a stretch over 20 ms.

No scheduling policy, priority, budget or feature changed.

### Host evidence

| Test | Before | After |
| --- | --- | --- |
| `tests/host/fs/test_fsnotify.py` (production `vfs.c`/`fat.c`, FAT12/16/32, ASan/UBSan): arming the Games tree | 0 preemption points for 1558 entries (old `vfs.c`/`vfs.h`, FAT16) | 103 points (<= 16 entries apart), nothing held and a C: read served at each, a directory removed and one created during the walk: exact set of 51, all signal |
| same, fs_ro (NTFS-class) volume: a folder of 40 files and 2 folders | (walk without own points) | 2 points with nothing held, a C: read served at each; set of 3, signals |
| `tests/host/desktop/test_links_watch.py`: boot 93's five ancestor signals | old rule: 5 rebuilds, 30 arms, 13500 subtree entries walked | 5 probes, 0 arms, 0 closes, 0 entries; a root appearing arms only itself; POLLHUP re-arms only its root; a root with no watch at all is tried again by every build |
| `tests/host/kernel_latency_test.c` (in `test_kernel_latency.py`): a 39 ms kernel stretch in a window not emitted | not reported (no record) | `[kernel] stretch_peak ms=39 task=desktop#4 eip=c0abcdef windows=30 over20=1` in the next emitted window |

## 3. Observed, not changed

- **Full-screen entry** parks the VM 1.5-2.6 s (`parked_ms=2637` s1 line 509,
  1544 in s2): the VESA probe runs twice (`No valid modes left. Trying less
  strict filter`, s1 lines 413-418), the desktop mode is set and saved, then
  `INT 10h AX=0013h` takes 462 ms with 633 trapped I/O (s1 line 476). It is
  the mode switch at the start of play, not a spike during play; the start's
  `underruns=35` (s1 line 511) belong to it.
- **OPL quality**: `[audio] opl mode=light reason=busy cpu=100.0%` (s1
  line 303) at the start of play; a quality choice under full CPU.
- **Steady monitor costs**: a host timer exit costs 82 us (6.8 % of the CPU
  at about 830 per second), a host IRQ exit 100 us; audio refill 5.3-5.7 %,
  desktop#53 3.5-4.0 %, device-work 3.0-3.7 %. Constant from window to
  window; they lower the frame rate evenly and cause no spike.
- **Frame sampler** `vm_perf_frames gap_max_ms` 110-133: the display
  watchdog's sampling at priority 7, not the guest's display.
- **What signals the ancestor** during play is not in the records. The new
  `reason=probe` records and `[storage] vfs_watch_arm` will show it.

## 4. Verification boundary

Host only: no QEMU, no image build, no trial-machine run. The T23's
`/Games` tree size is not in the logs; the host model stands for it.

## 5. Sources

Listed in section 2: Windows 3.1 DDK Virtual Device Adaptation Guide
(pcjs.org), Linux kernel hacking guide (kernel.org), inotify(7) (man7.org),
FindFirstChangeNotification (Microsoft Learn). Windows 98 Resource Kit,
chapter 28 (`build/rskt/wrkc28_4.htm`, Virtual Machine Manager: process
scheduling, preemptive multitasking of Win32 threads, one VM per MS-DOS
program) and chapter 27 (`wrkc27_3.htm`, Idle Sensitivity, Suspend Always);
neither gives numeric time-slice values.

## 6. What the next trial-machine log must show

Duke Nukem 3D in full screen, at least 3 minutes of play, same build of the
game:

1. No `[audio] transport error-halt` and no `task=desktop stretch_ms` of
   20 or more between `fullscreen=1` and `guest-revoke` (boot 93: four, each
   39-40 ms).
2. `[kernel] stretch_peak` records of the session: `ms` at most 10 and
   `over20=0`; any larger names its task and EIP.
3. `[desktop] links watch ... reason=probe ... armed=0 closed=0` for every
   ancestor signal during play (boot 93: full rebuilds); `reason=full` only
   at session start. A `[storage] vfs_watch_arm` record, if any, shows
   `checkpoints` at least `entries/16 - 1`.
4. `[vm-audio] vm=1 cadence ...`: after the first window, `underruns=0` and
   `irq_latency_max_us` at most 10000 in every window (boot 93: 37280, 50067).
5. `group=vm_perf_irqlat`: IRQ 0 max at most 10000 us and the last bin
   (>= 20 ms) 0 in every play window (boot 93 n=24: 37655 us, 1).
6. `group=vm_perf_sched ... wait_ms=sum/max`: max at most 10 (boot 93
   n=24: 41).
