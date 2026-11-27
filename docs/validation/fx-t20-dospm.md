# Protected-mode DOS interrupt acceleration

Research checked on 2026-11-04 and reviewed for the follow-up after running
`date` on 2026-11-05. Scope: item `dospm` of
`docs/directives/fx-t23-img20.md` and the lead's
`build/lead-scratch/fx-t20-dospm-review-2334.md` and
`build/lead-scratch/fx-t20-dospm-review-0018.md` in the lead checkout.
Both copies of the full directive were read; neither has appended notes.
Host evidence and outstanding
qualification are in `build/codex/fx-t20-dospm-report.md`.

## Second follow-up: restore followed by native CLI

The lead's `fx-t20-dospm-review-0018.md` demonstrates a further ordering
defect. Rechecked Intel SDM 3B sections
[20.3.1.4](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf#page=157)
and [23.4](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf#page=438)
before this change: POPF that sets TF traps only after its successor;
MOV/POP SS can defer that trap through another instruction. PVI lets CLI
retire during this interval. CPU VIF remains zero both before and after
that CLI, so importing it cannot distinguish a restored IF followed by
CLI from a restore followed by an ordinary instruction. Unconditionally
restoring IF at the later BS reverses the client's ordering.

Further restrict eligibility to a resident straight-line run of unprefixed
CLI instructions ending in an unprefixed STI, within 128 bytes and without
segment/IP wrap. Reject every other byte, including flags restores, SS
loads, prefixes, branches and code that is missing or borrowed. VIP makes
the terminal STI fault before retirement; any intervening interrupt or
exception closes PVI through the existing import and the next return
rechecks the remaining code. No instruction in an admitted run can load
TF, modify code or transfer control. Consequently POPF/IRET and their
successors execute with PVI off: CLI faults before retirement, so the
existing repair restores IF before emulating CLI clear. This also covers
prefixed CLI and MOV/POP SS debug shadows without guessing a previous
instruction from bytes before EIP or adding another debug-register owner.
The original next-opcode-only eligibility rule is superseded. This bounded
subset is a conservative CiukiOS implementation decision inferred from the
ISA rules, not a documented Windows CR4 policy. It retains acceleration
only for redundant CLI runs ending in STI; actual game benefit remains
unmeasured. The image and ownership guards remain defense in depth.

## Sources and decision before implementation

Intel's [SDM Vol. 3B, revision 090, section 23.4](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf#page=438)
(chapter 20 in older revisions) defines PVI for CPL 3, IOPL below 3.
CLI changes VIF; VIP prevents STI from retiring. VIF=VIP=1 faults before
any instruction. CPUID.1:EDX[1] qualifies both VME and PVI. Import CPU VIF
before interrupt dispatch, export after monitor edits, and clear PVI for
other tasks and execution modes. Pending state comes from current devices,
never a suspended VIP bit.

Intel's [instruction reference, STI and POPF/PUSHF](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf#page=518)
limits the STI delay to physical IF changing from zero. PVI leaves PM
PUSHF/POPF semantics unchanged: POPF cannot restore VIF or unprivileged IF;
PUSHFD exposes live VIF/VIP. A hardware PVI window must therefore be
guarded if the monitor promises a virtual STI shadow, and must end before
any restore whose successor can execute CLI (second follow-up above).

Microsoft's [Windows 95 interrupt-flag account](https://devblogs.microsoft.com/oldnewthing/20160411-00/?p=93281/)
explicitly says Windows withheld I/O privilege and trapped CLI to repair
PUSHF/CLI/POPF sequences by planting TF in the saved flags. It supplies
no evidence for granting PM clients IOPL 3. The read-only Windows 98
Resource Kit `wrkc25_5.htm`, “MS-DOS-based Applications”, describes separate,
preemptible DOS VMs and VxD-mediated hardware access, not a universal CR4
policy. These sources concern Win9x, not NT NTVDM.

The original [DPMI 0.9 specification, sections 2.3 and 17](https://www.phatcode.net/res/262/files/dpmi09.html)
requires virtual interrupt state services for reliable state queries and
restoration. It warns that native PM POPF may leave interrupts disabled.

Repository comparison: `pm_flags_insn`, `arm_flags_image`,
`flags_restored`, and `shadow_step_plant` implement the Windows-style
repair and virtual shadow. Unrestricted PVI would bypass both, even if
VIF/VIP transport were complete. Retain IOPL 0 and physical IF 1.

Implement only a guarded PVI window after a trapped CLI has armed a saved
flags image: virtual IF clear, no pending PIC/mouse work, no network
upcalls, shadow, stepping, return-tracker, watchpoint or IF recovery.
Set VIP throughout that window, so STI always enters the existing
emulator before enabling IF. The window contains only the bounded CLI/STI
run proved above; it ends before flags restoration. A loaded saved TF
reports POPF through the existing owned debug trap with PVI off. Redundant
CLI can execute natively; the first CLI, IF-enabled execution and IF
restoration retain the monitor.
The existing CPUID gate and per-program disable-VME setting gate this
window too. No new launch ABI or persistent setting is needed.

The armed image must belong to the current client and record depth. A
resident unprefixed CLI/STI run at the returned PC is required, avoiding
CR4 serialization overhead on ordinary saved-flags regions. The check
uses the existing resident-only fetch, refusing missing, supervisor-only
or borrowed mappings. It introduces no guest page resolution in the
IRQ-off return interval, reads at most 128 bytes and refuses IP wrap.

Follow-up review: Intel SDM 23.4 leaves native PM PUSHFD unchanged, so its
saved image can contain VIF/VIP. The saved-flags proof must ignore exactly
those two transport bits in its full-width equality, preserving the image
and all existing status, AC/ID, TF, IOPL, NT, RF and VM checks. The low-word
candidate check and code/site proof remain unchanged. This also applies to
cached sites and a PUSHFD stepped immediately after POPFD.

The review also demonstrated that native CLI can conceal a stack pop and
re-expansion between monitor entries. Restrict PVI to unlocated/register
owners: reject the window if **any** armed image is an unpopped stack image,
including an enclosing image at another depth. `armed_observe` cannot change
an unlocated or already-popped token; those tokens already retire at the
next arm/owned restore, regardless of ESP. This preserves its ownership
proof without scanning arbitrary guest control flow or introducing a new
single-step/breakpoint owner. The first CLI and every CLI with a live stack
image retain all software boundary observations. The next-PC redundant-CLI
check is superseded by the bounded run proof: later instructions must be
redundant CLI until the terminal guarded STI.
These restrictions further narrow the experiment; no game benefit is
claimed. The Intel and Microsoft sources above establish the instruction
and repair rules; this conservative eligibility policy is our inference.
On a task switch, install the V86 redirection bitmap only for a live VME
context. Opted-out, native, firmware and PVI contexts get the denied bitmap;
CR4.VME/PVI remain mutually exclusive.

This is deliberately limited acceleration. It does not eliminate the
ordinary CLI/STI pair's two exits, and it must not be presented as a
Warcraft frame-rate improvement. A broader PM native policy needs a lead
decision about saved-flags repair and interrupt ordering.

## Baseline and measurement limits

The img20 Warcraft session is `vm=1 gen=22846`, starting at log line 4060.
Ten nonoverlapping `vm_perf_*` windows cover 50,003 ms. PM flags account
for 946,766 exits and 5,040,372 us (5.324 us/exit). Of those, 936,013
retire on the entry fast path (98.86%). The windows contain 1,687,490 GP
exits. PM flags are 56.10% of that GP count. Summed guest time is
9,667,618 us and monitor time is 25,660,116 us; these are recorded activity
windows, not a fixed gameplay benchmark.

The log has no PM opcode split or native instruction trace. It cannot
tell how many CLIs were redundant inside a saved-flags region, or what
the guarded PVI reduction would be. The only defensible reduction bound
from these old records is zero through 946,766 exits; even the upper end
is unattainable for this guarded mechanism. Do not subtract all PM flags
exits, halve them assuming pairs, or equate PVI returns with avoided exits.
New per-window CLI/STI/IF-clear counters and PVI return/GP counters make
the next trial diagnosable; exact avoided native CLI counts still require
an instruction trace. Host instruction-model reductions are separate
from hardware measurements.

## Processor and emulator qualification

Intel's archived [Mobile Pentium III/III-M update 245306-024](https://datasheets.chipdb.org/Intel/x86/PentiumIII/SpecUpdate/24530624.pdf)
contains no PVI/VIF-specific erratum. Its K60 covers VM86 double-fault
state, not this PM fast path. This revision is not exhaustive stepping
qualification. No descriptor layout, hardware task switch or memory
mapping policy changes accompany PVI.

Upstream [QEMU 10.1 CPU feature masks](https://github.com/qemu/qemu/blob/v10.1.0/target/i386/cpu.c)
list CPUID_VME among features missing from TCG. The repository's
`qemu-t23` profile uses TCG. Its acceptance run can qualify the opt-out
path, not native PVI. Native qualification needs a suitable KVM backend
or the reference hardware; forcing a feature bit is not execution evidence.

## Host evidence

The second follow-up's focused fixture completes 903,488 functional checks.
Its restore-successor regression covers 264 combinations: PM16/PM32,
software/default CPU policy, CLI/NOP successors, all valid legacy prefixes,
and MOV/POP SS debug shadows. It checks final virtual IF, production IRQ
delivery, owner retirement and no client #DB. Replacing only eligibility
with the pre-0018 implementation reproduces `vif=1 irq=1` after native CLI
and fails the expected IF/IRQ equivalence assertion. Run-proof tests cover
the 128-byte budget, prefixes/restore/SS/branch rejection, a terminal STI
on missing/borrowed/supervisor-only mappings, zero page allocations and
code-limit/PM16-wrap refusal. The 64-redundant-CLI synthetic run is proved
before execution and still models 66-to-2 exits in both widths. These are
CPU instruction models, not native-PVI execution. LeakSanitizer blocks
shutdown under the sandbox; leak detection remains enabled.

The final broad DOS run completes 175,166,289 functional checks (maximum
record 237 bytes), with no behavioral assertion failure. Thirteen of 24
groups complete; eleven are blocked at LeakSanitizer shutdown, including
the architecture subprocesses. All 63 kernel units compile using the
canonical i686 flags and 4 KiB frame limit. ABI fallback completes 3,668
checks, then encounters the same LeakSanitizer restriction; m32 execution
is unavailable (probe status -31). API regeneration succeeds. Exact
commands and current logs are in the report.

Earlier follow-up evidence, before the bounded-run change:

The broad DOS host run completes 174,413,138 functional checks. The final
focused PVI fixture completes 150,407 checks, covering the P1 consecutive
PM32 POPFD/PUSHFD/cached-CLI sequence, all VIF/VIP image combinations,
unobserved stack contraction/re-expansion, nested restore and pending-IRQ
recovery. Restoring the inherited image proof or removing only the new
stack-owner guard makes the respective regression fail.

Live-PVI tests execute production PM IRQ entry/return and default V86 IRQ
reflection, exception entry/far return, translation 0300h/0301h/0302h, raw
switches, callbacks, nested-client entry/termination, and PVI/VME/opt-out/
native/firmware task switches. They verify imported/restored IF and fresh
VIP, including poisoned suspended VIP and software state disagreeing with
CPU VIF. Removing either PM import or record export makes these path tests
fail. Native/firmware workers are unowned host fixtures, not actual firmware
execution. Both PM widths are covered.

A synthetic register-image sequence of 64 redundant CLIs retains the
modeled 66-to-2 flags-exit reduction in each width. This is not game timing
or native PVI execution. All 63 checked kernel units and DOS Box compile
for i686. API regeneration succeeds. No ABI records, fields or constants
were added; the existing ABI fallback completes 3,668 contract checks.

The broad runner completes 13/24 groups. Eleven groups, the focused run,
ABI fallback and architecture processes are blocked at LeakSanitizer's
sandbox ptrace restriction after functional assertions. Leak detection was
not disabled. Exact commands, results, regression evidence, lead-only QEMU
instructions, policy decisions and outstanding native qualification are in
`build/codex/fx-t20-dospm-report.md`.
