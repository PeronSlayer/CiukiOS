/* Shared sector cache. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_CACHE_H
#define CIUKI_CACHE_H
#include "blkdev.h"
#define CACHE_DEFAULT_BYTES (8u*1024u*1024u)
#define CACHE_DEVICES 32u
#define CACHE_DIRTY_AGE_MS 1000u
#define CACHE_ORDERED_BYTES (1024u*1024u)
/* Physical FAT write-behind stages. Ordinary cache users keep stage zero.
 * INIT prepares shared directory slots in DATA. PREPARED retains a prepare
 * record through LINK, deferring subsequent INIT changes to NAMES. */
enum cache_ordered_stage { CACHE_RETIRE=1, CACHE_DATA=2, CACHE_CHAIN=3, CACHE_LINK=4, CACHE_NAMES=5, CACHE_DIRECTORY=6, CACHE_RECLAIM=7, CACHE_HINT=8, CACHE_INIT=9, CACHE_PREPARED=10 };
#define CACHE_WRITEBACK_BLOCKS 64u
#define CACHE_CLEAN_WAIT_MS 20u
#define CACHE_FLOOR_BYTES (2u*1024u*1024u)
#define CACHE_CEILING_BYTES (32u*1024u*1024u)
#define CACHE_WINDOW_MS 100u
#define CACHE_STEP_PAGES 64u
#define CACHE_PREFETCH_MIN 16384u
#define CACHE_PREFETCH_MAX 65536u
/* fx-dosdisk: while a stream's queued read-ahead has not been issued, the
 * storage writer's wait is bounded by this retry, the writer's poll period
 * when the C4 read-ahead policy was qualified (f1-85, cache_writer_wait(c,10)
 * until fx-idle43). An idle cache keeps the housekeeping wait. */
#define CACHE_PREFETCH_RETRY_MS 10u
/* Sector index (fx-launch, T23 trial 2ca3b0b6): at least one bucket per two
 * slots the cache may hold, in whole pages of bucket heads. F1 hashed every
 * slot into 256 fixed buckets, sized for its 8 MiB cache (13,440 slots, about
 * 52 per chain); C4 (f1-85) lets the cache grow to 32 MiB with the same table,
 * and the trial kept 7,161 data pages (57,288 slots, about 224 per chain) for
 * its whole session, so every launch read walked about 600 descriptors per
 * missing sector (tests/host/fs/test_launch_replay.c). A cache whose slots fit
 * the inline table keeps it; a failed page allocation keeps the current table
 * (correct, only slower). */
#define CACHE_HASH_INLINE 256u
#define CACHE_HASH_DIR 256u
/* One open description, shared by dup/inheritance. All fields are protected
 * by its cache lock. No private file data or independently mapped frames. */
struct cache_stream {
    struct cache_stream *next;
    struct block_cache *cache;
    struct blkdev *dev;
    uint64_t last_offset, lba, useful, wasted, last_useful;
    uint64_t planned_end; /* file offset examined by the last read-ahead plan; advice only */
    uint32_t sequential, window_bytes, generation, media_generation;
    uint32_t pending, outstanding, resident;
};
/* f4-04 page layouts. One 4096-byte data page is two 2048-byte halves; each
 * half serves four 512-byte slots or one 2048-byte slot, chosen by the sector
 * size of the devices attached (a whole page is eight 512-byte slots or two
 * 2048-byte slots; mixed pages exist only when a pinned failed dirty block
 * prevents converting a whole page). Slot descriptors live outside the data
 * page, in descriptor pages charged to the same byte budget. */
