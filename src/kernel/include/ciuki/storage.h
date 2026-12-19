/* F1 mount orchestration, also compiled by the host integration suite.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_STORAGE_H
#define CIUKI_STORAGE_H
#include "blkpart.h"
#include "../../fs/vfs.h"
#include "../../fs/cdview.h"

#define STORAGE_DISKS 16u
#define STORAGE_NTFS 8u
/* fx-usbstick round 2 (lead decision 3): quick removal of removable media.
 * Microsoft FastFAT (Windows-driver-samples filesys/fastfat): a volume on
 * hot-plug media gets VCB_STATE_FLAG_DEFERRED_FLUSH (strucsup.c
 * FatInitializeVcb, unless the "Better performance" write-cache override);
 * every metadata change re-arms its clean-volume timer to 1.5 s (8 s
 * without the flag) at most once a second (cachesup.c FatSetDirtyBcb);
 * verfysup.c FatCleanVolumeDpc re-arms 2 s while dirty data remains, else
 * FatDeferredCleanVolume marks the volume clean (FatMarkVolume
 * VolumeClean). Here the storage writer's pass (at most 250 ms apart)
 * writes back a removable volume STORAGE_QUIET_MS after its last observed
 * change and marks it clean; a busy drive is retried STORAGE_QUIET_RETRY_MS
 * later. Fixed volumes are never touched. */
#define STORAGE_QUIET_MS 1500u
#define STORAGE_QUIET_RETRY_MS 2000u
/* fx-usbstick round 3: what identifies a removable volume on its medium, as
 * Microsoft FastFAT's FatVerifyVolume (fsctrl.c) decides after a UNIT
 * ATTENTION whether the volume is still in the drive: the boot sector's
 * geometry fields and volume serial number (FAT: the BPB FatVerifyVolume
 * compares with RtlEqualMemory, LargeSectors ignored when Sectors is set;
 * exFAT: Microsoft exFAT specification 3.1.5-3.1.16 VolumeLength through
 * FileSystemRevision and the three shift/count bytes, not VolumeFlags or
 * PercentInUse; NTFS: sector, cluster, size, MFT/MFT mirror LCN, record
 * sizes, 64-bit serial) and the volume label (FAT: the root directory's
 * volume-ID entry, FatSearchBufferForLabel; exFAT: the root directory's
 * Volume Label entry, specification 7.3; NTFS: $Volume's $VOLUME_NAME).
 * Taken through the cache when the volume is mounted, re-read from the
 * medium by storage_removable_verify. kind 0: none (never verified). */
