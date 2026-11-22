# fx-bc-ntfsw: NTFS write support

Directive: [fx-bc-big](../directives/fx-bc-big.md), lane `ntfsw` (owner
decision 2026-11-05: the 1.0 beta completes NTFS write).

## Scope delivered

The independent NTFS library (`src/kernel/fs/ntfs_ro.c`, f4-03) gains a
write engine behind a new header `src/kernel/include/ciuki/ntfs_rw.h`:

| Operation | Function | Notes |
| --- | --- | --- |
| mount read-write | `ntfs_rw_mount` | the f4-03 checks, then refuses a dirty volume; the mount itself writes nothing |
| create file / directory | `ntfs_rw_create` | empty resident `$DATA` or empty `$I30` root; inherited security descriptor |
| write / extend | `ntfs_rw_pwrite` | resident and non-resident `$DATA`, resident→non-resident conversion, gaps read as zeros |
| truncate | `ntfs_rw_truncate` | shrink frees clusters, grow exposes zeros (`initialized_size` stays) |
| delete | `ntfs_rw_remove` | files and empty directories (`ENOTEMPTY` otherwise), hard-link count honoured |
| rename / move | `ntfs_rw_rename` | across directories, case-only rename, `EEXIST`, `EINVAL` for a directory under itself |
| attributes | `ntfs_rw_set_attributes` | read-only, hidden, system, archive (SetFileAttributes semantics: the mask is replaced) |
| timestamps | `ntfs_rw_set_times` | creation, last access, last write; the MFT-change time follows the clock |
| sync / unmount | `ntfs_rw_sync`, `ntfs_rw_unmount` | index duplicates updated, dirty flag cleared last |
| free space | `ntfs_rw_free_space` | counted from `$Bitmap`, then tracked |

`struct ntfs_ro_node` gains `attributes` (the `$STANDARD_INFORMATION` flags).
It is a kernel-internal record (not in `abi.h`), so no ABI oracle row
applies; `tests/host/test_ntfs_ro.py` mirrors the new layout.

Not delivered here: the VFS (`vfs.c`/`ntfs_fs.c`) still mounts NTFS
read-only. See "VFS integration" below.

## Sources

