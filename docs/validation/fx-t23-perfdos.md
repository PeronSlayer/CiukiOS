# DOS monitor cost in the img18 T23 trial

Research checked 2026-11-04 for directive `fx-t23-img18`, item 3.

## Sources and implementation decisions

- Intel [SDM Vol. 3B, chapter 23](https://cdrdv2.intel.com/v1/dl/getContent/671427),
  sections 23.3.2, 23.3.3 and 23.4: CPUID.1:EDX[1] advertises VME/PVI.
  PVI changes CLI/STI only; PM PUSHF/POPF/IRET retain their ordinary
  privilege semantics. Enabling PVI would bypass the monitor's CLI-time
  flags-image ownership (`dpmi_dispatch.c`, `arm_flags_image`) while POPFD
  would still not restore VIF. Preserve software virtual IF and its pending
  interrupt, STI-shadow, nested flags-image and return tracking rules.
  Detect/report the capability separately from enabling it. VME also needs
  VIF/VIP transport and a TSS interrupt redirection bitmap before it is safe;
  the current TSS has only the I/O bitmap. Do not switch CR4 on speculatively.
- QEMU [v9.2.0 i386 CPU source](https://github.com/qemu/qemu/blob/v9.2.0/target/i386/cpu.c),
  `TCG_FEATURES`: VME is explicitly missing. Its Pentium III model alone is
  not proof of that feature. The software route must work with the CPUID
  capability both present (hardware) and absent (TCG).
- Microsoft, Windows 98 Resource Kit, chapter 25, local read-only
  `build/rskt/wrkc25_5.htm` (MS-DOS VMs and VxDs), `wrkc25_3.htm`
  (automatic foreground/background priorities, video memory and port
  monitoring): keep the V86/DPMI VM and regulated device ownership. This is
  the Win9x model, not NTVDM. Do not raise scheduling priority or coalesce
  guest PIT ticks merely to hide monitor cost or audio lateness.
- VESA [VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
  pages 15 and 53–55: VGA register/DAC availability is mode dependent.
  The linear full-screen presenter retains modeled VGA registers and
  translates palette state to the provider; granting all VGA ports would
  bypass that state. VGA full-screen ownership already grants the hardware
  ports, with the synthetic-retrace exception. Preserve these distinctions.
- FreeDOS [sysclk.c](https://github.com/FDOS/kernel/blob/master/kernel/sysclk.c)
  and [rdpcclk.asm](https://github.com/FDOS/kernel/blob/master/drivers/rdpcclk.asm):
  keep the existing monitor Get Time conversion, unchanged AL and high
  halves of CX/DX, and reflect calls when DOS/BIOS hooks or midnight require
  real-mode execution. Optimize the trap transport around this service,
  not its semantics.

The implementation retires eligible PM CLI/STI and unhooked INT 21h
AH=2Ch at trap entry, reusing the existing emulation and boundary functions.
Every pending IRQ, reschedule, debugger/flags restore, return checkpoint,
hook or transition obligation retains the ordinary tail. Host regressions
compare architectural state and exercise refusal/retired-tail cases; the
existing exit profiler measures the transport cost. No claim of game FPS
can be made from host replay.

Review follow-up (2026-11-04): Intel
[SDM Vol. 3A §§3.4.5, 4.3 and 16.1](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/25366821.pdf)
defines the code limit as inclusive and CS.D as the code's default width.
The entry return must run `dpmi_frame_check`, just as the ordinary tail
does; an invalid retired frame hands off through `fast_retired` for VM
fault containment without repeating its service or mouse-wheel consumption.
The regressions must install and assert CS.D=1 explicitly and exercise
EIP above 0xFFFF; DPMI client bitness alone leaves entry CS.D=0.

Duke's steady-state vector ranking also identifies the synthetic mouse
service: INT FEh AX=0003h at the INT 33h stub. For a default PM INT 33h
AX=0003h, answer through the same mouse model only while the real-mode
vector still names the immutable Ciuki BIOS mouse stub. Preserve PM and
real-mode hooks and consume the wheel counter exactly once. Upstream
CuteMouse's `third_party/ctmouse/doc/wheelapi.txt` specifies BL's buttons,
BH's accumulated wheel count, CX/DX position and the consume-on-query
rule. Microsoft's
[Mouse Programmer's Reference](https://www.bitsavers.org/pdf/microsoft/mouse/Microsoft_-_Microsoft_Mouse_Programmers_Reference_2nd_1991.pdf)
was identified online; PDF retrieval was denied/timed out. The shortcut
reuses the existing mouse handler. Explicit DPMI 0300h/0301h/0302h
calls retain their complete stack/translation semantics. The
[DPMI specification, interrupt handling](https://www.delorie.com/djgpp/doc/dpmi/ch4.4.html)
requires preserving installed real/protected-mode handlers; the guarded
shortcut is equivalent only for the monitor's own default handler.

## Host evidence

`nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm` completes
20 groups: 13 pass, seven exit at this sandbox's LeakSanitizer ptrace
restriction, which also occurs on the unchanged baseline. Leak detection
uses the repository's existing options without added overrides. After
the P1/P2 review corrections the canonical ASan/UBSan VM fixture passed
169,977,495 functional checks before that same leak-check failure. The
native cost-fixture build passes those checks with exit 0. Leak freedom is
not established here. The six changed C units also compile separately with
the canonical i686 kernel flags; no kernel image was built.

The new `dosvm_perfdos_test.inc` checks explicit CS.D=0/1 descriptors
(PM32 time, flags and mouse above EIP 0xFFFF), register/IF and
plain-CLI proof equivalence, flags-save refusal, hooks, wheel consumption,
midnight, debugger/return obligations and the retired-instruction IRQ
handoff. Separate limit cases compare independent VMs for both INT vectors,
inclusive limits, 16-bit wrap, 32-bit high offsets and VM containment.
Movement added after mouse-query retirement survives the fault tail.
The entry-time assertion failed on the original code; the new invalid
successor regression failed before adding `dpmi_frame_check`. The mouse
polling/PIT replay still delivers 559 IRQ0s per modeled second, with no
lost edges, in all six routing modes. `tests/host/cpu_vme_test.c` separately
covers CPUID capability present, absent/TCG and missing leaf 1.

The canonical host runner's `dosvm_exit_bench`, 20,000 iterations per case,
reports the following after the review correction. Its P-III primitive cost is not elapsed T23 time;
cache/TLB misses, ring transitions and uncounted instructions are excluded.

| Case | Original → changed host CPU ns | Original → changed P-III primitive cycles |
| --- | --- | --- |
| PM Get Time | 273 → 121 | 1627 → 636 |
| Eligible PM CLI | 74 → 85 | 598 → 316 |
| Eligible PM STI | 72 → 83 | 598 → 316 |
| Default PM mouse query | 957 → 288 | four → one monitor exits (not a primitive-cycle figure) |

The mandatory shared frame check adds about 470 host instructions per PM
entry return. The primitive model does not count these descriptor checks,
so its unchanged numbers cannot describe their cost. The final native
flags samples show no speed gain against the original baseline; time
polls and mouse queries still remove their principal transport costs.
Host timings come from different runs and are not hardware game results.

Hardware confirmation must match the integrated image hash and VM
generation. The new boot row names `cpuid_vme_pvi` and the software-IF
policy. Five-second `[dosvm] control_fast` rows count successful
`flags`, `time` and `mouse` entry returns; ordinary `vm_perf_cost`, phase,
share and audio cadence rows remain available for comparison. Flags-saving
regions, live plain-CLI proofs around INT calls and pending obligations
legitimately retain the ordinary path. Physical FPS, Duke's ordinary timer
tail/off-CPU cost and the logged long scheduler IRQ-off sections still
need integration/hardware evidence. Detailed commands and trial-log
quantification are in `build/codex/fx-t23-perfdos-report.md` in the task
worktree. No QEMU or hardware run was performed by the implementer.