#define STORAGE_IDENTITY_BOOT 48u
#define STORAGE_IDENTITY_LABEL 64u
enum { STORAGE_IDENTITY_NONE, STORAGE_IDENTITY_FAT, STORAGE_IDENTITY_EXFAT, STORAGE_IDENTITY_NTFS, STORAGE_IDENTITY_BLANK };
enum { STORAGE_LABEL_ABSENT, STORAGE_LABEL_PRESENT, STORAGE_LABEL_UNREADABLE };
struct storage_identity {
    uint8_t kind, label_state, label_len, boot_len;
    uint8_t boot[STORAGE_IDENTITY_BOOT];
    uint8_t label[STORAGE_IDENTITY_LABEL];
    char fat_label[12]; /* fat.volume_label when taken: a later LABEL is accepted */
};
struct ata_device;
struct optical_binding {
    struct ata_device *device;
    uint64_t next_poll;
    uint32_t attempted_generation, observed_generation;
    int result;
    /* fx-emptydrive: the letter this drive owns from its first service pass
     * (after the hard-disk volumes, before USB media), with or without a
     * disc; 0 until reserved. Namespace lock. */
    unsigned drive;
};
struct storage_volume {
    struct blkpart part;
    struct blkdev io;                 /* counted forwarding view, never a snapshot copy */
    struct fat_convert_view *conversion; /* Setup's validated read-only redo view */
    struct fat_volume fat;
    unsigned disk, partition, drive;
    int error;
    bool present, read_gate, removable, safely_removed;
    bool unformatted; /* retained raw media identity; no FAT namespace */
    bool formatting; /* namespace protected: retained raw-format owner, even while detached */
    uint32_t format_generation, format_state, format_phase, format_sequence;
    /* fx-usbstick round 5: 64-bit progress (an exFAT volume over 2 TiB counts
     * more than 2^32 sectors); atomic as lock cmpxchg8b on i686, which needs
     * the natural alignment (fat.h chain_stamp). Read under format_sequence. */
    _Alignas(8) uint64_t format_completed;
    _Alignas(8) uint64_t format_total;
    uint32_t format_error;
    bool write_requested; /* explicit activation authorizes deferred fixed-volume repair */
    /* fx-dosclose round 2: write faults/lost sectors of this volume's device
     * already logged by the storage writer (cache_fault_state counters). */
    uint32_t faults_logged, lost_logged;
    uint32_t write_generation; /* medium on which that authorization was granted */
    bool optical; /* f9-01: Setup C: over the boot CD's image view; disk = ATA slot */
    uint32_t read_sequence, write_sequence;
    uint32_t census_next_ms; /* fx-17b: next background free-count step */
    uint32_t census_yields;  /* fx-23: steps deferred for a waiting foreground caller */
    uint32_t scan_state, scan_percent, scan_started_ms, scan_elapsed_ms;
    int32_t scan_result; /* retained outcome of this mount's integrity gate */
    uint64_t reads, writes, flushes, refused, writes_before_gate;
    /* fx-usbstick: a removable exFAT or NTFS volume is mounted through fs_ro
     * in this storage_ntfs slot (vfs.ro_volumes[drive] == &rofs->ro, no FAT
     * namespace); present/removable/part identify it as for FAT. */
    struct storage_ntfs *rofs;
    /* fx-usbstick round 2: quick removal (STORAGE_QUIET_MS below), writer
     * state under the namespace lock. quiet_seen is the volume's change
     * signature at the last pass (FAT mutation and publication counters,
     * fs_ro mutation wrappers), quiet_due when the pending clean may run. */
    uint64_t quiet_seen;
    uint32_t quiet_due, quiet_cleans;
    int quiet_error;
    bool quiet_armed, quiet_pending;
    /* fx-usbstick round 2 (I2): a USB card reader owns this letter
     * (vfs.slot_type[drive] == VFS_SLOT_REMOVABLE, part.parent the reader)
     * and has no card: present stays false, the letter answers "not ready"
     * like an empty floppy drive (Windows 98 "removable drive, no media"). */
    bool no_media;
    /* fx-usbstick round 3: the mounted medium's identity (above), taken by
     * add_removable before publication; namespace lock. */
    struct storage_identity identity;
    /* fx-usbstick round 4: the MBR system ID of a removable partition (0 for
     * a GPT partition or a whole medium), set by add_removable: FORMAT keeps
     * the FAT family it names (the table is never rewritten). */
    uint8_t part_type;
    /* Selected crash probe only; notification after synchronous completion.
     * No callback in ordinary boot, no controller fault/recovery backdoor. */
    void (*trace)(struct storage_volume *, char action, uint64_t lba, int result);
};
/* f4-04: an NTFS partition (MBR type 07h) mounted read-only through fs_ro.
 * io is a counted forwarding view of the partition: reads go to the disk;
 * write and flush are refused here and counted, so writes/flushes stay zero
 * unless a driver bypasses the cache. The view is never durable. */
struct storage_ntfs {
    struct blkpart part;
    struct blkdev io;
    struct fs_ro_volume ro;
    unsigned disk, partition, drive;  /* drive: letter index of the last mount */
    int error;
    bool present;
    bool mounting; /* namespace protected; covers fs_ro_mount's unlocked I/O */
    bool writable_allowed; /* fx-bc-ntfsw: read-write NTFS allowed (not Setup mode) */
    bool removable;        /* fx-usbstick: removable medium (USB), owned by its storage_volume */
    const struct fs_ro_ops *ops; /* fx-usbstick: exfat_ops or ntfs_ops; NULL = ntfs_ops (fixed) */
    uint64_t reads, writes, flushes;
    /* fx-ntfsreparse: the mount manager's unique ID of an MBR volume (disk
     * signature, then the partition's byte offset, little-endian; winreg-kb
     * "Mounted devices"), published per letter for \??\Volume{GUID} links. */
    uint8_t unique_id[12], unique_id_length;
};
/* f9-02: raw whole-disk access and the destination lease (disklease.c,
 * cd-setup-plan.md 5.3). Protected by the VFS namespace lock. */
