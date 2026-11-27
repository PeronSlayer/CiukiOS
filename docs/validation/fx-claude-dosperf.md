# DOS game performance on the reference laptop: cost breakdown and direct VGA sequencer/GC ports

Research checked on 2026-11-05 after `date`. Evidence: the owner's img23
trial log (`build/codex/t23-img23b-BOOT.LOG`, image build `04876b555`) and
the img20 log beside it. The quantitative breakdown, the model and the host
results are in `build/codex/fx-claude-dosperf.md`. No image or hardware
result is claimed here.

## What the img23 windows show

Per 5 s window of the `vm_perf_*` records (gameplay windows only, the
monitor's own clock; the full table is in the report):

| Title (full screen path) | guest ‰ | monitor ‰ | off-CPU ‰ | dominant monitor cost |
| --- | --- | --- | --- | --- |
| Duke Nukem 3D, mode 13h firmware VGA | 295–598 | 195–462 | 206–271 | `vga_io` 0.94–1.77 s: port 3C4h 53–109k exits at 9.7 µs (OUT DX,AX per column group), 3C5h 9.9k at 9 µs; 3DAh 0.68 ms and 3C9h 0.66 ms per exit are the batched retrace/palette loops (the guest's own wait and 768 DAC writes) |
| DOOM, mode Y firmware VGA | 155–504 | 298–660 | 184–197 | `vga_io` 0.9–2.78 s: port 3C5h 97–267k exits at 8.9 µs (map mask per column); 3DAh 2269 exits at 0.7 ms |
| Warcraft II, VBE 101h native provider | 258–302 | 474–512 | 222–229 | `pm_int` 1.0–1.07 s: INT 21h AH=2Ch 7.1–7.5k calls/s at 28 µs on the ordinary route (DOS/4GW chains to the host stub); `pm_flags` 0.83–0.89 s: 29–30k CLI/STI/s at 5 µs, `pvi_returns=0`; `vga_io` 0.34 s: 3C9h/3C8h 0.5 ms per batched palette exit |
| Quake, mode 13h firmware VGA | 290–363 | 365–462 | 246–270 | `pit_pic` 1.3–1.76 s: ports 40h/43h 211–281k exits at 6 µs (Sys_FloatTime latches the PIT); `timer` 0.25 s at 64 µs |

The three costs that remain, in order of wall-clock share:

1. **Trapped sequencer/graphics-controller cycles in a VGA full screen**
   (Duke 19–21 %, DOOM 20–42 % of the wall clock). Root cause: fx-dosvga's
   IOPB grants only 3CAh/3CCh to the owner (`arch/vga_io.h`), so every
   `OUT` to 3C4h/3C5h exits (lean route: 2.3 µs entry, 7.3 µs dispatch
   including the physical cycle, 2.1 µs handler, 3.2 µs return).
2. **Protected-mode INT 21h AH=2Ch on the ordinary exit route** (Warcraft
   II 20 %). The PM vector is the host's own (one `pm_int` exit per call,
   `path=pm vector=21` served by `dosvm_dos_time` in 9.6 µs, no second
   stub exit, `int:fe` reflections only in the loading window), but
   `[dosvm] control_fast ... flags=85244..142931 time=0` in every window:
   the entry route (`fast_control`, fx-t23-perfdos) refused each call
   because Warcraft II polls the time inside its own CLI region
   (`cli_off` = one per call) and the route refused any call with virtual
   IF clear under a live plain-CLI proof (`if_traced`). Each call then
   took the ordinary route: 2.4 µs entry, 11.7 µs dispatch, 12.7 µs tail.
3. **Ring-3 CLI/STI traps** (Warcraft II 17 %): PVI is guarded and never
   engaged (`pvi_returns=0`); owned by the PVI eligibility work in
   progress elsewhere.

The off-CPU share (20–27 %) is the audio renderer (67 ‰), the CD reader
(46 ‰), the VM clock task (44 ‰), device work and 5000 context switches
per second (`[cpu] window_ms=2000 ... switches=10186`); it is not a monitor
cost and is left to the scheduler work.

## Primary sources and decisions

- [Microsoft Q75008, Virtual Display Device I/O Trapping](https://techshelps.github.io/MSDN/KB/Source/win16ddk/q75008.htm):
  "do not trap the I/O ports when the VM that owns the display is
  running"; "turn on trapping and disable access to memory when the VM
  that owns the display loses control"; when "the driver can read the
  state of the hardware completely" no trapping is needed for that state.
  This is the Windows 3.x enhanced-mode/9x VDD model (Windows 95 DDK,
  [About Virtual Display Device](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S2812.HTM):
  the Main VDD virtualizes standard VGA; a mini-VDD registers adapter
  ports with [VDD_Register_Virtual_Port](https://techshelps.github.io/MSDN/WIN95DDK/HTML/S282A.HTM)
  for the Windows VM's own drawing registers). Not Windows NT NTVDM.
- [Intel SDM Vol. 1, 19.5.2](https://cdrdv2-public.intel.com/671436/253665-sdm-vol-1.pdf):
  a cleared I/O permission bit lets ring-3/V86 code access the port
  without a #GP; word accesses test every byte's bit, so an `OUT DX,AX`
  to 3C4h needs 3C4h and 3C5h clear and an `OUT DX,EAX` spanning 3C6h
  still traps.
- IBM VGA Technical Reference (Sequencer Address, Graphics Controller
  Address registers) and [S3 RE046-B](https://vgamuseum.info/images/doc/s3/savage4_registers.pdf)
  (SR_IDX 3C4h, GR_IDX 3CEh, pp. 5–6): both index registers are
  read/write, so the shadow can be refreshed from the adapter at every
  capture. The attribute flip-flop and the DAC RGB latch are not
  readable: those ports keep their trapped shadow (fx-dosvga).
- The Windows 98 Resource Kit, local `wrkc25_3.htm` (Chapter 25): the
  Properties "Screen" tab's Usage "Full-screen" and "video port
  monitoring" are the user-visible form of the same ownership policy.

Decision (after the Codex review of the first version, two P1): in a
VGA (non-VBE) full screen the owner's IOPB clears only the sequencer and
graphics controller **data** ports 3C5h/3CFh, and only while the
monitor's shadow index selects a standard register (SR00h–SR04h,
GR00h–GR08h). The **index** ports 3C4h/3CEh stay trapped: the monitor
keeps the full index in its shadow, forwards only a standard index to
the adapter, and re-traps the data port at once when the guest selects
an extension index (`arch_vga_extension_bitmap`, applied by
`dosvm_fullscreen_port` on the owner's own task and by
`dosvm_fullscreen_switch` on every switch); the data that follows an
extension index is ignored, exactly as fx-dosvga did. So SR08h (the S3
extended-sequencer unlock), SR09h–SR1Fh (clock synthesizer, DPMS/sync
in SR0Dh, panel controls) and the GC extensions never reach the adapter,
and no guest extension state exists to preserve across display loss:
the review's first P1 (a direct SR0Dh write surviving the native
restore, whose `supersavage_mode.c sr_regs` list covers SR0Eh–SR13h,
SR15h, SR18h, SR1Bh… but not SR09h, SR0Dh, SR14h) and second P1
(extension state discarded across return/re-entry) are closed by
construction. The alternative, capturing and restoring every S3 extended
register, was rejected: the SuperSavage IX/C datasheet is not in
`third_party/`, RE046-B documents the Savage4 family, and several of
those registers trigger clock-synthesizer reloads on write (SR14h,
SR15h, SR18h), so a lossless replay cannot be supported with certainty.

Cost of the choice: Duke Nukem 3D's `OUT DX,AX` to 3C4h (index and
data in one cycle) still traps, since the IOPB tests both bytes' bits
(Intel SDM Vol. 1, 19.5.2): its 3C4h exits keep their lean cost (9.7 µs)
and the model below credits it nothing. DOOM's per-column `OUT DX,AL`
to 3C5h (index left at SR02h) is direct. The CRTC pair stays trapped
(scanout timing, CR38h/CR39h unlocks; page flips only). The VBE full
screen path is unchanged: it grants no port.

Shadow consistency: every index write is trapped, so the shadow index
equals the adapter's and the capture keeps its shadowed index cursors
(`read_registers(..., shadow=true)`, unchanged); the guest's direct data
cycles are read back by the same capture (SR00h–SR04h, GR00h–GR08h from
the adapter) at every INT 10h service transfer, return, stop, power
preparation and partial (timed-out) capture, whose registers are read
before the planes. A data cycle that still traps (an OUTW/OUTD, the
bounded decoders, an extension index) follows the shadow index as before.

## Modelled gain on the recorded exit mix

Per-exit cost = the recorded port microseconds over its exits (the whole
exit). A native VGA I/O cycle on the T23 is charged at 1 µs (2 µs in
the pessimistic column). Only the windows with `fullscreen=1 vbe=0` and
direct-pair traffic count.

| Title | windows | direct data-port exits (3C5h/3CFh) | trapped time | saved at 1 µs | saved at 2 µs |
| --- | --- | --- | --- | --- | --- |
| DOOM | n=3–5, 15 s | 496 679 | 4.41 s | 3.92 s (26.1 % of wall; 42.1 % in n=4) | 3.42 s (22.8 %) |
| Duke Nukem 3D | n=4–6, 15 s | 9 940 (3C5h only; 228 072 word cycles to 3C4h stay trapped) | 0.09 s | 0.08 s (0.6 %) | 0.07 s |

Warcraft II (VBE) and Quake (PIT ports) gain nothing from this change;
Duke Nukem 3D's word cycles are the open item recorded in the report.

## Fix 2: the time services on the entry route inside a CLI region

Sources and decisions:

- [DPMI 0.9 specification](https://www.delorie.com/djgpp/doc/dpmi/), 2.4
  (software interrupts: the client's hooked handler runs first; the
  host's default handler for INT 21h reflects to real mode) and the MS-DOS
  API extensions for DPMI hosts (AH=2Ch is register-only, "plain
  reflection"): the host may answer a register-only function itself when
  the reflection could reach nothing but the host's own DOS kernel and
  BIOS stub. That is what `dosvm_dos_time` already checks (IVT 21h still
  the kernel's, IVT 1Ah still `F000:01A0`); the entry route keeps the
  hooked-vector refusal (`vec[21h]` must be the host default, so a
  client's hook still runs first) and keeps both checks.
- [Intel SDM Vol. 3A, 6.8.1 and Vol. 2, CLI/STI](https://cdrdv2-public.intel.com/671190/253668-sdm-vol-3a.pdf):
  at CPL 3 with IOPL 0 the monitor virtualises IF; the plain-CLI proof
  (`if_traced`, fx-raptorkbd) records that the client executed its own
  CLI and has not run unobserved since, so the f3-44 time bound never
  forces IF on inside the region. A register-only service retired at trap
  entry executes no client instruction, so the proof holds across it
  exactly when it held at the entry boundary (`if_trace_exit`'s test),
  and continues from the return frame (the IF-clear, nothing-pending
  branch of `if_recovery_prepare`). With an IRQ pending under IF clear the
  ordinary route arms IF recovery; the entry route refuses that case.
- Time source and rounding are unchanged: the same `dosvm_dos_time`
  (BIOS tick count at 40:6Ch, FreeDOS `clk_driver` arithmetic, midnight
  left to the real-mode path) and, for INT 1Ah AH=00h, the same
  `dosvm_bios` case 0x1A the reflected BIOS stub runs (CX:DX, AL = the
  consumed midnight flag, CF clear). Other INT 1Ah functions, hooked
  real-mode vectors and non-2Ch INT 21h functions keep the reflection.

Decision: `fast_control` admits a call with virtual IF clear when no IRQ
is pending, evaluates the proof boundary at entry
(`dpmi_lean_trace_holds`) and re-marks it at the return frame after the
service (`dpmi_lean_trace_resume`); a boundary the client has left is
dropped, as on the ordinary route. INT 1Ah AH=00h joins the route through
`dosvm_bios_time`. The img23 evidence does not show the stub-chained form
(a client hook that jumps to the host's default handler); it is not
implemented, since it would need the client's IRET frame popped at the
IRQ-off entry without a recorded gain.

Modelled gain on the img23 Warcraft II windows (`calls × (ordinary
per-exit cost − entry-route floor − service)`, the floor being the
recorded pm_flags per-exit cost in the same window, 5.7–5.9 µs):

| service cost | n=2 | n=5 | n=6 | n=1–6 total (25 s) |
| --- | --- | --- | --- | --- |
| 3 µs | 482 ms (9.6 %) | 703 ms (14.1 %) | 732 ms (14.6 %) | 2.27 s (9.1 % of wall) |
| 6 µs | 412 ms (8.2 %) | 596 ms (11.9 %) | 620 ms (12.4 %) | 1.93 s (7.7 %) |

INT 1Ah and the proof: the ordinary INT 1Ah is a real-mode reflection
whose V86 boundary drops the plain-CLI proof (`if_recovery_prepare`
with `frame_pm` clear); the entry route drops it too for 1Ah and keeps
it for the PM-served services, INT 21h AH=2Ch and INT 33h AX=0003h
(second Codex review, P2: the IF-clear admission also admits the mouse
query, whose ordinary route keeps the proof; host test, both routes
compared for all three vectors).

Host proof: `tests/host/dosvm_perfdos_test.inc` compares the entry route
with the ordinary route on identical states: AH=2Ch with IF clear at a
held proof boundary (proof re-marked after the INT), at a left boundary
(proof dropped), with an IRQ pending (refused), and INT 1Ah AH=00h against
the reflected BIOS stub (frame, tick count, midnight consumption, CF),
with a hooked IVT 1Ah, another function and a hooked PM vector refused.
From the Codex review: INT 1Ah with IF clear at held/left boundaries and
with an IRQ pending; the midnight flag consumed once across repeated
calls; the `CLI; INT 21h/2Ch; STI; NOP` loop with IRQ0 raised under IF
clear (CLI and call on the entry route, STI on the ordinary route with
its shadow step, IRQ0 delivered after the NOP, both variants back at the
same PM frame); an invalid successor after the entry service (retired
once, the ordinary tail faults the VM without a second consumption).
On the old sources the IF-clear calls are refused (control build in the
report).

## Host proof (fix 1)

`tests/host/dosvm_dosvga_test.inc` (`test_dosvga`): the owner's bitmap
over all 65 536 ports equals `arch_vga_direct_port` (3C5h, 3CAh, 3CCh,
3CFh), and every revocation path still denies everything.
`test_dosvga_indexed`: the fx-dosvga extension/unlock filter (SR 10h
and GR 20h never alias SR00h/GR00h, CR38h/CR39h filtered) plus the data
ports re-trapped while an extension index is selected and reopened by a
standard one. `tests/host/dosvm_dosvga_bus_test.inc`
(`test_dosvga_direct`, on the independent S3 register bus): the guest's
direct data cycles with a standard index; an extension index (SR08h
with the unlock value 06h, GR 20h, SR 10h by OUTW) kept in the shadow,
not written to the adapter, its data port exiting again and its data
ignored; an INT 10h service transfer, a return and re-entry on a fresh
adapter (direct data restored, extension selection retained, data ports
still closed until a standard index reopens them); direct data written
before a stop, a power preparation and a partial (timed-out) capture,
read back in every case. On the old port code the first new check fails
(control build in the report).
