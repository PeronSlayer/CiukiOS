# fx-vme: Virtual-8086 Mode Extensions for DOS sessions (VME, CR4.VME)

- **Written:** 2026-11-04 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-vme`, branch `wt/fx-vme` from `wt/fx-t23-perfdos` (it builds on the perfdos fast paths).
- **Source:** owner's beta-img18 trial: Warcraft II and Duke Nukem 3D run slowly. `fx-t23-perfdos` (report in the worktree, `build/codex/fx-t23-perfdos-report.md`) shows Warcraft is monitor-bound on CLI/STI/PUSHF/POPF/INT exits and kept VME/PVI disabled because a complete integration needs a TSS interrupt-redirection bitmap and VIF/VIP transport. Lead decision: implement that complete integration now, behind CPU detection, as Windows 95/98 does on Pentium-class processors.

## Goal

On a CPU that reports CPUID.1:EDX[1] (VME), DOS sessions run with CR4.VME so that CLI/STI/PUSHF/POPF/INT n/IRET with IOPL<3 execute against VIF/VIP without a monitor exit, and software interrupts the session owns are redirected in V86 mode through the TSS redirection bitmap, without changing any observable DOS, DPMI or interrupt-delivery semantics. Without VME the current software-IF path stays exactly as it is.

## Implement

1. Research first and record in `docs/validation/fx-vme.md`: Intel SDM Vol. 3B ch. 20/§23 (VME, PVI, the six interrupt-handling methods, redirection bitmap), how the Windows 95/98 VMM uses VME (Resource Kit `build/rskt`, Microsoft documentation), known errata for Pentium II/III VME, and QEMU TCG VME support.
2. TSS: add the 32-byte interrupt-redirection bitmap directly below the I/O bitmap, per DOS VM, switched with the VM like the I/O bitmap; bits set only for vectors the monitor must see (hardware IRQ reflection, INT 21h services the VMM implements, DPMI/VCPI, INT 2Fh/31h hooks, breakpoints); all other INT n redirect in V86.
3. VIF/VIP transport: every path that saves, injects into or restores a V86 context (IRQ reflection, monitor exits, DPMI mode switches, VM switch, signals/exceptions) keeps the virtual interrupt flag in EFLAGS.VIF and pending delivery in EFLAGS.VIP, with the #GP on STI/POPF-with-VIP delivering the pending virtual interrupt. One source of truth for the virtual IF; the software path must use the same accessor.
4. Enable CR4.VME (and PVI only if the research shows it is needed and safe for the protected-mode DPMI side) at boot when CPUID reports it; a boot record `[cpu] vme=on|off pvi=on|off` and per-session counters in the existing `[dosvm] control_fast` window record (exits avoided).
5. No change to scheduler shares, PIT rates, IRQ deadlines, memory limits or display ownership.

## Host proof

Host tests of the redirection bitmap contents per VM, VIF/VIP save/restore across every transport path, pending-interrupt delivery on STI/POPF, equivalence of guest-visible flags between the VME and software paths on a recorded trace (Warcraft II/Duke3D-like CLI/STI/PUSHF/POPF/INT patterns), and i686 compilation. List the exact QEMU command the lead must run (a CPU model with VME) and the serial records the next hardware trial must show.

## Rules

Those of `launch-codex.sh`. Host tests only (`nice -n 19`). Report in `build/codex/fx-vme.md`.


## Lead amendment (2026-11-04 15:25): native flags behaviour

Decision on the report's "decision needed": CiukiOS follows Windows 95/98 on Pentium-class CPUs, which run DOS VMs with CR4.VME set. Guests see the native VME flags semantics (PUSHF images and redirected INT images report IOPL=3, POPF does not change IOPL), as they do under Windows 98; the legacy rule of preserving guest-written IOPL/NT applies only when VME is off. Enable VME by default for every DOS session when CPUID reports it, and add a per-program property (program Properties > Advanced, persisted with the program's other settings, default off) "Compatibility: disable CPU virtual-8086 extensions" that runs that session on the current software path. Native counts may be observational lower bounds. Keep IRET and 32-bit flags forms trapping as the SDM says. Add host regressions for the default-on and per-program-off paths and a boot record `[cpu] vme=on|off`.
