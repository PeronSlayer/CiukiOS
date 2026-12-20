/* f0-49 dynamic backing file, page-out/page-in and idle prewrite (M4).
 * Numbers are CiukiOS policy (docs/design/boot-memory.md, "Backing store"),
 * not Windows 98 constants. Kernel-internal interface; no user ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PAGER_H
#define CIUKI_PAGER_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define PAGER_PAGE 4096u
#define PAGER_EXTENT_BYTES (16u << 20)                 /* initial size and growth step */
#define PAGER_EXTENT_SLOTS (PAGER_EXTENT_BYTES / PAGER_PAGE)
#define PAGER_MAX_EXTENTS 64u                          /* 1 GiB: bounded slot metadata */
#define PAGER_MIN_EXTENTS 1u                           /* configured minimum: 16 MiB */
#define PAGER_RESERVE_FLOOR (16ull << 20)              /* disk-free reserve floor */
#define PAGER_RESERVE_PERCENT 5u                       /* max(16 MiB, 5% of capacity) */
#define PAGER_SHRINK_IDLE_MS 30000u                    /* idle time before trailing shrink */
#define PAGER_RUNS 32u                                 /* contiguous LBA runs per extent */
#define PAGER_BATCH 8u                                 /* pages per page-out request */
#define PAGER_IN_REQUESTS 4u                           /* reserved demand page-in records */
#define PAGER_OUT_REQUESTS 1u                          /* reserved page-out record */
#define PAGER_PREWRITE_QUEUE 8u                        /* speculative queue entries */
#define PAGER_GROW_STEP (1u << 20)                     /* bytes per volume reservation (cache-accepted) */
#define PAGER_SHRINK_STEP (1u << 20)                   /* trailing bytes released per reservation */
#define PAGER_MAP_STEP 256u                            /* clusters mapped per reservation */
#define PAGER_COMMIT_WAIT_MS 10000u                    /* growth wait for a commit */
/* fx-pagergrow: grow ahead of demand while the commit headroom is below
 * max(PAGER_AHEAD_EXTENTS extents, limit / PAGER_AHEAD_FRACTION): NT grows a
 * system-managed page file once the commit charge reaches 90 percent of the
 * commit limit. Shrink keeps one more extent than that (hysteresis). */
#define PAGER_AHEAD_EXTENTS 2u                         /* 32 MiB floor of the low-water mark */
#define PAGER_AHEAD_FRACTION 10u                       /* a tenth of the commit limit */
/* fx-hlperf3: one growth adds as many extents as the waiting commit, the
 * low-water mark and the commit made during the last PAGER_RATE_WINDOW_MS
 * need (the step follows the commit rate: the next window is assumed to
 * commit as much again), behind one durability barrier (backend reserve).
 * Beyond a waiter's own extents a growth adds at most PAGER_GROW_MAX_EXTENTS,
 * and every growth reserves at most that many at once (review r1: a
 * waiter's larger growth takes one barrier per chunk, and a quiesce is seen
 * between chunks). Why 7: one extent's FAT update with 4 KiB clusters is
 * 32-33 sectors in each of two FATs, and each sector is held in eight
 * ordered phases (CACHE_HINT), 256-264 KiB of the cache's ordered write
 * limit, which is twice its dirty budget (an eighth of the cache, at most
 * 1 MiB: fs/cache.c). Seven extents (1.75-1.85 MiB) fit that limit, so the
 * reservation's one barrier drains them, only when all of these hold: the
 * dirty budget is at its 1 MiB cap (a cache of 8 MiB or more: it starts at
 * 8 MiB and adapts between 2 and 32 MiB, fs/cache.h), the clusters are 4 KiB
 * or larger (smaller ones multiply the FAT sectors per extent) and the cache
 * holds no other dirty, phased or reserved data. Otherwise the cache drains
 * at its limit during the reservation: more flushes, the same order and
 * durability (the barrier still precedes every map). Measured (tests/host/fs/test_pagergrow.c):
 * 16 MiB cache, 3 flushes for 7 extents (one extent: 3); 2 MiB cache, 12
 * flushes for 7 in one reservation, 21 in reservations of 2 (the cap that
 * cache's live budget gives) and 21 in seven one-extent growths, so the cap
 * stays a constant rather than following the live budget. Windows 98's swap
 * file "can shrink or grow based on the operations performed on the system"
 * with no documented step (Resource Kit ch. 26). */
