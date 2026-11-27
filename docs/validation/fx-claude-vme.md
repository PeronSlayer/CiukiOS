# fx-claude-vme: native VME interrupt flags for DOS sessions

Research checked on 2026-11-05 (`date -Is`: `2026-11-05T16:45:53+01:00`).
Evidence: the owner's img24 trial log `build/codex/t23-img24-BOOT.LOG`
(read with `/usr/bin/grep -a`), Duke Nukem 3D generation 86412. Host
tests only; no QEMU, image build or hardware run is claimed here. The
first version of this change (a return-hook frame pushed under the
reflected IRET frame) was withdrawn after the lead's Codex review
(`build/lead-scratch/fx-claude-vme-review-1654.md`): it changed the
guest-visible stack layout and discarded the FLAGS a handler returns.

## Root cause (code and log)

`src/kernel/vm/dosvm_vme.inc`, `vme_return()` at the img24 state:

```c
bool enabled = ... && !v86_vif(&v->monitor);   /* VME only while guest IF clear */
if (enabled) f->tf.eflags |= V86_VIP;          /* VIP always set */
```

1. With the guest's IF set (the normal state of a running game) CR4.VME
   was cleared, so every real-mode PUSHF, POPF, CLI, STI and IRET took
   the IOPL<3 #GP exit: `rm_pushf 10847`, `rm_popf 9508`, `rm_cli 3955`,
   `rm_sti 5208`, `rm_iret 6562` exits in the first 5 s window, 18.9k in
   the gameplay window n=4 (252 ms of monitor time).
2. With IF clear CR4.VME was set but VIP was set unconditionally as an
   "interrupt-window obligation", so the first STI, POPF or IRET that set
   IF faulted: `control_fast ... vme_returns=14709 vme_if_min=0
   vme_vip_gp=13932` (also 4022/3567, 3368/2820, 12721/10868). VME removed
   only CLI and PUSHF inside IF-off regions.

