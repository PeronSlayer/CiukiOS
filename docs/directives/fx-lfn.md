# fx-lfn: DOS programs in the DOS Box get the Windows 98 long-file-name API

- **Written:** 2026-10-30 09:33 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-lfn`, branch `wt/fx-lfn` from `wt/integ11b` (`98c90ca7b`).

## Finding

fx-dosdrive (`docs/validation/fx-dosdrive.md`, its audit table) records that CiukiDOS answers INT 21h 71xxh with CF=1 and AX=7100h: no long-file-name API. A Windows 98 DOS box provides it. Late DOS programs, installers, archivers (PKZIP 2.50, ARJ 2.7, RAR, InfoZip), file managers and DJGPP programs use it to create and see long names on the FAT volume, where the desktop and Files already store VFAT long names.

## Scope

1. **Implement the Windows 98 LFN API** for the unified IFS drives (C:, D: read-only, and the floppy where FAT): 7139h–713Bh, 7141h–7143h, 714Eh–714Fh, 71A1h, 7156h, 7160h, 716Ch, 71A0h, 71A6h, 71A7h, 71A8h, 71AAh where applicable.
   - Each call follows the documented semantics; see RBIL and Microsoft's "Long Filename Specification" / Windows 95 LFN API documentation.
   - Short-name generation and alias collisions are consistent with what the native FAT already writes.
   - Use the native VFAT long names through the IFS; never a second name store.
   - The read-only D: refuses mutations with the documented errors.
   - Record the sources.
2. **Keep the fork kernel's existing short-name API unchanged.** Wire 71xxh through the fork (CiukiDOS kernel) and the redirector or direct channel as fx-dosdrive did, and requalify H57.
3. **Host tests:**
   - an archive-independent H57 regression: create, find, rename, truename and delete long names, with mixed-case names and an alias collision;
   - the file API regressions;
   - an optional replay of a real LFN-aware DOS tool, if one is available in the pinned shareware set (none required).

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - H57 (`--deice`);
  - the file API;
  - the unified fork;
  - the persistent saves test;
  - the DOS identity test;
  - the dosvm section.
- Report every non-zero exit with its first failing assertion.
- Write the report to `build/codex/fx-lfn-report.md`.
