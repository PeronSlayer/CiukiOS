# fx-layout-exec: the native layout migration executor

Recorded 2026-11-15 (CET). Written in worktree `CiukiOS-wt-fx-layout-exec`
(branch `wt/fx-layout-exec`, on `wt/fx-layout` at `82b509681`) and ported
unchanged to `CiukiOS-wt-fx-layout-exec2` (branch `wt/fx-layout-exec2`, on
`wt/fx-layout` at `4989cc345`, after the acct, setup, dos and l5 merges); see
"Port to 4989cc345" below. It implements the
eight steps of "Item 1, round 4 state and executor design" in
`build/codex/fx-layout-report.md` under the lead decisions of 2026-11-15
(11:20, 12:00) in `docs/directives/fx-layout.md`. Nothing is committed.

## Sources

- [Microsoft, MoveFileEx](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexa)
  (read 2026-11-15): renames that cannot be made while the system runs are
  recorded durably (`PendingFileRenameOperations`) and performed at the next
  start "immediately after AUTOCHK is executed, but before creating any
  paging files", in the order they were issued; a directory is removed only
  when empty. Decision: the migration runs at boot, after the volume's
  integrity gate and before the boot log and the pagefile are opened
  (`native_migrate_hold`), from a durable request; Windows 98's
  `WININIT.INI` step (cited in `fs/update_boot.c`) is the same model and the
  update apply already follows it.
- [SQLite, Atomic Commit](https://www.sqlite.org/atomiccommit.html) (read
  2026-11-15), sections 3.5 to 3.11 and 4.2 to 4.6: the journal is durable
  before the first change, a journal found at open is replayed before any
  reader, and one small durable write is the commit point. Decision: the
  existing L2 intent journal is kept as it is (arm: record durable in four
  places; replay at mount before the ownership scan; receipt in the
  checkpoint); the commit point of the whole migration is one selector
  write.
