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

## Round 2 (lead decisions 2026-11-29 14:58)

Host only, same boundary as section 4. Evidence: `build/codex/boot93-duke3d-s1.log`
and `-s2.log` (private, excerpt line numbers).

### R2.1 Full-screen entry and return

Boot 93 firmware timeline of the first entry (s1, mode 13h, `video-claim` at
2074075 to the last `bios-return` at 2076554): PreInit and ScreenInit VBE
initialisation 54 ms ("initializing int10" twice: PreInit's VBE info and mode
pool, then ScreenInit's `VBEExtendedInit`; the "less strict filter" line is a
second in-memory validation pass of the same pool, no BIOS call), 4F04h
DL=00h/01h/01h 6+110+190 ms (ScreenInit's state save), 4F02h 118h 386 ms, a
4F14h/0003h panel repair 382 ms, `VESALeaveVT`'s 4F04h DL=02h 30 ms and second
4F02h 118h 448 ms, another panel repair 364 ms, then the client's own
`INT 10h AX=0013h` 462 ms. A later entry (s2, mode 3, screen already
initialised) ran only the `VESALeaveVT` restore (42+457 ms), a panel repair
(416 ms) and the client's mode set (411 ms); the return ran `VESAEnterVT`'s
4F02h (553 ms) and a panel repair (536 ms). Every one of the seven panel
repairs of the boot answered `bios_ax=004f bios_error=-5` (4F14h/0003h
succeeds, SR31 bit 4 stays clear) and was completed by the register.

So the probe is already cached: PreInit's mode pool survives
`vesa_ddx_forget` for the boot (`xddx_config_same`), and no later entry
repeated it. The costs were the restore nobody needs and the BIOS panel
call that never works on this machine. Changes (`biosvm.c`, `ddx.c`):

1. A DOS full screen leaves the VESA screen as `xf86VTSwitch` does (vtSema
   off, `vesa_ddx_release`) instead of `VESALeaveVT`, whose
   `VESASaveRestore(MODE_RESTORE)` (xf86-video-vesa 2.3.0 `vesa.c`) restores
   the desktop mode the client overwrites in its next call. Windows 98 does
   not restore the desktop either: the display driver is disabled and the
   DOS VM's own INT 10h sets its mode (Windows 3.1 DDK, Virtual Device
   Adaptation Guide, VDD and display driver; section 2). The first entry of
   a boot still runs `VESAScreenInit` (the snapshot suspend and
   `VESACloseScreen` restore); the return still runs `VESAEnterVT`.
2. The panel route is probed once per boot (and again after a resume): once
   4F14h/0003h has answered 004Fh and left SR31 dark, later repairs use the
   SR31 register at once (`[display] panel_route bios=dark`, then
   `method=register bios_error=-95`), as Linux `savagefb_blank` lights the
   panel (fx-panelbios sources).
