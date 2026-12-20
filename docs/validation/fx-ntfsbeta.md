# fx-ntfsbeta: NTFS read-write for the 1.0 Beta, audit and closure

Directive `docs/directives/fx-ntfsbeta.md` (2026-12-19 15:18; owner decision
15:15: NTFS write is in the 1.0 Beta ISO). Host evidence only; the lead runs
the QEMU cases listed at the end on the integrated image.

## Sources

- **S1** libntfs-3g / ntfsprogs 2026.9.28, GitHub tag archive (SHA-256
  `8a75293f07bf40df5701d296de32a4cb0e46d6ae135abb4f41b438df9868a390`).
- **S2** Linux v6.12 `fs/ntfs3` (raw.githubusercontent.com/torvalds/linux/v6.12;
  `super.c` SHA-256 `ed841cc9...`, `frecord.c` `570d09f0...`, `fsntfs.c` `bbf61ffb...`).
- **S3** Microsoft: GetVolumeInformation flags
  <https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getvolumeinformationa>;
  `fsutil dirty` <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/fsutil-dirty>;
  `label` <https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/label>.
- **S4** Hibernation file header: M. Suiche, BlackHat USA 2008
  <https://blackhat.com/presentations/bh-usa-08/Suiche/BH_US_08_Suiche_Windows_hibernation.pdf>;
  Linux ntfs driver commit
  <https://github.molgen.mpg.de/git-mirror/linux/commit/aa2cc41676605476ea65c46e2e5503ab336accae>
  (`hibr` = hibernated, all zero = not, other non-zero = refuse writing);
  Volatility hibernation address space
  <https://www.github.com/volatilityfoundation/volatility/wiki/Hiber-Address-Space>.
- **S5** (round 2) Microsoft: SetVolumeLabelW
  <https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-setvolumelabelw>
  ("The maximum volume label length is 32 characters"; FAT: 11; NULL deletes
  the label); `label` (S3): "An NTFS volume label can be up to 32 characters
  in length, including spaces. NTFS volume labels retain and display the
  case that was used when the label was created."; RemoveDirectoryW removes a
  directory junction whatever its target holds; DeleteFileW deletes a
  symbolic link, not its target.

## Audit (status after round 2)

