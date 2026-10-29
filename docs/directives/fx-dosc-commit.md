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
