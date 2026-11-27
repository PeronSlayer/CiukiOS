# fx-apm2 validation: APM Connect completes through the software SMI

Directive: lead directive fx-apm2 (2026-11-18), after fx-powerdisp. Host
evidence only; QEMU and hardware evidence belong to the lead.

## Evidence from the trial laptop (fx-powerdisp image)

Boot log `build/codex/t23-apm-1010.log` (no personal data):

- `[apm] io port=1004 … fn=5300 kind=pm1_cnt`, `[apm] io port=1030 …
  fn=5301 kind=smi_en`, `[apm] io port=00b2 width=1 write=1 fn=5301
  kind=apmc`: Connect read PM1_CNT and SMI_EN, wrote SMI_EN back (admitted
  since fx-powerdisp) and wrote APM_CNT.
- `[biosvm] step=fault bytes=7afeffe3 count=15` at `cs=f000 ip=677b`:
  the instruction at the stop is `7A FE`, **JP $** (jump to itself while
  PF = 1).
- `regs=out … flags=0046`: PF (bit 2) is set, so the loop never ends.
- `error=-110 reason=timeout elapsed_ms=2002`, then
  `step=family_quarantine family=apm`.

## Root cause

A `JP $` with PF set can only end if something outside the instruction
stream changes the saved FLAGS of that context: the SMI handler. The APM
BIOS sets PF, writes the APM command to APM_CNT (B2h) and waits for the SMI
handler to clear PF (and store the result registers) in the SMRAM state
save of the interrupted context; RSM then resumes after the loop.

- Intel SDM vol. 3C, chapter "System Management Mode", SMRAM state save
  map: on an SMI the processor saves the interrupted context (EAX…EDI,
  EFLAGS including VM, EIP, segment registers, CR0/CR3) into SMRAM; the
  handler may modify saved fields and RSM restores them, including a return
  to virtual-8086 mode.
  https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html
- coreboot `src/southbridge/intel/common/smihandler.c`,
  `smi_apmc_find_state_save`: the handler locates the state save whose I/O
  information says "synchronous I/O, write, port APM_CNT" and whose RAX low
  byte is the command, then stores its result into that saved RAX
  (`io_smi->rax = ret`).
  https://github.com/coreboot/coreboot/blob/main/src/southbridge/intel/common/smihandler.c
- Intel 82801CAM (ICH3-M) datasheet 290716-001, 9.8.2: a write to APM_CNT
  raises an SMI when APMC_EN is set; APM_STS (B3h) is a plain scratch
  register.

CiukiOS executed that OUT in the wrong context. The TSS I/O bitmap denied
B2h, so the OUT trapped; `apm_io` (vm/biosvm.c) checked the policy and
repeated the write with `outb()` in ring 0. The SMI therefore saved the
**monitor's** registers: a handler that matches on AL finds the command
in the kernel's AL (`outb` executes `OUT` with the copied value in AL) and
writes its result into the kernel's saved state; either way the BIOS VM's
FLAGS were never touched, so it spun to the deadline. Besides the lost result, the handler's write-back lands in kernel
registers in the middle of `apm_io`, which is a correctness hazard in
itself.

Reference hosts all execute the OUT in the caller's own context:

- Linux `arch/x86/kernel/apm_32.c` (v6.12): calls the BIOS through the
  32-bit protected-mode interface (`apm_bios_call`, far call to the BIOS
  code segment at CPL 0); the BIOS's own `OUT` runs with full I/O access.
  https://raw.githubusercontent.com/torvalds/linux/v6.12/arch/x86/kernel/apm_32.c
- DOS with EMM386 (V86 mode): real-mode INT 15h/53xxh calls run in V86 and
  the port is not virtualized, so the OUT reaches the chipset from the V86
  context; the BIOS's SMI handler must and does accept a V86 caller.
- Windows 98 runs the APM BIOS with full I/O access (fx-powerdisp record).

## Fix (whole defect class)

The defect class is "an SMI-raising port write replayed by the monitor":
the SMI must belong to the BIOS's context.

1. `apm_port_window_native` (core/apm_ports.c): the software-SMI command
   bytes of the APM window: APM_CNT (B2h), plus the FADT SMI_CMD when it
   differs, is owned by its APMC range and is not adjacent to a granted
   byte. At most two.