#define PAGER_GROW_MAX_EXTENTS 7u                      /* 112 MiB beyond a waiter's own need; per reservation */
#define PAGER_RATE_WINDOW_MS 4000u                     /* commit rise measured over this window */
#define PAGER_RATE_SAMPLE_MS 250u                      /* commit charge samples, manager context */
#define PAGER_RATE_SAMPLES 20u                         /* > window / interval (16): late samples still cover it */
#define PAGER_WAIT_RECORD_MS 20u                       /* commit waits at least this long are logged */
#define PAGER_SPACE_SAMPLE_MS 10000u                   /* disk free sample for growable commit */
#define PAGER_SPACE_RETRY_MS 1000u                     /* same, while the free count is not final */
#define PAGER_PREWRITE_GAP_MS 50u                      /* between idle prewrite slices */
#define PAGER_DEMAND_QUIET_MS 100u                     /* no prewrite after demand I/O */

/* Errors are negative and numerically equal to the POSIX/FS codes. */
#define PAGER_EIO 5
#define PAGER_EAGAIN 11
#define PAGER_ENOMEM 12
#define PAGER_EBUSY 16
#define PAGER_ENOSPC 28
#define PAGER_EROFS 30
#define PAGER_EDEADLK 35
#define PAGER_ECANCELED 125

/* Lock/resource order, outermost first. A task may acquire a level only
 * while every level it holds is lower. Trylock-style probes create no
 * wait-for edge and are exempt. Violations are recorded and refused. */
enum pager_order {
    PAGER_ORDER_ASPACE = 1, /* address-space range/mutation pins */
    PAGER_ORDER_MANAGER,    /* extent growth/shrink; VFS namespace->volume->cache->device below */
    PAGER_ORDER_OBJECT,     /* memory-object busy: fault, page-in, alias transaction */
    PAGER_ORDER_ALLOC,      /* reclaimable frame allocation, may wait for reclaim */
    PAGER_ORDER_PAGEOUT,    /* pager worker page-out or prewrite operation */
    PAGER_ORDER_SLOTS,      /* slot map: cooperative-atomic, no sleep or allocation */
    PAGER_ORDER_IO,         /* reserved request submit/wait on the controller queue */
    PAGER_ORDER_LEVELS
};

enum pager_class { PAGER_DEMAND, PAGER_MANDATORY, PAGER_PREWRITE };
/* count slots starting at extent slot first are contiguous from lba. */
struct pager_run { uint32_t first, count; uint64_t lba; };
struct pager_map { uint32_t runs; struct pager_run run[PAGER_RUNS]; };
struct pager_io {
    void *buffer;
    uint64_t lba;
    uint32_t bytes;
    enum pager_class cls;
    bool write;
    void *token; /* backend request; caller storage, valid submit..wait */
};
/* Storage adapter. open/grow/shrink/reattach run only on the sleepable
 * manager (PAGER_ORDER_MANAGER); submit/wait/cancel use reserved records
 * only and never allocate, evict cache, take the VFS namespace or FAT locks.
 * submit returns -PAGER_EAGAIN when the reservation is momentarily
 * exhausted. grow ensures extent exists (allocated and flushed) and maps
 * it; for an existing extent it only maps. fx-hlperf3: reserve makes the
 * file hold `extents` extents (clamped to the configured maximum), all of
 * them durable behind one barrier, and maps nothing; grow then only maps
 * each of them. A failed reserve or grow may leave part of the reservation
 * in the file (never mapped before it is durable: a later grow takes the
 * barrier first); review r1: an active store then calls shrink with its
 * published extents, which must release that tail and leave published
 * extents alone (a no-op when the file holds no more). NULL: one extent per
 * growth, each with its own barrier. */
struct pager_backend {
    int (*open)(void *ctx, uint32_t *existing_extents);
    int (*grow)(void *ctx, uint32_t extent, struct pager_map *out);
    int (*reserve)(void *ctx, uint32_t extents);
    int (*shrink)(void *ctx, uint32_t extents);
    int (*space)(void *ctx, uint64_t *free_bytes, uint64_t *capacity_bytes);
    uint32_t (*allocation_unit)(void *ctx); /* disk clusters; NULL means page granularity */
    /* fx-commitwait round 2: space() answered the volume's final free count,
     * not an upper bound while the filesystem still counts its free clusters
     * (FAT after mount). NULL means always exact. */
    bool (*space_exact)(void *ctx);
    int (*submit)(void *ctx, struct pager_io *);
    int (*wait)(void *ctx, struct pager_io *);
    bool (*cancel)(void *ctx, struct pager_io *);
    bool (*idle)(void *ctx);     /* filesystem write queues idle */
    bool (*writable)(void *ctx); /* volume still writable and present */
    void (*close)(void *ctx);
    /* Shutdown/resume of the volume dependency (quiesce keeps reads). */
    int (*detach)(void *ctx);
    int (*reattach)(void *ctx);
};
enum pager_state { PAGER_OFF, PAGER_ACTIVE, PAGER_QUIESCED, PAGER_FAILED };
struct pager_stats {
    uint32_t state, extents, capacity, free, reserved, used, bad, inflight, generation;
    uint32_t order_violations, max_out_us, max_in_us, max_slice_us, max_atomic_us;
    uint64_t pageouts, pageins, prewrites, clean_discards, redirtied, deferred, cancelled;
    uint64_t write_errors, read_errors, grows, grow_failures, shrinks, shrink_failures;
    uint64_t out_us, in_us, commit_waits, commit_growths;
    uint64_t anticipations; /* fx-commitwait: manager wakes by pager_anticipate */
    /* fx-pagergrow: growths ahead of demand (headroom below the low-water
     * mark, no waiter), the slowest growth and the last one (ms, whole
     * backend grow: reservation, durability barrier, map), the longest
     * commit wait (ms) and the commit waits that found their pages without
     * a growth of their own. */
    uint64_t ahead_grows;
    uint32_t max_grow_ms, last_grow_ms, max_wait_ms;
    uint64_t waits_unneeded;
    /* fx-hlperf3: extents all growths added (grows counts the growths,
     * one barrier each) and the extents of the last one. */
    uint64_t grown_extents;
    uint32_t last_grow_extents;
    int sticky;
    bool grow_blocked;
};

