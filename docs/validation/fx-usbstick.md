# fx-usbstick — USB sticks on the trial machine: hot-plug, mass storage, exFAT (2026-11-22)

Directive: fx-usbstick (`docs/directives/fx-usbstick.md`, in git history). Area method
([fx-areas](../directives/fx-areas.md)), inventory row ST-6. Base
`wt/beta-img53L` (dc66d4e46). Host evidence only; the trial-machine checks
are listed at the end and are run by the lead.

## 1. Evidence from the trial machine

Logs read in place (private): `legacy/local/physical/t23-20261122/BOOT2.LOG`
(boot 57), `BOOT1.LOG` (boot 58), `BOOT.LOG` (boot 59).

- All three boots enumerate the three ICH3-M UHCI controllers (00:1d.0-2,
  `mode=irq`, LEGSUP handed off `003b/0010/2000 -> 0000`) and the Logitech
  receiver 046d:c52b on 00:1d.1 port 1 (keyboard, mouse, vendor interface 2
  unsupported). Port 2 of every controller is empty at the first scan.
- The last USB record of each boot is `port=1 status=00000095 event=enable`
  about 1.2 s after the first scan: the rate-limited enable record flushed by
  a periodic scan, which proves the worker was still scanning then.
- Nothing follows: no `port=N event=connect`, no `port_action`, no `[usb]
  quarantine`, `irq_lost`, `hid_fallback` or `uhci legacy rearmed`, no
  standby/resume record. A connected device always sets PORTSC CCS (UHCI 1.1
  section 2.1.7) and every scan records a CCS change, so no scan of the
  stick's port ran while it was connected (or the port never saw it).
- On 2026-11-13 (`7b994efd`, same code structure) a stick inserted at 140 s
  on 00:1d.1 port 2 was recorded, enumerated, bound and mounted as E:, so
  the second external port is 00:1d.1 port 2 and hot-plug regressed since.
- Candidates checked in the code and rejected with the log evidence: `usbscan=0`
  (the post-boot scans ran), standby suspension of the controllers (no record;
  HID would stop), the terminal power quiesce (shutdown only), the scheduler's
  device demotion (re-evaluated on every wake, `task_start` ->
  `priority_update`), lowmem2's host records (zeroed page run), the legacy
  re-arm check (no record). The changes between 2026-11-13 and 2026-11-22 in
  the USB core (fx-rclick legacy checks, fx-usbhid Linux HID core, standby
  resume, lowmem2) leave the scan loop itself unchanged; the logs do not show
  which state kept the worker from scanning. Root cause therefore **not
  proven** from the available records.

## 2. Hot-plug (item 1)

