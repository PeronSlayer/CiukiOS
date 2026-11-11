# fx-duke-t23: Duke Nukem 3D slow spots and weapon-sprite artifacts

Research and implementation: 2026-11-10 (host only). Directive:
`docs/directives/fx-duke-t23.md`. Evidence: the T23 play session on package 10
(boot 48, identity 982b2c54), dosvm/vm_perf excerpt only. This record covers
host evidence; the T23 confirmation belongs to the lead.

## 1. Slow spots: the guest clock ran on the VM's CPU time

### Evidence

Per 5 s window (n=6-64) the excerpt gives `vm_perf_cpu guest_us`,
`vm_perf_share off_cpu_us` and the `vm_perf_cost` rows. Before this fix
`dosvm_pit_sync` advanced the 8254 model by `dosvm_guest_clock + dosvm_io_clock`:
native guest time plus trapped I/O time. Every other monitor exit (`timer`,
`host_irq`, `pm_int`, `pm_flags`, `switch`, `other`) and the time other tasks
ran did not move it. Per window that clock is:

| | guest | monitor | off CPU | I/O exits | PIT clock |
| --- | ---: | ---: | ---: | ---: | ---: |
| n=8 | 72.2 % | 13.1 % | 14.7 % | 2.0 % | 74.2 % of wall |
| n=36 | 65.7 % | 17.2 % | 17.1 % | 6.6 % | 72.2 % |
| n=60 | 66.2 % | 16.0 % | 17.9 % | 5.1 % | 71.2 % |
| n=6-64 | | | | | min 68.4, max 76.3, mean 73.3 % |

