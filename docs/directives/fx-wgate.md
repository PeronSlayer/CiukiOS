# fx-wgate: a slow flush never makes a volume read-only

- **Written:** 2026-10-29 23:12 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `xhigh`. **Priority: critical path of the 1.0 Beta** (the DOS installer calibrations). It also affects every user.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-wgate`, branch `wt/fx-wgate` from `wt/integ11b` (`b402612cf`).

## Evidence

The calibrations ran on QEMU: integration 11b image, 5 parallel TCG guests, qcow2 overlays with `cache=writeback`. Larger DOS writes to C: fail inside the guest.

**duke2, run `9c3ba2f3`.**
- `COPY D:\SYSTEM\MEDIA\DUKE2\*.* C:\MEDIA\DUKE2` (1 MB) shows FreeCOM's "Unable to write to file … disc full?", then "write-protection violation attempted (A)bort, (R)etry, (F)ail?".
- The serial log shows, in order:
  1. `[storage] readonly reason=transaction_durability file=G0K2…COW cluster=0`;
  2. the same for `tango.cis`. The desktop then shows "Storage is read-only: C: read-only volume transaction_durability";
  3. `readonly reason=write_error file=DN2SW10.SHR`.

**Other titles.**
- **hexen, run `0b55387c`:** the same sequence on the installer's second file (21 KB).
- **descent, descent2 and blakestone:** `readonly reason=write_error` on the DOS volume, and the installers fail.

## Mechanism (code reading by the lead)

1. **The DOS request budget.** `src/kernel/vm/dos_unified_ifs.c:528` gives every INT 21h file request a deadline of `DOS_FILE_BUDGET_US` (2 s, `dos_file.h:14`). Lock and event waits under that request return `-VFS_ETIMEOUT` or `-VFS_ECANCELLED`.
2. **The cache barrier.** `src/kernel/fs/cache.c:1516` `barrier()` breaks out of its write-back loop on a wait error. At line 1540 it sets `s->durability_lost=true` for any error, so the request's own deadline counts as a device failure.
3. **The transaction.** `src/kernel/fs/fat.c:2335` `transaction_durable()` treats every barrier error other than `-FS_EROFS` as a write error. It sets `FAT_RO_WRITE_ERROR` and calls `fat_revoke_write("transaction_durability")`.
4. **Outside a transaction.** `write_error()` (`fat.c:338`) also revokes on `-VFS_ETIMEOUT` and `-VFS_ECANCELLED`.

One barrier slower than the caller's deadline therefore makes the system volume and the DOS C: read-only for the rest of the session. The barrier can be slow because the guest ATA FLUSH became a host `fdatasync` under load. On real hardware the same happens when an older IDE disk flushes several MiB.

Windows 98 behaves differently. A slow or retried I/O request is not a media failure:
- IOS and VCACHE keep the volume writable;
- a real device error reaches the DOS program as an INT 24h critical error (Abort, Retry, Fail), and the user can retry.

Research it in the Resource Kit (`build/rskt/`: file system, IOS and VCACHE chapters) and in the Windows 98 DDK documentation of IOS request completion and timeouts. Record the sources.

## Scope

1. **Separate the caller's deadline from the device's state.**
   - A request timeout or cancellation while waiting for, or inside, a barrier is the caller's result only:
     - it never sets `durability_lost`;
     - it never sets `FAT_RO_WRITE_ERROR` or revokes the write gate;
     - it never quarantines the device.
   - The barrier's write-back still completes, or is resumed by the lazy writer, with its own durable accounting.
   - Only a device error (`-FS_EIO`, a quarantined device, `-FS_EROFS`, media loss) changes durability or the gate.
   - Keep the C2 and transaction crash-consistency rules: a later barrier or mount recovery must still see a consistent dependency chain. A cancelled durable wait leaves the transaction undurable and retriable, not failed.
2. **Audit the class.** Find every site in `src/kernel/fs/` and `src/kernel/vm/` (13 or more in `fs/` alone) where a request-scoped error (`VFS_ETIMEOUT`, `VFS_ECANCELLED`, `FS_EAGAIN`) flows into:
   - `fat_revoke_write`;
   - `ro_reasons`;
   - `durability_lost`;
   - quarantine;
   - `cache` `remember()`, or any other sticky state.

   List each site in the report with its decision.
3. **The DOS side.**
   - A request that runs out of its 2 s budget on a write or commit returns the existing retry or critical-error path (`dos_error`, the `retry` state at `dos_unified_ifs.c:530`). It never returns a write-protection violation.
   - Check whether a write or commit of a reasonable size (1–8 MiB copy, file close commit) should wait for the barrier longer than 2 s, the way a DOS program waits for a slow floppy or disk. Decide, and document the decision in `docs/design/unified-dos-contract.md`.
4. **Host tests:**
   - a barrier whose device flush takes longer than the request deadline: the request reports timeout or retry; the volume stays writable; the next barrier makes the data durable; the remount is clean;
   - a cancellation in the middle of a transaction barrier: the same assertions, plus the transaction replay or recovery invariants;
   - a real device error during the barrier still revokes the gate, as today;
   - the DOS IFS path, using `run_persistent_saves.sh` and the dosvm suite: a large COPY to C: with a slow flush completes, and no `readonly` record appears.
5. Update `docs/design/win98-class-resource-management.md` (the f0-42 contract; the cache and durability section) and write `docs/validation/fx-wgate.md`.

## Rules

- Never commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially, with `nice -n 19`:
  - the FAT, cache and VFS host suites (`scripts/test/host_kernel_tests.sh`, sections fs, cache, fat and vfs);
  - `tests/host/dos/run_persistent_saves.sh`;
  - `discover -s tests/host -p test_dos_desktop_c.py`;
  - the dosvm section of `scripts/test/host_kernel_tests.sh`.
- Append to `build/codex/fx-wgate-report.md`.

## Amendment 1 (2026-10-29 23:12, lead)

**The failure does not depend on load.** duke2 ran alone, with no other QEMU guest on the host (image `89c2f278…`, started 23:08). The 1 MB `COPY` failed with the same sequence: `transaction_durability` on `G0K2…COW`, then `tango.cis`, then `write_error` on `DN2SW10.SHR`. One file copy to the desktop C: is therefore enough to cross the 2 s request deadline on an otherwise idle guest. Two consequences:

1. **Find out why.** Find out why one ordinary DOS write burst needs a barrier slower than 2 s.
   - Candidates: a barrier per DOS write, through the C: journal file on the outer FAT32; the write-back of the whole outer cache inside the DOS request; or the journal's own flush (`dos_save_commit`) running inside the DOS request scope.
   - Measure it in the host models: barriers per MiB copied, and bytes flushed per barrier.
   - Fix it so that a COPY of several MiB costs a bounded number of barriers. Coordinate with fx-dosc-commit (`wt/fx-dosc`), which adds lazy and close commits: the journal commit must run outside the DOS request's deadline, or with its own deadline, never under the INT 21h 2 s budget.
2. **The journal fails permanently on one timeout.** `src/kernel/vm/dos_save.c`:
   - `save_io()` (line 17) calls `save_failed()` on any write error;
   - `dos_save_commit()` calls it on a flush error.

   So one `VFS_ETIMEOUT` or `VFS_ECANCELLED` inside the DOS request scope fails the journal for the whole session: `s->failed` is set, and every later commit returns EIO. This is independent of the FAT write gate. Apply the same rule as scope 1: a request-scoped timeout leaves the journal retriable, and only a device error fails it.

   Host tests:
   - a timed-out journal write or commit is retried and later commits succeed;
   - a device error still fails the journal.

## Amendment 2 (2026-10-30 00:46, lead): from the Codex review of the merged integration 11b

Implementer: Codex `gpt-6.1-sol`, effort `xhigh`.

- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-wgate2`, branch `wt/fx-wgate2` from `wt/integ11b` (`d1db6036b`). That base contains fx-wgate, fx-dosc-commit and its amendment 1, and the lead's merge resolution.
- **Review:** `build/lead-scratch/integ11b-review-0040.md` on the lead's tree. It is quoted here.