The policy came from the fx-vme review (P1 "nontrapping STI loses the
virtual interrupt shadow"): the implementer answered it by trapping every
IF-enable. This record replaces that decision.

## Intel SDM references

Intel SDM Vol. 3B revision 090, chapter 23 "8086 Emulation"
(https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf, text
extracted with `pdftotext`):

- 23.2.7: CLI, STI, PUSHF, POPF, INT n and IRET are the IOPL-sensitive
  instructions; at IOPL<3 they fault "to give the virtual-8086 monitor a
  chance to emulate the facilities they affect".
- 23.3.2 (Class 2): "They also reduce interrupt-handling overhead, by
  eliminating the need for all IF related operations (such as PUSHF,
  POPF, CLI, and STI instructions) to trap to the virtual-8086 monitor."
  "The VIP flag provides software a means of recording the existence of a
  deferred (or pending) maskable hardware interrupt." Monitor action on a
  hardware interrupt: "If the VIF flag is clear, the virtual-8086 monitor
  sets the VIP flag in the EFLAGS image on the stack"; on STI with VIP
  set "the processor generates a general-protection exception (#GP)";
  after delivery "clear the VIP flag and set the VIF flag". "If the
  processor finds that both the VIF and VIP flags are set at the beginning
  of an instruction, it generates a general-protection exception ... this
  situation can only occur immediately following execution of a POPF or
  IRET instruction".
- Table 23-2, method 6 (VME=1, IOPL<3, redirection bit 0): "Pushes EFLAGS
  with IOPL set to 3 and VIF copied to IF ... Clears the VIF flag. Clears
  TF flag." Method 3 (bit 1): #GP to the monitor.

Intel SDM Vol. 2 instruction pages (felixcloutier.com renders of the
Intel text): STI "IF VME mode OR PVI mode THEN IF EFLAGS.VIP = 0 THEN
VIF := 1 ELSE #GP(0)"; POPF (16-bit, VME, IOPL<3) "#GP if EFLAGS.VIP = 1
AND tempFLAGS[9] = 1, or tempFLAGS[8] = 1; EFLAGS.VIF := tempFLAGS[9];
IOPL and IF unaffected"; PUSHF "tempFLAGS[9] = VIF; IOPL field set to 3";
INT n with the bit clear: "save VIF in IF position and IOPL as 3 ... VIF
:= 0 ... TF := 0". STI's one-instruction interrupt delay is specified for
a physical IF transition; the monitor runs the guest with physical IF=1,
so a native STI has no delay.

IRET: the Vol. 2 IRET pseudocode shows only the IOPL=3 virtual-8086
branch and "#GP(0) (* Trap to virtual-8086 monitor *)" otherwise, which
the fx-vme record read as "IRET always traps". The Vol. 3B sentence
quoted above ("following execution of a POPF or IRET") states that a
16-bit IRET loads VIF under VME. Two independent implementations written
from the Intel text agree: Bochs `cpu/vm8086.cc`
`iret16_stack_return_from_v86` (https://github.com/bochs-emu/Bochs:
IOPL<3 without VME → #GP; with VME → #GP only for IF=1 with VIP=1 or
TF=1 in the popped image, otherwise CS:IP loaded and VIF set from the
popped IF; `iret32_stack_return_from_v86` has no VME branch) and
FreeBSD `sys/i386/i386/vm86.c` (https://github.com/freebsd/freebsd-src:
"/* VME if trying to set PSL_T, or PSL_I when VIP is set */ case IRET").
Decision: with CR4.VME live a 16-bit IRET at IOPL<3 is native; the
monitor must not rely on observing it there.

## Windows 95/98 comparison (what is and is not established)

The Windows 3.1 DDK VMM reference
(https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/) documents
`Simulate_Int` (the VMM pushes the VM's current CS:IP and FLAGS and
transfers to the handler), nested execution through V86 breakpoints
(`Exec_Int`, `Begin_Nest_Exec`) and the VPICD's IRET hook with its
time-out for hardware interrupts. It does not document how Windows 95/98
schedules a hardware interrupt that becomes pending between a native STI
and its successor, nor its CR4.VME policy. Nothing here claims Windows
equivalence for that case: the early-delivery deviation in decision 3 is
an implementation inference from the Intel text (no VIF delay is
specified) and from the cost of the alternative (trapping every STI, the
img24 state). Windows 9x V86 sessions are the model; NT's NTVDM is not.

## Decisions implemented

1. `vme_return()`: VIF = the monitor's virtual IF; VIP = a PIC or mouse
   request is pending **and** VIF is clear; CR4.VME is installed for every
   V86 return of a native-policy session except with TF set (one stepped
   instruction), virtual NT set (software flags image), an attached
   network upcall service, or an observed frame outstanding (decision 2).
   With VIF set and a request the tail could not deliver (STI shadow,
   callback deferral) the existing TF boundary step keeps the software
   route, so VIF=VIP=1 is never installed.
2. Observed frames (`struct dosvm.observed[]`, `dosvm_observe_arm`,
   `dosvm_observe_termination`, `observe_active` in `dosvm_vme.inc`). The
   monitor observes four returns at the trapped IRET: real-mode IRQ
   completion (`dosvm_rm_irq_return`, which gates `dosvm_irq_held` and PIT
   pacing and the ISR accounting of `perf_guest_isr`), the DOS file-API
   return observers and failure log, the EXEC frame that closes a launched
   program, and the launch error frame. A reflected INT 21h/2Fh/23h/24h
   (fallback reflection in `interrupt_service`, the DPMI TERMCHECK
   reflection, the protected-mode termination constructed by
   `dpmi_terminate_int`, the file-API abort reflection) records the
   caller's SS:SP; while any live record exists, or an `irq.rm[]` record
   is active, the session returns with CR4.VME=0, so the handler's IRET
   traps exactly as on the img24 and opt-out paths: plain 6-byte INT
   frame (a handler reading its caller's arguments above the frame, as the
   K2043 INT 2Fh 1213h/1217h functions do, sees them unchanged) and the
   FLAGS the handler returns (CF in the stacked image, `STC; RETF 2`) reach
   the caller through the same emulated return as before.
   Lifetime (second review, lead direction: no heuristic expiry). A record
   ends only when (a) its frame is consumed, the trapped IRET popping it,
   or provably unwound: at a monitor exit on the same SS with SP at or
   above the caller's, compared as a signed 16-bit distance so a caller at
   SP=0000 whose frame sits at FFFA stays inside the window; (b) the EXEC
   it belongs to completes: `exec_frame[]` carries a sequence number and
   completion retires the records armed since that EXEC (its own call, the
   child's, the re-armed parent frame) while records armed before it, an
   INT 21h hook running a helper program, stay live; (c) the VM ends. A
   stack switch (different SS) proves nothing (DOS and many ISRs switch
   stacks and return) and keeps the record. The IRQ record keeps the route
   until its IRET or unwind; `DPMI_ISR_WAIT_MS` still bounds only the
   delivery hold of `dosvm_irq_held`. A frame popped without IRET
   (`RETF 2`, manual pop) completes the IRQ record at the next exit as
   `dosvm_rm_irq_return` would. When the 16-entry table is full the
   overflow flag keeps the route until the table drains; nothing is
   evicted. An EXEC record (INT 21h/4Bh) is live while the kernel loads
   and becomes dormant once the kernel's current PSP (the unified file
   API's `binding.selected_psp`) differs from the PSP at the call: the
   child runs natively; every termination path (INT 21h/4Ch/00h/31h,
   INT 20h/27h, INT 23h/24h abort handlers, DPMI TERMCHECK, protected-mode
   termination, file-API abort) re-arms the parent's EXEC frame, whose
   IRET then traps and completes `exec_pending`/`launch_returned`.
   The current-PSP source (third review): canonical unified CiukiDOS
   sessions never bind the legacy file API (`v->files` stays null,
   `disable_file_bridge`); they publish the DFV2 bind record, whose
   `layout.field[DFV2_PSP]` is the far pointer to the kernel's SDA
   current-PSP word (FreeDOS `cu_psp`, SDA+10h). `dos_unified.c
   current()` reads that word and the H56/H57 process events
   (EXEC_BEGIN, COMMIT, EXIT, TSR) are validated against it on the real
   kernel under x86emu, which is the evidence that it changes on EXEC.
   `observe_psp` reads it when the record is bound, else the legacy
   `binding.selected_psp`, else nothing (the record stays live: slower,
   never unobserved). FreeDOS `task.c` `load_transfer()` writes `cu_psp`
   before `exec_user()` for LOADNGO and also for LOAD (4B01h), which then
   returns to its caller; OVERLAY (4B03h) creates no PSP. Dormancy is
   therefore limited to AX=4B00h.
   Sequence order is rollover-safe (signed 32-bit distance), so a live
   ancestor armed before a wrap is not retired by a later EXEC.
   Rejected alternatives: the return-hook frame (layout and FLAGS, above);
   VIP as a trap lever (illegal with VIF=1, SDM 23.3.2); hardware debug
   breakpoints on return addresses (DR0-3 are owned by DPMI watchpoints
   and return stepping, and abandoned frames would block the chain); time
   or count expiry (an unobserved late return leaves `rm_active` set and
   stalls PIT pacing, or a long DOS call returns natively past its
   observers).
3. Accepted deviation: a request that arrives between a native STI and
   its successor is delivered before that successor (the software route
   and real hardware with physical IF deliver after it). The window is
   one instruction at ~1 GHz against ~1 kHz request rates. Pinned by
   `test_vme_shadow_boundaries` at boundary 2.
4. `vm_perf_vector` rows for the private INT FEh carry the stub return
   offset in the `ax=` field (e.g. `1046` DPMI real-mode return, `0082`
   BIOS INT 8), because the img24 rows `int fe ax=001f calls=4945
   us=524172` could not be attributed.

Unchanged: the protected-mode PVI policy (`pvi_eligible`), the software
flags-image opt-out, the TSS bitmap transport, PM frames, `v86.c`.

## Host evidence

- `tests/host/dosvm_vme_test.inc` (selector `CIUKI_VM_VME=1`), new:
  `test_vme_native_if_policy` (fails at its first check on the img24
  policy), `test_vme_observed_returns` (INT 2Fh 1213h caller argument
  above the plain frame, CF through the stacked FLAGS and through `STC;
  RETF 2`, EXEC failure with `launch_failed`/`launch_error`, EXEC return
  with `launch_returned`, IRQ nested in a DOS call; fails on the withdrawn
  hook variant at the frame layout check), `test_vme_observed_lifetimes`
  (IRQ IRET after `DPMI_ISR_WAIT_MS` still trapped and completing the
  record, manual frame pop completing it at the next exit, 3000-return DOS
  call still observed with its CF, 17-deep nesting without eviction, caller
  SP=0000 with the frame at FFFA, nested EXEC completion keeping the
  ancestor record, dormant EXEC on PSP change with the child's termination
  re-arming the parent frame, protected-mode termination in PM16 and PM32;
  fails on the previous expiring variant), `test_vme_observed_unified`
  (a session with `v->unified` bound and `v->files` null: the DFV2 SDA
  PSP field makes the EXEC record dormant and the child runs with
  `vme_installed && vme_live`; an unbound record stays live; 4B01h and
  4B03h records never go dormant and their IRETs are observed; an
  ancestor at sequence FFFFFFFEh survives an EXEC at sequence 1; fails on
  the pre-1813 code at its first dormancy check), `test_vme_duke_model` (window
  n=4 instruction mix through the SDM oracle: 17,700 flag exits under the
  img24 policy, 68 under the current one).
- Updated oracle `vme_native`: 16-bit IRET per the sources above.
- Updated expectations: VIF=1 returns install VME; VIP only with a
  deferred request; an IRQ record keeps the trapped route until its IRET;
  mouse readiness published at the next exit; the boundary-2 deviation;
  `dosvm_dospm_test.inc` V86 VIP rule.
- Results in `build/codex/fx-claude-vme.md`.
