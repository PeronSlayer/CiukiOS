# fx-ntfslog: NTFS `$LogFile` replay, ported from Linux ntfs3

Directive `docs/directives/fx-ntfslog.md` (2026-12-19 18:15; owner decision:
an unclean volume is replayed as Windows and Linux do instead of being opened
read-only). Host evidence only: no QEMU, no image build.

## Sources

- **L1** Linux stable **v6.12.123**, `fs/ntfs3`, fetched from
  `https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/fs/ntfs3/<file>?h=v6.12.123`
  (local copies in `build/codex/upstream/v6.12.123/`, not tracked).
  `fslog.c` of v6.12.118 is byte-identical. SHA-256 of the files used:

  | File | SHA-256 |
  | --- | --- |
  | `fslog.c` | `b2a226156273b48525885f3da1d28fdd82f7610043eb52ff3996bab3af24fb70` |
  | `ntfs.h` | `2f726726dddd495e954be3f9331f2ff817f50e6ee06a5097aff089595f534699` |
  | `ntfs_fs.h` | `fa67bce6cd538530310a14b84de6bc14e9f650916b72b4a959d645c2461812fb` |
  | `fsntfs.c` | `ff45f324a87f91d9d868e0d2f28c19740a29171131399d9dc66564cfec15214e` |
  | `record.c` | `503f3231b4705213f0603f6a68a420fddb59774f1f735ceabd7d5d8979ed529b` |
  | `run.c` | `d4ad8cfddc2cacabe8a993e238f0c5243df71bfcfa966e8ca903c6d2dd4a721b` |
  | `frecord.c` | `cfb94782620633b73993a107a6275c544d7921e6f15886b82b7ed5c950a11772` |
  | `attrlist.c` | `7554f025cffceddd0c31d46dd4574b30b29d6e131a65a81fe9e46307ecc2da00` |
  | `bitmap.c` | `e79f1c989e02176ba099acb22af75fc31c6dcfc69c04fa28ec7e8fd290f6d620` |
  | `upcase.c` | `daad6dc03944129302bb9a4988976a7241a18071f4824fa4cdf34f64696e4acd` |
  | `super.c` | `9430955c700de95234fa41908575df58e3e70d24a5a2b1174a70a36fdc223dc8` |
  | `inode.c` | `ee70167bef96ec89bd495381a950be430a9168c5313fd239845fca460f518f6f` |
  | `index.c` | `95b285460787dabf927b38e6deabdd66cf1573a97eae79deb0668764672ecc29` |
  | `attrib.c` | `6234794eded9719973ff41ab2a6c4db9870edc8408dd5a462737a439e64f72b5` |
  | `debug.h` | `09a01e528f66a10d60ad461c34fe8ffb0efe7129779953979dffd42dac5d06cb` |

- **L2** the `ntfs_iget5` error rule across ntfs3 releases, `fs/ntfs3/inode.c`
  from `https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/fs/ntfs3/inode.c?h=<tag>`
  and torvalds `master` (fetched 2026-12-19): v6.1 marks nothing; v6.6,
  v6.8 and v6.10 `if (IS_ERR(inode) && name) ntfs_set_state(..., NTFS_DIRTY_ERROR)`
  (v6.10 line 545); v6.12 (L1 line 565) and v6.15 `if (IS_ERR(inode))`;
  master marks every error except a missing alternate data stream. See D11.
- **S1, S4** of `docs/validation/fx-ntfsbeta.md` (ntfs-3g 2026.9.28 and the
  hibernation-file header rule) for the hibernation comparison below.

## What ntfs3 does (the reference)

