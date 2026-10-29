# fx-dosc: a desktop DOS session's C: persists like a Windows 98 DOS box

- **Written:** 2026-10-29 17:47 by the lead. Implementer: a Claude Opus agent (Codex is out of usage until 2026-11-04).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosc`, branch `wt/fx-dosc` from `main`.

## Finding

The fx-calibrate-tool agent reported this from reading the code; it has not been seen in QEMU. A desktop DOS Box that was not started from a Games-menu entry writes to a transient copy-on-write overlay:

- the overlay is `DOS_ROOT_SCRATCH\VM<gen>.COW` (`src/kernel/vm/dosvm_disk.c` around the "overlay" step);
- its sector index is in memory;
- it holds at most `DOSVM_OVERLAY_SECTORS` = 1024 sectors (512 KiB), then fails with `-ENOSPC`;
- it is deleted when the session ends.

The unified DOS contract instead says that after activation "C: is the user's private writable FAT16" through the redirected managed drive (`docs/design/unified-dos-contract.md`, the redirected-drive classification matrix, and the sec-user-06 note at its top).

On Windows 98 a DOS box writes to the real disk:

- an original DOS game installer run from the MS-DOS Prompt leaves its installed tree on C:, for the next session and for Windows Explorer;
- the 1.0 Beta goal of 20 DOS games with their original installers depends on this;
- so does the acceptance's per-title installation cases.

## Scope

1. **Establish the facts with file and line evidence.**
   - For a desktop DOS Box (`/Programs/dosbox` from Run or the Start menu, not a Games-menu title), record where the guest's `C:\` reads and writes land after activation: the redirected managed drive, the boot image overlay, or both.
   - Record whether those writes survive the session's end and a reboot, and the size limit.
   - Record how a user (Files, Win32 programs) reaches what the DOS session wrote.
   - Cite the Windows 98 behaviour from the Resource Kit under `build/rskt/` (MS-DOS mode and DOS box chapters) and Microsoft documentation.
2. **If the writes do not persist, or are capped far below a game install** (Duke Nukem 3D shareware or Descent: several MiB), propose the smallest change that makes a desktop DOS Box's C: persistent and adequately sized. Use the contract's managed C: (the user's private writable FAT16 view), within the user-security rules: per-user, kernel-enforced, no other user's data. Implement it with host tests. Record the decision in the contract with the sources.

   Prefer the contract's existing design over a new store. Do not add test-only build variants. A runtime test selector is acceptable only for test plumbing, never for the product path.
3. **Make the installed tree readable by the lead's tooling.**
   - Find where it lands in the CiukiOS filesystem of a run's overlay.
   - Document a path that the calibration tool's FAT reader can open: the file under the user's profile, or a nested FAT16 image and its offset.
   - Update `docs/validation/fx-calibrate-tool.md` (merged from `wt/fx-calibrate-tool`; read it there).

## Tests and rules

- Run the affected host tests sequentially with `nice -n 19`: the dosvm and dos_file tests and `tests/host/security` for the DOS identity rules.
- Never commit or stage. Never run QEMU, `systemd-run` or image builds. Do not put large files in `/tmp`.
- Write the report to `build/codex/fx-dosc-report.md` in the worktree. Lead with the facts of item 1, even if no change is needed.
