# fx-raptorkbd: Raptor's Choose Difficulty dialog ignores Enter

Directive `docs/directives/fx-raptorkbd.md`, 2026-10-31. Host evidence only;
the lead reruns the Raptor calibration on QEMU. Report:
`build/codex/fx-raptorkbd-report.md`.

## Evidence

Calibration `a6ac1e89` on Beta image `ee36794b` (`CiukiOS-wt-dos-cal`,
`build/calibration/gameplay/raptor/`, `run.json` and `checkpoint.log`). The
checkpoint at the gameplay step still shows Choose Difficulty, with no field
highlighted, after Right, Left, Enter, Right, Enter, Down, Enter.

- **Every byte reached the handler.** Each `[dosvm] kbd` record after the
  call sign has `in60` equal to `queued`, no `repeats`, no `drops`, every
  IRQ 1 raised, delivered and completed (for example `events=2 queued=4
  in60=6 irq1=5/6/6 data=4b`: E0 4D, E0 CD, E0 4B; then `queued=3 in60=3
  data=1c`; then `data=9c`). `pm=1`, `int9=0`, no port 64h reads.
- **The VM changed mode at the dialog.** Up to the call sign's Enter (the
  save-file probe `ifs-fail fn=1116 name=CHAR0000.FIL`, line 1518) the
  windows of `[dosvm] perf` show 6,000-11,000 exits, `db` about 280,
  `timer` about 1,100 and `perf_cost cause=timer ... irq0=108-120`. From the
  dialog on: `exits=56,000-63,000 gp=46,000-54,000 db=7,600-10,800
  timer=300-390` and `perf_cost cause=pm_flags exits=44,000-52,000
  us=390,000-456,000 ... irq0=23-28`. The guest spends its time in trapped
  CLI/STI and in single steps, and IRQ 0 reaches it a quarter as often.

## How Raptor reads the keyboard

