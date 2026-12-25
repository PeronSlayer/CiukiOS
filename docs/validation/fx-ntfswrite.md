# fx-ntfswrite: NTFS writes in any folder, and an audit of the write engine

Directive: fx-ntfswrite (`docs/directives/fx-ntfswrite.md`, in git history) (2026-11-22). Base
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

## Round 3 (lead decisions of 2026-11-22 13:38)

### Sources (versions checked)

- **Linux v6.12.118 `fs/ntfs3`** (the local copies of round 1): `record.c`
  `mi_new_attt_id` (an attribute instance below 0x7fff from the counter,
  else the lowest unused one), `file.c` `ntfs_fileattr_set` and
  `frecord.c` `ni_set_compress`/`ni_new_attr_flags` (compression changed for
  directories and for *empty* files only: "one can change sparsed/compressed
  only for empty files"), `attrib.c`/`record.c` (`attr_set_size`,
  `mi_pack_runs`: only the records whose runs changed are repacked).
- **ntfs-3g 2026.9.28**: `libntfs-3g/attrib.c`
  (`ntfs_attr_update_mapping_pairs` rewrites the extents from the first
  changed VCN on and keeps those before it; `ntfs_mapping_pairs_build` cuts
  an extent at its stop VCN, inside a run if needed; instance counters wrap
  with `& 0xffff`), `security.c` `ntfs_set_ntfs_attrib` (a folder's
  compression is its `FILE_ATTRIBUTE_COMPRESSED` and the `ATTR_IS_COMPRESSED`
  flag of its `$I30` `$INDEX_ROOT`; no conversion of a file's data),
  `ntfsprogs/ntfssecaudit.c` `audit_sds` (see "Observations").
- **Microsoft**: "The Four Stages of NTFS File Growth, Part 2" (AskCore
  blog, learn.microsoft.com/archive/blogs/askcore): an attribute list has a
  hard-coded upper limit of 256 KB; Windows XP Command-line reference
  "Compact" (TechNet bb490884, learn.microsoft.com/previous-versions/
  windows/it-pro/windows-xp/bb490884): `compact [{/c|/u}] [/s[:dir]] [/a]
  [/i] [/f] [/q] [FileName[...]]`, /c and /u "the specified directory or
  file", /s every subdirectory, /a hidden or system files, /i ignores
  errors, /f forces the compression of a file a crash left partly
  compressed, /q only the essential information; the current Windows Server
  "compact" page (learn.microsoft.com/windows-server/administration/
  windows-commands/compact). No Microsoft page shows compact's output; the
  lines follow a published sample (blogs.lessthandot.com, "compressing files
  with NTFS compression", 2011): " Listing ...", " New files added to this
  directory will [not] be compressed.", " Setting the directory ... to
  compress new files [OK]", " Compressing files in ...",
  "name  352256 :  143360 = 2.5 to 1 [OK]", "9 files within 2 directories
  were compressed.", "1,833,822 total bytes of data are stored in 435,158
  bytes.", "The compression ratio is 4.2 to 1.", "Of 8 files within 1
  directories", "0 are compressed and 8 are not compressed.". The /U lines
  and the per-file listing line (not in the sample) use the same layout.

### Run lists of any length (lead decision 1)

- **Streams.** The first 1,036 runs (the former `RUN_MAX` 1,024 and its
  rounding) stay in the stream's own pages; further pages hang from a
  directory of directory pages taken from the mount's page source. The
  kernel's source (`ntfs_fs.c`) gives them a budget, `fs_ro_page_budget()`
  (a quarter of the free pages, as directory snapshots): past it a call
  fails with ENOMEM, never a truncated list. Scratch streams return their
  far pages at the next public call; `$MFT`, `$Bitmap`, the read cache and
  the `$I30` streams keep what their runs need. The classic workspace (fixed
  arena, no page source) keeps its old limits: EOPNOTSUPP past 1,036 runs,
  16 KiB lists.
- **Attribute lists** are read through a sliding 16 KiB window (no list is
  too long to read) and rebuilt in 16 KiB chunks, heap-sorted, written
  resident or in fresh clusters, up to Windows' own 256 KB limit (EFBIG past
  it, before anything is written). The tables of an operation (records it
  wrote, list cleanups, journal records, a list's distinct records) are
  page-backed (`NEWREF_MAX` 8, `EXT_MAX` 128 and `UNDO_RECS` 32 are gone).
- **Incremental extent rewrite** (`nr_plan`, as ntfs-3g
  `ntfs_attr_update_mapping_pairs` and Linux `mi_pack_runs` touch only what
  changed): each extent of a listed attribute is compared with the new run
  list (`runs_same`); the extent at VCN 0 (it holds the sizes), every
  changed one and the last one when the stream grew past it are written to
  fresh extension records, the rest keep their records untouched. Crash
  order as before: new records durable, then the base (the commit point),
  then the replaced instances are stripped (list cleanup). A write in the
  middle of a 1.1 GiB compressed file (102 extents) moves at most four of
  them (test below).
- **Cost per operation** no longer grows with the file: run lookups are
  binary searches (`run_index`), a compressed unit is spliced into the run
  list locally (`cw_splice`; round 2 rebuilt the whole list per unit),
  sparse fills start at the run holding the first cluster, and the read
  path keeps the last file's run list until a write operation
  (`node_cached`), so sequential reads of a file of many extents walk its
  extension records once.
- **Attribute instances** follow Linux `mi_new_attt_id`: a list re-added
  at every append would otherwise wrap the 16-bit counter onto an instance
  in use after 65,536 rebuilds.
- Defects found and fixed while testing this round: the last listed extent
  of a stream that grew was dropped as if it ended at UINT64_MAX (`ldrop`
  now carries its real last VCN); an append wrote one extension record per
  appended run (the last extent is now rewritten with the new tail, as
  ntfs-3g refills the last record); a far directory page leaked when the
  budget refused the page under it.

### Lead decision 2: the two deviations kept, and why

- **Compressed units rewritten into fresh clusters.** Linux
  (`ni_write_frame`) and ntfs-3g (`ntfs_compressed_pwrite`) rewrite a
  compression unit in its own clusters. A unit is one LZNT1 stream: a power
  cut after some of its sectors reached the disk leaves a stream that no
  longer decompresses, so bytes the write never touched are lost (Windows
  has the same exposure for data; its `$LogFile` protects metadata only).
  The engine has no journal and promises the FAT path's guarantee (each
  block old or new); writing the new unit elsewhere, durable before the
  record that maps it, and freeing the old clusters after, keeps the old or
  the new unit whole. Cost: free space for one batch of units (256 runs),
  more fragmentation than in place, and leaked clusters after a cut, which
  chkdsk reclaims.
- **`$Secure` rollback.** An index entry is durable before the record store
  that may fail. ntfs-3g leaves a partial entry; here it is taken back
  (`$SDH` first): an `$SDH` entry without `$SII` would let a later create
  find the descriptor by hash and stamp its id on files whose id Windows
  then cannot resolve through `$SII` (the descriptor lookup by id), and an
  `$SII` entry without `$SDH` is only a leak. The rollback costs one more
  index removal on a failure path.

### Compressing and uncompressing in place (lead decision 3)

- **Engine** (`ntfs_rw_set_compression`, `ntfs_rw.h`). A folder: its
  `FILE_ATTRIBUTE_COMPRESSED` and its `$I30` `$INDEX_ROOT`
  `ATTR_IS_COMPRESSED`, wherever the root lives (an extension record too),
  as ntfs-3g `ntfs_set_ntfs_attrib`; files created in it afterwards are
  compressed (round 2). A file: both references refuse non-empty files;
  Windows converts the data, so the engine does it with its own power-cut
  safe steps:
  - compress: (1) every 16-cluster unit becomes wholly allocated or wholly
    a hole (a sparse file's partly allocated units are filled with zeros,
    the last unit completed), then one base-record commit flags the
    attribute compressed (cunit 16 clusters, header with the compressed
    size, sparse flag cleared, `FILE_ATTRIBUTE_COMPRESSED` set): every unit
    then reads as stored as it is, so the bytes are the same before and
    after; (2) unit by unit as the compressed write path decides (zeros
    become holes, a unit whose LZNT1 stream saves a cluster is stored
    compressed in fresh clusters), committed in batches;
  - uncompress: (1) every unit not already stored as it is is written as it
    is into sixteen fresh clusters (holes as zeros: a non-sparse attribute
    has no holes), in batches, the attribute still compressed; (2) one
    commit clears the flags and cuts the allocation to the data, then the
    clusters past it are freed;
  - a resident value keeps its place and changes only its flag (as round 2
    creates it); a file's write time is kept (Explorer shows a compressed
    file's date unchanged), only the change time moves;
  - `force` runs step 2 of a compression again over a file already flagged
    (COMPACT /F: "a file that was partly compressed when the operation was
    interrupted"); encrypted files, other compression methods and clusters
    over 4 KB answer EOPNOTSUPP (Windows cannot compress there either);
    ENOSPC leaves a readable, partly converted file.
  - Crash analysis: before a commit the new clusters leak, after it the
    replaced ones until they are freed; every state between reads the same
    bytes (the power-cut sweep checks it).
- **Kernel and ABI.** `fs_ro_write_ops.set_compression` (NTFS only, exFAT
  null), `fs_ro_set_compression` (change notification
  `FILE_NOTIFY_CHANGE_ATTRIBUTES`); `fs_ro_node.ext`/`allocated`. System call
  98 (no new number): `CIUKI_ATTR_COMPRESSED` 0x800 reported by GET on NTFS
  and accepted (ignored, as `SetFileAttributes` ignores it) by ATTRIBUTES;
  SET masks `CIUKI_FILE_INFO_COMPRESSION` 64 and
  `CIUKI_FILE_INFO_COMPRESSION_FORCE` 128, outside `CIUKI_FILE_INFO_SETTABLE`
  (still 15: a mask built from it never converts data),
  needing the write right on the object (FSCTL_SET_COMPRESSION needs read
  and write data access); GET flag `CIUKI_FILE_INFO_COMPRESSIBLE` 8
  (writable NTFS, clusters of 4 KB at most); `allocated` (size on disk) is
  a compressed or sparse file's real clusters, 0 for a resident value, as
  Windows' Properties shows. FAT and network paths answer EOPNOTSUPP. SDK:
  `ciuki_set_compression(path, compressed, force)`.
- **COMPACT** (`apps/terminal/compact.inc`): the XP switches above; without
  /C or /U it lists; without a file name /C and /U act on the current
  directory and the files in it (the sample); a directory named explicitly
  changes only its own state unless /S is given (the reference: setting a
  directory does not change the files already in it); files already in the
  requested state are skipped unless /F; /I reports each error ("[ERR]")
  and goes on.
- **Files** (`apps/files/compress.inc`): the General page shows Windows XP's
  Advanced Attributes check box "Compress contents to save disk space" where
  every selected item can be compressed; for a folder XP asks (Confirm
  Attribute Changes) whether the change goes to the folder only or to its
  subfolders and files as well, the second being the default: libdeskui
  shows one dialog at a time, so the sheet carries that choice as a second
  check box, checked by default. The work runs on a worker thread (a large
  file takes as long as rewriting it); the view refreshes when it ends and
  its first error is shown then.

### Evidence (round 3)

- `tests/host/test_ntfs_rw.py`, new: `test_run_lists_have_no_limit_on_a_paged_mount`
  (two files of 1,500 fragments at 512-byte clusters on the paged mount,
  read back by ntfs-3g, the checker and the engine; the classic workspace
  still refuses them; rewrite, append, truncate, rename, delete, free
  space back; a budget of one page refuses with ENOMEM and changes
  nothing; no page held after any unmount),
  `test_files_over_1_gib_compressed_and_sparse` (1.1 GiB compressed file
  written by the engine: more than 30,000 runs in about 100 extension
  records, read back by ntfscat and the engine; a write in the middle keeps
  all but at most four extents in place; append, truncation; a 1.5 GiB
  sparse file of 3,000 islands written by libntfs-3g, read, hole filled,
  appended, truncated; checker clean),
  `test_compression_is_changed_in_place_as_windows`,
  `test_compression_change_runs_out_of_space_and_is_forced_again`,
  `test_power_cut_during_compression_changes` (every write request, four
  loss modes: the files always read the same bytes, only leaks).
- The harness gained `--paged [--budget N]` (the kernel's mount: a
  core-sized workspace and a page source; the pages still held are printed
  after every unmount) and the `compress`, `uncompress` and
  `forcecompress` commands; `write` makes its pattern per 1 MiB call.
- `tests/host/desktop/terminal_test.c`: COMPACT listing, /C, skip of a file
  already compressed, /F, /U /Q, /C /S (directories and files), a refusal
  ("[ERR]") and /I. `tests/host/desktop/files_properties_test.c`: the check
  box appears only where the volume compresses, a file and a folder (with
  and without its subfolders) are converted on the worker, an error is
  reported.

### Observations

- `ntfssecaudit -a` prints "Security attribute is too long ... 1 errors in
  $SDS-2" on any volume after a descriptor was added (round 2 engine as
  well): `audit_sds` reads the next entry's header "in anticipation" past
  the end of `$SDS`, whose size ends exactly at the last mirror entry as
  ntfs-3g `entersecurity_data` sets it (`ntfs_attr_shrink_size`), and finds
  the stale buffer. The tool does not count it ("No errors were found");
  the tests check that verdict and the checker's own `$Secure` audit.

### Limits left

- The classic workspace (no page source; not the kernel's mount) keeps
  1,036 runs per stream and 16 KiB lists.
- An attribute list stops at Windows' 256 KB (EFBIG).
- Win32: `GetFileAttributes` does not yet report
  `FILE_ATTRIBUTE_COMPRESSED` and `DeviceIoControl(FSCTL_SET_COMPRESSION)`
  is not routed to system call 98; Files does not draw compressed files in
  blue (an XP Folder Options choice). (Closed in round 4.)
- Files shows no progress window for a long conversion (it runs in the
  background and the folder refreshes at the end). (Closed in round 4.)

## Round 4 (lead decisions of 2026-11-22 16:20)

### Sources (versions checked)

- **[MS-FSA] File System Algorithms**, revision 42.0, published 2025-09-09
  (v20250909), the PDF linked from
  <https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-fsa/>:
  2.1.1.5 (Stream: `IsCompressed`, `IsSparse` "TRUE if the object store is
  storing a sparse representation of the stream"), 2.1.5.10.9
  FSCTL_GET_COMPRESSION (a directory reports its
  `FILE_ATTRIBUTE_COMPRESSED`, a data stream its `IsCompressed`; an output
  buffer under two bytes STATUS_INVALID_PARAMETER; a store without the
  operation STATUS_INVALID_DEVICE_REQUEST, footnote 102 "only implemented by
  the NTFS and ReFS file systems"), 2.1.5.10.22 FSCTL_QUERY_ALLOCATED_RANGES
  ("If Open.Stream.IsSparse is FALSE" the whole range is reported
  allocated), 2.1.5.10.30 FSCTL_SET_COMPRESSION (states outside the defined
  ones STATUS_INVALID_PARAMETER; clusters over 4 KB and encrypted streams
  STATUS_INVALID_DEVICE_REQUEST; a read-only volume
  STATUS_MEDIA_WRITE_PROTECTED; the requested state already in place returns
  STATUS_SUCCESS; only `IsCompressed` and `FILE_ATTRIBUTE_COMPRESSED`
  change; "If Open.Stream.IsSparse is TRUE, the object store SHOULD free any
  allocated compression unit-aligned extents beyond
  Open.Stream.ValidDataLength"), 2.1.5.10.38 FSCTL_SET_SPARSE (clearing
  `IsSparse`: "For each Extent ... If Extent.LCN is un-allocated ... The
  object store MUST fully allocate the Extent").
- **Microsoft Win32 documentation**: FSCTL_SET_COMPRESSION ("Directories are
  not actually compressed by this operation"; "occurs synchronously";
  LZNT1 is the only algorithm, DEFAULT means LZNT1), FSCTL_GET_COMPRESSION,
  GetCompressedFileSizeW ("the compressed file size for compressed files,
  the actual file size for noncompressed files"; a sparse file's "sparse
  size"; INVALID_FILE_SIZE with a high part and NO_ERROR is a size),
  FSCTL_SET_SPARSE (Windows XP/2003 cannot clear the flag), learn.microsoft.com
  pages `ni-winioctl-fsctl_set_compression`, `ni-winioctl-fsctl_get_compression`,
  `nf-fileapi-getcompressedfilesizew`, `ni-winioctl-fsctl_set_sparse`
  (read 2026-11-22).
- **Wine 10.0** (`build/downloads/wine-10.0.tar.xz`, extracted in
  `build/external/wine-10.0`): `dlls/kernelbase/file.c` `DeviceIoControl`
  (FILE_DEVICE_FILE_SYSTEM codes go to `NtFsControlFile`, `set_ntstatus`
  maps the status), `GetCompressedFileSizeW` (Wine returns the file size: it
  has no compression), `GetFileAttributesW`/`GetFileAttributesExW`/
  `FindFirstFileExW` (the file system's attribute word passed through
  unchanged), `dlls/ntdll/error.h` (STATUS_INVALID_DEVICE_REQUEST ->
  ERROR_INVALID_FUNCTION, STATUS_INVALID_PARAMETER -> 87,
  STATUS_ACCESS_DENIED -> 5, STATUS_MEDIA_WRITE_PROTECTED -> 19,
  STATUS_DISK_FULL -> 112), `include/winioctl.h` (FSCTL_GET_COMPRESSION
  `CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 15, METHOD_BUFFERED, FILE_ANY_ACCESS)`
  = 0x9003C, FSCTL_SET_COMPRESSION `CTL_CODE(..., 16, ..., FILE_READ_DATA |
  FILE_WRITE_DATA)` = 0x9C040).
- **libntfs-3g 2026.9.28** `attrib.c` `ntfs_attr_update_meta`: a sparse
  attribute records compression unit 4, "Windows set it so, even if
  attribute is not actually compressed".
- Windows XP Folder Options, View, "Show encrypted or compressed NTFS files in
  color" (on by default; compressed blue, encrypted green); the Group Policy
  Preferences schema ([MS-GPPREF], learn.microsoft.com/openspecs/
  windows_protocols/ms-gppref/a6ca3a17-1971-4b22-bf3b-e1a5d5c50fca) lists
  its `showCompColor` value under `Explorer\Advanced`.

### Lead decision 1: holes when uncompressing (the rule and its source)

Rule, as NTFS keeps it: **a stream that is not sparse has every cluster
allocated; a sparse one may have holes; compression changes neither.**
Source: MS-FSA 2.1.5.10.30 changes only `IsCompressed` (and
`FILE_ATTRIBUTE_COMPRESSED`), never `IsSparse`; 2.1.5.10.38 allocates every
unallocated extent when a stream stops being sparse; 2.1.5.10.22 reports a
non-sparse stream as wholly allocated. So:

- compressing keeps a sparse file sparse: `FILE_ATTRIBUTE_SPARSE_FILE` stays
  in `$STANDARD_INFORMATION` and `$DATA` keeps `ATTR_IS_SPARSE` beside
  `ATTR_IS_COMPRESSED` (0x8001); round 3 cleared both, which made a later
  uncompression lose the file's sparseness;
- uncompressing a file without the sparse attribute (and without
  `ATTR_IS_SPARSE`) writes every unit as it is into allocated clusters,
  holes as zeros (round 3 behaviour, now the recorded rule);
- uncompressing a sparse file keeps its whole-unit holes, frees units at or
  past the valid data length (the SHOULD of 2.1.5.10.30), stores the other
  units as they are, and leaves an ordinary sparse stream: `ATTR_IS_SPARSE`
  with compression unit 4, as Windows and libntfs-3g record a sparse
  attribute; `FILE_ATTRIBUTE_SPARSE_FILE` stays.

### Lead decisions 2 and 3

Recorded as accepted: COMPACT on a folder named without /S changes only the
folder's state ("directories will be marked so that files added afterward
will be compressed"); the folder confirmation stays the sheet's second check
box until libdeskui has nested modal dialogs (a toolkit item the lead keeps
for after this package).

### Lead decision 4: "Applying attributes..." with Cancel

- **Steps.** `ntfs_rw_set_compression_step` (`ntfs_rw.h`) runs step 2 of a
  compression and step 1 of an uncompression over a bounded range of
  compression units per call (`cz_units` over [u0, u1)); `position` returns
  where the next call starts, `total` the bytes the conversion covers.
  A compression does its flag commit in the first call (the file is marked
  compressed from then on: every unit reads as stored as it is), an
  uncompression clears the flags in its last call, after converting again
  any unit a write compressed between two calls (the namespace lock is
  released between them). `ntfs_rw_set_compression` is one unbounded step.
  Between two steps the file is a consistent compressed stream: stopping
  there is the cancel, and the compressed flag tells the real state.
- **System call 98** (no new syscall number): operation 4
  `CIUKI_FILE_INFO_COMPRESSION_STEP` with its own 40-byte record
  `struct ciuki_compression_step` (as `CIUKI_FILE_INFO_REMOVE_MATCH` has its
  own): flags `COMPRESS`/`FORCE`, `position` in/out, `units` (0: 32, at most
  256), `total` and `state` (`DONE`) out; the namespace lock is held for one
  step only, and change watchers hear of the first step (a compression's
  flag commit) and the last, not of every step between (MS-FSA 2.1.5.10.30
  posts one notification per FSCTL_SET_COMPRESSION). Rights and refusals as SET with `CIUKI_FILE_INFO_COMPRESSION`;
  FAT, devices, network, exFAT and CD answer EOPNOTSUPP before anything
  else (MS-FSA: a store without the operation). SDK
  `ciuki_compression_step()`; `ciuki_set_compression()` now loops these steps,
  so COMPACT no longer holds the namespace lock for a whole file.
- **Files** (`apps/files/compress.inc`): the worker first counts what the
  bar spans (file sizes, one unit per folder or empty file), then converts
  each object step by step; after 400 ms the window "Applying
  attributes..." shows "Applying attributes to:" and the object (its middle
  elided past 52 characters), the bar and Cancel; after OK it stands alone,
  after Apply it stacks over the sheet and gives it back at the end. Cancel
  stops after the step in progress ("Cancelling...", Cancel disabled), shows
  no error, and refreshes the folder.

### Lead decision 5: the remaining gaps

- **Win32 attributes.** NTFS lookups, listings and metadata carry
  compressed, sparse and encrypted as `FS_RO_EXT_*` (`ntfs_fs.c` `fill_mode`
  from the `$STANDARD_INFORMATION` flags), kept by the fs_ro name views
  (`struct ro_rec` gained the byte; its alias field had exactly one spare
  byte, the record layout is unchanged) and by the VFS entry
  (`fat_entry.provider_ext`, in former padding: the entry keeps its 888
  bytes). The Win32 relay reports them as `FILE_ATTRIBUTE_COMPRESSED`,
  `_SPARSE_FILE` and `_ENCRYPTED` in GetFileAttributes(Ex),
  GetFileInformationByHandle and FindFirstFile/FindNextFile, NORMAL only when
  no other bit is set.
- **DeviceIoControl.** `W32_F_FSCTL` (action 25, by handle):
  FSCTL_GET_COMPRESSION returns LZNT1 or NONE; FSCTL_SET_COMPRESSION takes
  NONE, DEFAULT or LZNT1, needs a handle opened for reading and writing
  (the code's FILE_READ_DATA | FILE_WRITE_DATA; ERROR_ACCESS_DENIED
  otherwise; a folder handle, which CreateFile opens for reading only here
  (FILE_FLAG_BACKUP_SEMANTICS), needs read access and changes only the
  folder's state, as Windows) and runs the call-98 steps to the end before it returns
  (synchronous, as on Windows; a thread being terminated stops between steps
  with ERROR_OPERATION_ABORTED). Errors: ERROR_INVALID_FUNCTION on FAT, exFAT,
  CD, network and for other control codes sent here; 87 for a state above 2
  or a buffer under two bytes (kernel32), 19 on a read-only NTFS mount, 112
  disk full. Other control codes keep the Windows 98 answer of round f5
  (ERROR_NOT_SUPPORTED on a file handle).
- **GetCompressedFileSize(A/W).** `W32_F_COMPRESSED_SIZE` (action 26, by
  path): a compressed or sparse NTFS file's clusters in bytes, any other
  file's size; formerly a Windows 98 stub (INVALID_FILE_SIZE, error 120),
  now an IMPL export (`scripts/win32/win98_exports.py`).
- **Files colours.** The native listing marks NTFS entries with
  `CIUKI_DIRENT_COMPRESSED`/`_ENCRYPTED`; Files maps them to its attribute
  word (also after a metadata stat) and gives the list a row-aligned tint
  array (`du_widget.tints`, appended after `item_ctx`; `du_item` is
  unchanged because dozens of positional initializers across the apps
  would have broken). libdeskui draws a tinted row in every column, not when
  selected: XP's blue `RGB(0,0,255)` and green `RGB(0,128,0)` where they
  read at 4.5:1 on the list's paper (WCAG 2 text contrast, squared-channel
  luminance); otherwise, for compressed items, the scheme's accent if it
  reads; otherwise the XP colour mixed toward the theme's ink until it
  reads. Folder Options, View: "Show encrypted or compressed NTFS files in
  color", on by default, kept with the per-user Folder Options record (bit
  `FM_PLAIN_NTFS` when cleared, as the pop-up descriptions switch).

### Evidence (round 4)

- `tests/host/test_ntfs_rw.py`: new `test_compression_changes_in_steps_can_stop_between_steps`
  (three steps then stop: same bytes, checker clean, flag set; resumed from
  the returned position; a new compression of a compressed file is done at
  once; an uncompression stopped after two steps keeps the flag; a write
  between steps is kept and converted by the last step's pass; folder and
  resident file in one step), `test_uncompressing_keeps_the_holes_of_sparse_files_only`
  (a non-sparse compressed file of zeros gets every cluster; a libntfs-3g
  sparse file keeps 0x200 and `$DATA` 0x8001 while compressed and keeps its
  holes (32 clusters: units 1 and 31) when uncompressed in steps; written and
  converted again). Updated: `test_compression_is_changed_in_place_as_windows`
  (the sparse file keeps its sparseness; the zero file is fully allocated
  after uncompression) and the power-cut sweep's sequence (a stepped
  uncompression and the sparse rule under every cut and loss mode).
- `tests/host/win32/kernel32_ntfs.c` (production relay on a real NTFS
  volume, run by `tests/host/test_ntfs_write_paths.py`): FSCTL GET/SET on
  a file and on a folder handle (a file created in the folder afterwards is
  compressed), attributes by path, handle and search, GetCompressedFileSize before,
  during and after, refusals (87, 1, 5 on a read-only handle, 6), a
  libntfs-3g sparse file (0x200, two clusters on disk), FAT C: answering
  ERROR_INVALID_FUNCTION; ntfs-3g reads the compressed file and `ntfsinfo`
  shows it COMPRESSED. `tests/host/win32/kernel32_file_wrappers.c`: the
  kernel32 buffers and results of both controls and GetCompressedFileSizeA.
- `tests/host/desktop/files_properties_test.c`: the window after OK and over
  the sheet after Apply, the bar at half way, Cancel at a step boundary
  ("Cancelling...", three steps of four, no error, the file marked), tints of
  a compressed and an encrypted file, XP's blue and green pixels in the
  rendered list, the Folder Options switch off and on, and the tint's
  readability on every theme with every classic scheme (140 papers). New
  pinned frames `fx-ntfswrite-r4-progress` and `fx-ntfswrite-r4-tints`,
  reviewed as PNG.
