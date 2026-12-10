# fx-fsload validation: background waste and DOS hot paths

Directive: fx-fsload (`docs/directives/fx-fsload.md`, in git history). Worktree `wt/fx-fsload`
from `wt/beta-img8` (`1e349e267`). Host evidence only; no QEMU, no image.

## Trial figures (T23, image img8, BOOT.LOG of `712f000a`)

All figures are from the private boot log, read in place; only these
aggregates are recorded here.

| Item | Measured |
| --- | --- |
| Boot log | 9328 physical writes, 40,296,448 bytes in 3859 s; `rotations=0`, so the whole session's text (20,933 lines, about 2.7 MiB) was written 15 times over |
| `[storage] barrier` lines | 8070 of 20,933; 6798 of them by `storage-writer#15`, the boot-log writer's own barriers, in bursts of 4 + 4 about 17 ms apart, every time a protected line arrived |
| Idle desktop, 2 s window | `idle_pm=816`, `switches=12544`, `wakeups=9871`; `storage-writer#15` 61 permille, `device-work#9` 50 permille |
| Duke Nukem 3D full screen (`gen=29920`, 95.5 s of windows) | guest 43.9 %, monitor 18.0 %; `[cpu] top`: dosvm 606-638, audio-resample 38-86, desktop#46 65-79, storage-writer 62-65, device-work 47-52 permille |
| Warcraft II (`gen=32232`, 120.3 s of windows) | guest 20.3 %, monitor 41.7 %; `pm_int` 546,079 exits, 18.80 s (34.4 us an exit); 486,286 of them `INT 21h AH=2Ch` from protected mode; `pm_flags` 1,972,744 exits, 9.34 s (4.7 us); `io` 375,170 exits, 4.39 s; `vga_io` 95,566 exits, 7.25 s |
| Session averages of `[cpu] top` (when listed) | desktop#46 64, storage-writer#15 61, device-work#9 52 permille |

`device-work#9` ran every millisecond: the PIT top half queued the Win32
shared-page publication on every tick (`pic_pit.c`), 1000 wake-ups and 2000
switches a second whatever the load. `storage-writer#15` polls every 10 ms
and took and released the VFS namespace 52 times a pass (26 letters in the
writeback error scan, 26 in the free-space census), about 5200
`vfs_lock`/`vfs_unlock` pairs a second, each unlock walking 26 drives.

## Windows 98 behaviour (research)