| # | Area | Windows XP / ntfs-3g / ntfs3 (source) | CiukiOS | Status |
| --- | --- | --- | --- | --- |
| 1 | Write enabled | ntfs-3g mounts rw by default; ntfs3 rw unless refused (S1 volume.c, S2 super.c 1290-1300) | rw for a clean volume on a device with durable writes, outside Setup (`ntfs_fs.c` mount_ntfs) | in place |
| 2 | Dirty flag | Windows mounts and autochk checks at boot (S3 fsutil dirty); ntfs-3g ignores it (S1 ntfsprogs/utils.c:276); ntfs3 refuses rw: "volume is dirty and \"force\" flag is not set!" (S2 super.c:1298) | read-only (ntfs3); **now explained to the user** (row 12) | closed (message), policy = recorded F4 decision |
| 3 | `$LogFile` needing replay | Windows and ntfs3 replay (S2 super.c:1292 "failed to replay log file. Can't mount rw!"); ntfs-3g resets it: "The file system wasn't safely closed on Windows. Fixing." (S1 volume.c:1303) | round 1: refused, read included; **round 2: mounted read-only** with reason `ntfs_recovery_required` (libntfs-3g's fallback, S1 volume.c:1286-1313); not replayed | **closed (read-only)**; replay = remaining difference |
| 4 | Clean `$LogFile` on first write | ntfs3 empties it with 0xFF (`ntfs_bio_fill_1`), dirty set first (S2 fsntfs.c `ntfs_set_state`) | same, dirty first, mirrored record 3 | in place |
| 5 | Hibernated / fast restart | ntfs-3g: "Windows is hibernated, refused to mount." / "Metadata kept in Windows cache, refused to mount." then read-only fallback (S1 volume.c:835, 716, 102) | round 1: refused, read included; **round 2: mounted read-only** with reason `ntfs_hibernated`, as ntfs-3g; all-zero `hiberfil.sys` header rule = XP / old Linux (S4) | **closed** (header rule stricter than ntfs-3g: recorded) |
| 6 | Create, write, extend, truncate, rename, delete, folders, attributes, times, 8.3 names, compressed, sparse, `$Secure` | S1, S2 | fx-bc-ntfsw, fx-ntfswrite rounds 1-4 | in place |
| 7 | Delete of a file with an object id or reparse point | ntfs-3g `ntfs_delete` takes the `$Extend\$Reparse:$R` and `$Extend\$ObjId:$O` entries out (S1 dir.c:2088, 2097); ntfs3 `ni_delete_all` (S2 frecord.c:1587, 1591) | **was missing**: entries left naming a freed record (XP link tracking gives many files object ids) | **fixed** |
| 8 | Duplicated flags in `$FILE_NAME` | ntfs-3g copies `FILE_ATTR_VALID_FLAGS` 0x47fb7 and the reparse tag (S1 layout.h:856, inode.c 816-905, dir.c ntfs_link_i) | **was 0xa27**: a renamed reparse point or EFS file lost 0x400/0x4000 and the tag in its index entries | **fixed** |
| 9 | Failed namespace operation | entries put back as they were | **was rebuilt from the record's `$FILE_NAME`** (stale on Windows/ntfs-3g volumes: index-only flags lost) | **fixed** (index copy kept) |
| 10 | Volume label (read) | `$VOLUME_NAME` of `$Volume`; ntfs-3g up to 0x100 bytes (S1 volume.c:1930) | **was never read** (empty in VOL, Files, GetVolumeInformation) | **fixed** |
| 11 | GetVolumeInformation flags | XP NTFS 0x700FF; FILE_READ_ONLY_VOLUME 0x80000 (S3) | **was 0x6** | **fixed**: 0x16 (+0x80000 read-only); see deviations |
| 12 | User-visible reason of a read-only mount | ntfs-3g/ntfs3 print the reason (rows 2, 5) | **none** (only refusals had a message, English only; removable disks shown as "Disk 4294967295") | **fixed** (status v2, Files notice in the user's language) |
| 13 | Delete/rename of an EFS-encrypted file or a reparse point through the VFS | Windows deletes and renames them without the key or the target | round 2: `fs_ro_lookup_entry` and `px_resolve_entry_as_locked` find such an entry for stat, attributes, delete and rename (VFS, DOS, native, Win32); its content and inside stay refused | **fixed** |
| 14 | Volume label (write) | Windows: up to 32 characters (S3 label); ntfs-3g `ntfs_volume_rename` | round 2: `ntfs_rw_set_label` (S1 volume.c:1914-1934 `ntfs_volume_rename`, S2 fsntfs.c:2649 `ntfs_set_label`); `ciuki_media_label` size 160 with `long_label`; kernel32, Files, LABEL/VOL; 32 UTF-16 units, case kept (S3 SetVolumeLabelW, label) | **fixed** |
| 15 | Last-access time on read | XP updates it (hourly granularity) | not updated (as the FAT path; ntfs-3g `noatime`) | deviation |
| 16 | Power loss | Windows replays; dirty until clean shutdown | ordered writes, cut sweeps; a fixed disk stays dirty from the first write to shutdown (ntfs3), a removable one is cleaned at quiet points | in place |
| 17 | chkdsk-clean results | chkdsk stages 1-3 | independent checker (`tests/host/ntfs_chkdsk.py`) + ntfsfix -n + ntfsresize --check; **now also `$O` and `$R`** | extended |

## Changes

- `src/kernel/fs/ntfs_ro.c`: view-index collation `COLLATION_NTOFS_ULONGS`
  (12- and 16-byte keys, `ix_refresh`, `ix_viewcmp`); `xkeys_read`,
  `extend_child`, `view_unindex`, `xkeys_unindex` and their use in
  `ntfs_rw_remove` (keys read while the file is whole, entries out after the
  record and clusters, failures leave the volume dirty as ntfs-3g proceeds);
  `FN_DUP_FLAGS` = 0x47fb7; `dup_tag` and the tag in `names_build`;
  `GONE_DUP` index-copy capture in `ix_remove_ref` and its restore in
  `names_restore`; `ntfs_ro_label`.
- `src/kernel/fs/ntfs_fs.c`: `volume_details` (label, flags) on both mounts.
- `src/kernel/include/ciuki/abi.h`: `ciuki_ntfs_status` size 192 (v1 152
  unchanged), `CIUKI_NTFS_STATUS_*`; `src/kernel/drivers/media_dev.c`.
- `apps/files/app.c`, `app.h`, `po/it.po`: the notice names read-only
  volumes by drive and removable disks as such, reasons translated.

## Round 2 (2026-12-19)

Directive "Round 2" items 1-6.

- **Entries the library does not open** (EFS-encrypted files, junctions,
  symbolic links): `fs_ro.c` `lookup_view`/`fs_ro_lookup_entry` (an entry
  listed with EOPNOTSUPP, any other status still fails); `ntfs_fs.c`
  `lookup_ntfs` answers the id with EOPNOTSUPP; `vfs.c` `ro_leaf_entry` in
  `vfs_stat`, `ro_remove`, `ro_mkdir` (EEXIST) and `ro_rename`, with
  `VFS_POLICY_ENTRY` in the policy resolver; `posixpath.c`
  `px_resolve_entry_as_locked` (only the last component, never a traversed
  one) for stat, file attributes, create (EEXIST), delete and rename;
  `syscalls_file.c`, `win32/files.c` (GetFileAttributes, DeleteFile,
  MoveFile). Reparse points carry `FS_RO_EXT_REPARSE` /
  `CIUKI_DIRENT_REPARSE` / FILE_ATTRIBUTE_REPARSE_POINT; Files deletes a
  junction as one item with rmdir and never enters it, moves it on the same
  volume by rename, and refuses a copy before creating anything at the
  destination (`model.c`; a copy created an empty folder, then failed).
- **Volume label write**: `ntfs_ro.c` `ntfs_rw_set_label` (resident
  `$VOLUME_NAME` of record 3, added when absent, zero-length for no label,
  0x100-byte bound, dirty flag first, `$MFTMirr` copy ordered);
  `ntfs_fs.c` `label_ntfs` (UTF-8 to UTF-16, 32 units, no control
  characters); `fs_ro_set_label`; `media_dev.c` `label_apply` (FAT rules
  unchanged); `ciuki_media_label` 160 bytes (32 still answered),
  `ciuki_media_volume` 224 bytes (96 still answered), `long_label`;
  `fs_ro_volume.volume_label` 100 bytes, `ciuki_w32_disk_info.label` 100
  bytes; kernel32 GetVolumeInformationA (code page 1252) and W (Unicode),
  SetVolumeLabelA/W; Files Properties, labels and AutoPlay title; terminal
  LABEL/VOL. Reading shows the first 32 units (Windows' VPB) of a longer
  label ntfs-3g wrote.
- **Journal to replay, hibernated or cached Windows**: `ntfs_ro.c`
  `mount_impl` returns success with `NTFS_RO_RECOVERY_REQUIRED` /
  `NTFS_RO_HIBERNATED` (precedence hibernated, recovery, dirty; a device read
  error stays a refusal); `rw_mount` refuses every reason but OK;
  `ntfs_fs.c` mounts read-only with `ro_reason`; `media_dev.c` and Files
  say why ("Windows did not finish writing to this NTFS volume, so it is
  read-only. Start Windows and check this disk." / "Windows is hibernated or
  was not shut down fully, so this NTFS volume is read-only. Start Windows
  and shut it down fully."), Italian in `apps/files/po/it.po`.
- **Files UI test**: `files_ui_test.c` counted 6 entries in /Programs and
  opened `hello`; since fx-isoclean (b473a951b) the image's /Programs holds
  desktop, files and lua, which `fake_image_tree` mirrors. The test was
  wrong; it now expects 3 and opens lua; three frames re-pinned.

Host evidence: `build/codex/ntfsbeta-report.md` (round 2 section).

## Deviations from Windows XP

- The USN journal and quotas are not maintained, as ntfs-3g does. The former Linux fs/ntfs driver (v6.8 super.c
  load_system_files) marked quotas out of date and stamped $UsnJrnl on every read-write mount, so Windows rescans
  quota charges and USN consumers see the journal invalidated; CiukiOS does neither yet (review r1 L8).

- Dirty volumes are read-only (ntfs3), not mounted and checked (Windows has
  autochk; CiukiOS has no NTFS chkdsk).
- A `$LogFile` needing replay and a hibernated or cached Windows mount
  read-only (ntfs-3g's fallback); Windows and ntfs3 replay the journal
  (Linux `fs/ntfs3/fslog.c` `log_replay`), CiukiOS does not.
- The hibernation header rule is XP's (any non-zero first page), stricter
  than ntfs-3g's magic check.
- FILE_PERSISTENT_ACLS, quotas, sparse, reparse, object id, encryption and
  named-stream volume flags are not reported: CiukiOS keeps those structures
  but offers no API for them. FILE_FILE_COMPRESSION only for clusters up to
  4 KiB (as libntfs-3g's compression).
- An NTFS label with a control character is refused (Windows lists no
  forbidden character; ntfs-3g accepts any): CiukiOS shows such characters
  as '?'. Reading shows at most 32 units of a longer label ntfs-3g wrote.
- A label on a volume mounted read-only (dirty, journal, hibernated) answers
  ERROR_WRITE_PROTECT (19), as Windows answers for a write-protected volume.
- Reparse points are not followed: entering a junction, opening a symbolic
  link and copying either answer EOPNOTSUPP (Windows XP follows them; a
  copy in Explorer copies the target's content). Deleting, renaming and
  reporting them work as on Windows. EFS content without the key is refused
  as on Windows.
- A reparse point whose `$REPARSE_POINT` lives in an extension record gets
  tag 0 in a new name (ntfs3 always writes 0).
- No last-access update on read; USN journal and quotas not updated (as
  ntfs-3g); RECYCLED/RECYCLER layout of `docs/design/recycle-bin.md`.