#define CACHE_PAGE_SLOTS 8u
struct cache_block {
    struct cache_block *hash_next, *prev, *next;
    struct blkdev *dev;
    uint8_t *data;
    uint64_t lba;
    union { uint32_t since; int io_error; struct cache_stream *prefetch_owner; };
    uint32_t generation, prefetch_generation;
    uint16_t sector_size, capacity;
    /* fx-dosclose round 3: meta, the dirty image holds file-system metadata
     * (the writer said so, cache_write_metadata / cache_image.metadata);
     * lost, the disk sector is older than this clean image (a given-up
     * metadata write): the slot stays resident until unmount, a successful
     * rewrite or media loss (CACHE_LOST_RESIDENT). */
    bool dirty:1, busy:1, invalid:1, speculative:1, phased:1, prepared:1, pins:1, meta:1, lost:1;
    uint8_t waiters;
    uint8_t ordered_stage;
    uint16_t phase_pending, phase_used; /* pins above is an exclusive reservation */
    /* A phased block belongs to the frozen device batch; its ordinary group
     * slot then owns the bounded image chain. This preserves descriptor size. */
    union { uint64_t order; struct cache_block *phase; };
};
struct cache_page {
    uint8_t *data;          /* one fs_page_alloc() page, pure data */
    uint8_t layout[2];      /* per half: 0 = 4 x 512, 1 = 1 x 2048 */
    struct cache_block b[CACHE_PAGE_SLOTS];
};
struct cache_meta { struct cache_meta *next, *prev; unsigned count; struct cache_page pages[]; };
struct cache_lru { struct cache_block *oldest, *newest; };
/* fx-dosclose round 2 (Windows 98 model, docs/design/fat-metadata-write-
 * behind.md "Write faults after round 2"): where the file system records a
 * hard I/O error for ScanDisk. Clearing `clear` in the `bytes`-wide little-
 * endian field at `offset` of each sector (FAT[1] HrdErrBitMask in every FAT
 * copy, Microsoft FAT specification) marks the volume; the cache does it by a
 * read-modify-write of the disk sector that changes nothing else, then a
 * device flush, and patches every cached image of the sector the same way. */
#define CACHE_FAULT_COPIES 2u
struct cache_fault_mark {
    uint64_t lba[CACHE_FAULT_COPIES];
    unsigned copies;
    uint16_t offset;
    uint8_t bytes;
    uint32_t clear;
};
/* A failed sector is written at most this many times (the first failure
 * records the mark; the last one abandons the sector's pending image).
 * fx-dosclose round 3: Linux libata's error handler gives a device
 * ATA_EH_DEV_TRIES (3) recovery tries before it disables it
 * (drivers/ata/libata-eh.c ata_eh_recover / ata_eh_handle_dev_fail); the
 * cache gives a failing sector the same three tries (docs/design/fat-
 * metadata-write-behind.md "Round 3: retry policy and lost metadata"). */
#define CACHE_WRITE_ATTEMPTS 3u
/* fx-dosclose round 3: given-up metadata sectors that stay resident, in the
 * whole cache: at most this many slots, and never more than one slot in
 * eight (a resident 512-byte slot also keeps its 4 KiB data page from the
 * adaptive trim: at most 128 pages, 512 KiB, a quarter of the 2 MiB floor).
 * A loss beyond the bound would leave the session with a metadata sector
 * older than what it accepted: the volume's fault then becomes sticky (the
 * pre-round-2 revocation) instead. */
#define CACHE_LOST_RESIDENT 128u
struct cache_device {
    struct blkdev *dev; int error; uint32_t epoch;
    /* fx-dosclose round 2: write faults of a device whose file system
     * registered a mark are not sticky (error stays 0): the failed sectors
     * stay dirty and are retried; once the mark is durable (marked) a sector
     * still failing after CACHE_WRITE_ATTEMPTS is abandoned (lost). fault and
     * (fault_low, fault_high] record the abandoned writes for their owners:
     * a change accepted after fault_low and at most fault_high may be lost. */
    struct cache_fault_mark mark;
    bool recoverable, marked, isolate, retry_wait;
    uint8_t attempts;
    uint32_t faults, lost, retry_at;
    int fault;
    uint64_t fault_low, fault_high;
    /* fx-dosclose round 3: resident given-up metadata slots of this device;
     * overflow: a loss found the bound full and made the fault sticky. */
    uint32_t resident;
    bool overflow;
    uint32_t dirty_bytes, reserved_bytes, oldest;
    uint64_t frontier; /* numbered publication boundary, passed to f1-83 requests */
    uint64_t accepted, durable, buffered_completions, durable_completions;
    uint32_t generation;
    bool barrier_active, durability_lost, barrier_pending;
    /* fx-logonstall: the task (fs_task_token) running this device's
     * barrier while barrier_active; waiters name it (FS_DEPEND_CACHE). */
    uintptr_t barrier_owner;
    bool requested;
    uint32_t diagnostic_start, diagnostic_count;
    uint32_t ordered_bytes, ordered_since;
    uint64_t ordered_group;
    bool ordered_pending, ordered_tail;
    uint8_t ordered_drain;
    uint16_t ordered_used;
    uint32_t phase_bytes;
    uint64_t checkpoints;
};
/* Stack-owned transport reservation; owner waits for joined readers before
 * returning. Covers uncached sectors when a run exceeds the cache capacity. */