3. Records: `[biosvm] fullscreen_begin mode= screen=init|kept|away ms=
   bios_calls= desktop_sets= panel_calls= client_sets= panel_bios=`,
   `[biosvm] fullscreen_end ...`, and for a client call of 100 ms or more
   `[biosvm] fullscreen_ports fn= distinct= dropped= top=` (the three most
   trapped ports; VGA ports are lent and never trap), which names what the
   BIOS waits on in its 400-1100 ms mode sets (633 traps in mode 13h's 462 ms,
   558 in 4F02h 103h's 1111 ms, not named in boot 93).

Host model (`tests/host/v86_test.c` `test_fullscreen_t23_timing`: production
broker and VESA driver, the T23's per-call firmware times and panel
behaviour from boot 93): first entry 2513 -> 1247 ms, return 860 -> 470 ms,
later entry 1327 -> 451 ms (before: the same test against HEAD's `biosvm.c`,
`ddx.c`, `ddx.h`; boot 93: 2604, 1095, 1495 ms). What remains is firmware
time the BIOS itself spends: ScreenInit once per boot and the client's own
mode set, which Windows 98 also runs through the BIOS in the VM.

### R2.2 Steady timer exit cost

Boot 93 in play (s2 n=12..48): timer exits 79.8-81.7 us each, against
48.9-51.7 us before the game's protected-mode full screen (n=1..4);
`vm_perf_phase cause=timer` entry 11.8-12.5 us (the kernel's tick handler),
dispatch 2.5-2.7, handler 0, tail 61.0-64.7, return 3.2-3.3 us; the clock
turn (`vm_perf_service timer_us/ticks`) 16.8-17.2 us a tick in play against
6.6-7.0 before (the SB16 DMA timeline: `audio_us` 7.0 against 0.9). 86.5 %
of the ticks run that turn inline in the timer exit's tail (`[dosvm] clock`
inline 44620 -> 96535, signalled 15056 -> 23141 over 60 s).

Host model (`tests/host/dosvm_exit_bench.c` `duketimer_bench`): a DOS/4GW
client in protected mode with IF set, the virtual PIT at the game's 1443 Hz
(vm_perf_irqlat 7214 IRQ 0 per 5 s), a PM IRQ 0 handler, the tick having
interrupted the worker; production code throughout. Per exit 7563 host
instructions (5.24 ns each on the T23 by the fx-claude-exitcost fit: 39.6 us),
of which the PM IRQ 0 delivery is the largest step. Its own steps
(`DPMI_DELIVER_PROBE`, compiled out in the kernel): the frame push
(`handler_frame`) 1758, of which its three 4-byte `dosvm_write` calls 1336
(each re-translates and re-checks a range `dpmi_ptr` has just validated);
`dosvm_irq_release` 781; `dpmi_push_record` 219; descriptor checks 312+202+288.
The clock turn adds 1172, including a second `dosvm_pit_sync` right after
its own (only the BIOS clock between them).

Windows 98 keeps the timer cheap by doing little per tick: VTD simulates the
rate the VM programmed and VPICD builds the interrupt frame at the VM's next
event processing; the frame is three words on the locked stack. Changes:

1. `handler_frame` writes the frame as one store of its validated range
   (`dpmi_dispatch.c`): same bytes and order, same EFAULT; exception frames
   (eight words) included.
2. `dosvm_clock_turn` releases owed IRQs without a second PIT sync
   (`irq_release(v, synced)`, `dosvm_irq.inc`); the time between the two is
   taken by the next sync because `wall_at` did not move.

After: 6674 instructions per exit (-889, -11.8 %; 35.0 us by the same fit),
clock turn 1018 (-154), PM IRQ frame push about 490 instead of 1336 (before:
the same bench built against HEAD's sources, `build/host/r2-before`, removed
after). The bench checks `<= 7100`. Not cut, with numbers: the kernel's tick
handler (12.5 us of every timer exit, not in the model), the 768 preemptions
a second (below), `fs_checkpoint_frame_check` 570, `emulate` 426,
`d_services` 343, `if_clear_sync` 322 instructions. VME/PVI: Duke runs in
protected mode, where VME does not apply and PVI is off
(`vm_perf_pvi enabled=0`); its `pm_flags` exits cost 19 ms per 5 s. The
virtual PIC/PIT ports (`pit_pic`) 11 ms per 5 s.

Scheduler hand-off: `vm_perf_sched` (s2 1878, 60 buckets of at least 1 s)
`pre=46091 wait_ms=11083/41`: the worker was preempted 768 times a second,
waiting 240 us on average; `[cpu] switches=8082 wakeups=4275` per 2 s.
Windows 98 lets a VM run at least its minimum time slice (`MinTimeSlice`,
default 20 ms, KB Q83436; `Set_Time_Slice_Granularity`, Windows 3.1 DDK)
and raises another thread only for device events (Windows 95 DDK, Execution
Priority, `Adjust_Execution_Time`). This lane does not change scheduler
policy (decision for the lead, see the report).

### R2.3 What changes the watched ancestor during play

In code: the shortcut roots are the user's and the common Programs, the
Desktop, `/Games`, `/Programs` and the built-in entries'
`<Settings>/Shell Links` (`links_watch_roots`). The last is created only when
a built-in entry's properties are saved (`builtin_link.h`), so it is the
root setup leaves missing; its nearest existing ancestor is the Settings
folder (`/system/settings`, or the session's native Settings folder: the
same `ciuki_settings_path` spelling), which holds `desktop.cfg`. Not the
parent of `/Games`: `/Games` exists (the game runs from it).

`desktop.cfg` is saved by `cfg_write_at`: `mkstemp` of a temporary file in
that folder and `rename` over the file, two name events, then two fsyncs.
After every links scan `desk_links_refresh` runs `icons_layout`, which with
auto-arranged icons sets `want_save` without comparing positions. Before
round 1 an ancestor signal rebuilt every watch and forced a scan, whose
refresh saved `desktop.cfg`, which signalled the ancestor again. Boot 93
shows that cycle: each `links-watch` job is followed by a `desktop#59`
barrier (3072 bytes 853 ms, 2560 bytes 809 ms, 1536 bytes 19 ms, s2 1251/1257/1266; 3072 bytes
814 ms, 2560 bytes 400 ms, 0 bytes, s2 3555/3564/3572), then the next signal.
Round 1's probe rule already breaks it (a probe arms nothing and forces no
scan). The `[desktop] links watch` record now ends `missing=` with the kinds
of the roots watched through an ancestor (u, c, d, g, p, b; `b` = Shell
Links), so the trial log confirms which root it is without printing a path.