Fix, following Linux instead of the single worker loop: root-hub polling in
timer context (Linux v6.12 `drivers/usb/core/hcd.c` `rh_timer_func` ->
`usb_hcd_poll_rh_status`, `drivers/usb/host/uhci-hub.c`
`get_hub_status_data`; files fetched from
`raw.githubusercontent.com/torvalds/linux/v6.12/...`, SHA-256
`deeb79af...e495` and `11761942...08fb`). Contract amendment in
[usb-contract.md](../design/usb-contract.md#amendment-fx-usbstick-2026-11-22-root-hub-polling-outside-the-topology-worker).

- `usb_rh_poll` (usb_core.c) reads PORTSC only; a change bit or a
  connection that differs from the worker's last view marks the port pending,
  records `[usb] roothub change ...` and the timer wakes the worker with a
  device service deadline (urgent dispatch). The timer runs on the
  deferred-work thread, so a worker that is not running still has the change
  seen and recorded.
- The worker scans at once for a pending port (also with `usbscan=0`); a
  controller with an external hub keeps its periodic cadence (hub ports are
  only polled).
- A change that no scan started to service within 2 s is recorded once with
  the worker's state and the return address of the general reservation's
  taker (`busy_site`, now kept by `usb_host_take`, `usb_host_take_until` and
  `usb_step`). On the next trial this record names the blocking state if the
  regression is still there.
- Insertion and removal produce the same records as at boot (`port=N ...
  event=connect`, `port_action`, `addr0`, `device`, `[usb-storage] stage=`).

Rows (ST-6 hot plug):

| Check | Before | After (host) |
| --- | --- | --- |
| Stick inserted after boot, worker not due | depends only on the worker's 250 ms loop; trial: never seen | poll sees CCS within 250 ms, records it, wakes the worker urgently; enumerated and mounted (fx21 `hotplug_any_time`, 4 insert/remove cycles at arbitrary times) |
| Surprise removal | worker scan only | same poll path; volume removed, receiver untouched |
| Worker blocked (reservation never released) | silent | `[usb] roothub stall ... busy=1 busy_site=...` once after 2 s |
| `usbscan=0` | no hot-plug at all after boot | insertion/removal still work; periodic scans stay off |
| Hubs | scanned every 250 ms | unchanged; kept even with `usbscan=0` |

## 3. Mass storage (item 2)

Removable publication (mount.c, partition.c, media_dev.c):

- `partition_scan_removable`: MBR entries use their 32-bit LBAs on removable
  media (the LBA28 cap stays for fixed disks, whose callers and tests are
  unchanged); a protective MBR (type EEh at LBA 1) selects the GPT parser
  `partition_scan_gpt` (UEFI 2.10 section 5.3; the checks of Linux v6.12
  `block/partitions/efi.c` `is_pmbr_valid`, `is_gpt_valid`,
  `find_valid_gpt`, `is_pte_valid`: signature, header size, header and
  entry-array CRC32, MyLBA, usable range, 128-byte entries, alternate header
  at the last LBA).
- `removable_classify`: MBR FAT IDs are FAT; type 07h, a GPT Basic Data
  partition and a table-less medium are classified by the boot sector (exFAT
  "EXFAT   ", NTFS "NTFS    ", FAT BPB). Like Windows, only GPT Basic Data
  partitions get a letter (no EFI System Partition).
- exFAT and NTFS sticks are mounted through fs_ro in a `storage_ntfs` slot
  owned by the removable `storage_volume` (`rofs`): one letter, removable
  flag, `[usb-storage] volume drive= fs= mode= label=` record; safe removal
  refuses open files, synchronizes a writable volume (`fs_ro_sync`, cache
  barrier) and detaches; surprise removal marks the cache lost and expires
  the drive. `/dev/media` reports them as USB media (Computer view, tray
  "Safely Remove", AutoPlay, volume label/id, file system name exFAT/NTFS,
  programs holding the medium).

Transport/SCSI (usb_storage.c, Linux usb-storage and sd): see section 6.

## 4. File systems on removable media (item 3)

FAT12/16/32 of any size: unchanged FAT driver (removable write-through,
deferred free-cluster census). NTFS sticks: the existing NTFS path
(f4-04/fx-bc-ntfsw), read-write on a clean volume with a durable device.
exFAT: see section 7.

## 5. Host tests

See the verification table in `build/codex/usbstick-report.md` (exact
commands and exit codes).

## 6. usb-storage audit (Linux v6.12 usb-storage and sd)

Sources fetched from the v6.12 tag (git blob ids checked):
`drivers/usb/storage/{transport.c,scsiglue.c,usb.c,usual-tables.c,unusual_devs.h}`,
`include/linux/usb_usual.h`, `include/linux/usb/storage.h`,
`drivers/scsi/sd.c`. `unusual_devs.h`, `usb_usual.h` and `usb/storage.h` are
vendored byte-identical in `third_party/linux-usb-storage/` (SHA-256
`534dc65a...0fb`, `6318f0c0...8c6`, `353a2940...e2b`; README, NOTICE,
UPSTREAM.json, SHA256SUMS; the image ships the notices like LinuxHID's).

| Step | Before | After (Linux function followed) |
| --- | --- | --- |
| Quirks | none | 336-entry table built from `unusual_devs.h` as `usual-tables.c`, matched as `usb_match_id` (vendor, product, bcdDevice range); `[usb-storage] quirks` record; IGNORE_DEVICE and non-BOT transports left unbound without commands |
| GET MAX LUN | always | skipped for SINGLE_LUN; any failure means LUN 0 (`usb_stor_Bulk_max_lun`) |
| INQUIRY | strict | FIX_INQUIRY honoured |
| TEST UNIT READY | UA x3, 02/04/01 polling | `sd_spinup_disk`: START STOP UNIT once on NOT READY (02/04/02), 1 s polls within the 20 s bind deadline |
| Capacity | RC10 only; 0xFFFFFFFF faults | `sd_read_capacity`: RC16 when RC10 says 0xFFFFFFFF, NEEDS_CAP16 / NO_READ_CAPACITY_16, FIX_CAPACITY, CAPACITY_HEURISTICS; READ(16)/WRITE(16) above 2^32 sectors |
| Last sectors | n/a | `scsiglue.c` last_sector_bug + `sd.c` SD_LAST_BUGGY_SECTORS: no command crosses capacity-8 |
| MODE SENSE | 6-byte, length 4 | 192 bytes (`use_192_bytes_for_3f`, Windows' length), MODE SENSE(10) only for RBC; NO_WP_DETECT |
| CSW residue | any mismatch faults | `usb_stor_Bulk_transport`: resid = max(short, min(residue, length)), automatic IGNORE_RESIDUE on a complete INQUIRY/RC10, BULK_IGNORE_TAG, signature learning, 0-length CSW re-read, GO_SLOW, BULK32 |
| REQUEST SENSE | 18 bytes, fixed format | 18 or 96 bytes (SANE/BAD_SENSE), descriptor-format sense |
| Transfer size | 128 sectors | MAX_SECTORS_64 / MAX_SECTORS_MIN honoured |

Round 2 (section 9.4) ported Linux's block-zero read before MODE SENSE, the
subdriver init functions of the 86 entries, logical blocks of 1024 to 4096
bytes and card readers without a medium. Still not ported: interface
overrides for non-08/06/50 descriptors (would need `usb_parse_config` to ask
the table). Details: round 1 `build/codex/usbstick-storage-notes.md`.

## 7. exFAT port (Linux v6.12 fs/exfat; re-pinned to v6.12.118 in round 2, section 9.1)

- Upstream, unmodified: the 14 files of `fs/exfat` plus `fs/nls/nls_base.c`,
  `include/linux/nls.h`, `include/uapi/linux/exfat.h` at tag v6.12 (the
  version the tree pins for the HID core), byte-identical between
  git.kernel.org and the GitHub mirror, in `third_party/linux-exfat/`
  (SHA256SUMS, UPSTREAM.json, NOTICE, README).
- Service layer `src/kernel/fs/exfat/linux_port.c` +
  `include/ciuki_exfat_linux.h` (super block, inodes, dentries, buffer heads
  over the shared block cache, block_write_begin/generic_write_end over the
  driver's own get_block, NLS, time, locks); fs_ro adapter `exfat_glue.c`
  exporting only `exfat_ops` (all fs_ro read ops and the nine write ops,
  `FS_RO_DRIVER_COLLATION`: the volume's up-case table decides
  case-insensitive matches). Upstream entry points drive every operation
  (fill_super/kill_sb, lookup, create, mkdir, unlink, rmdir, rename, setattr,
  iterate, read/write, the attribute ioctl, statfs, sync).
- All media I/O through `cache_read`/`cache_read_run`/`cache_read_ahead`,
  `cache_write`, `cache_barrier`; buffers released at the end of each
  operation (upstream `exfat_find_dir_entry` reads an entry after `brelse`,
  harmless in Linux's page cache, so the shim keeps released buffers until
  the operation ends).
- Read-write only with VolumeDirty clear and a durable device
  (`blkdev_durable`: flush qualified or write-through); otherwise read-only
  with `ro_reason` `exfat_dirty`, `exfat_device_flush_unqualified` or
  `exfat_device_read_only`; a runtime volume error remounts read-only
  (`exfat_error`). VolumeDirty is set before the first change and cleared by
  `fs_ro_sync` and at unmount, as Linux does; Safely Remove syncs first.
- Kernel build: `src/kernel/fs/exfat/build.py` and one block in
  `scripts/build_kernel.py`; 13 objects with the kernel flags, no warnings,
  largest frame 748 bytes, one relocatable object whose only global symbol
  is `exfat_ops`; every undefined symbol is an existing kernel symbol
  (cache_*, kmalloc/kfree, pmm_*, fs_filetime_now, fs_service,
  path_validate_name, libgcc division helpers in `lib/divdi3.c`).
- Host tests `tests/host/fs/exfat/run.sh`: exfatprogs images (64 MiB to a
  sparse 64 GiB, five cluster/sector sizes including 4 KiB sectors and 16.7M
  clusters), Unicode names, up-case lookup, exfatlabel label, contiguous and
  FAT-chain files, a file above 4 GiB, rename/move, remove, attributes,
  times, free space, remount, dirty and no-flush read-only mounts, removal
  with pending changes, full disk; `fsck.exfat -n` clean after every write
  scenario. Details: `build/codex/usbstick-exfat-notes.md`.

## 8. Trial-machine checks (lead)

1. Boot with only the receiver; at the desktop insert a FAT32 stick into the
   free port: expect `[usb] roothub change ... port=2 ... connected=1`, then
   `port=2 ... event=connect`, enumeration, `[usb-storage] ready`, a letter
   in Computer and the AutoPlay prompt. If no `roothub change` appears, the
   port never saw the stick; if `roothub stall` appears, its fields name the
   blocking state.
2. Copy a file to the stick and back; compare.
3. Safely Remove (tray), then pull the stick; insert again; pull without
   Safely Remove (surprise): letter disappears, no error dialog loop.
4. Same with the 64 GB exFAT stick as shipped: letter, label, free space,
   copy each way; then `fsck.exfat -n` on another machine reports clean.
5. Boot with the stick inserted: mounted at boot as before.
6. Optional: a GPT-formatted stick and an NTFS stick.

## 9. Round 2 (lead decisions of 2026-11-22 04:38)

### 9.1 exFAT re-pinned to Linux v6.12.118 (decision 1)

- `third_party/linux-exfat` now holds the same 18 files at tag
  **v6.12.118**, the newest v6.12.y tag (`git ls-remote --tags
  https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git`,
  2026-11-22), fetched from git.kernel.org stable and compared byte for byte
  with two mirrors (raw.githubusercontent.com gregkh/linux re-checked for
  `inode.c`, `super.c`, `nls_base.c`); still unmodified (`modified_files`
  empty in `UPSTREAM.json`, `SHA256SUMS` regenerated). 41 stable commits
  touch these files since v6.12 (bitmap range validation, cluster-chain loop
  checks, the infinite loops of `exfat_readdir`, `__exfat_free_cluster` and
  `exfat_find_last_cluster`, out-of-bounds and uninitialised entry reads,
  the `delayed_free` double free, the damaged up-case table, zeroing of new
  buffers and of post-EOF data, rename/move ordering and checksums, the
  UTF-16/UTF-8 fixes of `nls_base.c`); the list is in the round-2 report.
- Shim changes needed by the new code (`src/kernel/fs/exfat/`):
  `folio_buffers()` (linux/pagemap.h) and the port's own buffer creation
  renamed `folio_create_buffers` (fs/buffer.c); `mpage_read_folio` falls
  back to a ported `block_read_full_folio` when `get_block` fails, as
  `do_mpage_readpage` does ("confused"), because 6.12.y's
  `exfat_get_block` returns `-EAGAIN` for a partially valid block of a folio
  without buffers ("exfat: fix random stack corruption after get_block");
  `enum fs_context_purpose`/`fc->purpose` (remount option inheritance);
  `iov_iter_alignment`, `IS_ALIGNED`, `i_blocksize` and
  `generic_write_sync` for the direct-write alignment check and the
  `generic_write_sync` call of `exfat_file_write_iter`.
- Evidence: `tests/host/fs/exfat/run.sh` exit 0 (all seven cases,
  `fsck.exfat -n` clean after every write scenario; the ValidDataLength
  checks of `small` read a partially valid block, which takes the new
  fallback); kernel-flag compile of the 13 objects, one global symbol
  `exfat_ops`, largest frame 748 bytes.

### 9.2 4 KiB logical blocks (decision 5, I1)

Linux v6.12 keeps 512-byte addressing (`sector_t`) and records the
device's logical block (`bdev_logical_block_size`); CiukiOS does the same:
`struct blkdev` gains `logical_block_size` (0 or 512 means 512;
`blkdev_logical_block_size()`), `sector_size` stays 512 and `capacity` stays
in 512-byte units. The USB driver emulates partial blocks (round-2 package
B). Above the driver:

- `partition.c`: MBR, EBR and GPT LBAs count logical blocks
  (block/partitions/msdos.c `msdos_partition`/`parse_extended` multiply by
  `queue_logical_block_size/512`; efi.c `read_lba`, `last_lba`, a header up
  to the logical block size, `put_partition(start * ssz, size * ssz)`); the
  returned extents are in 512-byte units. Sizes other than 512, 1024, 2048
  and 4096 (the ones sd accepts) are refused.
- `blkpart.c`: a partition view inherits its disk's logical block.
- FAT (`fat.c` `mount_volume`): BPB sectors of 512 to 4096 bytes
  (fs/fat/inode.c `fat_read_bpb`), refused below the device's logical block
  ("logical sector size too small for device" in Linux; diagnostic `BPB
  sector size below the device's logical block`); the BPB extents
  (reserved, FATs, root directory, data, sectors per cluster, FSInfo, backup
  boot sector) are scaled to 512-byte units once at mount, so the rest of
  fat.c is unchanged; clusters stay at most 64 KiB.
- exFAT (`exfat_glue.c`, `linux_port.c`): the device's logical block is the
  port's `bdev_logical_block_size`, so the unmodified `sb_min_blocksize` and
  `exfat_calibrate_blocksize` behave as in Linux; the glue names the refusal
  (`exfat_sector_below_device_block`) instead of the driver's -EIO.
- NTFS (`ntfs_fs.c`): the NTFS core works in the volume's own BPB sector
  (512 to 4096, its `mount_impl` limits); the adapter converts its sectors to
  512-byte units. As fs/ntfs3/super.c `ntfs_init_from_boot`, a sector size
  different from the device's block is accepted and a cluster smaller than
  the device's block is refused (`ntfs_cluster_below_device_block`).
- Evidence: `tests/host/fs/sector4k_run.sh` exit 0, 154 checks: GPT and MBR
  (with an extended partition) tables made by `sfdisk --sector-size 4096`;
  FAT32 and FAT16 with 4096-byte sectors (`mkfs.fat -S 4096`), exFAT with
  4096-byte sectors (`mkfs.exfat -s 4096`), NTFS with 4096-byte sectors
  (`mkntfs -s 4096`) mounted read-write on a 4 KiB-block device, read,
  written across partial blocks, then checked by `fsck.fat -n`, mtools,
  `fsck.exfat -n` and `ntfscat`; the same bytes scanned as a 512-byte device
  do not yield the extents; 512-byte FAT and exFAT and a 512-byte-cluster
  NTFS refused on the 4 KiB device; a 512-byte-sector NTFS with 4 KiB
  clusters accepted (Linux behaviour); 4 KiB-sector volumes also mount on a
  512-byte device.

### 9.3 A USB worker stuck in a wait is named (decision 6)

The hot-plug root cause stays open until the next trial; the round-1
records stay. Each controller's worker is now a task named after its PCI
function (`usb-00:1d.1`), keeps its phase (`idle`, `offline`, `step`,
`scan`, `enumerate`, `hub`, `devices`, `storage`, `reservation` with the
waiting caller), and the 250 ms poll timer (another thread) records
`[usb] worker stuck ... phase= phase_ms= wait_site= busy= busy_site= ...`
after 30 s in one non-idle phase (repeated every 120 s), as Linux v6.12
`kernel/hung_task.c` names a task blocked too long. `usb_worker_report()`
formats the non-idle workers in one bounded line without locks, allocation
or I/O, and `usb_init` registers it through the weak
`hangdiag_usb_reporter()`; the hook lives in fx-hangdiag2's `hangdiag.c`
(worktree `wt/hangdiag2`, not on this branch): the integration patch is in
the round-2 report. Contract: `docs/design/usb-contract.md` "Round 2".
Evidence: `tests/host/usb/workers_test.c` (in `tests/host/usb/run.sh`).

### 9.4 usb-storage: block zero, init functions, 4 KiB blocks, card readers (decisions 4, 5)

Sources (Linux v6.12 unless noted; file, function; blob ids in
`build/codex/usbstick-r2-B-notes.md`): `drivers/scsi/sd.c`
(`sd_revalidate_disk`, `sd_read_block_zero`, `sd_read_capacity`,
`sd_check_events`, `media_not_present`, `sd_setup_read_write_cmnd`),
`drivers/usb/storage/scsiglue.c` (`device_configure`: `read_before_ms = 1`,
in Linux since v6.8, commit 321da3dc1f3c "Access media prior to querying
device properties"), `drivers/usb/storage/initializers.c`, `option_ms.c`,
`sierra_ms.c` (6.12.118's "only a full transfer is valid"), `usb.c`
(`usb_stor_acquire_resources`), `drivers/scsi/scsi_lib.c`
(`scsi_io_completion_action`: a UNIT ATTENTION on a removable device sets
`changed` and refuses access), `block/disk-events.c` and systemd
`rules.d/60-block.rules` (in-kernel media polling enabled at 2000 ms).

- Bind order is now sd's: TEST UNIT READY / spin-up, READ CAPACITY, one READ
  of logical block 0 (result ignored), MODE SENSE, then the fx-17b
  SYNCHRONIZE CACHE probe (it ran before MODE SENSE). A normal bind is six
  commands; the asserted sequences were updated.
- The init functions of the 86 quirk entries (Huawei E220 66, eUSCSI 15,
  Option 3, Sierra 1, UCR-61S2B 1) run before GET MAX LUN with Linux's bytes;
  a Linux probe failure (a modem switched away from mass storage) leaves the
  interface unbound, not quarantined.
- Logical blocks of 512, 1024, 2048 and 4096 bytes (other sizes: capacity
  0, as sd); whole blocks go straight to the device, partial head/tail
  blocks through a 4 KiB bounce page, writes read-modify-write (no write
  after a failed read); the last-sector rule counts logical blocks.
- A reader with no medium binds online with capacity 0 and publishes an
  empty letter; the worker polls the medium every 2 s (1 s with a medium).
  A UNIT ATTENTION or MEDIUM NOT PRESENT on a published removable medium
  no longer quarantines: READ/WRITE are refused, a new media generation is
  assigned, `storage_removable_media_changed` is called with capacity 0 so
  the old volumes are retired while I/O is still refused (FastFAT
  `FatVerifyVcb`/`FatPerformVerify`: STATUS_VERIFY_REQUIRED until the
  verify), then the medium is revalidated in sd order and announced with
  its capacity. `usb_storage_media_poll` completes after the whole
  sequence; Safely Remove of an empty reader ejects it. Fixed media
  (RMB=0) keep the f1-74 behaviour.
- Evidence: `tests/host/usb/storage_run.sh` exit 0 (73 PASS: block-zero
  order, each init function's bytes, 4 KiB reads/writes with partial blocks
  and the last block, empty reader, card in/out/swap with the two-call order
  and the I/O fence asserted, media-poll timeout), `tests/host/usb/ehci_run.sh`
  exit 0 (17 PASS).

### 9.5 Quick removal and empty card-reader letters (decisions 3, 4)

Sources: Microsoft FastFAT (Windows-driver-samples `filesys/fastfat`, copies
and SHA-256 in `build/codex/usbstick-r2-D2-notes.md`): `FatInitializeVcb`
(hot-plug media without the user's "Better performance" override get
`VCB_STATE_FLAG_DEFERRED_FLUSH`), `FatSetDirtyBcb` (clean timer re-armed to
1.5 s with deferred flush, 8 s without), `FatCleanVolumeDpc` (2 s re-arm
while dirty data remains), `FatDeferredCleanVolume` (`FatMarkVolume
(VolumeClean)`); Windows 98 Resource Kit ch. 26 "Optimizing Removable Disk
Drive Performance" (write-behind on removable disks is an option); Linux
v6.12.118 `exfat_sync_fs` (VolumeDirty cleared after `sync_blockdev`) and
v6.12 `fs/ntfs3/super.c` `ntfs_sync_fs` (`NTFS_DIRTY_CLEAR`).

- `storage_quiet_service` (mount.c, in the storage writer loop; no new
  thread): a writable removable volume unchanged for `STORAGE_QUIET_MS`
  (1500 ms) is written back through the shared cache with the existing
  barriers and marked clean: FAT through `fat_removable_quiet_clean` (the
  clean-shutdown bits by `set_clean`; the next change marks the volume in
  use first), exFAT and NTFS through `fs_ro_sync` (exFAT VolumeDirty
  cleared by the port; NTFS by the new `ntfs_rw_sync_volume`, used for
  removable media only, so fixed NTFS disks keep the per-file sync without
  extra ordered MFT writes per flush). Busy or failed: retried after 2 s.
  Fixed disks are untouched.
- Card readers: an empty reader owns a letter (`VFS_SLOT_REMOVABLE`,
  `storage_volume.no_media`), access fails with ENXIO like an empty floppy
  drive, `/dev/media` reports it as USB without its removable bit, Files and
  the file dialogs show "Removable Disk (E:)" and "Please insert a disk into
  drive E:" with Retry, which calls `usb_storage_media_poll` through
  `MEDIA_FLOPPY_LOAD`; `storage_removable_media_changed` retires and mounts
  media on the same letter (new mount generation, so AutoPlay fires).
- Evidence: `tests/host/fs/removable_run.sh` exit 0 (new
  `removable_r2_test.c`: FAT32, exFAT and NTFS sticks pulled after the quiet
  period are clean for `fsck.fat -n`, the exFAT VolumeDirty byte and
  `ntfsinfo -f -m`, the data reads back; a pull inside the quiet period
  leaves the volume dirty; repeated writes postpone the clean; card in, out
  and swap on one letter); the storage block of
  `scripts/test/host_kernel_tests.sh` (namespace 2533 checks including the
  empty letter, Retry and the AutoPlay key; powercuts 5,599,963 checks);
  Files UI and dialog Places host tests with unchanged frame goldens.
- Discrepancy recorded for the lead: Microsoft Learn ("Windows default media
  removal policy", KB 4495263) states the default before Windows 10 1809 was
  "Better performance"; FastFAT's code applies the quick-removal behaviour
  to hot-plug media unless the user chose Better performance. The decision
  was implemented as written.

### 9.6 Directories of any size (decision 2)

Sources: Microsoft FastFAT `dirctrl.c` (enumeration resumes from a byte
offset, no entry count), Linux v6.12.118 `fs/exfat/dir.c` `exfat_iterate`
and v6.12 `fs/ntfs3/dir.c` `ntfs_readdir` (position cursors), Linux
`fs/isofs/dir.c`; details in `build/codex/usbstick-r2-C-notes.md`.

- Caps removed: fs_ro's 512 entries per directory view and 32 cached views
  per volume (the 33rd folder looked up on any CD, NTFS or exFAT volume
  failed with ENOSPC), the exFAT and NTFS adapters' 512-entry/32 KiB
  snapshots, and in the NTFS core (`ntfs_ro.c`) the 65,536-entry walk limit
  and the 4,096-index-block bitmap (now up to 32 pages taken on demand,
  1,048,576 index blocks). FAT, ISO 9660, `vfs.c` FindFirst, getdents and
  the DOS DTA had no cap (offset cursors).
- Views are records in 4 KiB pages with hash tables and a heap sort
  (O(n log n); the build was O(n^3)), bounded by a page budget (a quarter of
  free pages, at least 64, per view; the same for a driver snapshot);
  past it a listing fails with ENOMEM, never truncated. Least recently used
  views are released instead of failing. 10,000 typical camera names: 1.57
  MiB for the view plus 0.64 MiB of transient snapshot.
- NTFS core: an `$I30` bitmap initialized short of its data size (libntfs-3g
  does this on a 70,000-entry folder) is read as NTFS defines it (zero past
  the initialized size) and committed fully initialized when the writer
  rewrites it. A directory whose `$INDEX_ROOT` an attribute list moved to an
  extension record lists and reads, but the write engine (which edits the
  root in the base record only) refuses changes there with EOPNOTSUPP
  instead of a misleading ENOENT.
- Evidence: `tests/host/fs/exfat/run.sh` exit 0 (cases `views`: 100,000
  entries and 300 folders; `budget`: ENOMEM with every page returned;
  `bigdir`: 10,000 files written by the port, listed once with unique
  aliases, changes during enumeration, `fsck.exfat -n` clean, remount);
  `python3 -m unittest tests.host.test_ntfs_vfs tests.host.test_ntfs_ro`
  exit 0 (28 tests: the 2,048-entry fixture now lists fully; 10,000 files by
  libntfs-3g with 50 stored DOS names, read and written; 70,000 files with
  66-character names past both former NTFS limits, listed exactly once,
  writes in that folder refused with EOPNOTSUPP, elsewhere accepted,
  `ntfsfix -n` clean); the T23 latency model with 10,000 entries (longest
  gap 128 µs between service points).
- Not changed (decision for the lead): Files still caps a folder at 4,096
  entries (`FM_ENTRIES`, E2BIG) and the common file dialog at 512
  (`DU_FILE_ENTRIES`); `FM_ENTRIES` also sizes desktop icon arrays, folder
  poll slots, the undo limit and a stack array of the thumbnail decoder.

### 9.7 Trial-machine checks added by round 2 (lead)

7. Copy a file to a FAT32 stick, wait 2 s, pull it without Safely Remove;
   on another machine `fsck.fat -n` (or chkdsk) finds it clean. Same with
   the exFAT stick (`fsck.exfat -n`, and its VolumeDirty byte clear) and an
   NTFS stick (`ntfsinfo -m` shows no dirty flag).
8. A USB card reader without a card: its letter appears in Computer as
   "Removable Disk"; opening it asks "Please insert a disk into drive X:";
   insert a card and press Retry: the card mounts on the same letter and
   AutoPlay offers it; swap cards; remove the card; Safely Remove of the
   empty reader ejects it.
9. A folder with more than 512 files on the exFAT stick (a camera DCIM
   folder) lists completely through the VFS (Files shows up to 4,096).
10. If a 4 KiB-sector USB disk (some large USB HDD enclosures) is
    available: its exFAT or NTFS partition mounts and copies both ways.
11. If the hot-plug defect recurs: look for `[usb] worker stuck ... phase=`
    (and, with fx-hangdiag2 integrated, `[hangdiag] usb ...` in a lockup
    dump), besides `[usb] roothub change`/`roothub stall`.

### 9.8 Round-2 suites (host only; commands and exit codes in the round-2 report)

`tests/host/usb/run.sh` (162 PASS), `storage_run.sh` (76 PASS, including
the end-to-end test through the real mount.c), `ehci_run.sh` (17 PASS),
`tests/host/fs/exfat/run.sh`, `sector4k_run.sh` (154 checks),
`removable_run.sh` (272 + 406 checks), `tests.host.test_ntfs_vfs` and
`test_ntfs_ro` (28 tests), the desktop Files/Places tests,
`scripts/test/host_abi_tests.sh`, and the storage block of
`scripts/test/host_kernel_tests.sh` pass; `scripts/test/host_fs_tests.sh`
passes 85 of 89 groups: the three libdisk groups fail as on the base (round
1, "build_image.py drifted from the libdisk oracle") and `pwst` failed on a
test-stub link clash fixed and re-run afterwards. Test fixes of round 2:
`service_test.c` (new worker name), `files_test.c` (weak stub of
`storage_removable_empty_locked` for the harnesses that include media_dev.c
without mount.c). No QEMU or hardware evidence.

## 10. Round 3 (lead decisions of 2026-11-22 09:39)

### 10.1 The same medium after a UNIT ATTENTION is verified (decision 1)

Sources, read (copies under `build/codex/r2src/`, SHA-256 in
`build/codex/usbstick-r2-D2-notes.md`; class.c fetched 2026-11-22, SHA-256
`434e2d22...bfef86`): Windows-driver-samples
`storage/class/classpnp/src/class.c` `ClassInterpretSenseInfo` (for
`SCSI_SENSE_UNIT_ATTENTION` on `FILE_REMOVABLE_MEDIA` whose VPB is mounted:
`SET_FLAG(Fdo->Flags, DO_VERIFY_VOLUME)`, `STATUS_VERIFY_REQUIRED`, no
retry, whatever the ASC); `filesys/fastfat/verfysup.c` `FatPerformVerify`
(after the verify "the originating Irp is sent off to an Ex Worker
Thread"); `fsctrl.c` `FatVerifyVolume` (`IOCTL_DISK_CHECK_VERIFY` on
removable media, `IOCTL_DISK_GET_DRIVE_GEOMETRY` sector size, boot sector
serial and `RtlEqualMemory` of the unpacked BPB, then the label: FAT12/16
root region, FAT32 root chain through `FatVerifyLookupFatEntry`;
otherwise `STATUS_WRONG_VOLUME`) and `FatMountVolume`
(`FatLocateVolumeLabel` reads the label at mount); Microsoft exFAT
specification sections 3.1 and 7.3; Linux v6.12 `fs/ntfs3` (`NTFS_BOOT`,
`MFT_REC_VOL`, `ATTR_LABEL`).

Implementation (usb-contract.md "Round 3"): `media_attention`,
`media_verify` (keep-mode `revalidate`, capacity and block size compared),
`storage_removable_verify` (partition table and every published volume's
`struct storage_identity` re-read through a fence-passing probe), the
waiting request re-issued (`media_verify_wait`, up to 3 times); another
medium, a removal or a failed verify take the round-2 change path. The
identity reuses the boot sector the mount read (`fat_prepare_removable_boot`
or add_removable's classification read) and bounds the label search to 128
single-sector reads of the root directory.

Evidence (host):

- `storage_linux_test.c` `same_medium`: 28h under a READ without a worker
  (command order TUR/REQUEST SENSE, TUR, READ CAPACITY(10), block 0, MODE
  SENSE, SYNCHRONIZE CACHE, the verify's READs, TUR, READ); 29h under a VFS
  WRITE (the data reads back); the worker's 1 s poll verifies; with a worker
  task the request waits and is re-issued; media generation, mount
  generation and an open handle kept, `storage_removable_media_changed`
  never called; a label set by `fat_set_label` accepted; another label
  (reason=label) or serial (reason=boot) retired and remounted on the same
  letter; a medium gone during the verify retired to the empty letter.
- `storage_test.c` mode 9 (UNIT ATTENTION on RMB=1 media) now expects the
  verify, and a WRITE under 29h issued once afterwards; the card-reader
  tests expect a swap to another capacity to fail the verify
  (reason=capacity) and a refused retirement after a serial change.
- `usb_e2e_test.c` `verify_rofs` through the real mount.c, exFAT port and
  NTFS: exFAT 29h verified and kept with its mount and open handle; another
  exFAT label retired and remounted; an NTFS medium of the same size
  (mkntfs) remounted as NTFS; NTFS 28h verified by `$VOLUME_NAME` and kept.
- Bind budget: the F1-74 FAT32 publication reads 10 single sectors (9 in
  round 2; the extra one is the root directory's first sector, the label);
  the "every command takes 700 ms" bind (`bind_freeze_test` kind 5) stays
  under the 20 s deadline. A first version that re-read the boot sector
  took 21.1 s there and was replaced by the boot-sector reuse.

Deviations: FastFAT purges the volume's cache and re-verifies open files
(`FatVerifyFcb`); here the cache (this medium's blocks, generation
unchanged) and the handles are kept. A label beyond the root directory's
first 64 KiB is not compared (recorded unreadable on both sides).

### 10.2 An empty card reader in Safely Remove Hardware (decision 2)

Windows lists the device in Safely Remove Hardware: a USB card reader
appears there as "USB Mass Storage Device" whether or not a card is in it
(Sony support article 00027355, "It is normal for a USB device to show in
the Safely Remove Hardware utility as a USB Mass Storage Device"; Microsoft
KB 555665 names the same entry when it cannot be stopped). The kernel
already reports an empty reader at its letter as `CIUKI_MEDIA_USB` without
the `removable_mask` bit and with the reader's generation, and
`MEDIA_SAFE_REMOVE` of that generation ejects it (round 2).

- Desktop (`apps/desktop/shell.h` `desk_media_tray_mask`,
  `desk_media_empty_reader`): the removable-media tray icon, its popup rows,
  hit-testing, tooltip and the media notification's click use the tray
  mask (mounted media plus empty readers); an empty reader's row reads
  "Safely remove USB Mass Storage Device - F:" (Italian "Rimozione sicura di
  Periferica di archiviazione di massa USB - F:") and requests the removal
  of the reader's generation; a card inserted replaces it by the medium's
  row; once safely removed the reader leaves the tray.
- Evidence: `tests/host/desktop/test_network.py` (removable tray:
  `media_tray_test.c` empty-reader scenario), `test_media_notification.py`
  goldens unchanged, `python3 scripts/l10n.py check --domain desktop`.

### 10.3 FORMAT on 4 KiB-block disks (decision 3)

Details and sources in `docs/design/removable-format.md` ("fx-usbstick
round 3"): dosfstools 4.2 `mkfs.fat.c` (BPB sector = the device's logical
sector, every count in that sector), fatgen103 (signature stays at 510),
Microsoft KB 192322/140365 (FAT32 cluster by volume bytes). The FORMAT ABI
is unchanged. FORMAT supports FAT12/16/32 only (the ABI's families); no
exFAT formatter exists in the tree (decision listed in the report).

Evidence: `bash scripts/test/host_fs_tests.sh --format` exit 0:
`test_format.c` `sector4k` (blank 512 MiB disk to FAT32 with 4 KiB
clusters, FSInfo 1, backup 6, 32 reserved sectors; superfloppy to FAT12
quick with 32 KiB clusters and FAT16 full scan; MBR partition at block 256
to FAT16 with BPB_HiddSec 256 and the table unchanged; every FORMAT write a
whole 4 KiB block; remount), then `fsck.fat -n` clean on all three
(130784, 16363 and 16363 clusters) and mtools reads the files written
through the VFS. The 512-byte FORMAT cases are unchanged (100,337 checks).

### 10.4 Decisions 4 and 5

Decision 4 (quick-removal policy) needs no change. Decision 5 (Files and
file-dialog entry limits, NTFS index roots in extension records) is left to
its own lanes; nothing changed here.

### 10.5 Trial-machine checks added by round 3 (lead)

12. With a stick mounted and a file open in an application, cause a bus
    reset or UNIT ATTENTION without changing the medium (for example resume
    from standby, or a USB hub power glitch): the log shows
    `media_change ... verify=1`, `media_verified ... state=same`, the
    letter, its open file and the AutoPlay state stay (no new AutoPlay).
    Swapping a card in a reader still remounts (`state=changed`).
13. A card reader without a card: the tray's removable-media icon appears
    and lists "Safely remove USB Mass Storage Device - X:"; choosing it
    ejects the reader ("It is safe to unplug the USB device").
14. If a 4 KiB-sector USB disk is available: Format it FAT32 (Quick) from
    Computer or FORMAT X: /Q /FS:FAT32 YES; it mounts, copies both ways,
    and another machine's chkdsk/fsck.fat reports it clean with 4096-byte
    sectors.

### 10.6 Round-3 suites (host only; commands and exit codes in the round-3 report)

`tests/host/usb/storage_run.sh` (78 PASS, including `same_medium` and the
end-to-end `verify_rofs`), `run.sh` (162 PASS), `ehci_run.sh` (17 PASS),
`tests/host/fs/removable_run.sh`, `sector4k_run.sh` (154 checks),
`tests/host/fs/exfat/run.sh`, the storage and files blocks of
`scripts/test/host_kernel_tests.sh` (namespace 2533, storage 5896, log
recovery 12303 and power-cut 5,599,963 checks, 0 failures; files 32829
checks), `tests/host/irq_work_replay.py`, the desktop removable tray,
media notification goldens, AutoPlay, shell launcher, window model and
Files disk UI tests, and `scripts/l10n.py check` pass.
`scripts/test/host_fs_tests.sh` passes 85 of 89 groups (all groups touched
here, including `format` with the 4 KiB cases): the three libdisk groups
fail as on the base, and `cache-adaptive` missed its 1 ms CPU-time bound
on a host at load 11 and passed alone afterwards (longest step 8 us).
Test fixes: `storage_test.c` F1-74 budget 9 -> 10 single-sector reads
(the label read), `usb_test.c` stub of `storage_removable_verify`.
Pre-existing, unrelated: `tests.host.desktop.test_memory_footprint`
`test_no_allocation_after_first_frame` does not compile
(`shell_launch_test.c` includes `hang_close_test.h` unconditionally while
`areatest_shots_test.h`, which defines `shots_ask`, is excluded under
`DESK_FOOTPRINT_TEST`). No QEMU or hardware evidence.

## 11. Round 4 (lead decisions of 2026-11-22 13:02 and 13:40)

### 11.1 exFAT FORMAT (decision 2)

exfatprogs 1.4.5 (released 2026-11-18, the newest release; the archive
matched its published SHA-256, every file byte-identical to tag 1.4.5,
commit e48d5ef7) is vendored unmodified in `third_party/exfatprogs`:
mkfs.exfat (`mkfs/`) and the `libexfat.a` sources it links (`lib/`,
`include/`). The kernel compiles them as exfatprogs' Makefiles do, against
the freestanding C library of `src/kernel/fs/exfat/mkfs/libc/`, and links
them with the run-time `port.c` into one object exporting only the bridge
(`src/kernel/fs/exfat/exfat_mkfs_bridge.h`); FORMAT runs the program's own
`main()` as `mkfs.exfat -q -F -P none -i <serial> [-L <label>]` over the
volume. The run-time model of each C library, POSIX and Linux call and the
differences from a Linux process are in `third_party/exfatprogs/README.md`;
the format rules (offer, label, held boot sectors, remount, one at a time,
binding by boot sector) in `docs/design/removable-format.md`, section
"fx-usbstick round 4". Sources: Microsoft exFAT specification sections 3,
3.1.4, 3.1.11, 3.1.18, 7.3.3, 7.7.3 (Table 35); Microsoft KB 140365;
exfatprogs 1.4.5 `mkfs/mkfs.c`, `lib/libexfat.c`, NEWS.

- ABI: `CIUKI_FORMAT_EXFAT` 8 and `CIUKI_FORMAT_FS_EXFAT` 64 (abi.h,
  abi_layout rows, `docs/developer-api.md` regenerated); no syscall,
  message or devctl number added.
- `FORMAT drive: /FS:EXFAT` in the terminal (`apps/terminal/format.c`,
  Windows FORMAT's `/FS:` spelling, case-insensitive; refused where the
  kernel does not offer exFAT, for example A:).
- Files/My Computer Format dialog: a fourth choice "exFAT" after FAT12,
  FAT16 and FAT32 (enabled when offered, selected when proposed: blank
  media over 32 GiB and exFAT volumes), the exFAT label rule, the summary
  "Drive X:    exFAT" (Italian catalogue entries added).
- Kernel compile: `tests/host/fs/kernel_compile.py` builds the mkfs object
  with the exact kernel flags and checks its only globals are the bridge;
  no compiler run-time helper beyond lib/divdi3.c's.

Evidence (host):

- `tests/host/fs/exfat/run.sh mkfs-compare mkfs-partition mkfs-sector4k
  mkfs-large mkfs-label mkfs-errors mkfs-mount` (`test_mkfs.c`, ASan and
  UBSan): images of 8 MiB, 64 MiB, 300 MiB, 1 GiB, a 128 MiB partition at
  1 MiB, a 512 MiB volume with 4 KiB sectors and a 64 GiB volume are
  byte-identical to the host's mkfs.exfat (exfatprogs 1.4.3) on the same
  size and label once the serial (1.4.3 has no `-i`) and PercentInUse (FFh
  since 1.4.4) are normalized; a partition at sector 63 gets its FAT and
  heap aligned to 1 MiB of the disk and PartitionOffset 63; 128 KiB
  clusters at 64 GiB; UTF-8 labels ("Ciukiè €") read back by exfatlabel; a
  12-character or non-UTF-8 label and a 1 MiB volume refused without a
  write; a write error at each of the first 12 writes and a flush error end
  the run with that error; every allocation failing in turn gives ENOMEM;
  nothing leaked; a run inside a run is refused (EBUSY); a run after the
  failures is byte-identical again; the Linux exFAT port mounts the 64 GiB
  and 256 MiB results read-write and writes a file; `fsck.exfat -n` clean
  everywhere.
- `tests/host/fs/format_exfat_run.sh` (`test_format_exfat.c` through the
  production mount.c, vfs.c, fs_ro.c, partition code, both ports, 2268
  checks): a blank 64 MiB stick (exFAT offered, FAT32 proposed) formatted
  exFAT quick with the label "Ciuki Stick" and full without a label; the
  boot sectors stay zero on the device until the publication; the volume is
  mounted read-write through the exFAT driver, a file written, the stick
  removed and bound again; a FAT32 superfloppy to exFAT and back to FAT32;
  exFAT inside an MBR 0Ch partition (table byte-identical, PartitionOffset
  2048, bound again by its boot sector, FAT32 and exFAT offered); a stick
  made by Linux mkfs.exfat in a 0Ch partition binds as exFAT; a 64 GiB
  stick (exFAT proposed, 128 KiB clusters); a 4 KiB-sector disk (whole
  blocks only); twelve invalid labels and LOW_LEVEL refused without a
  write; a write error and a cancellation during mkfs.exfat leave both boot
  sectors zero and the medium unformatted; a second exFAT FORMAT during the
  first refused with EBUSY and its volume untouched; a cancelled surface
  read keeps the exFAT volume with its files. Afterwards `fsck.exfat -n`
  is clean and the labels right on every exFAT image, `fsck.fat -n` clean
  and mtools reads the FAT32 one, and the partition type is still 0Ch.
- `tests.host.desktop.test_terminal` `test_native_terminal`
  (`FORMAT E: /Q /fs:exfat /V:Stick YES`, refusals),
  `tests.host.desktop.test_deskui` `test_files_disk_ui`
  (`exfat_ui_scenario`); the dialog frame was reviewed.

### 11.2 Accepted verify deviations (decision 3)

Recorded in `docs/design/usb-contract.md` "Round 4": the cache and open
handles are kept after a verified UNIT ATTENTION; the label is compared
within the root directory's first 64 KiB.

### 11.3 A card out of a reader (decision 4)

`apps/desktop/shell.c` `desk_shell_media_update`: when a letter turns into
a reader's empty letter (`desk_media_empty_reader`) no device-disconnect
sound plays and no "Removed without safe removal" notification is posted;
a stick or disk pulled with its letter keeps both. Evidence:
`tests/host/desktop/media_tray_test.c` (round-4 assertions) through
`tests/host/desktop/test_network.py`.

### 11.4 Credits (decision 6)

`docs/credits.md` and `apps/desktop/credits.inc`: "Linux exFAT file system
driver" (Linux v6.12.118) and "Linux usb-storage unusual-device table"
(Linux v6.12) under System, "exfatprogs mkfs.exfat" (1.4.5) under Tools,
each with its NOTICE; `tests/host/test_credits.py` checks the three
versions against their UPSTREAM.json.

- `tests.host.test_credits` on this tree fails only on the four tracked
  directories the base 1149ca17b has without rows (`third_party/brotli`,
  `quickjs-ng`, `xf86-video-mach64-6.9.7`, `xf86-video-tdfx-1.5.0`);
  `wt/beta-img53L` adds those rows. A `git merge-file` of both credits
  files against 1149ca17b and `wt/beta-img53L` merges without conflict,
  and the suite passes on the merged text (9 tests).
- About dialog (`tests/host/desktop/test_about.py`): the three rows move
  11 Credits and Licences frames (scrolled end/PgDn and the 120/144 DPI
  views, English and Italian). With credits.inc of 1149ca17b all 73 frames
  equal their pins; the 11 changed frames were viewed (the lists end one
  or two rows later, shorter thumb) and re-pinned. `wt/beta-img53L` has
  re-pinned the same table for its own rows, so the merged tree needs one
  more re-pin with both sets of rows.

### 11.5 Trial-machine checks added by round 4 (lead)

15. A 64 GB stick: Computer > Format offers FAT32 and exFAT with exFAT
    selected; Quick format with a mixed-case label; the stick mounts as
    exFAT with that label, files copy both ways, and Windows or Linux
    (`fsck.exfat`) reads it clean.
16. `FORMAT E: /Q /FS:EXFAT /V:Test YES` on a FAT32 stick, then
    `FORMAT E: /Q /FS:FAT32 YES` back; both mount, the log shows
    `[format] ... fs=exfat ... result=0`.
17. Take the card out of a USB card reader without Safely Remove: no
    warning and no disconnect sound; pulling a stick without Safely Remove
    still warns.

### 11.6 Round-4 verification (host only)

Every command ran one at a time under `nice -n 19`. Exact commands and
exit codes are in the round-4 report (`build/codex/usbstick-report.md`).

- **Green:**
  - `tests/host/fs/exfat/run.sh`, `removable_run.sh`, `sector4k_run.sh`;
  - `tests/host/usb/storage_run.sh` (78), `run.sh` (162), `ehci_run.sh`
    (17); `tests/host/irq_work_replay.py`;
  - `scripts/test/host_fs_tests.sh --format`, including the exFAT FORMAT
    group;
  - the storage and files blocks of `scripts/test/host_kernel_tests.sh`
    (POWER CUT 5,599,963 checks, failures=0), and its `--abi` section
    (4803 checks);
  - `tests/host/fs/kernel_compile.py` (136 units);
  - the desktop suites `test_media_notification`, `test_autoplay`,
    `test_network`, `test_deskui` `test_files_disk_ui`, `test_terminal`
    `test_native_terminal` and `test_about` (re-pinned, 11.4);
  - `scripts/l10n.py check`.
- **Full `scripts/test/host_fs_tests.sh`:** 85 of 89 groups pass.
  - `libdisk`, `libdisk-link` and `native-disk` fail as in rounds 1-3.
  - `artifacts` failed only because the storage block's six test binaries
    (68 MB) were still in `build/host/fs`. Without them its exact check
    passes at 289,577,042 bytes (round 3: 288,777,426).
- `tests.host.test_credits` fails here only on the base's four missing
  rows, and passes on the merged credits text (11.4).
- No QEMU and no hardware evidence. The trial checks are in 11.5.

## 12. Round 5 (lead decisions of 2026-11-22 16:30)

### 12.1 Merge of `wt/beta-img53L` (decision 0)

The lead's `git merge --no-commit wt/beta-img53L` left two conflicts; both
were resolved in the worktree (not staged, not committed):

- `apps/terminal/po/it.po`: the HELP overview entry. `wt/beta-img53L` moved
  it and added the COMPACT line; round 4 changed its FORMAT line to
  `[/FS:fs]`. The resolution keeps theirs (position and COMPACT line) with
  the `[/FS:fs]` change in both msgid and msgstr, matching the merged
  `commands.c`. `msgfmt -c` and `scripts/l10n.py check` are clean. Two
  round-4 entries without their `#:` reference (one in this catalogue, one
  in `apps/files/po/it.po`) got it back.
- `tests/host/desktop/test_about.py`: both provenance comments kept, the
  pins re-taken on the merged tree. With `credits.inc` of 9ea419a95 (the
  fx-suitereds pin) all 73 frames of the merged tree equal the
  `wt/beta-img53L` pins, so the only changes are credits rows: the three
  round-4 rows and "Linux ntfs3 LZNT1 codec", which e75318e9d (fx-ntfswrite
  round 2) added after that pin without re-pinning. The 36 Credits and
  Licences frames changed (General and program About frames did not). They
  were viewed: the lists end later (exfatprogs in Tools), the thumb is
  shorter, at 120/144 DPI the second column moves right for the wider
  names. Re-pinned; `test_about` passes (9 tests), `test_credits` passes.

### 12.2 exFAT labels of 11 characters and disks over 2 TiB (decision 1)

Design and sources: `docs/design/removable-format.md`, section
"fx-usbstick round 5". `struct ciuki_media_format` is 104 bytes
(`long_label[44]` at 52, `total_sectors` at 96); size 52
(`CIUKI_MEDIA_FORMAT_V1_SIZE`) is still accepted and answered in its first
52 bytes; `CIUKI_FORMAT_LONG_LABEL` (flags 8) selects `long_label`. exFAT
labels are 11 UTF-16 units (33 UTF-8 bytes at most); exFAT is offered up to
256 TiB (KB 140365), alone above 2^32 sectors; LBAs and FORMAT progress are
64-bit. abi_layout rows: the two constants, the size 104, the two offsets;
`docs/developer-api.md` regenerated. No syscall, message or devctl number
added.

Evidence (host): `tests/host/fs/format_exfat_run.sh`
(`test_format_exfat.c`, 2352 checks): on a 64 MiB stick a 52-byte GET and
exFAT FORMAT leave bytes 52-103 untouched; 11-character labels in
`long_label` (CJK, 33 bytes; nine digits and U+1F436, 13 bytes;
"Ciuki Ñandú", 13 bytes) formatted, read back by the exFAT driver after a
new bind, answered whole in `long_label` and cut at a character boundary in
`label[]` (9, 9 and 11 bytes); 12-unit labels, a control character, a
long_label without NUL, LONG_LABEL in a 52-byte record and a 12-byte FAT
label refused without a write. A 3 TiB sparse disk (3*2^31 sectors):
EOPNOTSUPP for 52 bytes; 104 bytes give `sectors` FFFFFFFFh,
`total_sectors` 6442450944, exFAT alone offered and proposed; FAT32 refused;
exFAT FORMAT with 128 KiB clusters (SectorsPerClusterShift 8),
VolumeLength 6442450944 at offset 72, a file written, bound again and read;
a full FORMAT cancelled at its first surface-read report shows
`total` 6442450944 in `ciuki_media_format_status` and keeps the volume.
Then `fsck.exfat -n` is clean and `exfatlabel` (C.UTF-8) reads
"Ciuki Ñandú" and "Ciuki 3 TiB". Terminal (`terminal_native_test.c`): an
11-character accented `/V:` on a 3 TiB disk ("3298534883328 bytes exFAT"),
FORMAT without `/V:` keeps the volume's label, a 44-byte label refused.
Files (`disk_ui_scenario.h`): the same disk and label through the Format
dialog (FAT32 disabled, exFAT selected, 12 characters refused with "at
most 11 characters", the summary with the capacity and the whole label).

Two existing tests changed with it. `tests/host/fs/test_format.c` used
flags 8 as its unknown-flag refusal; 8 is now `CIUKI_FORMAT_LONG_LABEL`, so
the refusal uses 16 and the test adds LONG_LABEL in a 52-byte record and a
12-byte FAT long label (both EINVAL). `tests/host/desktop/
window_model_test.c` includes `disk_ui_scenario.h` and no longer compiled
since round 4 added `exfat_ui_scenario` there unused (`-Werror`); it now
runs that scenario as the "exfat media" row on every presenter.

### 12.3 No device sound for a card into a connected reader (decision 2)

`apps/desktop/shell.c` `desk_shell_media_update`; contract in
`docs/design/usb-contract.md` "Round 5". Evidence:
`tests/host/desktop/media_tray_test.c` through `test_network.py`: a card
into a connected reader plays no device-connect sound and still posts
"F: Media connected"; a newly attached stick plays it; an empty reader
attached and pulled plays both sounds with no note; a reader attached with
its card in plays the connect sound.

### 12.4 Trial-machine checks added by round 5 (lead)

18. Put a card into a USB card reader that is already connected: no
    device-connect sound, AutoPlay (or the "Media connected" note) appears;
    attach the reader itself: the device-connect sound plays.
19. Format an exFAT stick with an 11-character label with accents
    (Computer > Format, and `FORMAT E: /Q /FS:EXFAT "/V:..." YES`); the
    label reads back whole in Computer, `VOL E:` shows its first 11 bytes
    at a character boundary, and Windows or Linux show the whole label.
20. If a USB disk over 2 TiB is available: Format shows its whole capacity
    and offers exFAT only; quick format, copy a file, remove and re-insert.

### 12.5 Round-5 verification on the merged tree (host only)

Every command ran one at a time under `nice -n 19`. Exact commands and exit
codes are in the round-5 report (`build/codex/usbstick-report.md`).

- **Green:**
  - USB: `tests/host/usb/run.sh` (162 PASS), `storage_run.sh` (78),
    `ehci_run.sh` (17); `tests/host/irq_work_replay.py`.
  - Storage and exFAT: `tests/host/fs/exfat/run.sh`, `removable_run.sh`
    (406), `sector4k_run.sh` (154), `format_exfat_run.sh` (2352),
    `scripts/test/host_fs_tests.sh --format` (removable format 100339);
    `tests/host/fs/kernel_compile.py` (136 units).
  - ABI: `host_kernel_tests.sh --abi` (4831 checks, native -m32), devctl
    numbers distinct.
  - Desktop: `test_about` (9), `test_credits` (9), `test_network`
    (removable tray), `test_media_notification`, `test_autoplay`,
    `test_deskui` `test_files_disk_ui`, `test_window_model` (every row and
    6 randomized sequences on five presenters), `test_terminal`
    `test_native_terminal`.
  - l10n: `scripts/l10n.py check` (10242 strings, catalogs complete).
- **Inherited from MERGE_HEAD 87eba0964** (none in this lane's files):
  - l10n lint of `apps/desktop/desktop.c:3944` and
    `apps/libdeskui/dialog.c:564`, fixed by 08716d3a9 on `wt/beta-img53L`
    after the merge was started;
  - `test_accountsui_target`, which needs the SDK manifest inside the
    worktree;
  - the native-layout inventory, 571 unclassified and 65 stale hits (this
    lane's two hits classified);
  - `test_trident_blade.py`, `apps/control/app.c` calling `clock_gettime`
    without `_POSIX_C_SOURCE`;
  - `test_display_driver_names.py`, the "mesa-savage" name in
    `apps/desktop/anim3d_mesa.c`.
  - The last two stop `scripts/test/host_kernel_tests.sh` under `set -e`
    at its lines 191 and 204.
- **`scripts/test/host_kernel_tests.sh` end to end**, run as scratch
  copies without `-e` that log every failed command. It took three runs
  (the tool limit is 2 hours): lines 1-208, then 208-306, then 307-1371.
  - The storage block is green with round 4's counts: NAMESPACE 2533,
    STORAGE 5896, POWER CUT 5,599,963 checks, failures=0. The dosvm,
    audio, H57, joystick and dos-unified-file summaries report failed=0.
  - Besides the failures above, it failed in:
    - `test_control_ui.py`: 20 pinned frames of file dialogs that list the
      host's own `/`;
    - `test_control_taxonomy.py`: the search index is stale, with inputs
      equal to 87eba0964;
    - `test_smb.py` `test_vfs`: undefined `fm_internal_attributes`;
    - `run_dos_extenders.sh`: the Warcraft II demo stops at guest
      t=14130 ms and times out;
    - five tests that need the prepared SDK inside the worktree.
  - With the three kernel headers of 87eba0964 put back temporarily,
    `test_control_ui` gives byte-identical frames and the DOS run stops at
    the same point. None of these failures is in this lane's files.
- No QEMU and no hardware evidence; trial checks in 12.4.