2. `biosvm_task_switch` (vm/biosvm.c) installs those bytes in the TSS I/O
   bitmap while an APM call runs in V86 (`apm_direct_running`, set at the
   V86 entry exactly like the video direct grant, cleared on return and
   reinstalled by the scheduler hook after preemption). Outside APM calls
   the bitmap is the default deny, which the host test asserts for all
   65536 ports at every entry.
3. A byte write to a command port that still traps (no grant) is refused
   (`reason=apmc_monitor`) instead of being replayed in ring 0.
4. Unchanged: APM_STS (B3h) is trapped and emulated (data register, no
   SMI); word/dword accesses to B2h trap because B3h is not granted and the
   `apmc_width` rule refuses them; PM1_CNT (SCI_EN, SLP_EN), SMI_EN and the
   rest of the window keep their trapped, value-checked rules.

The ICH SMI from an APM_CNT write is synchronous to the OUT (coreboot
checks the "synchronous I/O" bit of the saved I/O information), and an SMI
has priority over a maskable interrupt at the same boundary, so the BIOS
VM's host-interrupt-enabled execution does not let an IRQ take the SMI.
Linux by default disables interrupts around APM calls
(`__apm_irq_save`, `apm_info.allow_ints`); CiukiOS keeps them enabled
because the 2 s deadline and family quarantine are its safety net against
a BIOS that never returns.

## Diagnostics added

- `[apm] native count=1 port0=00b2 port1=0000 reason=smi_caller_context`
  when the APM worker installs the window.
- On any failed APM call: `[biosvm] step=fault_window cs=… ip=… from=…
  bytes=…` (48 code bytes, 16 before CS:IP) and up to eight
  `[apm] trace fn=… n=… port=… width=… write=… value=… count=… kind=…
  verdict=…` lines (the last trapped accesses; a poll loop is one line
  with its repeat count; verdict 0 deny, 1 allow, 2 absorb), then
  `[apm] trace fn=… entries=… native=… port0=… flags=… eax=…` (guest
  FLAGS and EAX at the stop).
- The native B2h write no longer produces `[apm] io port=00b2 … write=1`
  (it no longer traps); a native read or write of B2h is not counted in
  `biosvm_apm_io` either.

## Decisions

- Native execution, not single-step replay: the policy for the command
  port is value-independent (byte access only), which the bitmap enforces
  exactly; replaying under TF would add #DB handling to the firmware
  monitor for no gain.
- A FADT SMI_CMD adjacent to B2h (B1h) is not granted and stays refused:
  granting both would let a word OUT bypass the width rule. No supported
  chipset has such a layout (ICH/PIIX4 SMI_CMD is B2h).
- No new switch: the grant is part of the APM call's execution model; the
  2 s deadline and the family quarantine are unchanged.

## Host tests

| Test | Covers | Fails on the old code |
| --- | --- | --- |
| `tests/host/v86_test.c` `test_apm_t23_smi_context` (kernel suite, production biosvm.c/v86.c/apm_ports.c) | the trial's Connect: IN 1004h, IN/OUT 1030h (23h), OUT B2h, `JP $`; an ICH-style SMI model writes the result into the context that executed the OUT; Connect completes with CF/AH clear and the SMI in the BIOS context; word OUT to B2h refused (`apmc_width`); B3h emulated without SMI; no grant ⇒ refusal, not a monitor-context SMI; an SMI that never answers ends at the deadline with reason `timeout` at the `JP $`; native-set rules (FADT SMI_CMD elsewhere, adjacent port, null arguments) | yes: with the native set forced empty and the monitor replay restored, 9 checks fail (Connect times out, the SMI lands in the monitor) |
| `tests/host/v86_test.c` `test_apm_t23_window` | updated counts: the B2h write no longer passes through `apm_io` | n/a |
| fake CPU in `v86_test.c` | IN/OUT imm8 run natively when the bitmap admits them; `OR AL,imm8` (ZF/PF); `JP rel8`; the entry check covers the APM grant | n/a |

Results: `build/codex/fx-apm2-report.md`.
