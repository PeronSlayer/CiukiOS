# fx-t34-dos: DOS handle reads and seeks answered by the monitor

Directive: lead directive 2026-11-10 01:15 (Duke Nukem 3D in full screen on
real hardware, image img34 at `bf7a91db2`). Worktree `wt/fx-t34-dos` from
`wt/beta-img34`. Host evidence only; no QEMU, no image.

## Hardware figures (img34 session log, read in place)

Duke Nukem 3D shareware, DOS/4GW Professional, VM 1 generation 5923,
`fullscreen_request` to `fullscreen=0`. Each `vm_perf_*` window is 5 s.

| Window | What the game does | Guest | Monitor | Off CPU | Largest monitor costs |
| --- | --- | --- | --- | --- | --- |
| n=2 | DOS/4GW loads DUKE3D.EXE | 10 % | 32 % | 58 % | `rm_int` 10,564 exits 403 ms; `dpmi` 9,324 exits 257 ms; INT FEh 5,348 calls |
| n=3 | start-up, full-screen entry | 18 % | 43 % | 39 % | `pm_int` 34,926 exits 1,074 ms (30.7 us each); `pm_flags` 107,656 exits 662 ms |
| n=5 | level load | 30 % | 42 % | 27 % | `rm_int` 7,936 exits 694 ms; INT FEh 6,830 calls 534 ms (78 us each); INT 31h 6,043 calls (`0302h`); disk 81 reads, 5.3 MB |
| n=6, n=7 | first seconds of play (sounds and tiles cached on demand) | 61 %, 58 % | 18 %, 20 % | 21 %, 22 % | `rm_int` 1,554 / 2,357 exits 53 / 189 ms; `pm_int` 3,117 / 876 |
| n=8 to n=16 | play | 66-71 % | 11-13 % | 18-20 % | `timer` 4,230-4,410 exits 245-265 ms (58 us each); `io` 3,200-6,400 exits 57-141 ms (OPL 220h/222h); `pm_int` 540-1,460 (INT 33h AX=0003h) |

What the counters say:

