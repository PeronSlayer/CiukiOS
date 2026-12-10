# fx-resizeowner: a resized C: keeps the OWNER store, the accounts and logon

Directive: `docs/directives/fx-resizeowner.md` (in git history). Amends
`docs/validation/fx-diskresize.md` (Amendment 1).

## The defect, from the evidence

QEMU acceptance `acc-disk-resize` (integration head c4be50bc5, image
6c767cdb): D: moved right online, C: scheduled from 512 MiB to 1023 MiB, the
start-up resize succeeded (`[resize] start-up disk=0 result=0 ... records=195
runs=11`), all planted files intact, then

```
[owner] store unavailable volume=000008001234abcd fresh=0 error=-5; volume stays unmanaged
[accounts] first-boot step=orphans error=-5
[logon] screen unavailable
```

`finish_open(e, fresh=0)` (`fs/owner_system.c`) logs this line when
`owner_open` failed; `owner_service_bind` and `bind_policy` never ran. The
volume identity is unchanged (C: still starts at LBA 2048, serial 1234ABCD),
so `machine.sid` and the store header were accepted; the error comes from
`owner_open_resume`, whose loop calls the backend's `verify` for every live
record (`backend_verify`, `fs/owner_vfs.c`): the record's 32-byte proof must
equal `owner_object_proof` of the object at its path, otherwise `-EIO`.

The disk after the run (read in place, never written) shows why. The newest
committed store copy (`/CiukiOS/System/Security/Owner/store.0`, sequence 4,
1376 bytes) holds three profile records; their proofs are
`SHA-256("OWN2", serial, start=0, directory, first cluster)`:

| Record | Proof names first cluster | Directory's first cluster now |
| --- | --- | --- |
| uid 500 `/CiukiOS/Users/CiukiAdministrator` | 84897 | 80172 |
| uid 501 `/CiukiOS/Users/Guest` | 84924 | 80199 |
| uid 1000 `/CiukiOS/Users/CiukiUser` | 84951 | 80226 |

(The old values were recovered by searching the proof hash over every
cluster number; the root directory itself moved from its old cluster to
29287.) GNU parted's resizer renumbers every cluster of the volume when the
FAT grows and the data area starts later: `fat_construct_directory`
(libparted `fs/r/fat/resize.c`, vendored unchanged in
`third_party/parted-fatresize`) rewrites the first-cluster field of every
directory entry through `fat_op_context_map_cluster`. The file system stays
consistent, which is why fsck and every file hash passed; the OWNER store,
which names directories by cluster number outside the FAT, did not follow.

The same proof binds a file to its directory's first cluster and its slot
(`entry->parent`, `entry->index`). Windows documents the same physical
identity for FAT: "the file ID is generated from the first cluster of the
containing directory and the byte offset within the directory of the entry
for the file. Some defragmentation products change this byte offset ...
Thus, a FAT file ID can change over time"
([BY_HANDLE_FILE_INFORMATION](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/ns-fileapi-by_handle_file_information)).
On FAT there is no layout-independent object identity to switch to (NTFS keeps
a file ID until deletion; FAT has none, and the proof's first cluster is the
object identity the security contract asks for: "deletion/reuse of a FAT
directory slot must not retarget a retained reference",
`docs/design/user-security-kernel.md`). Dropping the cluster from the proof
would weaken a reviewed security check, so the store keeps it and the tools
that renumber clusters carry it along.

## Audit: every record that names the physical layout of a FAT volume

Sources read: `fs/owner*.c`, `fs/fat*.c/.inc`, `fs/native_*`,
`fs/storage_resize.c`, `fs/fatresize.c`, `fs/mount.c`, `fs/pagefile.c`,
`fs/scandisk.c`, `fs/shell_links*.c`, `fs/update*.c`, `core/blackbox.c`,
`core/bootstat.c`, `core/bootlog.c`, `vm/dosvm_image.c`, `vm/dos_save.c`,
`apps/accounts`, `sdk/libsetup/txn.c`, `src/boot/ciukldr`.