- **System VM and DOS VMs.** Windows 98 Resource Kit, chapter 28,
  *Virtual Machine Manager* (`build/rskt/wrkc28_4.htm`, "Process Scheduling
  and Multitasking"): the System VM holds the system processes and the
  Win32 applications, each MS-DOS application runs in its own VM, and Win32
  threads are preemptively multitasked. The only mode in which nothing else
  competes is *MS-DOS mode* ("MS-DOS-based applications that must have
  exclusive access to system resources"), a separate restart, not a
  full-screen VM. Chapter 25, *Configuring Applications*
  (`wrkc25_3.htm`, "Running MS-DOS-based games"): Windows 98 manages
  foreground and background priorities and "exclusive priority" for games
  itself (Apps.inf), and the PIF option abbreviation `exc` is the *mouse*
  Exclusive mode. Windows 3.1's per-PIF "Exclusive" execution option has
  no Windows 98 property-sheet equivalent.
- **Consequence.** A full-screen DOS VM under Windows 98 is not alone on
  the CPU: the System VM keeps running in the background. What it does not
  do is draw: the display belongs to the DOS VM's virtual display device
  while it is full screen, so the shell has nothing to compose. CiukiOS's
  f1-98 desktop share (25 %, a top-up of demand, not a reservation of idle
  time) therefore stays; the waste was the desktop's own work while it
  could not draw.
- **Interrupt flag for DPMI clients.** R. Chen, "Getting MS-DOS games to
  run on Windows 95: The interrupt flag", The Old New Thing, 2016-04-11
  (<https://devblogs.microsoft.com/oldnewthing/20160411-00/?p=93281>):
  Windows withheld I/O privilege from protected-mode clients, so CLI traps
  and PUSHF/POPF do not; Windows 95 recognised the `pushf; cli ... popf`
  pattern at the trapped CLI and set TF in the saved image. This is the
  model `dpmi_dispatch.c` already follows (f3-06, fx-16). DPMI 0.9 section
  2.4 (<https://cvs.gedasymbols.org/djgpp/doc/dpmi/ch4.4.1.html>): the host
  keeps a virtual interrupt flag per VM and may trap CLI/STI. Intel SDM
  Vol. 3, CR4.PVI: with PVI, CPL 3 and IOPL < 3, CLI/STI change VIF
  without a trap; POPF is unaffected. No source shows Windows 9x using PVI.
- **INT 21h from protected mode.** Microsoft, *MS-DOS API Extensions for
  DPMI Hosts* 0.04 (already cited by `dpmi_dos.c`): register-only functions
  are reflected to the V86 DOS. AH=2Ch is register-only; under Windows 98
  the V86 DOS answers it from the VM's BIOS tick count, which the VTD
  virtualises per VM. No document found states its cost there.
- **Sound Blaster status reads.** Creative, *Sound Blaster Series Hardware
  Programming Guide*: 2xEh bit 7 = read data available (reading it also
  acknowledges the 8-bit IRQ), 2xCh bit 7 = write buffer busy, 2xAh = read
  data. DOSBox-X `sblaster.cpp` (`read_sb`) answers them from state
  (`0xFF`/`0x7F`). `dosvm_sb16.c sb_io` already does: no DSP work on a
  status read. The 220h/222h exits in the trial are the OPL3 status/index
  ports of an SB16 (2x0h-2x3h), not DSP status.
- **Windows NT is not the model.** NTVDM is a different architecture; it
  is cited only for the clock-interrupt precedent below.

## Changes

1. **Boot-log pressure mark** (`src/kernel/core/bootlog.c`). A
   non-coalescible line (or high water, or an expired sparse window) now
   asks for the bytes captured up to that moment (`press_locked` records
   the ring and prefix watermarks). Once they are written, pressure ends,
   even if the drain's own `[storage] barrier` record (coalescible) arrived
   meanwhile; that tail starts a fresh ten-second sparse window and joins
   the next write. Protected lines are still written at once; nothing is
   dropped. Before, the barrier record of each write kept `pending` above
   zero, so one protected line produced 4 blocks a turn, two turns, until
   the barrier log cap (8 a device per 2 s) stopped feeding it.
2. **Win32 shared page in the PIT top half** (`src/kernel/arch/pic_pit.c`).
   `w32_shared_publish` (one page, a few stores, IF already clear) runs on
   every tick in the interrupt, as Windows NT's clock interrupt updates
   KUSER_SHARED_DATA's tick and interrupt time; only the PID 1 deadline
   wake (`security_tick`, which already ran once per 100 ticks) is queued,
   every 100 ticks. The 100 us top-half budget of f0-46 is unaffected (the
   publication is about 1 us).
3. **Storage writer pass** (`src/kernel/fs/mount.c`). The writeback error
   scan and the census skip absent drive letters before taking the
   namespace; `present` changes only under the namespace lock and is
   checked again under it.
4. **Desktop while the display is refused** (`apps/desktop/compositor.c`,
   `desktop.c`, `desktop.h`). After 8 consecutive refused frames (the
   full-screen VM owns the adapter, or the grant query fails) the retry
   waits 100 ms instead of 16.7 ms; `display_poll` ends the wait as soon as
   the display changes hands, and input and client messages still wake the
   loop at once. Each retry used to run a complete service turn and compose
   the retained damage (the taskbar clock) again, 60 times a second.
5. **PM INT 21h AH=2Ch** (`src/kernel/vm/dosvm_bios.c dosvm_dos_time`,
   `dpmi_dispatch.c dpmi_default_int`, `dos_file_vm.c
   dosvm_file_kernel_int21`). When the host's default handler would reflect
   the call and the reflection could only reach the monitor's own clock
   (real-mode INT 21h vector still the bound CiukiDOS kernel's entry in the
   DOS data segment, ErrorMode 0, INT 1Ah still the BIOS stub, no midnight
   flag pending), the monitor answers from the same virtual BIOS clock:
   `dosvm_pit_sync` + `dosvm_bios_clock`, then the CLOCK$ driver's exact
   32-bit arithmetic (FreeDOS 2043 `sysclk.c`, C_INPUT). CH/CL/DH/DL as the
   kernel returns them, AL and the high register halves unchanged. A
   pending midnight goes the real-mode way, whose INT 1Ah consumes 40:70h
   and advances the kernel's day count (`rdpcclk.asm`), so the date rolls
   over as before. Known difference: with `BREAK=ON` the kernel would have
   checked Ctrl-Break on this call; the next DOS call checks it.

## Rejected after measurement

- **No desktop share ahead of a full-screen VM** (scheduler,
  `share_pick`). On the f1-98 replay with a desktop member that never
  blocks, the VM rose from >= 54.45 to >= 69.79 ms per 100 ms, but the
  desktop fell to 0.90-10.90 ms, the pre-f1-98 starvation level. Windows 98
  keeps the System VM running beside a full-screen DOS VM (above), so the
  change was reverted. With changes 2-4 the desktop and the device class no
  longer ask for that CPU, which is where the trial's share went.
- **PVI for `pm_flags`.** Not implemented: the fx-16/f3-06 image arming
  and the fx-raptorkbd STI shadow step both depend on the CLI/STI traps,
  and Windows 9x itself trapped them (Chen). Cost left: Warcraft II 1.97 M
  exits, 9.34 s in 120.3 s (7.8 % of the CPU).

## Host evidence

| Model | Before | After |
| --- | --- | --- |
| `bootlog_test` self-barrier (one protected line every 5 s, writer every 10 ms, 60 s; each write logs its barrier) | unbounded chain in the model (24,000 writes; on the T23 the barrier cap stops it at about 8 a line) | 12 writes, one per protected line |
| `t23_vm_clock_test`, full screen, no key, fx-9 (423b803a replay; model cost 4 us a shared tick) | vm 65.6 %, device 28.4 %, device-work 5.6 % | vm 68.4 %, device 25.6 %, device-work 2.8 % |
| same, window, no key | vm 56.6 %, device-work 5.6 % | vm 59.4 %, device-work 2.8 % |
| `dosvm_exit_bench` PM INT 21h AH=2Ch, host ns a call (fake DOS: no kernel dispatcher, CLOCK$ or INT 1Ah exit, no hardware ring transitions) | 784 (reflection, IRET, return stub) | 377 |
| `dosvm_exit_bench` poll, host ns an exit | 3DAh 68, 388h 72, 220h 68, 222h 65, 22Eh 189 | unchanged (no OPL/SB change) |
| f1-98 share replay, desktop member always ready, full-screen focus experiment (reverted) | VM >= 54.45 ms / 100 ms, desktop 23.75-26.24 ms | VM >= 69.79 ms, desktop 0.90-10.90 ms (starvation level) |

The host exit bench cannot reproduce the T23's per-exit costs (34 us a PM
INT 21h exit, 20 us an OPL port exit against 4 us for 3DAh): on the host
all four ports cost the same 65-72 ns. The part of the T23 figure that
lies in the hardware transitions, the serialised TSC reads and the IRQ
work done on the same exits is not in the model.

## Estimated effect on the trial workloads

- **Warcraft II.** 486,286 of 546,079 `pm_int` exits were AH=2Ch; at the
  trial's 34.4 us each that is 16.7 s of 120.3 s (13.9 % of the CPU) plus
  the guest time of the real-mode path. Answered in the monitor at roughly
  one exit and the clock arithmetic (assume 4-6 us on the T23), about
  11-12 % of the CPU returns to the game. Only while no midnight is pending
  and no real-mode hook exists; otherwise unchanged.
- **Every full-screen game and the idle desktop.** device-work loses 1000
  wake-ups and 2000 switches a second (47-52 permille on the T23, model
  5.6 -> 2.8 %); the desktop stops retrying 60 frames a second while the VM
  owns the display (65-79 permille, expected below 10); the storage writer
  takes about 10 of its 52 namespace turns a pass; the boot log writes
  about one block per protected line instead of eight, about 85 % fewer
  writes and barriers (40 MiB for the trial session becomes about 5 MiB).
  Together roughly 12-15 % of the CPU in the Duke Nukem 3D windows, where
  the VM had 61.8 %; to be confirmed by the next trial's `[cpu] top`.

## Open, with numbers (not changed)

- `pm_flags` (Warcraft II 1.97 M exits, 9.34 s, 7.8 %): see above (PVI).
- `vga_io` (Warcraft II 95,566 exits, 7.25 s, 75.9 us an exit, 6.0 %): the
  costliest exit per call; not in this directive's scope, needs its own
  profile (3DAh polls cost 4.3 us; the 76 us average is dominated by other
  VGA ports or their presenter work).
- OPL ports 220h/222h (22,155 exits, 454 ms per 5 s, about 20 us an exit
  on the T23, 65-72 ns on the host): each access runs `dosvm_pit_io_delay`
  (PIT resync, BIOS clock, two serialised TSC reads) and the burst checks
  resync again; the host model does not show the cost, so no change was
  made without a hardware profile.
- `audio-resample#20` 38-86 permille and `bios-input#41` 50 permille beside
  Quake III; desktop#46 at 200 permille under Quake III's display lease
  (`v3_lease_state` keeps the frame cadence on purpose: the lease end is
  polled there). Not changed.

## Tests (all `nice -n 19`, worktree, final sources)

- `scripts/test/host_kernel_tests.sh` (full): rc=0; SUMMARY dos-file-api
  7/0, joystick 3/0, dosvm 19/0, audio 12/0, H57 17/0, dos-unified-file
  1/0; DOS memory (DOSMEM PASS) and DOS extenders (DOSX PASS: DOS/4GW 1.97
  client, Warcraft II demo) inside it.
- `scripts/test/host_kernel_tests.sh --dosvm`: SUMMARY dosvm 20/0, rc=0
  (includes the new get-time test and the exit bench rows).
- `tests/host/dos/run_unified_file.sh --deice`: H57 17 groups, 0 failed.
- `tests/host/dos/run_dos_memory.sh`: DOSMEM PASS.
- `python3 -m unittest discover -s tests/host/dos`: 98 tests OK (4 skipped).
- `tests/host/test_kernel_latency.py`: 16 tests OK (t23_vm_clock_test,
  t23_desktop_share_test, timer/audio load).
- `scripts/test/host_fs_tests.sh --bootlog`: all PASS, including the new
  self-barrier case; the case fails on HEAD's `bootlog.c`.
- `tests/host/test_desktop_performance.py`, `tests/host/desktop/test_desktop.py`: OK.
