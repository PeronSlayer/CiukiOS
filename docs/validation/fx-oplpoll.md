# fx-oplpoll: an OPL status-read delay retired in one exit

Directive: [fx-oplpoll](../directives/fx-oplpoll.md). Worktree
`wt/fx-oplpoll` from `wt/beta-img12` (`0239cb99e`). Host evidence only; no
QEMU, no image.

## Trial figures

T23 trial `93d20d3f` (beta-img9, BOOT.LOG read in place, aggregates only):
Duke Nukem 3D spent about 45,000 exits and 440 ms per 5 s window on the
OPL ports 220h and 222h. fx-exitcost counted 33 status reads per OPL
register write (6 after the index, 27 after the data), each one #GP exit
of 7.5-8.1 us on the trap-entry path.

## Sources

- Jeffrey S. Lee, *Programming the AdLib/Sound Blaster FM Music Chips*,
  version 2.0, 24 Feb 1992
  (<https://bochs.sourceforge.io/techspec/adlib_sb.txt>): the AdLib manual's
  waits are 3.3 us after the address write and 23 us after the data write;
  "read the register port six times after writing to the register port, and
  thirty-five times after writing to the data port".
- id Software, Wolfenstein 3-D source, `WOLFSRC/ID_SD.C`
  (<https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/ID_SD.C>):
  `alOut` writes the index, reads 388h six times in line, writes the data,
  `popf`, then reads 35 times in line; `SDL_DetectAdLib` waits with
  `mov dx,0x388; mov cx,100; usecloop: in al,dx; loop usecloop`.
- Apogee Sound System `AL_MIDI.C` `AL_SendOutputToPort` (Duke Nukem 3D
  audiolib; [Rockbox port](https://github.com/Rockbox/rockbox/blob/master/apps/plugins/sdl/progs/duke3d/Game/src/audiolib/al_midi.c),
  [Raptor's copy](https://github.com/skynettx/dosraptor/blob/master/audiolib/SOURCE/AL_MIDI.C)):
  `outp(port, reg)`, `for (delay = 6; delay > 0; delay--) inp(port);`,
  `outp(port + 1, data)`, the same loop 27 times.
- Intel SDM Vol. 2 (<https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html>):
  flag definitions of ADD/SUB/CMP/INC/DEC (all six arithmetic flags
  defined; INC/DEC keep CF), AND/OR/XOR/TEST ("The state of the AF flag is
  undefined"), Jcc/LOOPcc/JCXZ (address-size count, 16-bit EIP truncation
  for 16-bit operand size).
- Windows 9x: the VMM's `Install_IO_Handler` gives a VxD one callback per
  trapped port access, entered from the #GP handler with the client
  registers (Microsoft, *Virtual Device Adaptation Guide*,
  <https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/>; M. Knoblaugh,
  "A Windows I/O Monitor", Dr. Dobb's Journal 1994,
  <https://jacobfilipp.com/DrDobbs/articles/DDJ/1994/9417/9417f/9417f.htm>);
  Windows 98 Resource Kit chapter 28 (`build/rskt/wrkc28_3.htm`) on VxDs.
  A trapped port costs one trap per access there too; nothing in the VMM
  batches the instructions after an IN.

## The loops in the installed titles

Found with `ndisasm` in `build/downloads/dos-titles/*-installed` (the
LZEXE 0.91 titles unpacked in the session scratchpad; nothing copied into
tracked files). Shapes only:

| Title (library) | Shape | Reads |
| --- | --- | --- |
| Duke Nukem 3D 1.3d (Apogee, Watcom 32-bit) | `L: mov edx,ecx; dec ebx; sub eax,eax; in al,dx; test ebx,ebx; jg L` | 6 / 27 |
| Rise of the Triad (Apogee, Watcom 32-bit) | the same, and `L: sub eax,eax; in al,dx; dec ebx; jnz L` | 6 / 27 |
| DOOM, Heretic (DMX, Watcom 32-bit) | `L: mov edx,[abs]; dec ebx; sub eax,eax; in al,dx; test ebx,ebx; jg L`; `L: xor edx,edx; mov dx,cx; inc edx; dec ebx; ...` (base+1 reads after the index) | counts from memory |
| Wolfenstein 3-D, Commander Keen 4, Bio Menace, Duke Nukem II (id-style 16-bit) | `in al,dx` in line | 6 / 35 |
| Blake Stone | `in al,dx` in line; detection `mov cx,100; L: in al,dx; loop L` | 9; 100 |

The trap-entry fast path (fx-exitcost) retired each read in its own exit:
35 exits per Apogee/DMX register write, 43 per id `alOut`.

## Decision and implementation

`src/kernel/vm/dosvm_opl_poll.inc` (included by `dosvm.c`), called after a
retired byte read of an OPL alias (388h-38Bh, SB base+0..3, +8/9) on
`dosvm_trap_fast` (`fast_retire`) and on the lean path (`lean_io`), before
the exit's `dpmi_lean_retire`/`lean_after`:

1. **Admitted instructions** (decoded from the code page holding CS:EIP,
   once per exit into a 16-entry cache by EIP): NOP; INC/DEC r; MOV r,r and
   MOV r,imm (8/16/32-bit); MOV r,[disp] and MOV AL/eAX,[moffs] through DS
   (no override) from a resident, user, not borrowed page outside A0000h-
   BFFFFh, checked with `dpmi_ptr` in PM; ADD/OR/AND/SUB/XOR/CMP/TEST
   register forms and immediates (80/81/83 register forms, the AL/eAX
   forms); Jcc/JMP rel8, LOOP/LOOPE/LOOPNE/JCXZ; one 66h prefix (not on
   branches or IN). Never: a write to SP/ESP, ADC/SBB, any other prefix,
   memory store, stack form, INT/INT3, CLI/STI/PUSHF/POPF, any other port.
2. **Execution** on a scratch copy of the registers. When it reaches an
   `IN AL,DX` or `IN AL,imm8` of an OPL alias within 12 instructions, the
   scratch state is committed to the frame at that boundary and the read
   runs through `dosvm_io_hot`, the exit's own handler (one ISA microsecond
   on the PIT through `pit.io_delay_us` and on the OPL timer clock; status
   from the timer model at that time; bank-1 and data ports read FFh as
   before). At most 64 further reads per exit (the I/O burst bound,
   `DOSVM_IO_BUDGET`). Anything not admitted, another page or a fault-prone
   operand discards the scratch state: the frame stays after the last read
   and the CPU executes the rest natively.
3. **Exactness**: committed boundaries carry exactly the registers, flags
   and EIP the CPU would produce. AND/OR/XOR/TEST leave AF undefined; a
   boundary whose flags still carry such a result is never committed (the
   run ends at the previous read), so no committed AF value depends on an
   undefined result. Before each further read is committed, the boundary
   after the previous read is tested with `lean_before` and `lean_quiet`
   (the former `lean_after` without its phase mark: PIT synchronized, no
   pending PIC request, no reschedule, no DPMI return point, no
   EXEC/launch frame, no SB IRQ entry or DMA settle). So an IRQ that becomes
   pending inside the delay reaches the ordinary tail at the same boundary
   (and with the same register values) as when every read was an exit.
4. **Refused before decoding**: TF set, `dpmi.dr7` (guest debug
   registers), the fx-tfleak return tracker (`return_steps`/`return_step`),
   an STI/MOV SS shadow. These also refuse the trap-entry and lean paths
   themselves (`lean_before`, `dpmi_lean_eligible`).
5. **Never early (fx-port61's rule)**: every retired read still charges
   its ISA microsecond to the PIT and the OPL timer, so the guest's delay
   lasts at least as long as the reads it asked for; only the monitor's
   per-exit overhead disappears.
6. **Records**: `v->perf.oplpoll_runs/reads/insns` (exits that retired a
   run, reads retired without an exit, instructions retired including those
   reads), reported per 5 s window as `oplpoll=runs/reads/insns` on the
   `vm_perf_cpu` row. `vm_perf_exits` had only 34 bytes left within the
   240-byte record bound in the widest-record test; `vm_perf_cpu` has room
   (the f1-86 row budget forbids a new row). The counters are read just
   after the IRQ-off capture, not inside it: the f3-31 bound of 256 basic
   blocks in that section (`tests/host/dosvm_perf_irq_test.c`) had 3 left
   and three more captures took 9. Only this VM's #GP exits change them, so
   the read can move the window boundary by an exit, never lose a count.

Deviation from Windows 9x: a VxD traps every access. CiukiOS retires the
delay that follows a trapped read in the same exit because the guest-visible
result is identical (registers, flags, EIP, OPL and PIT state, interrupt
boundaries) and the time charged is the ISA model's, not the monitor's.

Not admitted, deliberately: delays whose reads are interleaved with stack
operations (an `inp()` called as a function), memory stores, and delays on
other ports (Duke Nukem 3D also has an `in al,dx; loopne` delay on a port
read from a variable): a port that is not an OPL alias ends the run, and
those accesses stay on their existing paths.

## Host evidence

`tests/host/dosvm_oplpoll_test.inc` (`CIUKI_VM_OPLPOLL=1`, also in the
default `dosvm_test` sequence): each shape runs three times on the
production monitor with libcvx as the CPU for the instructions that do not
trap: every exit on the ordinary path (the reference, one exit per read),
through `dosvm_trap` (lean) and through trap entry. Registers, flags, EIP,
OPL registers/address/timer, PIT microseconds/clocks/edges/phase, V86 IN/
OUT counts, PIC IRR/ISR and the boundary where IRQ 0 becomes pending are
compared:

| Case | Reference exits | Lean / trap entry |
| --- | --- | --- |
| V86 id alOut 6+35 | 43 | 4 |
| V86 id detection IN/LOOP 100 | 100 | 2 |
| PM32 ROTT SUB/IN/DEC/JNZ 6+27 | 35 | 4 |
| PM32 Duke 3D shape on bank 1 (222h) | 35 | 4 |
| PM32 DMX, port reloaded from DS, base+1 after the index | 35 | 4 |
| V86 DMX16 `mov dx,[mem]` 27 | 27 | 1 |
| PM32 9 in line | 9 | 1 |
| V86 LOOPNE with ZF set / LOOPE with ZF set | 1 / 5 | 1 / 1 |
| V86 IN/LOOP 100, OPL timer 1 overflowing inside (AL ends C0h) | 100 | 2 |
| V86 status poll `in; cmp al,0C0h; jne` until timer 1 | 74 | 2 |
| V86 IN/DEC CX/JNZ 20 with CF set (kept) | 20 | 1 |
| AF undefined at the read (TEST before IN) | 10 | 10 |
| SP written in the loop | 10 | 10 |
| load from the VGA aperture | 10 | 10 |
| branch back across a page | 10 | 10 |
| IRQ 0 pending inside, IF clear (V86 and PM32) | 100 | 59, same boundary |
| IRQ 0 delivered inside (V86, IVT 08h to an IRET) | 101 | 3, same interrupted IP and CX |

Plus: TF, a V86 shadow, DR7 and the return tracker refuse with the frame
and counters unchanged (the same frame without them retires 9 reads); the
`vm_perf_cpu` row carries `oplpoll=1/26/104` after one 27-read loop. With
the recognizer disabled (scratch build) the first case fails
(`exits ref=43 lean=43`).

`tests/host/dosvm_exit_bench.c`, new `oplwrite_bench` rows (one register
write as the games issue it, every exit offered to trap entry first; VM
clock at 1.13 GHz moving 97 cycles a read). Before = the same bench built
against `0239cb99e`'s kernel sources with `-DOPLPOLL_HEAD_BASELINE`:

| Case | Exits per write | Status reads without an exit | Host instructions per write | Host TSC cycles per write |
| --- | --- | --- | --- | --- |
| PM Apogee 220h | 35 -> 4 | 0 -> 31 | 62,717 -> 54,600 | 16,720 -> 10,965 |
| PM Apogee 222h | 35 -> 4 | 0 -> 31 | 60,470 -> 52,339 | 15,550 -> 10,729 |
| PM DMX 388h | 35 -> 4 | 0 -> 31 | 60,859 -> 62,522 | 16,454 -> 12,674 |
| V86 id alOut 388h | 43 -> 4 | 0 -> 39 | 72,940 -> 44,929 | 18,598 -> 9,909 |

A lone status read (nothing to retire after it, `exit_cost` rows) costs
about 390 host instructions more than before (`rm_opl_status_388` 1,694 ->
2,088, the code-page lookup and one decode); its route is unchanged.

The real Duke Nukem 3D 1.3d `AL_SendOutputToPort` body, read at run time
from the local install by a scratch replay (not tracked; LEA emulated by
the harness): 35 exits per write on the ordinary path, 4 on the lean and
trap-entry paths, 31 reads retired without an exit, 200 OPL register writes
reaching the model in each route.

Cost of a retired read on the host (x86-64, instructions, scratch
profile): `lean_before`+`lean_quiet` with one pending ISA microsecond about
560 (the PIT advance is most of it, as in every I/O burst boundary),
`dosvm_io_hot` status read about 330, the decoded loop instructions (cached
after the first pass) about 60-100 each; about 1,300-1,600 per read against
about 1,750 for a whole trap-entry exit. The host fake transport has no ring transitions and no
cache or TLB refills, so its time per write does not fall; on the T23 an
exit cost 77-91 times its host time (fx-exitcost) while warm in-monitor code
scales by about 15-20, so the estimate per Apogee write is 35 x 8.1 us =
283 us before and about 4 x 8.1 + 31 x 1.5-2.5 us = 80-110 us after. The
next trial's `vm_perf_cpu oplpoll=` and `vm_perf_phase cause=io` rows give
the measured figure.

DOSX (`tests/host/dos/run_dos_extenders.sh`): Duke Nukem 3D's run stops at
its first FLDZ, before DUKE3D.CFG and before any OPL write, so it cannot
measure writes; it is a regression check of the extender start only.

## Open

- A retired read still synchronizes the PIT (needed to put an IRQ at the
  same boundary). If the T23 rows show the retired reads dominating the
  `io` phase, a PIT edge horizon (skip the sync while the accumulated ISA
  delay cannot reach the next channel 0 edge or keyboard pacing point)
  would cut most of it.

## Tests (all `nice -n 19`, worktree, final sources)

- `scripts/test/host_kernel_tests.sh` (full): rc=0 in 7,043 s; SUMMARY
  dos-file-api 7/0, joystick 3/0, dosvm 19/0, audio 12/0, H57 17/0
  (checks_failed=0), dos-unified-file 1/0; `v86_test` PASS (7,251,298
  checks); `dosvm_test` PASS (168,487,589 checks, largest record 237
  bytes); DOSMEM PASS; DOSX PASS (Duke Nukem 3D v1.3d DOS/4GW startup
  included). A first full run failed one group, `test_kernel_latency`
  `test_dosvm_perf_irq_work` (the f3-31 IRQ-off block bound, see item 6);
  fixed and re-run green.
- Re-run after the last change (the decode cache's validity mask):
  `scripts/test/host_kernel_tests.sh --dosvm` rc=0, SUMMARY dosvm 20/0,
  `dosvm_test` PASS (168,487,589 checks, largest record 237 bytes);
  `tests/host/dos/run_unified_file.sh --deice` H57 17/0 (checks_failed=0),
  dos-unified-file 1/0; `run_dos_memory.sh` DOSMEM PASS;
  `run_dos_extenders.sh` DOSX PASS.
- `CIUKI_VM_OPLPOLL=1 build/host/dosvm_test`: 24 PASS rows, 192,467 checks.