#define STORAGE_LEASE_PHASE 32u
#define STORAGE_LEASE_REASON 24u
struct storage_lease {
    bool recovery_pending; /* selected Setup disk: replay before its first raw write */
    bool partition_tool; /* constrained table editor, never Setup publish authority */
    /* Private proof of the empty FAT just durably initialized by this lease.
     * Consumed by selected-extent attachment, discarded on release/acquire. */
    bool formatted;
    uint32_t format_start;
    uint32_t format_sectors;
    uint32_t format_generation;
    uint32_t holder, state, generation; /* state: CIUKI_DISK_LEASE_* */
    uint32_t drive, reasons;            /* published letter index and its mount reasons */
    uint64_t reads, writes, flushes;    /* raw node sectors and flushes */
    uint32_t io_active;                 /* raw requests in flight (holder threads) */
    char phase[STORAGE_LEASE_PHASE], reason[STORAGE_LEASE_REASON];
};
struct storage_disk {
    struct blkdev *dev;                 /* the slot's ATA device, set by storage_add_disk */
    char model[41], serial[21], firmware[9];
    bool lba48;
    uint32_t controller, hardware, channel, unit, taskfile, control;
    bool install_refused;
    struct storage_lease lease;
};
/* Kernel-created snapshot of the ACTUAL issuer, never user request fields. */
struct storage_caller {
    uint32_t pid;
    bool setup_capability;
    bool administrator;
    bool system;
};
struct storage {
    struct block_cache cache;
    struct vfs vfs;
    struct storage_volume volumes[26];
    struct fs_ro_volume optical[STORAGE_DISKS];
    struct optical_binding optical_bindings[STORAGE_DISKS];
    struct optical_image *images[8]; /* on-demand, stable until storage_destroy */
    bool images_stopping;
    bool optical_service_running;
    uint32_t image_generation; /* monotonic across virtual slots and letter reuse */
    struct storage_ntfs ntfs[STORAGE_NTFS];
    int disk_errors[STORAGE_DISKS];
    bool disks[STORAGE_DISKS], ready, stopped;
    bool writer_running, writer_quiescing; /* protected by vfs namespace */
    bool bootlog_pending, pagefile_pending; /* one-time services awaiting writable C: */
    uint32_t shutdown_log_dirty; /* advisory log failures; applied under the final volume reservation */
    bool scandisk_skip; /* explicit Skip/autoscan=0, not a corruption override */
    unsigned next_drive;
    uint32_t sequence, writer_ticks;
    uint32_t hold_reported[26]; /* fx-23: hold start (+1) already named by storage_hold_watch */
    int writer_error;
    /* fx-quiesce: the last "[storage] writeback drained" record (its serial
     * ticket, time and count); final once Shut Down published its own. */
    uint64_t drained_ticket;
    uint32_t drained_ms, drained_seq;
    bool drained_final;
    /* f9-01 Setup mode (cd-setup-plan.md 3.2/3.3): every ATA volume stays
     * read-only; C: is the boot CD's image view, D: its ISO 9660 tree. */
    bool setup_mode;
    bool boot_identity;
    unsigned system_disk;
    uint32_t boot_signature, boot_volume_id, boot_partition_start, boot_partition_count;
    /* fx-quiesce2: a test-selector (probe) boot. Its writer starts when a
     * probe opens a write gate and keeps the probe contract of no disk sink
     * (black box, boot status, boot log) unless the probe opens one. */
    bool probe_boot;
    unsigned boot_cd_slot;
    struct cdview boot_cd;
    struct storage_disk raw[STORAGE_DISKS];
};
/* Namespace lock held (or quiescent host fixture). Fixed volumes retain
 * type NONE and no removable bit; their mount epoch still changes the
 * media snapshot so an open Computer view refreshes on attach/detach. */
