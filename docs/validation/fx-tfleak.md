# fx-tfleak: host single steps never reach a DPMI client

Directive `docs/directives/fx-tfleak.md` (in git history). Research, decision and host
evidence, 2026-10-31. The contract amendment is in
`docs/design/dos-dpmi-contract.md` ("fx-tfleak amendment").

## Evidence

Duke Nukem 3D shareware v1.3d, calibration `5dd86ddd` on Beta image
`847d5a3b` (`CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`). The
game returned to the desktop mid-level after:

```
[dpmi] exception vm=1 client=1 n=01 error=00000000 cs=01f7 eip=0027624c ss=01ff esp=004b43e4 depth=0 irq=-1 isr=0000 handler=0117:00000406 default=0 code=595b8bc0c38d
```

The window holding the exception has these counters:

- `cadence_clock ... cli_learned` rose from 9 to 11;
- `irq0_reinjected` was 340 -> 351;
- the `ifs-fail` lookup for `STALKER.MID` came just before.

The music start sets a task rate.

The clean run `2adeb15a` on the same image played and quit. Its last
`cadence_clock` also showed `cli_learned=11`, so the 9 -> 11 step is
consistent with the mechanism below but does not prove it. That run's
directory has since been removed.

`DUKE3D.EXE` holds `59 5B 8B C0 C3 8D` exactly once (file offset E5EF0h).
The bytes before it are:

```
pushfd; pop eax; cli; mov esi,eax; mov eax,12305Eh; ...; idiv ecx; ...
call ...; mov [ebx+10h],edx; call ...; mov eax,esi; push eax; popfd; pop esi | pop ecx ...
```

The #DB EIP is the instruction after `POP ESI`, so the TF was loaded by
`POPFD`.

The source is the Apogee Sound System's `TASK_MAN.C` (GPL, Apogee
1994-1995, as in
[dosraptor/audiolib/SOURCE/TASK_MAN.C](https://github.com/skynettx/dosraptor/blob/master/audiolib/SOURCE/TASK_MAN.C)
and its `INTERRUP.H`):

```c
#pragma aux DisableInterrupts = "pushfd", "pop eax", "cli" modify [eax];
#pragma aux RestoreInterrupts = "push eax", "popfd" parm [eax];
void TS_SetTaskRate(task *Task, int rate)
{   flags = DisableInterrupts();
    Task->rate = TS_SetTimer(rate);      /* 1192030L / rate; TS_SetClockSpeed: */
    TS_SetTimerToMaxTaskRate();          /* each its own Disable/Restore, OUT 43h/40h */
    RestoreInterrupts(flags); }
```

## Mechanism

1. The f3-06 monitor plants TF in EAX at the outer CLI. This is a register
   image (Windows 95's technique: R. Chen,
   [The Old New Thing, 2016-04-11](https://devblogs.microsoft.com/oldnewthing/20160411-00/?p=93281)).
2. While IRQ 0 is pending (the PIT is being reprogrammed), the F3-15 bound
   (`DPMI_IF_WAIT_MS`) forces virtual IF inside the region and delivers the
   IRQ.
3. With virtual IF set, the inner `DisableInterrupts` CLI arms. Inside the
   region it normally runs with IF clear and is never a candidate. This
   is consistent with the 9 -> 11 `cli_learned` in the window.
4. That arm's `armed_prune` forgets the register image, which still has TF in
   ESI.
5. The inner `POPFD` consumes the inner image. The outer `POPFD` loads the
   forgotten TF, and its trap after `POP ESI` had no owner: `debug_trap`
   reflected it.
6. DOS/4GW's handler ran its error exit: the `000Bh` and `0001h` `[dpmi] fail`
   rows, then the program returned.

The same class has three more paths:

- **Nested STI.** The client re-enables inside the region (a nested STI or
  0901h); the inner arm forgets the register image.
- **IRQ right after the POPF.** A loaded image is interrupted by an IRQ right
  after its POPF while virtual IF is set. `dpmi_deliver` saves the frame
  with the live TF in the record. The handler's arm unplants and forgets the
  image (another stack), and the record restores the TF without an owner.
- **PUSHF right after the POPF.** `RestoreInterrupts(); DisableInterrupts();`
  back to back executes PUSHF as the instruction after the POPF. PUSHF saves
  TF (Intel SDM Vol. 2B, PUSHF: the whole EFLAGS except RF/VM). That copy is
  never armed, and its POPF loads an unowned TF.

## Decision

Every planted TF keeps an owner until a trap consumes it or the host removes
it from the intact image. The rules are in the contract amendment:

- loose tokens for forgotten images;
- IRQ/callback entry retires a loaded image (POPF has no interrupt shadow:
  Intel SDM Vol. 2B STI, Vol. 3A 6.8.3);
- a PUSHF copy stepped by a planted TF loses the TF;
- a client whose exception handler returns TF in its frame (DPMI 0.9
  section 10, [dpmi09](https://www.phatcode.net/res/262/files/dpmi09.html))
  owns its steps.

Single-step semantics follow Intel SDM Vol. 3B section 20.3.1.4: the trap
follows the instruction that starts with TF set. POPF loading TF traps after
the next instruction, and an instruction entered with TF traps even if it
clears TF.

Windows 9x VMM internals for nesting are not documented. As in the
2026-10-25 entry, the bookkeeping is CiukiOS's own rule.

Live host steps were audited at IRQ reflection, mode switch, exceptions,
POPF/IRET, nested IRQs, ESPFIX returns and faults during the step. They
already clear their TF before any record or frame is saved:

- f3-15 recovery: `if_recovery_trap` and `if_recovery_end`;
- F3-34 return tracker: `return_unstep` at IRQs, in `dpmi_deliver` and in
  `dpmi_to_real_call`;
- STI-shadow step: `shadow_trap`, with delivery refused under the shadow.

ESPFIX (fx-irqstack) only replaces ESP[31:16]. The IRET still loads the
frame's TF, and no kernel-mode #DB can occur because the gates clear TF.

## Host evidence

`tests/host/dosvm_tfleak_test.inc` (`CIUKI_VM_TFLEAK=1`, also in the
default run) runs the production monitor with libx86emu. The client executes
one instruction per slice, so physical IRQs land at exact boundaries.

There are 11 cases. Each runs for 16- and 32-bit clients and for the QEMU
(`tf`) and hardware (`breakpoint`) return-tracker selections, 44 runs in
all:

- the four Duke variants: forced IF with an inner arm (the evidence), STI
  with an inner arm, forced IF with an arming handler, and STI with
  `INT 21h` after the POPF;
- an image loaded at an IRQ;
- PUSHF after POPF;
- the f3-15 step with an IRQ, and with a fault (the exception frame must
  have no TF);
- the STI-shadow step;
- the client's own TF by POPF, and by exception frame next to a loose token.

On the unfixed sources (HEAD `06d58fa8e`), 24 of 44 fail: the six leak
cases in all four configurations. The duke-forced-inner record reproduces
the evidence: `n=01 ... depth=0 irq=-1 isr=0000 ... code=595b8bc0c3`.

With the fix, all 44 pass. Disabling one component at a time fails only its
own cases:

| Component disabled | Cases that fail |
| --- | --- |
| Loose tokens | 16: the four Duke variants |
| Boundary retire | 4: the loaded image |
| PUSHF cleanup | 4: PUSHF after POPF |
| `client_tf` | 4: the client's frame TF |

QEMU and hardware evidence is for the lead. A Duke Nukem 3D calibration on
the same image should show no `n=01` and, when the path is hit,
`cadence_clock tf_claimed>0`.