The review found the cache, FAT, VFS, mount and journal classification, the lock order and the journal ordering correct. Four findings remain.

1. **P1: an interrupted FAT update can be committed with mismatched copies.**
   - **Where:** `src/kernel/fs/fat.c:528` and `src/kernel/vm/dos_file_volume.c:25`. After the first FAT-copy write reaches the journal, a timeout or cancellation can stop `readsec()` before the second copy is written. The update returns and releases its writer turn, and nothing keeps the unfinished mirror update. The next lazy flush takes the turn and commits the partial records, so C: then mounts with `FAT_RO_COPIES`.
   - **Required:** keep the unfinished publication state. Complete or roll back the C2 group before any other commit is allowed, whether lazy, explicit or at seal.
   - **Tests:** an interruption between the two copy writes, then a lazy flush, then a power-cut reopen. The FAT copies must agree and the volume must stay writable.
2. **P1: a queue expiry still produces a fake device error.**
   - **Where:** `src/kernel/fs/blkreq.c:362` and `:650`. A healthy write that waits 30 s in the queue returns `FS_EIO` without issuing a command. If the worker processes the expiry before the waiter cancels, "device error wins" keeps that EIO, and the cache, FAT and journal latch a failure.
   - **Required:**
     - queue and admission expiry is a retryable timeout;
     - `FS_EIO` is reserved for real transport failure, quarantine or generation loss.

     Windows 98 IOS also separates queued requests from completion (IOS guide §6).
   - **Tests:** expiry before dispatch, with both worker/waiter orderings. Update the existing queue test, which still expects EIO.
