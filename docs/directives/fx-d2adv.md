# fx-d2adv: the Descent II shareware installer finishes in the DOS Box

- **Written:** 2026-10-30 08:03 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Priority: the 1.0 Beta DOS titles.**
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-d2adv`, branch `wt/fx-d2adv` from `wt/integ11b` (`10fbc59ca`).

## Evidence

QEMU, image `67674443…`, run `b61878e6`. Captures and step logs are in `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/calibration/descent2/`; the serial log is in the run directory under `../CiukiOS-wt-dos-cal/build/test-runs/dos-calibration/`.

1. The Descent II demo installer extracts its archive into `C:\GAME\DESCENT2`: 24 files, 9.16 MB, with no write fault.
2. It then shows "Error reading descent2.adv. Press any key", followed by "Installation failed.". `D2DEMO.EXE` is never bound.
3. The serial log has no `ifs-fail` read record. Every later lookup is a normal `err=-2` before create, then `fn=1105 err=-211 name=CONTROLS`.

So either a read returns wrong data or a wrong length, or the installer checks something (a size, a date, an attribute, a seek result, a free-space or drive query) that CiukiDOS answers differently from MS-DOS 7 / Windows 98, without an error the IFS logs.

The same installer run on images before `598f8e16` failed earlier, with the write-fault class (`D2DEMO.HOG`); that class is being fixed separately in fx-dosperf amendment 5.

## Scope

1. **Reproduce in the H57 harness.** Use the method of fx-deice (`tests/host/dos/deice.py`, `run_unified_file.sh --deice`): the fork kernel and the live IFS on libx86emu, C: on the IFS, a read-only D: holding the pinned Descent II shareware archive's media from `scripts/test/dos_games.py` (title descent2).
   - Feed the installer's keys.
   - Trace every INT 21h and INT 2Fh call with registers in and out, together with the data read.
   - Archive bytes stay in ignored scratch only.
2. **Find the failing step.**
   - Identify the call sequence around `descent2.adv` and the exact call whose result differs from DOS semantics: a short read at end of file, a read across a cluster or journal boundary, a seek past EOF, a date or attribute, a size after write, or LFN/short-name aliasing for `descent2.adv`, where "adv" is lowercase in the message.
   - Compare with RBIL and the FreeDOS kernel, and record the result.
3. **Fix the class** in the fork, the IFS or the VFS. Requalify H57. Add an archive-independent regression with the same call pattern, plus the optional real-installer replay (`--descent2`).
4. Write `docs/validation/fx-d2adv.md`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - H57 (`--deice` and your new option);
  - the file API;
  - the persistent saves test;
  - the DOS identity test;
  - the dosvm section.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-d2adv-report.md`.
