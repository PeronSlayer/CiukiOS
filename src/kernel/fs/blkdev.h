/* Frozen f1-01/ATA interface, v1. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_BLKDEV_H
#define CIUKI_BLKDEV_H
#include "fs_port.h"
#include <ciuki/ledger.h>
#include <ciuki/sync.h>
#define BLKDEV_SECTOR_SIZE 512u
#define BLKDEV_READ_BYTES 65536u
#define BLKDEV_READ_SECTORS (BLKDEV_READ_BYTES / BLKDEV_SECTOR_SIZE)
enum blkdev_cache_state { BLKDEV_CACHE_UNKNOWN, BLKDEV_CACHE_DISABLED, BLKDEV_CACHE_ENABLED };
struct blk_queue;
struct blkdev_stats {
    uint64_t dma, pio;
    uint32_t service[4], service_max_ms;
};
/* fx-dosvm-beta1: FAT sectors fat.c read through a logical provider, which
 * has no block cache in front of FAT; shared by the volume and its private
 * reader views. The device's fat_seq counts writes (fat.c's and the
 * provider's own, blkdev_fat_changed); a slot is valid only for the fat_seq
 * and media generation it was read under.
 * fx-fatwindow: the window is not part of the device (1,088 bytes in every
 * blkdev grew the kernel BSS by 173 KiB: system_storage, USB hosts[], ATA
 * channels[]). The owner of a logical mount attaches its own window for the
 * mount's lifetime and detaches it before the storage goes away; production
 * owner: struct dos_file_volume (open .. close/discard/abandon). Without a
 * window fat.c reads FAT through the provider, as before fx-dosvm-beta1. */
#define BLKDEV_FAT_WINDOW 2u
struct blkdev_fat_slot { uint32_t version, seq, generation; bool valid; uint64_t lba; uint8_t data[512]; };
struct blkdev_fat_window { uint32_t next, hits, reads; struct blkdev_fat_slot slot[BLKDEV_FAT_WINDOW]; };
struct blkdev {
    /* One sector, bounded polling, no locks/allocation/scheduler. Optional
     * emergency crash recorder only; failure is never retried. */
    int (*emergency_write)(struct blkdev *, uint64_t, const void *);
    /* Synchronous, complete request or negative FS_EIO / FS_EINVAL /
     * FS_EQUARANTINED. No retry after an issued error. count is in sectors.
     * flush != NULL certifies a qualified durability implementation; returning
     * success means all earlier writes reached stable media. fx-ataerr round
     * 2: a failed request_read/request_write may report its completed prefix
     * (blk_request_partial, below); the error still fails the request. */
    int (*read)(struct blkdev *dev, uint64_t lba, uint32_t count, void *buf);
    int (*write)(struct blkdev *dev, uint64_t lba, uint32_t count, const void *buf);
    int (*flush)(struct blkdev *dev);
    int (*media_check)(struct blkdev *dev); /* optional, sleepable readiness */
    uint64_t capacity;                 /* number of sectors, not last LBA */
    uint32_t sector_size;              /* FAT/partition: 512; ATAPI: 2048 */
    /* fx-usbstick r2 (I1): the medium's logical block size in bytes; 0 or 512
     * means 512. As Linux bdev_logical_block_size (include/linux/blkdev.h,
     * drivers/scsi/sd.c sd_read_capacity, v6.12): addressing (lba, count,
     * capacity) stays in 512-byte units like Linux's sector_t
     * (logical_to_sectors), but partition tables are read in logical blocks
     * (block/partitions/msdos.c, efi.c) and a file system whose own sector is
     * smaller than the logical block is refused (vfat, exfat, ntfs3). */
    uint32_t logical_block_size;
    uint32_t media_generation;         /* zero for fixed disks; never recycled */
    enum blkdev_cache_state write_cache_state;
    bool quarantined;
    bool identity_guard; /* Setup lease: re-read IDENTIFY before destructive I/O */
    /* A logical image provider already owns caching/coherence. FAT must not
     * retain duplicate data blocks in the outer physical-device cache. */
    bool logical;
    void *ctx;                        /* owned by the device implementation */
    /* Queue adapter. Existing callbacks remain synchronous; these lower
     * callbacks are called only by the controller's task-context executor. */
    struct blk_queue *queue;
    int (*request_read)(struct blkdev *, uint64_t, uint32_t, void *);
    int (*request_write)(struct blkdev *, uint64_t, uint32_t, const void *);
    int (*request_flush)(struct blkdev *);
    /* Offset-only views resolve before queue admission, preserving the
     * caller's priority/frontier and the parent controller's generation. */
    struct blkdev *request_parent;
    uint64_t request_offset;
    /* Diagnostic only. Controller executor serializes updates; queue reports
     * retain value snapshots, never pointers to removable devices. */
    struct blkdev_stats stats;
    unsigned stats_unit; /* ATA master/slave; other single-device queues use 0 */
    struct blkdev_fat_window *fat_window; /* not owned; see blkdev_fat_window_attach */
    uint32_t fat_seq;
};
static inline void blkdev_fat_changed(struct blkdev *d) { __atomic_add_fetch(&d->fat_seq,1,__ATOMIC_RELEASE); }
/* Before the mount that uses it: a stale pointer left by an earlier owner is
 * replaced, never followed. Detach only removes the caller's own window. */
