# fx-deice: the De-ICE installers accept drive C: in the DOS Box

- **Written:** 2026-10-30 03:30 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Priority: 1.0 Beta DOS titles** (DOOM, Heretic, Quake shareware).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-deice`, branch `wt/fx-deice` from `wt/integ11b` (`4e3cfab90`). That base contains fx-dosdrive, fx-dosperf and fx-gameport, and the requalified CiukiDOS fork.

## Evidence

QEMU, image `a41f1240…` (integration 11b with fx-dosdrive), desktop DOS Box. doom's installer (De-ICE 1.2) is started from `D:\SYSTEM\MEDIA\DOOM`. Captures are in `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/calibration/doom/05-…08-*.png`.

1. After an uppercase `C`, it shows "Enter directory name to copy into. ?\DOOMS".
2. After `\GAME\DOOM` and Enter, it shows "That directory does not exist! Create it?".
3. After `Y`, it shows "That directory is invalid! Press Enter to continue". The next Enter shows `?\DOOMS` again.

fx-dosdrive did not change this. Its report (`../CiukiOS-wt-fx-dosdrive/build/codex/fx-dosdrive-report.md`, the De-ICE section, and `docs/validation/fx-dosdrive.md`) found from the decompressed load modules:
- De-ICE selects the drive with AH=0Eh, confirms it with AH=19h and queries free space with AH=36h;
- its getcwd forms the letter as AH=19h + 'A', then calls AH=47h.

`?` is 0x3F, which is 'A' + 0xFE or '@' + 0xFF. So some call returns a value that real DOS never returns for a valid C:.

## Scope

1. **Reproduce on the host.**
   - Run the original De-ICE (`DEICE.EXE` from the pinned DOOM shareware archive in `scripts/test/dos_games.py`; also Heretic's and Quake's if they differ) in the H57 harness (`tests/host/dos/unified_file.py`). That harness boots the CiukiDOS fork kernel with the production DFV2 adapter and the live IFS on libx86emu, with C: on the IFS and a read-only D:.
   - Feed the same keys: `C`, the directory, `Y`.
   - Log every INT 21h and INT 2Fh call with registers in and out. Extend the harness's INT 16h keyboard feed if it has none.
   - Archive bytes stay in ignored scratch files, never in tracked files.
2. **Find the exact call and value.** Identify the call and the value that produce `?` and "That directory is invalid!". Compare with MS-DOS 7 / Windows 98 semantics (RBIL, and the FreeDOS kernel for the fork's behaviour). Candidates include:
   - AH=0Eh/19h with the current drive set on D: (read-only) or on the IFS drive;
   - AH=36h's AX=FFFFh;
   - AH=47h's error, or its path form for the redirected drive;
   - CDS fields such as the current path, the "?:" placeholder and LASTDRIVE;
   - a CiukiDOS answer to a call De-ICE uses that fx-dosdrive did not cover.
3. **Fix it as a class.**
   - **Fix:** in the fork kernel or the VMM IFS, so that every program sees C: and D: exactly as a Windows 98 DOS box shows them.
   - **Requalify:** run the fork through `tests/host/dos/run_unified_file.sh` (H57).
   - **Regression:** add a De-ICE-like regression that does not depend on the archive: a small fixture program in the harness, written independently, issuing the same call sequence.
   - **Also run the real De-ICE**, when the archive is present, as an optional host test.
4. Write `docs/validation/fx-deice.md`: the call trace, the cause, the fix and the sources.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - `tests/host/dos/run_unified_file.sh`;
  - `tests/host/dos/run_file_api.sh`;
  - `tests.host.dos.test_unified_fork`;
  - `tests.host.security.test_dos_identity`;
  - the dosvm section of `scripts/test/host_kernel_tests.sh`.
- Another worktree (`wt/fx-dosdrive2`) is adding 440Dh/69h/71A0h now. Keep your change to the cause you find, so the lead can merge both.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-deice-report.md`.
