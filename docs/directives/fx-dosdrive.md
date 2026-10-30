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