static inline uint32_t storage_media_fixed_generation(const struct storage *s,unsigned d)
{
    if (!s || !s->ready || d<3 || d>=26) return 0;
    const struct storage_volume *v=&s->volumes[d];
    if (v->present && !v->removable && v->fat.mounted && s->vfs.volumes[d]==&v->fat &&
        v->part.parent && !v->part.parent->quarantined) return s->vfs.generation[d];
    for (unsigned i=0;i<STORAGE_NTFS;i++) {
        const struct storage_ntfs *n=&s->ntfs[i];
        if (n->present && !n->removable && n->drive==d && n->ro.mounted && s->vfs.ro_volumes[d]==&n->ro &&
            n->ro.dev && !n->ro.dev->quarantined) return s->vfs.generation[d];
    }
    return 0;
}
/* f9-01: what storage_init activates; pure, so the host suite checks it. */
struct storage_start_policy {
    bool writer, enable_write, bootlog, pagefile, optical_poller, disk0_system;
};
static inline struct storage_start_policy storage_start_policy(bool probe, bool setup)
{
    /* Probes start read-only and open gates themselves; Setup mode takes
     * the same read-only start (D2) and keeps the optical media poller. */
    bool normal = !probe && !setup;
    return (struct storage_start_policy){ .writer = normal, .enable_write = normal, .bootlog = normal,
        .pagefile = normal, .optical_poller = !probe, .disk0_system = !setup };
}
/* Setup mode: identify the boot CD on one optical device (session = last
 * session LBA) and bind C:/D:. Returns 2 (C:) or a negative FS_E*. */
int storage_setup_identify(struct storage *, unsigned slot, struct blkdev *optical, uint64_t session,
                           const char *options, size_t options_size, const struct cdview_identity *);
/* Setup mode after identification: ATA volumes take letters from E:. */
void storage_setup_finish(struct storage *);
bool storage_setup_media_ready(void);
/* Kernel Setup-mode steps of storage_init (core/setup_mode.c): whether
 * setup=1 selected Setup mode; find and bind the boot CD before the ATA
 * disks; log the per-disk write counters. */
bool storage_setup_requested(void);
void storage_setup_media(struct storage *, struct ata_device *devices[STORAGE_DISKS]);
void storage_setup_records(struct ata_device *devices[STORAGE_DISKS]);
int storage_setup(struct storage *, size_t cache_bytes);
void storage_scandisk_policy(struct storage *, uint32_t boot_flags, bool autoscan_disabled);
void storage_system_volume_settle(struct storage *, struct storage_volume *);
/* disk is the ATA slot, independent of BIOS numbering. The loader identity
 * selects the system disk; old handoffs retain slot 0. Other FAT volumes
 * start at D:. Setup mounts fixed disks as data volumes only. */
int storage_add_disk(struct storage *, unsigned disk, struct blkdev *);
/* Boot batch: all fixed disks in physical slot order, with first-primary,
 * logical and remaining-primary passes before removable/optical media. */
int storage_add_disks(struct storage *, struct blkdev *const [STORAGE_DISKS]);
/* USB records/views are retained for the boot. Letters are E: onward and
 * never reused. Dirty removable media stay read-only; no recovery writes. */
int storage_add_removable(struct storage *, struct blkdev *);
/* Whole floppy media only, with a native drive lease held through detach. */
int storage_add_blank_floppy(struct storage *, struct blkdev *, unsigned drive);
int storage_add_floppy(struct storage *, struct blkdev *, unsigned drive);
int storage_add_removable_bounded(struct storage *, struct blkdev *,
                                  bool (*cancel)(void *), void (*pause)(void *), void *);
int storage_remove_removable(struct storage *, struct blkdev *, bool surprise);
/* fx-usbstick round 2 (I2): the medium of a removable device changed (card
 * reader: card inserted, removed or swapped; the driver already revalidated
 * the device and set capacity and a new media_generation). Surprise-removes
 * the device's current volumes, keeps its drive letter, mounts the new medium
 * onto it when capacity > 0 (AutoPlay, /dev/media, Computer as for a stick
 * inserted now) and leaves an empty removable letter when capacity == 0
 * (Windows 98: "removable drive, no media"). Task context, no namespace or
 * storage lock held; cancel/pause as storage_add_removable_bounded. */
int storage_removable_media_changed(struct storage *, struct blkdev *,
                                    bool (*cancel)(void *), void (*pause)(void *), void *);
int storage_remove_removable_locked(struct storage *, struct blkdev *, bool surprise);
/* Namespace held: reserve all device volumes and refuse live handles/cwd
 * before any flush or detach. Reservation lasts through vfs_unlock. */
