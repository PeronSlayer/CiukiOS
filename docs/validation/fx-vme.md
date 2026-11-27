# DOS Virtual-8086 Mode Extensions

Research checked on 2026-11-04, after running `date`. This work extends the
uncommitted fx-t23-perfdos implementation. Host evidence is recorded in
`build/codex/fx-vme-report.md`; no image or guest execution is claimed here.

## Architectural contract

Intel [SDM Vol. 3B, revision 090](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf),
23.3.2–23.4, specifies VIF/VIP and the six software interrupt methods.
Methods 1/2 use VME=0 and respectively IOPL=3/<3. With VME=1, a set
redirection bit selects method 4/3 (IDT/#GP); a clear bit selects method
5/6 (IVT), respectively at IOPL=3/<3. CiukiOS needs methods 3 and 6,
with physical IF=1 and physical IOPL=0. The 32-byte redirection bitmap
immediately precedes the I/O bitmap, within the TSS limit. VIP is written
by the monitor. STI with VIP set faults before enabling VIF. The monitor
must retain virtual IRQ eligibility and instruction-shadow rules.

The [Intel instruction reference, Vol. 2A](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf),
IRET, explicitly faults at virtual-8086 IOPL<3, regardless of VME. Thus
the directive's proposed nontrapping IRET is not an Intel facility.
Existing IRET-based IRQ completion, DOS file returns and DPMI trampolines
must remain on the monitor path. INT3/INTO also retain exception delivery.

[Intel Vol. 2B](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf),
POPF/PUSHF/STI, distinguishes 16-bit PUSHF/POPF from PUSHFD/POPFD, which
still fault at virtual-8086 IOPL<3. Native PUSHF forces the stored IOPL
to 3. Native POPF ignores IOPL writes and faults if the input TF is set,
or if input IF and live VIP are both set. NT can change. PVI affects
protected-mode CLI/STI, without giving POPFD virtual-IF restoration.
Keep PVI disabled and retain the protected-mode flags-image proof.

The original compatibility issue was that the current software
monitor preserves guest-written IOPL/NT (including processor-detection
sequences). Unrestricted VME cannot preserve that contract: its native
PUSHF and INT images force IOPL=3, and a native POPF cannot observe guest
IOPL writes. Checking the initial flags alone cannot prove compatibility
of a later POPF/PUSHF sequence. No host trace should hide this difference
by masking IOPL/NT. A trace using ordinary saved/restored IOPL=3 images can
still establish equivalence within that stated domain. The lead amendment
in `docs/directives/fx-vme.md` resolves this: VME-capable sessions default
to native flags semantics; a persisted per-program Advanced compatibility
checkbox selects the legacy software path. Native PUSHF/INT images report
IOPL=3 and POPF ignores IOPL writes. This is the approved CiukiOS policy;
the Windows sources below do not independently prove universal enablement.
IRET and 32-bit flags instructions continue to enter the monitor.

The existing CREATE launch words are all allocated to memory, network and
joystick inputs. The new `cpu_flags` word uses the unused offset 128 inside
the existing 136-byte command; old zero-filled callers retain default-on
policy. Unknown bits are rejected. The private program record advances to
DFP5, migrating DFP1–DFP4 with the compatibility checkbox cleared. Advanced
Cancel and the enclosing sheet Cancel retain the stored settings. The
selection applies when the next session is created.

An additional optimized properties run exposed a pre-existing PIF importer
copy of the entire uninitialized local command buffer, including bytes past
the string terminator. The unchanged HEAD contains the same full-buffer
copy. [WG14 N1570](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n1570.pdf),
7.21.6.5, specifies `snprintf` termination, without clearing the remaining
buffer. Zero-initialize that local buffer so DFP5/PIF round trips remain
deterministic at both optimization levels; retain the existing bytewise
regression checks.

## Windows 95/98 sources

The read-only Windows 98 Resource Kit `wrkc25_5.htm`, “MS-DOS-based
Applications”, describes separate preemptive DOS VMs and regulated VxD
device access. `wrkc25_3.htm` describes game settings and monitored video
access. Searching the extracted book for VME and virtual mode extensions
finds no register-level account of CR4.VME or the TSS bitmap; it does not
prove that every Windows 95/98 session enabled VME.

Microsoft's [Raymond Chen account of Windows 95 interrupt policy](https://devblogs.microsoft.com/oldnewthing/20151204-00/?p=92281/)
describes a compatibility exception for V86 CLI that suppresses
multitasking, unlike protected-mode virtual IF. This is not NTVDM and
does not establish a universal Win9x VME policy. CiukiOS retains its
existing scheduler, virtual devices and physical interrupt policy;
there is no evidence here authorizing a scheduler change.

## Processor errata

Intel's [Pentium II specification update 243337-043](https://ftp.infania.net/pub/Windows%20Drivers/Intel/cpu/24333743.pdf)
and [Pentium III specification update 244453-055](https://pcrebuilding.altervista.org/9/download/56b4ac5371a7f_244453-055_Intel_Pentium_III_Specification_Update.pdf)
were checked as primary Intel publications hosted by archives. Neither
contains a VME/VIF-specific erratum. Related VM86 faults still matter:
PII A83 / PIII E69 lose the saved VM bit on double-fault task entry;
PII A88 / PIII E74 clear high ESP bits on a faulting VM86 IRET. Neither is solved
by setting VME, and neither justifies adding a fatal path or assuming
double-fault recovery is safe. PIII E67 / PII A81 concern TR/LDTR
descriptor access across page boundaries or faults; this change uses
the existing resident GDT/TSS rather than hardware task switching.
These reviewed revisions are not an exhaustive qualification of every
processor stepping or later specification update.

## QEMU limitations

Upstream [QEMU 9.2 CPU feature mask](https://github.com/qemu/qemu/blob/v9.2.0/target/i386/cpu.c)
and [QEMU 10.1 CPU feature mask](https://github.com/qemu/qemu/blob/v10.1.0/target/i386/cpu.c)
list CPUID_VME as missing from TCG. The Pentium III model includes the
feature before accelerator filtering. Forcing `+vme` under TCG cannot
turn missing instruction support into evidence. A real VME run requires
a KVM host/backend exposing the feature and supporting VM86 execution,
or physical hardware; ordinary qemu-t23 TCG remains fallback evidence.
The lead command and required serial records are in the implementation
report. No QEMU process was started by the implementer.

## Implemented transport and current policy

The TSS layout now contains the redirection map at offset 104 and the
I/O map at offset 136. A VM owns its map; task switches install the
incoming map with CR4.VME policy. Native tasks and firmware use VME=0.
Boot initializes CR4.VME after installing the default-deny TSS if CPUID
reports the feature, and logs `dos_policy=native-default` alongside the CPU
state. PVI stays off.

All production software-IF consumers use `v86_vif` / `v86_set_vif`.
At a native V86 exit, the CPU's saved VIF is imported before physical
IRQ dispatch and before fast-path eligibility checks. During monitor
execution that accessor is authoritative; suspended contexts store IF
in their saved EFLAGS.VIF, replacing separate saved-IF booleans in
DPMI, mouse, network and unified-file callback records. Return exports
the current IF and refreshes pending work from eligible PIC requests and mouse
callbacks. Native IF-clear execution also sets VIP as an interrupt-window
obligation so an IF-enable instruction cannot bypass the software shadow. Stale saved VIP never re-queues an interrupt. PM CPU frames
hide VIF/VIP while PVI is off, preserving native PM PUSHFD behavior.

The existing STI instruction shadow and IRET completion paths remain.
The host tests cover pending STI/POPF, IRQ completion, exceptions/timer
entry, two VM maps, PM16/PM32 reflection, callbacks/raw switches and
mouse returns. The 192-event trace compares complete flags and stack
images within the ordinary IOPL=3 save/restore domain. A separate test
exposes the IOPL=0 versus native-PUSHF=3 counterexample instead of
masking it. These are instruction-model tests, not native VME execution.

The lead amendment selects native flags semantics by default when CPUID
reports VME. Session creation initializes that policy before guest boot.
The Program > Advanced checkbox “Compatibility: disable CPU virtual-8086
extensions” defaults off and is saved atomically with the other program
properties in DFP5. Loading DFP1–DFP4 clears the new option. CREATE accepts
only `CIUKI_DOSVM_CPU_DISABLE_VME` in `cpu_flags` at offset 128; the overall
ABI remains 136 bytes. The client validates the bit and passes it to
`dosvm_config.disable_vme`. It selects software flags and execution for the
entire next session; running-session operations reject the CREATE input.
Host tests exercise both CPU-capability states with both settings, all
IOPL/NT/IF inputs, trapped PUSHFD, default-on task switching, profile
migration and nested Cancel/OK. Native acceleration still requires guest
and hardware qualification by the lead.

During native-policy execution, virtual IF set, TF, virtual NT and an
attached network upcall service retain the software path; network
callback readiness has no exported VIP predicate. No scheduling, PIT,
IRQ deadline, memory-limit or display-ownership policy changes are made.
VME is confined to V86; the predominantly protected-mode Warcraft exit
costs identified by perfdos still need the existing PM fast paths.

`control_fast` adds `vme_returns`, `vme_if_min` and `vme_vip_gp` window
counters. VIF state changes between native returns/exits give only a
lower bound on avoided exits: a complete CLI/STI pair can leave no
observable change. `vme_vip_gp` counts GP entries carrying VIP, including the interrupt-window
guard and I/O exits, rather than claiming every such exit is an IF instruction.
Under the guarded policy native IF-enable transitions do not retire, so
`vme_if_min` normally remains zero; enabled returns are not avoided-exit counts.
Exact native instruction counts require a different observation method.

## Review corrections and interrupt ordering

Follow-up checked after `date` returned 2026-11-04T16:06:29+01:00.
The reviewed perfdos baseline is commit `dc77951a1`: restore its shared
`dpmi_frame_check` return guard and its complete PM16/CS.D=1 regression file
before adding VME return handling. Retired services must reach the ordinary
fault tail once, including mouse-wheel consumption.

[Intel STI, Vol. 2B, page 4-645](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf#page=647)
specifies an interrupt delay only when physical IF was clear. Physical IF
stays set in CiukiOS V86 sessions. Reconstructing a native STI shadow from
VIF changes or the preceding code byte cannot prove which instructions
executed (including branches and CLI/STI pairs between exits). Therefore
return to native execution only with virtual IF clear and VIP set as an
interrupt-window guard, even when no device request exists. STI and POPF
enabling IF then fault before retirement; use the existing software
shadow and delivery logic. While virtual IF is set, keep CR4.VME clear.
Native flags-image policy and the default-on/per-program-off selection
remain in effect. This limits acceleration: native STI and IF-enabled
regions require a different approved ordering contract or execution
mechanism. The report must make this limitation explicit for lead review.

[Intel SDM 23.3.2](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf#page=434)
also specifies a general pre-instruction GP for VIF=VIP=1. Never install
that combination with VME live. Mouse-only work must request a boundary
step too, including work observed in the final IRQ-off return interval,
so a callback deferred by STI is delivered after its successor. The
host instruction oracle must include the general GP rule.

## Follow-up host evidence

Report updated after `date -Is` returned 2026-11-04T16:25:51+01:00.
The canonical DOS host run completes 170,138,884 functional checks, then
reports 13/22 groups passing and nine blocked by LeakSanitizer's sandbox
ptrace restriction. The focused optimized perfdos/VME fixture passes
253,777 checks; the network continuation fixture passes 326,447 checks
with both session policies. Production TSS/CR4/scheduler and unified-file
critical-return fixtures pass in separate optimized builds. The ABI
fallback passes 3,647 contract checks before LeakSanitizer fails; all 23
changed kernel C units and DOS Box compile for i686, and the API reference
is regenerated. Exact commands, logs, sanitizer limits, lead-only native
execution instructions and remaining decisions are in the implementation
report. No guest or hardware result is claimed.

## beta-img19 integration, conflict round 2

Research rechecked after `date -Is` returned 2026-11-04T16:52:42+01:00,
before resolving the integration conflicts. Reopened Intel
[SDM 3B, sections 23.3–23.4](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf),
[STI/PUSHF/POPF](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf)
and [IRET](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2a-manual.pdf).
Compared them with `vme_return`, `fast_finish` and `pm_flags_insn`: retain
the guarded IF-enable path, common virtual-IF accessors, PVI off, trapped
IRET and the reviewed perfdos CS-limit guard. Expand the three existing
perfdos telemetry slots to six for VME, without duplicating the fast paths.

Read Resource Kit `wrkc25_5.htm` (MS-DOS-based Applications) and the games
paragraph in `wrkc25_3.htm` in place. Reopened Microsoft's
[time-slice scheduler specification](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
chapter 25, and Creative's
[DSP guide, D0h/D4h](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/SoundBlaster.pdf).
Keep the already integrated foreground/audio scheduling, PIT coalescing,
ADPCM pause/resume and keyboard-hold changes and every associated test.
These sources do not authorize replacing their policies during this merge.
The Resource Kit concerns Win9x VMs, not NTVDM, and supplies no universal
register-level VME enablement proof. Default native flags and the opt-out
remain the explicit lead policy above.

Reopened the cited Intel Pentium II/III updates and
[QEMU 10.1 CPU source](https://github.com/qemu/qemu/blob/v10.1.0/target/i386/cpu.c).
Keep the existing errata caveats and the distinction between host transport
models and native VME evidence; TCG lists VME as missing. The inherited
guarded-acceleration decision remains for lead review. This integration
introduces no new execution policy or hardware claim.

The integrated canonical DOS host run completes 173,953,819 functional
checks; 13/23 groups pass and 10 stop at the sandbox LeakSanitizer ptrace
restriction. The ABI section completes 3,668 contract checks before that
same restriction; API regeneration/check passes. Separate optimized
perfdos/VME, scheduling/PIT, keyboard and ADPCM selectors all exit 0.
The production scheduler replay records 200 modeled DSP IRQ entries with
maximum latency 816 us under its injected safe-point assumption. All 24
checked kernel C units compile with the canonical i686 flags and 4 KiB
frame limit, and V86 entry assembly succeeds. Exact commands, caveats and
the inherited guarded-VME decision are in
`build/codex/beta-img19-report.md`, conflict round 2. These results add no
native VME, hardware-latency or game-performance evidence.
