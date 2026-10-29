# fx-dosc-commit: a DOS program's writes to C: become durable within seconds

- **Written:** 2026-10-29 23:06 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Priority: critical path of the 1.0 Beta** (the DOS installer calibrations).
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dosc`, branch `wt/fx-dosc` (fx-dosc and its amendment 1, merged into integration 11b).

## Finding

The 20 calibration runs on QEMU (image `89c2f278…`, desktop DOS Box, installers writing `C:\GAME\<DIR>`) all ended with the installed tree missing from the desktop C: journal. The journal files exist under `PROFILE\Settings\DOS\G0K2<sha>.COW`, but hold only a little committed data:

| Title | Committed bytes |
|---|---:|
| descent | 68,608 |
| duke3d | 282,624 |
| rott | 23,552 |
| doom | 4,096 |

Each install writes several MiB. The run tears the guest down with the DOS window still open.

Commits happen only in `provider_flush` (`src/kernel/vm/dosvm_disk.c` ~732, `dos_save_commit(&v->save,false)`) and at seal on an orderly close (~748). Uncommitted records are dropped on replay, by design. So everything a DOS program wrote since the last flush is lost when the power goes, the guest is killed, or the session dies. A user who installs a game and then loses power, or whose system hangs, loses the install.

Windows 98's lazy writer (VCACHE) writes dirty data back within seconds. A DOS program's file close and INT 21h commit calls (0Dh disk reset, 68h commit file, 6Ch with commit flags) reach the disk. Research it in the Resource Kit (`build/rskt/`, file system and VCACHE chapters) and record the sources.

## Scope

1. Find when the DOS VM's private FAT mount for C: (the VMM DOS file API) and the BIOS INT 13h path call the provider flush, and why so rarely.
2. Make committed durability follow the Windows 98 model:
   - **lazy commit:** a few seconds (bounded, about 2–5 s) after the last write, the dirty FAT state is flushed and the journal commits;
   - **explicit commits:** DOS file close of a written file, INT 21h 0Dh, 68h and 6Ch-with-commit, and FCB close commit promptly;
   - **orderly stop:** every orderly session stop seals the journal, as today.

   Keep the commit cost bounded: coalesce, never one commit per sector. Keep the journal's crash consistency, the 256 MiB quota accounting and the replay rules.
3. Host tests in the persistent-save and desktop C: suites:
   - an install-like burst of writes, then a forced teardown after the lazy delay: the data is present on reopen;
   - a forced teardown inside the delay loses at most that delay;
   - a DOS file close commits immediately;
   - commit coalescing (no commit per sector);
   - quota accounting unchanged.
4. Update `docs/design/unified-dos-contract.md` (the fx-dosc decision) and `docs/validation/fx-dosc.md`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially, with `nice -n 19`:
  - `tests/host/dos/run_persistent_saves.sh`;
  - `discover -s tests/host -p test_dos_desktop_c.py`;
  - `tests.host.security.test_dos_identity`;
  - the dosvm section of `scripts/test/host_kernel_tests.sh`.
- Append to `build/codex/fx-dosc-report.md`.

## Amendment 1 (2026-10-29 23:42, lead): from the Codex review of `2d52088d2`

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`, in the same worktree (`wt/fx-dosc`, now at `2d52088d2`). The review is `build/lead-scratch/fx-dosc-review-2336.md` on the lead's tree. It is quoted here.

1. **P1: close and commit calls inherit the 2 s DOS request budget.**
   - **Where:** `src/kernel/vm/dos_unified_ifs.c:215`, `dos_file.c:646` and `dos_file_fcb.inc:162` call `vfs_commit()` synchronously inside the INT 21h request scope. The provider runs `dos_save_commit()` and the outer VFS and cache barriers under that deadline. A slow flush returns `VFS_ETIMEOUT`, and `dos_save.c:52` then fails the journal for good. The existing 0Dh, 68h and 6Ch paths share this exposure.
   - **Required:** durability work (close and commit calls, the lazy commit) runs under its own storage request with its own deadline, separate from the DOS file budget. Either queue it to the lazy worker and wait for completion outside the DOS budget, or open a dedicated request scope.
     - The DOS program sees the commit complete, or a retryable critical error. It never sees write protection.
     - Windows 98 makes commits synchronous (KB 247485); keep that, without the 2 s budget.
   - **Split with fx-wgate.** fx-wgate (`wt/fx-wgate`, running now) owns the classification in `dos_save.c` (`save_io`, `save_failed`), `cache.c` and `fat.c`: a request timeout is retryable and only a device error fails the journal. Do not change that classification here. This amendment changes only where and under which deadline the DOS side calls the commit. The lead merges both.
   - **Test:** a slow close through unified IFS, the production provider and the outer VFS and cache, with a flush slower than 2 s. The close completes, and the journal is committed and not failed.
2. **P1: the lazy flush can commit an incomplete FAT update.**
   - **Where:** `dos_file_volume.c:16`. `vfs_flush_volume_until()` takes volume admission, but `FAT_TX_COMMIT` bypasses the writer turn, and logical FAT changes release the volume guard around each provider call (`vfs.c:466`). The lazy flush can run between the two FAT-copy writes of `set_cluster()`. After a power cut, the FAT ownership scan then finds the copies disagreeing (`FAT_RO_COPIES`), and C: becomes read-only.
   - **Required:** serialize the lazy flush with the private volume's writer turn. Take it before the provider disk gate, and release reservations while waiting.
   - **Test:** an interleaving test that pauses directory growth between the two mirror writes, triggers lazy service, cuts the power and reopens. Both FAT copies must agree and C: must stay writable.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run the four gates of this directive, sequentially with `nice -n 19`.
- Append to `build/codex/fx-dosc-report.md`.