int storage_preflight_removable_locked(struct storage *, struct blkdev *);
/* Multi-device orderly removal: reserve the union first, preflight every
 * device, prepare every device, then commit every device. Retain the full
 * reservations through commit; preparation never withdraws a mount and
 * commit performs no fallible checks or FAT I/O (other filesystem
 * destructors retain their void cleanup semantics). Kernel-internal API. */
int storage_prepare_removable_locked(struct storage *, struct blkdev *);
void storage_commit_removable_locked(struct storage *, struct blkdev *);
/* fx-usbstick round 3: FastFAT FatVerifyVolume for a removable device whose
 * medium reported a UNIT ATTENTION while its I/O is fenced (the driver
 * refuses READ/WRITE until it decides). probe reads the device directly
 * (512-byte LBAs, the fence's own path); dev is the published device.
 * The partition table add_removable mounted from and every published
 * volume's identity are re-read from the medium and compared. 0: the same
 * medium (the volumes, their cache and handles stay); -STORAGE_WRONG_VOLUME
 * (FastFAT's STATUS_WRONG_VOLUME): another medium, or nothing to compare
 * (the caller retires and remounts); another
 * error: undecided (the caller treats it as a change). Task context, no
 * namespace or storage lock held; cancel/pause as
 * storage_add_removable_bounded. No media writes. */
#define STORAGE_WRONG_VOLUME FS_EXDEV
int storage_removable_verify(struct storage *, struct blkdev *dev, struct blkdev *probe,
                             bool (*cancel)(void *), void (*pause)(void *), void *);
/* fx-usbstick round 2 (I2): the card reader whose letter d is empty (no
 * card), or NULL. Namespace lock held; no I/O. usb_storage_eject uses it to
 * eject an empty reader (Safely Remove), media_dev for Retry. */
struct blkdev *storage_removable_empty_locked(struct storage *, unsigned drive);
/* fx-usbstick round 2: quick removal, one storage-writer pass (see
 * STORAGE_QUIET_MS): each writable removable volume unchanged for
 * STORAGE_QUIET_MS is written back through the shared cache with the
 * existing barriers and marked clean (FAT clean-shutdown bits, exFAT
 * VolumeDirty through fs_ro_sync). Never waits for a busy drive. Returns
 * the volumes whose clean is still pending. */
unsigned storage_quiet_service(struct storage *, uint32_t now_ms);
/* G29: query or exclusively reformat one mounted removable FAT volume.
 * Record is already copied, returns FS errors; physical generation required. */
struct ciuki_media_format;
struct ciuki_floppy_image;
typedef int (*storage_floppy_copy_fn)(void *, uint32_t offset, void *, uint32_t bytes, bool output);
int storage_floppy_copy(struct storage *, struct ciuki_floppy_image *, storage_floppy_copy_fn, void *, bool write);
int storage_format_removable(struct storage *, struct ciuki_media_format *, bool execute);
/* fx-sshchk: FORMAT's volume serial from the date and time (mount.c). */
uint32_t storage_format_serial(uint32_t previous);
struct ciuki_media_format_status;
int storage_format_status(struct storage *, struct ciuki_media_format_status *, bool cancel);
struct ciuki_disk_format;
/* Caller holds a partition-editor lease; exact unmounted extent only. */
int storage_format_partition(struct storage *, unsigned, const struct partition *, struct ciuki_disk_format *);
int storage_partition_info(struct storage *, unsigned, const struct partition *, struct ciuki_disk_format *);
struct ciuki_media_defrag;
int storage_defrag(struct storage *, struct ciuki_media_defrag *, bool step);
struct ciuki_media_convert;
int storage_convert(struct storage *, struct ciuki_media_convert *, bool execute);
int storage_add_ro(struct storage *, unsigned slot, struct blkdev *, uint64_t session);
int storage_add_ro_locked(struct storage *, unsigned slot, struct blkdev *, uint64_t session);
void storage_refresh_ro(struct storage *);
int optical_bind(struct storage *, unsigned slot, struct ata_device *);
/* fx-emptydrive: reserve letter d for a removable-media drive (VFS_SLOT_*)
 * whether or not a medium is mounted; namespace lock held. The floppy
 * platform reserves A:/B: for each drive the controller found. */
