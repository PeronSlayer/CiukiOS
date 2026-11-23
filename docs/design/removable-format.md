# Removable FAT formatting (G29)

## Reference behaviour and decisions

Research performed on 2026-10-23. The owner's read-only Windows 98 Resource
Kit Chapter 10, `wrkc10_5.htm` (Disk Management, formatting) says Format
creates a filesystem and distinguishes formatting from partition management.
`wrkc10_9.htm` requires power-of-two cluster sizes through 64 sectors.
Microsoft's [FAT specification](https://www.microsoft.com/en-us/download/details.aspx?id=53426)
(`fatgen103.doc`, sections on BPB, cluster count, FAT entries, FSInfo and
directory entries) determines FAT12/16/32 by data-cluster count, with cutovers
4085 and 65525; the identifier string alone does not select the type.
The [Microsoft-authored FAT specification](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
also documents backup boot sectors and FSInfo. Microsoft's
[Format reference](https://learn.microsoft.com/en-us/windows-server/administration/windows-commands/format)
distinguishes Quick (metadata only) from a sector scan and limits FAT labels
to 11 characters. The modern command's overwrite switches are not evidence
for Windows 98 zeroing every data sector.

Implement quick metadata recreation or full read verification followed by
metadata recreation. G29c adds low-level floppy track formatting and FAT12
bad-data-cluster marking; unreadable metadata still aborts. FAT labels follow G6's ASCII
validation and uppercasing. Optional Copy system files is a separate FAT12
diskette transaction after formatting, or without formatting when System files
only is selected, as specified below.

## Safety and interface

`MEDIA_GET_FORMAT=0x4d1a` and `MEDIA_FORMAT=0x4d1b` append to `/dev/media`;
there are no new syscalls. The fixed 52-byte `ciuki_media_format` uses media
version 2 and the physical generation from `MEDIA_GET_STATE`. GET returns
capacity, current FAT family, allocation size, label and supported family
mask. FORMAT takes family 12/16/32, Quick flag (zero means surface-only Full), optional floppy Low Level flag, and label;
capacity/allocation/mask fields are outputs. Reserved must be zero.

G29c also accepts a retained unformatted removable identity without a FAT mount. Fixed/system/optical
drives, Setup mode, uncertain durability, stale generations and devices with
more than one mounted volume are refused. Partitioned USB media keep their
existing FAT family to preserve the partition type; whole media may select
any family whose calculated cluster count fits. A physical-device drive
reservation spans busy checks, durable unmount, cache invalidation, raw I/O,
and remount at the original letter. Pagefile, open files, identities and
working directories in subfolders block formatting. Generation and
quarantine are checked for every raw transfer. Failure after detachment
leaves the volume unpublished; no uncertain filesystem is exposed.

A surface-only Full scan precedes metadata replacement. Low-level floppy
formatting is already destructive when FORMAT TRACK establishes sector IDs. The primary boot sector
is invalidated and flushed before metadata writes, then published last
after FATs/root/FSInfo/backup sectors have been flushed. No rollback can
recover files after destructive metadata writes. The boot sector remains
invalid after an interrupted operation until its final publication.

G29c publishes blank removable identities to media state without creating a
FAT namespace. Files includes those letters and offers Format on root access.
Full floppy formatting invokes the existing FDC FORMAT TRACK service, then
checks individual sectors and marks unreadable FAT12 data clusters FF7h in
both FATs. Metadata, generation, write-protect and quarantine errors refuse.
Completely unformatted floppies use a read-only mechanical presence probe
and nominal CMOS geometry before the user confirms low-level formatting.

## fx-bc fm2 progress and cancellation

[Microsoft SHFormatDrive](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shformatdrive)
distinguishes cancellation from a format error and keeps destructive execution
behind the Format dialog. Its current documentation is not used to infer
Windows 98's surface-writing algorithm; the Resource Kit/FAT sources above
remain the reference for that behavior.

`MEDIA_GET_FORMAT_STATUS` (0x4d23) and `MEDIA_CANCEL_FORMAT` (0x4d24) use a
48-byte `ciuki_media_format_status`: version, size, drive, physical generation,
state, phase, completed/total sectors, positive errno and zero reserved.
Status reads never issue disk I/O or reserve the volume. Cancellation needs
the same storage-administrator and volume-broker authority as Format.
Generation checks refuse stale media. Per-phase progress counts completed
track/surface/metadata sectors; a sequence counter protects the copied snapshot.

The worker transitions atomically from Running to either Cancel Requested or
Committing. A cancellation wins before Committing, between bounded disk
requests; it cannot interrupt durable boot-sector publication. Once metadata
has been destroyed, cancellation cannot restore files. Failed/cancelled media
are retained without a FAT namespace and can be formatted again; they are
never exposed as a usable partially formatted filesystem. Cancellation during
a surface-only read restores the unchanged original mount instead. A changed or
quarantined physical medium is not written during error cleanup.
An invalidation I/O failure is reported as Failed, with its actual errno,
rather than as a successful cancellation; no FAT namespace is published.

Copy system files stages the canonical qualified CiukiDOS K2043 fork, FreeCOM,
CIUKIDF /LOCAL defaults, GPL/FreeCOM/SUPPL notices and upstream FAT12 bootstrap
under /system/dos/sys. The canonical builder preserves the existing fork
qualification check; stale qualification is an error, never bypassed.
The Files worker validates the BPB, twin FATs and bounded chains, reserves
space in a private snapshot, preserves unrelated files and existing config,
then publishes through the exclusive generation-checked diskette writer.
The BPB, ID, label and geometry remain unchanged. No historical floppy loader
or old floppy build profile is used.

CIUKI_FLOPPY_COMPARE on MEDIA_FLOPPY_WRITE appends the original snapshot after
the replacement bytes. Under one exclusive drive reservation the service
flushes/detaches, compares every original byte, then invalidates, writes,
flushes and reads back all replacement sectors before publishing sector zero
last. A mismatch returns EAGAIN and remounts the unchanged current medium;
open handles or a changed physical generation also refuse publication.
This prevents system-files-only from overwriting intervening file changes.
The 32-byte request layout is unchanged; the flag has an ABI oracle row.
Cancellation is available before the publication boundary; committing cannot
be interrupted. Non-FAT12/removable USB system copying is disabled because
the available standalone bootstrap is FAT12 diskette-specific.

Host tests exercise actual staging/bootstrap assembly with explicit fixture
guest bytes, production FAT12 installation, independent mtype/fsck, preserved
files/config, reinstall, stale/cancel/full/corrupt/changed-snapshot refusal.
They do not qualify a physical boot. Partition-family changes retain the
safety rule above. See `disk-tools-continuation.md` and the lane validation.

## fx-usbstick round 3: disks with larger logical blocks

Round 2 refused FORMAT on a disk whose logical block exceeds 512 bytes
(4 KiB-sector USB disks): it wrote 512-byte BPB sectors, which such a disk
refuses at mount (Linux `fat_fill_super`, this tree's `fat.c`). Lead
decision 3 of round 3 ports formatting with the disk's own sector size.

Sources: dosfstools 4.2 `src/mkfs.fat.c` (the host's mkfs.fat version):
`main` takes the device's logical sector size (BLKSSZGET) as the BPB
sector and raises a smaller `-S` to it ("sector size was set to %d (minimal
for this device)"); `setup_tables` counts reserved sectors (32 for FAT32,
1 otherwise), root directory sectors `cdiv(root_dir_entries * 32,
sector_size)` and FAT length `cdiv((clusters + 2) * bits / 8, sector_size)`
in that sector, and writes the 512-byte boot sector and FSInfo into zeroed
logical sectors (FSInfo signature at 0x1FE); Microsoft FAT specification
(fatgen103): the 55AAh signature stays at offsets 510-511 when
BPB_BytsPerSec exceeds 512; Microsoft KB 192322 and KB 140365: default
FAT32 cluster sizes by volume size in bytes.

- `format_geometry(units, type, floppy, bps, g)`: `bps` is
  `blkdev_logical_block_size` of the disk; every count (sectors, reserved,
  FATs, root directory, data, sectors per cluster) is in `bps` sectors.
  The cluster size keeps the existing fatgen103 choice by volume size in
  bytes, at least one sector and at most 32 KiB, so a 4 KiB-block disk gets
  the cluster a 512-byte disk of the same size gets. Deviation from
  mkfs.fat, recorded: mkfs.fat applies its FAT32 table to the sector count,
  which multiplies the cluster by bps/512 on such disks. `bps` 512 gives
  exactly the former geometry. Diskettes stay 512-byte only.
- Writes are whole logical sectors (`format_sectors`; the partition view
  keeps 512-byte LBAs), at most a page each; the surface scan reads a page
  at a time; `format_publish_boot` and `format_invalidate` write and read
  back a whole logical sector. BPB_BytsPerSec is the logical block,
  BPB_HiddSec counts logical sectors, FSInfo is logical sector 1 and the
  backup boot sector logical sector 6.
- `MEDIA_GET_FORMAT`/`MEDIA_FORMAT` are unchanged: `sectors` stays in
  512-byte units, `cluster_bytes` is the real cluster. No ABI change.

Host evidence: `scripts/test/host_fs_tests.sh` group `format`
(`tests/host/fs/test_format.c` `sector4k`): a blank 512 MiB 4 KiB-block
disk formatted FAT32, a mkfs.fat -S 4096 superfloppy formatted FAT12
(quick) and FAT16 (full scan), an MBR partition at 4 KiB block 256 formatted
FAT16 (BPB_HiddSec 256, the table unchanged); only whole 4 KiB blocks
written; remounted by fat.c; `fsck.fat -n` clean and the files written
through the VFS read back by mtools.

## fx-usbstick round 4: exFAT (2026-11-22)

Lead decision 2 of round 3: FORMAT offers exFAT, made by exfatprogs'
mkfs.exfat ported whole (`third_party/exfatprogs`, version 1.4.5, the
newest release; port notes in its `README.md`), with the ABI addition,
`FORMAT /FS:EXFAT` and the Format dialog's file-system list.

Sources: Microsoft "exFAT file system specification" (learn.microsoft.com,
read 2026-11-22): section 3 and Table 2 (Main Boot Sector at sector 0,
Backup Boot region at sectors 12-23), 3.1.4 PartitionOffset ("the
media-relative sector offset of the partition"), 3.1.11
VolumeSerialNumber ("Implementations should generate the serial number by
combining the date and time of formatting"), 3.1.18 PercentInUse (FFh: not
available), 7.3.3 VolumeLabel (the invalid characters of FileName, 7.7.3,
Table 35: 0000h-001Fh and `" * / : < > ? \ |`); Microsoft KB 140365
"Default cluster size for NTFS, FAT, and exFAT" (exFAT from 7 MB: 4 KB to
256 MB, 32 KB to 32 GB, 128 KB above, the table exfatprogs'
`exfat_set_default_cluster_size` implements); exfatprogs 1.4.5 `mkfs/mkfs.c`
and `lib/libexfat.c` (`exfat_get_blk_dev_info` reads the partition start
from sysfs and aligns the FAT and the cluster heap to 1 MiB of the disk;
`-P none` writes no partition table; NEWS 1.4.4: PercentInUse FFh).

- ABI (`abi.h`, `tests/host/abi_layout_test.c`): `CIUKI_FORMAT_EXFAT` (8,
  the `supported_filesystems` bit after the FAT widths) and
  `CIUKI_FORMAT_FS_EXFAT` (64, the `filesystem` value; not a FAT width). No
  record changes, no new devctl.
- Offered (`storage_format_removable`): every USB volume of 7 MB to 2 TiB
  (Windows' exFAT table; the ABI counts 512-byte sectors in 32 bits), never
  A:/B:, when the kernel has both the mkfs port and the exFAT driver. A
  partitioned volume keeps its FAT family as before; an exFAT or NTFS volume
  in an MBR partition is offered its system ID's FAT family (0Bh/0Ch FAT32,
  0Eh/06h/04h FAT16, 01h FAT12; none for 07h or GPT) beside exFAT. GET of
  blank media proposes exFAT above 32 GiB (Windows' default for large
  removable media) and FAT32 otherwise; a mounted exFAT volume reports
  `CIUKI_FORMAT_FS_EXFAT`, its cluster size (from the boot sector the
  identity recorded) and its UTF-8 label cut at a character boundary.
  FAT32 stays offered above 32 GiB as before (Windows 98's FORMAT
  creates such volumes; Windows 2000 and later refuse to).
- Label: UTF-8 of at most 11 bytes in the ABI's 12-byte field, case kept,
  no control characters and none of `" * / : < > ? \ |` (checked before
  anything is detached; mkfs.exfat converts it to UTF-16 itself).
- Run (`format_exfat`): the surface read of a full FORMAT first (as for
  FAT on USB media), then mkfs.exfat over the volume's partition view
  (logical sectors of the disk's block size; partial sectors
  read-modified-written), with FORMAT's date-and-time serial (`-i`,
  `storage_format_serial`). Logical sectors 0 and 12 are zeroed first and
  the two boot sectors mkfs.exfat writes are held; on success the backup is
  written and the main boot sector published last (`format_publish_boot`);
  on failure or cancellation both stay zero. The partition table is never
  written. The volume is then mounted through the exFAT driver
  (`format_attach_ro`), its identity taken for later verifies; a cancelled
  surface read remounts the old volume (FAT, exFAT or NTFS) unchanged.
- One exFAT FORMAT at a time (mkfs.exfat keeps global state; VFS_IO gives
  the namespace up): a second one is refused with EBUSY before its volume is
  detached.
- Binding: an MBR partition with a FAT system ID whose boot sector is exFAT
  or NTFS (mkfs.exfat on Linux leaves the type; so does CiukiOS FORMAT) is
  mounted by its boot sector, as Windows' file system recognizers and Linux
  do; the failed FAT mount already read that sector, so a FAT stick's bind
  reads nothing more.

Host evidence: `tests/host/fs/exfat/run.sh mkfs-*` (the port: images
byte-identical to the host's mkfs.exfat apart from the serial and
PercentInUse, 8 MiB to 64 GiB, 4 KiB sectors, partitions at 1 MiB and at
sector 63, labels, write/flush/allocation failures without leaks, a fresh
state per run, a write through the Linux exFAT port, `fsck.exfat -n`
clean), `tests/host/fs/format_exfat_run.sh` (FORMAT end to end through
mount.c, in the `format` group of `scripts/test/host_fs_tests.sh`), the
terminal (`terminal_native_test.c`) and Files (`disk_ui_scenario.h`
`exfat_ui_scenario`) tests.

## fx-usbstick round 5: 11-character exFAT labels and disks over 2 TiB (2026-11-22)

Lead decision 1 of round 4: an exFAT label has 11 characters of any script,
so the format request must carry them, and exFAT is offered up to its real
limit on USB disks larger than 2 TiB.

Sources: Microsoft "exFAT file system specification" 7.3.2 CharacterCount
(at most 11) and 7.3.3 VolumeLabel (a Unicode string, the invalid characters
of FileName); exfatprogs 1.4.5 `include/exfat_ondisk.h` `VOLUME_LABEL_MAX_LEN`
11 (UTF-16 units) and `lib/libexfat.c` `exfat_utf16_enc` (a code point above
U+FFFF becomes a surrogate pair, two units); Microsoft KB 140365 "Default
cluster size for NTFS, FAT, and exFAT" (exFAT: 32 GB-256 TB 128 KB, above
256 TB "Not supported"; read through the mirror
`mskb.pkisolutions.com/kb/140365`, the learn.microsoft.com address answered
404 on 2026-11-22); Linux v6.12 `drivers/scsi/sd.c` (`use_16_for_rw` above
2^32 blocks, already followed by `usb_storage.c` since round 1).

- Record (`abi.h` `struct ciuki_media_format`): 104 bytes. The first 52
  are the old record, unchanged; `long_label[44]` (offset 52) and
  `total_sectors` (offset 96, 64-bit) follow, so no padding and no reserved
  field. The kernel (`media_dev.c`, `storage_format_removable`) accepts
  devctl bytes and `size` of 104 or `CIUKI_MEDIA_FORMAT_V1_SIZE` (52) and
  copies only that many bytes in and out; a program built before round 5
  works unchanged. Version stays `CIUKI_MEDIA_VERSION`, as for the pointer
  track record (`CIUKI_POINTER_TRACK_V1_SIZE`).
- Label in: `CIUKI_FORMAT_LONG_LABEL` (flags bit 8, size 104 only) selects
  `long_label` (a NUL within its 44 bytes); without it the label is
  `label[]` as before. The flag is explicit so a program that reads the
  record with GET and then edits `label[]` keeps working.
- Label out: GET and FORMAT answer `label[]` with the whole characters
  that fit in 11 bytes (never a broken UTF-8 sequence) and, with size 104,
  `long_label` with the whole label. `fs_ro_volume.volume_label` grew to 34
  bytes (an exFAT label's 33 and NUL); `fs_ro_label_copy` cuts labels at a
  character boundary for the smaller records (MEDIA_GET_LABEL 12,
  MEDIA_GET_VOLUME 33, the Win32 volume information 64).
- exFAT label rule: UTF-8, at most 11 UTF-16 units (a character above
  U+FFFF counts two), so up to 33 bytes; no character below 20h and none of
  `" * / : < > ? \ |`. A FAT label stays 11 bytes with the FAT rules, from
  either field.
- Capacity: `total_sectors` (512-byte units) with size 104; `sectors`
  saturates at FFFFFFFFh. A volume over 2^32 units answers only the
  104-byte record (EOPNOTSUPP for 52 bytes, as before round 5); FAT is never
  offered there (`format_geometry` keeps FAT within 2^32 units).
- Offer: exFAT for USB volumes of 7 MB to 256 TiB, the KB 140365 table;
  with exfatprogs' 128 KiB default that is at most 2^31 clusters, inside
  the specification's 2^32-11. Above 32 GiB exFAT is proposed, so on a disk
  over 2 TiB it is the only and the proposed file system.
- 64-bit run: `format_transfer` takes 64-bit LBAs (the partition view
  bounds them); the progress fields `format_completed` and `format_total`
  are 64-bit (`_Alignas(8)`, lock cmpxchg8b on i686 as `fat.h`
  `chain_stamp`), so the surface read of a disk over 2 TiB reports its
  whole sector count through `ciuki_media_format_status`.
- Memory: mkfs.exfat allocates the whole allocation bitmap
  (`exfat_create_bitmap`, one bit per 128 KiB cluster: 3 MiB for 3 TiB,
  16 MiB for 16 TiB, 256 MiB at the 256 TiB limit) as one contiguous
  allocation (`exfat_svc_alloc`); when the kernel cannot provide it FORMAT
  ends with ENOMEM and the medium is left as an unformatted volume (both boot
  sectors zero), like any failed run.
- Programs: the terminal's `FORMAT /V:` and the Files Format dialog send
  `long_label` with the flag (the dialog counts UTF-16 units for exFAT and
  bytes for FAT) and show `total_sectors`; libdisk's `pt_format_drive`
  accepts the flag for fixed FAT partitions. Without `/V:` the terminal
  keeps the volume's own label, whole.