struct cache_fill {
    struct cache_fill *next; struct blkdev *dev; uint64_t lba;
    uint32_t count, generation, epoch; void *buffer; unsigned waiters; int error; bool complete;
    uint32_t done; /* fx-ataerr round 2: sectors completed before error (partial completion) */
    bool failfast; /* fx-ataerr round 2: a read-ahead fill (BLKDEV_FAILFAST, REQ_RAHEAD) */
};
struct block_cache {
    fs_lock lock, workspace_lock;
    struct fs_event changed;
    /* fx-23: the storage writer sleeps on its own event. It is kicked only
     * for explicit service, when write-back is requested or due now, or a stream queues read-ahead;
     * an ordinary fill, unpin, reservation release or completed write no
     * longer wakes the P_DEVICE writer for a full pass (T23 trial f441c5bd:
     * about 9,000 writer passes per second, 24-40 % CPU). Windows' lazy
     * writer likewise runs on a timer (once a second), not per cache event. */
    struct fs_event writer_kick;
    uint32_t writer_kicks; uint64_t background_fills;
    /* fx-t31-ui: one wake per writer wait. Set by the first kick after the
     * writer last began to wait, cleared under the cache lock when it next
     * waits; later kicks only count (T23 img31c 3ad8ec67: writer_busy
     * kicks=1558309 in 2 s, a 1788 ms storage-writer stretch). */
    bool writer_kick_pending;
    bool writer_requested; /* explicit service demand, retained until the next writer turn */
    /* fx-dosdisk: a stream holds queued read-ahead that no writer pass has
     * issued (cache_stream_queue sets it; cache_prefetch_tick republishes it
     * under the cache lock). Read without the lock by cache_writer_wait_ms;
     * a stale true costs one bounded writer pass, never a missed window. */
    bool prefetch_owed;
    uint32_t writer_wakes;
    struct cache_fill *fills;
    struct cache_page inline_page;  /* first page header: no descriptor page needed */
    struct cache_meta *meta;
    struct cache_lru lru[2];        /* [0] 512-byte slots, [1] 2048-byte slots; clean */
    /* fx-w32write: dirty slots leave the LRU for their class's dirty list
     * (oldest dirtied first), so write-back selection, the dirty-age scan and
     * the last-resort dirty victim walk dirty slots only, never every slot.
     * dirty_moves counts removals from a dirty list (a walk that crossed a
     * service point restarts); writeback_visits counts the descriptors those
     * walks visited. */
    struct cache_lru dirty_lru[2];
    uint32_t dirty_moves;
    uint64_t writeback_visits;
    struct cache_block *hash_inline[CACHE_HASH_INLINE];
    struct cache_block **hash_dir[CACHE_HASH_DIR]; /* bucket pages; none: hash_inline */
    uint32_t hash_mask, hash_pages;
    uint64_t lookups, lookup_probes; /* index walks, for the launch evidence */
    struct cache_device devices[CACHE_DEVICES];
    /* fx-dosclose round 2: file systems on this cache register their hard-
     * error mark (the storage service's cache; host fixtures opt in). */
    bool write_faults;
    uint32_t lost_resident; /* fx-dosclose round 3: slots with lost set */
    void *workspace[256];
    uint32_t workspace_pages, blocks;
    uint32_t data_pages, meta_pages, slots[2], device_epoch;
    uint64_t hits, misses, writes;
    uint64_t cache_sync_evictions, writer_waits, writer_wait_ms;
    uint32_t phase_bytes, phase_peak, dirty_peak;
    uint32_t dirty_budget, dirty_bytes, reserved_bytes, tick_flushed, max_flush_ms, max_writer_wait_ms;
    uint32_t report_time, writeback_pages;
    bool quiesce_debt; /* fx-quiesce: debt seen by cache_quiesce_check since its last publication */
    uint8_t *writeback_buffer;
    bool batch_busy, writer_online; /* online installed at boot/quiescence */
    /* f1-09: refresh frozen block-view scalars even on cache hits. Media
     * readiness may sleep; callers must not hold namespace ownership.
     * Neither callback may enter the cache. */
    void (*refresh)(void *, struct blkdev *);
    void *refresh_ctx;
    /* Hint-only validation: published scalars, no locks, refresh or I/O.
     * False means fall back to the ordinary filesystem resolution path. */
    bool (*lookup_current)(void *, struct blkdev *);
    uint32_t next_writeback;
    bool writeback_pending;
    bool workspace_in_use; /* reservation only; no mutex held across scan I/O */
    struct cache_stream *streams;
    struct cache_meta *reclaim_meta;
    struct cache_page *trim_page;
    struct cache_block *trim_prev;
    uint32_t trim_slot;
    uint32_t reclaim_index, floor_pages, ceiling_pages, window_time, useful_windows;
    uint32_t speculative_bytes, speculative_peak, demand_active;
    uint32_t growths, reclaims, reclaimed_pages, scanned_pages, slice_pages, slice_scanned, max_slice_us;
    uint32_t blocked_pinned, blocked_dirty, blocked_error;
    uint64_t demand_hits, demand_misses, window_hits, window_misses;
    uint64_t prefetch_useful, prefetch_wasted, prefetch_commands;
    bool adaptive, pressure;
};
/* Fixed allocation contract; optional adaptive service is configured later.
 * bytes includes metadata and scan workspace. One
 * instance is shared by ALL mounted devices. Destroy requires quiescence and
 * explicitly discards dirty data; normal callers barrier/unmount first. */