3. **P2: nested journal scopes exceed the storage request's total budget.**
   - **Where:** `src/kernel/vm/dos_save.c:61` `save_request_enter()` always sets the deadline to now + 30 s, also inside an existing `dos_commit` scope (`dos_storage_request.h:35`).
   - **Required:** keep the remaining deadline of an existing storage scope. Only a DOS file scope gets a fresh storage budget.
   - **Test:** gate wait, timestamp publication and both journal barriers that together exceed 30 s.
4. **P2: a retryable lazy-flush failure reports data loss.**
   - **Where:** `src/kernel/vm/dosvm.c:2235` sets `info.data_loss=true` for every lazy-flush error, including a writer-turn timeout before any journal I/O, and a later successful flush does not clear it.
   - **Required:** keep transient flush debt separate, and report data loss only for confirmed loss or a device failure.
   - **Test:** a timeout followed by a successful lazy retry, with no loss reported.

**Rules:**
- Do not commit or stage. Never run QEMU, `systemd-run` or image builds.
- Run sequentially with `nice -n 19`:
  - `tests/host/dos/run_persistent_saves.sh`;
  - `tests/host/dos/run_file_api.sh`;
  - `discover -s tests/host -p test_dos_desktop_c.py`;
  - `tests.host.security.test_dos_identity`;
  - the storage/FS section of `scripts/test/host_kernel_tests.sh` (from "F2 native files use the same mkfs" to before "f9-01");
  - the dosvm section.
- Write the report to `build/codex/fx-wgate2-report.md`.

## Amendment 3 (2026-10-30 01:31, lead): from the Codex review of `1b389b180`

Implementer: Codex `gpt-6.1-sol`, effort `high`, in `/home/peronslayer/Desktop/CiukiOS-wt-fx-wgate2` (`wt/fx-wgate2`, HEAD `1b389b180`). The review is `build/lead-scratch/fx-wgate2-review-0124.md`. It found the four amendment-2 fixes correct; one P2 remains.

1. **P2: a cancellation by the waiter first hides generation loss or quarantine.**
   - **Where:** `src/kernel/fs/blkreq.c:542`. `blk_request_cancel()` retires a queued request as `EAGAIN` without checking that the device is still valid.
   - **Effect:** after generation loss or quarantine, the waiter-first order returns `-205` (`ETIMEOUT`), while the worker-first order correctly returns `-5` (`EIO`).
   - **Required:** queued cancellation shares the worker's pre-dispatch classification, and generation loss and quarantine take precedence.
   - **Tests:** add both orderings × both conditions to the ordering regression.
2. **Keep the reviewer's extra case as a regression.** A timeout injected during an actual repair write leaves the intent and the committed frontier unchanged, another task retries without deadlock, and the reopened volume stays writable.

**Rules:**
- Do not commit or stage.
- Run `tests/host/fs/test_blkreq.c` through its runner, `run_persistent_saves.sh` and `run_file_api.sh`, sequentially with `nice -n 19`.
- Report every non-zero exit with its first failing assertion.
- Append to `build/codex/fx-wgate2-report.md`.