- ntfs-3g (Tuxera, GPL-2.0-or-later), the most widely used independent
  write implementation:
  [libntfs-3g/volume.c](https://github.com/tuxera/ntfs-3g/blob/edge/libntfs-3g/volume.c)
  (read-write mount: `ntfs_volume_check_hiberfile` refuses `hibr`/`HIBR`,
  `ntfs_volume_check_logfile`, then `ntfs_logfile_reset`),
  [libntfs-3g/logfile.c](https://github.com/tuxera/ntfs-3g/blob/edge/libntfs-3g/logfile.c)
  (`ntfs_empty_logfile` fills the whole `$LogFile` with 0xFF; an all-0xFF
  journal is "empty"),
  [libntfs-3g/runlist.c](https://github.com/tuxera/ntfs-3g/blob/edge/libntfs-3g/runlist.c)
  (`ntfs_mapping_pairs_decompress` sign-extends the run length and rejects a
  negative one; `ntfs_get_nr_significant_bytes` encodes lengths and deltas in
  the minimum *signed* size),
  [libntfs-3g/index.c](https://github.com/tuxera/ntfs-3g/blob/edge/libntfs-3g/index.c)
  (`ntfs_ir_reparent` moves the root entries into a new block before the
  index grows; `ntfs_ib_split` promotes the median; `ntfs_index_rm` replaces
  an internal entry by its successor and removes emptied leaves).
- Linux ntfs3 (Paragon):
  [fs/ntfs3/fsntfs.c](https://github.com/torvalds/linux/blob/master/fs/ntfs3/fsntfs.c)
  (`ntfs_set_state`: `VOLUME_FLAG_DIRTY` set on the first write of a mount,
  cleared at unmount; `ntfs_loadlog_and_replay` fills `$LogFile` with -1 on a
  writable mount, "this means empty logfile"),
  [fs/ntfs3/ntfs.h](https://github.com/torvalds/linux/blob/master/fs/ntfs3/ntfs.h)
  (record, attribute, `$STANDARD_INFORMATION`, `FILE_NAME` and index layouts).
- Microsoft: [ACE inheritance rules](https://learn.microsoft.com/en-us/windows/win32/secauthz/ace-inheritance-rules)
  (effective and inherit-only ACEs for new files and directories),
  [fsutil dirty](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/fsutil-dirty)
  (a volume with the dirty bit set is checked by chkdsk at the next boot),
  [SetFileAttributes](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfileattributesa).
- The f4-03 sources in [f4-acceptance.md](../design/f4-acceptance.md) for the
  on-disk layout the reader already validates.

No ntfs-3g code was imported: the engine is written against the layouts
above and the existing reader, and ntfs-3g/libntfs-3g serve as independent
oracles in the tests (allowed and preferred by the directive; porting was
not needed for the subset below).

## Decisions

1. **Mount policy (ntfs-3g and ntfs3).** A read-write mount runs every f4-03
   check (journal clean or empty, no hibernation, no Windows 8+ cached
   metadata in a version 2.0 restart area, `hiberfil.sys` zero-headed) and
   additionally refuses a volume whose dirty flag is set: Windows has a
   chkdsk pending, and writing to it would hide damage. The mount writes
   nothing; a read-write mount used only for reads leaves the volume
   byte-identical (test).
2. **No journal of our own, the Windows journal emptied (ntfs-3g, ntfs3).**
   The engine does not write `$LogFile` records. At the first mutation of a
   mount it sets the dirty flag (durable first), then empties `$LogFile`
   (0xFF throughout) unless it is already empty; Windows then finds no
   restart area, starts a new journal and never replays records that
   predate unjournaled changes. Unmount clears the dirty flag after every
   other write is durable. A crash leaves the flag set, so Windows runs
   chkdsk, which reclaims anything the crash left behind.
3. **Crash ordering instead of journaling.** Every operation orders its
   writes with flushes so that a power cut leaves only what chkdsk
   repairs (leaked clusters or records, an orphan record, an index key
   present twice), never stale data exposed through a size, a lost name or
   torn existing content:
   - data and bitmap bits are durable before the record whose runlist or
     size references them; a record is durable before the index entry
     naming it; an index entry is removed before its record is freed;
     truncation stores the shortened record before freeing clusters;
   - index splits write the new block, then the directory record that
     allocates it, then the parent that points to it, and only then the
     truncated old block (duplicates, never losses); a removed internal key
     is first replaced by its successor, then the successor leaves its leaf;
     an emptied leaf's separator key is first copied into the neighbouring
     leaf, then removed from the parent;
   - `$MFTMirr` follows `$MFT` for records 0–3, except the unmount write that
     clears the dirty flag, which updates the copy first: a cut between the
     two writes leaves `$MFT` dirty (chkdsk restores the copy).
   Residual windows (documented, not hidden): a torn multi-sector request
   (the update sequence array detects it; chkdsk repairs it), and the
   fallback when the neighbouring leaf has no room for a separator key
   (ntfs-3g order: remove, then re-add).
4. **Index engine.** `$I30` is a B+ tree over `$INDEX_ROOT` and
   `$INDEX_ALLOCATION`; insertion splits the topmost overflowing node of the
   search path first (the root by reparenting, which grows the tree by one
   level); removal keeps the tree balanced (successor replacement, emptied
   leaves unlinked). Collation uses the volume's `$UpCase`. New names get the
   Win32-and-DOS namespace when they already are valid upper-case 8.3 names,
   otherwise Win32
   (no generated short names: Windows XP behaves the same with
   `NtfsDisable8dot3NameCreation`).
5. **Security.** A new node inherits its parent's descriptor by the
   Microsoft ACE inheritance rules (generic rights and CREATOR OWNER/GROUP
   mapped in effective ACEs). An identical descriptor already in
   `$Secure:$SDS` is referenced by its id; otherwise the descriptor is stored
   as a `$SECURITY_DESCRIPTOR` attribute (valid on NTFS 3.x; `$Secure` is not
   extended).
6. **Mapping pairs are signed (defect class).** Both the encoder and the
   reader follow ntfs-3g/Windows: run lengths and LCN deltas use the minimum
   signed width. The first engine draft wrote a 204-cluster run as the single
   byte 0xCC (negative for ntfs-3g, "couldn't decompress runlist"), and the
   f4-03 reader accepted such a length. Both are fixed; the reader now
   rejects a length whose top bit is set (regression test, fails on the
   f4-03 reader).
7. **Limits (refused before anything is written, `EOPNOTSUPP`).** Records
   with an attribute list or extension records, compressed, encrypted or
   sparse streams, a non-resident `$I30` bitmap, an `$MFT` described through
   an attribute list (no MFT growth then). A runlist that no longer fits in
   the base record returns `ENOSPC`. Alternate data streams and hard-link
   creation are not offered.
8. **Workspace.** Still freestanding: no allocation, no private cache, no
   globals; the write buffers live in the same caller-reserved workspace
   (`ntfs_rw_workspace_size()` = `ntfs_ro_workspace_size()`, now larger). The
   i686 kernel compile keeps every frame under the 4096-byte guard
   (largest: `ntfs_rw_rename`, 1164 bytes).

## VFS, DOS and Win32 integration (round 2, lead decision)

The lead moved the VFS connection into this lane. Every program path now
reaches the write engine:

- **`fs_ro` write operations** (`fs_ro.h`, `fs_ro.c`): an optional
  `struct fs_ro_write_ops` (create, write, resize, remove, rename, attributes,
  times, sync, free space) and `fs_ro_*` wrappers. Name changes drop the
  volume's name views (rebuilt on the next lookup, aliases recomputed); data
  changes patch size, times and attributes in place. `fs_ro_volume` gains
  `writable` and `ro_reason`. ISO 9660 has no write operations.
- **NTFS adapter** (`ntfs_fs.c`): `ntfs_rw_mount` when the device has a
  qualified flush (`blkdev_durable`); writes through `cache_write`, the
  library's ordering points through `cache_barrier` (drain plus device
  flush). Otherwise, and for a dirty volume, the f4-04 read-only mount with
  `ro_reason` = `ntfs_device_read_only`, `ntfs_device_flush_unqualified`,
  `ntfs_dirty`, `ntfs_unsupported_for_write`; the reason is logged
  (`[ntfs] mount: read-only reason=…`) and in the `[storage] ntfs … mode=rw|ro
  ro_reason=…` boot line. Unmount (`vfs_detach`, storage shutdown) runs
  `ntfs_rw_unmount`, which clears the dirty flag last. A writable mount shows
  each node's own attributes; a read-only mount keeps showing every node
  read-only (f4-04).
- **Storage** (`mount.c`, `storage.h`): the NTFS partition view forwards
  writes and flushes to the disk and copies its write-cache state, except in
  Setup mode (`writable_allowed`), so `blkdev_durable` on the view decides the
  mode exactly as for the disk.
- **VFS** (`vfs.c`, DOS and every `vfs_*` caller): open with
  write/create/truncate (share modes, read-only attribute, archive bit on
  create), write, set size (DOS `40h CX=0` included), commit, completion,
  drive flush, handle times (`5701h`), attributes and times by path, delete,
  rmdir (busy when open or a current directory), mkdir, rename (target
  exists → `EEXIST`, case change allowed, FAT↔NTFS → `EXDEV`), free space.
  Names passed down are the view's long names, so an 8.3 alias in a path
  reaches the right file. DOS `36h` on an `fs_ro` volume reports the driver's
  geometry and free space (`dos_file.c`; before, it failed).
- **POSIX and Win32** (`posixpath.c`, `fdtable.c`, `syscalls_file.c`,
  `win32/files.c`): open/create/truncate, write (append included), ftruncate,
  fsync, mkdir, unlink/DeleteFile (deferred to the last close as on FAT),
  rmdir, rename/MoveFile (a replaced target is removed first), file
  information (real attributes, UTC times and the 8.3 alias), SetFileAttributes,
  SetFileTime, GetDiskFreeSpace with the NTFS free count. POSIX nodes of an
  NTFS volume carry the provider times; `legacy_open` matches NTFS nodes by
  MFT reference (it compared FAT slots, which are zero on `fs_ro` nodes).
- **Time** (`fs_port.c`): `fs_dos_filetime` and `fs_filetime_now` convert the
  local DOS clock to UTC FILETIMEs (the inverse of `fs_filetime_dos`).

Known limits of this integration: the VFS (DOS) and POSIX (Win32) layers keep
separate node caches; each refreshes size and times after its own changes,
so a file written concurrently through both shows the other side's size
after its next open. Every cluster allocation is an ordering point
(`cache_barrier`, a device flush): appending in small pieces costs one flush
per newly allocated cluster run. The LFN functions `71xxh` are served by the
unified IFS over the same `vfs_*` calls and are not exercised by the DOS host
test. The NTFS workspace is about 836 KiB per mount (contiguous, from
`fs_contig_alloc`) since `RUN_MAX` was raised to 1024.

## Verification

Host suite `tests/host/test_ntfs_rw.py` (11 tests, about 130 s,
AddressSanitizer and UBSan on the library):

- operations read back by ntfs-3g (`ntfscat`, `ntfsls`, `ntfsinfo`), sizes,
  hashes, attributes and times; `ntfsresize --check` (cluster accounting),
  `ntfsfix -n`; dirty flag clear and `$LogFile` all 0xFF after unmount;
- a 900-name directory: creates (multi-level splits), 70 % removals
  (merges), renames out and `rmdir`, verified after each phase;
- random operation streams against a model on 512, 1024 and 4096-byte
  clusters;
- refused operations leave the image byte-identical; `ENOSPC` leaks nothing;
- dirty, recovery-required and hibernated volumes are refused and untouched;
  a clean Windows journal is emptied only at the first write;
- power cuts at every third write request (and the last) of a mixed
  sequence, in four loss modes (window kept, dropped, newest dropped, every
  second dropped): untouched files intact for ntfs-3g, the modified files
  old or new (never a new size over old data), the dirty flag set, the
  read-only strict walk passes, the read-write mount refuses;
- ntfs-3g (libntfs-3g) adds 60 directories to a tree CiukiOS built, and
  CiukiOS removes half of them again;
- regression: a negative run length is rejected by the reader.

Round 2 suites: `tests/host/test_ntfs_write_paths.py` (VFS with ntfs-3g
read-back, read-only fallbacks, power cuts at every write request behind the
write-back cache, DOS INT 21h, Win32) and the phase-2 tests in
`tests/host/test_ntfs_rw.py`; see the lane report for the numbers.

## XP-volume write features (phase 2)

Lead decision (same lane): the refusals that blocked ordinary Windows XP
volumes are removed in the library (`src/kernel/fs/ntfs_ro.c`); the
`ntfs_rw_*` signatures are unchanged.

### Sources

- ntfs-3g [libntfs-3g/attrlist.c](https://github.com/tuxera/ntfs-3g/blob/edge/libntfs-3g/attrlist.c)
  and [attrib.c](https://github.com/tuxera/ntfs-3g/blob/edge/libntfs-3g/attrib.c)
  (`ntfs_attr_record_move_away`, `ntfs_attr_update_mapping_pairs`: extents
  in extension records, list entries sorted by type, name and lowest VCN,
  sizes only in the extent at VCN 0, the 72-byte header and compressed size
  of sparse attributes, allocation of holes on write);
  [dir.c](https://github.com/tuxera/ntfs-3g/blob/edge/libntfs-3g/dir.c)
  (`set_dos_name`: a long name whose upper-cased form is the DOS name is one
  WIN32_AND_DOS name; otherwise a WIN32 + DOS pair);
  [index.c](https://github.com/tuxera/ntfs-3g/blob/edge/libntfs-3g/index.c)
  (`ntfs_ibm_add`/`ntfs_ibm_modify`: the $I30 bitmap grows by 8 bytes and
  may be non-resident).
- Linux ntfs3 [fs/ntfs3/ntfs.h](https://github.com/torvalds/linux/blob/master/fs/ntfs3/ntfs.h)
  (`ATTR_LIST_ENTRY`, `ATTRIB` non-resident header with `total_size` for
  sparse/compressed attributes).
- Windows 8.3 aliases: the form of `RtlGenerate8dot3Name`
  ([ReactOS rtl/dos8dot3.c](https://github.com/reactos/reactos/blob/master/sdk/lib/rtl/dos8dot3.c)):
  up to 6 characters + `~1`..`~4`, then 2 characters + 4 hex digits + `~N`.

### Decisions

1. **Attribute lists are derived data.** `list_build` rebuilds the list
   from the records themselves (base + listed extension records + new ones),
   sorted by type, upcased name and lowest VCN; resident in the base when it
   fits, else non-resident in fresh clusters. When every attribute is back in
   the base the list is removed.
2. **Extension records.** A non-resident attribute whose runlist no longer
   fits (or any one of a file that already has a list) is rewritten as
   extents in fresh extension records (`nr_commit`/`nr_spill`, one extent per
   record, base reference with sequence). Crash order: new records (and a new
   non-resident list) durable, then the base record, then the stale extents
   are stripped from old records and emptied records freed (`base_store`,
   `list_cleanup`); clusters are shared by old and new extents and never freed
   by the cleanup. A base record without room for its list moves a complete
   non-resident attribute (descriptor, $DATA, index allocation) or, failing
   that, its largest FILE_NAME to an extension record, as Windows and ntfs-3g
   do. FILE_NAMEs in extension records (ntfs-3g puts them there) are found by
   unlink, rename, `names_sync` and the directory-cycle check.
3. **Sparse files** (flag 0x8000): writes into holes split the sparse run and
   allocate only the touched clusters, zeroing their unwritten bytes; writes
   past the end and growth by truncate add holes; the 72-byte header keeps the
   allocated (compressed) size. Compression unit kept as found (ntfs-3g uses 4).
4. **$I30 bitmap.** Kept in a workspace buffer wherever it lives (resident in
   the base, non-resident, resident in an extension record) and written at the
   directory commit points; a non-resident bitmap grows in place (clusters
   added when needed); a resident one that no longer fits its record becomes
   non-resident.
5. **8.3 aliases** (Windows XP default: on): names that are not valid DOS
   names (after upper-casing) get a DOS alias in the form above, the first
   candidate no name of the directory collates with; the checksum is FNV-1a
   folded to 16 bits (Windows' own checksum values are not reproduced). The
   alias FILE_NAME is in the record before either index entry. Unlink and
   rename through either name drop the pair; a DOS alias is not counted as a
   link.
6. **Compressed and encrypted data** stay read-only for writing: write and
   truncate return EROFS (30) before anything is written.
7. **RUN_MAX** raised from 256 to 1024 fragments per stream (fragmented XP
   files exceed 256); more is refused with EOPNOTSUPP. The workspace is
   ~836 KiB (host build) as a result.
   (Superseded by fx-ntfswrite round 3, `fx-ntfswrite.md`: on the kernel's
   paged mount a stream has no run limit, within the page budget; the
   classic workspace keeps 1,036 runs.)
8. **Reader (defect class found by the power-cut tests).** The strict walk
   tolerated no allocated-but-unreachable $I30 block; a cut between a split's
   bitmap update and its parent leaves exactly that. The reader now accepts it
   (every reachable block must still be allocated, padding bits clear); chkdsk
   frees it. Also fixed: a one-cluster allocation took two clusters
   (`bitmap_scan`), and reparenting an empty root wrote its 24-byte END entry
   past the attribute before growing it.

### Verification (phase 2)

`tests/host/test_ntfs_rw.py` now has 20 tests (about 7 minutes, ASan/UBSan);
`verify()` also checks, record by record, the $MFT bitmap against in-use
flags, that every in-use extension record is listed by its base and that every
list entry names an existing attribute. New tests: generated short names (ntfs-3g
`ntfsls -x` shows them, lookups by short path work, rename/remove through
either name), sparse writes on a libntfs-3g sparse file (holes kept,
compressed size equals allocated clusters), runlist spill/append/shrink/
rename/delete with free space accounted, a libntfs-3g attribute-list file
written/renamed/deleted, a directory whose index allocation spilled
(long-named directories filled in turn), a non-resident $I30 bitmap fixture
grown past 64 blocks, a full directory record whose bitmap moves out,
compressed data refused with EROFS, and power cuts in four loss modes during a
runlist spill, an alias rename and a sparse fill. The sparse, spill,
attribute-list, non-resident bitmap and compressed tests fail on the engine
before this phase (checked); the short-name test fails on any engine that
writes no DOS alias.

## Round 3: flush batching, Windows 8.3 aliases, workspace

### Sources

- Microsoft, [SetFileValidData](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfilevaliddata):
  every stream has a file size, an allocation size (whole clusters) and a
  valid data length (VDL, the bytes actually written, always ≤ the file size).
  Reads past the VDL return zeros, which is why Windows never shows another
  file's old clusters through a file extended without writing.
- Linux ntfs3 [fs/ntfs3/file.c](https://github.com/torvalds/linux/blob/master/fs/ntfs3/file.c)
  (`ntfs_extend_initialized_size`, `i_valid`): the same VDL model on Linux.
- ntfs-3g [libntfs-3g/attrib.c](https://github.com/tuxera/ntfs-3g/blob/edge/libntfs-3g/attrib.c)
  (`ntfs_attr_pwrite`, `ntfs_attr_truncate`): extends `allocated_size` and
  `initialized_size` and zero-fills up to the write position, but issues no
  ordering flushes of its own; it depends on the device and on its own cache.
- ReactOS [sdk/lib/rtl/dos8dot3.c](https://github.com/reactos/reactos/blob/master/sdk/lib/rtl/dos8dot3.c)
  (`RtlGenerate8dot3Name`, `RtlpGetCheckSum`, `RtlpShortIllegals`; latest
  change 30f2ad7949) is the open reimplementation of the Windows NT routine.
  Wine's `ntdll.spec` only stubs `RtlGenerate8dot3Name`. The Microsoft
  [8dot3name documentation](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/fsutil-8dot3name)
  describes the same form: the first six characters plus `~1`…`~4`, then two
  characters, four hexadecimal digits of a hash, and `~1`.
- Memory: `src/kernel/include/ciuki/mm.h` and `docs/design/boot-memory.md`.
  The zones are LOW (< 1 MiB), DMA (< 16 MiB: ISA DMA, the boot identity map
  and the kernel load window) and NORMAL (from PFN `PMM_NORMAL_START_PFN` =
  4096, i.e. 16 MiB). `pmm_alloc_contig` (`fs_contig_alloc`) takes NORMAL
  first and falls back to DMA. `fs_normal_page_alloc` takes NORMAL only.

### Decisions

1. **One barrier per transaction, not per cluster run.** Before this round,
   every extending `pwrite` issued a device flush (`cache_barrier`), so 1 MiB
   of 512-byte appends cost 2047 barriers. Now:
   - **Valid data length, as Windows keeps it.** An append that needs no new
     clusters is not a barrier. The record keeps the durable initialized size
     and gets the new data size. The mount reads the real valid length from
     its pending list. The next ordering point publishes it: `sync`, unmount,
     a namespace operation, or a full pending list. That point is one barrier
     for all pending files, then each record. A power cut before it leaves
     the new size reading zeros past the durable length, never stale
     clusters.
   - **Allocation in steps.** An extension past the allocation takes 1/8 of
     the file at once (64 KiB to 1 MiB, exact when space is short). That
     allocation is still ordered: `$Bitmap` and data first, a barrier, then
     the record, with the real valid length published in the same record.
     The step beyond the data is trimmed at the next ordering point: the
     record first, a barrier, then the `$Bitmap` bits, so a cut leaks
     clusters and never reuses them.
   - `ntfs_rw_preallocate(v, false)` restores exact allocation; the host
     tests that need fragmented runlists use it.
   - Measured on 2048 appends of 512 bytes (1 MiB): **2047 barriers before,
     15 after** (`appends` in `ntfs_rw_harness`). The file ends with
     allocated size = data size = 1 MiB.
2. **8.3 aliases equal Windows'.**
   - The extended-characters setting is off, the NTFS default.
   - Characters kept: 21h–7Eh other than `.`. The `RtlpShortIllegals` set
     becomes `_`; a–z become upper case.
   - Base: six characters before the last dot. Extension: the dot plus up to
     three characters.
   - A base of two characters or fewer takes the 16-bit `RtlpGetCheckSum` of
     the long name at once, as four hex digits, least significant first.
     Otherwise the candidates are `~1`…`~4`, then the checksum replaces
     characters 2–5 and the index restarts at `~1`.
   - This replaces round 2's FNV-1a. One deviation: a bare `.` extension (a
     name ending in a dot, invalid in Win32) is dropped instead of written.
3. **The workspace is a small core plus pages.**
   - A stream keeps 16 runs inline. Longer run lists continue in 4 KiB pages,
     taken on demand and kept by that stream slot until unmount; a resident
     value gets one page. Streams are never copied by value: `stream_assign`
     copies into the target's own pages.
   - `$UpCase` lives in 32 pages. The record and index buffers come from the
     page source: 4 KiB pages, plus 16 KiB runs for index blocks, attribute
     lists and security descriptors.
   - The adapter's directory snapshot (1026 entries, 32 KiB of names) moved
     to pages too.
   - Classic callers (`ntfs_ro_mount`, `ntfs_rw_mount`, the host tests) get
     the same requests from an arena at the end of their workspace.

### Figures

| | before (round 2) | after (round 3) |
| --- | --- | --- |
| contiguous run per mount (adapter header + library) | about 936 KiB (836 KiB library) | 19,008 B library core on i686 (22,400 B x86-64) + 2.4 KiB adapter header |
| fixed pages, read-only mount | in the run | 176 KiB: 4 pages, `$UpCase` (32 pages), 2 × 16 KiB runs |
| fixed pages, read-write mount | in the run | +148 KiB: 9 pages, 7 × 16 KiB runs |
| on demand, worst case | in the run | 18 streams × 7 pages = 504 KiB (run lists up to 1024 fragments, resident values) |
| barriers per MiB of 512-byte appends | 2047 | 15 |

**Low memory.** Every 4 KiB page comes from `fs_normal_page_alloc` (the
NORMAL zone, above 16 MiB): none comes from the 0–16 MiB boot map or
ZONE_DMA. The core and the 16 KiB buffers are short runs from `fs_contig_alloc`
(NORMAL first). Only when NORMAL has no run of four free pages left do they
fall back to the DMA zone, as every f4-04 parser workspace already does. When
NORMAL single pages run out, the mount fails with ENOMEM; it never consumes
ISA DMA pages.

### Verification (round 3)

Full runs and counts are in the lane report. New regressions:

- `test_small_appends_batch_their_barriers`: at most 32 barriers per MiB.
  Round 2 had 2047.
- `test_power_cut_during_appends_never_exposes_stale_clusters`: the volume
  holds the clusters of a deleted file with a known pattern. At every cut,
  the appended file is its old bytes, then the new ones, then only zeros,
  and never contains the stale pattern.
- `test_short_names_match_windows_vectors`: ReactOS vectors for 7, 5 and 6
  names, read back through ntfs-3g by alias. It fails on round 2's FNV
  checksum and on its two-character bases without a checksum.
- `test_ntfs.c`: a read-only mount now holds three contiguous runs (the
  adapter header with the core, and the two 16 KiB read buffers).

## Round 3: one file object, LFN functions, VFS-level flush regression

- **One file object (Windows has one per open file).** The VFS (DOS) and the
  POSIX namespace (Win32, native programs) keep separate node caches for an
  NTFS file. A change through either layer now calls
  `vfs_ro_changed_locked(vfs, ro, id)` (`vfs_hooks.h`), which reads the
  file's authoritative metadata once (`fs_ro_refresh`, the engine's pending
  valid-data length included) and refreshes every VFS node of that MFT
  reference and, through the weak `px_ro_changed`, every native node. The
  call sites are: VFS write, set size, open with truncation, handle and path
  times, attributes; native write, ftruncate, open with truncation, file
  information; Win32 SetFileTime and SetFileAttributes. This mirrors the FAT
  arrangement, where `px_legacy_changed` carries VFS changes to the native
  nodes. Regression: `kernel32_ntfs.c` keeps a Win32 handle and a VFS (DOS
  side) handle open on one file and checks size, end-of-file seek, write
  times and SetEndOfFile across them without reopening. It fails on round 2
  (`info.size_low == 8000`).
- **LFN functions 71xxh.** The DOS VM's unified IFS (`dos_unified_ifs.c`,
  `dos_unified_lfn.inc`) already reaches NTFS through the same `vfs_*`
  calls; no code change was needed. `tests/host/dos/ntfs_int21_test.c` now
  binds the unified IFS to the NTFS drive and runs 7139h, 713Bh, 716Ch
  (create and open, writes and closes through the redirector SFT), 71A6h,
  7160h (short and long forms, the on-disk 8.3 aliases), 714Eh/71A1h, 7156h,
  7143h (attributes, write date and time), 7141h and 713Ah; ntfs-3g reads
  the result back.
- **VFS-level flush regression.** `test_ntfs.c` mode `appends` writes 1 MiB
  in 512-byte appends through `vfs_write`. On round 2 the device saw 2047
  flushes; with the round-3 engine it sees 15
  (`test_small_appends_through_the_vfs_batch_their_flushes`, bound 40).

## Review fixes (Codex review of c0f7b559b)

Review: `build/lead-scratch/fx-bc-ntfsw-review-1049.md` (four P1, one P2).
Each fix has a regression in `tests/host/test_ntfs_rw.py`. All five
regressions fail with the library of 05b9631fa (round 3) put back in place,
and pass with the fix.

1. **P1: growing an `$MFT` that has an attribute list.**
   - Cause. Round 2 accepts a base record with a list, so `mft_extend` wrote
     the whole runlist into record 0's first extent. The list and the
     extension extent stayed unchanged, and the volume no longer mounted.
   - Fix. `mft_extent_prepare` finds the last extent of `$DATA` (and of
     `$BITMAP` when it grows) through the list, in record 0 or an extension
     record. It rewrites that extent with the new runs; its lowest VCN, and
     so every list entry, is unchanged. Record 0's first extent gets the new
     sizes.
   - Order. Every image is prepared before anything is written, so a layout
     that cannot take the runs is refused with nothing changed and its
     clusters freed. Then the new records and the bitmaps, a barrier, the
     extension extents, and record 0 last.
   - Dedicated buffers (`mftext[2]`) keep growth safe inside a runlist spill.
   - Regression: `test_mft_with_attribute_list_grows_consistently`. The
     fixture moves `$MFT`'s last cluster into extension record 16 with a new
     resident `$ATTRIBUTE_LIST`, and is checked by `ntfsfix -n` and
     `ntfsresize --check`. Then 150 files are created; ntfs-3g reads all of
     them, and the record checks (`FullLayout` follows the extents) pass. On
     05b9631fa the extension extent never grew.
2. **P1: link counts.**
   - Cause. A WIN32 + DOS pair was written with link count 1. Windows and
     ntfs-3g count every `$FILE_NAME` attribute there; Linux `fs/ntfs3`
     keeps that count apart from `i_nlink`. So ntfs-3g's delete freed the
     record after the first name and left the alias dangling, and our delete
     did not count an alias made by ntfs-3g, leaving an orphan record.
   - Fix. Create sets the count to the names it added. Rename adds the new
     names and subtracts every removed `$FILE_NAME`. `names_pass` counts
     aliases. Delete frees the record when no `$FILE_NAME` is left.
   - Regression: `test_link_count_counts_the_dos_alias`.
     - Ciuki creates a long name and ntfs-3g deletes it: the volume is
       consistent.
     - ntfs-3g adds an alias (`ntfs_set_ntfs_dos_name`) and Ciuki deletes
       the file: the record and its `$MFT:$BITMAP` bit are freed.
     - An ntfs-3g hard link (`ntfs_link`) plus an alias: count 3; deleting
       the long name leaves 1, deleting the last link frees the record.
3. **P1: filling a whole sparse run.**
   - Cause. A runlist change was detected by the run count, so one hole
     replaced by one allocated run went unnoticed and the record was never
     rewritten.
   - Fix. `stream_fill` reports that it allocated.
   - Regression: `test_filling_a_whole_sparse_run_is_kept`, a 4096-byte
     write into a one-cluster hole made by libntfs-3g, read back with
     `ntfscat`.
4. **P1: a failed rename removed the source.**
   - Cause. The one-name fallback unlinked the old names before knowing the
     new ones fit.
   - Fix. `rename_room` checks, before any change, that the base record
     holds the new names once the old ones are gone. If not, it first moves
     a resident `$DATA`, then a resident `$SECURITY_DESCRIPTOR`, out of the
     record, as Windows makes a stream non-resident when its record fills
     (data durable before the record). With an attribute list already
     present it then moves a non-resident attribute to an extension record.
     Otherwise ENOSPC, with nothing changed.
   - The two-name path runs only when the record already has room. Making
     room for two names could create an attribute list that costs more
     bytes than it frees.
   - Regression: `test_rename_into_a_full_record_keeps_the_file`, the
     review's case (1024-byte records, A.TXT with 600 bytes renamed to a
     204-character name), now succeeds, and a case-only rename of a full
     record too. On 05b9631fa: ENOSPC and both names gone.
5. **P2: the dirty flag and `$MFTMirr`.**
   - Cause. The copy and the primary of record 3 changed in one flush
     window, so a cut could keep either one alone.
   - Fix. A barrier between the two writes, in both directions: setting, the
     primary goes first; clearing, the copy goes first. A cut then leaves
     `$MFT` dirty beside a different copy, which chkdsk repairs. A clean
     `$MFT` beside a stale copy, which ntfs-3g refuses and nothing would
     repair, cannot occur.
   - Harness. `--cutflush N` loses power during the N-th flush, and
     `--lost first` drops the oldest request of that flush's window.
   - Regression: `test_dirty_flag_clear_never_leaves_a_stale_mirror` cuts
     every flush of a sequence in five loss modes. On 05b9631fa: flush 1
     with `first` leaves a clean primary beside a dirty mirror.

**Audit.**
- **Attributes that may span extents.**
  - `$DATA` everywhere (write, truncate, valid-length publication,
    eviction), `$I30` `$INDEX_ALLOCATION` and `$BITMAP`, and resident-to-
    non-resident conversions all go through `nr_commit`, which follows the
    list.
  - `$MFT` `$DATA` and `$BITMAP` now go through the list as above.
  - `$ATTRIBUTE_LIST` itself is always one extent in its base record.
  - `$Bitmap` is never resized.
  - A new file's `$SECURITY_DESCRIPTOR` is written on a fresh record.
- **Names.**
  - Create, rename (two-name and one-name paths, case-only included),
    delete through the long name or the alias, and names in extension
    records (`names_unlink`) all count every `$FILE_NAME`.
  - `names_sync` never changes the count.
  - Files written by the earlier rounds with a count of 1 for two names are
    freed correctly: a delete never keeps a record with no name left.
- **Runlist changes.** No other path compares run counts.
- **Mirrored records.** Records 0–3 change only after the dirty flag is
  durable; a cut between their two copies leaves a dirty volume, which
  chkdsk repairs.

## Review fixes 2 (Codex review of c641847c6)

Review: `build/lead-scratch/fx-bc-ntfsw-review-1202.md` (one P1, one P2,
and an audit of every multi-step namespace operation). All four new
regressions in `tests/host/test_ntfs_rw.py` fail with the library of
c641847c6 put back in place, and pass with the fix.

Sources: ntfs-3g `src/ntfs-3g.c` `ntfs_fuse_rename` (link the new name,
then unlink the old one), `libntfs-3g/dir.c` `ntfs_link_i` (index entry and
`$FILE_NAME` added together, the entry taken back if the attribute fails)
and `libntfs-3g/attrib.c` `ntfs_attr_add` (an attribute the base record
cannot hold goes to an extent record after `ntfs_inode_free_space`).

1. **P1: a rename across directories unlinked the source first.**
   - Cause. When the record had no room for two names, the fallback removed
     the old names from the index before the destination entries were
     inserted. Room was checked in the file record only, so a destination
     index that needed a new block failed after the source was gone.
   - Fix: link first, then unlink, in every case.
     - `names_build` makes the new names and their index entries without
       changing anything.
     - `names_prepare` makes room in the destination index first. Its
       splits keep the tree valid and stay. While it runs, `names_reserve`
       keeps free the clusters the record step will need, so the index
       cannot take the last cluster the file needs.
     - `link_add` puts the names in the file record. If the record is full,
       the resident `$DATA` and then a resident descriptor move to
       clusters; with a list, non-resident `$DATA` moves to extension
       records. Then, as ntfs-3g's `ntfs_attr_add` does, the names go to a
       fresh extension record under a new or rebuilt list. The record is
       stored, then the index entries are inserted.
     - Only a complete new link lets the old link go. A failure at any step
       takes the whole rename back (`rename_undo`).
   - Case-only renames, and renames to the link's own 8.3 alias, collate
     with the old name, so both cannot be in the index at once.
     `rename_case` rewrites the colliding `$FILE_NAME` in place, in its
     record and then in its index entry. The length and collation are the
     same, so the entry keeps its place. Renamed to its alias, the alias
     becomes the WIN32_AND_DOS name and the long name is removed afterwards.
     Every step is undone on failure. Another hard link of the same file
     under the new name gives EEXIST.
   - Regression: `test_rename_into_a_full_directory_keeps_the_source`. The
     review's case: an 8 MiB volume with 4096 bytes free, `/d` with six
     197-character names, and `/A.TXT` moved there under a 204-character
     name.
     - With 4 KiB free: ENOSPC, and the strict walk, free space, ntfs-3g's
       checks, the record checks and the index allocations are all
       unchanged.
     - With 8 KiB free: the one index block that fitted stays (in use,
       accounted for); nothing else changes.
     - With 12 KiB free: the rename succeeds and is read back by ntfs-3g.
     - On c641847c6: ENOSPC and both names gone.
2. **P2: a refused rename leaked the clusters it had moved data to.**
   - Cause. `rename_room` moved the resident `$DATA` and descriptor to
     clusters, then refused, and neither committed nor freed them.
   - Fix: an undo journal (`undo_begin`, `undo_rollback`). Until an
     operation's commit point it notes every cluster run (`alloc_clusters`)
     and MFT record (`mft_alloc`) allocated, and it keeps the file record
     as it was. A failure stores the old record image first, then frees
     what it no longer references. While a journal is open, list cleanups
     wait, so the old extension records stay valid for the restored base.
     `$MFT` growth is not journaled: the MFT is larger, and no record
     references the new entries.
   - With the extension-record step above, the review's file no longer
     needs a refusal at all.
   - Regression: `test_rename_of_a_file_full_of_links_leaks_nothing`.
     `/A.TXT` has 150 bytes and four hard links made by ntfs-3g
     (`ntfs_link`).
     - The rename succeeds. Free space drops by exactly the data's one
       cluster. The link count is 6 (4 links + long name + alias) and the
       file has an attribute list. ntfs-3g reads every name back, and the
       record checks pass.
     - On a full volume: ENOSPC with nothing changed.
     - On c641847c6: ENOSPC, 8192 bytes leaked, and two orphan extension
       records.

**Fault injection.** The harness option `--failwrite N` fails only the
N-th write request: a transient device error, nothing of it reaches the
media, and later requests succeed. The command `writes` prints the count so
far. `fault_sweep` fails each write request of an operation once, on a
fresh copy, and compares the result with the states before and after the
operation. Each state covers the strict walk with hashes, free space,
`ntfsfix -n`, `ntfsresize --check`, the dirty flag, `record_problems`, and
the bytes of every directory's `$INDEX_ALLOCATION`. The result must be one
of:
- the state before;
- the state after, when the operation reported success;
- the state before except for free space that is lower by exactly the
  growth of a directory index, when a split made by the preparation stayed;
- for the last two requests of a delete, or of a cleanup after the commit
  point, the completed operation with the volume left dirty for chkdsk.

Results (counts are failed requests):

| Test | Requests | Before | Index grown | Post-commit |
| --- | --- | --- | --- | --- |
| `test_renames_survive_a_failed_write_anywhere` (11 scenarios) | 139 | 101 | 36 | 2 |
| `test_deletes_and_creates_survive_a_failed_write_anywhere` (7 scenarios) | 56 | 50 | 0 | 6 |

- Rename scenarios: into a directory that splits; across directories;
  within a directory; case only; to its own alias; of a directory; through
  an alias made by ntfs-3g; names into an extension record; an ntfs-3g link
  moved to another directory; case only of an ntfs-3g link; in a large
  directory.
- Delete and create scenarios: delete with an alias; with an ntfs-3g
  alias; of a link held in an extension record; in a large directory;
  create and mkdir with an alias; create in a large directory.
- On c641847c6 both sweeps fail at request 2. With only the dirty-flag fix
  (below) applied to c641847c6, 43 of the requests of eight scenarios still
  leave a different namespace on a volume reported clean (source lost or
  half renamed).

**Audit findings fixed (each found by the sweeps).**
- **Setting the dirty flag.** If the `$MFTMirr` copy failed after the
  primary was written, the volume was left dirty with a mirror mismatch.
  `ensure_dirty` now clears the flag again: the mount found the volume
  clean.
- **Delete.** Until the record leaves use, a failure puts back the index
  entries already removed (`names_undo`). They are kept before each
  removal (`names_gone`), because an internal-entry removal that fails
  halfway has already overwritten the key. A `$FILE_NAME` already stripped
  from its extension record returns there with its old instance, which the
  base's list still names. After the record is freed, what remains to free
  is left to chkdsk, and the volume stays dirty (`keep_dirty`; unmount no
  longer clears the flag).
- **`ix_remove` of an internal entry.** If the successor's leaf could not
  be stored, the key goes back in place of its copy, so the successor is
  not duplicated.
- **Splits.** `ix_grow` frees the clusters of a block whose directory
  record was never stored. `ix_unsplit` takes back a split whose parent or
  left block could not be stored: the parent points to the old block
  again, and the new block's bit is cleared.
- **Create and mkdir.** The names and their index room come first, then
  the record under the journal. A failure frees the record and a
  descriptor that went to clusters (that descriptor leaked before), and
  removes any entry already inserted. If a split rebuilt the directory's
  list in `sd2`, the inherited descriptor is computed again.
- **Allocation.** `alloc_clusters` sets the bitmap bits before it extends
  the stream, and a failed bitmap write clears what it may have set. The
  in-memory free count changes only with the bits.
- **Not undone by design.** A split made while preparing the destination
  index stays: a valid, emptier tree that is in use and accounted for, as
  ntfs-3g leaves one when a later step of `ntfs_link` fails. `$MFT` growth
  also stays.
- **Behaviour change.** With link-first, a rename within a directory
  generates the new alias while the old one still exists, so
  `Long name B.txt` gets `LONGNA~2.TXT` where Windows (unlink first) would
  reuse `~1`.

## fx-ntfswrite (2026-11-22)

Folders whose `$INDEX_ROOT` an attribute list keeps in an extension record,
resident `$DATA` in an extension record, deletes of any attribute-list file,
`$SII`/`$SDH` descriptor lookups, and the audit of the engine against
ntfs-3g 2026.9.28 and Linux v6.12.118 `fs/ntfs3`:
[fx-ntfswrite](fx-ntfswrite.md). Two residual crash windows join the list
above there (a root store failing after its base: a leaked index block; an
extension record whose release fails after its base: an unlisted record).

### fx-ntfswrite round 2 (2026-11-22)

Item 6 above ("Compressed and encrypted data stay read-only for writing") is
superseded for compression by the lead's round-2 decision: LZNT1-compressed
files are read, written and truncated (whole compression units, copy on
write), new files and folders in a compressed folder are compressed, and new
security descriptors enter `$Secure`; encrypted data keep EROFS. Details,
sources and the crash analysis: [fx-ntfswrite](fx-ntfswrite.md), "Round 2".