int cache_init(struct block_cache *, size_t bytes);
/* f4-04: make sure the page layout serves this device's sector size. A cache
 * starts with every page in the 512-byte layout; the first 2048-byte device
 * converts max(1, data_pages/8) pages (never more than the budget) to the
 * 2048-byte layout, writing back healthy dirty blocks and refusing to drop
 * a pinned failed dirty block. cache_read/write attach implicitly. */
int cache_attach(struct block_cache *, struct blkdev *);
struct cache_stats {
    uint32_t pages, data_pages, meta_pages, workspace_pages, writeback_pages, slots_512, slots_2048;
    uint64_t hits, misses, writes;
    uint32_t dirty_bytes, dirty_budget, throttle_bytes, tick_flushed, max_flush_ms, max_writer_wait_ms;
    uint64_t cache_sync_evictions, writer_waits, writer_wait_ms;
    uint32_t floor_pages, ceiling_pages, growths, reclaims, reclaimed_pages;
    uint32_t speculative_bytes, speculative_peak, slice_pages, slice_scanned, max_slice_us;
    uint32_t blocked_pinned, blocked_dirty, blocked_error;
    /* Whole data frames, counted once even when multiple blocked reasons
     * overlap. The fraction is unreclaimable_data / data_pages. */
    uint32_t pinned_data, dirty_data, error_data, unreclaimable_data;
    uint64_t prefetch_useful, prefetch_wasted, prefetch_commands;
    uint32_t hash_buckets, hash_pages;
    uint64_t lookups, lookup_probes;
};
void cache_stats(struct block_cache *, struct cache_stats *);
/* Index introspection for host evidence (cache lock held by the caller). */
uint32_t cache_hash_buckets(const struct block_cache *);
struct cache_block **cache_hash_bucket(struct block_cache *, uint32_t index);
void cache_destroy(struct block_cache *);
/* M1 inputs are pages of usable/free NORMAL RAM, not installed RAM. A zero
 * initial result means the floor cannot fit above the pressure reserve. */
uint32_t cache_initial_bytes(uint32_t usable, uint32_t free_pages, uint32_t high);
int cache_adaptive_enable(struct block_cache *, uint32_t usable);
/* Task context only; no transport or PMM lock held by the caller. */
void cache_adaptive_tick(struct block_cache *, uint32_t now, uint32_t free_pages, uint32_t high, bool pressure);
void cache_stream_begin(struct block_cache *, struct cache_stream *, struct blkdev *, uint64_t offset);
uint32_t cache_stream_end(struct cache_stream *, uint64_t offset, size_t done, bool success);
void cache_stream_queue(struct cache_stream *, uint64_t lba, uint32_t sectors);
void cache_stream_cancel(struct cache_stream *); /* seek/write: generation cancellation */
void cache_stream_close(struct cache_stream *); /* quiesces requests before freeing description */
bool cache_prefetch_tick(struct block_cache *); /* one bounded lowest-priority read */
int cache_read(struct block_cache *, struct blkdev *, uint64_t lba, void *sector);
/* Run read of 512-byte (FAT) or 2048-byte (ISO 9660) sectors, at most
 * BLKDEV_READ_BYTES. Shared cache hits (including dirty data) split physical
 * requests; no private cache. fx-ataerr round 2: after an error the sectors
 * read before the bad one stay cached (partial completion). */