Source: the GPL reconstruction of Raptor 1.2,
[skynettx/dosraptor](https://github.com/skynettx/dosraptor) (GFX library
built with Watcom C 9.5b, game with Watcom C 10.0, DOS/4GW). The pinned
`RAP.EXE` (SHA-256 `a0af546f...`, the calibration's) was disassembled in a
scratch copy to confirm the two routines below match the source; no game
bytes are in tracked files.

- **IRQ 1 handler** (`GFX/KBDAPI.C`, `KBD_ReadScan`, installed with
  `_dos_setvect(9, ...)`, so a protected-mode handler through DOS/4GW):
  `key = inp(0x60); outp(0x20, 0x20);` then for a make `lastscan = key;
  keyboard[key] = TRUE; lastascii = ...;` and it clears the BIOS buffer
  (`*(short *)0x41c = *(short *)0x41a`); for a break `keyboard[key] =
  FALSE`; E0 is ignored, E1 toggles pause. `_chain_intr(oldkeyboardisr)` is
  commented out: the old handler is never called. One port 60h read per
  IRQ, the EOI before any processing, no port 64h, no INT 16h.
- **Dialogs** (`GFX/swdapi.c`, `SWD_Dialog`, called in a loop by
  `WIN_AskDiff` in `SOURCE/WINDOWS.C`): each pass takes the last make with
  `_disable(); g_key = lastscan; g_ascii = lastascii; lastscan = 0;
  lastascii = 0; _enable();`. `SWD_DoButton` turns `g_key` SC_ENTER into
  F_SELECT and the arrows into field moves; F_SELECT then waits
  `while (SWD_IsButtonDown())` for `keyboard[SC_ENTER]` (the break) or the
  mouse button. Choose Difficulty therefore needs the make in `lastscan`
  at the next `SWD_Dialog` pass; the key-down time matters only for the
  release wait. The mouse (INT 33h AX=0Ch callback) and the joystick are
  not involved with the keyboard route.
- In the binary the region is CLI, `mov eax,[lastscan]`, `xor edx,edx`,
  `mov [g_key],eax`, `mov eax,[lastascii]`, `mov [lastscan],edx`,
  `mov [g_ascii],eax`, `mov [lastascii],edx`, STI.

## Comparison with our delivery

- **PM IRQ 1 and chaining.** DPMI 0.9 section 2.4: "All interrupts from
  hardware devices such as the timer or keyboard controller will always be
  reflected to the protected mode interrupt handler first"; only a handler
  that calls or jumps to the previous one, and the final default handler,
  reflect to real mode (sections 2.4, 3.2). Raptor's handler neither chains
  nor reflects, so `int9=0` is correct: the BIOS INT 9 must not run. The
  default handler path (`dpmi_deliver`, unhooked vector, real-mode
  reflection) is not taken for vector 9.
- **Ports 60h/64h.** One read per byte, as the handler does; the 8042 model
  (`dosvm_kbd.c`) holds the next byte until the handler's IRET.
- **fx-keyhold pacing.** It delays only the break; the dialog acts on the
  make. Pacing is not the cause. The records do not establish that the
  120 ms hold made the failure more frequent (a few runs per image); the
  mechanism below does not depend on it.

## Why Enter is lost

`SWD_Dialog` loops tightly, so the guest is in its CLI region or in a
trapped CLI/STI most of the time. With an IRQ pending when the CLI traps,
the f3-15 recovery (`if_recovery_prepare`) single-steps the region looking
for a POPF/IRET that restores IF, and the f3-44 bound forces virtual IF once
two 1 kHz ticks have passed since the wait began. Those ticks are host wall
time: a VM descheduled (or a QEMU vCPU thread delayed) for 2 ms at any exit
inside those seven instructions reaches the bound mid-region. IRQ 1's
handler then runs between `mov eax,[lastscan]` and `mov [lastscan],edx`
(four of the seven boundaries), and the loop clears the make it never
copied. The other boundaries deliver inside the region harmlessly for this
loop, but still inside a client CLI.

A second effect keeps the IRQs on that path: after STI the IRQ waited for
the next exit, which in this loop is the next CLI (`dpmi_deliver` refuses
under the STI shadow, and the shadow is stepped only when a physical IRQ
lands at the shadowed address). So nearly every delivery at the dialog came
from the forced path or from a physical interrupt landing in the few native
instructions between STI and CLI, which matches the `irq0` fall and the
`db` rise above.

## Decision and fix

Both changes are in `src/kernel/vm/dpmi_dispatch.c`; the state is in
`struct dpmi` (`dpmi_internal.h`).

1. **A region traced since its own CLI is not forced.** The time bound
   exists for a restore the monitor could not see (f3-15, f3-44 records).
   The PM CLI emulation starts a proof (`pm_flags_insn`, `if_traced`); the
   proof survives an exit only when the client is still at the boundary it
   was resumed at or the recovery step armed there has just retired
   (`if_trace_exit`, called first in `pm_trap`). While it holds, and for at
   most `DPMI_IF_TRACE_STEPS` (64) recovery steps, `if_recovery_prepare`
   does not force IF. Any unobserved instruction, lean exit, mode switch,
   handler or callback frame, armed image (not stepped) or STI ends it, and
   the 2 ms bound applies as before. The 64-step cap keeps a long traced
   region at about the stepping the bound already allowed (37 us per #DB
   exit on the T23, f3-15 records). DOSEMU2 applies its CLI timeout only to
   a CLI that follows a flags save ([dpmi.c](https://github.com/dosemu2/dosemu2/blob/devel/src/dosext/dpmi/dpmi.c),
   "DOOM cli work-around" and `dpmi_timer`), and DPMI 0.9 section 2.3 says
   programs "must execute cli or sti to modify the interrupt flag state",
   which the host simulates; a plain CLI/STI region is the documented way
   to hold interrupts off.
2. **The STI window.** When a PM STI traps with a virtual IRQ already
   deliverable, the monitor single-steps the next instruction with its own
   TF (`shadow_step_plant`, the t23-dosperf shadow step, now also planted at
   the STI) and delivers at its BS trap. Intel SDM Vol. 2B, STI: "After
   the IF flag is set, the processor begins responding to external,
   maskable interrupts after the next instruction is executed" (quoted in
   [LKML, 2009](https://lkml.iu.edu/hypermail/linux/kernel/0904.1/00001.html)).
   `return_step_safe` still refuses PUSHF (the TF would be saved),
   POPF/IRET, SS loads, INT, far transfers and host stubs, so `sti; iret`
   and `sti; pushf` keep their old behaviour, and `sti; cli` still opens no
   window.

Both rules are generic: nothing tests for Raptor, a selector or an address.
The amendment is recorded in `docs/design/execution-abi.md` (F3-44
section, "fx-raptorkbd amendment").

## Host test

`tests/host/dosvm_raptorkbd_test.inc` (`CIUKI_VM_RAPTORKBD=1
build/host/dosvm_test`, and in the default run): an independent model, no
game bytes. A 32-bit client loop written from `SWD_Dialog` (the CLI
region above, seven instructions between CLI and STI, then `cmp
g_key,1Ch`) and a PM IRQ 1 handler
written from `KBD_ReadScan` (one `in al,60h`, EOI, `lastscan`, key table,
IRETD, no chain) run under libx86emu one instruction per slice; the
production monitor, 8042 and PIC take every exit. Enter is pressed while the
loop sits at its CLI.

| case | before (HEAD) | after |
| --- | --- | --- |
| no lost time | IRQ 1 never delivered (waits for a physical IRQ after STI) | delivered after CLD, Enter taken |
| 2 ms lost at 2F1, 2F6, 2F8, 2FD | forced at the next boundary, between the read and the clear: Enter lost | delivered after CLD, Enter taken |
| 2 ms lost at 302, 308, 30D | forced inside the region (Enter survives) | delivered after CLD |
| 2 ms lost at 313 (STI) | never delivered | delivered after CLD |
| long region (CLI, 96 NOPs, STI), 2 ms lost | forced after 2 steps | forced after 64 steps (the cap) |

Before: 9 of 10 cases fail. After: 0 of 10.

Two existing assertions encoded the old STI rule and were updated to the new
one: `dosvm_dpmi_test.inc` (`test_dpmi_irq_exceptions`, STI with IRQ 0
pending now plants the step; its retirement is a BS trap) and
`dosvm_t23dosperf_test.inc` (`test_t23_shadow_self_jump` case 1, the STI
plants the step instead of the first IRQ exit). Everything else in the
dosvm run prints the same as on HEAD apart from timings and generation
numbers, including the DOOM (f3-15 seeds, fx-16 DMX, fx-dospic, doomwin),
Duke Nukem 3D (fx-tfleak's TS_SetTaskRate cases, fx-irqstack) and Cosmo
(fx-keyhold, fx-dosvm-beta1 keyboard; V86, untouched) patterns.

Suites (`nice -n 19`, sequential): `bash scripts/test/host_kernel_tests.sh
--dosvm` 20 groups PASS; `tests/host/audio/run.sh` 12 groups PASS;
`python3 -m unittest discover -s tests/host -p test_kernel_latency.py` 16
tests OK. The changed VM units also compile with the kernel's i686 flags.

## Limits

- A region the monitor did not see from its CLI (the IRQ raised while the
  guest runs it natively, and a host exit landing inside it) keeps the 2 ms
  bound; so do armed regions, DPMI 0900h regions and traced regions longer
  than 64 steps.
- QEMU evidence is the lead's: on the rerun the dialog windows should show
  far fewer `db` exits, `irq0` back near the earlier windows, and the
  `vm_perf_if` disk record's forced count (sixth `enable` value) should not
  grow at the dialog.