| Record | Binding | Before | Now |
| --- | --- | --- | --- |
| OWNER store records (`Owner/store.N`, `commit.N`) | directory proof: first cluster; file proof: parent cluster + slot | EIO after any renumbering: lock-out | rewritten by the resizer in its journal (`fs/owner_relocate.c`) |
| OWNER store not settled (active batch with staging trees, candidate checkpoint whose image carries root proofs, creator-root intent) | proofs of staging trees and checkpoint images | would fail recovery | resize refused, old layout kept ("account changes are still being recorded: restart once, then resize") |
| OWNER-bound directories under directory defragmentation (`fat_defrag_dirs.inc`) | same proofs | the defragmenter cloned trees to new clusters: same lock-out | pinned: a tree holding an OWNER directory is not moved (`fat_volume.pinned_dir`, `owner_system.c`) |
| System volume identity: first LBA << 32 \| serial (`owner_system_boot`, Setup `bootstrap.state`, `machine.sid`, `bootstrap.sid`, every OWNER and ACCOUNT record, CMRQ) | partition start | `validate` let the start of any partition move right: every record EIO | the start of the active partition (`fatresize.c` `validate`) and of the system volume (`storage_resize_locked`) cannot move |
| Crash recorder CBB1 (sector 8, 32-159), boot status CBS1 (sector 9) | sectors relative to the partition start, re-bound each boot | a moved start lost them (only the reserved count is carried, port note C1) | same refusal of a moved system start |
| Loader `partition_lba` (`ciukldr.asm`) during a replay of a moved boot partition | start LBA cached before the replay | stale start after an interrupted move | same refusal |
| `/System/Update/NLAY` layout-migration journal (`native_layout.c`) | absolute LBAs and before/after bytes of FAT and directory sectors; kept until FINALIZED for rollback | a rollback or replay after a resize finds other bytes: EUCLEAN, C: withheld | resize refused while the journal exists ("the folder layout change must be kept or undone first") |
| `CIUKIDF.LOG` defragmentation redo (`fat_defrag_compact.inc`) | FAT sector images, cluster numbers, cluster count, FAT size | replayed at the next writable mount: EIO, or stale FAT images written over a same-size layout | resize refused while its header is not empty ("an interrupted defragmentation must finish first: restart once") |
| Scheduled/interrupted FAT16 to FAT32 conversion (`CIUKINXT` at boot sector +128, `CIUKICVT` OEM) | partition start and length | stale conversion locator | resize refused ("a FAT32 conversion of this drive must finish first") |
| DOS base stamp `\SYSTEM\DOS\UNIFIED.VFY` (`dosvm_image.c`) | image first cluster, directory cluster, slot | stamp rejected, whole base hashed again in the background | relocated in the journal when it matched the old layout |
| Start-up placement log `CIUKIST.LOG` (`fat_startup.inc`) | serial, parent cluster, slot, first cluster | records stop matching (`startup_match`) and are ignored | unchanged: advisory, rebuilt by use (as Windows rebuilds its prefetch layout) |
| Pagefile extents (`pagefile.c`) | mapped again every boot, never trusted across a reboot | not affected | unchanged |
| Boot log, shell links, update/OTA state, ScanDisk request, DOS save journals, DOSBOOT.CFG | paths, content hashes, guest-disk LBAs | not affected | unchanged |
| Win32 file IDs (`vfs.c`, parent << 32 \| slot) | volatile, as Windows' FAT file IDs | not persisted by CiukiOS | unchanged |
| Autoplay preference key (`media_dev.c`) | serial and total sectors of removable media | removable volumes only | unchanged |

Data volumes (D:) carry no OWNER store, policy binding or crash recorder;
the record services run for every resize and find nothing to do there.

## Decision

The directive's second option, matching how libparted treats the directory
entries it rewrites itself: a record bound to the layout is rewritten by the
resizer inside the same journalled transaction; a recovery record whose
replay is still due refuses the resize, leaving the old layout untouched.

- `fatresize_services` gained `check_records` and `relocate_records`
  (`fs/fatresize.h`). `check_records` runs before anything is written (ahead
  of ScanDisk). `relocate_records` runs after libparted built the new file
  system and before the journal is placed; its `write_new` goes through
  `fr_io_write`, so a write to a sector the old file system uses is held and
  committed with the resize journal, any other lands in space the old file
  system does not use. A power cut leaves the old layout with the old records
  or the new layout with the new records; the loader's and
  `fatresize_boot`'s replay need no change.
