# fx-exitcost: what a DOS VM exit costs on the T23, and the cuts

Directive: [fx-exitcost](../directives/fx-exitcost.md). Worktree
`wt/fx-exitcost` from `wt/beta-img9` (`124cae4fe`). Host evidence only; no
QEMU, no image.

## Trial figures (T23, beta-img9, BOOT.LOG of `93d20d3f`)

Read in place; only these aggregates are recorded.

| VM, window | Cause / port | Exits | Time | Per exit |
| --- | --- | --- | --- | --- |
| Duke Nukem 3D `gen=6957` n=6 | `io` | 65,270 | 528 ms | 8.1 us |
| | port 220h | 30,294 | 244 ms | 8.1 us |
| | port 222h | 30,838 | 230 ms | 7.5 us |
| | `timer` | 3,356 | 210 ms | 62.7 us |
| | `host_irq` | 719 | 55 ms | 76.7 us |
| | `switch` | 3,740 | 108 ms | 28.9 us |
| | `rm_int` / `rm_iret` | 1,951 / 1,899 | 78 / 46 ms | 39.8 / 24.0 us |
| | `pm_int` | 1,642 | 67 ms | 40.7 us |
| | all | gp 81,110, pm 78,619, lean 68,148 | guest 2.54 s, monitor 1.18 s of 5 s | |
| DOS Quake `gen=58564` n=4 | `pit_pic` | 38,759 | 1,522 ms | 39.3 us |
| | port 40h / 43h | 25,782 / 12,891 | 942 / 579 ms | 36.5 / 44.9 us |
| | `db` | 27,793 | 1,091 ms | 39.2 us |
| | all | lean 0, guest 20.6 %, monitor 59.3 % | | |

