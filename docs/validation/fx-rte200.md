# fx-rte200: Borland CRT calibration overflow

Directive: `docs/directives/fx-rte200.md`. Host implementation and evidence;
the lead owns `acc-dos-jazz` and hardware acceptance.

## Research and implementation decision

- [Michael H. Thomsen's CRT analysis and patch](https://mtech.dk/thomsen/program/pasbug.php)
  publishes the original calibration: a BIOS-tick-counted loop returns a
  complemented DX:AX count, then `DIV CX` divides by 55 and stores AX as
  `DelayCnt`. Its binary signature is `F7 D0 F7 D2 B9 37 00 F7 F1`.
  A 16-bit quotient overflow causes #DE. The binary patch forces AX=FFFFh;
  the source fix instead widens both calibration and delay counters.
- [Klaus Hartnegg's patch documentation (preserved copy)](https://pedrowa.weba.sk/docs/Delphi/Pascal/Fixes%2520for%2520Pascal%2520%27Run%2520Time%2520Error%2520200%27/download.html)
  explains TPPATCH's conditional saturation: ordinary calibration on slower
  CPUs, maximum delay factor when the quotient would overflow. It warns
  that saturated delays run too fast on sufficiently fast CPUs. Its CRT
  library fix uses a wider counter instead. These are different remedies.
- [The TP/BP patch distribution notes](https://www.ipnet6.org/tppatch.html)
  distinguish executable patches from CRT source rebuilds and specifically
  note the protected-mode support of the second BP7 source patch.
- [FreeDOS's package repository](https://fd.lod.bz/repos/latest/html/en/devel/index.html)
  distributes Andreas Bauer's TPPATCH for this defect; it is an executable
  patching tool, not a FreeDOS kernel exception policy.
- [DOSBox's upstream performance documentation](https://www.dosbox.com/wiki/Performance)
  describes fixed cycles and CPU speed controls. Those controls are emulator
  settings, not evidence for changing CiukiOS's CPU or PIT speed. The
  [DOSBox community's Chasm report](https://www.dosbox.com/comp_list.php?showID=1891)
  records Runtime error 200 workarounds, including changing CPU core. Its
  different `DIV` signature must not expand this compatibility rule.
- [DPMI's exception handling specification](https://www.delorie.com/djgpp/doc/dpmi/ch4.5.html)
  distinguishes host-resolved exceptions from client exception handlers and
  default interrupt reflection. Keep the existing client handler and INT 0
  paths for unmatched #DE; the compatibility case resolves before them.

The installed Jazz JAZZ.EXE contains the published signature at file offset
33923h (the DIV is at 3392Ah). Its surrounding code is the original
`MOV AX,-28; CWD; CALL DelayLoop; NOT AX; NOT DX; MOV CX,55; DIV CX;
MOV [DelayCnt],AX`, including the BP7 protected-mode INT 31h setup after it.
JAZZ.EXE is an NE image (header at E3Eh): segment 9 begins at file offset
2FF00h, so this DIV's segment offset is exactly 3A2Ah, matching the recorded
fault 0227:3A2A. Its SHA-256 is
`b4468a872bcd9e57769276fa53e63b6b7356879e78e8fa87fffbbd365e688a70`.

Decision: resolve only hardware #DE on this 16-bit CRT sequence, in V86 and
16-bit protected-mode code. Check the fixed instruction bytes, the nearby
CALL/store encodings (their link-dependent operands vary), CX=55 and
DX>=55. Set only AX to FFFFh and advance IP by two to the existing store.
Leave DX, other registers and flags alone, as the saturating binary patch
does on its overflow branch. No code or disk patch, no CPU slowdown, no
PIT change. Log every use as `[dosvm] compat rte200 CS:IP` with VM identity.
This prevents startup failure; it does not promise accurate CRT Delay on
fast CPUs. Other DPMI divide errors retain their exception/INT 0 route;
V86 divide errors reflect through the guest's INT 0 vector.

## Twenty-title audit

Read-only scan of every regular installed file named by the twenty title
directories in `tests/dos-titles/games20.json`: 386 files, including 88
EXE/COM/OVR/OVL files. Search the published nine-byte CRT signature, then
verify the preceding setup and following store. No files were patched.

Manifest SHA-256:
`b8845b71d07b85ecc3d21776a946b6afbf9a196ac8c16f1511f841cea56aa5d1`.
Per-title executable hashes and detailed results are retained in
`build/codex/fx-rte200-audit.log`.

| Title ID | Files | EXE/COM/OVR/OVL | Unpatched CRT match |
| --- | ---: | ---: | --- |
| doom | 21 | 6 | none |
| quake | 17 | 4 | none |
| wolf3d | 13 | 2 | none |
| rott | 22 | 7 | none |
| keen4 | 8 | 1 | none |
| duke3d | 18 | 5 | none |
| heretic | 23 | 7 | none |
| hexen | 12 | 5 | none |
| descent | 17 | 2 | none |
| descent2 | 25 | 4 | none |
| shadowwarrior | 14 | 5 | none |
| wacky | 8 | 3 | none |
| cosmo | 6 | 1 | none |
| duke2 | 12 | 2 | none |
| raptor | 8 | 3 | none |
| hocus | 11 | 5 | none |
| biomenace | 15 | 2 | none |
| blakestone | 19 | 4 | none |
| terminal | 38 | 17 | none |
| jazz | 79 | 3 | JAZZ.EXE, signature 33923h; DIV 3392Ah |

Jazz is the confirmed member of this class. A raw negative scan does not
exclude compressed, encrypted or already modified CRT code. Runtime
recognition examines the executing code, so an unpacked original sequence
receives the same treatment regardless of executable name or title ID.

## Host verification

`nice -n 19 bash scripts/test/host_kernel_tests.sh --dosvm-exceptions`
builds the existing sanitized VM harness and runs only CRT/exception tests
after their shared fixture setup. No unrelated DOS suites or image build.
`CIUKI_VM_RTE200=1` selects only the CRT tests in the same binary; they also
join the ordinary harness run when its guest CPU backend is available.

The tests execute the CRT instructions, including DIV and the subsequent
DelayCnt store, in V86 and PM16. Only the measured count returned by
DelayLoop is synthetic. Counts below, immediately below and at the overflow
threshold, and FFFFFFFFh cover ordinary and saturating behavior. They check
that code bytes remain unchanged, each clamp logs once, upper register
halves and the remaining context survive, and the guest stores FFFFh.
Actual unrelated DIV BX overflows and a one-byte CRT near miss execute and
reach INT 0. Additional synthetic fault cases vary every fixed signature
byte, divisor, code size, selector limit and IP bounds. Existing exception,
chaining, stale-frame, nested-client and IRQ-crash tests run in the same
focused group.

Final command results and sandbox limitations are recorded in
`build/codex/fx-rte200-report.md`. No QEMU or hardware result is claimed;
the lead must rerun `acc-dos-jazz` on the integrated image.
