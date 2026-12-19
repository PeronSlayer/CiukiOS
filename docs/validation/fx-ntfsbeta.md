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

## Audit (status after this round)

| # | Area | Windows XP / ntfs-3g / ntfs3 (source) | CiukiOS | Status |
| --- | --- | --- | --- | --- |
| 1 | Write enabled | ntfs-3g mounts rw by default; ntfs3 rw unless refused (S1 volume.c, S2 super.c 1290-1300) | rw for a clean volume on a device with durable writes, outside Setup (`ntfs_fs.c` mount_ntfs) | in place |
| 2 | Dirty flag | Windows mounts and autochk checks at boot (S3 fsutil dirty); ntfs-3g ignores it (S1 ntfsprogs/utils.c:276); ntfs3 refuses rw: "volume is dirty and \"force\" flag is not set!" (S2 super.c:1298) | read-only (ntfs3); **now explained to the user** (row 12) | closed (message), policy = recorded F4 decision |
| 3 | `$LogFile` needing replay | Windows and ntfs3 replay (S2 super.c:1292 "failed to replay log file. Can't mount rw!"); ntfs-3g resets it: "The file system wasn't safely closed on Windows. Fixing." (S1 volume.c:1303) | refused, read included ("NTFS needs recovery...") | decision for the lead (report) |
| 4 | Clean `$LogFile` on first write | ntfs3 empties it with 0xFF (`ntfs_bio_fill_1`), dirty set first (S2 fsntfs.c `ntfs_set_state`) | same, dirty first, mirrored record 3 | in place |
| 5 | Hibernated / fast restart | ntfs-3g: "Windows is hibernated, refused to mount." / "Metadata kept in Windows cache, refused to mount." then read-only fallback (S1 volume.c:835, 716, 102) | refused, read included (F4 contract); all-zero `hiberfil.sys` header rule = XP / old Linux (S4) | in place (stricter than ntfs-3g: recorded) |
| 6 | Create, write, extend, truncate, rename, delete, folders, attributes, times, 8.3 names, compressed, sparse, `$Secure` | S1, S2 | fx-bc-ntfsw, fx-ntfswrite rounds 1-4 | in place |
| 7 | Delete of a file with an object id or reparse point | ntfs-3g `ntfs_delete` takes the `$Extend\$Reparse:$R` and `$Extend\$ObjId:$O` entries out (S1 dir.c:2088, 2097); ntfs3 `ni_delete_all` (S2 frecord.c:1587, 1591) | **was missing**: entries left naming a freed record (XP link tracking gives many files object ids) | **fixed** |
| 8 | Duplicated flags in `$FILE_NAME` | ntfs-3g copies `FILE_ATTR_VALID_FLAGS` 0x47fb7 and the reparse tag (S1 layout.h:856, inode.c 816-905, dir.c ntfs_link_i) | **was 0xa27**: a renamed reparse point or EFS file lost 0x400/0x4000 and the tag in its index entries | **fixed** |
| 9 | Failed namespace operation | entries put back as they were | **was rebuilt from the record's `$FILE_NAME`** (stale on Windows/ntfs-3g volumes: index-only flags lost) | **fixed** (index copy kept) |
| 10 | Volume label (read) | `$VOLUME_NAME` of `$Volume`; ntfs-3g up to 0x100 bytes (S1 volume.c:1930) | **was never read** (empty in VOL, Files, GetVolumeInformation) | **fixed** |
| 11 | GetVolumeInformation flags | XP NTFS 0x700FF; FILE_READ_ONLY_VOLUME 0x80000 (S3) | **was 0x6** | **fixed**: 0x16 (+0x80000 read-only); see deviations |
| 12 | User-visible reason of a read-only mount | ntfs-3g/ntfs3 print the reason (rows 2, 5) | **none** (only refusals had a message, English only; removable disks shown as "Disk 4294967295") | **fixed** (status v2, Files notice in the user's language) |
| 13 | Delete/rename of an EFS-encrypted file or a reparse point through the VFS | Windows deletes and renames them without the key or the target | engine works (host tests); the VFS refuses: `fs_ro_lookup` returns the listed EOPNOTSUPP status (`vfs.c` ro_path, ro_remove, ro_rename) | **open: needs `vfs.c` (other lane), see report** |
| 14 | Volume label (write) | Windows: up to 32 characters (S3 label); ntfs-3g `ntfs_volume_rename` | refused (EROFS / ERROR_ACCESS_DENIED); `ciuki_media_label` carries 11 bytes | **open: ABI decision, see report** |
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

## Deviations from Windows XP

- Dirty volumes are read-only (ntfs3), not mounted and checked (Windows has
  autochk; CiukiOS has no NTFS chkdsk).
- A `$LogFile` needing replay is refused, read included (row 3).
- Hibernated volumes are refused, read included (ntfs-3g falls back to
  read-only); the header rule is XP's.
- FILE_PERSISTENT_ACLS, quotas, sparse, reparse, object id, encryption and
  named-stream flags are not reported: CiukiOS keeps those structures but
  offers no API for them. FILE_FILE_COMPRESSION only for clusters up to
  4 KiB (as libntfs-3g's compression).
- Labels longer than 33 UTF-8 bytes show their whole characters that fit
  (the kernel's label fields, fx-usbstick round 5).
- A reparse point whose `$REPARSE_POINT` lives in an extension record gets
  tag 0 in a new name (ntfs3 always writes 0).
- No last-access update on read; USN journal and quotas not updated (as
  ntfs-3g); RECYCLED/RECYCLER layout of `docs/design/recycle-bin.md`.