int cache_read_run(struct block_cache *, struct blkdev *, uint64_t lba, uint32_t count, void *buffer);
/* Demand sector plus bounded metadata read-ahead. Hits allocate nothing;
 * temporary transport workspace is released before returning. fx-ataerr
 * round 2: the run is a failfast read-ahead (Linux REQ_RAHEAD); after a
 * device error the demanded sector is read alone, with retries. */
int cache_read_ahead(struct block_cache *, struct blkdev *, uint64_t, uint32_t, void *);
/* As above, with up to 'before' sectors preceding the demand LBA.
 * The forward count includes the demand. Both share one transfer cap. */
int cache_read_around(struct block_cache *, struct blkdev *, uint64_t lba,
                      uint32_t count, uint32_t before, void *sector);
int cache_write(struct block_cache *, struct blkdev *, uint64_t lba, const void *sector);
/* One bounded set per transaction. Reserve/release/wait are OUTSIDE the
 * logical publication guard. No nested reservations by the same caller.
 * Callers keep this object alive and unmoved until release. Snapshots are
 * optional sector-sized destinations, copied while pinning each slot. */
#define CACHE_RESERVE_MAX 16u
/* fill: the complete image of a sector the caller will overwrite and that
 * no reader can reach before publication (new or exclusively owned data).
 * A cold slot is then filled from it under the cache lock, never read. */
struct cache_reserve_sector { uint64_t lba; void *snapshot; const void *fill; };
struct cache_reservation {
    struct block_cache *cache;
    struct blkdev *dev;
    struct cache_block *blocks[CACHE_RESERVE_MAX];
    uint32_t generation, epoch, count, unassigned;
    uint64_t published, group, dependency;
    /* Caller-set before publish: a group of the same durable C2 group. It is
     * reused only while it is still the device's latest group, so sectors of
     * one group merge in write-back and no later group is overtaken. */
    uint64_t group_hint;
    /* fx-dosclose round 3, caller-set before publish: bit i, slot i holds
     * file-system metadata (kept resident if its write is given up). */
    uint32_t metadata;
    uint8_t ordered_stage;
    bool prepared;
    uint32_t filled; /* slots filled from a fill image: dropped if unpublished */
};
struct cache_image { unsigned slot; const void *data; };
int cache_reserve(struct block_cache *, struct blkdev *,
                  const struct cache_reserve_sector *, unsigned, struct cache_reservation *);
/* All-or-nothing, including failures. FIFO admission to the bookkeeping
 * mutex follows VFS -> cache order. EAGAIN means leave the guard before
 * cache_reservation_wait/retry; no credit/pin/barrier wait or transport.
 * dependency is an accepted frontier from this reservation's device epoch.
 * Success returns the new accepted frontier in reservation->published. */
int cache_publish(struct cache_reservation *, const struct cache_image *, unsigned, uint64_t dependency);
/* Reserve bounded cumulative phase images before publication, outside the guard.
 * Images consume existing cache slots and dirty credits, never extra RAM. */
int cache_reserve_ordered(struct block_cache *, struct blkdev *, const struct cache_reserve_sector *,
                          unsigned, struct cache_reservation *, enum cache_ordered_stage);
/* Read the pre-reclaim value of an entry bit range, including FAT12 splits. */
bool cache_reclaim_held(struct block_cache *, struct blkdev *, uint64_t, unsigned, unsigned);
uint32_t cache_pending_frees(struct block_cache *, struct blkdev *, uint64_t, uint32_t, unsigned);
int cache_reservation_wait(struct cache_reservation *);
int cache_peek(struct block_cache *, struct blkdev *, uint64_t lba, void *sector);
/* A private FAT relay only. On miss discard the relay, including any prefix. */
#define CACHE_PEEK_BYTES 4096u
int cache_peek_fat(struct block_cache *, struct blkdev *, uint64_t lba, uint64_t pos,
                   void *relay, unsigned bytes, unsigned *miss, struct cache_stream *, uint32_t *window);
void cache_release(struct cache_reservation *);
/* A barrier freezes this device's write admission while draining a captured
 * version. Reads and other devices continue. Later writers cannot extend it.
 * The returned record remains meaningful after removal; it is not a pin. */
struct cache_completion {
    uint64_t accepted, durable, group, buffered_completions, durable_completions;
    uint32_t generation, epoch;
    int error;
    bool incomplete;
    /* fx-dosclose round 2: recorded means this barrier's error is a write
     * fault the device survived (no sticky error, the mark is durable, the
     * captured frontier was finished with the failed sectors abandoned).
     * fault/fault_low/fault_high: the abandoned writes (see cache_device). */
    bool recorded;
    int fault;
    uint64_t fault_low, fault_high;
};
int cache_barrier_record(struct block_cache *, struct blkdev *, struct cache_completion *);
int cache_completion(struct block_cache *, struct blkdev *, struct cache_completion *);
/* Hint validation under namespace ownership: try the metadata lock once;
 * no lock polling, allocation, refresh, transport or durability wait. */