static inline void blkdev_fat_window_attach(struct blkdev *d, struct blkdev_fat_window *w) {
    memset(w,0,sizeof(*w)); __atomic_store_n(&d->fat_window,w,__ATOMIC_RELEASE); blkdev_fat_changed(d);
}
static inline void blkdev_fat_window_detach(struct blkdev *d, struct blkdev_fat_window *w) {
    struct blkdev_fat_window *expected=w;
    (void)__atomic_compare_exchange_n(&d->fat_window,&expected,(struct blkdev_fat_window *)0,false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED);
}
/* fx-usbstick r2 (I1): the medium's logical block size in bytes (512 when
 * unset), Linux bdev_logical_block_size; a power of two from 512 to 4096
 * (Linux sd_read_capacity accepts 512, 1024, 2048 and 4096). */
static inline uint32_t blkdev_logical_block_size(const struct blkdev *d) {
    return d && d->logical_block_size > 512 ? d->logical_block_size : 512;
}
static inline int blkdev_range(struct blkdev *d, uint64_t lba, uint32_t n) {
    if (!d || (d->sector_size != 512 && d->sector_size != 2048) || !n || lba >= d->capacity || n > d->capacity-lba) return -FS_EINVAL;
    return d->quarantined ? -FS_EQUARANTINED : 0;
}
static inline bool blkdev_durable(struct blkdev *d) {
    return d && d->write && !d->quarantined &&
        (d->write_cache_state == BLKDEV_CACHE_DISABLED ||
         (d->write_cache_state == BLKDEV_CACHE_ENABLED && d->flush));
}
#define BLKREQ_CAPACITY 32u
#define BLKREQ_COMMAND_BYTES 65536u
#define BLKREQ_PROMOTE_MS 100u
#define BLKREQ_READER_MS 20u
#define BLKREQ_MIN_COMMAND_BYTES 4096u /* adaptive split floor: one page (T23 regression, 2026-10-20) */
#define BLKREQ_PAGES 17u
enum blk_operation { BLK_READ, BLK_WRITE, BLK_FLUSH };
enum blk_priority { BLK_DEMAND, BLK_SPECULATIVE, BLK_BACKGROUND, BLK_PRIORITIES };
enum blk_state { BLK_FREE, BLK_PREPARED, BLK_QUEUED, BLK_ISSUED, BLK_COMPLETED, BLK_CANCELLED };
/* The caller owns buffer storage until completion, including cancellation
 * after issue. Pins are owned by the executing DMA adapter until stop proof. */