## Round 3 (lead decisions 2026-11-29 16:23)

Host only, same boundary as section 4. Decisions: (1) the Windows 98 minimum
time slice and foreground execution priority for the focused full-screen DOS
VM, after recording which tasks preempt it; (2) `desktop.cfg` saved only when
an icon position or a setting changed; (3) the one-time snapshot at the first
full-screen entry stays (no boot-time mode switch; nothing changed).

### R3.1 Who preempts the full-screen VM, and the Windows 98 slice

Boot 93 evidence (s2): `vm_perf_sched ... pre=46091 wait_ms=11083/41
hist=43159,2918,13,1,0 by=audio-re#22` (line 1878, 60 buckets of 1 s: 768
preemptions a second, 94 % shorter than 1 ms); `[cpu] ... switches=7092-8082
boosts=176-178` per 2 s (874, 1625, 2485); `[cpu] top=dosvm#113:757-790k,
audio-re#22:53-57k, desktop#53:35-39k, device-w#9:30-37k` (876, 1627, 2487).
No record named the preemptors: `by=` is only the task of the longest wait.

Read in code (`task.c` `rq_pop`, `schedule`, `sched_tick`; `dosvm.c`
`dosvm_task_quantum`). For a focused full-screen VM (base 9, foreground share
rate 50 per mille, focus budget 10 of 10 ticks), every dispatch decision took,
in this order: urgent deadlines and service-level donation, the VM's own SB
IRQ edge, any **starvation-boosted** task (the 100 ms dispatch of every
waiting P_NORMAL/user task), the device band and level 15, the desktop
group's **share turn** while it had credit, any task at levels 10-14 with an
input, I/O or frame boost, and only then the VM. The VM's quantum while its
Sound Blaster plays is **2 ticks** (`dosvm_task_quantum`), so this order ran
again every 2 ms, and every wake (sync.c `wait_wake` always asks for a
reschedule) ran it again.

