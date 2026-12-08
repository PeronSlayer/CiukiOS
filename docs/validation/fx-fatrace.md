# fx-fatrace: FAT directory reads during a concurrent name change

Directive: `docs/directives/fx-fatrace.md` (upd13t, `acc-indexed-ddraw-640`, image 240d8460, commit 9d145f6e5).
Recorded 2026-12-08 19:35 CET. Host evidence only: under the directive, no QEMU was run and no image was built.

## Defect

On the first logon the desktop task seeds the Start menu (`apps/desktop/start_layout.h` `sh_seed_start_menus`,
fx-gta3). For each record it calls `sh_seed_record_check`, which does a `stat` of
`<profile>/Settings/start-menu-*.seed`. In the failing run that stat got `-FS_EILSEQ` (84). The seeding then
stopped after 61 of 67 entries (`start-scan ... entries=61 error=-84`), and the desktop showed "Illegal byte
sequence (84)". The partition (`build/lead-scratch/fatrace/part.img`) is consistent: the read saw the folder
while it was changing.

## How readers and writers are ordered (before this item)

- **Writers.** A FAT mutation runs as a transaction on a private view (`fat.c` `transaction_run`). Each
  `barrier()` inside it publishes the view's sectors to the shared cache under the volume guard
  (`transaction_publish`) and increments `mutation_sequence`. One name change publishes more than one state:
  - create (`publish_names`): the long-name slots, then the short entry, so a crash never leaves a short entry
    without its long name;
  - unlink (`unlink_entry`): the short entry (0xE5), then the long-name slots;
  - same-folder rename: the freed slots and the new long-name slots, then the short entry;
  - cross-folder rename and replace: unlink first, then the new name.
- **Unguarded readers.** `FAT_TX_LOOKUP`/`FAT_TX_NEXT` read without the guard. At retirement they are accepted
  if `mutation_sequence` is unchanged or every sector they read is still resident and identical
  (`reads_current`).
- **Guarded readers.** `vfs_dir_walk_locked` → `dir_cached` reads cache-only sections under the guard, resumes at
  a settled position (f1-93b), and keeps a walk hint (`fat_dir_hint`, fx-bigfolders).

Both kinds of reader see one consistent published state. Nothing kept them from seeing a state *between* two
publications of the same name change. Under `strict_names` (the policy volume C:, set by
`security_policy.c:170` and `owner_vfs.c:306`), `next_entry` returned `-FS_EILSEQ` for any long-name sequence
not followed by a matching short entry, including the create's first step and the unlink's first step. Without
strict names the same intermediate state produced an 8.3 alias (`START-~1.G20`) as if it were the entry's name.
`native_layout_fat.inc` also toggled the shared `v->strict_names` around single calls.

## Reference behaviour (sources)

