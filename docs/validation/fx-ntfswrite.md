# fx-ntfswrite: NTFS writes in any folder, and an audit of the write engine

Directive: [fx-ntfswrite](../directives/fx-ntfswrite.md) (2026-11-22). Base
`aa6d54f3e` (`wt/beta-img53L`). Engine: `src/kernel/fs/ntfs_ro.c` (the
write engine of [fx-bc-ntfsw](fx-bc-ntfsw.md)); no ABI or SDK header changes.

fx-usbstick round 2 found every change refused (EOPNOTSUPP) in a folder whose
`$INDEX_ROOT` an attribute list keeps in an extension record (libntfs-3g
does this to a 70,000-entry folder). This round makes such folders, and the
other attribute-list layouts the reference implementations write, accept
create, rename, delete, write, extend and truncate, and audits the rest of
the engine against the same references.

## Sources (reference implementations, versions checked)

- **ntfs-3g 2026.9.28** (`configure.ac` `AC_INIT([ntfs-3g],[2026.9.28])`,
  source tarball SHA-256
  `ef4c631d943667885347047aaedf48443c96bf4979c1cf2576d94ef65ed90f46`; the
  host tools used by the tests are the same release, `ntfsresize v2026.9.28
  (libntfs-3g)`), <https://github.com/tuxera/ntfs-3g/releases/tag/2026.9.28>:
  `libntfs-3g/index.c` (`ntfs_ir_reparent`, `ntfs_ir_make_space`,
  `ntfs_ir_truncate`), `attrib.c` (`ntfs_attr_record_move_away`,
  `ntfs_resident_attr_resize`, `ntfs_attr_make_non_resident`,
  `ntfs_attr_update_mapping_pairs`), `inode.c` (`ntfs_inode_free_space`,
  `ntfs_inode_add_attrlist`, `ntfs_inode_sync_file_name`), `mft.c`
  (`ntfs_mft_data_extend_allocation`), `security.c` (`setsecurityattr`,
  `retrievesecurityattr`, `entersecurityattr`, `ntfs_set_ntfs_acl`),
  `volume.c` (`ntfs_logfile_reset`, `mftmirr_size`), `dir.c` (compression
  flag inheritance in `__ntfs_create`), `src/ntfs-3g.8.in` (`compression`,
  `nocompression`).
- **Linux v6.12.118 `fs/ntfs3`**,
  <https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/tree/fs/ntfs3?h=v6.12.118>
  (local copy verified byte-identical to the tag for `frecord.c`, `index.c`,
  `fsntfs.c`): `index.c` (`indx_get_root`, `indx_insert_into_root`: the root
  is resized in whichever record `ni_find_attr` returns), `frecord.c`
  (`ni_write_inode` skips `ni_update_parent` for every metafile,
  `ntfs_is_meta_file` in `ntfs_fs.h`; `ni_delete_all`), `fsntfs.c`
  (`ntfs_extend_mft`, `ntfs_loadlog_and_replay` → `ntfs_bio_fill_1`),
  `super.c` (`recs_mirr`).