Windows (primary sources):
- SYSTEM.INI `[386Enh] MinTimeSlice`, default 20: "the minimum amount of time
  (in milliseconds) a virtual machine is allowed to run before other virtual
  machines can take over"; a smaller value makes multitasking smoother but
  lowers overall performance (KB Q83436, Windows 3.1 Resource Kit,
  https://jeffpar.github.io/kbarchive/kb/083/Q83436/). `WinTimeSlice` 100,50
  are relative foreground/background shares, not slice lengths.
- Windows 3.0 DDK, Virtual Device Adaptation Guide
  (https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/):
  ch. 16.5.1, "the Primary Scheduler maintains execution priorities, and the
  VM with the highest priority is allowed to run"; "the Time Slicer boosts a
  VM's execution priority for a given time slice"; "high-priority device
  events ... will boost execution priorities of VMs that need to be serviced".
  Ch. 25 `Set_Time_Slice_Granularity`: "change the minimum amount of time the
  time-slice scheduler will allocate to a VM", smaller values "will increase
  overhead due to the large number of task switches required".
  `Set_Execution_Focus`: "The VM with the focus executes with its foreground
  priority". Ch. 24, boost equates from lowest to highest: `Reserved_Low_Boost`,
  `Cur_Run_VM_Boost` ("Time-slice scheduler boosts each VM in turn by this
  value to force them to run for their alloted time-slice"),
  `Low_Pri_Device_Boost`, `High_Pri_Device_Boost`, `Critical_Section_Boost`,
  `Time_Critical_Boost` (used by VPICD to simulate hardware interrupts),
  `Reserved_High_Boost`. `Release_Time_Slice`: the current VM gives up "any
  time remaining in its current time slice".
- The Windows 98 Resource Kit (`build/rskt/wrkc25_5.htm`, `wrkc28_4.htm`)
  describes preemptive scheduling and MS-DOS mode but gives no slice values;
  the Windows 95 DDK scheduling pages were not reachable online.
- Linux, where Windows is silent on threads: a `SCHED_FIFO` thread "runs until
  either it is blocked by an I/O request, it is preempted by a higher priority
  thread, or it calls sched_yield(2)" (sched(7), man7.org). CFS bounds
  over-scheduling with a granularity (`base_slice_ns`, docs.kernel.org
  sched-design-CFS).

Mapping: the full-screen VM is the focus VM; device service (the device band,
urgent deadlines, service donation, the VM's own SB edge and presenter) is the
DDK's device boosts; everything else (the desktop's share, Win32 programs,
ordinary kernel threads, their input/I/O/frame boosts and the starvation
dispatch) is background time.

Implementation (`src/kernel/core/task.c`, `task.h`):
- `SCHED_FG_MIN_SLICE` 20 ticks, `SCHED_FG_BACKGROUND` 2 ticks. While the
  foreground VM is ready and its slice is open (`fg_protecting`), `rq_pop`
  skips the starvation reservation, level 15, the share turn and the 10-14
  "beats the VM" loop. A focus-preference dispatch keeps the CPU for the rest
  of the slice (`slice_left`; the SB edge's turn stays 1 tick so ready device
  work follows it).
- At the slice end, one background turn of at most 2 ticks runs the existing
  order, but the device band goes before the boosted tasks (the replay
  showed eight boosted tasks released together holding the refill 0.8 ms
  under the old order). Then a new slice opens. The VM ends the turn early
  when nothing else is ready. A sleeping VM gives up its slice. When it
  wakes, a new slice opens if it slept at least 2 ticks, otherwise the old
  one continues. A ready VM behind ordinary work gets the CPU at the next
  tick.
- The foreground share bank is one slice plus its turn: 22 x 50 per mille =
  1.1 ms. With the previous 1 ms bank the share would fall to 4.5 %.
- `fg_slicing` turns the slice off only in the replay's negative control.
- Records (`dosvm_perf.inc`, full screen only, in place of two of the four
  presenter rows a full screen skips):
  `group=vm_perf_preempt vm gen n pre svc sb starved dev boost share over present other fg=slices/turns/deferred/device_turns/slice_max`
  (preemptions by the scheduler's pick reason, `sched_pick_reason`; slice
  counters per window, `sched_fg_snapshot`; slice_max in ticks since boot) and
  `group=vm_perf_preempt_by ... top=name#id:reason:count/wait_us x4 rest=`.

Host evidence (production `task.c` through `tests/host/dos_foreground_share_test.c`
`duke_slice_replay`, 10 s at 10 us resolution). The model is the boot 93 mix:
the VM with a 0.2 ms HLT every 24 ms, the audio refill (5.33 ms / 0.28 ms),
the device worker (3 ms / 0.1 ms, assumed), the desktop in the share group
(5 ms / 0.15 ms, queued events), the 10 ms frame sampler and eight user
threads at priority 7 (50 ms / 0.1 ms):

| | VM preemptions/s | device | ordinary | VM wait max | desktop | refill wait max | user wait max | boosts / 2 s | share turns/s |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| before (control) | 710 | 485 | 225 | 1.3 ms | 30 pm | 290 us | 189 ms | 96 | 207 |
| after | 521 | 476 | 45 | 2.2 ms | 29 pm | 100 us | 217 ms | 125 | 66 |

The control reproduces the trial's 768 a second. Ordinary preemptions fall
5x, to one per slice. Device service is as prompt as before or more. The
desktop keeps its share, and VM CPU is unchanged: the model has no switch
cost, so the gain is fewer hand-offs. In this model the device band makes
most of the remaining preemptions. On the T23 the new records will show
whether that holds (the device worker's wake rate is not in any boot 93
record).

### R3.2 desktop.cfg only when it changed

Cause, in code: `settings.c` `position_write` removed and appended an icon's
line even when the position was the same, so laying out an unchanged desktop
in another order produced a different text; `shell.c` `icons_layout` (and
`icons_snap`) set `want_save` after every auto-arranged layout without
comparing. Every shortcut refresh therefore saved `desktop.cfg` (temporary
file, rename, two fsyncs: the `desktop#59` barriers of 1536-3072 bytes,
400-853 ms, s2 1251/1257/1266, 3555/3564/3572).

Fix: `position_write` keeps an identical line in place; `icons_layout` and
`icons_snap` ask for a save only when the position text changed;
`settings_save` (`desktop.c`) skips a text equal to the one the file holds
(`apps/desktop/settings_memo.h`: 64-bit FNV-1a digest and length of the last
completed write; forgotten at each submit until it completes, on a write
error, on a read of the file whose text differs, on a new session or
profile). A skip is logged as `[desktop] settings unchanged skipped=N
written=N bytes=N` at 1, 2, 4, 8 ... skips. Model: the registry's lazy flush
(RegFlushKey, Microsoft Learn: modifications are visible without a flush, the
lazy flush "is the most efficient way to manage registry writes", a flush "is
an expensive operation that significantly affects system-wide performance").

Host evidence: `desktop_arrange_test.h` (production shell through
`desktop_folder_test.c`): five auto-arranged refreshes ask for 5 saves with
HEAD's `shell.c`/`settings.c` (assertion fails) and 0 with the new ones; a new
icon still asks for one. `settings_memo_test.c`: HEAD's `settings.c` fails the
line-order check; the memo writes 0 of 6 unchanged refreshes and every real
change, writes again after a failed write, and forgets another writer's text.

### R3.3 First-entry snapshot

Unchanged, as decided: ScreenInit runs at the first full-screen entry once per
boot (round 2's `screen=init`), never at boot.

### What the next trial-machine log must show (Round 3)

Duke Nukem 3D in full screen, at least 3 minutes of play:
1. `group=vm_perf_preempt` in every play window: `starved=0`, `boost=0`,
   `over=0`, and `share` at most 50 per second of the window. Every
   non-device preemption is one background turn per 20 ms slice:
   `starved+boost+share+over` at most `fg` turns. `fg=` slices about
   window_s x 1000/22 or fewer, when the VM sleeps. `deferred` > 0.
   `slice_max` 20 or 21.
2. `group=vm_perf_preempt_by`: the top tasks are device-band tasks
   (`audio-re`, `device-w`, the VM clock) with reason `dev` or `svc`. A
   `desktop` or user task in the top four with `starved`/`share` and a count
   above 50 per second of the window is a defect.
3. `group=vm_perf_sched`: `pre` per second below boot 93's 768, by at least
   the boot 93 ordinary share (the new `vm_perf_preempt` row of the same window
   gives the split); `wait_ms` max at most 10; hist bins 3-4 zero.
4. `[cpu] boosts=` per 2 s may rise (boot 93: 176-178); `[sched] watchdog
   stall` must not appear.
5. No `[desktop] settings` save during play unless an icon moved or a setting
   changed: no `desktop#59` barrier after a `links-watch` job; a
   `[desktop] settings unchanged skipped=` line may appear.
6. Rounds 1-2 thresholds still hold (`vm-audio ... underruns=0` after the
   first window, `irq_latency_max_us<=10000`, `stretch_peak ms<=10`).