- **Linux vfat**, `fs/fat/namei_vfat.c`
  (https://raw.githubusercontent.com/torvalds/linux/master/fs/fat/namei_vfat.c, read 2026-12-08):
  - `vfat_lookup`, `vfat_create`, `vfat_unlink`, `vfat_mkdir`, `vfat_rmdir` and `vfat_rename` each take
    `mutex_lock(&MSDOS_SB(sb)->s_lock)` and release it at `out:` (`mutex_unlock(&MSDOS_SB(sb)->s_lock)`).
  - `vfat_add_entry` builds every slot (`vfat_build_slots`; `(*nr_slots)++` adds the short entry) and makes one
    `fat_add_entries(dir, slots, nr_slots, sinfo)` call; every caller drops `s_lock` only after it returns.
  - A lookup therefore never runs between the slots of one change.
- **Linux VFS locking**, `Documentation/filesystems/locking.rst`
  (https://raw.githubusercontent.com/torvalds/linux/master/Documentation/filesystems/locking.rst):
  - `i_rwsem(inode)` table: `lookup: shared`, `create: exclusive`, `unlink: exclusive (both)`,
    `mkdir: exclusive`, `rename: exclusive (both parents, some children)`;
  - "`->iterate_shared()` is called with i_rwsem held for reading".
- **Microsoft FAT specification 1.03** ("FAT: General Overview of On-Disk Format", 6 December 2000, mirror
  https://www.cs.fsu.edu/~cop4610t/assignments/project3/spec/fatspec.pdf; original
  https://download.microsoft.com/download/1/6/1/161ba512-40e2-4cc9-843a-923143f3456c/fatgen103.doc), page 27–28 and
  "FAT Long Directory Entries":
  - "A long entry never legally exists all by itself. If long entries are found without being paired with a
    valid short entry, they are termed orphans."
  - "Values for LDIR_Ord must run from 1 to (n OR LAST_LONG_ENTRY). If they do not, the long entries are
    'damaged' and are treated as orphans by the file system."
  - "If any of the check sums in the set of long entries do not agree with the computed checksum of the name
    contained in the short entry, then the long entries are treated as orphans."
  - "If the file is deleted, then the long name is simply orphaned."
- **Windows 98 Resource Kit**, chapter 10 (`build/rskt/wrkc10_7.htm`, the owner's local copy):
  "The Installable File System Manager (IFSMGR) receives all INT 21 calls and determines which file system
  driver should receive the call to process it." VFAT is that driver for hard-disk volumes. The Resource Kit
  does not describe IFSMgr's volume serialisation.

Not obtained:
- Linux `fs/fat/dir.c` (`fat_parse_long`, `__fat_readdir`): raw.githubusercontent HTTP 429, git.kernel.org
  HTTP 403, and elixir served only its version sidebar.
- `Documentation/filesystems/directory-locking.rst`: HTTP 429.
- The Windows 98 DDK IFSMgr notes: no copy available here.

The claim that IFSMgr serialises a VFAT volume like Linux's `s_lock` is the directive's; no primary source for
it was read in this item.

## Decision

The reference systems keep a reader out of a name change (Linux: `s_lock` for the whole operation). CiukiOS
keeps its optimistic readers. Instead, every intermediate state that a CiukiOS name change publishes now
decodes as the state before or after the change:

- **Rule A (`fat.c` `next_entry`, `fat_census.inc`).** Long-name slots that end at a free slot (0xE5), the end of
  the directory (0x00), a volume label or the first slot of another long name own no entry and name none. They
  are skipped and counted (`lfn_orphans`/`lfn_invalid`), under strict names too, as the specification's
  orphans.
  - These are exactly the create's first step (the name is not there yet: before) and the unlink's first step
    (the name is gone: after), and the same slots that a crash between those publications leaves on disk.
  - Strict names still return `-FS_EILSEQ` for a live short entry directly behind long-name slots that are not
    its own valid long name. That entry would otherwise be reported by its alias, and no CiukiOS publication
    produces this state (rule C).
- **Rule B (`next_entry`).** A step whose first slot continues the slot before its cursor started inside an
  entry whose slots began before the cursor. That entry was written after the earlier step passed the place,
  so it is skipped. POSIX `readdir` may omit an entry added during a listing; it is never reported by its alias
  or as damage.
  - The slot before the cursor comes from the walk's last slot, or is read once. `walk_end` now keeps the
    position of that slot's cluster, so a resumed step never walks the chain from the start (w32bigfind
    `worst_call_decodes=2`).
- **Rule C (`fat.c` `fat_rename` / `publish_names(in_place)`).** A same-folder rename publishes the freed slots,
  the new long-name slots and the short entry in one publication. It starts with an empty publication, so the
  four-sector chunk limit never splits its at most 21 slots (three sectors). Readers see the old name or the new
  one.
- **Per-call policy (`native_layout_fat.inc`).** The relocation uses `lookup_policy(..., true)` and
  `make_alias_policy(..., true)`. The shared `strict_names` is never toggled.
- **Recorded positions (`fat.c` `startup_entry_at`).** `fat_defrag_startup_step` reread a recorded file by starting
  `fat_next` at its short-entry index. Every created file has a long name (`fat_create_hint` always writes one), so
  under rule B that start lies inside the entry. The step now reads that slot directly, with the alias result and
  the stale-index bound `fat_next` had. Every other cursor is a step end (posixpath readdir, `vfs_find_*`, the DOS
  FindNext DTA cursor, `dos_save_versions` `index+1`).

## Class audit

| Reader | Volume / concurrency | Protection after fx-fatrace |
| --- | --- | --- |
| `fat_lookup` / `lookup_policy` (stat, open, path walk; posixpath `px_fat_transaction_locked`, vfs `vfs_fat_transaction_locked`) | shared, concurrent writers | unguarded transaction validated at retirement + rules A–C |
| `fat_next` / `fat_next_dos` (find-first/next, DOS find) | shared | same; rule B for a resumed cursor |
| guarded `dir_cached` (`vfs_dir_walk_locked`: posixpath readdir, Files) | shared, under the guard between publications | rules A–C; settled resume unchanged; hint per rule B |
| `alias_pass` / `make_alias` (create, rename) | the writer's own view | rules A–C, per-call strict |
| logical providers (`vfs.c` `logical_once`: DOS VM drives, ISO views, the DOS save store) | shared, VALIDATE windows | same decoder (rules A and B). **Not rule C** (review F3, 2026-12-08): each 32-byte slot is written separately and the lock is released between them, so a reader can still see a half-done rename there; follow-up fx-fatreplace |
| background census (`fat_census.inc`) | shared, incremental | rule A; strict error only for slots right before a live entry |
| native layout relocation (`native_layout_fat.inc`) and executor (`native_executor.c:412`, EILSEQ → `fat_layout_orphans` retry) | fenced: `nl_fat_fence` refuses while any transaction exists and makes the volume read-only | per-call strict (no shared toggle). Debris no longer raises EILSEQ, so the retry runs only for genuine damage |
| owner VFS digest (`owner_vfs.c:130`, `vfs_find_first/next`) | shared (strict volume) | through `fat_next` (rules A–C); a change during the digest alters its proof, as before |
| mount, startup log, `hardware_check_storage`, `program_tree`, dosvm owner FAT, DOS titles, DOS save store | private or not yet shared volume | no concurrent writer |
| ScanDisk, defrag (incl. `fat_defrag_startup_step`), convert | exclusive: refused while a transaction is in flight, or under the maintenance reservation | no concurrent writer; the startup step reads recorded slots with `startup_entry_at` |
| `fatview.c`, `cdview.c` (El Torito image view), ISO 9660/UDF, NTFS (`fs_ro`) | read-only, separate code | no FAT writer |
| **replace-rename (`fat_rename_replace`, atomic save `sh_write_atomic`)** | shared | **open**: between unlinking the replaced file and publishing the new name, a `stat` of the target returns ENOENT (neither before nor after). Decision for the lead |

A cross-folder rename is consistent for any single name: the old name is gone (after) before the new one
appears (before). Only a listing of both folders can see the file in neither.

## Tests

- `tests/host/fs/test_fat_dirrace.c`: two writers (create `*.seed.g20-44`, rename to `*.seed`, unlink, mkdir and
  rmdir in the same folder) against three readers (stat of a missing record, stat of stable long names,
  find-first/next listings) on a delayed fake disk. Run strict and lenient, and finish with `fsck.fat -n`.
  - Before (HEAD fat.c): strict 300 rounds `eilseq=632`, lenient `alias=113`, both FAIL.
  - After: both PASS, 0 EILSEQ, 0 aliases, 0 unknown names, `fsck.fat` clean.
- `tests/host/fs/test_fat_lfn_states.c`: every intermediate slot layout of unlink, create and in-place rename,
  crash debris shapes, checksum and startless runs before a live entry (strict EILSEQ, lenient alias),
  readdir resume inside a new entry, and short names only. Before: FAIL at the first create intermediate.
  After: `checks=37` PASS.
- Host FS groups rerun on the final code: see `build/codex/fatrace-report.md`.

## Review corrections (lead, 2026-12-09)

The independent review (`build/lead-scratch/fatrace-review.md`, verdict SHIP) corrected two statements:
- the logical-provider row above: rule C does not hold there (F3);
- leftover long-name pieces from a crash do not last "until ScanDisk". CiukiOS ScanDisk skips them
  (`scandisk.c:284`), so they stay; an 8.3-only entry written right after them can bring EILSEQ back (F4).

The replace window (F1), the torn two-sector rename (F2), the ScanDisk repair of long-name debris (F4) and the
6 KiB dirty-limit assertion (F5) go to the directive fx-fatreplace.