void storage_reserve_slot_locked(struct storage *, unsigned drive, unsigned type);
void storage_reserve_floppy(unsigned drive);
void optical_service(struct storage *, uint64_t now_ms);
void optical_start_service(struct storage *);
int optical_eject(struct storage *, unsigned drive, uint32_t generation);
int optical_eject_as(struct storage *, unsigned drive, uint32_t generation, const struct security_subject *);
/* NTFS slot lifecycle. Mount returns the drive letter index (>= 3) or a
 * negative FS_E*; the refusal reason is ntfs[slot].ro.diagnostic. Unmount
 * refuses (EBUSY) while files are open and issues no media write. */
int storage_ntfs_mount(struct storage *, unsigned slot);
int storage_ntfs_unmount(struct storage *, unsigned slot);
struct storage_volume *storage_volume(struct storage *, unsigned drive);
int storage_enable_write(struct storage *, unsigned drive);
/* G14 ScanDisk (fs/mount.c, kernel only): the check that ran at this start,
 * and an on-demand read-only check (*schedule: the fix needs the next start). */
struct ciuki_scandisk;
int storage_scandisk_report(unsigned drive, struct ciuki_scandisk *);
struct ciuki_scan_progress;
int storage_scan_progress(struct storage *, unsigned drive, struct ciuki_scan_progress *);
int storage_scandisk(unsigned drive, struct ciuki_scandisk *, bool *schedule);
/* fx-sshdisk: repair a data volume now, offline (namespace and drive lock
 * held). EBUSY: in use (schedule instead); EINVAL: the system volume. */
int storage_scandisk_offline_locked(struct storage *, unsigned drive, struct ciuki_scandisk *);
/* fx-17: after a removable device's volumes are published read-only, make
 * each writable one read-write (Windows 98 model, no ownership scan).
 * Returns the number of volumes made writable; records each outcome. */
int storage_activate_removable(struct storage *, struct blkdev *);
/* fx-17b: run due background free-count steps (storage writer). At most one
 * 128-sector step per volume per call, paced to a quarter of the device
 * time it used; returns the number of counts still running. */
unsigned storage_census_service(struct storage *, uint32_t now_ms);
/* Housekeeping may coalesce to 250 ms; a running census keeps its deadline.
 * cache_writer_wait separately shortens this for writeback and publisher kicks. */
uint32_t storage_writer_wait_ms(struct storage *, uint32_t now_ms);
void storage_boot_services_start(struct storage *, bool disk_log, bool paging);
void storage_boot_services_service(struct storage *); /* separate writer turn, never census I/O */
/* fx-23: name drive reservations held for 2 s or more, once per hold. */
unsigned storage_hold_watch(struct storage *, uint32_t now_ms);
/* T23 trial 2ca3b0b6: the boot log, the black box and the write-back all
 * leave through the storage writer, so a writer blocked behind C: left no
 * record. The cpustat task (no VFS) checks the writer's progress stamp:
 * a pass older than STORAGE_STALL_MS is reported, then every
 * STORAGE_STALL_REPEAT_MS while it lasts, with the C: owners it may be
 * waiting for, and the black box's own flusher is asked to write its raw
 * sectors. Diagnostic only: the poll waits for, takes and changes nothing. */
#define STORAGE_STALL_MS 5000u
#define STORAGE_STALL_REPEAT_MS 10000u
bool storage_stall_due(uint32_t now_ms, uint32_t beat_ms, uint32_t *reported_ms);
/* Two records (part 0: writer and namespace, part 1: drive C: and cache),
 * read without locks; returns the length or 0. */
int storage_stall_describe(const struct storage *, uint32_t now_ms, const char *stage, uint32_t age_ms,
                           unsigned passes, const char *writer_wait, unsigned part, char *line, size_t size);
unsigned storage_stall_poll(uint32_t now_ms); /* kernel cpustat task; 1 when reported */
/* Called by the storage writer at each stage ("start", "idle", ..., "stop"). */
void storage_writer_progress(struct storage *, const char *stage);
int storage_writeback(struct storage *, uint32_t now_ms);
int storage_shutdown(struct storage *); /* no clean mark following any error */
void storage_destroy(struct storage *); /* quiescent host tests / failed init only */
struct storage *storage_get(void);
/* Retained state only, no device access, allocation or storage lock. */
bool storage_readonly_info(unsigned drive, char *text, unsigned bytes);
void storage_init(void);
int storage_sync(void);
/* fx-reboot-busy: storage_sync with every wait bounded by what is left of a
 * power request's deadline (budget_ms from now). */