- Microsoft on-disk structures:
  [ATTRIBUTE_LIST_ENTRY](https://learn.microsoft.com/en-us/windows/win32/devnotes/attribute-list-entry),
  [FILE_RECORD_SEGMENT_HEADER](https://learn.microsoft.com/en-us/windows/win32/devnotes/file-record-segment-header).

## Audit

| Area | Reference behaviour | Before this round | This round | Evidence |
| --- | --- | --- | --- | --- |
| `$INDEX_ROOT` in an extension record | ntfs-3g `ntfs_ir_reparent` moves the root to an extent when the base has no room (`ntfs_inode_add_attrlist`, `ntfs_attr_record_move_away`); ntfs3 resizes the root in the record that holds it | lists and reads; every change EOPNOTSUPP | the root is edited in its record (`v->rootref`/`rootrec`, `root_store`); the directory's base (bitmap bits, allocation runs) is stored first, then the root; a root that needs room in a full record moves out (`ix_root_move`) | `test_folder_whose_index_root_is_in_an_extension_record`, `test_full_folder_record_moves_its_root_out`, `test_seventy_thousand_entry_directory` (root moved by libntfs-3g), power-cut and failed-write sweeps |
| resident `$DATA` in an extension record | ntfs-3g `ntfs_inode_free_space` moves attributes after the names out of a full base; `ntfs_resident_attr_resize` edits `ctx->mrec`; `ntfs_attr_make_non_resident` | EOPNOTSUPP | rewritten and resized in its record (`data_ext_set`); made non-resident into fresh extension records when it outgrows it (`data_ext_out`) | `test_resident_data_in_an_extension_record`, power-cut and failed-write sweeps |
| delete of a file with an attribute list | ntfs-3g/ntfs3 free every extent of every attribute and every extension record | streams gathered by ASCII name (≤16 characters) into a 1,024-run table, otherwise EOPNOTSUPP | base out of use, then each extension record once, barrier, then the clusters of every extent decoded from the released images (any name, flags, fragment count) | `test_runlist_spills_into_extension_records`, `test_resident_data_in_an_extension_record`, sweeps |
| `$INDEX_ALLOCATION` / `$BITMAP` spilled to extension records | ntfs-3g `ntfs_attr_update_mapping_pairs` | a failed index growth left the extension records it had spilled to in use, and left its list cleanups pending for a later operation | `ix_nr_commit` notes them, `ix_grow` frees them when the directory record was never stored; every write operation starts with no pending cleanup (`rw_enter`) | `first entry of a full folder record` failed-write sweep |
| `$MFT` growth | ntfs-3g `ntfs_mft_data_extend_allocation` changes only `$DATA`'s sizes; ntfs3 never refreshes metafile duplicates | record 0's `$FILE_NAME` sizes rewritten, the root's index entry not (a chkdsk "minor" difference on every image whose MFT grew) | record 0's `$FILE_NAME` left as format wrote it; the root's own `.` name is not refreshed either | the checker on every `verify` |
| `$Bitmap`, `$MFT:$BITMAP` | bits set before the records that reference them, cleared after | unchanged | unchanged | checker stage 1 (`$Bitmap` equal to owned clusters, `$MFT:$BITMAP` equal to in-use flags) |
| `$MFTMirr` | ntfs-3g `mftmirr_size`, ntfs3 `recs_mirr`: the records `$MFTMirr`'s size holds | `mirror_records` from `$MFTMirr`'s data size; copy after primary, reversed for the clean flag | unchanged | `test_dirty_flag_clear_never_leaves_a_stale_mirror`, power-cut sweeps |
| `$LogFile`, clean marking | ntfs-3g `ntfs_logfile_reset`, ntfs3 `ntfs_bio_fill_1`: a clean journal is filled with 0xFF before the first write; dirty flag set first, cleared last | as the references | unchanged | `test_clean_windows_journal_is_emptied_before_the_first_write`, `test_dirty_recovery_and_hibernated_volumes_are_refused` |
| sparse files | ntfs-3g fills holes on write; Windows `SetEndOfFile` extends with a hole | as the references | unchanged | `test_sparse_files_allocate_on_write`, `test_filling_a_whole_sparse_run_is_kept` |
| compressed files and folders | ntfs-3g reads and updates compressed files; with `compression` (its default) new files in a compressed folder are compressed, with `nocompression` they are not | compressed files unreadable (EOPNOTSUPP), data writes and truncation refused (EROFS); new files in a compressed folder uncompressed | round 1: rename works and delete frees compressed streams by decoding their mapping pairs (`extent_free`). Round 2: read, written and truncated (LZNT1, whole units), created compressed in a compressed folder; see "Round 2" | `test_compressed_files_are_written_like_windows`, `test_rewrites_of_compressed_units_follow_their_content`, `test_new_files_in_a_compressed_folder_are_compressed`, `test_power_cut_during_compressed_writes`, failed-write sweep |
| encrypted files | ntfs-3g refuses without `efs_raw` | EROFS for data writes; delete failed (EOPNOTSUPP after the record left use) | EROFS unchanged; rename and delete free the stream (`extent_free`) | `test_encrypted_files_refuse_data_writes_and_can_be_deleted` |
| security descriptors | inheritance as Windows (`build_inherited_id`); ids looked up in `$SII`, equal descriptors in `$SDH` (`setsecurityattr`); a new one entered in `$Secure` (`entersecurityattr`) | linear `$SDS` scan, abandoned after 1 MiB or 4,096 entries (the parent's descriptor then became the default) | round 1: `$SII` lookup by id, `$SDH` lookup by hash with whole-descriptor compare. Round 2: a descriptor not yet in `$Secure` enters it (`$SDS` and its mirror, `$SII`, `$SDH`); see "Round 2" | `test_descriptors_are_found_through_the_secure_indexes` (4,200 descriptors), `test_new_descriptors_enter_secure`, `test_secure_grows_across_blocks_and_index_splits`, `ntfssecaudit -a` |
| short names | Windows 8.3 generation | as Windows | unchanged | `test_short_names_are_generated_like_windows`, `test_short_names_match_windows_vectors` |
| duplicated information | ntfs-3g refreshes the index copy from `$STANDARD_INFORMATION` and only `allocated_size` of the record copy; ntfs3 skips metafiles | both copies refreshed together | unchanged for files; metafiles left alone (record 0 on MFT growth, the root's `.`) | the checker's minor list (base `aa6d54f3e` fails `test_mft_with_attribute_list_grows_consistently` and `test_operations_read_back_by_ntfs3g` on it) |

## Decisions

1. **Where the root is edited.** The engine keeps the root where it is
   (base or extension record), as ntfs3's `indx_insert_into_root` does, and
   moves it out only when the base has no room for the subnode pointer a
   reparent needs, as ntfs-3g's `ntfs_ir_reparent`. The record that holds the
   root is stored after the base record (bitmap bits, allocation runs), so a
   cut between the two never leaves a root pointing outside the allocation.
2. **Moving the root.** `ix_root_move` writes the root to a fresh extension
   record (durable), rebuilds the base's list (`list_build`, which may move a
   name or a non-resident attribute out as Windows does when a record
   fills), stores the base, then cleans up the old copy. Outside an
   operation's journal it runs under a local undo journal, so a failure
   before the base is stored frees every record and cluster it allocated.
3. **Resident `$DATA` in an extension record.** Rewritten in place: the base
   (times) first, then the single record store that changes the value, so a
   failure never reports an error after the new value is stored. Growing
   past the record: clusters written and flushed, extents spilled to fresh
   extension records under the undo journal, the base store is the commit
   point, the stale resident copy is removed afterwards (list cleanup).
4. **Metafile duplicated information.** Not refreshed (record 0 on MFT
   growth, the root's `.`), following ntfs3; mkntfs writes both copies equal
   and they stay equal.

## Power-cut safety

The engine has no journal; it orders writes with flushes
([fx-bc-ntfsw](fx-bc-ntfsw.md), "Crash ordering"), like the FAT path: a cut
leaves leaks for chkdsk, never a lost name, a cluster referenced and free, or
stale data exposed. The new paths follow the same rules: new extension
records are durable before the base that lists them; the base is durable
before the root record that may point to its new blocks; a released base
precedes its extension records, and both precede freeing their clusters.

Measured: `test_power_cut_in_a_folder_whose_root_is_in_an_extension_record`
cuts at every one of its 227 write requests (`NTFSW_CUT_STEP=1`, 908
states, 425 s on the final engine) in four loss modes
(nothing, everything, the newest, every second request of the unflushed
window are lost) through a sequence that moves a root, splits a moved root's
index, renames, deletes and edits resident `$DATA` in extension records.
Every state reads back through ntfs-3g and the engine's strict walk; each
file is in its old or new state; the chkdsk-style checker reports only leaks
(clusters, records or index blocks marked in use and unreferenced, unlisted
extension records, names chkdsk would recover) and the duplicated keys of a
split cut short (documented in fx-bc-ntfsw: duplicates, never losses).

Residual windows (documented, not hidden): a root in an extension record
whose store fails after the base's leaves the new index block marked and
unreferenced (a leak; the index stays correct); an extension record whose
release fails after its base left use stays in use, unlisted (a leak).

## Host checker

`tests/host/ntfs_chkdsk.py` is an independent chkdsk-style check written
from the on-disk layout (no code shared with the engine): fixups and
headers, `$MFT:$BITMAP` against in-use flags, attribute lists against the
records they name, extents continuous with sizes in the first, every
cluster owned once and `$Bitmap` equal to the owned set, link counts; every
`$I30` B-tree (root wherever the list puts it, block VCNs, collation order,
leaves at one depth, bitmap equal to reachable blocks), every entry naming an
in-use record that holds that name, every name indexed once, WIN32/DOS pairs;
security ids present in `$SII`; the dirty flag. It classifies leaks
(`(leak)`, unreferenced bits) and duplicated keys apart from damage, and
reports duplicated-information differences as minor (the root's own `.`
entry exempt: libntfs-3g refreshes it from `$STANDARD_INFORMATION` only).
Every `verify` of `tests/host/test_ntfs_rw.py` requires it to report
nothing, beside `ntfsfix -n`, `ntfsresize --check`, ntfscat/ntfsls read-back
and the engine's strict walk.

## Decisions needed (owner or lead) — resolved

Round 1 asked three questions; the lead decided them on 2026-11-22 12:05
(directive, "Lead decisions on round 1"): port LZNT1 compression and
compressed write/truncate from ntfs-3g and ntfs3 as a whole, with new files
in a compressed folder created compressed; enter new security descriptors in
`$Secure` as Windows and ntfs-3g do; accept the two round-1 leak windows if
chkdsk reclaims them. All three are implemented below ("Round 2").

## Round 2 (lead decisions of 2026-11-22 12:05)

### Sources (versions checked)

- **Linux v6.12.118 `fs/ntfs3`** (local copies verified byte-identical to
  the stable tag on git.kernel.org, 2026-11-22): `lznt.c` (SHA-256
  `5475b58c871253b49dc93709641ad300c08b1e066e3d675423fb742ecc2dc96b`, Git
  blob `f818d97850049ce88dd69e55b72c8844ba84cf91`: `compress_chunk`,
  `decompress_chunk`, `longest_match_std`, `compress_lznt`,
  `decompress_lznt`), `frecord.c` (`ni_read_frame`, `ni_write_frame`: the
  frame decision and `attr_make_nonresident` of a resident compressed
  value), `attrib.c` (`attr_is_frame_compressed`), `inode.c`
  (`ntfs_create_inode`: a regular file in a compressed folder is created
  compressed, its resident `$DATA` flagged `ATTR_FLAG_COMPRESSED`).
- **ntfs-3g 2026.9.28** (tarball SHA-256
  `ef4c631d943667885347047aaedf48443c96bf4979c1cf2576d94ef65ed90f46`):
  `libntfs-3g/compress.c` (`ntfs_compressed_attr_pread`,
  `ntfs_is_cb_compressed`, `ntfs_comp_set`), `attrib.c` (`ntfs_attr_add`:
  `ATTR_IS_COMPRESSED` on `$DATA` and a compressed folder's `$I30`
  `$INDEX_ROOT`; `ntfs_non_resident_attr_shrink`: whole compression blocks;
  `ntfs_attr_shrink_size`), `dir.c` (`__ntfs_create`: files and folders in a
  compressed folder), `security.c` (`entersecurityattr`,
  `entersecurity_data`, `entersecurity_indexes`, `entersecurity_stuff`,
  `setsecurityattr`, `ntfs_get_ntfs_acl`, `ntfs_set_ntfs_attrib`), `inode.c`
  (`ntfs_inode_sync_file_name`: `$FILE_NAME` flags follow
  `$STANDARD_INFORMATION`), `ntfsprogs/ntfssecaudit.c` (the independent
  `$Secure` audit the tests run).

### Compressed files (LZNT1)

- **Code.** The LZNT1 chunk codec is ported from Linux `lznt.c`
  (`src/kernel/fs/ntfs_lznt.inc`, notice
  `docs/licenses/linux-ntfs3-lznt-v6.12-NOTICES.txt`, credits row "Linux ntfs3
  LZNT1 codec"); the changes are listed in the file (16-bit unit offsets in a
  16 KiB hash table the engine owns instead of pointers; whole 4096-byte
  chunks only; no best-compression level). Frame assembly and everything
  else is the engine's own, following the behaviour of the references.
- **Units.** A compressed `$DATA` (flag `0x0001`, method LZNT1) is cut into
  units of 16 clusters (64 KiB at 4 KiB clusters). Clusters over 4 KiB are
  refused with EOPNOTSUPP, as Linux (`NTFS_LZNT_MAX_CLUSTER`) and Windows do.
  A unit is held in four 16 KiB pieces (the page source gives nothing
  larger); an LZNT1 chunk never crosses a 4 KiB boundary of the uncompressed
  unit, so only compressed chunks straddling two pieces are staged.
- **Reading** (`cu_layout`, `cu_load`, `packed_read`). As ntfs-3g reads a
  unit: its first cluster a hole, a hole (zeros); a hole further on,
  compressed (its real clusters first); otherwise its data as is; with
  Linux's checks (real clusters after a hole: EIO; a unit the end of the
  allocation cuts short without a hole: data as is). Chunks are framed as
  Linux `decompress_lznt` frames them; bytes past the valid data length read
  as zeros. `ntfs_ro_pread` keeps the last unit it decompressed for that file
  (forgotten by every write operation). The reader's former EOPNOTSUPP for
  compressed files (`segment`, `node_info`) is lifted; encrypted streams and
  other compression methods keep it.
- **Writing** (`cw_apply`, `cw_store`, `cw_splice`, `cw_commit`). A write
  rewrites whole units, each decided as Linux `ni_write_frame` and ntfs-3g
  `ntfs_comp_set` decide: all zero, a hole; an LZNT1 stream whose length with
  its two-byte terminator saves at least one cluster, compressed into the
  clusters it needs (the last one zero-filled) followed by a hole; otherwise
  stored as it is in all 16 clusters. Bytes from the valid data length to the
  write are zeros (Windows' ValidDataLength): the units they touch are
  rewritten, units wholly inside become holes.
- **Truncation.** Down: whole units stay allocated (ntfs-3g
  `ntfs_non_resident_attr_shrink` rounds the first free VCN up to a unit),
  units past the new end are freed after the record; the bytes the cut
  leaves in the last unit lie past the valid data length and read as zeros.
  Up: holes (Windows `SetEndOfFile`), the valid data length unchanged.
- **Resident values.** A compressed file's small value stays resident with
  the flag (ntfs-3g, ntfs3); outgrowing the record it becomes compressed units
  (`ni_write_frame`'s `attr_make_nonresident`), also when the value lives in
  an extension record (`data_ext_out`) or moves out to make room for names
  (`attr_evict`).
- **Creation.** In a folder with `FILE_ATTRIBUTE_COMPRESSED` new files and
  folders get the attribute in `$STANDARD_INFORMATION` and their names, a
  file's empty `$DATA` and a folder's `$INDEX_ROOT` `ATTR_IS_COMPRESSED`
  (ntfs-3g `__ntfs_create`, `ntfs_attr_add`; Windows' default). The flag on a
  folder's `$INDEX_ROOT` only records its state and is ignored by the reader.
- **Names.** A `$FILE_NAME` now duplicates the sparse and compressed bits of
  `$STANDARD_INFORMATION` with the other four (`FN_DUP_FLAGS`, ntfs-3g
  `ntfs_inode_sync_file_name`): a renamed compressed file lost the bit
  before.

**Deviation from both references, power-cut safety as the FAT path.**
Linux (`attr_allocate_frame`) and ntfs-3g (`ntfs_compress_overwr_free`)
rewrite a compressed unit in its own clusters: a cut in the middle leaves a
stream that no longer decompresses, so bytes outside the write are lost. The
engine rewrites in place only a unit stored as it is that stays so (exactly
the bytes the write changes, as an ordinary stream or FAT does); every other
unit goes to fresh clusters, durable with their `$Bitmap` bits before the
record that maps them, and the clusters it replaces are freed only once that
record is durable. A cut leaves the old or the new unit; a failure before the
record frees the new clusters; at worst clusters leak.

**Memory.** Four 16 KiB pieces twice (uncompressed and compressed unit) and a
16 KiB chunk buffer, taken on the first compressed read; a 16 KiB hash table
on the first compressed write; `HELD_MAX` 384 (was 256) and five more
streams. `-Wframe-larger-than=4096` holds.

### New descriptors in `$Secure` (`sec_enter`)

As ntfs-3g `entersecurityattr`: the id after the last `$SII` key
(`FIRST_SECURITY_ID` 0x100 for an empty index); the `$SDS` offset after that
entry, rounded to 16 bytes, moved to the next 256 KiB block pair when the
entry would end in the mirror block; the 20-byte header and the descriptor
written there and 256 KiB further, the bytes newly inside `$SDS` zeroed
(`entersecurity_stuff`); `$SDS`'s size set to the end of the mirror copy
(`ntfs_attr_shrink_size`); then the `$SII` entry, then the `$SDH` entry
(data padded with 0x00490049). The index engine of `$I30` now edits view
indexes too (`ix_open_index`: attribute name, 4-byte `COLLATION_NTOFS_ULONG`
or 8-byte `COLLATION_NTOFS_SECURITY_HASH` keys; entries keep their data when
a split promotes or moves them), so `$SII`/`$SDH` grow, split and gain
index blocks like a folder index. A create falls back to the round-1
`$SECURITY_DESCRIPTOR` attribute only when `$Secure` cannot be extended
(EOPNOTSUPP layout or ENOSPC).

Crash order: `$SDS` bytes, then its size, before `$SII` names the entry;
`$SII` before `$SDH` (an id is found only through `$SDH`, so it is never
handed out before `$SII` has it); `$SDH` before a record carries the id. A
failure entering either index takes back what reached it, `$SDH` first
(`sec_unenter`: an entry inserted into an index block is durable before the
record store that may fail; the failed-write sweep found the `$SDH`-only
case). Deviations from ntfs-3g: that rollback (ntfs-3g leaves partial
entries), and the 16-byte alignment gap is zeroed only within a block (ntfs-3g
zeroes it at the new offset even after moving to a new block pair, i.e. in
the previous mirror block).

### Crash residue (lead decision 3)

The engine has no journal; a cut or a failed write leaves at most leaks,
which chkdsk reclaims, as ntfs-3g leaves them:

- round 1: an index block marked and unreferenced when a root in an
  extension record fails to store after its base; an extension record that
  stays in use, unlisted, when its release fails after its base left use;
- round 2: new compressed units' clusters marked and unreferenced (a cut
  before the record), replaced clusters still marked (a cut or failure after
  the record, before the `$Bitmap` update); `$SDS` bytes past the last entry
  (unused; the next descriptor overwrites them, as ntfs-3g notes); an `$SII`
  entry without its `$SDH` entry (an unused descriptor; the checker reports
  it as a leak, chkdsk removes it).

The power-cut sweeps accept exactly these; nothing referenced is ever
freed, no unit is torn outside the bytes a write changes.

### Evidence (round 2)

- Host checker `tests/host/ntfs_chkdsk.py`, stage 3 extended: the `$SII`
  and `$SDH` B-trees (order, blocks, depth, bitmap), every entry's data
  naming a `$SDS` entry whose header repeats it, the descriptor hashing to
  it, inside one even block with an equal mirror copy, every `$SII` id in
  `$SDH` and the reverse; `test_the_checker_finds_secure_damage` proves it
  reports a damaged mirror copy.
- `ntfssecaudit -a` (ntfs-3g 2026.9.28) audits `$Secure` after the
  `$Secure` tests; it insists on uid 0 even for an image file, so it runs in
  a user namespace (`unshare -r`, no privilege over anything else).
- New tests (`tests/host/test_ntfs_rw.py`): the five compressed tests and
  three `$Secure` tests named in the audit table; seven failed-write
  scenarios (compressed rewrite, in-place incompressible write, append past a
  gap, truncation, resident value made units, create in a compressed folder,
  first file under a new descriptor). The power-cut sweep of compressed
  writes cuts at every one of its 60 write requests in four loss modes
  (240 states): every 512-byte block of the file holds its old or new bytes.
  The failed-write sweep accepts a new outcome for data writes: bytes
  rewritten in place before a later write fails (each block old or new,
  nothing else changed: the FAT path's semantics, ordinary streams included).
- Two round-1 tests depended on a new file's base record holding its own
  descriptor attribute (about 100 bytes): `test_power_cut_during_spill_sparse_fill_and_aliases`
  now writes 260 fragments (was 200) so the runlist still spills, and
  `test_rename_of_a_file_full_of_links_leaks_nothing` asserts that the
  volume lost exactly the clusters the renamed file gained (the data takes a
  cluster while the list ntfs-3g made non-resident returns to the base and
  frees its own; net zero) instead of a fixed 4096 bytes; its full-volume
  ENOSPC branch is unchanged. The round-1 `$Secure` test reads the inherited
  descriptor through libntfs-3g (`ntfs_get_ntfs_acl`) instead of the file's
  attribute.
- Read path: `tests/host/test_ntfs_ro.py`
  `test_compressed_files_are_read`, the VFS fixtures
  (`tests/host/test_ntfs_vfs.py`, `tests/host/fs/test_ntfs.c`
  `check_compressed`), `scripts/test/ntfs_fixtures.py` (`EXPECT_STATUS`:
  the compressed file is hashed against ntfscat) and the two
  `ntfs-compressed-*` cases of `tests/suites/f4-media.json` (now the
  predicates of a readable fixture; not run: no QEMU in this round).

### Limits left

- A stream holds at most 1024 runs (fx-bc-ntfsw `RUN_MAX`). Windows lays a
  compressible file out as one data run and one hole per unit, so such a
  file of more than about 512 units (32 MiB at 4 KiB clusters) is refused
  with EOPNOTSUPP, for reading and writing; incompressible units merge into
  long runs and are not limited this way.
- Compressing or decompressing an existing file in place (Windows'
  "Compress contents" on a file, `FSCTL_SET_COMPRESSION`) is not offered:
  the write API sets only read-only, hidden, system and archive.