bool cache_lookup_version(struct block_cache *, struct blkdev *, uint64_t *accepted, uint32_t *epoch);
int cache_group_begin(struct block_cache *, struct blkdev *, uint64_t *group);
int cache_barrier(struct block_cache *, struct blkdev *);
int cache_write_ordered(struct block_cache *, struct blkdev *, uint64_t, const void *, enum cache_ordered_stage);
/* fx-dosclose round 3: cache_write (stage 0) or cache_write_ordered (stage)
 * of a file-system metadata sector: if its write is given up after a write
 * fault, the image stays resident (CACHE_LOST_RESIDENT). */
int cache_write_metadata(struct block_cache *, struct blkdev *, uint64_t, const void *, unsigned stage);
/* Check byte/budget/role-age boundaries. Wake the live worker, or use the
 * same finite durable drain (including its final flush) when none is online. */
int cache_ordered_tick(struct block_cache *, struct blkdev *);
/* No transport, no DMA-pin retirement. Cancel queues at the physical owner. */
void cache_media_lost(struct block_cache *, struct blkdev *);
int cache_writeback_tick(struct block_cache *, uint32_t now_ms);
bool cache_writeback_due(const struct block_cache *, uint32_t now_ms);
/* Writer event sleep (bounded safety poll), never a volume reservation.
 * Set writer_online only with a live service; standalone caches need none. */
void cache_writer_wait(struct block_cache *, uint32_t max_ms);
/* Housekeeping delay capped by dirty data, an explicit request (zero means
 * due) or read-ahead a stream still waits for (CACHE_PREFETCH_RETRY_MS). */
uint32_t cache_writer_wait_ms(const struct block_cache *, uint32_t now, uint32_t max_ms);
/* RAM/event notification only: latch explicit work and wake the writer.
 * Unlike ordinary dirty-block kicks, this survives publication before wait. */
void cache_writer_kick(struct block_cache *);
bool cache_writeback_report(struct block_cache *, uint32_t now_ms, struct cache_stats *);
/* fx-quiesce: write-behind debt is what the lazy writer still owes a device:
 * dirty data or metadata, phase images, a checkpoint in progress or owed, an
 * ordered tail or barrier flush. errors counts the devices that accepted
 * writes and hold a sticky error or lost durability (their debt cannot be
 * paid); accepted sums the sectors the attached devices accepted. */
struct cache_quiesce {
    bool debt_seen;      /* a check found debt since the last publication */
    unsigned errors;
    uint64_t accepted;
};
/* Under the cache lock. With debt, latch debt_seen and return 0. Without,
 * call publish(arg, state) under that same lock: every acceptance that
 * completed before the call has been written to its device (an ordered
 * checkpoint with its device flush), and one that begins after it finds
 * the record already published. A nonzero return means published and
 * clears debt_seen; it is returned. */
uint64_t cache_quiesce_check(struct block_cache *,
                             uint64_t (*publish)(void *, const struct cache_quiesce *), void *);
int cache_error(struct block_cache *, struct blkdev *);
/* fx-dosclose round 2: register (or with a null mark, withdraw) the device's
 * hard-error mark; only then are its write faults recoverable. */
int cache_fault_mark(struct block_cache *, struct blkdev *, const struct cache_fault_mark *);
struct cache_fault_state { uint32_t faults, lost, resident; int fault; bool recoverable, marked, retrying, overflow; };
int cache_fault_state(struct block_cache *, struct blkdev *, struct cache_fault_state *);
/* f9-02 lease preflight: dirty bytes currently held for one device view. */
uint32_t cache_dirty_bytes(struct block_cache *, struct blkdev *);
/* Invalidate only after durable unmount or externally established media loss.
 * forget_error is for a new media generation, never automatic error recovery. */
void cache_invalidate(struct block_cache *, struct blkdev *, bool forget_error);
/* Exclusive mount/checker scratch, from the same preallocated pool. */
int cache_workspace_begin(struct block_cache *, uint32_t bytes);
uint8_t *cache_workspace_byte(struct block_cache *, uint32_t offset);
void cache_workspace_end(struct block_cache *);
#endif
