# fx-rte200: Borland Pascal programs stop with Runtime error 200 on fast CPUs (Jazz Jackrabbit)

- **Written:** 2026-11-03 23:15 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-rte200`, branch `wt/fx-rte200` from `wt/fx-gamecal` (`733896b12`).

## Evidence

fx-gamecal (`docs/validation/fx-gamecal.md`, item D2): Jazz Jackrabbit fails at start in 2 of 5 QEMU runs.
- **Record:** a divide error at `0227:3a2a`, then exit with `ax=4c00`.
- **Cause:** the Borland Pascal 7 CRT unit's `Delay` calibration loop. On CPUs above about 200 MHz the calibration count overflows a 16-bit `DIV` ("Runtime error 200").
- **On the real hardware target** (Pentium III at about 1 GHz) it is expected to fail on every start.

The owner requires all twenty DOS titles to work in the beta. Windows 98 has the same problem; users patched it with tools such as TPPATCH, or the Borland CRT fix.

## Scope

1. **Research** the CRT `Delay` initialisation code of Turbo Pascal 7 / Borland Pascal 7 (real mode and the BP7 protected-mode variant): its byte pattern, the divide instruction and what the known patches change (TPPATCH, the CRT unit fix, the DOSBox/FreeDOS community notes). Cite the sources in `docs/validation/fx-rte200.md`.
2. **Implement a CiukiDOS compatibility measure:**
   - narrow: it triggers only on the exact CRT calibration sequence, recognised by bytes at the faulting CS:IP, on a divide-error exception from the DOS VM;
   - it produces the result the patched CRT gives: a clamped delay count, and the program continues;
   - it never patches the program file on disk;
   - every use is recorded (`[dosvm] compat rte200 cs:ip`);
   - any other divide error keeps the normal INT 0 behaviour.

   Prefer this over a CPU slowdown.
3. **Audit** the other titles in `tests/dos-titles/games20.json` for Borland CRT units: any game built with TP/BP 7 CRT is in this class.
4. **Tests** (`nice -n 19`, focused):
   - host tests with the real CRT calibration code sequence: clamped and continues; another `DIV` overflow still raises INT 0; a near-miss byte pattern is not touched;
   - the dosvm exception host group only.

## Rules

Those of `launch-codex.sh`. The report goes to `build/codex/fx-rte200-report.md`. The lead reruns `acc-dos-jazz`.