/* Activation from the storage adapter; the manager then opens the store.
 * Existing extents (a file kept across boots) are published empty: swap
 * contents are never trusted across a reboot. */
int pager_attach(const struct pager_backend *, void *ctx) __attribute__((weak));
void pager_init(void) __attribute__((weak));
/* Release boot metadata work after the desktop's first complete frame (or
 * console fallback). Before this, admission is RAM-only and never waits. */
void pager_bootstrap_complete(void) __attribute__((weak));
void pager_poll(uint64_t now_ms) __attribute__((weak));
void pager_snapshot(struct pager_stats *);

/* Slots (task context, never sleeps/allocates). Handles are 1-based. */
bool pager_slot_readable(uint32_t slot) __attribute__((weak));
bool pager_slot_commit(uint32_t slot) __attribute__((weak)); /* reserved -> used */
void pager_slot_free(uint32_t slot) __attribute__((weak));   /* failed slots stay failed */
bool pager_can_reserve(void) __attribute__((weak));
bool pager_online(void) __attribute__((weak));
/* A paged-in frame keeps its slot as a clean copy only while free slots
 * stay above max(capacity/8, 2 batches): resident pages never hoard swap. */
bool pager_keep_copy(void) __attribute__((weak));
/* Demand page-in into an unpublished frame. Caller holds PAGER_ORDER_OBJECT.
 * Never fabricates data: any failure is -PAGER_EIO for containment. */
int pager_page_in(uint32_t slot, void *buffer) __attribute__((weak));
/* Commit admission helpers. pager_commit_wait sleeps (task context, no
 * object/pager levels held) until growth covers pages or fails.
 * fx-pagergrow: it returns as soon as the commit headroom covers pages
 * (its own extents, headroom released by another task or grown ahead), and
 * must not run under an address-space pin other tasks wait out. */
bool pager_commit_wait(uint32_t pages) __attribute__((weak));
/* fx-commitwait: nonblocking, any context. Wakes the extent manager when
 * commit headroom is below one extent and the store can grow, so growth
 * starts at the admission that consumed it, not at the next 1 s step. */
void pager_anticipate(void) __attribute__((weak));
/* fx-commitwait: swap pages the store can still add (whole extents up to
 * the maximum that fit the last sampled disk free space above the reserve);
 * 0 when the store is off, failed or its growth was refused, and (round 2)
 * while the volume's free count is not final yet (space_exact). Reads only
 * pager state: any context, also with interrupts disabled. */
uint32_t pager_growable_pages(void) __attribute__((weak));
void pager_wake(void) __attribute__((weak));     /* nonblocking, any context */
void pager_demand(void) __attribute__((weak));   /* cancel queued speculative writes */
/* Volume dependency (storage_shutdown/removal of the pagefile volume). */
int pager_shutdown(void) __attribute__((weak));
int pager_resume(void) __attribute__((weak));
void pager_media_lost(void) __attribute__((weak));
bool pager_volume_live(void) __attribute__((weak));

/* Order assertion. enter returns false (recorded) on a violation and the
 * caller must refuse the operation; exit is paired only with a true enter. */
bool pager_order_enter(enum pager_order, uintptr_t site) __attribute__((weak));
void pager_order_exit(enum pager_order) __attribute__((weak));
bool pager_order_check(enum pager_order, uintptr_t site) __attribute__((weak));

/* Host replays drive the workers explicitly; production uses kernel tasks. */
bool pager_pageout_step(void);
bool pager_manager_step(uint64_t now_ms);
/* fx-sessionr2: the manager worker's wait predicate (a deferred growth is
 * not work: the worker must block until its retry time). */
bool pager_manager_ready(uint64_t now_ms);
bool pager_prewrite_step(uint64_t now_ms);
#endif
