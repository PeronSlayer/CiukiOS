# fx-quakeopen: Quake's pak open through DPMI 0300h fails with DOS error 1

- **Written:** 2026-10-30 12:08 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-dos-games (Quake) and acc-dos-quake.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-quakeopen`, branch `wt/fx-quakeopen` from `wt/integ11b` (`04dbc9433`). That base already contains fx-quakepak and fx-quakepak2.

## Evidence

The DOS calibration of Quake 1.06 shareware ran on image `af6a3cec…`, run `f7057b70`. The installed tree is identical to the reference, including `ID1\PAK0.PAK`. The start then stops with `W_LoadWadFile: couldn't load gfx.wad`.

`build/codex/evidence/quake-f7057b70-serial-1700-1960.log` holds the serial log. The relevant records are:

```
[dosvm] dos-fail fn=7160 name=quake.COM dos=28928 bx=0015 origin=0 psp=1106 vm=1 generation=7433
[dosvm] ifs-fail fn=110f err=-2 name=QUAKE.COM dos=2 vm=1 generation=7433
[dosvm] dos-fail fn=4400 name=- dos=31 bx=0001 origin=1 psp=11a4 vm=1 generation=7433
[dosvm] dos-fail fn=3d00 name=c:/game/quake/id1/pak0.pak dos=1 bx=0000 origin=1 psp=11a4 vm=1 generation=7433
```

- **Origin.** `origin=1` is `DOS_FILE_DPMI_0300`: the built-in DPMI host's 0300h path, `src/kernel/vm/dpmi_switch.c:286`, then `dosvm_file_reflect`. Quake's DJGPP v2 stub found our DPMI host, so CWSDPMI was not used.
- **Which calls fail.** Both failures come from that path:
  - IOCTL 4400h on handle 1 returns 1Fh (DJGPP's `isatty`/`fstat` on stdout);
  - the plain AX=3D00h open of the absolute lower-case forward-slash path `c:/game/quake/id1/pak0.pak` returns 01h, invalid function.
- **What succeeds.** The same function kinds succeed from V86 (`origin=0`), for example in COMMAND.
- **Which layer refused.** No `ifs-fail` accompanies the 3D00h failure. So the IFS never refused the open: the error comes from the fork kernel, the redirector or the DFV2 gate before the IFS.
- **Why the existing probe passes.** The fx-quakepak H57 probe `tests/host/dos/h57/quakepak.asm` passes. It differs from the real call:
  - it opens the relative `./id1/pak0.pak`;
  - it uses its own real-mode stack; DJGPP's `__dpmi_int` passes SS:SP=0, so the host supplies the stack;
  - it does not run under an EXEC'd DJGPP stub's PSP.

**Windows 98:** Quake runs in a Windows 98 DOS box through the VMM's DPMI host, and these calls succeed.

## Scope

1. **Reproduce first.** Extend the H57 Quake probe, or add a sibling, so that it fails the way the real run does, on the `ifs` kernel booted as the desktop DOS Box boots it. Match the real sequence:
   - an EXEC'd program with its own PSP, as the DJGPP stub's;
   - 0300h with SS:SP=0 (host-supplied stack), as `__dpmi_int` does;
   - IOCTL 4400h on handles 0, 1 and 2;
   - 3D00h on the absolute lower-case forward-slash path with drive letter (`c:/game/quake/id1/pak0.pak`, and the same in upper case with backslashes);
   - then reads at the pak directory offset.

   Test each difference (host stack, PSP, absolute path, forward slashes, lower-case drive letter) separately until the failing one is isolated. Record the result of each in the report.
2. **Find the cause in the source.** Trace the failing call from `dpmi_switch.c` through `dosvm_file_reflect`, the fork's INT 21h, the redirector (INT 2Fh 11xx) and `dos_unified_gate`. Name the exact line that produces AX=1 and the one that produces 1Fh.
   - Read the DPMI 0.9 specification for 0300h: the host-supplied stack and its minimum size, flags, and segment registers.
   - Read the pinned fork sources (`docs/design/unified-dos-contract.md` names them).
3. **Fix the class.** Every INT 21h/2Fh file call that a DPMI client makes through 0300h, 0301h, 0302h or default reflection must behave exactly as from V86. Audit:
   - the other file functions DJGPP's libc uses (3Ch, 3Eh, 3Fh, 40h, 42h, 43h, 4300h/4301h, 47h, 4Eh/4Fh, 56h, 57h, 5Bh, 6Ch);
   - IOCTL 4400h–4407h.
4. **Tests.**
   - The reproduction from scope 1 must fail before the fix (negative control against the previous source, as fx-quakepak2 did) and pass after it.
   - Then run sequentially with `nice -n 19` and leak detection:
     - H57 (`tests/host/dos/run_unified_file.sh --deice`);
     - the file API;
     - the unified fork;
     - the saves test;
     - the DOS identity test;
     - the dosvm section of `scripts/test/host_kernel_tests.sh` (DPMI tests included).
   - Never call a failure a sanitizer limitation unless every functional assertion completed.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds. A fork source change needs H57 requalification (`build/unified-dos/fork-qualified.json`); say so in the report.
- Write the report to `build/codex/fx-quakeopen-report.md`. Include the isolated cause with file:line, the before/after results and the audit table of scope 3. The lead reruns Quake on QEMU.
