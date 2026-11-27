# F1-48 optical binding and runtime media

Research checked 2026-10-13 before implementation:

- [SFF-8020i revision 2.6](https://www.jmargolin.com/project/SFF8020i.pdf),
  §§5.2–5.5: PACKET PIO and completion reason; §10.6: reset/media-change unit
  attention and REQUEST SENSE; §10.8.19: TOC/session fields;
  §10.8.25: immediate start without tray loading; §10.8.26.1: TEST UNIT
  READY polling, prompt status, no-medium sense.
- [QEMU 9.2 ATAPI model](https://raw.githubusercontent.com/qemu/qemu/v9.2.0/hw/ide/atapi.c):
  the accepted fixture uses SFF session format in byte 9, not MMC byte 2.

Repository trace: ATA IDENTIFY PACKET publishes type 5 and a 12/16-byte packet
device. `ata_device_get(channel, unit)` admits identified, non-quarantined
devices independently of DMA. Slot is `channel * 2 + unit`, so the T23
secondary master is slot 2; this is not the C: drive index. ATAPI bypasses the
512-byte MBR/blkpart path and mounts its 2048-byte data session as ISO 9660.
The f1-44 DMA admission applies only to ATA IDENTIFY, so ATAPI stays on PIO.
fx-dosvideo (2026-11-19) amends this: on an Intel PIIX/ICH controller the
packet unit's UDMA mode is negotiated from IDENTIFY PACKET DEVICE, set with
SET FEATURES 03h and verified, and READ(10)/READ CD move by bus-master DMA;
other families and every failure stay PIO (`docs/validation/fx-dosvideo.md`,
section "Intro stutter").

The supplied T23 record reaches the optical readiness/mount sequence and fails
before a drive letter is published. A failure in initial `atapi_ready`, an ISO
mount's readiness/generation check, or its packet reads can produce this record.
Generation 2 proves a classified media condition. `reason=unavailable` excludes
the old path's explicit no-medium result; the old record omits the command and
sense, so it cannot distinguish reset unit attention from other not-ready
states. Reset unit attention is a specification-supported hypothesis,
not a confirmed hardware diagnosis. Previously boot made one readiness attempt
and there was no runtime optical service.

Decision: retry only TEST UNIT READY for bounded unit attention (maximum three
commands within the ordinary two-second deadline), never failed READ(10).
For NOT READY 02/04/02, issue one asynchronous START STOP UNIT (IMMED=1,
Start=1, LoEj=0) per generation; later TUR must prove readiness. An empty tray
is never loaded/closed automatically. Immediate start uses the ordinary
two-second packet deadline; explicit non-immediate eject/start keeps ten seconds.
Log command stages, completion status, sense and mount/detach decisions.
Amendment fx-hlautorun (2026-11-02): medium-access packets (READ(10), READ
CD, READ TOC, READ CAPACITY, READ SUB-CHANNEL, PLAY AUDIO MSF, PAUSE/RESUME)
use `ATAPI_MEDIUM_MS` (30 s, Linux sr `SR_TIMEOUT`), because a drive that
stopped its spindle while idle keeps BSY during spin-up; the real-hardware
beta-img13 trial quarantined the channel of a drive idle for two minutes at
2 s. TEST UNIT READY, REQUEST SENSE, INQUIRY, MODE SENSE, PREVENT ALLOW,
STOP PLAY and the immediate start keep two seconds. A medium-access packet
answered with NOT READY 04/01 (becoming ready) is repeated every 100 ms
(`ATAPI_BECOMING_READY_MS`) within the same 30 s, without a new generation
(Linux `scsi_io_completion_action`, ACTION_DELAYED_RETRY); at the deadline it
is the old NOT READY result. Transport faults and every other sense are
still never retried.
Retain identified empty drives and poll each every 1000 ms from a dedicated
device task, separate from FAT writeback. Start it only on ordinary boot, so
the existing explicit ide-cd probe and QMP fixture remain unchanged. A ready,
responding drive is detected and mounted within two seconds; drive spin-up,
hardware command timeouts and scheduler/controller contention can delay usable
media and are visible in records. No transport recovery or BIOS fallback.

The namespace lock serializes polling, publication and eject with filesystem
access, and the existing ATA mutex serializes packets with the ATA peer.
Generation changes invalidate names/cache, cwd and open handles before a new
ISO mount. Refused ISO media are attempted once per generation. Letters use
the next available VFS letter from D:; Joliet uses the existing parser.

`MEDIA_GET_STATE` version 2 appends 26 uint32 type values (none, USB, optical)
to the 120-byte version 1 prefix, for 224 bytes. Version 1 GET_STATE and removal
requests remain supported. Optical D: is included; optical safe removal means
eject after open-handle preflight. Files polls the copied state every 500 ms,
refreshes on changes, and shows the existing Tango optical icon and CD-ROM type.

## F1-54 ISO descriptor compatibility

Research checked 2026-10-14 before implementing the parser corrections:

- [ECMA-119, third edition](https://ecma-international.org/wp-content/uploads/ECMA-119_3rd_edition_december_2017.pdf),
  §§6.7.1, 7.2.3, 7.3.3, 8.3–8.5 and 9.1: descriptors start at logical
  sector 16; repeated primary descriptors, supplementary descriptors and boot
  records are permitted. The sequence ends at its first terminator. Volume
  space size counts logical blocks, and the two endian copies encode the same
  value. Directory records may carry additional System Use bytes.
- [Linux isofs numeric decoding](https://raw.githubusercontent.com/torvalds/linux/master/fs/isofs/isofs.h):
  `isonum_723` and `isonum_733` prefer the little-endian half without comparing
  the big-endian copy, accommodating mastering defects.
- [Linux isofs volume selection](https://raw.githubusercontent.com/torvalds/linux/master/fs/isofs/inode.c),
  `isofs_get_last_session` and `isofs_fill_super`: scan from the last-session
  start plus 16; multisession extents remain absolute disc addresses. Ignore
  unknown descriptors, keep the first PVD, and choose a supported Joliet
  hierarchy. The mount uses directory records rather than validating path
  table copies. A logical block smaller than the physical sector is refused.

Repository comparison: ATAPI already provides 2048-byte sectors and passes
`session_lba` through `storage_add_ro_locked` to the parser. No 512-byte MBR
conversion is involved. In the supplied T23 log, `sectors` means capacity;
`session` is the separate start field, logged before the session response is
applied and again at bind. The readable bind fragment shows `session=0`.
The record establishes a parse refusal, but identifies no failing ISO field
and does not establish that this particular disc is multisession.

Decision: retain absolute extent addressing and scan at the supplied session
start plus 16. Ignore unknown descriptor identifiers/types, unsupported SVD
versions/character sets and repeated PVDs. Parse PVD and Joliet independently,
including when the SVD precedes the PVD; retain the selected hierarchy's own
read bounds. Prefer a valid little-endian value; use the big-endian copy when
the little copy violates the field's supported bounds or alignment. Conflicting
plausible copies cannot identify the original value, so little endian wins.
Unused path tables do not veto a readable root. Oversized declared volumes
are bounded by actual media capacity and the supplied mount end; every root,
directory and file extent still has to fit. Descriptors are scanned within the
session tail independently of either hierarchy's count. Blocks remain 2048
bytes, and missing PVD/terminator, malformed supported Joliet, unsupported
volume sets and unreadable extents are refused. This deliberately retains the
ECMA terminator requirement even though Linux can mount without reaching one.

The native xorriso merge fixture measures session start 512, PVD at 528,
declared volume length 188, primary root at absolute LBA 532 and physical
capacity 700 blocks. Treating 188 as an absolute disc end rejects this valid
root. Use `session_start + min(declared_length, mount_tail_length)` as the
absolute readable end, while leaving extents absolute and allowing inherited
files before the session start. This also accepts masters whose size includes
the disc prefix, clipping at the actual end. The fixture verifies both size
conventions without claiming which one the owner's disc uses.

`[optical] iso` records include session, absolute descriptor LBA, descriptor
name, field and result. Header records show descriptor type; volume records
show declared versus readable block counts. Root record failures identify
PVD/SVD and the offending record field, before the binding refusal.

Host fixtures exercise a nonzero last session, old-session file extents,
Joliet alongside Rock Ridge, an El Torito boot record and supported/unknown
descriptor mixtures. Independent xorriso extraction of the selected Joliet
session provides file names, sizes and SHA-256 expectations. The existing
canonical Joliet fixture generator is unchanged. Hardware confirmation of
the owner's disc remains the lead's T23 mount/open acceptance check.

## F1-58 directory lengths and numeric diagnostics

Research checked 2026-10-14 before implementation:

- [ECMA-119, third edition](https://ecma-international.org/wp-content/uploads/ECMA-119_3rd_edition_december_2017.pdf),
  §§7.2.3, 7.3.3, 8.4.18 and 9.1.2–9.1.4: numeric fields carry
  both byte orders; an extent starts with any extended attribute blocks,
  which are excluded from the file section's data length.
- [Linux v6.12 isofs numeric decoding](https://raw.githubusercontent.com/torvalds/linux/v6.12/fs/isofs/isofs.h):
  `isonum_723` and `isonum_733` use only the little-endian copy.
- [Linux v6.12 directory iteration](https://raw.githubusercontent.com/torvalds/linux/v6.12/fs/isofs/dir.c):
  `do_isofs_readdir` reads blocks while the position is below the declared
  size, including a partial final block; zero records advance to the next block.
- [Linux v6.12 root selection](https://raw.githubusercontent.com/torvalds/linux/v6.12/fs/isofs/inode.c):
  both primary and Joliet roots use `extent + ext_attr_length`.

The supplied T23 clean log reaches the PVD root record and fails specifically
at `data_length`. It proves neither the raw length nor which comparison failed.
The repository currently accepts either numeric copy if it passes bounds and
requires directory lengths to be at least 2048 and block aligned. Its existing
extended attribute offset already applies to both file and directory reads.

Decision (supersedes F1-54's big-endian fallback): always use the little-endian
copy in PVD, SVD and directory records. Log disagreeing copies, but reject an
impossible little-endian value even when the big-endian value is usable. Accept
every nonzero directory length that fits the readable extent; round its read
span up to 2048 bytes using 64-bit arithmetic, preserving the declared metadata
size. The complete final block must fit the same media and selected-volume
bounds. Continue skipping extended attribute blocks without including them in
the data length. Each diagnostic field/category is logged once per mount
lifetime, reset on remount, so repeated lookups cannot flood the boot log.
Failure records include the raw operands and bounds; successful mismatch and
rounding records explain the compatibility decision. Root shape, interleave,
descriptor versions and supported-volume restrictions remain enforced.

Python-built miniature PVD/Joliet fixtures require no xorriso and exercise
root and nested directories, partial final blocks, extended attributes,
disagreeing numeric copies and impossible little-endian bounds. Host evidence
does not establish what bytes are on the owner's disc: the lead must rerun the
QEMU media/storage gates and collect a T23 log showing a successful optical
bind and Files access, or the precise raw operands of the remaining failure.

## fx-emptydrive: drives without media keep their letters

Security integration correction (research checked 2026-10-28):

- [FindFirstFileA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfilea)
  requires directory access and returns no search handle on failure.
- [System error codes](https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--0-499-)
  distinguish ERROR_NOT_READY (21) from ERROR_FILE_NOT_FOUND (2).
- The Resource Kit chapter and volume-information documentation cited below
  distinguish a reserved removable-drive letter from its available medium.

The sec-k03 `vfs_resolve_subject_locked` adapter returned ENOENT for every
unmounted letter before its subject-aware directory walk. This changed
Win32 FindFirstFile on an empty CD-ROM from error 21 to error 2. Preserve
ENXIO for an owned empty slot at that adapter boundary, before file access
checks; unknown letters remain ENOENT. Mounted volumes still use the same
subject-aware resolver and policy checks. Exercise both administrator and
Standard credentials through the production Win32/VFS path. This ordering
implements the sec-integfix directive; the cited API pages document the
error/handle contracts, not a general Windows access-check precedence rule.

Research checked 2026-10-27 before implementation:

- Microsoft Windows 98 Resource Kit (owner's media, `build/rskt/wrkc10_5.htm`),
  ch. 10 "Assigning Drive Letters for Removable Media": the drive letters of
  each removable-media drive (CD-ROM and Disk drives in Device Manager) are
  reserved during system startup; "If no media are present at startup,
  Windows 98 reserves one drive letter for each of the removable media", and
  the reserved range is a per-device setting (Start/End Drive Letter).
  Ch. 10 "CD-ROM File System": CDFS loads for every detected CD-ROM device.
- [GetLogicalDrives](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getlogicaldrives):
  bitmask of the drive letters currently assigned to a logical drive,
  removable media included (no medium needed for the bit).
- [GetDriveTypeA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-getdrivetypea):
  DRIVE_CDROM (5) for a CD-ROM drive, DRIVE_REMOVABLE (2), DRIVE_NO_ROOT_DIR
  (1) only for an invalid root; a Wine regression discussion
  ([wine-devel](https://mail.winehq.org/mailman3/hyperkitty/list/wine-devel@winehq.org/thread/XWHNFRB4WTCFOPBUJGF2LRHRE6RDCQNM))
  records that Windows answers DRIVE_CDROM with or without a disc while file
  access fails with ERROR_NOT_READY.
- [GetVolumeInformationA](https://learn.microsoft.com/windows/win32/api/fileapi/nf-fileapi-getvolumeinformationa),
  Remarks: on a floppy drive without a diskette or a CD-ROM drive without a
  disc the system asks the user to insert one (critical-error box, suppressed
  by SetErrorMode SEM_FAILCRITICALERRORS); the call then fails. System error
  21 is ERROR_NOT_READY ("The device is not ready").
- [MS-DOS Encyclopedia, appendix C](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/appendix-c/):
  extended error 15h "drive not ready" (class 0Bh media, action 07h retry
  after user intervention, locus 02h block device), distinct from 0Fh
  "invalid drive"; it is an INT 24h critical error.
- MSCDEX `/L:` assigns the first CD-ROM the next letter after the block
  devices unless forced ([Computer Hope](https://www.computerhope.com/mscdex.htm));
  the CD-ROM therefore follows the last hard-disk partition (D: on a
  one-partition machine such as the T23).

Repository before this change: the ATAPI binding (`optical_bind`) had no
letter; `optical_service` reported `drive=-` until an ISO mounted, and
`storage_add_ro_locked` then took the first free letter from `next_drive`.
`/dev/media` listed the drive only while mounted, so My Computer, the Files
tree and the Open/Save Places were empty without a disc; a USB stick inserted
first could take the letter the CD would get later; paths on the letter were
ENOENT (Win32 2/3, DOS "invalid drive") and the Win32 disk service counted
only mounted volumes, so GetDriveType answered DRIVE_NO_ROOT_DIR.

Decision:

1. `struct vfs.slot_type[26]` records the removable-media drive owning a
   letter (`VFS_SLOT_OPTICAL`, `VFS_SLOT_FLOPPY`), set once under the
   namespace lock and never cleared. Every letter allocator (USB media, NTFS
   remount, the partition tool's publication, optical fallback) skips owned
   letters (`vfs_letter_taken`).
2. Each bound optical drive owns a letter from its first service pass, which
   `storage_init` runs after the hard-disk and NTFS volumes and before USB
   starts: the first free letter from `next_drive`, then `next_drive` moves
   past it. A disc mounted before that pass (Setup's boot CD) keeps its
   letter. `optical_bindings[slot].drive` holds it; a disc mounts there (if
   another volume holds it, which no allocator does, the next free unowned
   letter). `[optical] bind slot=N stage=letter drive=D result=0` records the
   reservation; `[storage] optical slot=N drive=D ... reason=no_medium` (or
   `audio_cd`) now names the kept letter instead of `-`.
3. The floppy platform reserves A:/B: for each drive the controller found
   (`storage_reserve_floppy`); a request made before `storage_setup` waits in
   a pending mask that `storage_setup` applies to the system storage.
4. A path on an owned letter without a mounted volume is "not ready":
   `/mnt/<x>` lookups return ENXIO and VFS drive paths `-FS_ENXIO` (the code
   Linux uses for "No such device or address"; `MEDIA_FLOPPY_LOAD` already
   uses ENXIO for "no disk"). The Win32 file service maps ENXIO to
   ERROR_NOT_READY (21); the DOS layer maps `-FS_ENXIO` to 15h with the INT 24h
   critical-error path, as for a removed medium.
5. `/dev/media` `MEDIA_GET_STATE` reports `type[d] = CIUKI_MEDIA_OPTICAL` for
   an owned CD-ROM letter with or without a disc; `removable_mask` and
   `generation[d]` keep meaning "a disc is mounted" (the floppy rule of fx-17b),
   so the tray, AutoPlay and eject logic are unchanged. No ABI record changes.
6. Win32 `W32_F_DISK`: the drive bitmask includes owned letters; an empty
   drive copies its record (type 5 or 2) and fails with 21. kernel32's
   GetLogicalDrives/GetDriveType accept that answer (last error preserved);
   GetVolumeInformation and GetDiskFreeSpace(Ex) fail with ERROR_NOT_READY;
   CreateFile, FindFirstFile, GetFileAttributes and CreateDirectory on the
   drive fail with ERROR_NOT_READY. No critical-error box is shown (CiukiOS has
   no Win32 critical-error UI; applications see the SEM_FAILCRITICALERRORS
   result).
7. Files and the shared Open/Save dialog list an empty CD-ROM drive as
   `Compact Disc (D:)` with the Tango optical icon and type "CD-ROM Drive";
   opening it shows "Please insert a disk into drive D:" (Files: Retry/Cancel,
   as for fx-17b floppies; dialog: message). Ejecting keeps the row. A disc
   label replaces the name once mounted (`LABEL (D:)`).
8. **Owner amendment, 2026-11-15:** [fx-dosrebase](../directives/fx-dosrebase.md)
   supersedes this item's read-only host-view policy for unified user sessions:
   D:/E: receive native user file permissions through the shared VFS/cache.
   Internal VMs and physically read-only media, including CDs, remain read-only;
   existing removable/optical drive selection is unchanged. See
   [contract 8.4](user-security-contract.md#84-native-libc-and-dos).

   Earlier policy: DOS VMs: the managed drive model is unchanged (C: private, D: read-only
   system view, E: the first present USB volume; sec-k05 owns
   `unified_mount`). No DOS letter maps the CD-ROM drive, so "drive not ready"
   on the CD itself needs a DOS drive-model decision; the error mapping above
   is in place for it.

Host evidence: `tests/host/atapi_test.inc` (letter at D: and after three
hard-disk letters, record text, `FS_ENXIO`, kept after removal/eject, mount
at the owned letter), `tests/host/fs/test_storage_namespace.c` (`/dev/media`
type without the bit, ENXIO for open/create/chdir, FS_ENXIO for open/mkdir/
find, no `/mnt` root, USB stick skips owned letters),
`tests/host/win32/kernel32_files.c` and `kernel32_file_wrappers.c` (Win32
answers), `tests/host/dos_file_api_test.c` (15h mapping),
`tests/host/desktop/files_ui_test.c` and `dialog_places_test.c` (views,
prompt, pinned frames). The acceptance item `empty-drive-is-d` of
`tests/suites/acc-t23.json` is a normal pass condition, and the eject steps
wait for the record with the kept letter.

## fx-hlis5: ATAPI data bursts and ISO 9660 read runs (2026-10-28)

Round-2 test decision: [ATA/ATAPI-6, sections 8.23.4–8.23.5.2](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/ATA-d1410r3a.pdf)
limits each DRQ byte count to a nonzero value no larger than the host limit
or `0xfffe`; intermediate counts must be even. A 65536-byte request must
therefore span multiple DRQs. Exercise both the exact `0xfffe` boundary
and smaller phases, then inject CHECK CONDITION after a completed phase.
At the cache boundary, failed or invalidated fills must leave the demand
sector untouched and all reserved blocks unhashed. Independently change
the media generation and invalidate the cache epoch during optical I/O;
neither stale completion may be published. These are coverage additions;
change production optical code only if a test demonstrates a defect.

Round-2 evidence: `test_file_data_read_in_64k_runs` exercises ISO/VFS with
enough optical cache slots for 32-sector reads and verifies the complete
fixture manifest; the optical Python suite passes all 19 tests.
`test_packet_bursts` covers `65534 + 2` and `32766 + 32766 + 4` byte DRQs,
with canaries and one READ(10). `test_packet_cache_fills` uses the real
ATAPI/cache stack for partial data then CHECK CONDITION, plus media and
epoch invalidation in both a multi-sector run and a single 2048-byte fill.
It checks unpublished data, unchanged demand bytes, unhashed reservations
and fresh I/O on retry. All ATA harness assertions pass; its exit leak
scan is blocked by the sandbox's ptrace restriction. No production optical
change was needed. Exact commands and results are in the implementer report.

QEMU image c02b6731 (KVM, PIIX3 IDE, CD as ATAPI) took about 45 s from
`[win32] start` of the Half-Life disc's `AUTORUN.EXE` to its menu: about 550
packet commands for about 1.3 MB, the CD worker at 72% of a CPU (`[cpu]
top=storage-#14:719k`), single reads holding the D: VFS for up to 2.9 s.
Two causes in CiukiOS, both fixed:

- `iso9660.c read_file` read file data one 2048-byte block per
  `cache_read`, so every block was a READ(10) of one sector, without
  read-ahead. Windows 98's CDFS reads ahead of the application into its
  supplemental cache (owner's Windows 98 Resource Kit, local extraction
  `build/rskt/wrkc10_6.htm` "VCACHE and CDFS Supplemental Cache" and
  `wrkc26_4.htm`, CD-ROM access pattern). Decision: file data goes through
  `cache_read_ahead` with the number of contiguous blocks left in the
  extent (interleaved files block by block); `cache_read_run` and
  `cache_read_ahead` accept 2048-byte sectors (2048-byte slots only), one
  READ(10) of up to `BLKDEV_READ_BYTES` (32 blocks), bounded by the
  read-ahead setting (`cache_read_limit`) and by half of the cache's
  2048-byte slots so that a run stays cached for the reads that follow.
  Directory and descriptor reads are unchanged.
- `ata.c packet_raw` moved each DRQ block word by word: one `inw`, one 1 µs
  delay and a deadline check per word and a yield every 64 words, the
  original IDENTIFY-style pacing. ATA/ATAPI-6 10.2.2 leaves PIO cycle and
  IORDY timing to the host controller, and Linux transfers ATAPI PIO data
  with `ioread16_rep` (`drivers/ata/libata-sff.c` `ata_sff_data_xfer`); the
  ATA data path already uses string bursts since f1-39 (`transfer_block`).
  Decision: with a string-I/O backend the data phase uses `insw` bursts of
  at most 2048 bytes, a yield between bursts and the pacing after the
  phase; an odd final byte comes from one more word as before. Backends
  without string I/O keep the word loop.

Host evidence: `tests/host/test_optical.py`
`test_file_data_read_in_runs` (206 device reads before, 73 with the harness's
six-slot cache), `tests/host/atapi_test.inc` `test_packet_bursts` (odd and
multi-phase transfers with canaries, a 16-block READ(10) in sixteen 1024-word
bursts, the ATA peer intact); the packet fake now serves multi-block READ(10)
in whole-block DRQ phases within the host byte-count limit. The QEMU
throughput needs the lead's run.

## fx-ejectui: the tray command outside the drive reservation (2026-11-23)

Evidence (T23, upd12p `boot-000065-at-1500.log`): after right-click > Eject
in Files, `[optical] media slot=2 stage=eject ... result=0` was followed by
`vfs_hold drive=D ms=2629 task=files#150 op=metadata blocked_ms=2295` and
`vfs_wait drive=D ms=2245 task=desktop#55`. `optical_eject` detached the
volume and then issued PREVENT ALLOW MEDIUM REMOVAL and START STOP UNIT
(LoEj) inside `VFS_IO`, so the drive reservation of D: was held for the
mechanical tray time (2.3 s). The waiter was the desktop's folder worker:
the Recycle Bin check stat'ed `D:\` because the shell's "fixed drives" mask
was `~removable_mask`, which counts an ejected CD-ROM drive as a fixed disk.
Files made the call on its window thread, which neither painted nor answered
for the same time. The `syscall-slow ... name=Service op=512 action=7`
records are w32srv's idle `W32_SVC_WAIT` (5 s deadline, a deliberate wait;
the non-blocked part is the scheduling of generic `w32_changed` wakes): not
part of the eject path.

Sources:
- SHChangeNotify, SHCNE_MEDIAREMOVED: "Storage media has been removed from a
  drive" (https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shchangenotify).
- DBT_DEVICEREMOVECOMPLETE with DBTF_MEDIA for a media removal
  (https://learn.microsoft.com/en-us/windows/win32/devio/dbt-deviceremovecomplete,
  https://learn.microsoft.com/en-us/windows/win32/api/dbt/ns-dbt-dev_broadcast_volume).
- FSCTL_DISMOUNT_VOLUME (the volume is dismounted before the media goes) and
  IOCTL_STORAGE_EJECT_MEDIA (the device ejects the media)
  (https://msdn.microsoft.com/en-us/aa364562,
  https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/ntddstor/ni-ntddstor-ioctl_storage_eject_media).
- Windows 98 Resource Kit ch. 10 (`wrkc10_6.htm`: software-controlled
  ejection of removable media; `wrkc10_5.htm`: the Recycle Bin uses space on
  the hard disk).

Decision: the detach under the reservation is the commit point (the letter
has no volume and `media_state_changed` tells the observers at once, the
CiukiOS counterpart of the media-removed notification). The tray command runs
after `vfs_unlock`, as the readiness poll's TEST UNIT READY already does
(fx-syswait); the channel mutex orders the packets. The binding's
`attempted_generation` keeps the ejected generation during the command, so
the poller cannot publish the disc again; it is cleared afterwards, so a
refused tray command lets the next readiness pass mount the disc again.
`MEDIA_SAFE_REMOVE` still returns after the device answered, so a refusal is
reported. Shell programs make the call off their window thread (the
desktop's tray already used a job; Files now uses a thread of its own). The
fixed-drive mask (`rb_fixed_mask`, apps/files/model.h) excludes every letter
`/dev/media` classifies (CD-ROM, USB medium or empty reader, safely removed,
quarantined), in the desktop, Files and the NetSurf download recycler.
USB removal (`usb_storage_eject`) has no mechanical step: its flush under
the reservation stays, as a volume is locked and flushed before removal.

## fx-cdread: a disc removed during a long read (2026-11-23)

Evidence (T23, upd12o boot 63, `boot-000063-at-1428.log`): `scp -O
CiukiUser@<t23>:/mnt/d/INSTALL.EXE` (625,753,278 bytes, StarCraft CD,
generation 11, 320,814 blocks) started at uptime 1279.6 s (`scp pid=86`).
The `ata1` queue issued about 5,400 requests while the copy ran (about
60 per 5 s), then stopped. At about 1742.1 s TEST UNIT READY answered
NOT READY / MEDIUM NOT PRESENT (`key=02 asc=3a`, generation 12, "D: Disc
ejected"); there is no `[optical] media slot=2 stage=eject` record, so the
tray was not opened by software. That was 462 s in, when 359.5 MB (file
sector 175,536) had been sent. The copy went on for the remaining 266 MB at a
higher rate (net `tx` about 45k, then 70k-81k packets per minute) with no
further `ata1` request. In the copy, sector 175,536 is followed by that same
sector to the end.

Cause: the kernel failed every read after the removal (`fs_ro_check`:
`atapi_check_block` notices 02/3A, a new media generation, `-FS_EIO` with
`done=0`; old-generation cache blocks are never served). Dropbear's `scp`
sender (`source()`, an OpenSSH 4.x copy) keeps writing its 2048-byte buffer
after a failed read "to stay sync'd up" (the SCP header has announced the
length) and sends the error status line only after the whole length; it
never clears the buffer, so every remaining block repeats the last block
read. The port's `config.h` has no `HAVE_STRUCT_STAT_ST_BLKSIZE`, so the
buffer is always 2048 bytes: one CD sector. The OpenSSH client then prints
`scp: /mnt/d/INSTALL.EXE: Input/output error` and exits 1, but the file
already has its full length. The host build of the real `scp.c` reproduces
the shape (tests/host/test_sshd.py `test_old_sender_repeats_the_last_block`).

Sources:
- OpenSSH `scp.c` 1.278 (2026/10/01), `source()`: after a failed read the
  unread bytes are zeroed (`memset(bp->buf + nr, 0, amt - nr)`), and after
  each error write the buffer is zeroed (`memset(bp->buf, 0, amt)`), under
  "Keep writing after error to retain sync"
  (https://raw.githubusercontent.com/openssh/openssh-portable/master/scp.c).
- Windows 98 Resource Kit ch. 10, "Assigning Drive Letters for Removable
  Media" (`wrkc10_5.htm`): the volume tracker "ensures that the correct media
  is in the device and reports improper media removal or insertion"; for
  write-protected media it keeps the label, serial number and BPB.
- READ(10): 32-bit LBA in CDB bytes 2-5, 16-bit length in bytes 7-8 (T10
  SBC-3 / MMC-3; the drive's sense 02/3A is MEDIUM NOT PRESENT). Linux
  `drivers/scsi/sd.c` `sd_setup_read_write_cmnd` switches to READ(16) past
  2^32 blocks, as `usb_storage.c` already does.
- Linux v6.12 `mm/filemap.c`: `filemap_get_pages` starts read-ahead without
  reporting its errors; a folio left not uptodate goes to
  `filemap_update_page`, which reads that one folio with `filemap_read_folio`
  and returns `-EIO` only if it is still not uptodate
  (`shrink_readahead_size_eio`: "CD/DVDs are error prone")
  (https://raw.githubusercontent.com/torvalds/linux/v6.12/mm/filemap.c).

Audit of the read path (no truncation found): `atapi_read` refuses an LBA
past 2^32 - 1 and more than 32 blocks; `blkdev_request` and the cache key
are 64-bit and generation-tagged; `iso9660.c` maps `extent + extended +
position / 2048` in 64 bits, multi-extent sizes are 64-bit; `vfs_read`
positions are 64-bit; the SDK's `off_t` and `st_size` are 64-bit
(`machine/_types.h`); USB mass storage uses READ(16) past 2^32 blocks and
refuses a READ(10) LBA that does not fit; FAT32 offsets stay below the 4 GiB
file size and volume sectors below TotSec32, the partition offset is added
in 64 bits; NTFS VCN/LCN arithmetic is 64-bit; exFAT is the Linux driver
with `loff_t`.

Decisions:
- `apps/sshd/patches/0004-ciukios-scp-read-error.patch` backports the
  OpenSSH zero fill (the received file holds zeros, never earlier data, after
  the point of failure), treats a short read without errno as EIO, and on
  CiukiOS writes `[sshd] scp read failed file=... offset=... size=...
  zero_filled=... error=...` to the kernel log (the netlog lane), since the
  client sees the failure only after the whole length. The protocol and the
  status line stay as upstream: the client still reports the error and exits
  1.
- Unchanged, proposed for the lead: `cache_read_ahead` demands only the
  first block of a run, but a device error anywhere in the run (a damaged
  block further on, MMC 03/11) fails that demand too, because an issued
  error is never retried (vfs-storage-contract.md; fx-hlis5 mode 1). Linux
  reads the demanded folio alone in that case (`filemap_read_folio`). ISO
  runs stay inside one file section, so the bad block belongs to the same
  file; `test_cd_large_read.c` `badblock` records the current behaviour.
- Unchanged: an open file of a removed disc stays failed after the same disc
  is inserted again (a new mount is required). Windows 98's volume tracker
  would let the user reinsert the disc and continue; that is a separate
  feature, not needed for correctness.

Evidence: `tests/host/fs/test_cd_large_read.c` (Python wrapper
`tests/host/test_optical.py` `LargeMedium`) reads the T23 file size through
the production fs_port/blkreq/cache/fs_ro/iso9660/vfs path on a generated
8,000,000-block medium whose blocks name their LBA, in 2048- and 65,535-byte
reads (every byte compared), samples a 4 GiB - 2 KiB file around 2^31 and its
end and a multi-extent file past 2^32, removes the disc after file sector
175,536 (EIO, `done=0`, buffer untouched, no READ to the empty drive, remount
reads the same offsets), seen first by the media check or by a failing
READ(10), and checks a bad block (EIO there and for a run reaching it, not
cached) and cache aliasing with 128 KiB and 4 MiB caches.
`tests/host/atapi_test.inc` `test_packet_large_lba` checks READ(10) bytes
2-5 at 2^16, 2^17, 2^18, 2^24, 2^31 and the ends of a 320,814-block and a
2^32 - 1-block medium.