int storage_sync_within(uint32_t budget_ms);
/* storage_sync's G29d step: -FS_EBUSY (never waits) while a start-log flush
 * is in progress, otherwise writes the queued starts and returns 0. */
int storage_startup_log_shutdown(struct storage *);
/* Suspend flush: caller-scoped deadline in microseconds, propagated into
 * VFS/cache/controller waits. Keeps mounts and dirty flags for resume.
 * This synchronous worker entry retires in-flight references before return. */
int storage_sync_until(struct storage *, const struct vfs_request *);
/* Bounded, nonblocking system-volume adapter: absolute PIT milliseconds.
 * -EAGAIN while pending, -VFS_ETIMEOUT on expiry. Retains the worker/context
 * until transport cleanup completes; expiry never frees uncertain buffers. */
int storage_power_init(void);
int storage_sync_bounded(uint64_t deadline_ms);
/* T23 c42f556e: the longest a shutdown preflight waits for the namespace, the
 * writer, a drive reservation or the boot log's drive (ms); past it call 73
 * is refused with EBUSY before any change. Writable for host tests. */
extern uint32_t storage_shutdown_wait_ms;
/* fx-reboot-busy: the holder named by the last refused shutdown preflight
 * (system storage); false after a completed shutdown or before any
 * refusal. No lock, no device access. */
struct vfs_holder;
bool storage_last_holder(struct vfs_holder *out);
/* f0-49: bind the pager's backing file on a writable fixed FAT volume. */
struct pagefile;
int storage_pagefile_bind(struct storage *, unsigned drive, const char *path);
struct pagefile *storage_pagefile(void);

/* Raw nodes /dev/ata0..3 (disklease.c). Open returns EACCES for users on
 * the managed system disk and non-administrators on data disks. An open
 * grants no lease; every I/O checks the actual issuer and writes additionally
 * require its exclusive lease. Results are 0, a byte count or negative ABI
 * errno. No call takes a path: ordinary boots serve the device nodes only. */
int storage_disk_open(struct storage *, unsigned disk, const struct storage_caller *);
int storage_disk_open_locked(struct storage *, unsigned disk, const struct storage_caller *); /* namespace lock held */
int storage_disk_io(struct storage *, unsigned disk, const struct storage_caller *, bool write,
                    uint64_t offset, void *buffer, uint32_t bytes);
int storage_disk_flush(struct storage *, unsigned disk, const struct storage_caller *);
/* DISK_* requests on a record already copied into kernel memory. */
int storage_disk_control(struct storage *, unsigned disk, const struct storage_caller *,
                         uint32_t op, void *record, uint32_t size);
void storage_disk_exit(struct storage *, uint32_t pid);      /* process death: revoke */
bool storage_disk_write_denied(struct storage *, unsigned drive, uint32_t pid); /* namespace lock held */
uint64_t storage_disk_writes(struct storage *, unsigned disk); /* raw + volume sectors written */
/* mount.c helpers for disklease.c; namespace lock held, drive reserved. */
bool storage_volume_pagefile(const struct storage *, const struct fat_volume *);
int storage_publish_locked(struct storage *, unsigned disk, unsigned drive,
                           const struct partition *, uint32_t *reasons);
/* Starts the shared storage writer once (idempotent): f9-02 Setup
 * publication, disk leases, resize, and (fx-quiesce2) a write gate opened
 * on a boot that started read-only, as probe boots do. */
int storage_writer_start(struct storage *);
#ifdef FS_HOST
/* fx-quiesce2: host harnesses that model the writer define this; without
 * it storage_writer_start changes nothing (no task exists on the host). */
int storage_host_writer_create(struct storage *) __attribute__((weak));
#endif

/* Production probe helpers: no hardware or records in these decisions. */
bool storage_probe_readonly(const char *selector, unsigned length);
int storage_file_digest(struct vfs_table *, const char *, uint8_t digest[32], uint32_t *size);
int storage_write_workload(struct storage *, struct vfs_table *, bool *reboot);
int storage_cache_fault(struct block_cache *, struct blkdev *, void (*inject)(void *, bool), void *, bool flush);
#endif