- [Microsoft FAT specification, sections 6 and 7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
  (already the source of `docs/validation/fx-layout-loader.md`): a long-name
  set is valid only directly before its short entry with the matching
  checksum; a directory's identity is its first cluster and `..` names the
  parent. Decisions: a relocation is the removal and creation of one
  directory entry set plus the `..` link, never a copy; long-name slots
  without an entry are freed before a strict relocation
  (`fat_layout_orphans`); a parked directory keeps its first cluster, which
  is OWNER's object proof (`fs/owner.c owner_object_proof`).
- [Microsoft, Naming Files, Paths, and Namespaces](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
  (source of the earlier lanes): whole components, case-insensitive. The
  executor compares and orders names as the planner does.
- Repository: `docs/design/native-layout-contract.md` (records),
  `docs/validation/fx-layout.md` R3-4 and R3-10, `fx-layout-loader.md`,
  `fx-layout-acct.md` (read in `CiukiOS-wt-fx-layout`), the l5 lane's
  `build/codex/fx-layout-l5-report.md`, `docs/design/ciukios-update.md`.

Windows 98 has no layout migration; nothing here models a V86 session or NT
NTVDM.

## What runs, in order

1. **Trigger** (`fs/update_boot.c`, `fs/update_manifest.c`,
   `scripts/make_update.py build --layout-migration`). The manifest header
   line `capability=layout-migration=nlm1` is signed with the rest; kernels
   without the executor ignore it. After the apply, on a layout-0 volume, a
   kernel task waits until the version is confirmed (first desktop frame or
   `ciuki-update confirm`), then writes `/System/Update/MIGRATE.REQ`: a
   512-byte CRC-32 record `CMRQ` with the action, the volume identity (the
   one OWNER binds), the committed ACCOUNT and OWNER generations
   (`owner_system_generations`) and the version identity. It is written again
   when a generation changes during the session. `MIGRATE.BAD` (a refused or
   undone run) stops the requests until another update is applied.
2. **Boot** (`core/init.c`): `storage_init`, `native_migrate_boot`,
   `native_layout_boot`, `update_boot_service`. The boot log and the pagefile
   are not opened before the executor has returned (`fs/mount.c`).
   `fat_layout_probe` calls `native_layout_mount_recover` when it finds
   `NLAY`: the one armed intent is replayed there, before the ownership scan
   could reclaim a chain that is between two names.
3. **Start** (no journal, a valid request): the request's volume and
   generations must be the current ones; `native_layout_accounts` gives the
   profile roots; `bundled.lst` (staged beside the payload map by
   `scripts/native_layout_payloads.py`) gives the bundled program entries;
   `nl_plan_survey` is the dry run: views, first blocker, the number of
   journal records and the `nlmove-1` digest (identity inputs, then every
   relocation and merge in plan order). A blocker, or not enough free space
   for the journal, writes `MIGRATE.BAD`, removes the request and leaves the
   volume untouched. Otherwise, each as a complete file or not at all:
   `NATIVE.NEW` (the marker), `MIGRATE.RUN` (identity, digests, account map,
   bundled list), the previous kernel renamed to
   `/System/Rollback/System/VMM.NLM`, the park directory, and `NLAY` built
   under `NLAY.NEW` and renamed (one directory entry): the loader and the
   probe see it only complete. Log space is reserved, not zeroed.
4. **Moves**: `nl_plan_next` on the current tree after every step. `mkdir` is
   an ordinary FAT create and commit. `move` is one relocation intent
   (`fat_layout_relocation`, `nl_arm`, `nl_replay`). `rmdir` is a relocation
   of the emptied directory to `/System/Update/NLPARK/D<sequence>`: the
   inverse returns the same directory object. A target directory without a
   free slot run is grown by creating and deleting a full-length placeholder
   (removed again if a cut left it). The log always has room for the inverse
   of everything recorded and grows between two intents when a tree needs
   more than the dry run counted.
5. **Commit**: `native_layout_rebind(forward)`, `NATIVE.NEW` renamed to
   `NATIVE.LAY`, the anchor's attributes, checkpoint METADATA_READY with the
   marker digest, TRIAL_NEW, then the selector (layout 1): that write is the
   commit point. `native_activation.c` binds layout 1 when the marker is
   present and the journal is absent, or present and admitted for layout 1.
6. **Rollback** (request action 2 from `CIUKI_UPDATE_ROLLBACK`, or
   automatically when a step or the OWNER rebind fails): checkpoints
   ROLLBACK_REQUESTED and ROLLING_BACK, the marker renamed to `NATIVE.OLD`,
   every recorded relocation inverted last first with a fresh intent that
   refers to its forward record, then the files still below `/CiukiOS` (made
   during the trial) returned one by one to the layout-0 home of their path
   (`nl_plan_source`), emptied folders removed,
   `native_layout_rebind(inverse)`, checkpoint OLD, selector layout 0, the
   previous kernel's name restored, the journal renamed to `NLAY.OLD` and
   removed. After a requested rollback the kernel asks the loader for the
   previous version and restarts.
7. **Finalization** (request action 3, written when the next update is
   staged): CONFIRMED_NEW, FINALIZED, selector, journal and park removed,
   `VMM.NLM` deleted. The volume is then exactly a native install.

## Decisions

- **E-1, raw FAT under one reservation.** The executor works on the mounted
  `fat_volume` under the VFS namespace and drive reservation, as
  `log_directory` and the defragmenter do, and fences ordinary access only
  while it writes journal sectors (`nl_fat_fence`). The ACCOUNT/OWNER hooks
  take a kernel table, so they run between two reserved passes.
- **E-2, no second log.** The retained intents are the list of executed
  relocations (paths at 128 and 288, at most 159 bytes: the dry run already
  refuses longer names because a view row cannot hold them). Parking makes
  `rmdir` a relocation too, so the inverse needs nothing else.
- **E-3, the journal's log digest is a chain** and the adapter maps the
  pinned files by extents. With the round-2 code every arm read the whole
  log and every sector write walked every journal chain: quadratic in the
  number of relocations (a 104-relocation run did not finish in minutes on
  the host).
- **E-4, a failed run is undone, not left.** Errors of the device or of the
  journal itself stop the executor and withhold the volume (the next start
  resumes). Any other failure (no room, a name taken since the dry run, an
  OWNER refusal) inverts the run and boots layout 0 with the reason in
  `MIGRATE.BAD`.
- **E-5, identities.** `MIGRATE.RUN` holds the volume identity and both
  generations; the selector holds their digest, so `nl_open` refuses a
  journal presented with another identity, and the executor compares the
  volume before opening it. A journal that is not admitted withholds the
  volume (never served as layout 0 or 1).
- **E-6, the previous kernel is set aside**, not deleted, so that a
  requested rollback can still restore the previous version.
- **E-7, link and recent-list rewrites** stay in the profile service (l5:
  `acct_profile_fixup_at`, `.nlb` before-images). The executor's part of
  that handoff: the marker with the rows exists before the first client of a
  migrated volume; an inverse moves every file made during the trial,
  sidecars included, back with its folder and leaves the rows in
  `/System/Update/NATIVE.OLD` for the service's `nl_fix_rollback_file`;
  finalization is the removal of the journal. The consumer of `NATIVE.OLD`
  is not in this lane.
- **E-8, retired with the executor**: the cup=3 manifest and `nlplan-1`
  (`native_layout_update.*`, `native_layout_measure.*`,
  `scripts/native_layout_plan.py`), the round-2 coordinator
  (`native_migration.*`), the bundle tables and their readers
  (`native_layout_tables.c`, `native_layout_wire.c`, `native_views.*`,
  `native_folders.*`, `owner_layout.*`, `apps/accounts/native_layout.*`),
  the CBND storage kind and the `metadata` callback, with their tests.

## Limits

- An empty directory that only merged into an existing target is not
  recreated by the inverse when nothing was recorded for it; every emptied
  directory the planner removes is recorded (parked) and does return.
- Directories left empty below `/CiukiOS` are removed by the inverse, also
  ones a user created empty during the trial.
- A file made during the trial whose old home is taken, or whose path
  exceeds 159 bytes, stays where it is (below `/CiukiOS`, readable on layout
  0); nothing is overwritten or deleted.
- `native_layout_generations` (declared weak in `native_executor.h`) is not
  supplied by any lane yet: without it the executor checks the volume
  identity and records generations 0.

## Port to 4989cc345

The first executor worktree was based on `82b509681`; the deletions in it
(+597/-3946) are the E-8 retirement, not a revert: every removed file is
listed in E-8 and no executor file needs them. The port to `4989cc345`
applied the same diff with a three-way apply; the files the later lanes had
changed (`scripts/native_layout_migrate.py`,
`tests/host/test_native_layout_migrate.py`: the l5 recent-list move) already
held the executor's change. One later dependency on the retired readers
existed: l5's `tests/host/security/native_allocations_test.c` decoded
ACCOUNT's CTBL/CAFR allocation table (`apps/accounts/allocation_store.inc`)
through the kernel's `nl_table_read`. The kernel has no reader of that table
any more, so:

- **E-9.** `scripts/native_layout_schema.py` keeps the `allocation` (CAFR)
  and `table` (CTBL, CAFR rows only) specs as the independent oracle of the
  ACCOUNT writer, and `tests/host/security/test_native_accounts.py` checks the
  table with it alone; the C reader test is removed with the reader.

## Defect found by the rollback cut matrix (fixed)

The sampled rollback matrix failed at one cut point: a start cut after the
checkpoint `OLD` was durable and before the layout-0 selector was written.
The resumed start entered `rollback()` with state `NL_OLD`, and because
`NL_OLD` (1) sorts before every run state the test `state <
NL_ROLLBACK_REQUESTED` asked for the transition `OLD -> ROLLBACK_REQUESTED`,
which `nl_checkpoint_publish` refuses (`-EINVAL`). The executor stopped and
the volume was withheld at every later start: a machine that lost power at
that moment of a rollback could not boot the system volume again.

- **E-10.** `rollback()` asks for `ROLLBACK_REQUESTED` only from the states
  the journal allows it from (`PREPARED` to `CONFIRMED_NEW`, the same range
  as `nl_checkpoint_publish`); from `OLD` it only publishes the layout-0
  selector and retires the journal. The audit of every ordered comparison
  of journal states in `native_executor.c`, `native_layout.c` and
  `native_activation.c` found no other comparison that admits `OLD` by
  accident (`commit()` runs only from `PREPARED`, `MOVING` and
  `METADATA_READY`).
- Regression test `test_every_cut_of_the_rollback_end_resumes`
  (`tests/host/test_native_layout_executor.py`): every cut point, unsampled,
  of the rollback's last 2,500 device events (unbind, checkpoint `OLD`,
  selector, journal retirement, cleanup), through the harness's new
  `NLX_FROM` filter. It fails on the old code (cut after event 111588,
  volume withheld) and passes with the fix.

## Measured cost (host, 2026-11-15)

A scratch benchmark (not tracked) of the production sources at -O2 on the
fake device: a 14,716-entry layout-0 tree (302 relocations) migrates in
39.5 s and rolls back in 4.7 s; a 43,996-entry tree (794 relocations) in
293.9 s and 20.4 s. The forward cost grows with relocations times tree
size, because the plan is asked again from `/` after every step and the
raw-FAT `tree_next` scans a directory once per child. The executor shows
no progress on screen while it runs; both are open items before a run on a
large real volume.
