# Guarded PVI eligibility diagnostics

Research checked on 2026-11-05 after running `date -Is`. Scope: `pvi2` in
`docs/directives/fx-t23-img23.md`, including the lead's fx-t20-dospm reviews
2334, 0018 and 0103. The supplied directive has no appended amendments.

## Sources and implementation decision

Intel [SDM 3B §23.4](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf#page=438)
specifies CPL3 PVI, CLI/VIF, VIP/STI faults and unchanged PM flags-restore
semantics. [§20.3.1.4](https://cdrdv2-public.intel.com/874250/253669-090-sdm-vol-3b.pdf#page=157)
explains the delayed POPF/TF trap and SS-load debug shadow. Intel's
[NOP reference](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf#page=165)
defines unprefixed 90h as changing only EIP; its
[POPF](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf#page=396)
and [STI](https://www.intel.com/content/dam/www/public/us/en/documents/manuals/64-ia-32-architectures-software-developer-vol-2b-manual.pdf#page=647)
entries retain the privileged-IF and interrupt-shadow constraints.

Microsoft's [Windows 95 interrupt-flag account](https://devblogs.microsoft.com/oldnewthing/20160411-00/?p=93281)
describes saved-flags repair at trapped CLI. [DPMI 0.9 §2.3 and §17](https://www.phatcode.net/res/262/files/dpmi09.html)
specifies virtual interrupt services rather than relying on native POPF.
The read-only Windows 98 Resource Kit `wrkc25_5.htm`, “MS-DOS-based
Applications”, describes preemptible DOS VMs and VxD hardware mediation.
It does not specify a PVI policy. This concerns Win9x, not NT NTVDM.

Repository comparison: `pvi_eligible` previously required an armed flags
image and an uninterrupted CLI-byte run ending in STI. `pm_flags_insn`
already establishes `if_traced` at every trapped CLI, including a plain
CLI without a saved image. `arch_pvi_install(true)` already sets CR4 bit 1
when the CPUID gate permits it; the boot `pvi=off` describes boot state.

Widen only the bounded run proof: allow unprefixed NOP between CLI and
STI, and allow zero armed owners after a monitored CLI establishes IF
clear. Require at least one remaining CLI before the terminal STI. Keep
all recovery, stepping, pending-work and ownership guards; in particular,
reject every unpopped stack image, even at another depth. Reject all
prefixes, flags restores, SS loads, memory operations and branches. The
accepted instructions cannot load TF, change ESP, write code or change
control flow. Every entry closes PVI and the next return reproves the
remaining run. This is a conservative implementation inference, not a
claim about Windows CR4 policy. No first-CLI repair is bypassed.

## Evidence and limits

The supplied img23 log has aggregate counters, not guest
instruction bytes or eligibility reasons. The actual refusing rule cannot
be reconstructed from it. New reason records must supply that evidence
on the next hardware trial; no game-specific policy or guessed trace is
justified by these aggregates. Host replay evidence and exact commands
are recorded in `build/codex/fx-t24-pvi2-report.md`.

The directive misidentifies `gen=57754`: the corresponding launch at line
3556 of `t23-img23b-BOOT.LOG` is Duke Nukem 3D. Warcraft II is launched at
line 6601 and uses `gen=62081`. Its second window has 37,429 CLI, 48,198 STI
and 13,866 IF-clear CLI observations. Use that window for the synthetic
Warcraft-like replay; retain the directive's numbers as a different
session, not Warcraft evidence.

## Counter contract

`vm_perf_pvi` and the serial `[dosvm] pvi` rows share `vm`, `gen` and the
nonoverlapping five-second window `n` with `vm_perf_pm_flags`. The summary
has `checks` and `enabled`; subsequent rows give each nonzero `reason` and
`refused` count. Zero reasons are omitted. These count **PM return
decisions**, including disabled configurations, not guest CLIs or exits
avoided. Modulo 32-bit arithmetic, `checks = enabled + sum(refused)`.

The first failing guard wins, in this order:

| Reason | Refusal |
| --- | --- |
| `config` | CPUID lacks VME/PVI, or the per-program opt-out is set |
| `state` | Wrong frame, inactive DPMI, CPL, physical flags or invalid code segment |
| `if_on` | Virtual IF is already enabled |
| `pending` | PIC/mouse work or network attachment |
| `recovery` | No traced CLI, TF, shadow, recovery step, return tracking or watchpoints |
| `ownership` | Unpopped stack image anywhere, or no current client/depth owner among existing images |
| `prefix` | Any legacy prefix in the proposed run, including LOCK |
| `nonresident` | Missing, borrowed or supervisor-only code mapping |
| `no_sti` | An unsupported instruction before the terminal STI, including branches and memory operations |
| `ss_load` | POP SS, MOV SS or LSS |
| `restore` | POPF/POPFD or IRET/IRETD |
| `length` | 128-byte budget, code limit, PM16 IP wrap or linear-address wrap |
| `no_cli` | Terminal STI reached with no remaining CLI to accelerate |

The byte proof stops at the first unsupported instruction. It neither
decodes arbitrary code nor reads ahead past that blocker. A prefixed
restore is classified as `prefix`, and earlier state/ownership guards
can hide a later opcode blocker. Thus counters identify the controlling
rule rather than counting every possible defect in one proposed run.

## Host model and next hardware evidence

The recorded synthetic trace in `tests/host/dosvm_pvi2_test.inc` matches
Warcraft window 2's aggregate CLI/STI/IF-clear totals. It deliberately puts
every IF-clear CLI in a safe ownerless CLI/NOP/STI region. Software flags
exits are 85,627; the eligible model removes 13,866, leaving 71,761
(16.1935%). This is a constructed upper bound for the window, not the
game's instruction order, native PVI timing or a frame-rate prediction.

The next trial must retain the launch-to-generation mapping and show:

- `[cpu] ... cpuid_vme_pvi=1 ... pvi_policy=guarded-cli-nop-run`; boot
  `pvi=off` is expected before a PM client exists.
- Warcraft `vm_perf_pvi` summary and all nonzero reason rows alongside the
  same `vm_perf_pm_flags` windows. Check the outcome sum and identify the
  dominant blocking rule before proposing another widening.
- Nonzero `pvi_returns`/`enabled` and `pvi_gp` if a proved run occurs.
  These demonstrate policy engagement, not the number of native CLIs.
- The per-program opt-out producing `reason=config` and zero PVI returns,
  with correct IRQ/IF behavior under both settings.

Host tests cover actual production trap paths with a modeled CPU. The
plain-image-free IRQ test raises IRQ0 at each CLI/NOP/STI boundary in both
widths and policies, verifying recovery fallback and delivery only after
STI's successor. Earlier POPF successor, ownership and transport
regressions remain in the full DOSPM run. LeakSanitizer's sandbox shutdown
restriction is reported separately from functional assertions.
