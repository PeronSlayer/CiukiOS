# fx-dpmi16: Borland RTM 1.1 cannot initialize under our DPMI host (Jazz Jackrabbit)

- **Written:** 2026-10-30 18:22 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Blocks acc-dos-jazz and every Borland Pascal/C++ protected-mode program (RTM.EXE/RTM.000 plus DPMI16BI).**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dpmi16`, branch `wt/fx-dpmi16` from `wt/integ-beta`.

## Evidence

Jazz Jackrabbit shareware's archive is in `build/downloads/dos-titles/`; it is read-only, so never copy its bytes into tracked files. `JAZZ.EXE` is Borland Pascal protected mode: its stub loads `RTM.000` ("RTM loader version 1.1 … Borland International") and ships `DPMI.000` ("Borland DPMI (286)").

- **Image `3a7c03d8…`:** a diagnosis run printed `Loader error (0025): cannot initialize` and returned to DOS. In Ralf Brown's list, RTM error 25h is "unable to initialize" (Table 03134).
- **Image `bfb587cd…`, run `15fe7b26`:** that image has `[dpmi] fail` records for every refused INT 31h. It logged **no** `[dpmi]` record at all, not even the 0A00h/0506h that every DOS/4GW title logs. The opens of `RTM.000` and `DPMI.000` succeeded.

So RTM stops before or at the switch to protected mode. Candidates:
- its detection through INT 2Fh AX=1687h: the flags in BX, the processor type in CL, the version in DX, the private data size in SI;
- the entry call, with AX=0 for a 16-bit client;
- an early query: INT 2Fh 1686h, INT 31h 0400h version, the vendor API through INT 2Fh 168Ah ("MS-DOS"), or XMS/VCPI probes.

Our host does support 16-bit clients (`d->bits32`, `dpmi.c:173`).

**Windows 98:** Borland RTM programs run in the DOS box under the VMM DPMI host, which reports DPMI 0.9. RTM uses the host's entry point and does not load `DPMI16BI`/`DPMI.000`.

## Scope

1. **Find where RTM stops.** Run `JAZZ.EXE`, or `RTM.000` with a minimal Borland protected-mode test program if one can be built from free tools, in the host DOS VM harness with our DPMI host, from a scratch copy of the archive. Trace INT 2Fh 1687h/1686h/168Ah, the entry call and every INT 31h with results, until "Loader error (0025)". Name the failing check.
2. **Compare with the specification and Windows 98.** Use the DPMI 0.9 specification and the Windows 98 behaviour for each value RTM reads or each call it makes: the 1687h results (processor type for a Pentium III-class CPU, flags bit 0 for 32-bit support), the 168Ah vendor entry "MS-DOS", and the 16-bit entry and initial selectors. Record the sources.
3. **Fix the host** to match, without changing anything a DOS/4GW, CWSDPMI or DJGPP client relies on. The existing DPMI and quakeopen tests must stay green.
4. **Tests.**
   - An independent 16-bit client probe that does RTM's sequence (no game bytes). It must fail before the fix and pass after.
   - Then run with `nice -n 19` and leak detection:
     - `bash scripts/test/host_kernel_tests.sh --dosvm`;
     - H57 `--deice`;
     - `test_kernel_latency.py`.

## Rules

- Never commit or stage; never copy game bytes into tracked files. No QEMU, `systemd-run` or image builds.
- Write the report to `build/codex/fx-dpmi16-report.md`. The lead reruns Jazz on QEMU.