Duke Nukem 3D's music is the Apogee Sound System's `AL_SendOutputToPort`
(AL_MIDI.C, Duke Nukem 3D audiolib, e.g. the [Rockbox
port](https://github.com/Rockbox/rockbox/blob/master/apps/plugins/sdl/progs/duke3d/Game/src/audiolib/al_midi.c)
and [Raptor's copy](https://github.com/skynettx/dosraptor/blob/master/audiolib/SOURCE/AL_MIDI.C)):
`outp(port, reg)`, six `inp(port)`, `outp(port + 1, data)`, 27 `inp(port)`.
33 of its 35 exits per register write are status reads of 220h (bank 0) or
222h (bank 1), which is why both ports show about 30,000 exits a window and
the data ports none of the top ranks. Each read stands for a 1 us ISA cycle
on real hardware; on the T23 it cost 8 us.

DOS Quake's 40h/43h exits are its latch-and-read timer polls. None of them
took the lean path: the DPMI return tracker was active the whole time
(`vm_perf_checkpoint` segmented=27,793, the same count as the `db` exits),
and `dpmi_lean_eligible` refuses every exit while it is. That is a different
problem from the per-exit cost (see "Open").

## Sources

- Agner Fog, *Instruction tables*, Pentium II/III and Pentium M sections
  (<https://www.agner.org/optimize/instruction_tables.pdf>): P6 `RDTSC` 31
  uops, `CPUID` 23-48 uops (Pentium M: about 130 clocks latency, `RDTSC`
  reciprocal throughput 42), `CLI` 9 and `STI` 17 uops, `PUSHF` 3 and `POPF`
  10 uops, `IN`/`OUT` above 300 clocks, `DIV r32` 39 clocks latency,
  `FXSAVE`/`FXRSTOR` 116/89 uops, `FNSAVE`/`FRSTOR` 141/72 uops.
- Intel, *64 and IA-32 Architectures Software Developer's Manual*
  (<https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>):
  Vol. 2B `RDTSC` ("not a serializing instruction"), Vol. 3A "Serializing
  Instructions" (`CPUID`, `IRET`), Vol. 3A 4.10.4 (a `MOV` to CR3 invalidates
  every non-global TLB entry), Vol. 2A `CPUID` leaf 2 descriptors 01h/03h/04h
  (the P6 family's 32-entry instruction TLB and 64-entry data TLB for 4 KiB
  pages, 8 data entries for 4 MiB pages).
- Intel, *Intel Architecture Optimization Reference Manual* (order 245127,
  P6/Pentium III): branch misprediction about 10-15 clocks, microcode
  sequencer instructions (`RDTSC`, `CPUID`, `POPF`) decoded one per cycle.
- Ring transition: Linux-kernel thread "Intel P6 vs P7 system call
  performance" (<https://lkml.iu.edu/0212.1/1432.html>): `int 0x80` round
  trip "~280 cycles on PIII" (1,600 on a Pentium 4). A #GP from V86 or ring
  3 and the `IRET` back are the same gate/return pair with a larger frame:
  about 0.25 us at 1.13 GHz, a few per cent of the T23 figures.
- Windows 9x: Windows 98 Resource Kit, chapter 28 (`build/rskt/wrkc28_3.htm`):
  "A virtualization driver (VxD) is a 32-bit, protected-mode driver that
  manages a system resource, such as a hardware device ... so that more
  than one application can use the resource at the same time." The VMM's
  `Install_IO_Handler` gives one VxD a callback per trapped port, entered
  from the VMM's #GP handler with the port, the access type and the client
  registers (M. Knoblaugh, "A Windows I/O Monitor", Dr. Dobb's Journal 1994,
  <https://jacobfilipp.com/DrDobbs/articles/DDJ/1994/9417/9417f/9417f.htm>;
  Microsoft, *Virtual Device Adaptation Guide*,
  <https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/>): the
  virtual PIC (VPICD), timer (VTD) and sound VxDs answer their ports in that
  callback, without a VM switch or the scheduler.

## What an exit does (audit)

The exit route before this change, for a V86 or DPMI-client `#GP(0)`:

1. Gate, `isr_common` (pusha, four segment saves), `trap_dispatch`:
   `dosvm_trap_fast` (VGA plane selects only), `cpu_trap_enter` (RDTSC),
   `ndis_user_trap`/`dosvm_client` (an `owner()` scan of the 800 KiB VM
   slots), `dosvm_perf_enter` (`owner()`, phase stamp).
2. `dosvm_trap`: `owner()`, `crit_begin` (RDTSC), phase stamp,
   `perf_io_begin` (`cpu_path_clock`: PUSHF/CLI/POPF and RDTSC), a 76/92-byte
   frame copy, `crit_end` (RDTSC), STI.
3. Lean path (fx-27): segment and page lookup, decode, the handler, then
   `lean_after` with a PIT sync; or the ordinary tail (pool hold, checkpoints,
   two `dosvm_deliver_irq` calls, idle/preemption points, reports, a final
   IF-clear PIT sync and delivery).
4. `perf_exit_end` (`cpu_path_clock`, RDTSC, two port hash tables),
   `crit_begin` (RDTSC), the frame copy back, `cpu_user_return` (RDTSC);
   `trap_return`: for a DPMI client `proc_signal_return_to_user`, `crit_end`
   (RDTSC), the ESPFIX check; `IRET`.

Candidates the directive names, checked:

| Candidate | Finding |
| --- | --- |
| CR3 reload / TLB flush | none per exit: CR3 is written at task switches only (`task.c`), the worker loads its directory once. But the kernel maps no global pages (no `CR4.PGE`, no PSE) and `struct dosvm` is 800 KiB: an exit's fields lay on 14-15 different 4 KiB pages (host page-touch count below), against the P-III's 64 data TLB entries shared with the game. |
| FPU save/restore | none: lazy switch through `#NM` (`core/fpu.c`), no `fxsave`/`fnsave` on an exit. |
| Locks/atomics | none; nested PUSHF/CLI/POPF sections: 17 on a lean OPL exit, 31 on an ordinary one (host count), about 25 clocks each with IF already clear. |
| RDTSC / CPUID | 12-13 TSC reads per exit counting the kernel's (`cpu_trap_enter`, `crit_begin`/`crit_end` twice, `cpu_user_return`, `cpu_path_clock` three times, the phase stamps); one serialized read (two CPUIDs) per OPL status read or data write (`dosvm_opl_sync`); two serialized reads per V86/PM INT exit (`perf_monitor_stamp`) and per mode switch (the worker's `perf_phase`). |
| 64-bit division | `lib/divdi3.c` runs a 64-step shift-subtract loop (about 45 instructions a step, 2,000-3,000 clocks) whenever a dividend's high word is set. A `-m32` build of the exit bench with a counting helper found 2-6 helper calls per exit, none on the loop. Not an exit cost; left unchanged. |
| PIC/APIC accesses | none by the monitor; the kernel's own IRQ EOI (one `OUT`, above 300 clocks) belongs to `timer`/`host_irq` exits. |
| Scheduler/preemption | `kpreempt_point` and `schedule` on the ordinary tail only; off-CPU time is excluded from the figures (`perf_switch`). |
| Logging | none per exit (reports are 5 s/2 s windows; verbose-only heartbeats and PIC stall scans were off: boot flags `0x20a`). |
| Guest state validation | `owner()` up to four times, `dpmi_lean_eligible`, `lean_before`/`lean_after`, a segment descriptor and a guest page lookup per decode. |
| Large copies | the trap frame twice (76 or 92 bytes). |
| Device work per OPL access | `dosvm_pit_io_delay`: an IRQ-off section, a full `dosvm_pit_sync` (two clock reads, three 64-bit divisions, `pit_advance_us` over three channels, BIOS clock, keyboard clock) and a second `pit_advance_us` of 1 us, then `lean_after` synced again. |

The host bench reproduces the code path but not the T23's price: the lean
OPL exit costs 105 ns on the host and 8.1 us on the T23 (77x), the ordinary
PUSHF exit 252 ns and 23 us (91x); a 1.13 GHz P6 running the same code from
its caches would be about 15-20x slower than the host, not 80-90x. The
difference scales with the code and data an exit touches, which is what a
cache- and TLB-missing exit pays: the game evicts the monitor between exits
(fx-27 already measured that effect in its cold cases). So the cuts below
remove executed work and touched pages, and the new phase records measure
the rest on the T23.

## Changes

1. **Trap-entry fast path for the hot byte ports** (`dosvm.c`
   `dosvm_trap_fast`, `fast_retire`). Besides fx-doomwin's plane selects:
   `IN`/`OUT AL,DX` and `AL,imm8` to the OPL aliases (388h-38Bh, SB base+0..3,
   +8/9), the PICs (20h/21h/A0h/A1h) and the PIT (40h-43h; reads and latch
   commands, as `dosvm_io_hot` admits them). IF stays clear from the gate to
   the IRET; no frame copy, no `cpu_trap_enter`/`dosvm_perf_enter`/
   `cpu_user_return`, one `crit_begin`. Same preconditions as fx-27's lean
   path (`lean_before`, no STI/MOV SS shadow, exact decode), same handler
   (`dosvm_io_hot`), same boundary state (`dpmi_lean_retire`,
   `v86_prepare_return`), same `lean_after` decision; an obligation or a
   device error hands the retired instruction to `dosvm_trap`'s ordinary
   tail once (`fast_retired`, now with the port's own cause and error). A PIT
   access followed by an instruction `dosvm_port_bursts` could retire stays
   on lean_io, which retires the whole run in one exit. Only a likely port
   access is decoded: DX names a hot port, or lean_io met a hot `AL,imm8`
   access at this CS:EIP (`fast_site`, 16 entries); any other #GP (INT,
   IRET, flags) leaves after a few compares, and the first imm8 access at a
   site takes the lean path once.
2. **`dosvm_io_hot`** serves every OPL alias, reads included (it served only
   388h/389h writes; 220h-223h went through the registry search), and
   resolves a stale kind-3 hint by the registry search `dosvm_io` would do
   (388h, the SB range, DMA and MPU share it), so alternating ranges never
   fall back to the ordinary dispatch.
3. **ISA delay at the next sync** (`dosvm_pit.c`): `dosvm_pit_io_delay` adds
   the access's microsecond to `pit.io_delay_us`; `dosvm_pit_sync`, which
   every reader of PIT state runs first (the PIT ports, burst boundaries,
   `lean_after`, the exit's IF-clear return, the VM clock), applies it with
   the elapsed guest time. Same total time and edges, one sync and one
   advance per exit instead of three advances and two syncs per OPL access.
4. **No CPUID in per-exit stamps** (`dosvm_perf.inc` `perf_phase`,
   `dosvm_opl.c` `dosvm_opl_sync`, `dosvm_pit.c` HLT stamps): fx-doomwin's
   boundary rule (plain RDTSC, an error of the P6 reorder window) now also
   for task switches, the worker's mode-switch boundaries, the INT/BIOS
   vector stamps and the OPL clock. Two CPUIDs fewer per OPL status read or
   data write, four per PM/V86 INT exit, four per mode switch.
5. **I/O time on the phase clock in fast exits** (`perf_io_stamp`,
   `perf_io_begin`, `perf_exit_end`): with IF clear from gate to IRET no IRQ
   or task switch can enter the exit, so its monitor phase clock is its I/O
   clock; the entry stamp opens it and the closing stamp closes it, without
   `cpu_path_clock` (three calls, an RDTSC and a PUSHF/CLI/POPF section each).
6. **Hot fields together** (`dosvm_internal.h`): the port registry and
   hints, the trap-entry flags, `network_attached` and the launch/EXEC return
   points move beside `frame`; the per-exit perf scalars (`phase`, `cause`,
   `trap_cycles`, cost arrays, lean/fast counters) move ahead of the 8 KiB
   serial window and the 35 KiB interval banks. Pure layout (nothing depends
   on `struct dosvm` offsets).
7. **One IRQ delivery per ordinary exit** (`dosvm_trap`): the tail called
   `dosvm_deliver_irq` after the instruction and again at the top of its
   HLT loop, about 900 host instructions each (UART/print/network service,
   stack prefault, the DPMI flags boundary, keyboard settle, IPX and mouse
   dispatch, PIC delivery). The second runs only if the VM was switched out
   (`perf.switched_out`, counted in `perf_switch`), entered an idle wait
   (`idle_poll_return`) or halted since the first; the IF-clear return still
   delivers any virtual IRQ raised in between, as before.
8. **Per-phase exit records** (`vm_perf_phase`): one exit in eight
   (`DOSVM_PHASE_EVERY`) is timed by phase with plain RDTSC marks:
   entry (trap boundary to dispatch; for a host IRQ exit, the kernel's
   interrupt handler), dispatch (decode, emulation, bursts), handler (the
   exit's first port handler), tail (the ordinary path after the
   instruction) and return (the IF-clear return). The phase clock stops
   while the VM is off the CPU. Every 5 s window reports its three
   costliest causes: `group=vm_perf_phase ... cause=io exits=F/L/O
   ns=entry/dispatch/handler/tail/return` (sampled exits by route: trap
   entry, lean, ordinary; average nanoseconds of a sampled exit per phase).

Kept: isolation (the guest sees only its virtual devices; the fast path
writes AL and EIP of its own frame), fx-raptorkbd's CLI-region rule and
fx-tfleak's TF retirement (the fast path refuses TF, STI/MOV SS shadows and
every DPMI obligation through `lean_before`/`dpmi_lean_eligible`, exactly as
fx-27's lean path), the PIT's guest-paced time (I/O time still counts as
foreground time), the exit's cost attribution (cause, port ranking, lean and
fast counts).

## Host evidence

`tests/host/dosvm_exit_bench.c`, new `exit_cost` rows: the VM clock
calibrated at the T23's 1.13 GHz an hour after boot, moving 97 cycles a
read. Per exit: TSC reads alone (raw) and between CPUIDs (ser), PUSHF/CLI/
POPF sections (save), `crit_begin`/`crit_end` (crit), 64-bit division helper
calls (`-m32` build only), the 4 KiB pages of `struct dosvm` touched
(`tests/host/dosvm_touch.c`), host ns, and a P-III estimate of these
primitives only (RDTSC 42, CPUID 130, a save 30, a helper call 60 clocks;
plus the trap_dispatch/trap_return stamps the fake transport skips).
Before = the same bench against `124cae4fe`'s sources.

| Exit | Route after | i386 insn (`-m32`) | x86-64 insn | TSC reads raw/ser | IRQ-off sections | VM pages | P-III primitives us |
| --- | --- | --- | --- | --- | --- | --- | --- |
| V86 IN 388h (status) | trap entry | 3596 -> 2655 | 2206 -> 1694 | 6.00/1.00 -> 4.50/0.00 | 16.72 -> 10.50 | 15 -> 10 | 1.19 -> 0.52 |
| V86 IN 220h (status) | trap entry | 3595 -> 2715 | 2201 -> 1748 | 6.00/1.00 -> 4.50/0.00 | 16.72 -> 10.50 | 14 -> 9 | 1.19 -> 0.52 |
| V86 IN 222h (bank 1) | trap entry | 3392 -> 2554 | 2149 -> 1711 | 6.00/0.00 -> 3.50/0.00 | 16.37 -> 10.50 | 14 -> 9 | 0.92 -> 0.48 |
| V86 OUT 220h (index) | trap entry | 3411 -> 2564 | 2167 -> 1718 | 6.00/0.00 -> 3.50/0.00 | 16.37 -> 10.50 | 14 -> 9 | 0.92 -> 0.48 |
| V86 OUT 221h (data) | trap entry | 3679 -> 2773 | 2259 -> 1789 | 6.00/1.00 -> 4.50/0.00 | 16.72 -> 10.50 | 14 -> 10 | 1.19 -> 0.52 |
| V86 OUT 20h,AL (EOI) | trap entry | 2484 -> 2274 | 1750 -> 1651 | 5.00/0.00 -> 3.50/0.00 | 10.03 -> 7.70 | 14 -> 9 | 0.71 -> 0.41 |
| V86 IN AL,40h | trap entry | 2756 -> 2572 | 1855 -> 1783 | 6.00/0.00 -> 4.50/0.00 | 11.37 -> 8.05 | 13 -> 10 | 0.79 -> 0.46 |
| V86 PUSHF | ordinary | 6622 -> 5462 | 4584 -> 3917 | 8.00/0.00 -> 7.38/0.00 | 30.72 -> 21.88 | 12 -> 13 | 1.37 -> 1.12 |
| V86 POPF | ordinary | 6620 -> 5460 | 4577 -> 3910 | 8.00/0.00 -> 7.38/0.00 | 30.72 -> 21.88 | 12 -> 12 | 1.37 -> 1.12 |
| V86 host timer IRQ | ordinary | 4386 -> 3369 | 3022 -> 2342 | 3.00/0.00 -> 3.38/0.00 | 24.34 -> 16.72 | 12 -> 12 | 1.02 -> 0.83 |
| V86 INT 1Ch (reflected) | ordinary | 7141 -> 6093 | 5180 -> 4603 | 8.00/2.00 -> 9.38/0.00 | 34.40 -> 25.56 | 15 -> 14 | 2.01 -> 1.29 |
| PM32 IN 220h (status) | trap entry | 3605 -> 2747 | 2186 -> 1748 | 6.00/1.00 -> 4.50/0.00 | 16.72 -> 10.50 | 14 -> 10 | 1.19 -> 0.52 |
| PM32 IN 222h (bank 1) | trap entry | 3353 -> 2546 | 2096 -> 1681 | 6.00/0.00 -> 3.50/0.00 | 16.37 -> 10.50 | 14 -> 10 | 0.92 -> 0.48 |
| PM32 OUT 220h (index) | trap entry | 3426 -> 2596 | 2155 -> 1718 | 6.00/0.00 -> 3.50/0.00 | 16.37 -> 10.50 | 14 -> 10 | 0.92 -> 0.48 |
| PM32 OUT 221h (data) | trap entry | 3694 -> 2806 | 2247 -> 1790 | 6.00/1.00 -> 4.50/0.00 | 16.72 -> 10.50 | 14 -> 12 | 1.19 -> 0.52 |
| PM32 OUT 20h,AL (EOI) | trap entry | 2497 -> 2305 | 1736 -> 1650 | 5.00/0.00 -> 3.50/0.00 | 10.03 -> 7.70 | 13 -> 10 | 0.71 -> 0.41 |
| PM32 host timer IRQ | ordinary | 5291 -> 4093 | 3797 -> 2969 | 3.00/0.00 -> 3.38/0.00 | 26.34 -> 17.72 | 14 -> 14 | 1.07 -> 0.86 |
| PM32 INT 31h AX=0400h | ordinary | 7181 -> 5762 | 5215 -> 4327 | 8.00/2.00 -> 9.38/0.00 | 36.40 -> 26.56 | 19 -> 17 | 2.06 -> 1.31 |

Instruction counts are user-mode instructions retired per exit (host PMU,
`perf_event_open`), including about 100-200 of the fake transport's own;
the `-m32` build links the kernel's division helper with a counter: 2-6
calls per exit, none on its 64-step loop, before and after. The fast route
also skips work only production has (not in these counts): `cpu_trap_enter`,
`dosvm_perf_enter`'s `owner()` scan and stamp, the frame copies'
`crit_begin`/`crit_end` pair, `cpu_user_return` and, for a DPMI client, the
signal-return hook. A #GP that is no hot port access pays the site filter
(106 instructions measured in isolation, harness included). Host time
(x86-64, thread CPU, noisy while a QEMU acceptance ran): status reads
105-128 ns -> 77-91 ns, PUSHF 241-259 -> 213-226 ns, timer 154-176 ->
121-161 ns.

## Estimated effect on the trial workloads

The T23 paid 77-91 times the host time per exit on these paths (lean OPL
read 8.1 us against 105 ns, PUSHF 23 us against 252 ns), so the estimate
scales the T23 figure by the i386 instruction cut and subtracts the removed
CPUIDs (130 clocks each) and the production-only trap_dispatch work, which
the counts above do not hold.

| Trial item (5 s window) | Before | Estimate after | Basis |
| --- | --- | --- | --- |
| Duke Nukem 3D OPL status/index exits (220h/222h, about 61,000) | 8.1 us, 474 ms | 5-6 us, 300-370 ms | -24 % instructions, -2 CPUIDs, no trap_dispatch prologue/epilogue, 14 -> 9-10 pages |
| Duke Nukem 3D `timer` (3,356) | 62.7 us, 210 ms | about 50 us, 170 ms | -23 % monitor instructions (second delivery); the kernel tick inside it unchanged |
| Duke Nukem 3D `rm_int`/`pm_int`/`switch` (7,333) | 252 ms | about 200 ms | -15-20 % instructions, -4 CPUIDs per INT or mode switch |
| Duke Nukem 3D all monitor time | 1.18 s | about 0.9 s | about 5 % of the CPU back to the game |
| DOS Quake `pit_pic` + `db` (66,552 ordinary exits) | 2.61 s | about 2.15 s | ordinary path -18 %; no trap-entry route while the return tracker runs (Open) |

These are estimates from host counts; the next trial's `vm_perf_phase` rows
give the measured split.

## Open, with numbers (not changed)

- **DOS Quake's PIT polls never take a short path**: 38,759 `pit_pic` exits
  at 39 us and 27,793 `db` exits at 39 us per 5 s, with the DPMI return
  tracker segmenting every exit (`vm_perf_checkpoint` segmented=27,793,
  `vm_perf_remap` lean=0). `dpmi_lean_eligible` refuses lean and trap-entry
  exits while `return_steps`/`return_step` are set (fx-raptorkbd and
  fx-tfleak depend on that tracker). Why it stays armed in Quake needs its
  own directive; the fixed cost cut here applies to its ordinary exits only.
- **Apogee delay loops**: 33 status reads per OPL register write (6 after the
  index, 27 after the data), each a 1 us ISA cycle on real hardware. A
  recognizer that retires `IN AL,DX` / `DEC` / `JNZ` loops in one exit would
  remove about 94 % of Duke Nukem 3D's OPL exits; it needs the game's code
  bytes at the hottest CS:EIP (not in the trial log) and is not a Win9x
  mechanism (VxD trap handlers take every access).
- **Kernel TLB footprint**: no `CR4.PGE` and no 4 MiB kernel pages: every
  task switch drops the monitor's translations and its code and data pages
  compete with the game in the P-III's 64-entry data TLB and 32-entry
  instruction TLB. Global (and PSE) kernel mappings belong to `core/vmm.c`
  and the pager, not this directive.
- **`lib/divdi3.c`**: the 64-step loop costs 2,000-3,000 clocks per call on
  the P6 when a dividend's high word is set (TSC cycle counts after 3.8 s);
  not on any exit path here (counted), but in reports, timekeeping and 3D
  setup. A two-`DIV` 64/32 path (and Hacker's Delight 9-5 for 64/64) is a
  separate change.
- V86 `PUSHF`/`POPF`/`INT`/`IRET` and PM INTs keep the ordinary path; a
  fast exit still runs about ten nested PUSHF/CLI/POPF sections with IF
  already clear.

## Tests (all `nice -n 19`, worktree, final sources)

- `scripts/test/host_kernel_tests.sh` (full, includes `v86_test`, the
  DOS memory and DOS extender runs): rc=0; SUMMARY dos-file-api 7/0,
  joystick 3/0, dosvm 19/0, audio 12/0, H57 17/0, dos-unified-file 1/0;
  DOSMEM PASS, DOSX PASS (DOS/4GW 1.97 client, Warcraft II demo with and
  without EMS, Duke Nukem 3D v1.3d DOS/4GW startup).
- `scripts/test/host_kernel_tests.sh --dosvm`: run during the work (20
  groups); its failures were fixed and the groups re-run (`dosvm_test`
  default sequence: PASS, 167,327,091 checks, largest record 237 bytes;
  `dosvm_exit_bench`: PASS).
- `tests/host/dos/run_unified_file.sh --deice` (nice 10): H57 17 groups,
  0 failed.
- `tests/host/dos/run_dos_memory.sh`: DOSMEM PASS;
  `tests/host/dos/run_dos_extenders.sh`: DOSX PASS.
- `python3 -m unittest discover -s tests/host/dos`: 98 tests OK (4 skipped).
- New `tests/host/dosvm_exitcost_test.inc` (`CIUKI_VM_EXITCOST=1`): the
  Apogee register-write sequence on both OPL3 banks, 388h, a PIC EOI/IMR read
  and a PIT latch/read, V86 and PM32, once through trap entry and once
  through dosvm_trap: identical OPL registers, event count, PIC, PIT
  channels, PIT time (exactly one microsecond per OPL access), counts and
  DPMI boundary; 141 of 145 exits at trap entry (the four imm8 sites learned
  by their first lean exit); PUSHF, word IN, a burstable PIT read, a PIT
  write and an STI shadow refused with nothing changed; an EOI exposing an
  IRQ delivered by the ordinary tail once; `vm_perf_phase` rows for the
  fast status reads and the ordinary PUSHF exits.
- Changed test: `dosvm_opl_detection_test.inc` syncs the PIT before reading
  `pit.us` raw (its helper accesses run outside an exit).
- The changed kernel units compile with `build_kernel.py`'s flags
  (`dosvm.c`, `dosvm_bios.c`, `dosvm_pit.c`, `dosvm_opl.c`, `dosvm_sb16.c`,
  `dosvm_vga.c`, `dpmi_dispatch.c`; `dosvm_perf_report` frame 1,532 ->
  1,536 bytes).