- The `pm_int` storm of n=3 is not file reading. Only 981 INT FEh exits
  (the host's real-mode return stub plus the kernel gates) happened in that
  window, so at most about a thousand of the 34,926 protected-mode INT 21h
  calls entered DOS. The rest were answered in the monitor, which for
  INT 21h means AH=2Ch (fx-fsload's `dosvm_dos_time`); the 2 s serial row
  of the same window reads `ax=2c00 calls=21653`. A start-up loop polling
  the DOS time costs the same wall time whatever each call costs.
- File loading is the INT 31h `0302h` path. DOS/4GW passes INT 21h to DOS
  itself: it copies through its real-mode transfer buffer and calls the
  IVT 21h entry with DPMI `0302h` (already observed in `dpmi_switch.c` and
  the f3-61 trace). Each call then runs the CiukiDOS kernel in V86, which
  reaches the VMM IFS through its redirector gate (INT FEh at F000:1C06h)
  and returns through the host stub (INT FEh at F000:1046h): an INT 31h
  exit, two INT FEh exits (78 us each in n=5) and the V86 flag exits of the
  kernel path (`rm_pushf/popf/cli/sti` 23,757 exits, 274 ms in n=5).
- During play, INT 21h is absent (`pm_int` is INT 33h mouse polling) except
  when the game caches a sound or tile on demand (n=6, n=7): those reads go
  the same route and show as `rm_int` bursts of 50-190 ms in a window, a
  hitch on screen.
- The Sound Blaster mixer and acknowledge ports (224h, 225h, 22Fh, about
  250 exits a window, 6 ms) are the Apogee Sound System's per-interrupt
  status read and are not a material cost. The steady-state play costs are
  the host timer exit (5 % of the CPU, 43 us of it in the exit's ordinary
  tail, `vm_perf_phase cause=timer ns=12084/2605/0/45246/1226`) and the
  time other tasks take (`[cpu] top`: audio-refill 85, vm-clock 46,
  device-work 31, desktop 19 permille). They are recorded as open below.

## Windows 98 behaviour (research)

- Windows 98 Resource Kit, chapter 28, *Installable File Systems*
  (`build/rskt/wrkc28_5.htm` of the owner's media): the IFS Manager
  arbitrates every file system access; VFAT "provides a protected-mode code
  path for manipulating the file system"; file system drivers are ring 0
  components.
- R. Chen, "What was the role of MS-DOS in Windows 95?", The Old New Thing,
  2007-12-24 (<https://devblogs.microsoft.com/oldnewthing/20071224-00/?p=24063>):
  a program's INT 21h reaches the 32-bit file system manager first; only
  if it detected that somebody had hooked the INT 21h vector did it jump
  back into the 16-bit code to let the hook run.
- Windows 95 DDK, `Hook_V86_Int_Chain`
  (<https://techshelps.github.io/MSDN/WIN95DDK/HTML/S30E9.HTM>): a VxD's V86
  interrupt hook is called before the interrupt is reflected into V86 mode
  and either services it or passes it on; and *Routing Requests to the
  FSDs* (<https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2F6E.HTM>): the
  system switches mode only to go from the V86 program to the protected-mode
  file system.
- S. Mitchell, *Inside the Windows 95 File System*, O'Reilly 1997, the
  INT 21h dispatcher and the handle-based services of IFSMgr.
- DPMI 0.9 (<https://cvs.gedasymbols.org/djgpp/doc/dpmi/>), sections 11.1
  and 11.3: `0300h` simulates a real-mode interrupt and `0302h` calls a
  real-mode procedure with an IRET frame; both return the real-mode
  registers and flags in the call structure. Section 3.2: the host's
  default handler reflects a protected-mode INT to real mode.
- Microsoft, *MS-DOS API Extensions for DPMI Hosts* 0.04 (already cited in
  `dpmi_dos.c`), section 8.2.4: 3Fh/40h from protected mode return the
  total count in AX/EAX.
- FreeDOS kernel 2043, the base of the CiukiDOS fork
  (`third_party/freedos/unified`): `inthndlr.c` `int21_service` (CritErrCode
  cleared for AH 38h-4Fh, ErrorMode cleared for AH > 0Ch, `long_check` /
  `short_check`), `dosfns.c` `get_sft_idx`, `idx_to_sft`, `DosRWSft`
  (O_WRONLY read is DE_ACCESS; a redirector SFT goes to `remote_rw`, 1108h),
  `SftSeek` (modes 0-2; seek from the end of a shared SFT asks the
  redirector, 1121h); RBIL INT 21h/3Fh and 42h.

Windows NT's NTVDM is a different architecture and is not the model.

## Decision

The monitor answers INT 21h AH=3Fh (read) and AH=42h (seek) on a handle of
an SFT the VMM's IFS owns, at every point where the real-mode INT 21h would
be entered, with the result the CiukiDOS kernel produces, as Windows 98's
IFS Manager answers INT 21h from a DOS VM in ring 0:

| Entry | Before | After |
| --- | --- | --- |
| V86 `INT 21h` of a real-mode program (`dosvm.c` `interrupt_dispatch`) | kernel in V86, redirector gate INT FEh, kernel IRET | answered at the trap |
| DPMI `0300h` BL=21h and `0302h` to the IVT 21h entry (`dpmi_switch.c` `dpmi_translation`; DOS/4GW, DJGPP/CWSDPMI programs) | REALCALL record, kernel in V86, gate, return stub INT FEh | call structure written in place, CF clear, no V86 entry |
| protected-mode INT 21h 3Fh through the host's translation (`dpmi_dos.c`) | one V86 round trip per translation-buffer chunk (about 15.5 KiB) | the whole count straight into the client's buffer |
| protected-mode INT 21h 42h through the host's default reflection (`dpmi_dispatch.c`) | reflected to the kernel | answered at the trap |

The shared core is `dfv2_ifs_handle_fast` (`dos_unified_ifs.c`); the
transfer is the same code the gate runs (`rw_transfer`, split out of
`do_rw`, including the sec-k05 per-transfer recheck of the retained
subject). It declines, and the kernel runs the call as before, when:

- IVT 21h is not the bound kernel's own entry or ErrorMode is set
  (`dosvm_file_kernel_int21`, as fx-fsload's 2Ch): a real-mode hook must
  see the call, as Chen describes;
- InDOS is set, a critical-error callback is pending, an INT 24h Retry is
  armed, the binding is not bound or is dead;
- the handle is not open in the current PSP's JFT (SDA+10h), its SFT is not
  an owned redirector SFT of this binding (device, foreign, forged or stale
  descriptions), or a read is on a write-only handle (the kernel returns
  error 5);
- a seek from the end on an SFT opened with a sharing mode (the kernel's
  `remote_lseek`), or AL > 2;
- the transfer ended in an error with no byte moved (the kernel replays it
  and raises its own error or INT 24h; the SFT position is unchanged).

Writes (40h) stay on the kernel route: they carry the durability rules of
the journal (`write_ready`, O_SYNC, dirty state) and games write rarely.
Open and close are once per file.

Known differences from running the kernel for these two functions: the
kernel's scratch state for the call (`lpCurSft`, `current_filepos`, the
saved user stack pointer at PSP:2Eh) is not updated, and with BREAK=ON the
kernel would have checked Ctrl-Break on the call (as fx-fsload's 2Ch; the
next kernel call checks it). Windows 98's IFS Manager does not run the
real-mode kernel for these calls either.

Evidence for hardware: a `[dosvm] ifs_fast vm=N reads=R seeks=S bytes=B
declined=D gate_reads=G` row with the 2 s serial perf rows whenever the
counters changed.

## Host evidence

`tests/host/dos/run_dos_fileio.sh` (DOSFIO): the kernel=unified guest on the
production VM code with libx86emu, two probes, each on the kernel-only
route (`GUEST_NO_FILE_FAST=1`, `struct dosvm.file_fast_off`, never set by
the kernel) and the monitor route; every byte read is checked against the
file's formula.

Each probe runs 1, 1 and 9 passes over a 14-entry seek + read table in one
boot (IRQ 0 masked meanwhile); the third run less the second is 112 seeks
and 112 reads, with program load, shell and extender start-up cancelled.
Exits are the program's own (#GP, #PF, other); host timer exits and the
fx-16 return tracker's start-up #DB seeds are printed apart.

| Probe (224 calls) | Route | Exits | Per call | V86 exits (rm_int / rm_iret / rm_flags) | Other exits | Kernel gate requests | Host monitor ns per call |
| --- | --- | --- | --- | --- | --- | --- | --- |
| READPAT.COM, real mode | kernel-only | 3,584 | 16.0 | 1,008 / 672 / 1,904 | - | 112 | 59,000 |
| | monitor | 215 | 0.96 | 221 / 0 / 0 | - | 0 | 21,616 |
| READPM.COM, raw 32-bit DPMI, host INT 21h | kernel-only | 7,808 | 34.9 | 1,784 / 1,272 / 4,304 | switch 448 | 312 (TLB chunks) | 146,223 |
| | monitor | 224 | 1.0 | 0 | pm_int 224 | 0 | 32,545 |
| READ4GW.EXE, DOS/4GW 1.97 | kernel-only | 23,248 | 103.8 | 2,386 / 1,251 / 6,706 | pm_int 2,784, pm_flags 6,928, switch 1,260, other 1,935 | 512 (8 KiB chunks) | 414,540 |
| | monitor | 12,272 | 54.8 | 0 | pm_int 2,784, pm_flags 6,928, other 2,560 | 0 | 243,853 |

All reads verified byte for byte on both routes; the monitor route answered
every read and seek (fast counters 112/512 reads, 112 seeks, 0 declined in
the measured span) and the kernel-only route none. The DOS/4GW client keeps
its own protected-mode work per 8 KiB transfer-buffer chunk (about five
INT 31h calls and thirteen CLI/STI a chunk), which Windows 98 also traps.

Note (READPM): a raw client without CLI sites keeps the fx-16 return
tracker seeding for DPMI_SEED_IDLE_MS after it starts; an INT completed in
protected mode is followed by up to 16 tracked branches (#DB) in that
window, as for every INT 31h or INT 21h 2Ch the host already completes in
place. The kernel-only route left protected mode on each call and was not
seeded. The 1-pass runs fall inside the window (8,600 #DB each), the 9-pass
run mostly outside (1,041). DOS/4GW is not affected (4 #DB in the span).

T23 weighting (per-exit costs of the img34 log: rm_int 30 us without IFS
work, rm_iret 19, rm_flags 11, switch 28, pm_int 31, pm_flags 7, other 24):

| Probe | Kernel-only | Monitor | Per call |
| --- | --- | --- | --- |
| READPAT.COM | 63.9 ms | 6.6 ms | 285 us -> 30 us |
| READ4GW.EXE | 385.7 ms | 196.2 ms | 1.72 ms -> 0.88 ms (753 -> 383 us an 8 KiB chunk) |

On the img34 level-load window (n=5) the exits this route removes cost
rm_int 694 ms (less the IFS transfer inside it), rm_iret 76 ms, V86 flags
274 ms and mode switches 153 ms of the 2.12 s of monitor time in 5 s; the
expected window keeps the INT 31h, PM flags and the transfer itself, about
1.0-1.2 s of monitor time (guest share from 30 % towards 50 %). The same
applies to the on-demand sound and tile loads during play (n=6, n=7:
rm_int 53/189 ms, switch 69/44 ms).

Suites: DOSFIO PASS; `host_kernel_tests.sh --dosvm` 24/24; H57
`run_unified_file.sh` 17 groups, 16 CPU boots (quakeopen 0300h/0301h/0302h
and V86, pakread); DOSMEM PASS; H56 PASS; `run_file_api.sh` 8/8;
`run_dos_extenders.sh`: proof batch, DPMI4GW (DOS/4GW 1.97) and DOSMOUSE
PASS; the Warcraft II EMS replay timed out at the harness's 1800 s limit at
simulated t=14 s of 36 s (the known slow case), which aborted the script
before the Duke cases; both Duke Nukem 3D v1.3d cases (DUKE3D.BAT, bound
DOS/4GW Professional, with and without EMMXXXX0) were then run alone with
the suite's own functions and pass (start-up to the FLDZ frontier). In that
start-up the real DOS/4GW Professional and DUKE3D.EXE had 359 of 500 IFS
reads (1,361,222 of 1,491,020 bytes) and 222 seeks answered by the monitor,
0 declined: the 0302h route of the shipped extender reaches the new path.

## Open (not changed here)

- Host timer exit during play: 4,300 exits a window, 58 us each (5 % of
  the CPU), 43 us in the ordinary tail.
- Time the VM is off the CPU during play: 18-20 %; `[cpu] top` lists
  audio-refill 8.5 %, vm-clock 4.6 %, device-work 3.1 %, desktop 1.9 %.
- OPL status reads (220h/222h): 21-36 us an exit on the T23 in play.

## Sharing semantics of the monitor route (lead request 2026-11-10)

The monitor route reads the JFT of the current PSP and the SFT entry in DOS
memory and writes the position back into the SFT, as K2043 does, so:

- duplicated handles (45h) and handles a child PSP inherits (55h, then 50h
  to make it current) name the same SFT and share its position;
- a region locked with 5Ch stays subject to the VFS lock check of the same
  transfer code the gate runs (`rw_transfer`, owner from the SFT's PSP); a
  lock violation is an error with no byte moved, so the call is declined
  and the kernel raises its own error or INT 24h;
- a read at or past the end of the file returns AX=0, CF clear, and leaves
  the position unchanged (`rw_transfer` publishes position + 0).

READPAT.COM phase 5 checks each of these (a 45h duplicate reads at the
original's position and moves it; a 55h child's inherited handle reads at
the shared position and closes only its own reference; the locked region
reads through the duplicate, then unlocks; seek to 50000h and read returns
0 with the position kept) and passes on both routes, so both routes give
the same answers.

## Play costs (lead request 2026-11-10): vm-clock, timer exit, refill, device-work

T23 img34 play windows n=8 to n=16: `[cpu] top` dosvm 746, audio-refill 85,
vm-clock 46, device-work 31, desktop 19 permille; `vm_perf_service`
timer_us 66 ms and audio_us 36 ms in 5 s (4,998 ticks: the VM clock turn
itself is 13 + 7 us a tick); timer exits 4,230-4,410 a window at 58 us
(entry 12, tail 43 us).

Windows 98 reference: VTD virtualises the timer per VM and VPICD simulates
IRQ 0 into a VM when that VM runs; global and per-VM time-outs
(Set_VM_Time_Out counts the VM's own run time, Set_Global_Time_Out wall
time) call their callbacks in ring 0 from the one timer interrupt, with a
tardiness in ECX (Win95 DDK, *Time-Out Callback Procedures*,
<https://techshelps.github.io/MSDN/WIN95DDK/HTML/S32E4.HTM>; Virtual
Devices 3.1, *Set_VM_Time_Out*,
<https://fragglet.github.io/dos-help-files/vdag31qh.hlp/Set_VM_Time_Out.html>;
KB Q169592 on their asynchronous use,
<https://techshelps.github.io/MSDN/KB/Source/win32ddk/q169592.htm>). No
second thread is switched in per tick for a VM's timer and DMA bookkeeping.

**vm-clock, changed.** fx-9 moved the VM clock to its own audio-class task
woken by every PIT tick: about 2,000 context switches a second in play,
46 us a tick of which 20 us is the turn itself. Now, when the tick
interrupts the only started VM's own worker, `dosvm_tick` sets
`clock_inline` instead of waking vm-clock, and the worker runs the same
turns (`dosvm_clock_service_slot`, same allowance, same preemption points,
plus the output poll) in its exit tail after the pool hold is released;
any IRQ the turn raises is delivered at that exit's IF-clear return. When
another task holds the CPU, two VMs run, or the previous tick's turn is
still pending (the worker is in a long monitor operation), the tick wakes
vm-clock as before: the clock never waits more than one tick for the
worker. Records: `[dosvm] clock vm= inline= signalled=`.

Host measurement, `tests/host/t23_vm_clock_test.c` (the fx-9 T23 replay,
production scheduler, kwait, vm-clock task), full screen, no key:

| | game CPU | vm-clock | clock gap max | IRQ age max / avg | frames dropped |
| --- | --- | --- | --- | --- | --- |
| fx-9 | 68.4 % | 3.2 % | 1 ms | 0.9 / 0.4 ms | 0 |
| fx-9 + inline clock | 70.5 % | 0.3 % | 1 ms | 1.4 / 0.5 ms | 0 |

7,201 of 8,000 ticks served inline; every fx-9 gate holds (every tick
served, gap <= 2 ms, IRQ age <= 2 ms, no drop, no vm-clock demotion,
refill wake unchanged). On the T23 the expected cut is most of vm-clock's
46 permille less the 20 us turn now charged to the VM: about +2.5 to +3
points for the game.

**Host timer exit, open.** Its 43 us tail is the ordinary exit tail run
once per host tick (IRQ delivery, services, checkpoints); the inline clock
adds its 20 us turn there and removes the switch pair. Its residual cost
needs the T23's per-step figures (`DOSVM_EXIT_PROBE`), which the host bench
cannot reproduce (fx-exitcost: 80-90x cache effect).

**audio-refill (8.5 %), not changed.** The refill renders the emulated
OPL3 (Duke's music: `path=opl`, `[vm-audio] opl_writes`) and mixes it with
the SB16 PCM into 256-frame AC'97 periods; under Windows 98 an OPL3 is a
chip on the sound card and costs nothing. Skipping refills that have lead
would only move the same rendering; cutting it needs a cheaper OPL core or
rate, an audio quality decision for the owner. Lead and wake policy
(fullscreen 2 ms deadline, f3-39) unchanged.

**device-work (3.1 %), not changed.** No per-callback record in the img34
log attributes it; after fx-fsload the tick queues only the 100-tick Win32
deferred part. Needs a `[cpu]`/kwork breakdown on hardware before any cut.