Duke Nukem 3D counts game time with a 120 Hz task (`inittimer`:
`TS_ScheduleTask(timerhandler, TICRATE, ...)`, 3D Realms' GPL source,
`game.c`) and plays its MIDI/OPL music from another task of the same Apogee
Sound System task manager (`MIDI.C`: `TS_SetTaskRate(_MIDI_PlayRoutine,
(tempo * _MIDI_Division) / 60)`; `TASK_MAN.C` `TS_SetTimerToMaxTaskRate`
programs the PIT for the fastest task; Apogee's GPL audiolib as published in
https://github.com/skynettx/dosraptor/tree/master/audiolib/SOURCE). Both are
counted in IRQ 0 interrupts, so both ran at 68-76 % of real time, and lower
when the monitor or other tasks took more CPU: the game and its music slow
down together. The SB16 PCM path is paced by wall time (`dosvm_audio_advance`
with elapsed ms), which is why the transport and `vm-audio` show 0 underruns.
`[dosvm] perf_cost ... irq0=` gives 351-417 IRQ 0 per 2 s while playing,
`irq0_coalesced` grows by 20-75 per window.

The candidates in the directive, measured on the same rows:

- **Late/merged ticks:** `irq0_coalesced` 20-75 per 5 s (about 1-4 % of
  the deliveries) and `irq_delivery` mostly under 1 ms. Real, but small next
  to the 25-30 % the clock itself lost.
- **`rm_int` vector FE (`ax=1046`):** 241 exits, 7 ms per 5 s in n=36.
  Negligible.
- **`host_irq`:** 915 exits, 76 ms per 5 s (1.5 %); `timer` (the host's
  1 kHz tick inside the VM): 4284 exits, 300 ms (6 %). These are part of the
  monitor time the old clock did not count.
- **`vga_io`:** 1000 exits, 13 ms per 5 s (0.3 %).
- **PVI/lean refusals:** `if_on` and `recovery` refusals are policy counts;
  their cost is inside `pm_flags` (22 ms) and `pm_int` (40 ms).

### What fb8ed2796 (fx-wc2-pmflags) removes

Its exit bench gives 4 exits per OPL register write for Apogee's PM driver
(Duke) before, 1 after. In the trial the OPL ports 220h/222h took 7,300
exits and about 240 ms per 5 s (n=36: 3,511 + 3,810 exits, 120 + 117 ms):
about three quarters of that, some 180 ms or 3.6 % of the CPU, goes. But
those were I/O exits, already inside the old PIT clock, and the freed time
goes to the guest, also inside it. fb8ed2796 cannot move the game clock: the
deficit is the off-CPU time and the non-I/O monitor time, 25-30 % of wall
time, unchanged.

### Sources

- Intel 8254 Programmable Interval Timer, order 231164-005
  (https://www.scs.stanford.edu/10wi-cs140/pintos/specs/8254.pdf): the counter
  counts its CLK input (1.193182 MHz on the PC); the processor's activity does
  not stop it.
- DOSBox SVN r4494, `src/dosbox.cpp` `increaseticks()` and `Normal_Loop()`
  (https://sourceforge.net/p/dosbox/code-0/HEAD/tree/dosbox/trunk/src/dosbox.cpp):
  `ticksRemain = GetTicks() - ticksLast`, one `TIMER_AddTick()` (one emulated
  millisecond) per real millisecond, at most 20 caught up per pass; with
  automatic cycles it lowers `CPU_CycleMax` so the CPU budget, not the clock,
  gives way. `src/hardware/timer.cpp` schedules `PIT0_Event` on that emulated
  time (`PIC_FullIndex`).
- Microsoft Windows 3.1 DDK, Virtual Device Adaptation Guide
  (https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/): `Get_VM_Exec_Time`
  is the time a VM has executed, `Get_System_Time`/`Update_System_Clock` the
  system time VTD keeps; `VTD_Disable_Trapping` lets trusted VM code read the
  physical timer directly (so the VM's timer is the real-time timer); VPICD's
  `VID_IRET_Proc` text: VCD waits for the IRET before simulating another
  interrupt, "The Virtual Timer uses similar logic to prevent shoving too many
  timer interrupts into a virtual machine". These are 386 enhanced mode/9x
  sources, not NTVDM.
- Earlier CiukiOS records: `docs/validation/fx-irq0poll.md` (I/O time joined
  the old clock), `docs/validation/fx-dossched.md` (two-request bound).

### Decision and implementation

`src/kernel/vm/dosvm_pit.c` `dosvm_pit_sync`: the oscillator follows wall time
(the TSC stamp `dosvm_perf_stamp`) while the VM is not parked. The previous
clock (guest + I/O time + the ISA credit `dosvm_pit_io_delay`) stays a floor
per interval, so an OPL/gameport burst retired in one exit still advances the
timer at least by its bus time; what that floor runs ahead of wall time is
kept in `pit.lead` and paid back from the following wall time, so the
oscillator neither falls behind nor drifts ahead. Unchanged: parking (time
discarded), HLT intervals, at most two pending requests
(`DOSVM_PIT_OWED_MAX`, Windows' one-per-IRET rule), coalescing behind an
unfinished handler, and the foreground gate (`pit_foreground_ready`: 100 us or
half a period of foreground execution between two handlers), which keeps a
starved VM from running nothing but timer handlers. Like DOSBox, a VM short of
CPU now does less work per tick instead of seeing slower time.

The keyboard's held-break pacing (`dosvm_kbd.c`) measured guest exposure on
`pit.us`; it now uses `pit.exec_us`, which keeps exactly the previous clock,
so key handling is unchanged.

`vm_perf_service` gains `pit=E/D` (lead integration: one compact field for the 240-byte record; E = channel 0 periods in the window) and
D = its divisor as programmed, 0 meaning 65536), to compare the oscillator with wall time on the T23.

### Host evidence

`tests/host/dosvm_duke_t23_test.inc` (`CIUKI_VM_DUKET23=1`, also in the
default `dosvm_test` run) replays 5 s at 280 Hz (divisor 4261) on the
production trap/PIT/PIC/EOI/IRET/OPL paths with the trial's shares (guest,
non-I/O monitor, off CPU, a 30 us handler, one OPL register write per ms), in
V86, PM and reflected routes:

| Share | guest / monitor / off | Before (oscillator, IRQ 0) | After |
| --- | --- | --- | --- |
| typical (n=8) | 722 / 131 / 147 | 724 permille, 1013 of 1400 | 1000, 1399 of 1400 |
| spot (n=60) | 662 / 160 / 178 | 664 permille, 929 of 1400 | 1000, 1399 of 1400 |
| stress | 450 / 300 / 250 | 452 permille, 632 of 1400 | 1000, 1399 of 1400 |

Bound checked: oscillator 998-1002 permille of wall, IRQ 0 within 2 of the
programmed edges, at most two requests pending, no lost edge. The "before"
column is the same test on the base sources (`CIUKI_VM_DUKET23_MEASURE=1`
prints without checking); with the checks it fails at the first case.

Tests that encoded the old clock now state the new one: off-CPU time moves the
count (`dosvm_timer_pacing_test.inc` HLT, mixed timeline, two-VM fairness;
`dosvm_dospic_test.inc` slow calibration; `dosvm_opl_wait_test.inc`
descheduled probe; `dosvm_acc19_test.inc`), the foreground gate and the
two-request bound still hold, and the keyboard checks read `exec_us`.

## 2. Weapon-sprite artifacts: Build's chain mode, not the VM

### Evidence and sources

- The games disk's generated `DUKE3D.CFG` (`scripts/build_games_disk.py`)
  selected `ScreenMode = 0`, Build's "Chained" mode; the trial matches that
  disk (`play_dma=5 hz=22000`: 16-bit, 22000 Hz as that file sets).
- Ken Silverman's Build source, 1995-05-08 snapshot `SRC_9505/ENGINE.C`
  (`buildsrc-20190520.7z`, https://dukeworld.com/2001-current/source/buildsrc-20190520.7z,
  listed at https://forums.duke4.net/topic/10589-release-historical-build-engine-object-files-and-sources);
  `BUILD2.TXT` in KENBUILD.ZIP (http://advsys.net/ken/buildsrc/) gives the mode
  numbers (0 Chain, 1 VESA 2.0, 2 Screen-Buffer, ...). `initengine`: chain mode
  uses `chainsiz = (320*200/4 + 255) & ~255 = 16128`, `chainnumpages = 65536 /
  chainsiz = 4`. `nextpage()` case 0: `koutpw(0x3d4, 0xc + (chainplace &
  0xff00))`, advance `chainplace`, wrap before B0000h, and `limitrate()` (wait
  for vertical retrace) only `if (chainnumpages == 2)`. With four pages the
  next frame is drawn at once.
- The shipped Duke Nukem 3D 1.3D shareware `DUKE3D.EXE` (SHA-256 `6e6f5159...`,
  the games disk's pinned file, disassembled locally, no bytes copied) has the
  same sequence: one OUTW to 3D4h with index 0Ch, the page advance and wrap at
  B0000h, then a compare of the page count with 2 that skips the 3DAh bit-3
  loops. Its other 3DAh loops belong to the stereo and banked SVGA paths.
- Abrash, Graphics Programming Black Book, ch. 23 and 49
  (https://www.phatcode.net/res/224/files/html/ch23/23-05.html,
  https://www.phatcode.net/res/224/files/html/ch49/49-05.html): the VGA latches
  the start address once per frame at the start of vertical sync; a program
  must wait for vertical sync after a flip before drawing into the page it
  just left ("so the other page will be invisible when we start drawing to it").
- The trial: `vm_perf_vga ... exits=` 1000-1436 per 5 s, all port 3D4h, one
  per frame: 200-287 frames a second.

With four pages and no wait, the page being drawn is the one on screen
whenever no vertical retrace fell in the last two frames, i.e. above twice
the refresh rate (120 frames a second at 60 Hz, 140 at 70 Hz). The weapon is
drawn last, so the visible page shows the scene through it. Native DOS on
the same machine draws the same way. The directive's hypothesis (a start-address write or
a 3DAh read applied at the wrong time by the VM) does not hold: under direct
VGA ownership `dosvm_fullscreen_port` forwards the CRTC pair to the adapter
immediately, byte for byte (the hardware latches it), and 3DAh is the
adapter's own port unless the adapter's VR bit does not toggle
(`fullscreen_status_virtual`, fx-war2ret). Duke's chain mode does not read
3DAh at all with four pages. Windows 98 runs a full-screen VM on the same
hardware the same way, so the VM must not alter this sequence (owner's
driver method: trust the hardware).

### Decision

The CiukiOS-generated `DUKE3D.CFG` selects `ScreenMode = 2` (Screen Buffered:
mode 13h, the frame drawn in RAM and copied whole to A0000h). Displayed
memory only receives finished frames; a fast frame can tear between two
complete frames but never shows a scene without its weapon. It is also the
fastest Build mode on VGA hardware in community measurements (Duke4.net,
https://forums.duke4.net/topic/11543-dosbox-duke3d-and-s3-vbecore-20). The
pinned retail-style install (`tests/dos-titles/games20.json`) already ships
`ScreenMode = 2`.

### Host evidence

`tests/host/test_games_disk.py` `test_screen_mode_never_draws_into_the_displayed_page`:
a model of Build's flip sequence above against a VGA that latches at vertical
retrace. Chain mode draws into the displayed page at 287 frames a second at
60 and 70 Hz and not at 60 frames a second (model check); the generated
configuration must draw none at 35-400 frames a second. With `ScreenMode = 0`
it fails 10 of 14 cases; with 2 it passes.

## 3. What still needs the T23

In BOOT.LOG, Duke Nukem 3D from the Games menu, full screen, during play:

- `group=vm_perf_service ... pit=E/D`: `E` within 1 % of
  `5 * 1193182 / D` (wall-time oscillator). Before, it would have been
  65-80 % of that.
- `[dosvm] perf_cost ... irq0=N` (every 2 s): `N` close to
  `2 * 1193182 / D`, not the 351-417 of boot 48.
- `[vm-audio] vm=... irq_delivery ... irq0_coalesced=` grows by at most a few
  percent of the deliveries per window.
- `group=vm_perf_vga vm=... fullscreen=1 vbe=0 exits=` stays near
  zero: Screen Buffered mode does not flip with 3D4h (in boot 48: 1000-1436).
- `group=vm_perf_share`: `guest_permille` and `off_cpu_us` as before; the fix
  does not add CPU work.
- Audible check: music tempo steady while moving through busy areas; the game
  speed (doors, enemies) no longer drops in those areas. The weapon sprite
  never shows the scene through it.
