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
| compressed files and folders | ntfs-3g reads and updates compressed files; with `compression` (its default) new files in a compressed folder are compressed, with `nocompression` they are not | data writes and truncation of a compressed file refused (EROFS); rename and delete allowed; new files in a compressed folder uncompressed | unchanged; rename works and delete frees compressed streams by decoding their mapping pairs (`extent_free`; base `aa6d54f3e` failed the delete) | `test_compressed_files_stay_read_only_with_erofs` (EROFS, then rename and delete); see "Decisions needed" |
| encrypted files | ntfs-3g refuses without `efs_raw` | EROFS for data writes; delete failed (EOPNOTSUPP after the record left use) | EROFS unchanged; rename and delete free the stream (`extent_free`) | `test_encrypted_files_refuse_data_writes_and_can_be_deleted` |
| security descriptors | inheritance as Windows (`build_inherited_id`); ids looked up in `$SII`, equal descriptors in `$SDH` (`setsecurityattr`) | linear `$SDS` scan, abandoned after 1 MiB or 4,096 entries (the parent's descriptor then became the default) | `$SII` lookup by id, `$SDH` lookup by hash with whole-descriptor compare; a descriptor not yet in `$Secure` is still stored as the file's `$SECURITY_DESCRIPTOR` attribute | `test_descriptors_are_found_through_the_secure_indexes` (4,200 descriptors) |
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

## Decisions needed (owner or lead)

- **Writing compressed files.** ntfs-3g (`compress.c`, compressed
  `ntfs_attr_pwrite`) and ntfs3 (frame writes) update compressed files; the
  engine refuses with EROFS. Options: port LZNT1 compression and frame
  rewriting (ntfs-3g `ntfs_compressed_pwrite`/`ntfs_compressed_close`), or
  decompress a file to a plain stream on its first write (changes its
  attribute), or keep EROFS.
- **New files in a compressed folder** are created uncompressed (ntfs-3g
  `nocompression`); ntfs-3g's default and Windows create them compressed.
  Depends on the previous item.
- **New security descriptors** not already in `$Secure` are stored as the
  file's `$SECURITY_DESCRIPTOR` attribute (valid on NTFS 3.x and read by
  ntfs-3g and Windows); Windows and ntfs-3g (`entersecurityattr`) append
  them to `$SDS` and index them in `$SDH`/`$SII`. Porting that needs a view
  index insert path beside `$I30`.