struct blk_page { uint32_t physical, bytes; const struct mm_pin *pin; };
/* f0-49 pool reservation: count records stay available to this owner only.
 * Ordinary prepares leave every unused reserved record free. */
struct blk_reservation { unsigned count, used; bool live; };
struct blk_request {
    struct blk_request *next;
    struct blkdev *device;
    struct blk_queue *queue;
    void *buffer;
    uint64_t lba, frontier, order;
    uint32_t generation, length, bytes;
    uint32_t enqueued, started, completed, deadline, timeout, serviced;
    enum blk_operation operation;
    enum blk_priority priority;
    uintptr_t executor; /* pool lock: lower-layer synchronous adapter context */
    _Atomic(enum blk_state) state;
    int result;
    _Atomic(bool) cancel;
    const struct vfs_request *context;
    /* Pin owner identity is explicit; zero never authorizes merging. A DMA
     * adapter supplies its generation-safe token(s), never an unlocked PFN. */
    const struct mm_pin *pin_owner;
    struct blk_page pages[BLKREQ_PAGES];
    unsigned page_count;
    struct blk_reservation *reservation; /* returned at release */
    /* fx-ataerr round 2: a read-ahead request (Linux REQ_RAHEAD, block/blk-mq.c
     * blk_mq_bio_to_request sets REQ_FAILFAST_MASK): the lower layer never
     * retries it (drivers/scsi/scsi_error.c scsi_noretry_cmd). Set for every
     * BLK_SPECULATIVE read and by BLKDEV_FAILFAST. */
    bool failfast;
    struct fs_event event;
};
struct blk_queue_stats {
    uint32_t depth[BLK_PRIORITIES], oldest_ms, limit_bytes;
    uint64_t issued, merged, split, cancelled, timeouts, backpressure;
    struct blkdev_stats device[2];
    bool device_seen[2];
};
struct blk_queue {
    fs_lock lock;
    struct fs_event changed;
    struct blk_request *head, *active;
    struct blk_queue_stats stats;
    uint64_t sequence;
    unsigned requests; /* prepared through waiter release; queue lifetime pin */
    uint32_t last_record, max_bytes, limit_bytes;
    uint32_t floor_bytes; /* f1-96: adaptive split never goes below this */
    bool busy, stopped, record_dirty;
    /* fx-idlework: the counters of the last published record. A trickle of
     * completed requests (fewer than BLK_RECORD_BURST, nothing cancelled,
     * timed out or refused) waits for the BLK_RECORD_IDLE_MS heartbeat. */
    struct blk_queue_stats recorded;
    struct task *worker;
    struct ktimer report_timer;
    uint32_t report_generation;
    const char *name;
};
/* fx-idlework: the boot log's own publication (one aligned write and its
 * barrier, a few requests) marked the queue dirty, its 5 s record was a
 * protected line that started the next immediate log write, and an idle
 * system wrote the disk every 5-10 s for ever. Only queued work, a burst or
 * an abnormal counter keeps the 5 s cadence. */
#define BLK_RECORD_MS 5000u
#define BLK_RECORD_BURST 16u
#define BLK_RECORD_IDLE_MS 600000u
void blk_queue_init(struct blk_queue *, const char *name, uint32_t max_bytes);
/* f1-96: a controller whose single command cannot meet the reader budget
 * (a full-speed USB 64 KiB command takes about 65 ms) pins its admitted
 * command size: max is the hard split size, floor the adaptive minimum.
 * Both are clamped to [sector, BLKREQ_COMMAND_BYTES]; task context only. */
