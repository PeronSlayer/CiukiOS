# fx-usbstick — USB sticks on the trial machine: hot-plug, mass storage, exFAT (2026-11-22)

Directive: [fx-usbstick](../directives/fx-usbstick.md). Area method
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

Not ported (recorded): logical blocks other than 512 bytes (refused with a
record; CiukiOS block devices are 512-byte), card readers without a medium
(bind fails with `no_medium`; Linux keeps a zero-capacity disk, Windows 98
shows the letter), subdriver init functions of 86 table entries (mode
switches, eUSCSI; the entry still binds, the init is recorded), interface
overrides for non-08/06/50 descriptors (would need `usb_parse_config` to ask
the table), Linux's block-0 read before MODE SENSE. Details:
`build/codex/usbstick-storage-notes.md`.

## 7. exFAT port (Linux v6.12 fs/exfat)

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