- Mount (`super.c` `ntfs_fill_super` 1322-1351): `$LogFile` is loaded and
  `ntfs_loadlog_and_replay` runs on every mount. A replay that fails sets
  `NTFS_FLAGS_NEED_REPLAY`: a read-write mount is then refused ("failed to
  replay log file. Can't mount rw!"), a read-only one continues. A volume
  marked dirty afterwards is refused read-write without `force`.
- `fsntfs.c` `ntfs_loadlog_and_replay` 276-347: `$LogFile` of 4 GiB or more
  is refused; `$MFT` is loaded (its mirror when that fails), `log_replay`
  runs, the device is synced; unless the replay must be repeated or the
  mount is read-only, the whole log is then filled with 0xFF.
- `fslog.c` `log_replay`: log versions 1.0, 1.1 and 2.0 (4212-4224); the
  restart area, the checkpoint tables (transactions, dirty pages, attribute
  names, open attributes), the analysis pass from the checkpoint, the redo
  pass from the oldest dirty page LSN, the undo pass of every transaction
  still active, then `end_replay` writes a clean restart area (no client in
  use, `RESTART_SINGLE_PAGE_IO`/clean flags). Records that disagree with the
  volume (`dirty_vol`) are skipped and the volume is marked
  `NTFS_DIRTY_ERROR`.
- Read-only mounts (`is_ro`, 3910, 4902, 5338; `-EROFS` 2208, 2267, 5425):
  the analysis runs; if anything is to be redone or undone the replay stops
  before any write and sets `NTFS_FLAGS_NEED_REPLAY`; nothing is written.
- Hibernation: ntfs3 has **no** hibernation check. `hiberfil.sys` is not
  looked at, and a version 2.0 log (Windows 8 and later fast startup) is
  replayed like 1.x. ntfs-3g refuses both ("Windows is hibernated" and
  "Metadata kept in Windows cache", fx-ntfsbeta S1).
- ntfs3 writes no compensation log records during undo: a replay cut during
  its undo pass undoes again on the next mount.

## What CiukiOS does

`src/kernel/fs/ntfs_fslog.c` (one translation unit) with
`ntfs_fslog_replay.inc` (L1 `fslog.c`, the whole file),
`ntfs_fslog_layout.inc` (L1 `ntfs.h` lines 22-816) and
`ntfs_fslog_support.inc` (the 39 whole functions of `upcase.c`, `run.c`,
`record.c`, `attrlist.c`, `frecord.c`, `attrib.c`, `fsntfs.c`, `bitmap.c`
and `inode.c` that `log_replay` calls, each preceded by its origin and line
range). `ntfs_fslog.c` supplies the kernel interfaces those use
(allocation, buffer heads, the inode cache, the block device) and the
`super.c` mount order up to the replay. Interface:
`src/kernel/include/ciuki/ntfs_fslog.h` (`ntfs_fslog_replay`, a report with
the outcome `clean`, `replayed`, `needs_replay`, `hibernated` or `failed`).

**Call site** (`ntfs_fs.c` `mount_ntfs`, the only change outside the replay
unit): when the read-write mount of a device with durable writes is refused
with `NTFS_RO_RECOVERY_REQUIRED`, `replay_log` runs the replay through the
library's read/write/flush callbacks and page source; if it reports
`replayed`, the read-write mount is tried again. Otherwise the mount goes on
as before (fx-ntfsbeta's read-only fallback with its reason code). The
replay is a weak reference: host builds of the adapter without the unit keep
the old refusal; the kernel links it (`build_kernel.py`
`check_weak_resolved`). One log record per replay:
`[ntfs] log replay: outcome=... error=... redo=... undo=... undone=...
staged=... sectors=... dirty=... peak_kib=...` and, when set,
`[ntfs] log replay: <message>`. Removable and fixed disks take the same
path. A device without durable writes, or Setup media, never reach the
replay (read-only mount as before).

### Decisions

| # | Point | ntfs3 | CiukiOS | Why |
| --- | --- | --- | --- | --- |
| D1 | When to replay | every mount | only when `ntfs_ro.c` reports recovery required (a client in use, no clean flag) | a clean log is left byte-identical; no write on a clean volume |
| D2 | Read-only | analysis, no write, `NEED_REPLAY` | the same (`read_only` volume: no write callback is ever called; outcome `needs_replay`) | ntfs3 reference (directive 2) |
| D3 | Hibernation | not checked | `hiberfil.sys` in the root holding an image (shorter than 4096 bytes or a nonzero byte in its first 4096, the `ntfs_ro.c` rule) or a version 2.0 log: outcome `hibernated`, nothing written | directive 3 "nobody writes a hibernated volume" conflicts with "follow ntfs3 exactly": **decision for the lead** |
| D4 | Undo pass | undo writes go straight to disk; a cut undoes again | when every undo action of the open transactions is absolute (`ciuki_undo_absolute`: the same result applied twice) as ntfs3; otherwise the volume is marked dirty, the clean restart area is written, then the staged undo writes | without compensation records a second undo of an index insertion, attribute creation or record deallocation corrupts the volume; with staging a cut leaves either the old log (replayed again) or a volume marked dirty (chkdsk), never half undone and clean |
| D5 | Filling the log with 0xFF | front to back | from the end back to the third page, then both restart pages in one request | a cut never leaves a first page of 0xFF over a log that is not (`ntfs_ro.c` refuses that) |
| D6 | `NTFS_DIRTY_ERROR` | `ntfs_set_state` does nothing when the volume is already dirty | remembered (`error_marked`): the dirty flag a staged undo set is then not cleared | otherwise an inconsistent record during a staged replay ended with a clean volume |
| D7 | `$MFTMirr` | copied after the undo pass (`undo_action_done`) and at sync; at unmount `$MFT` record 3 is written before the mirror | also copied before staged undo writes; the final clear of the dirty flag a staged undo set is written to the mirror first, then to `$MFT` | the mirror matches the redo writes even when the volume was already dirty; a cut during the final clear leaves `$MFT` dirty (chkdsk), never a clean `$MFT` beside a mirror saying dirty (found by the cut test) |
| D8 | Memory | `kmalloc` | the library's page source, the same budget as the mount; a failed allocation fails the replay with nothing written past the point reached | kernel heap rules |
| D9 | Damaged logs | several offsets and counts read from the log are used unchecked | checked; the replay fails (outcome `failed`, the old log kept) | a damaged log must not read or write outside the replay's buffers; table below |
| D10 | Failures `log_replay` absorbs | the undo pass drops `do_action`'s result (L1 `fslog.c` line 5305: the next `read_next_log_rec` overwrites `err`); an attribute that cannot be loaded is rebuilt from the log (`fake_attr`) | the glue remembers a failed allocation (`alloc_failed`) and a failed device read or write (`io_failed`); `ciuki_undo_begin` and `ciuki_restart_begin` then return -ENOMEM or -EIO, so the clean restart area is never written; the result `log_replay` returned is reported instead of a generic -EINVAL (`replay_err`) | found by the transient test (a failed index-block write of the undo pass, the log then declared clean with the volume not in its committed state) and the allocation test (a failed allocation skipped redo actions and the replay reported `replayed`) |
| D11 | `ntfs_iget5` failing | v6.12: any failure marks the volume `NTFS_DIRTY_ERROR` | the v6.6–v6.10 rule (L2): only a lookup by name marks it | `log_replay` opens files by reference and handles a record it cannot read (`fake_attr`, `skip_load_parent`); with the v6.12 rule a file the log created, whose record never reached the disk, left every such replay with the volume marked dirty and the read-write mount refused (95 of the prefix test's cases) |
| D12 | Writing staged sectors | (no staging) | each run of consecutive staged sectors is one write request (`ciuki_ovl_commit`, gathered in the 64 KiB fill buffer); a failed final clear of the dirty flag leaves the report saying dirty | one request per sector split a 1 KiB `$Volume` record over two requests: a lost or failed second request left a torn record that no replay repairs (found by the transient and cut tests). A request is the unit the cut model loses or keeps; a real disk may still tear a multi-sector request, which the update sequence detects |

### Every change to upstream code

All marked `CiukiOS:` in place.

`ntfs_fslog_replay.inc` (`fslog.c`):

1. The 8 `#include` lines are removed; `check_index_header` and
   `log_replay` are `static` (one translation unit).
2. Hooks: `ciuki_count_action` in `do_action` (report counts);
   `ciuki_undo_begin` at `do_undo_action` (D4); `ciuki_restart_begin` /
   `ciuki_restart_end` around the clean restart area in `end_replay`;
   `ciuki_replay_out` at `out` (drops staged writes of a failed replay,
   records `set_dirty` for D6).
3. `alloc_rsttbl_from_idx`: the walk for the free-list predecessor fails
   when the list ends, leaves the table or loops (upstream: unbounded walk).
4. `find_client_next_lsn` (`check_undo_next`): an undo or previous chain
   must go back in the log; a later LSN fails (upstream: a damaged log could
   loop the undo pass).
5. `read_log_page`: an update sequence that does not match marks the page
   BAAD. Upstream ignores the result of `ntfs_fix_post_read`, which never
   marks the page itself, so a page torn by a power cut was read as valid
   (found by the torn-tail fixtures: a garbage record header sent the reader
   past the end of the log).
6. `ciuki_rt_offset_ok` (new helper): a table offset names a whole entry
   after the header, inside the table, on an entry boundary. Used for the
   redo pass's attribute (upstream checked only the end), the undo pass's
   attribute (upstream: no check; also the entry must be allocated and
   opened), the attribute names dump (a name must belong to an entry), and
   the dirty page walk (an offset that is no entry is skipped like a free
   entry; upstream read it unchecked).
7. `check_log_rec`: a transaction id and an attribute offset below the
   table header fail (the modulo checks wrapped: 8 passed); the redo and
   undo data must lie inside the record.
8. Checkpoint loads: the table header must lie inside its record (upstream:
   `rec_len - redo_off` underflowed); the transaction table's entries must
   be `TRANSACTION_ENTRY` and the open attribute table's the size the log
   version implies (0x28 or 0x2C), as `check_log_rec` assumes;
   `check_dp_table`: an entry holds at least one LCN (the analysis pass sizes
   new entries from the table's entry size, which underflowed).
9. `check_rstbl`: the table's count must equal its allocated entries.
   `enum_rstbl` stops at a zero count, so an allocated entry it never visited
   kept the pointer bytes read from the log and the passes used them (found
   by the record fuzzer).
10. Version 0 dirty page tables: the conversion reads `0x24 + 8 * lcns`
    bytes (`DIR_PAGE_ENTRY_32`), so the bound uses 0x24 (upstream 0x20); a
    table that cannot be converted fails the replay (upstream returned
    success with nothing replayed and the log was then discarded).
11. `OpenNonresidentAttribute` in the analysis pass: the entry offset is on
    an entry boundary and the copied entry lies inside the record.
12. The analysis pass forms a transaction entry address only inside the
    table (upstream formed it first; an address overflow).
13. `check_attr`: an attribute is quad-aligned and its whole header lies in
    the record before a field is read (upstream read up to 0x40 bytes past a
    record); `check_file_record`: the first attribute is quad-aligned.
14. Index root actions (`AddIndexEntryRoot`, `DeleteIndexEntryRoot`,
    `SetIndexEntryVcnRoot`, `UpdateFileNameRoot`, `UpdateRecordDataRoot`):
    the attribute at the record offset is checked to be the index root
    before its header is read (upstream checked after reading, at any
    record offset); `AddIndexEntryRoot` / `AddIndexEntryAllocation`: the
    redo data holds the entry header before its size is read.

`ntfs_fslog_support.inc`: every function `static`; `run_unpack` with
`RUN_DEALLOCATE` returns `-EINVAL` (`ni_delete_all` is not ported and the
replay never passes it); `ntfs_loadlog_and_replay` keeps the result of
`sync_blockdev` (upstream ignored it) and does not call `invalidate_bdev`
(no page cache); `ntfs_iget5` marks the volume with an error only for a
lookup by name (D11). `ntfs_fslog_layout.inc`: the `#include` lines and the
extern name tables removed.

`ntfs_fslog.c` (adapted, not whole): `ntfs_sb_read`/`ntfs_sb_write` (whole
sectors per request, partial sectors merged), `ntfs_read_run_nb`,
`ntfs_get_bh`/`ntfs_write_bh` (block numbers instead of buffer heads, the
same update sequence steps), `ntfs_update_mftmirr` (one request each way),
`ntfs_bio_fill_1` (D5), `ntfs_read_mft` (reduced to what the replay reads of
an inode), `ntfs_init_from_boot` (the fields the replay uses), the
`ntfs_fill_super` order up to the replay, the inode cache, the allocator
(size classes from the page source; under AddressSanitizer free blocks,
chunk tails and a 16-byte tail per block are poisoned) and the hibernation
check (D3).

### Damaged logs (D9) found by the tests

| Input | Upstream effect | Now |
| --- | --- | --- |
| torn log page (update sequence mismatch) | read as valid | BAAD page: tail repair or failure |
| undo chain pointing forward | endless undo pass | `failed` |
| free list of a restart table looping | endless walk | `failed` |
| attribute offset not on an entry (dirty page, redo, undo, names, open) | out-of-bounds or misaligned reads, garbage `OpenAttr` pointers | skipped (dirty page) or `failed` |
| table count not matching its entries | pointer bytes from disk used as `OpenAttr` | `failed` |
| record data offsets past the record | reads past the record buffer | `failed` |
| index root offset naming no attribute | reads up to 64 KiB past a file record | `dirty_vol` (replayed, volume left dirty) |
| attribute at an odd offset in a file record | misaligned reads, reads past the record | `dirty_vol` |

## Tests

`tests/host/test_ntfs_fslog.py` (group `ntfs-rw` of
`scripts/test/host_fs_tests.sh`; procedure in `docs/build-and-run.md`).

Fixtures. Three scenarios are driven through the NTFS write harness
(`ntfs_rw_harness.c`, one write-engine run per transaction) on mkntfs
images: A (32 MiB, 4 KiB clusters, directory growth into index blocks,
deletes, renames, attributes, data), B (512-byte clusters: a record spans two
clusters, an index block eight), C (single entries added to and deleted from
a small directory's index root). `tests/host/ntfs_logwriter.py` writes the
NTFS log those transactions would have produced, in the layout `fslog.c`
reads (LFS 1.1 restart pages, record pages with update sequences, a
checkpoint with the four tables, then each transaction's records and its
commit), in variants: version 0 (32-bit tables) and 1, whole-record images or
resident-value spans, logical index root operations with non-idempotent
undo, forget records, a checkpoint start LSN, attributes opened after the
checkpoint. A crash image keeps every logged unit at a random version whose
records are durable, the committed user data, a durable log prefix and,
optionally, a torn next page. The log writer does not import production
code; the fixtures are not produced by Windows (gap below).

| Test | What it checks |
| --- | --- |
| `test_clean_volumes_are_left_alone` | a clean volume: `clean`, 0 writes, image unchanged |
| `test_replay_at_every_durable_log_prefix` | every durable prefix of every variant: `replayed`, the result equals the last committed state (records, allocated clusters, index blocks, `$MFTMirr`, boot sector, log all 0xFF); every 11th and the last also through `ntfs_chkdsk.py`, ntfs-3g (`ntfscat` hashes, `ntfsfix -n`) and a read-write mount of the write engine; undo, redo and staged undo all occur |
| `test_log_variants` | single-page I/O flag 0/1; a second replay finds the log clean and writes nothing |
| `test_read_only_replay_writes_nothing` | read-only volume: `needs_replay`, no write callback |
| `test_power_cut_at_every_write_and_flush_of_the_replay` | a cut at every write request and every flush, five loss modes of the unflushed window, for direct undo, no undo and staged undo: the next replay completes; only the staged case may end marked dirty |
| `test_transient_write_and_read_failures` | every write and every 7th read failing once, direct and staged undo: `failed` whenever the failure was injected (D10), and the next replay completes |
| `test_allocation_failures_and_budget` | every allocation failing in turn: `failed` (-12), page source balanced; small budgets fail with 0 writes |
| `test_corrupted_logs_fail_without_writing` | targeted damage (restart area, LSNs, table entry size, transaction id, record length): `failed`, 0 writes; 160 random page mutants and 240 record mutants (header, tables, entries) with valid update sequences: `failed` keeps the old log, never a sanitizer report |
| `test_inconsistent_record_leaves_the_volume_dirty` | a record offset naming no attribute, direct and staged: `replayed`, error 0, volume dirty (D6) |
| `test_hibernated_volumes_are_not_written` | `hiberfil.sys` with an image or a version 2.0 log: `hibernated`, 0 writes; an empty `hiberfil.sys` replays (the write engine refuses a hibernated volume, so both states are written with an empty `hiberfil.sys` and the image bytes are then put into its clusters) |
| `test_concurrent_replay_is_refused_and_sector_size_checked` | a second replay during one: -16; a sector size not the volume's: `failed`, 0 writes |
| `test_kernel_mount_path_replays_then_mounts_writable` | production path (`ntfs_fslog_mount.c`: storage, cache, `ntfs_fs.c`, `ntfs_ro.c`, VFS): replayed, mounted read-write, a file written, remount without replay, `ntfs_chkdsk.py` and ntfs-3g clean; a damaged log: `failed`, not writable, disk unchanged |

The harness (`tests/host/fs/ntfs_fslog_harness.c`) is built `-m32` (the
kernel's i686 data model: 4-byte aligned 64-bit fields, 32-bit pointers)
with ASan and UBSan; its disk model keeps unflushed writes in a window for
the cut and loss modes. Outside the suite, a bounded record fuzzer (1500
mutants each, scenario C version 0 and scenario A versions 0 and 1) found
items 9, 13 and 14 of the change list and D6; after the fixes every run
reported no sanitizer error and no failed replay that changed the log.
Rerun on the final sources (2026-12-19, 1500 mutants each): C version 0
1144 replayed / 356 failed, A version 1 1161 / 339, A version 0 1173 / 327,
C version 1 1152 / 348; no sanitizer report, no timeout, no failed replay
that changed the log.

Results on the final sources (2026-12-19): the 12 tests pass one by one
and as one module (154 s); `test_ntfs_vfs` (12 tests), `test_ntfs_write_paths`
(7), `test_testerlogs` (28) and `tests/host/fs/kernel_compile.py` (130
translation units, the exact kernel flags) pass.

## Gaps

- The fixtures are written by CiukiOS's log writer from ntfs3's reader, not
  by Windows: record forms Windows writes and the writer does not (for
  example `UpdateMappingPairs`, `SetNewAttributeSizes`, the allocation-index
  actions, compensation records of Windows' own aborted transactions) run
  only through the fuzzers. A volume left unclean by Windows XP is the next
  evidence (hardware or a QEMU XP image, lead).
- Tail copies (log pages 2 and 3 of a 1.x log) are not produced by the
  writer; their code path runs unchanged from upstream.
- A torn restart page, or a record 0 differing from its mirror, is refused
  by `ntfs_ro.c` before the replay is tried (fx-ntfsbeta's domain).
- ASan cannot see inside the replay's own size classes beyond the poisoned
  tails; the 32-bit sanitizer build is the only memory checker.
- Review r1 L3 (a failed undo action marks the volume): not applied. With a transient device write failure that the
  replay recovers, do_action returns an error and the volume would stay dirty although the replay succeeded
  (test_transient_write_and_read_failures). Upstream ntfs3 behaviour is kept; D10 still fails the replay on any
  allocation or I/O failure.

## fx-ntfslogmerge: the replay on the read-only fallback (2026-12-19)

fx-ntfslog was written on fx-ntfsbeta round 1, where `ntfs_ro_mount` refused
a volume whose journal needs replay. Round 2 mounts it read-only with a reason
(libntfs-3g's `NTFS_MNT_MAY_RDONLY` fallback). On the integrated tree
(910444301) `test_ntfs_fslog.py` failed 57 checks. Every one was checked against
the merged code:

- 56 were expectations from round 1. 55 were "mounted, not final, not dirty"
  in `assert_recoverable`, and one was `'ROMOUNT -' not found`. The read-only
  check now mounts an interrupted replay with reason 4 (RECOVERY_REQUIRED),
  where it used to refuse it. The volume is still never mounted read-write:
  `rw_mount` refuses every reason but OK.
- One was a real defect (`test_kernel_mount_path_replays_then_mounts_writable`:
  `M -5 0 none`, no replay). Round 2's read-only mount walks `$UpCase` and the
  root index *after* the journal check. On an unreplayed crash image that walk
  fails, and the mount reported INVALID instead of RECOVERY_REQUIRED. As a
  result, `ntfs_fs.c` never called the replay and took the device-error branch
  (EIO).

A new kernel-path sample (a power cut during a replay, then the production
mount) found a second case that round 1 already had. `mount_impl` compared
`$MFT` record 0 with `$MFTMirr` *before* the journal check. A replay cut between
its `$MFT` write and its mirror update was therefore refused as malformed
(EIO, reported as a device error) and never replayed again.

Decisions and sources:

- Linux v6.12 `fs/ntfs3/super.c` `ntfs_fill_super`
  (https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/fs/ntfs3/super.c?h=v6.12)
  loads `$Volume`, reads `$MFTMirr` only for its size (`recs_mirr`) and calls
  `ntfs_loadlog_and_replay` before it loads `$MFT`, `$Bitmap`, `$UpCase` and the
  root. It never compares the mirror's contents at mount; `ntfs_update_mftmirr`
  (`fsntfs.c`) rewrites the mirror later.
- `ntfs_ro.c` `mount_impl`: when the journal needs replay (or shows a
  hibernated Windows), a later failed check keeps that reason. A device read
  error stays INVALID (`ro_mount`, `read_failed`).
- The `$MFTMirr` record 0 comparison moves after the journal check. With a
  clean journal a mismatch is still malformed, as libntfs-3g
  `ntfs_device_mount` refuses it.
- `ntfs_fs.c` `mount_ntfs`: a refusal that carries RECOVERY_REQUIRED or
  HIBERNATED returns `-FS_EUCLEAN` with that diagnostic again (fx-ntfslog
  round 1, `scripts/test/ntfs_fixtures.py` `REFUSAL`). This happens only when
  the replay failed or could not run, and the metadata as last written does not
  walk.
- The safety property is unchanged. After a power cut at any point of the
  replay, the volume is either final and clean (and then mounted read-write),
  or it is not mounted read-write: it is read-only with reason 4 (journal) or
  reason 3 (DIRTY, only in the staged undo's window), or refused with reason 4.
  `tests/host/fs/ntfs_rw_harness.c` gains `rwprobe` (a read-write mount attempt,
  unmounted at once). `assert_recoverable` checks the read-write and read-only
  outcomes separately, and that neither probe writes.

Counts on the final sources (power cut sweep / failed requests):
read-write 100 / 43, read-only reason 4 55 / 38, read-only reason 3 67 / 38,
refused reason 4 221 / 208. Kernel mount after a replay cut (30 cuts):
read-write 18, read-only `ntfs_dirty` 12. In a mutant `rw_mount` that accepts
RECOVERY_REQUIRED and DIRTY, the power cut test fails 123 checks ("mounted
read-write, not final").

This supersedes the gap above for the case where the journal needs replay. A
torn restart page, or a mirror mismatch beside a clean journal, is still
refused before any replay.
