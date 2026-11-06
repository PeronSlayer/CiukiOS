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
