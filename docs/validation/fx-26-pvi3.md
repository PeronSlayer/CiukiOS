# fx-26-pvi3: protected-mode PVI and saved FLAGS repair

Research started after `date -Is` returned `2026-11-05T23:37:24+01:00`.
Scope: item pvi3 of `docs/directives/fx-dos26.md`, read in full, and the
fx-t20-dospm/fx-t24-pvi2 review findings recorded in their validation files.
The supplied directive has 31 lines and no appended amendments or lead notes.

## Primary sources and repository comparison

- Intel [SDM Vol. 3B, revision 090, §23.4](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf):
  PVI applies at CPL3 with IOPL below 3. CLI changes VIF; STI changes VIF
  unless VIP requests a fault. PUSHF, POPF, IRET and INT retain protected-mode
  semantics. Setting both VIF and VIP is not a permissible return policy.
  The web search exposes the relevant section, but opening this PDF timed
  out; the archived Intel manual below independently confirms it.
- Intel [archived system programming manual, §15.4](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366821.pdf#page=579)
  confirms the same PVI rules. Its [§5.8.3](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366821.pdf#page=189)
  explains MOV/POP SS suppression of debug exceptions through the following
  instruction. Intel's [instruction reference](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf)
  supplies POPF/PUSHF/STI instruction semantics. Native PM POPF cannot load
  VIF, VIP or unprivileged IF. Native PUSHFD can expose VIF/VIP, whereas
  PUSHFW has no bits at those positions.
- Microsoft's [Windows 95 interrupt-flag account](https://devblogs.microsoft.com/oldnewthing/20160411-00/?p=93281/)
  describes the compatibility repair: a **trapped CLI** finds the saved FLAGS
  image and plants TF. POPF loads TF, allowing a later debug trap to repair
  virtual IF. The account does not establish an unrestricted PVI policy.
- The original [DPMI 0.9 specification, §2.3 and §17](https://www.phatcode.net/res/262/files/dpmi09.html)
  explicitly warns that PUSHF/CLI/POPF can leave interrupts disabled and
  provides AX=0900h/0901h/0902h for managing virtual interrupt state. This
  weaker DPMI guarantee does not replace CiukiOS's existing Windows-style
  compatibility repair.
- The owner's read-only Windows 98 Resource Kit, `wrkc25_5.htm`, lines
  85–93, describes preemptible DOS VMs with VxD-mediated hardware access.
  It does not specify a PM saved-FLAGS/PVI implementation. This investigation
  concerns Windows 95/98 DOS sessions, not Windows NT NTVDM.

`dosvm_vme.inc:pvi_eligible` deliberately retains the first CLI trap and
admits only a proved CLI/NOP run ending in a trapping STI. In
`dpmi_dispatch.c`, `pm_flags_insn` calls `arm_flags_image` at that first CLI;
`flags_restored` later consumes its owner and restores virtual IF. Existing
image matching deliberately ignores VIF/VIP, because those transport bits
can outlive the PVI window that produced them. Treating such a saved VIF
as authoritative would undo the previous review's correction.

## Decision before implementation

Preserve the existing compatibility and ownership guarantees while the
lead resolves the missing interception mechanism. Merely deleting the
`if_on`, ownership and run-proof guards cannot satisfy the directive's
saved-FLAGS requirement:

1. With unrestricted PVI, PUSHF/CLI/POPF can execute without any monitor
   entry. The CLI cannot plant TF, and POPF neither restores VIF nor traps.
   Importing CPU VIF at the next unrelated exit cannot recover the missed
   restore. A correct transport carries the resulting disabled state.
2. Even an already armed image is insufficient. POPF loads TF, then a
   native CLI can clear VIF before the delayed debug trap. Restoring IF
   unconditionally at that trap reverses program order. Keeping CPU VIF
   instead fails the otherwise identical POPF/NOP case. MOV/POP SS extends
   the interval and defeats a one-byte predecessor guess.
3. Native CLI also removes `armed_observe`'s stack-boundary observations.
   A stack image abandoned and subsequently covered by stack re-expansion
   can be mistaken for an enclosing owner, precisely the earlier review's
   ownership failure.

These are implementation deductions from the instruction rules and the
repository's repair algorithm. They do not assert that transparent repair
is impossible with instrumentation. It needs a separate mechanism that
observes saves/restores before they retire (including aliases, self-modifying
code, prefixes, branches, SS paths and debug-register ownership), or an
explicitly different compatibility contract for selected programs. No
unqualified native-PVI kernel policy is introduced pending that decision.

Host evidence, the img25 model, the transport audit and the unresolved
acceptance items will be recorded in `build/codex/fx-26-pvi3-report.md`.

Independent of that decision, extend the production saved-FLAGS successor
regression to same-ring IRET/IRETD. This closes the explicit gap in the
lead's `fx-t24-pvi2-review-1205.md`, read in the lead checkout along with
the fx-t20-dospm reviews 2334, 0018 and 0103. The new CPU model must retain
VIF/VIP across IRET; the existing generic fixture's `pm_iret` helper clears
them and is unsuitable for proving a live-PVI return. No kernel policy or
public header needs to change for this test coverage.

## CPU-model evidence and scope of the delivered change

The kernel policy remains guarded; unrestricted PVI is **not implemented**.
The expanded production regression adds IRET/IRETD to the existing POPF
successor matrix: PM16/PM32, software/default policy, CLI/NOP, ten valid
prefixes plus no prefix, MOV/POP SS or no SS, 528 scenarios in total. The
new `dospm_iret` oracle retains IF/VIF/VIP at CPL3/IOPL0 and models a valid
same-ring return. `CIUKI_VM_DOSPM=iret-successors` selects the 264 new cases.

A separate session-only probe, using production stack access, trap dispatch,
VIF import, repair and PIC delivery, bypasses only the eligibility gate with
VIP clear. It confirms four missing-arm cases (POPF/IRET, PM16/PM32): the
software policy arms and restores IF, whereas the full-native model has no
owner, no restore and no subsequent IRQ delivery. Another 24 cases retain
the first trapped CLI's owner and let POPF/IRET retire inside a native
window. CPU VIF is zero for both NOP and CLI successors; the existing repair
enables IF after either, incorrectly undoing all twelve CLI successors.
MOV/POP SS variants reproduce the same ordering failure. These are CPU
instruction models, not native processor measurements. The probe completes
99,004 functional checks, then encounters the sandbox's LeakSanitizer
shutdown restriction. An explicit transparent-equivalence assertion fails
on the first missing-arm case before sanitizer shutdown.

The inherited guarded kernel passes the new regression. No old-code-failing
acceleration regression or runtime performance improvement is claimed.
The unresolved question is the compatibility/interception contract, not
authorization to remove the existing safeguards. The source policy is not
widened while that question is pending.

## img25 generation 5602 model

Only machine-readable `CIUKI_TEST` records are counted. PVI is enabled zero
times in all four recorded windows, with exact outcome sums.

| Window | `pm_flags` exits | Cost, µs | CLI / STI | `armed` |
| --- | ---: | ---: | ---: | ---: |
| 2 | 12,300 | 280,652 | 2,200 / 10,100 | 341 |
| 3 | 57,417 | 1,337,741 | 18,631 / 38,787 | 193 |
| 4 | 3,408 | 80,388 | 709 / 2,698 | 117 |
| 5 | 19,000 | 445,321 | 5,140 / 13,860 | 1,411 |

Window 5 has a no-replacement upper bound of 19,000 exits / 445.321 ms
(8.906% of a nominal five-second interval). It is not an achieved reduction.
For a compatible implementation, subtract the actual cost of required
save/restore intercepts, VIP faults and monitored fallback paths. Return
eligibility/refusal counts do not count guest instructions avoided. PM
PUSHF/POPF already execute natively; their later planted-TF trap is a `db`
exit. Real-mode `rm_pushf`/`rm_popf` costs cannot be claimed as PM PVI savings.
The recorded CLI+STI and cause totals in windows 3/4 differ by one; their
independently accumulated counters are preserved as recorded. This worktree
removes zero runtime exits.

## Integration and next trial

The report audits current VIF transport through PM IRQ/default reflection,
exceptions, translations 0300h–0302h, callbacks, raw switches, nested clients,
mouse dispatch and task switches. The existing guarded-path tests execute
those round trips with stale-state poisoning and fresh pending-state export.
That coverage does not qualify unrestricted IF-enabled/ownerless PVI.

A full policy needs a reviewed save/restore interception design that preserves
ordering and ownership, or an explicitly different native-DPMI compatibility
contract for opted-in programs. PM16 FLAGS cannot supply saved VIF at all.
PM32 transport bits must not be mistaken for an owned restore. Native PM
STI's virtual-shadow behavior also needs an explicit contract; the prior VME
decision does not silently change the PM one.

For these sources the next trial must still identify
`pvi_policy=guarded-cli-nop-run`, preserve launch/generation association, and
capture matching `vm_perf_pvi`, `vm_perf_pm_flags` and `vm_perf_cost`
(`pm_flags` and `db`) windows. Outcome sums and per-program opt-out
(`reason=config`, zero enabled returns) must hold. A later full-policy image
must use a distinct policy identifier and demonstrate repair ownership,
pending-VIP faults, no premature IRQ in a new CLI region and no leaked TF.

## Host verification

All host tests ran sequentially with `nice -n 19`, without overriding leak
detection. Both baseline and final `bash scripts/test/host_kernel_tests.sh
--dosvm` runs report 24 groups with 11 failures at LeakSanitizer shutdown
under the sandbox's ptrace restriction. The final main fixture completes
184,086,929 functional checks, including the new matrix, without a
functional assertion or ASan/UBSan violation. The focused
`CIUKI_VM_DOSPM=iret-successors build/host/dosvm_test` run completes 762,064
checks, then exits 1 at the same LeakSanitizer restriction. These results
do not constitute a green host suite.

`dosvm.c`, `dpmi_dispatch.c`, `dpmi_switch.c` and `dpmi.c` compile for i686
with the canonical kernel flags and 4 KiB frame limit. Kernel code remains
unchanged. No ABI/SDK headers or vendored code changed. `git diff --check`
passes. Exact commands, logs, the CPU-model red assertion and decisions
still needed are in `build/codex/fx-26-pvi3-report.md`.