- OWNER relocation (`fs/owner_relocate.c`): both committed copies of every
  store (`/System/Security` and `/CiukiOS/System/Security`) are read from the
  old file system with their marker and header digests. A record whose proof
  matches its path in the old file system receives the proof of the same
  path in the new one (same kind; same slot for files; the start convention
  the proof was made with, 0 for the kernel's partition views). A proof that
  did not match before the resize is kept as it was, never laundered; a path
  missing after the resize refuses the resize. The copy's header digest and
  commit marker digest follow, and the bytes are rewritten in place (same
  length) only after the new copy was checked to hold exactly the old bytes.
  The store sequence does not change.
- Reader: `fs/fatview.c`, a bounded read-only FAT16/FAT32 path reader (long
  names and 8.3 aliases, ASCII case-insensitive) with the FAT driver's entry
  identity, over the view's sector callbacks.
- Defragmentation: `defrag_directory_step` asks `fat_volume.pinned_dir` for
  every directory of the tree it would clone; OWNER (`owner_system.c`)
  answers from the open store's proofs, and pins every directory while a
  store exists but is not open (recovering or unreadable). The drive is
  reserved during the step, so no proof is taken of the tree meanwhile.
- The start of the active partition and of the system volume cannot move.

Sources: GNU parted 3.6 `libparted/fs/r/fat/resize.c`
(`fat_construct_directory`) and `context.c` (`fat_op_context_map_cluster`),
vendored in `third_party/parted-fatresize` (upstream
https://git.savannah.gnu.org/cgit/parted.git/tree/libparted/fs/r/fat?h=v3.6);
Microsoft FAT32 File System Specification 1.03 (BPB, FAT32 entries, long-name
entries and their short-name checksum,
https://download.microsoft.com/download/1/6/1/161ba512-40e2-4cc9-843a-923143f3456c/fatgen103.doc);
Microsoft, BY_HANDLE_FILE_INFORMATION (FAT file IDs, linked above);
Microsoft, Shrink a Basic Volume ("shrink the existing partition from the end
of the volume", unmovable files limit it:
https://learn.microsoft.com/en-us/windows-server/storage/disk-management/shrink-a-basic-volume).

## Tests

`tests/host/security/test_resize_owner.py` (in `host_fs_tests.sh --diskresize`
and the full run's `diskresize` group). C: is a 300 MiB FAT32 partition at LBA
2048 provisioned by the production ACCOUNT service and kernel OWNER (H15
harness, `retry:allocation`, the build_image ready seed), with a DOS base and
its verification stamp. The resizer is the host tool with the production
record services; the H15 harness then mounts the partition through
`blkpart` (file-system sector 0, as storage does) and requires the OWNER store
open, the policy bound, every profile verified (`security_owner_verify`) and
the account database available (`resize:reopen`).

- extend 612352 -> 1267712 sectors (the FAT grows, every cluster renumbered):
  opens; the DOS stamp matches the new entry. Negative control without the
  record services (`norecords`, the code of the failed run): `attach=-5`,
  FAILED, the stamp stale.
- shrink 612352 -> 550912 sectors with relocation: opens.
- power cut after each of the 164 device writes of the extend, cache lost,
  kept and torn (492 cuts), each followed by the start-up replay: old or new
  layout, the store and accounts open and the stamp matches every time
  (369 old, 123 new); an old outcome is resized again and opens.
- directory defragmentation with the pin: opens; without it
  (`resize:defrag-unpinned`, the code before) `attach=-5`.
- refusals with the disk unchanged (SHA-256 of the image): boot partition
  start moved, `CIUKIDF.LOG` redo pending (an empty log does not refuse),
  `/System/Update/NLAY`, `CIUKINXT`, an OWNER store with a candidate
  checkpoint.

## Still to show on QEMU

`acc-disk-resize` on an image with this change, after the start-up resize:
`[resize] records owner_proofs=6 unchanged=0 dos_stamp=1 result=0` (three
profiles in each of the two committed store copies; `dos_stamp=0` if the DOS
base had never been verified before the restart) before
`[resize] start-up disk=0 result=0`, then
`[owner] store open volume=000008001234abcd fresh=0 profiles=3 ...`,
`[owner] system volume C: policy bound (managed rules, OWNER lease)`,
`[accounts] open; account database available`, the logon screen, no
`[owner] store unavailable`, and `[dosvm] image verify result=verified
source=stamp` instead of a `stage=start` re-hash of the base. A second case
worth adding to the acceptance list: Defragment C: (directories included),
restart, the same `[owner]`/`[accounts]` records.