void blk_queue_set_limits(struct blk_queue *, uint32_t max_bytes, uint32_t floor_bytes);
int blk_queue_start(struct blk_queue *); /* resident controller queues only */
int blk_queue_destroy(struct blk_queue *); /* only after all completions */
struct blk_request *blk_request_prepare(struct blkdev *, enum blk_operation,
    uint64_t lba, uint32_t bytes, void *, enum blk_priority, uint64_t frontier,
    uint32_t deadline, uint32_t timeout);
/* Reserve/unreserve whole records (task context). unreserve refuses while
 * any reserved record is unreleased. prepare_reserved never blocks: it
 * returns NULL only when the owner's own records are all in use. */
int blk_request_reserve(struct blk_reservation *, unsigned count);
int blk_request_unreserve(struct blk_reservation *);
struct blk_request *blk_request_prepare_reserved(struct blk_reservation *, struct blkdev *,
    enum blk_operation, uint64_t lba, uint32_t bytes, void *, enum blk_priority,
    uint64_t frontier, uint32_t deadline, uint32_t timeout);
int blk_request_submit(struct blk_request *);
int blk_request_wait(struct blk_request *);
bool blk_request_cancel(struct blk_request *); /* issued writes may complete */
int blk_request_release(struct blk_request *);
#ifdef FS_HOST
/* Quiescent fixture boundary, no callers/workers; refuses unretired records.
 * Frees the host's resident pool and permits a later fixture to initialize it. */
int blk_request_pool_host_cleanup(void);
#endif
bool blk_queue_run_one(struct blk_queue *); /* task context, one command */
void blk_queue_cancel_device(struct blk_queue *, struct blkdev *);
void blk_queue_snapshot(struct blk_queue *, struct blk_queue_stats *);
void blk_queue_poll(struct blk_queue *);
int blkdev_request(struct blkdev *, enum blk_operation, uint64_t, uint32_t,
                   void *, enum blk_priority, uint64_t frontier);
/* fx-ataerr round 2: blkdev_request with flags and the completed prefix.
 * *done (sectors) is the whole count on success; after an error it is the
 * prefix that completed before it (split commands plus the failed
 * command's partial completion below), 0 for FLUSH. BLKDEV_FAILFAST marks a
 * read-ahead read (REQ_RAHEAD) whatever its priority. */
#define BLKDEV_FAILFAST 1u
int blkdev_request_ex(struct blkdev *, enum blk_operation, uint64_t, uint32_t, void *,
                      enum blk_priority, uint64_t frontier, unsigned flags, uint32_t *done);
int blkdev_read(struct blkdev *, uint64_t, uint32_t, void *);
int blkdev_write(struct blkdev *, uint64_t, uint32_t, const void *);
int blkdev_flush(struct blkdev *);
/* Queue-adapter polling seam; no register programming or retry changes. */
bool blk_request_interrupted(void) __attribute__((weak));
uint32_t blk_request_remaining_ms(void) __attribute__((weak));
/* fx-ataerr round 2, the lower layer's side of partial completion and
 * read-ahead, as Linux v6.12. A request_read/request_write callback that
 * fails after the first `sectors` of its command reached the medium
 * (write) or the caller's buffer (read) reports them before returning its
 * error: the good_bytes of drivers/scsi/sd.c sd_completed_bytes and
 * drivers/scsi/sr.c sr_done, which drivers/scsi/scsi_lib.c
 * scsi_io_completion completes (block/blk-mq.c blk_update_request) before
 * failing the rest. The request then keeps those sectors in r->bytes and
 * fails with the error; a merged request wholly inside them completes, as
 * a bio inside good_bytes does. A device that became quarantined or changed
 * medium meanwhile reports nothing (libata-scsi.c ata_gen_ata_sense: a
 * disabled device has no sense information, so no good bytes).
 * blk_request_failfast is true while the calling task executes a
 * read-ahead request. Both act on the innermost request the task is
 * executing; outside one, partial does nothing and failfast is false. */
void blk_request_partial(uint32_t sectors) __attribute__((weak));
bool blk_request_failfast(void) __attribute__((weak));
#endif
