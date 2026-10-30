# fx-dosdrive: the desktop C: answers every DOS drive query as a local hard disk

- **Written:** 2026-10-30 02:18 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Priority: the 1.0 Beta DOS titles** (doom, heretic and quake install with De-ICE).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosdrive`, branch `wt/fx-dosdrive` from `wt/integ11b` (`dfc94cd90`).

## Evidence

DOS installer calibrations on QEMU, image `d12a0978…`, desktop DOS Box. Runs: doom `5dda323c`, heretic `ab6605cf`, quake `265ea246`; captures in `/home/peronslayer/Desktop/CiukiOS-wt-dos-cal/build/calibration/<title>/`.

- The De-ICE installers (versions 1.2 and 1.4: DOOM, Heretic, Quake shareware) ask for the target drive. After a valid uppercase `C`, they show the target as `?\DOOMS`, `?\HERETIC` or `?\QUAKE_SW`, then refuse it: "That directory is invalid!".
- `TRUENAME C:\`, `TRUENAME C:\GAME` and `TRUENAME D:\SYSTEM\MEDIA\DOOM` (INT 21h AH=60h) return normal paths. AH=60h is not the cause.
- Since fx-dosc, the desktop C: is a FAT volume served to the VM through the unified IFS (`src/kernel/vm/dos_unified_ifs.c`, INT 2Fh 11xxh redirector). Some INT 21h drive queries are answered in `src/kernel/vm/dos_file.c` (~452, ~603: 1Bh, 1Ch, 36h).

**Windows 98.** In a Windows 98 DOS box, C: is a local hard disk:
- IOCTL 4409h reports it as local (bit 12 clear), and 4408h as fixed;
- AH=32h and AH=1Fh return a drive parameter block;
- AH=1Ch and AH=36h return the geometry and free space;
- the CDS entry is a physical, non-network drive.

A program that refuses or misreads network drives therefore treats C: like DOS on a plain hard disk.

## Scope

1. **Find the query.** Determine which DOS call or data structure De-ICE uses to validate the drive and to form `?`. Candidates:
   - AH=32h, 1Fh (DPB);
   - AH=1Ch, 36h;
   - IOCTL 4408h, 4409h, 440Eh;
   - AH=19h and 0Eh;
   - the CDS flags or the List of Lists;
   - AH=47h on C:.

   Read the installer's own code if needed: the shareware archives pinned by `scripts/test/dos_games.py` (titles doom, heretic and quake). Use them as host test input only; never copy them into tracked files. Also use RBIL and the FreeDOS kernel (K2043) for the redirector semantics. Record the call and the sources.
2. **Answer as a local disk, everywhere.** Make every drive query on the desktop C: (and on any other unified-IFS drive that Windows 98 shows as local) answer as a local fixed FAT disk:
   - CDS flags;
   - a DPB consistent with the volume (sector size, cluster size, FAT count and size, first data sector, free clusters, media descriptor F8h);
   - IOCTL 4408h, 4409h and 440Eh;
   - AH=1Ch and 36h.

   Keep the security rules of sec-k05 and the read-only D: view, which stays local and read-only as Windows 98 shows a CD or protected drive. Audit the whole class: list every INT 21h and INT 2Fh drive query and its answer for C:, D: and a real floppy in a table in `docs/validation/fx-dosdrive.md`.
3. **Host tests** in the DOS file API and unified-IFS suites:
   - each query on C: returns the local-disk answer;
   - a De-ICE-like sequence (validate the drive, form `C:\DOOMS`, create the directory) succeeds;
   - D: and the floppy are unchanged.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - `tests/host/dos/run_file_api.sh`;
  - `tests/host/dos/run_persistent_saves.sh`;
  - `discover -s tests/host -p test_dos_desktop_c.py`;
  - `tests.host.security.test_dos_identity`;
  - the dosvm section of `scripts/test/host_kernel_tests.sh`.
- Report every non-zero exit with its first failing assertion. Never call a failure a sanitizer limitation unless all functional assertions completed.
- Write the report to `build/codex/fx-dosdrive-report.md`.

## Amendment 1 (2026-10-30 03:17, lead): the remaining drive-query families

Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosdrive2`, branch `wt/fx-dosdrive2` from `wt/integ11b` (`0271366f9`). That base contains fx-dosdrive, fx-dosperf and fx-gameport.

The report asked whether "every drive query" also covers the families it left unsupported. Decision: yes, for what a Windows 98 DOS box offers on a local FAT disk. Installers and copy tools use them to check the target and identify media.

1. **Generic block IOCTL 440Dh**, at least:
   - CL=60h, get device parameters (a fixed disk BPB consistent with the volume);
   - CL=66h, get media ID (serial, label, FAT type);
   - CL=46h, set media ID: refused on D:; on C:, only as the existing label and serial rules allow;
   - CL=67h, get access flag;
   - the 48h/68h lock/unlock family where Windows 98 requires it for direct disk access. Direct sector access itself (CL=41h/61h, INT 25h/26h on C:) stays refused, as Windows 98 refuses it without a volume lock; record the answer.
2. **AH=69h**, get and set disk serial number, consistent with 440Dh CL=66h.
3. **LFN.** Check whether CiukiDOS implements the Windows 98 long-file-name API in DOS boxes (INT 21h 71xxh). If it does, add 71A0h (get volume information: FAT, case-preserving, LFN, maximum lengths). If it does not, record that 71A0h is answered "not supported" exactly as MS-DOS 7 without LFN support does, and leave the LFN API to its own directive.
4. **Audit table.** Update the audit table in `docs/validation/fx-dosdrive.md` for C:, D: and the floppy.

**Tests:** each new query on C:, D: and the floppy.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the file API, unified fork, persistent saves, desktop C:, DOS identity and dosvm-section tests, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-dosdrive2-report.md`.

## Amendment 2 (2026-10-30 05:23, lead): AX=6900h is still refused on C:

Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosdrive3`, branch `wt/fx-dosdrive3` from `wt/integ11b` (`57da2401b`). That base contains amendment 1.

**QEMU evidence.** On image `4e093628…`, which contains amendment 1, the Descent II installer logs `[dosvm] ifs-fail fn=6900 err=-22 dos=87`: INT 21h AX=6900h (get disk serial number) on C: returns EINVAL. Amendment 1 meant to answer it consistently with 440Dh CL=66h.

**Required:**
1. Find the path this call takes on the real image: the fork kernel's own 69h handling, the redirector's 2Fh/1100h-family generic IOCTL, or the direct channel. Find why it reaches `fn=6900` with EINVAL.
2. Fix it, so that AX=6900h and AX=6901h on C:, D: and the floppy behave as on a Windows 98 DOS box. Requalify the fork with H57.
3. **Test:** add the exact call shape the installer uses (BL=drive number 0 or 3, DS:DX buffer, info level 0) to the H57 and file-API regressions.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run H57, the file API, the unified fork and the DOS identity tests, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-dosdrive3-report.md`.
