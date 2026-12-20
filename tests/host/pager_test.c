/* f0-49 M4 pager on the production PMM/ledger/VMM/uaddr/reclaim code. The
 * storage adapter is a host model here (fs/pagefile.c on real FAT/blkreq is
 * qualified by host_fs_tests). Kernel tasks are modelled explicitly: a
 * sleeping task lets the reclaim worker, pager worker and extent manager
 * run as separate order contexts. Times are host CPU (ASan), not P-III.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main ledger_fixture_main
#include "ledger_test.c"
#undef main
#undef CLOCKS_PER_SEC
#include <time.h>
#include <ciuki/reclaim.h>
#include <ciuki/pager.h>
uint64_t g_tsc_per_ms = 1000000; /* clock below counts nanoseconds */
uint64_t cpu_path_clock(void)
{
    clock_t t = clock(); CHECK(t != (clock_t)-1);
    return (uint64_t)t * (1000000000u / CLOCKS_PER_SEC);
}
uint64_t ktime_cycles(void) { return cpu_path_clock(); }
static unsigned irq_wakes; /* fx-commitwait: pager_anticipate's manager wake */
void kwait_wake_irq(struct kwait *q, bool io) { (void)q; (void)io; irq_wakes++; }
void kwait_wake_all(struct kwait *q) { (void)q; }
/* fx-pagergrow: a commit waiter sleeps on the store's queue; the host model
 * runs the other tasks for one 10 ms step, as task_sleep_ms does. */
uint64_t deadline_after_ms(uint32_t ms) { return g_ticks + ms; }
bool kwait_wait_until(struct kwait *q, kwait_cond_fn cond, void *arg, uint64_t deadline)
{ (void)q; (void)deadline; if (cond(arg)) return true; task_sleep_ms(10); return cond(arg); }
struct block_cache { int unused; };
void cache_reclaim_step(struct block_cache *c, bool speculative, struct reclaim_result *r)
{ (void)c; (void)speculative; *r = (struct reclaim_result){ .scanned = 1, .done = true }; }
#include "../../src/kernel/core/reclaim.c"
#include <ciuki/system_settings.h>
static struct system_perf g30_performance = {0,3,1,0,16384,1048576,2,0,0};
const struct system_perf *system_performance(void) { return &g30_performance; }
#define PAGER_HOST_MODEL 1
#include "../../src/kernel/core/pager.c"

/* ---- storage model: persistent sparse disk, fault injection, hooks ---- */
#define DISK_PAGES (PAGER_MAX_EXTENTS * PAGER_EXTENT_SLOTS + 4096)
static struct {
    uint8_t *page[DISK_PAGES];
    uint32_t written_boot[DISK_PAGES];
    uint32_t boot, extents, opens;
    uint64_t free_bytes, capacity;
    unsigned write_calls, read_calls, writes, reads, max_batch, cancels;
    unsigned fail_write_from, fail_write_count, fail_read_from, fail_read_count, eagain;
    int grow_error, shrink_error, open_error;
    bool fragment, readonly, busy, detached;
    bool counting; /* fx-commitwait round 2: the volume still counts its free clusters */
    uint32_t grow_ms; /* fx-pagergrow: modelled time of one new extent (manager context) */
    /* fx-hlperf3: grow_ms is one barrier; a new extent adds extent_ms of
     * file system work, and a reservation drains one more barrier for every
     * barrier_extents extents (0: all of them fit one barrier). hook_ms is
     * how long the growth the hook runs in lasts. */
    uint32_t extent_ms, barrier_extents, hook_ms;
    /* fx-hlperf3 review r1: the next reservation keeps reserve_keep extents
     * beyond the file's (durable, as pagefile.c extend_to leaves the steps a
     * failed reservation accepted) and then fails with -PAGER_ENOSPC; with
     * reserve_fill another writer takes the rest of the disk meanwhile (free
     * = reserve + 1 MiB). map_fail: the map_fail-th map from now fails. */
    uint32_t reserve_keep, map_fail, max_reserve;
    bool reserve_fill;
    unsigned shrink_calls, releases;
    /* fx-pagergrow round 2: runs inside a growth of a new extent (what other
     * tasks do while the manager waits for the disk); a refused growth then
     * also takes grow_ms. */
    void (*grow_hook)(void);
    void (*during)(struct pager_io *);
    struct pager_io *pending[4];
    bool cancelled[4];
    unsigned depth;
} disk;
static uint64_t disk_lba(uint32_t extent, uint32_t slot)
{ return 2048u + ((uint64_t)extent * PAGER_EXTENT_SLOTS + slot) * 8 + (disk.fragment ? (uint64_t)(slot / 1024) * 128 : 0); }
static int d_open(void *ctx, uint32_t *existing)
{ (void)ctx; disk.opens++; if (disk.open_error) return disk.open_error; *existing = disk.extents; disk.detached = false; return 0; }
static int d_grow(void *ctx, uint32_t extent, struct pager_map *map)
{
    (void)ctx;
    disk.hook_ms = disk.grow_error ? disk.grow_ms : disk.grow_ms + disk.extent_ms;
    if (extent >= disk.extents && disk.grow_hook) disk.grow_hook();
    if (disk.grow_error) { if (extent >= disk.extents) g_ticks += disk.grow_ms; return disk.grow_error; }
    if (disk.map_fail && !--disk.map_fail) return -PAGER_EIO;
    if (extent >= disk.extents) {
        CHECK(extent == disk.extents && disk.free_bytes >= PAGER_EXTENT_BYTES);
        disk.free_bytes -= PAGER_EXTENT_BYTES; disk.extents++;
        g_ticks += disk.grow_ms + disk.extent_ms;
    }
    memset(map, 0, sizeof(*map));
    if (!disk.fragment) { map->runs = 1; map->run[0] = (struct pager_run){ 0, PAGER_EXTENT_SLOTS, disk_lba(extent, 0) }; }
    else for (uint32_t r = 0; r < 4; r++)
        map->run[map->runs++] = (struct pager_run){ r * 1024, r == 3 ? 1024 - 96 : 1024, disk_lba(extent, r * 1024) };
    return 0;
}
/* fx-hlperf3: several extents behind one barrier (pagefile.c pf_reserve);
 * d_grow then only maps them. */
static unsigned reserve_calls;
static uint32_t reserve_ms(uint32_t n)
{
    uint32_t barriers = disk.barrier_extents ? (n + disk.barrier_extents - 1) / disk.barrier_extents : 1;
    return barriers * disk.grow_ms + n * disk.extent_ms;
}
static int d_reserve(void *ctx, uint32_t extents)
{
    (void)ctx;
    if (extents <= disk.extents) return 0;
    disk.hook_ms = disk.grow_error ? disk.grow_ms : reserve_ms(extents - disk.extents);
    if (disk.grow_hook) disk.grow_hook();
    reserve_calls++;
    if (extents - disk.extents > disk.max_reserve) disk.max_reserve = extents - disk.extents;
    if (disk.grow_error) { g_ticks += disk.grow_ms; return disk.grow_error; }
    if (disk.reserve_keep) {
        uint32_t keep = disk.reserve_keep;
        disk.reserve_keep = 0;
        CHECK(disk.extents + keep < extents && disk.free_bytes >= (uint64_t)keep * PAGER_EXTENT_BYTES);
        g_ticks += reserve_ms(keep);
        disk.free_bytes -= (uint64_t)keep * PAGER_EXTENT_BYTES; disk.extents += keep;
        if (disk.reserve_fill) disk.free_bytes = disk_reserve(disk.capacity) + (1u << 20);
        return -PAGER_ENOSPC;
    }
    uint64_t bytes = (uint64_t)(extents - disk.extents) * PAGER_EXTENT_BYTES;
    CHECK(extents <= PAGER_MAX_EXTENTS && disk.free_bytes >= bytes);
    g_ticks += reserve_ms(extents - disk.extents);
    disk.free_bytes -= bytes; disk.extents = extents;
    return 0;
}
static int d_shrink(void *ctx, uint32_t extents)
{
    (void)ctx;
    disk.shrink_calls++;
    if (disk.shrink_error) return disk.shrink_error;
    /* fx-hlperf3 review r1: the release after a failed growth asks for the
     * published extents; a file that holds no more is left as it is. */
    CHECK(extents <= disk.extents);
    if (extents == disk.extents) return 0;
    disk.releases++;
    disk.free_bytes += (uint64_t)(disk.extents - extents) * PAGER_EXTENT_BYTES; disk.extents = extents;
    return 0;
}
static int d_space(void *ctx, uint64_t *free, uint64_t *capacity)
{ (void)ctx; *free = disk.free_bytes; *capacity = disk.capacity; return 0; }
static int d_submit(void *ctx, struct pager_io *io)
{
    (void)ctx;
    if (disk.eagain) { disk.eagain--; return -PAGER_EAGAIN; }
    CHECK(io->buffer && io->bytes && !(io->bytes % PAGER_PAGE) && !(io->lba % 8));
    if (io->write) CHECK(!disk.readonly && !disk.detached);
    io->token = io; return 0;
}
static int d_wait(void *ctx, struct pager_io *io)
{
    (void)ctx; CHECK(io->token == io && disk.depth < 4);
    unsigned level = disk.depth++;
    disk.pending[level] = io; disk.cancelled[level] = false;
    void (*hook)(struct pager_io *) = disk.during; disk.during = 0;
    if (hook) hook(io);
    bool cancelled = disk.cancelled[level];
    disk.pending[level] = 0; disk.depth--; io->token = 0;
    if (cancelled) { disk.cancels++; return -PAGER_ECANCELED; }
    unsigned pages = io->bytes / PAGER_PAGE;
    if (io->write) {
        unsigned call = ++disk.write_calls;
        if (pages > disk.max_batch) disk.max_batch = pages;
        if (call >= disk.fail_write_from && call < disk.fail_write_from + disk.fail_write_count) return -PAGER_EIO;
        for (unsigned k = 0; k < pages; k++) {
            uint64_t index = io->lba / 8 + k; CHECK(index < DISK_PAGES);
            if (!disk.page[index]) { disk.page[index] = malloc(PAGER_PAGE); CHECK(disk.page[index]); }
            memcpy(disk.page[index], (uint8_t *)io->buffer + k * PAGER_PAGE, PAGER_PAGE);
            disk.written_boot[index] = disk.boot; disk.writes++;
        }
        return 0;
    }
    unsigned call = ++disk.read_calls;
    if (call >= disk.fail_read_from && call < disk.fail_read_from + disk.fail_read_count) return -PAGER_EIO;
    uint64_t index = io->lba / 8;
    /* Never a slot not written during this boot: no untrusted bytes. */
    CHECK(pages == 1 && index < DISK_PAGES && disk.page[index] && disk.written_boot[index] == disk.boot);
    memcpy(io->buffer, disk.page[index], PAGER_PAGE); disk.reads++;
    return 0;
}
static bool d_cancel(void *ctx, struct pager_io *io)
{
    (void)ctx;
    for (unsigned i = 0; i < disk.depth; i++) if (disk.pending[i] == io) { disk.cancelled[i] = true; return true; }
    return false;
}
static bool d_idle(void *ctx) { (void)ctx; return !disk.busy; }
static bool d_writable(void *ctx) { (void)ctx; return !disk.readonly && !disk.detached; }
static int d_detach(void *ctx) { (void)ctx; disk.detached = true; return 0; }
static int d_reattach(void *ctx) { (void)ctx; disk.detached = false; return 0; }
static const struct pager_backend fake = { .open = d_open, .grow = d_grow, .reserve = d_reserve, .shrink = d_shrink, .space = d_space,
    .submit = d_submit, .wait = d_wait, .cancel = d_cancel, .idle = d_idle, .writable = d_writable,
    .detach = d_detach, .reattach = d_reattach };
/* fx-commitwait round 2: a backend whose free count is an upper bound while
 * the volume counts (FAT after mount: pagefile.c pf_space_exact). */
static bool d_space_exact(void *ctx) { (void)ctx; return !disk.counting; }
/* fx-hlperf3: the backend before fx-hlperf3 (no reserve): one extent per
 * growth, each with its own barrier (grow_ms), for the before/after rows. */
static const struct pager_backend one_extent = { .open = d_open, .grow = d_grow, .shrink = d_shrink, .space = d_space,
    .submit = d_submit, .wait = d_wait, .cancel = d_cancel, .idle = d_idle, .writable = d_writable,
    .detach = d_detach, .reattach = d_reattach };
static const struct pager_backend *start_backend = &fake;
static const struct pager_backend counting = { .open = d_open, .grow = d_grow, .reserve = d_reserve, .shrink = d_shrink, .space = d_space,
    .space_exact = d_space_exact, .submit = d_submit, .wait = d_wait, .cancel = d_cancel, .idle = d_idle,
    .writable = d_writable, .detach = d_detach, .reattach = d_reattach };

/* ---- task model ---- */
static struct task reclaim_task, pager_task, manager_task, task_b;
static unsigned drive_depth;
static bool drive_prewrite;
static uint64_t drive_slices;
static void manager(void) { struct task *s = g_current; g_current = &manager_task; pager_manager_step(g_ticks); g_current = s; }
static bool pageout(void) { struct task *s = g_current; g_current = &pager_task; bool r = pager_pageout_step(); g_current = s; return r; }
static void drive(void)
{
    g_ticks += 10;
    if (drive_depth) return; /* nested waits inside a modelled worker */
    drive_depth++;
    manager();
    for (unsigned n = 0; n < 1024; n++) {
        bool pressure = ledger_pressure(), work = false;
        if (pressure) { struct task *s = g_current; g_current = &reclaim_task; reclaim_slice(); g_current = s; drive_slices++; }
        while (pageout()) work = true;
        if (!pressure || (work && !ledger_pressure())) break;
    }
    if (drive_prewrite) {
        struct task *s = g_current; g_current = &pager_task;
        pager_prewrite_step(g_ticks); while (pager_pageout_step()) {}
        g_current = s;
    }
    drive_depth--;
}
static uint32_t worst_out_us, worst_in_us, worst_slice_us;
static void keep_maxima(void)
{
    if (pager.stats.max_out_us > worst_out_us) worst_out_us = pager.stats.max_out_us;
    if (pager.stats.max_in_us > worst_in_us) worst_in_us = pager.stats.max_in_us;
    if (pager.stats.max_slice_us > worst_slice_us) worst_slice_us = pager.stats.max_slice_us;
}
static void pager_reset(void)
{
    keep_maxima();
    memset(&pager, 0, sizeof(pager));
    CHECK(!resident_head && !resident_cursor);
    prewrite_cursor = 0; prewrite_queued = 0; memset(modified, 0, sizeof(modified));
    active = false; work_active = 0; phase = age_pfn = 0; memset(&pending, 0, sizeof(pending));
    hurry_until = 0;
}
static uint32_t *held; static uint32_t held_count;
static void hold_until(uint32_t normal_free)
{
    while (pmm_zone_free(ZONE_DMA)) { held[held_count] = pmm_alloc_zone(ZONE_DMA); CHECK(held[held_count++]); }
    while (pmm_zone_free(ZONE_NORMAL) > normal_free) { held[held_count] = pmm_alloc_zone(ZONE_NORMAL); CHECK(held[held_count++]); }
}
static void release_held(uint32_t pages) { while (pages-- && held_count) pmm_free(held[--held_count]); }
static void start(unsigned mib, uint64_t capacity_mib, uint64_t free_mib, bool keep_disk)
{
    release_held(UINT32_MAX);
    fresh(mib); pager_reset();
    if (!keep_disk) {
        for (unsigned i = 0; i < DISK_PAGES; i++) free(disk.page[i]);
        memset(&disk, 0, sizeof(disk)); disk.boot = 1;
    } else disk.boot++; /* reboot: old bytes stay on the medium */
    disk.capacity = capacity_mib << 20; disk.free_bytes = free_mib << 20;
    disk.fail_write_from = disk.fail_read_from = 0; disk.fail_write_count = disk.fail_read_count = 0;
    memory_sleep = drive; drive_prewrite = false; g_ticks += 1000;
    CHECK(!pager_attach(start_backend, &disk));
    pager_bootstrap_complete();
    manager();
}
static void stalled_manager(void) { g_ticks += 10; }
static void boot_order(void)
{
    start(128, 1024, 768, false);
    pager_reset();
    disk.extents = 2; /* retained metadata, bytes and ownership are separate */
    unsigned opens = disk.opens;
    CHECK(!pager_attach(&fake, &disk));
    uint64_t tick = g_ticks;
    for (unsigned n = 0; n < 100; n++) manager();
    CHECK(disk.opens == opens && !pager.extents && !pager_online());
    CHECK(!pager_commit_wait(UINT32_MAX) && g_ticks == tick); /* desktop: RAM-only, no sleep */
    pager_bootstrap_complete();
    CHECK(!pager.opened);
    /* Admission after the frame waits for open; existing extents map with
     * empty ownership and without a growth allocation. */
    CHECK(pager_commit_wait(1) && disk.opens == opens + 1 && pager.extents == 2);
    CHECK(!pager.stats.grows && !pager.counts[ST_USED] && !pager.counts[ST_RESERVED]);
    pager_reset(); CHECK(!pager_attach(&fake, &disk)); pager_bootstrap_complete();
    memory_sleep = stalled_manager; tick = g_ticks;
    CHECK(!pager_commit_wait(1) && g_ticks - tick == PAGER_COMMIT_WAIT_MS);
    CHECK(!pager.opened && disk.opens == opens + 1);
    memory_sleep = drive;
    disk.open_error = -PAGER_EIO;
    manager(); manager();
    CHECK(pager.state == PAGER_FAILED && disk.opens == opens + 2);
    CHECK(!pager_commit_wait(1));
    disk.open_error = 0;
    puts("TRACE M4 boot desktop=no manager I/O/no admission sleep until frame; retained_extents=2 empty; late_open=waited; stalled_open=10000ms; failed_open=one attempt");
}
static uint32_t pattern(uint32_t i, uint32_t salt) { return 0x5a000000u ^ (i * 2654435761u) ^ salt; }
static void store_page(struct uaddr *u, uint32_t va, uint32_t value)
{ memory_store(u, va, value); memory_store(u, va + PAGE_SIZE - 4, ~value); }
static bool page_ok(struct uaddr *u, uint32_t va, uint32_t value)
{ return memory_word(u, va) == value && memory_word(u, va + PAGE_SIZE - 4) == ~value; }
static struct ua_slot *slot_at(struct uaddr *u, uint32_t va) { return area_slot(ua_find(u, va), va); }
static void end_process(struct uaddr *u) { cr3 = 0; ua_destroy(u); }
static void finish_process(struct uaddr *u)
{
    end_process(u);
    CHECK(!pager.counts[ST_USED] && !pager.counts[ST_RESERVED]);
}
static uint64_t host_us(void) { return cpu_path_clock() / 1000; }

/* ---- A: demand beyond RAM on the 128/256/512 MiB profiles ---- */
static void profile(unsigned mib)
{
    start(mib, 4096, 2048, false);
    struct mm_ledger v = snapshot();
    CHECK(pager.state == PAGER_ACTIVE && pager.extents == 1 && v.swap_capacity == PAGER_EXTENT_SLOTS && !v.swap_used);
    CHECK(v.pin_tokens == 1 && resident(MM_PAGER) == PAGER_BATCH + 1); /* pinned bounce + extent map */
    /* fx-uiperf: the file can still grow to its 1 GiB maximum (2032 MiB
     * free, 205 MiB reserve): 63 extents, counted in the headroom call 76
     * reports (devices.c), as Windows 98's dynamic swap file. */
    CHECK(pager_growable_pages() == (PAGER_MAX_EXTENTS - 1) * PAGER_EXTENT_SLOTS);
    uint32_t keep = v.high + 2048, ws = keep + 8192;
    hold_until(keep);
    uint64_t baseline_commit = snapshot().commit_ram[MM_USER_PRIVATE];
    uint64_t t0 = host_us();
    struct uaddr u; CHECK(!ua_init(&u, &u));
    /* Admission beyond RAM waits for prevalidated extents, then succeeds. */
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, ws * PAGE_SIZE, PROT_READ | PROT_WRITE, PROT_READ | PROT_WRITE, UA_ANON, 0));
    v = snapshot();
    uint32_t grown = pager.extents;
    CHECK(grown >= 2 && pager.stats.commit_waits && v.commit_pagefile && v.commit_pagefile <= v.swap_capacity);
    CHECK(ledger_commit_headroom() >= 0);
    for (uint32_t i = 0; i < ws; i++) store_page(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, mib));
    uint64_t t1 = host_us();
    struct pager_stats after_write; pager_snapshot(&after_write);
    for (uint32_t i = 0; i < ws; i++) CHECK(page_ok(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, mib)));
    uint64_t t2 = host_us();
    struct pager_stats s; pager_snapshot(&s);
    CHECK(s.pageouts >= ws - keep && s.pageins && !s.write_errors && !s.read_errors && !s.order_violations);
    CHECK(ledger_reconcile());
    v = snapshot();
    printf("TRACE M4 profile=%u NORMAL_low=%u high=%u available=%u working_set=%u extents=%u->%u commit_waits=%llu commit_pagefile=%u swap_capacity=%u swap_used=%u\n",
           mib, v.low, v.high, keep, ws, 1u, grown, (unsigned long long)s.commit_waits, v.commit_pagefile, v.swap_capacity, v.swap_used);
    printf("TRACE M4 profile=%u pageouts=%llu pageins=%llu clean_discards=%llu batches=%u max_batch=%u reclaim_slices=%llu out_us_per_page=%.1f in_us_per_page=%.1f max_out_step_us=%u max_in_us=%u touch_ms=%llu verify_ms=%llu\n",
           mib, (unsigned long long)s.pageouts, (unsigned long long)s.pageins, (unsigned long long)s.clean_discards,
           disk.write_calls, disk.max_batch, (unsigned long long)drive_slices,
           s.pageouts ? (double)s.out_us / (double)s.pageouts : 0.0, s.pageins ? (double)s.in_us / (double)s.pageins : 0.0,
           s.max_out_us, s.max_in_us, (unsigned long long)((t1 - t0) / 1000), (unsigned long long)((t2 - t1) / 1000));
    (void)after_write;
    finish_process(&u);
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] == baseline_commit && !snapshot().swap_used);
    /* 30 s idle: trailing extents go back to the configured minimum. */
    release_held(UINT32_MAX);
    g_ticks += PAGER_SHRINK_IDLE_MS + 1;
    for (unsigned n = 0; n < 2 * PAGER_MAX_EXTENTS && pager.extents > PAGER_MIN_EXTENTS; n++) { g_ticks += 1000; manager(); }
    CHECK(pager.extents == PAGER_MIN_EXTENTS && disk.extents == PAGER_MIN_EXTENTS && pager.stats.shrinks == grown - 1);
    CHECK(snapshot().swap_capacity == PAGER_EXTENT_SLOTS && ledger_reconcile());
    printf("TRACE M4 profile=%u idle_shrink extents=%u->%u after_ms=%u live_slots_moved=0\n", mib, grown, pager.extents, PAGER_SHRINK_IDLE_MS);
}

/* ---- B: exhaustion, read-only, no pagefile ---- */
static void exhaustion(void)
{
    /* 64 MiB volume: reserve max(16 MiB, 5%) = 16 MiB; room for one extent. */
    start(128, 64, 40, false);
    CHECK(pager.extents == 1);
    /* fx-uiperf, as merged with fx-commitwait: 24 MiB left above the first
     * extent and a 16 MiB reserve leave 8 MiB. That is less than a whole
     * extent, and grow_one adds only whole extents (free >= reserve + the
     * rounded extent), so nothing can be added. */
    CHECK(pager_growable_pages() == 0);
    struct mm_ledger v = snapshot();
    hold_until(v.high + 1024);
    struct uaddr u; CHECK(!ua_init(&u, &u));
    uint32_t ram = (uint32_t)(ledger_commit_headroom() - PAGER_EXTENT_SLOTS);
    int big = ua_map_at(&u, CIUKI_MMAP_BASE, (ram + PAGER_EXTENT_SLOTS + 64) * PAGE_SIZE,
        PROT_READ | PROT_WRITE, PROT_READ | PROT_WRITE, UA_ANON, 0);
    CHECK(big == -ENOMEM && pager.grow_blocked && pager.extents == 1 && pager.stats.grow_failures);
    CHECK(!pager_growable_pages());   /* fx-uiperf: a refused growth: nothing more until its retry */
    /* fx-sessionr2: a refused growth is no work for the manager worker
     * until its retry time, even while a commit waiter's want is still up
     * (the old predicate stayed true and the worker spun without a
     * scheduling point, starving the waiter that resets want). */
    {
        uint32_t saved_want = pager.want; pager.want = pager.extents + 1;
        CHECK(!pager_manager_ready(pager.grow_retry) && !pager_manager_ready(pager.grow_retry + GROW_RETRY_MS - 1));
        CHECK(!pager_manager_step(pager.grow_retry + 1) && pager.grow_blocked);
        CHECK(pager_manager_ready(pager.grow_retry + GROW_RETRY_MS));
        pager.want = saved_want;
        printf("PASS fx-sessionr2 pager manager: a deferred growth is not work until its %u ms retry\n", GROW_RETRY_MS);
    }
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] == 0); /* nothing partially admitted */
    /* Within RAM + capacity still works and pages out; the system stays usable. */
    uint32_t ws = ram + PAGER_EXTENT_SLOTS / 2;
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, ws * PAGE_SIZE, PROT_READ | PROT_WRITE, PROT_READ | PROT_WRITE, UA_ANON, 0));
    for (uint32_t i = 0; i < ws; i++) store_page(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 7));
    for (uint32_t i = 0; i < ws; i += 7) CHECK(page_ok(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 7)));
    CHECK(pager.stats.pageouts);
    printf("TRACE M4 exhaustion volume_mib=64 reserve_mib=16 extents=1 grow=refused(%d) overcommit=ENOMEM within_capacity=%u pages ok pageouts=%llu\n",
           -PAGER_ENOSPC, ws, (unsigned long long)pager.stats.pageouts);
    /* Read-only volume: page-out is deferred, resident data intact. */
    disk.readonly = true;
    struct pager_stats before; pager_snapshot(&before);
    for (uint32_t i = 0; i < 64; i++) store_page(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 8));
    for (unsigned n = 0; n < 50 && ledger_pressure(); n++) drive();
    for (uint32_t i = 0; i < 64; i++) CHECK(page_ok(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 8)));
    CHECK(pager.stats.write_errors == before.write_errors);
    disk.readonly = false;
    finish_process(&u);
    /* No pagefile (open refused): RAM-only commitment, usable system. */
    release_held(UINT32_MAX);
    fresh(128); pager_reset(); disk.open_error = -PAGER_EROFS;
    CHECK(!pager_attach(&fake, &disk)); pager_bootstrap_complete(); manager();
    CHECK(pager.state == PAGER_FAILED && !snapshot().swap_capacity && !pager_online());
    struct uaddr w; CHECK(!ua_init(&w, &w));
    CHECK(!ua_map_at(&w, CIUKI_MMAP_BASE, 256 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    for (uint32_t i = 0; i < 256; i++) store_page(&w, CIUKI_MMAP_BASE + i * PAGE_SIZE, i);
    CHECK(page_ok(&w, CIUKI_MMAP_BASE + 255 * PAGE_SIZE, 255));
    finish_process(&w); disk.open_error = 0;
    puts("TRACE M4 readonly=page-out deferred, data intact; no_pagefile=commit RAM-only, process usable");
}

/* Swap a controlled set out under pressure, then release the pressure. */
static void swap_out(struct uaddr *u, uint32_t pages)
{
    for (uint32_t i = 0; i < pages; i++) store_page(u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3));
    struct mm_ledger v = snapshot();
    hold_until(v.low - 64);
    for (unsigned n = 0; n < 200; n++) {
        drive();
        uint32_t swapped = 0;
        for (uint32_t i = 0; i < pages; i++) swapped += !!(slot_at(u, CIUKI_MMAP_BASE + i * PAGE_SIZE)->flags & SLOT_SWAPPED);
        if (swapped == pages) break;
    }
    release_held(4096);
}

/* ---- C: every I/O failure ---- */
static void io_failures(void)
{
    start(128, 4096, 2048, false);
    struct uaddr u; CHECK(!ua_init(&u, &u));
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 64 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    /* Write failure: one batch fails, its slots retire, pages stay resident. */
    disk.fail_write_from = disk.write_calls + 1; disk.fail_write_count = 1;
    uint32_t capacity = pager.capacity;
    uint64_t grows = pager.stats.grows;
    swap_out(&u, 64);
    CHECK(pager.stats.write_errors && pager.counts[ST_BAD] == pager.stats.write_errors);
    /* fx-pagergrow: the manager may grow ahead of demand meanwhile (the
     * held RAM leaves less than the low-water mark of commit headroom). */
    capacity += (uint32_t)(pager.stats.grows - grows) * PAGER_EXTENT_SLOTS;
    CHECK(pager.capacity == capacity - pager.counts[ST_BAD] && snapshot().swap_capacity == pager.capacity);
    for (uint32_t i = 0; i < 64; i++) CHECK(page_ok(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3)));
    printf("TRACE M4 write_failure batch_pages=%llu slots_failed=%u capacity=%u->%u resident_dirty=intact\n",
           (unsigned long long)pager.stats.write_errors, pager.counts[ST_BAD], capacity, pager.capacity);
    /* Read failure: contained -EIO for this process, never zeros; retry works. */
    swap_out(&u, 64);
    uint32_t va = 0;
    for (uint32_t i = 0; i < 64 && !va; i++) if (slot_at(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE)->flags & SLOT_SWAPPED) va = CIUKI_MMAP_BASE + i * PAGE_SIZE;
    CHECK(va);
    uint32_t value = 0;
    disk.fail_read_from = disk.read_calls + 1; disk.fail_read_count = 2;
    CHECK(ua_read(&u, &value, va, 4) == -EIO && value == 0);
    CHECK(ua_fault(&u, va, 4) == -EIO && (slot_at(&u, va)->flags & SLOT_SWAPPED));
    struct uaddr other; CHECK(!ua_init(&other, &other));
    CHECK(!ua_map_at(&other, CIUKI_MMAP_BASE, 4 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    store_page(&other, CIUKI_MMAP_BASE, 77); CHECK(page_ok(&other, CIUKI_MMAP_BASE, 77));
    uint32_t index = (va - CIUKI_MMAP_BASE) / PAGE_SIZE;
    CHECK(page_ok(&u, va, pattern(index, 3))); /* transient failure: verified retry */
    printf("TRACE M4 read_failure result=%d fault=%d other_process=unaffected retry=verified read_errors=%llu\n",
           -EIO, -EIO, (unsigned long long)pager.stats.read_errors);
    /* Reservation momentarily exhausted: bounded retry. */
    swap_out(&u, 64);
    disk.eagain = 3;
    for (uint32_t i = 0; i < 64; i++) CHECK(page_ok(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3)));
    CHECK(!disk.eagain);
    /* Sticky write error: consecutive failed batches stop page-out and the
     * ledger stops admitting commitment against the failed capacity. */
    disk.fail_write_from = disk.write_calls + 1; disk.fail_write_count = 1000;
    swap_out(&u, 64);
    CHECK(pager.sticky && !pager_can_reserve() && snapshot().swap_capacity == pager.counts[ST_USED] + pager.counts[ST_RESERVED]);
    for (uint32_t i = 0; i < 64; i++) CHECK(page_ok(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3)));
    int64_t headroom = ledger_commit_headroom();
    CHECK(!ledger_commit(MM_USER_PRIVATE, (uint32_t)(headroom > 0 ? headroom : 0) + 1));
    disk.fail_write_from = 0; disk.fail_write_count = 0;
    printf("TRACE M4 sticky_write_error after=%u batches capacity_published=%u commit_beyond=refused\n", WRITE_ERROR_LIMIT, snapshot().swap_capacity);
    end_process(&other); finish_process(&u);
    /* Growth and shrink failures; media loss. */
    start(128, 4096, 2048, false);
    disk.grow_error = -PAGER_EIO;
    struct uaddr w; CHECK(!ua_init(&w, &w));
    hold_until(snapshot().high + 1024);
    uint32_t over = (uint32_t)ledger_commit_headroom() + 128;
    CHECK(ua_map_at(&w, CIUKI_MMAP_BASE, over * PAGE_SIZE, 3, 3, UA_ANON, 0) == -ENOMEM && pager.grow_blocked);
    disk.grow_error = 0; g_ticks += GROW_RETRY_MS;
    CHECK(!ua_map_at(&w, CIUKI_MMAP_BASE, over * PAGE_SIZE, 3, 3, UA_ANON, 0) && pager.extents >= 2);
    CHECK(!ua_munmap(&w, CIUKI_MMAP_BASE, over * PAGE_SIZE));
    release_held(UINT32_MAX);
    uint32_t extents = pager.extents; disk.shrink_error = -PAGER_EIO;
    g_ticks += PAGER_SHRINK_IDLE_MS + 1; manager();
    CHECK(pager.extents == extents && pager.stats.shrink_failures == 1 && pager.capacity == extents * PAGER_EXTENT_SLOTS);
    disk.shrink_error = 0;
    CHECK(!ua_map_at(&w, CIUKI_MMAP_BASE, 64 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    swap_out(&w, 64);
    uint32_t swapped = 0;
    for (uint32_t i = 0; i < 64; i++) swapped += !!(slot_at(&w, CIUKI_MMAP_BASE + i * PAGE_SIZE)->flags & SLOT_SWAPPED);
    CHECK(swapped);
    pager_media_lost();
    for (uint32_t i = 0; i < 64; i++) {
        uint32_t x = 0; int e = ua_read(&w, &x, CIUKI_MMAP_BASE + i * PAGE_SIZE, 4);
        bool out = slot_at(&w, CIUKI_MMAP_BASE + i * PAGE_SIZE)->flags & SLOT_SWAPPED;
        CHECK(out ? e == -EIO && !x : !e && x == pattern(i, 3));
    }
    CHECK(snapshot().swap_capacity == pager.counts[ST_USED]);
    printf("TRACE M4 grow_failure=blocked,retried shrink_failure=extent republished media_lost=EIO for %u swapped pages, resident pages intact\n", swapped);
    finish_process(&w);
}

/* ---- D: idle prewrite versus foreground demand ---- */
static uint32_t demand_va;
static struct uaddr *demand_space;
static void demand_hook(struct pager_io *io)
{
    CHECK(io->cls == PAGER_PREWRITE && io->write);
    struct task *s = g_current; g_current = &task_b;
    CHECK(page_ok(demand_space, demand_va, pattern((demand_va - CIUKI_MMAP_BASE) / PAGE_SIZE, 3)));
    g_current = s;
}
static void prewrite_demand(void)
{
    start(128, 4096, 2048, false);
    struct uaddr u; CHECK(!ua_init(&u, &u));
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 128 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    swap_out(&u, 32); /* pages 0..31 swapped; one becomes the demand target */
    for (uint32_t i = 32; i < 128; i++) store_page(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3));
    struct mm_ledger v = snapshot();
    release_held(UINT32_MAX); hold_until(v.high + v.high / 4); /* near high, no pressure */
    CHECK(!ledger_pressure());
    /* Interactive pages 120..127 are accessed every slice. */
    struct task *s = g_current; g_current = &pager_task;
    disk.busy = true; g_ticks += 1000;
    CHECK(!pager_prewrite_step(g_ticks)); /* VFAT writes pending: no prewrite */
    disk.busy = false; pager.last_demand = g_ticks;
    CHECK(!pager_prewrite_step(g_ticks + 10)); /* demand within 100 ms */
    uint32_t free_before = pmm_free_count(), writes = disk.writes;
    for (unsigned n = 0; n < 400 && pager.stats.prewrites < 64; n++) {
        for (uint32_t i = 120; i < 128; i++) *pte(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, false) |= PTE_A;
        g_ticks += PAGER_PREWRITE_GAP_MS;
        pager_prewrite_step(g_ticks); while (pager_pageout_step()) {}
    }
    g_current = s;
    CHECK(pager.stats.prewrites >= 64 && disk.writes > writes && pmm_free_count() == free_before);
    unsigned interactive = 0, cached = 0;
    for (uint32_t i = 32; i < 128; i++) {
        struct ua_slot *slot = slot_at(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE);
        CHECK(slot->frame && !(slot->flags & SLOT_SWAPPED)); /* frames kept */
        if (i >= 120) interactive += !slot->frame->swap;
        cached += slot->frame->swap && !frame_descriptor(slot->frame)->dirty_epoch;
        CHECK(*pte(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, false) & PTE_P); /* still mapped */
    }
    CHECK(interactive == 8 && cached >= 64);
    printf("TRACE M4 prewrite fs_busy=deferred demand_quiet=deferred prewritten=%llu frames_reclaimed=0 interactive_prewritten=0 clean_copies=%u\n",
           (unsigned long long)pager.stats.prewrites, cached);
    /* Redirty one prewritten page, then pressure: clean copies are discarded
     * without I/O, the redirtied page is rewritten in its own slot. */
    uint32_t redirty = 0;
    for (uint32_t i = 32; i < 120 && !redirty; i++) if (slot_at(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE)->frame->swap) redirty = i;
    CHECK(redirty && slot_at(&u, CIUKI_MMAP_BASE + redirty * PAGE_SIZE)->frame->swap);
    uint32_t own = slot_at(&u, CIUKI_MMAP_BASE + redirty * PAGE_SIZE)->frame->swap;
    store_page(&u, CIUKI_MMAP_BASE + redirty * PAGE_SIZE, pattern(redirty, 99));
    uint64_t clean_before = pager.stats.clean_discards;
    writes = disk.writes;
    swap_out(&u, 0);
    v = snapshot(); hold_until(v.low - 64);
    for (unsigned n = 0; n < 300; n++) {
        drive();
        if (slot_at(&u, CIUKI_MMAP_BASE + redirty * PAGE_SIZE)->flags & SLOT_SWAPPED) break;
    }
    release_held(4096);
    CHECK(pager.stats.clean_discards > clean_before);
    CHECK((slot_at(&u, CIUKI_MMAP_BASE + redirty * PAGE_SIZE)->flags & SLOT_SWAPPED) &&
          slot_at(&u, CIUKI_MMAP_BASE + redirty * PAGE_SIZE)->swap == own);
    printf("TRACE M4 pressure_after_prewrite clean_discards=%llu writes_during_reclaim=%u redirtied_rewritten_in_place=1\n",
           (unsigned long long)(pager.stats.clean_discards - clean_before), disk.writes - writes);
    CHECK(page_ok(&u, CIUKI_MMAP_BASE + redirty * PAGE_SIZE, pattern(redirty, 99)));
    for (uint32_t i = 32; i < 128; i++) if (i != redirty) CHECK(page_ok(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3)));
    /* Demand arrival during a speculative write cancels it: the demand read
     * completes first, the prewritten pages stay dirty, slots return. */
    swap_out(&u, 32);
    demand_space = &u; demand_va = 0;
    for (uint32_t i = 0; i < 32 && !demand_va; i++) if (slot_at(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE)->flags & SLOT_SWAPPED) demand_va = CIUKI_MMAP_BASE + i * PAGE_SIZE;
    CHECK(demand_va);
    for (uint32_t i = 64; i < 96; i++) store_page(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3)); /* fresh dirty versions */
    release_held(UINT32_MAX); v = snapshot(); hold_until(v.high + v.high / 4);
    uint64_t cancelled = pager.stats.cancelled, reads = disk.reads;
    uint32_t used = pager.counts[ST_USED] + pager.counts[ST_RESERVED];
    disk.during = demand_hook;
    s = g_current; g_current = &pager_task;
    for (unsigned n = 0; n < 400 && disk.during; n++) {
        g_ticks += PAGER_DEMAND_QUIET_MS + PAGER_PREWRITE_GAP_MS;
        pager_prewrite_step(g_ticks); while (pager_pageout_step()) {}
    }
    g_current = s;
    CHECK(!disk.during && pager.stats.cancelled > cancelled && disk.reads == reads + 1 && disk.cancels);
    CHECK(!(slot_at(&u, demand_va)->flags & SLOT_SWAPPED) && pager.counts[ST_RESERVED] == 0);
    CHECK(pager.counts[ST_USED] + pager.counts[ST_RESERVED] <= used); /* cancelled slots returned */
    printf("TRACE M4 demand_vs_prewrite cancelled_pages=%llu demand_reads=1 demand_first=1 slots_returned=1\n",
           (unsigned long long)(pager.stats.cancelled - cancelled));
    for (uint32_t i = 0; i < 128; i++) if (i != redirty) CHECK(page_ok(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3)));
    finish_process(&u);
}

/* ---- E: races with exit, unmap, redirty, faults and removal ---- */
static struct uaddr *race_space;
static int race_kind;
static unsigned race_hits;
static int shutdown_result;
static void race_hook(struct pager_io *io)
{
    struct task *s = g_current; g_current = &task_b;
    race_hits++;
    if (race_kind == 0) { cr3 = 0; ua_destroy(race_space); }
    else if (race_kind == 1) for (uint32_t i = 0; i < 8; i++) store_page(race_space, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 55));
    else if (race_kind == 2) CHECK(!ua_munmap(race_space, CIUKI_MMAP_BASE + 2 * PAGE_SIZE, 2 * PAGE_SIZE));
    else if (race_kind == 3) {
        /* This synchronous I/O hook holds the page-out worker until it
         * returns. Advance the timeout without recursively driving that
         * blocked worker or scanning memory that it cannot reclaim yet. */
        void (*saved_sleep)(void) = memory_sleep;
        uint64_t started = g_ticks;
        memory_sleep = stalled_manager;
        shutdown_result = pager_shutdown();
        CHECK(g_ticks - started == DRAIN_MS);
        memory_sleep = saved_sleep;
    }
    else if (race_kind == 4) {
        /* Second fault on the page being read: coalesced, no second I/O. */
        CHECK(!io->write);
        task_b.preempt_holds = 1;
        CHECK(ua_fault(race_space, CIUKI_MMAP_BASE, 4) == -EBUSY);
        task_b.preempt_holds = 0;
    }
    g_current = s;
}
static void queue_eight(struct uaddr *u)
{
    for (uint32_t i = 0; i < 8; i++) store_page(u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3));
    struct mm_ledger v = snapshot(); hold_until(v.low - 64);
    struct task *s = g_current; g_current = &reclaim_task;
    for (unsigned n = 0; n < 100000; n++) {
        reclaim_slice();
        unsigned queued = 0;
        for (unsigned i = 0; i < RECLAIM_QUEUE_SIZE; i++) queued += modified[i].page && !modified[i].taken;
        if (queued >= 8) break;
    }
    g_current = s;
}
static void races(void)
{
    /* Exit while the page-out write is in flight: frames freed once, at
     * completion; slots returned; the ledger reconciles. */
    start(128, 4096, 2048, false);
    struct uaddr *u = calloc(1, sizeof(*u)); CHECK(u && !ua_init(u, u));
    CHECK(!ua_map_at(u, CIUKI_MMAP_BASE, 8 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    queue_eight(u);
    race_space = u; race_kind = 0; race_hits = 0; disk.during = race_hook;
    uint32_t free_before = pmm_free_count();
    CHECK(pageout() && race_hits == 1);
    CHECK(!pager.counts[ST_USED] && !pager.counts[ST_RESERVED] && pmm_free_count() > free_before && ledger_reconcile());
    free(u);
    release_held(UINT32_MAX);
    puts("TRACE M4 race exit_during_pageout=frames freed at completion, slots returned, double_free=0");
    /* Redirty during the write: the newer version stays resident. */
    struct uaddr w; CHECK(!ua_init(&w, &w));
    CHECK(!ua_map_at(&w, CIUKI_MMAP_BASE, 8 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    queue_eight(&w);
    race_space = &w; race_kind = 1; disk.during = race_hook;
    CHECK(pageout());
    for (uint32_t i = 0; i < 8; i++) {
        CHECK(!(slot_at(&w, CIUKI_MMAP_BASE + i * PAGE_SIZE)->flags & SLOT_SWAPPED));
        CHECK(page_ok(&w, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 55)));
    }
    release_held(UINT32_MAX);
    puts("TRACE M4 race redirty_during_pageout=resident newer version kept, stale copy not trusted");
    /* Unmap during the write. */
    queue_eight(&w);
    race_kind = 2; disk.during = race_hook;
    CHECK(pageout());
    CHECK(!ua_find(&w, CIUKI_MMAP_BASE + 2 * PAGE_SIZE) && ledger_reconcile());
    release_held(UINT32_MAX);
    for (uint32_t i = 0; i < 8; i++) if (i < 2 || i > 3) CHECK(page_ok(&w, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3)));
    CHECK(!ua_map_at(&w, CIUKI_MMAP_BASE + 2 * PAGE_SIZE, 2 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    puts("TRACE M4 race unmap_during_pageout=owner gone, frame freed once");
    /* Concurrent faults on one swapped page coalesce into one read. */
    swap_out(&w, 2);
    CHECK(slot_at(&w, CIUKI_MMAP_BASE)->flags & SLOT_SWAPPED);
    unsigned reads = disk.reads;
    race_kind = 4; disk.during = race_hook;
    CHECK(page_ok(&w, CIUKI_MMAP_BASE, pattern(0, 3)) && disk.reads == reads + 1);
    struct task *s = g_current; g_current = &task_b;
    CHECK(!ua_fault(&w, CIUKI_MMAP_BASE, 4) && disk.reads == reads + 1);
    g_current = s;
    puts("TRACE M4 race concurrent_faults=one page-in, second fault resolved from the resident frame");
    /* Removal/shutdown while I/O is in flight is refused; after it retires
     * the dependency is released, live slots stay readable, page-out stops,
     * and a failed storage shutdown resumes the store. */
    swap_out(&w, 8);
    queue_eight(&w);
    race_kind = 3; disk.during = race_hook; shutdown_result = 1;
    CHECK(pageout() && shutdown_result == -PAGER_EBUSY && pager.state == PAGER_ACTIVE);
    release_held(UINT32_MAX);
    CHECK(pager_volume_live());
    CHECK(!pager_shutdown() && pager.state == PAGER_QUIESCED && disk.detached && !snapshot().swap_capacity == !pager.counts[ST_USED]);
    CHECK(!pager_can_reserve());
    unsigned live_reads = disk.reads;
    for (uint32_t i = 0; i < 8; i++) CHECK(page_ok(&w, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3)));
    CHECK(disk.reads > live_reads); /* swapped pages remain readable while quiesced */
    CHECK(!pager_resume() && pager.state == PAGER_ACTIVE && !disk.detached && pager_can_reserve());
    printf("TRACE M4 shutdown inflight=refused(%d) quiesced_reads=%u resume=maps verified\n", -PAGER_EBUSY, disk.reads - live_reads);
    finish_process(&w);
}

/* ---- F: lock order, including the recursive-allocation negative control ---- */
static struct uaddr *order_space;
static unsigned order_steps;
static void order_hook(struct pager_io *io)
{
    (void)io;
    uint32_t violations = pager.stats.order_violations;
    /* Inside page-out + I/O: allocation that could need reclaim, reclaim
     * itself, the extent manager and a recursive fault must all be refused. */
    CHECK(!frame_new(false, 1));
    CHECK(pager.stats.order_violations == violations + 1);
    struct mm_ledger before = snapshot(); reclaim_slice();
    CHECK(snapshot().reclaim_scanned == before.reclaim_scanned && pager.stats.order_violations == violations + 2);
    CHECK(!pager_manager_step(g_ticks) && pager.stats.order_violations == violations + 3);
    CHECK(ua_fault(order_space, CIUKI_MMAP_BASE + 7 * PAGE_SIZE, 6) == -EDEADLK && pager.stats.order_violations == violations + 4);
    CHECK(!pager_commit_wait(1) && pager.stats.order_violations == violations + 5);
    order_steps++;
}
static void order_control(void)
{
    start(128, 4096, 2048, false);
    struct uaddr u; CHECK(!ua_init(&u, &u));
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 8 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    queue_eight(&u);
    order_space = &u; disk.during = order_hook;
    CHECK(pageout() && order_steps == 1 && pager.stats.order_violations == 5);
    release_held(UINT32_MAX);
    /* Nested object fault (object already held by this task) is refused. */
    swap_out(&u, 2);
    struct task *s = g_current; g_current = &task_b;
    CHECK(pager_order_enter(PAGER_ORDER_OBJECT, 0));
    CHECK(ua_fault(&u, CIUKI_MMAP_BASE, 4) == -EDEADLK);
    pager_order_exit(PAGER_ORDER_OBJECT);
    CHECK(!task_b.pager_order);
    /* Positive controls: the same operations outside pager context. */
    struct ua_frame *f = frame_new(false, 1); CHECK(f); frame_put(f);
    CHECK(!ua_fault(&u, CIUKI_MMAP_BASE, 4) && page_ok(&u, CIUKI_MMAP_BASE, pattern(0, 3)));
    g_current = s;
    CHECK(!pager_task.pager_order && !manager_task.pager_order && !reclaim_task.pager_order && !pager.host_order);
    printf("TRACE M4 order negative_control violations=%u (alloc, reclaim, manager, recursive fault, commit wait) nested_object=EDEADLK positive=ok\n",
           pager.stats.order_violations - 1);
    finish_process(&u);
}

/* LeakSanitizer window for state abandoned by the simulated power cut. */
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define PAGER_TEST_LSAN 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#define PAGER_TEST_LSAN 1
#endif
#ifdef PAGER_TEST_LSAN
#include <sanitizer/lsan_interface.h>
static void lsan_disable(void) { __lsan_disable(); }
static void lsan_enable(void) { __lsan_enable(); }
#else
static void lsan_disable(void) {}
static void lsan_enable(void) {}
#endif

/* ---- G: swap is untrusted across reboot ---- */
static void reboot(void)
{
    start(128, 4096, 2048, false);
    disk.fragment = true; /* 4 runs per extent, 96 slots failed capacity */
    /* The process built before the power cut is abandoned with the RAM it
     * lived in; its host allocations are expected to stay unreferenced. */
    lsan_disable();
    struct uaddr u; CHECK(!ua_init(&u, &u));
    hold_until(snapshot().high + 1024);
    uint32_t ws = (uint32_t)ledger_commit_headroom() + 2 * PAGER_EXTENT_SLOTS;
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, ws * PAGE_SIZE, 3, 3, UA_ANON, 0));
    uint32_t sample = ws < 4096 ? ws : 4096;
    for (uint32_t i = 0; i < sample; i++) store_page(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 11));
    CHECK(pager.stats.pageouts);
    uint32_t extents = disk.extents;
    /* Power cut: no shutdown, no cleanup. RAM and pager state vanish; the
     * file keeps its extents and old bytes. */
    held_count = 0;
    resident_head = resident_cursor = prewrite_cursor = 0; /* RAM contents are gone */
    zero_frame = 0; sample_spaces = sample_space = 0; sample_va = 0;
    (void)u;
    lsan_enable();
    start(128, 4096, 2048, true);
    CHECK(pager.extents == extents && !pager.counts[ST_USED] && !pager.counts[ST_RESERVED]);
    CHECK(pager.counts[ST_BAD] == extents * 96 && pager.capacity == extents * (PAGER_EXTENT_SLOTS - 96));
    struct uaddr w; CHECK(!ua_init(&w, &w));
    CHECK(!ua_map_at(&w, CIUKI_MMAP_BASE, 256 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    for (uint32_t i = 0; i < 256; i++) CHECK(!memory_word(&w, CIUKI_MMAP_BASE + i * PAGE_SIZE));
    swap_out(&w, 64);
    for (uint32_t i = 0; i < 64; i++) CHECK(page_ok(&w, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3)));
    finish_process(&w);
    release_held(UINT32_MAX);
    g_ticks += PAGER_SHRINK_IDLE_MS + 1;
    for (unsigned n = 0; n < 2 * PAGER_MAX_EXTENTS && pager.extents > PAGER_MIN_EXTENTS; n++) { g_ticks += 1000; manager(); }
    CHECK(pager.extents == PAGER_MIN_EXTENTS);
    disk.fragment = false;
    printf("TRACE M4 reboot extents_kept=%u ownership=empty untrusted_reads=0 new_pages=zero fragmented_runs=4 failed_slots_per_extent=96 shrink_to=%u\n",
           extents, pager.extents);
}

/* ---- H: R1 bounds of pager work units ---- */
static void bounds(void)
{
    start(128, 4096, 2048, false);
    /* Worst slot search: every extent full except the last slot of the last. */
    struct task *s = g_current; g_current = &manager_task;
    for (unsigned n = 0; n < 7; n++) CHECK(!grow_one());
    g_current = s;
    for (uint32_t x = 0; x < pager.extents; x++)
        for (uint32_t i = 0; i < PAGER_EXTENT_SLOTS; i++)
            if (x + 1 < pager.extents || i + 1 < PAGER_EXTENT_SLOTS) state_set(pager.extent[x], i, ST_USED);
    pager.cursor = 0;
    for (uint32_t x = 0; x < pager.extents; x++) pager.extent[x]->hint = 0;
    uint64_t t = cpu_path_clock(); uint32_t got, h = slot_reserve(1, &got); uint64_t worst = cpu_path_clock() - t;
    /* The scan budget bounds the work even when the free slot is beyond it. */
    CHECK(!h || got == 1);
    unsigned attempts = 1;
    while (!h && attempts < 64) { h = slot_reserve(1, &got); attempts++; }
    CHECK((h & HANDLE_MASK) == pager.extents * PAGER_EXTENT_SLOTS && h >> HANDLE_BITS == pager.extent[pager.extents - 1]->generation);
    for (uint32_t x = 0; x < pager.extents; x++)
        for (uint32_t i = 0; i < PAGER_EXTENT_SLOTS; i++) state_set(pager.extent[x], i, ST_FREE);
    publish();
    printf("TRACE M4 R1 slot_scan_words<=%u attempts=%u worst_scan_us=%llu runs<=%u batch<=%u pages\n",
           SCAN_WORDS, attempts, (unsigned long long)(worst / 1000), PAGER_RUNS, PAGER_BATCH);
}

static void manual_limits(void)
{
    g30_performance.vm = 1; g30_performance.min_kib = 32768; g30_performance.max_kib = 65536;
    start(128, 4096, 2048, false);
    CHECK(pager.extents == 2 && disk.extents == 2);
    pager.want = 10;
    for (unsigned i = 0; i < 10; i++) { g_ticks += 1000; manager(); }
    CHECK(pager.extents == 4 && disk.extents == 4);
    pager.want = 0; g_ticks += PAGER_SHRINK_IDLE_MS + 1;
    for (unsigned i = 0; i < 10; i++) { g_ticks += 1000; manager(); }
    CHECK(pager.extents == 2 && disk.extents == 2);
    disk.extents = 6; /* a previous boot used a larger maximum */
    start(128, 4096, 2048, true); CHECK(pager.extents == 4 && disk.extents == 4);
    g30_performance.min_kib=16388; g30_performance.max_kib=20005;
    start(128,4096,2048,false);
    CHECK(pager.extents==2 && pager.capacity==20005/4);
    CHECK(state_get(pager.extent[1],20005/4-PAGER_EXTENT_SLOTS)==ST_BAD);
    pager.want=10; for (unsigned i=0;i<10;i++) { g_ticks+=1000; manager(); }
    CHECK(pager.extents==2 && pager.capacity==5001);
    g30_performance.min_kib=0; g30_performance.max_kib=5;
    start(128,4096,2048,false);
    CHECK(pager.state==PAGER_ACTIVE && !pager.extents);
    pager.want=1; manager(); CHECK(pager.extents==1 && pager.capacity==1);
    g30_performance = system_perf_default();
    puts("PASS G30B manual backing file minimum/maximum and shrink floor on production pager");
}
/* fx-q3kernel: a commit of N pages is one ledger admission, not N (each one
 * sums every zone and owner with IF clear; Quake III's 56 MiB
 * VirtualAlloc(MEM_COMMIT) took 42 ms under TCG on beta-img14). The ledger
 * sequence moves once per admission or page accounting change: before
 * fx-q3kernel this mapping moved it more than 4096 times. */
static void commit_batch(void)
{
    start(128, 4096, 2048, false);
    struct uaddr u; CHECK(!ua_init(&u, &u));
    uint64_t before_commit = snapshot().commit_ram[MM_USER_PRIVATE];
    uint32_t before = ledger.sequence;
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 4096 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    uint32_t moves = ledger.sequence - before;
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] == before_commit + 4096);
    printf("TRACE fx-q3kernel commit of 4096 pages: ledger updates=%u\n", moves);
    CHECK(moves <= 4096 / 16);
    /* Pages already committed are not charged again; the rest are. */
    CHECK(!ua_munmap(&u, CIUKI_MMAP_BASE + 1024 * PAGE_SIZE, 1024 * PAGE_SIZE));
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] == before_commit + 3072);
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE + 1024 * PAGE_SIZE, 1024 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] == before_commit + 4096);
    /* Over the headroom with no pager growth: refused, nothing admitted. */
    pager.grow_blocked = true; disk.grow_error = -PAGER_EIO;
    uint32_t over = (uint32_t)ledger_commit_headroom() + 4096;
    CHECK(ua_map_at(&u, CIUKI_MMAP_BASE + 8192 * PAGE_SIZE, over * PAGE_SIZE, 3, 3, UA_ANON, 0) == -ENOMEM);
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] == before_commit + 4096);
    disk.grow_error = 0;
    finish_process(&u);
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] == before_commit && ledger_reconcile());
}
/* fx-commitwait: an admission that leaves less than one extent of headroom
 * wakes the manager at once (pager_anticipate) instead of at its next 1 s
 * deadline, so the next large admission (an 840-page relocated DLL clone,
 * a 32 MB VirtualAlloc) finds the extent published; Windows 98 grows its
 * swap file on demand (Resource Kit ch. 26, KB Q128327). Weak: a parent
 * build of this test links without them and fails its checks. */
void pager_anticipate(void) __attribute__((weak));
uint32_t pager_growable_pages(void) __attribute__((weak));
static void commit_anticipation(void)
{
    start(128, 4096, 2048, false);
    manager();
    uint32_t extents = pager.extents;
    int64_t headroom = ledger_commit_headroom();
    CHECK(headroom > 2 * (int64_t)PAGER_EXTENT_SLOTS);
    CHECK(!pager_manager_ready(g_ticks));
    pager.workers = true; unsigned wakes = irq_wakes;
    if (pager_anticipate) pager_anticipate();
    pager.workers = false;
    CHECK(irq_wakes == wakes); /* more than one extent of headroom: nothing to do */
    uint32_t charged = (uint32_t)(headroom - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged) && ledger_commit_headroom() == 100);
    CHECK(pager_manager_ready(g_ticks)); /* the worker's predicate holds now */
    pager.workers = true;
    if (pager_anticipate) pager_anticipate();
    pager.workers = false;
    CHECK(irq_wakes == wakes + 1);
    manager(); /* the woken step publishes its extents (their state frames come from RAM) */
    /* fx-hlperf3: one growth adds the low-water mark and the recent commit
     * rise (this test's charge) behind one barrier: at least one extent. */
    CHECK(pager.extents >= extents + 1 && ledger_commit_headroom() >= 100 + (int64_t)PAGER_EXTENT_SLOTS - 8);
    CHECK(ledger_commit(MM_USER_SHARED, 840)); /* the clone: admitted without a wait */
    charged += 840;
    /* Below one extent again (fx-hlperf3: the growth above left more). */
    int64_t above = ledger_commit_headroom() - 100;
    CHECK(above >= 0 && ledger_commit(MM_USER_SHARED, (uint32_t)above));
    charged += (uint32_t)above;
    /* Refused growth (disk full) is not anticipated for GROW_RETRY_MS: the
     * predicate never holds over a step that cannot progress. */
    disk.grow_error = -PAGER_ENOSPC;
    manager();
    CHECK(pager.grow_blocked && !pager_manager_ready(g_ticks) && !pager_manager_ready(pager.grow_retry + GROW_RETRY_MS - 1));
    pager.workers = true; wakes = irq_wakes;
    if (pager_anticipate) pager_anticipate();
    pager.workers = false;
    CHECK(irq_wakes == wakes);
    disk.grow_error = 0; g_ticks += GROW_RETRY_MS; manager(); CHECK(!pager.grow_blocked);
    /* A 32 MB VirtualAlloc (8192 pages) with 100 pages of headroom: one
     * admission, the pagefile grows by two extents first. */
    int64_t short_by = ledger_commit_headroom() - 100;
    CHECK(short_by >= 0 && ledger_commit(MM_USER_SHARED, (uint32_t)short_by));
    charged += (uint32_t)short_by;
    extents = pager.extents;
    struct uaddr u; CHECK(!ua_init(&u, &u));
    uint64_t before_commit = snapshot().commit_ram[MM_USER_PRIVATE];
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 8192 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] == before_commit + 8192 && pager.extents >= extents + 2);
    finish_process(&u);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    printf("PASS fx-commitwait anticipation: headroom below one extent wakes the manager at once (wakes=%u), "
           "the 840-page clone is admitted without a wait, the 32 MB commit grows %u extents\n",
           irq_wakes - wakes + 1, pager.extents - extents);
}
/* fx-commitwait round 2 (review F7, F8): the admission itself (ledger_admit,
 * ciuki/commit.h) wakes the manager once it leaves less than one extent of
 * headroom; the case above drives pager_anticipate directly. An invalid
 * owner is refused before any wait or wake: no growth can admit it. */
static void commit_admit_anticipates(void)
{
    start(128, 4096, 2048, false);
    manager();
    int64_t headroom = ledger_commit_headroom();
    CHECK(headroom > 2 * (int64_t)PAGER_EXTENT_SLOTS);
    uint32_t charged = (uint32_t)(headroom - 100);
    pager.workers = true; unsigned wakes = irq_wakes;
    CHECK(ledger_admit(MM_USER_SHARED, charged, false) && ledger_commit_headroom() == 100);
    CHECK(irq_wakes == wakes + 1);
    CHECK(!ledger_admit(MM_OWNERS, 1, true) && irq_wakes == wakes + 1 && ledger_commit_headroom() == 100);
    pager.workers = false;
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    printf("PASS fx-commitwait admission: ledger_admit wakes the manager below one extent of headroom, "
           "an invalid owner is refused without a wait\n");
}
/* The growable part of commit: exactly what grow_one will publish before
 * the disk reserve (max(16 MiB, 5 %)) or the extent limit stops it; zero
 * while growth is blocked or the disk was never sampled. */
static void commit_growable(void)
{
    CHECK(pager_growable_pages);
    if (!pager_growable_pages) return;
    const uint64_t free_mib[] = { 300, 2048 };
    for (unsigned c = 0; c < 2; c++) {
        start(128, 4096, free_mib[c], false);
        manager();
        uint64_t f = disk.free_bytes, reserve = disk_reserve(disk.capacity);
        uint32_t expected = 0;
        for (uint32_t x = pager.extents; x < PAGER_MAX_EXTENTS && f >= reserve + PAGER_EXTENT_BYTES; x++) {
            f -= PAGER_EXTENT_BYTES; expected += PAGER_EXTENT_SLOTS;
        }
        uint32_t growable = pager_growable_pages(), capacity = pager.capacity;
        CHECK(growable == expected && growable);
        pager.want = PAGER_MAX_EXTENTS;
        for (unsigned i = 0; i < 2 * PAGER_MAX_EXTENTS && !pager.grow_blocked && pager.extents < PAGER_MAX_EXTENTS; i++) {
            g_ticks += 1000; manager();
            CHECK(pager_growable_pages() == expected - (pager.capacity - capacity)); /* follows each growth */
        }
        CHECK(pager.capacity - capacity == growable);
        CHECK(!pager_growable_pages());
        pager.want = 0;
        printf("PASS fx-commitwait growable pagefile (%llu MiB free): %u pages promised, %u published before %s\n",
               (unsigned long long)free_mib[c], growable, pager.capacity - capacity,
               pager.grow_blocked ? "the disk reserve" : "the extent limit");
    }
}
/* fx-commitwait round 2 (review F6): early after boot FAT's free-cluster
 * count is still running and vfs_free_space answers an upper bound. Call 76
 * must not count pagefile extents the disk may not hold: the growable part
 * is 0 before the first sample and while the count is not final, and is
 * counted within PAGER_SPACE_RETRY_MS once it is. */
static void commit_growable_counting(void)
{
    if (!pager_growable_pages) return;
    start(128, 4096, 2048, false);
    pager_reset();
    disk.counting = true;
    CHECK(!pager_attach(&counting, &disk));
    pager_bootstrap_complete();
    CHECK(!pager_growable_pages()); /* never sampled */
    manager();                      /* opens the store */
    manager();                      /* samples: an upper bound only */
    CHECK(pager.opened && pager.state == PAGER_ACTIVE && !pager_growable_pages());
    g_ticks += PAGER_SPACE_RETRY_MS; manager();
    CHECK(!pager_growable_pages()); /* still counting */
    disk.counting = false;
    manager();                      /* within PAGER_SPACE_RETRY_MS: not sampled again yet */
    CHECK(!pager_growable_pages());
    g_ticks += PAGER_SPACE_RETRY_MS; manager();
    uint32_t growable = pager_growable_pages();
    CHECK(growable > 0 && growable % PAGER_EXTENT_SLOTS == 0);
    printf("PASS fx-commitwait growable pagefile while FAT counts: 0 before the first sample and while the free "
           "count is a bound, %u pages %u ms after it is final\n", growable, PAGER_SPACE_RETRY_MS);
}
/* ---- fx-pagergrow: the boot-187 shape ----
 * T23 boot 187 (Half-Life, Pentium III 1 GHz, 512 MB, 60 GB disk with
 * 57.8 GB free): every 16 MB growth of the swap file stalled each
 * VirtualAlloc and VirtualFree of the game's four threads for 0.62-1.51 s
 * (syscall-slow ... wait=thread). The thread that needed the growth slept
 * in its VirtualAlloc(MEM_COMMIT) under ua_w32_change's whole-space
 * mutation pin, and every other address-space call of the process waited
 * for that pin (wait_metadata). The model: thread A commits regions that
 * need one, two and one extents (the load's growths 6, 7+8 and 9); at each
 * of A's sleeps the other three threads (VirtualFree/recommit of a heap,
 * VirtualAlloc(MEM_RESERVE)/release, a syscall record pin and a small
 * commit within the headroom) run before and after the manager's 10 ms
 * step. A thread that would sleep is blocked (wait_metadata sleeps before
 * it changes anything) and retried at the next opportunity. A growth costs
 * 540 ms of manager time, boot 187's launch figure (two extents in
 * 1078 ms), so the shape holds whatever the disk path costs. */
#define HL_THREADS 3u
struct hl_thread { struct task task; unsigned step; uint64_t asked; uint32_t base, max_wait, ops, blocked; };
static struct hl_thread hl[HL_THREADS];
static struct uaddr *hl_space;
static struct task *hl_running;
static jmp_buf hl_jump;
static void hl_region(struct uaddr *u, uint32_t base, uint32_t bytes)
{
    CHECK(!ua_map_at(u, base, bytes, 0, PROT_READ | PROT_WRITE | PROT_EXEC, UA_W32, 0));
    struct ua_extent *e = ua_find(u, base);
    e->w32_allocation = base; e->w32_allocation_protect = W32_PAGE_READWRITE;
    e->w32_state = W32_MEM_RESERVE; e->w32_type = W32_MEM_PRIVATE;
}
static int hl_commit(struct uaddr *u, uint32_t base, uint32_t pages)
{ return ua_w32_change(u, base, pages * PAGE_SIZE, W32_VM_ALLOC, W32_PAGE_READWRITE, PROT_READ | PROT_WRITE, false); }
static int hl_op(struct hl_thread *t)
{
    struct uaddr *u = hl_space;
    switch ((t - hl) * 4 + t->step % 4) {
    case 0: case 2: return ua_w32_change(u, t->base, 16 * PAGE_SIZE, W32_VM_FREE, 0, 0, false); /* heap decommit */
    case 1: case 3: return hl_commit(u, t->base, 16);                                    /* recommit (spares) */
    case 4: case 6: hl_region(u, t->base, 16 * PAGE_SIZE); return 0;                      /* MEM_RESERVE */
    case 5: case 7: return ua_w32_release(u, t->base, false);                            /* MEM_RELEASE */
    case 9: return hl_commit(u, t->base + 4 * PAGE_SIZE, 4);                             /* small commit */
    case 11: return ua_w32_change(u, t->base + 4 * PAGE_SIZE, 4 * PAGE_SIZE, W32_VM_FREE, 0, 0, false);
    default: { /* WaitForSingleObject/SetFilePointer: the syscall record pin */
        struct ua_pin pin;
        int err = ua_pin(u, &pin, t->base + 64, 32, true);
        if (!err) ua_unpin(u, &pin);
        return err;
    } }
}
static void hl_attempt(struct hl_thread *t)
{
    struct task *saved = g_current;
    if (!t->asked) t->asked = g_ticks;
    g_current = &t->task; hl_running = &t->task;
    if (setjmp(hl_jump)) { g_current = saved; hl_running = 0; t->blocked++; return; }
    int err = hl_op(t);
    hl_running = 0; g_current = saved;
    CHECK(!err);
    uint32_t wait = (uint32_t)(g_ticks - t->asked);
    if (wait > t->max_wait) t->max_wait = wait;
    t->asked = 0; t->step++; t->ops++;
}
static void hl_others(void) { for (unsigned i = 0; i < HL_THREADS; i++) hl_attempt(&hl[i]); }
static void hl_sleep(void)
{
    if (hl_running) longjmp(hl_jump, 1); /* the other thread would wait: blocked */
    hl_others(); /* their calls at the moment thread A sleeps */
    drive();     /* 10 ms: the manager's step (a growth adds disk.grow_ms) */
    hl_others(); /* and after it */
}
static void boot187_shape(void)
{
    start(512, 61440, 59187, false);
    disk.grow_ms = 540;
    struct uaddr u; CHECK(!ua_init(&u, &u)); u.win32 = true; hl_space = &u;
    struct task a = { .id = 91, .name = "hl" };
    static const uint32_t ids[HL_THREADS] = { 94, 95, 96 };
    static const uint32_t bases[HL_THREADS] = { 0x20000000u, 0x21000000u, 0x22000000u };
    memset(hl, 0, sizeof(hl));
    for (unsigned i = 0; i < HL_THREADS; i++) {
        hl[i].task.id = ids[i]; memcpy(hl[i].task.name, "hl", 3); hl[i].base = bases[i];
    }
    g_current = &a;
    hl_region(&u, bases[0], 64 * PAGE_SIZE); CHECK(!hl_commit(&u, bases[0], 16));
    hl_region(&u, bases[2], 16 * PAGE_SIZE); CHECK(!hl_commit(&u, bases[2], 1));
    /* Growths 6, 7+8 and 9 of the level load: 15, 31 and 15 MiB commits. */
    static const uint32_t need[3] = { 1, 2, 1 };
    static const uint32_t regions[3] = { 0x10000000u, 0x12000000u, 0x15000000u };
    uint64_t baseline = snapshot().commit_ram[MM_USER_PRIVATE];
    uint32_t charged = 0, committed = 0, worst_other = 0, worst_a_extra = 0;
    for (unsigned k = 0; k < 3; k++) {
        uint32_t pages = need[k] * PAGER_EXTENT_SLOTS - 256;
        hl_region(&u, regions[k], need[k] * PAGER_EXTENT_BYTES);
        /* The commit headroom just before the burst: 100 pages. */
        int64_t headroom = ledger_commit_headroom();
        CHECK(headroom >= 100);
        CHECK(ledger_commit(MM_USER_SHARED, (uint32_t)(headroom - 100)));
        charged += (uint32_t)(headroom - 100);
        for (unsigned i = 0; i < HL_THREADS; i++) hl[i].max_wait = 0, hl[i].blocked = 0;
        uint32_t extents = pager.extents, ops = hl[0].ops + hl[1].ops + hl[2].ops;
        memory_sleep = hl_sleep;
        uint64_t t0 = g_ticks;
        CHECK(!hl_commit(&u, regions[k], pages));
        uint32_t a_wait = (uint32_t)(g_ticks - t0);
        for (unsigned i = 0; i < HL_THREADS; i++) if (hl[i].asked) hl_attempt(&hl[i]); /* pending at A's return */
        memory_sleep = drive;
        committed += pages;
        CHECK(!hl[0].asked && !hl[1].asked && !hl[2].asked);
        uint32_t other = 0, blocked = 0;
        for (unsigned i = 0; i < HL_THREADS; i++) { if (hl[i].max_wait > other) other = hl[i].max_wait; blocked += hl[i].blocked; }
        uint32_t ran = hl[0].ops + hl[1].ops + hl[2].ops - ops;
        printf("TRACE fx-pagergrow boot-187 growth %u: A committed %u pages (+%u extents) and waited %u ms; "
               "B/C/D ran %u calls, blocked %u times, longest wait %u ms\n",
               k + 1, pages, pager.extents - extents, a_wait, ran, blocked, other);
        if (other > worst_other) worst_other = other;
        /* A waits for its own extents only. fx-hlperf3: all of them come in
         * one growth behind one barrier (grow_ms), however many it needs. */
        CHECK(pager.extents >= extents + need[k]);
        CHECK(a_wait >= disk.grow_ms && a_wait <= disk.grow_ms + 20);
        if (a_wait - disk.grow_ms > worst_a_extra) worst_a_extra = a_wait - disk.grow_ms;
        /* None of the others waited for A's growth; they ran during it. */
        CHECK(other <= 50);
        CHECK(ran >= 2 * HL_THREADS);
        g_ticks += 300; manager();
    }
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] >= baseline + committed);
    g_current = 0;
    end_process(&u);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    disk.grow_ms = 0;
    printf("PASS fx-pagergrow boot-187 shape: three growths (1, 2, 1 extents needed, one 540 ms barrier each), VirtualFree, "
           "MEM_RESERVE/RELEASE, record pins and small commits of three other threads waited at most %u ms; "
           "the committing thread waited for its own extents plus at most %u ms\n", worst_other, worst_a_extra);
}
/* fx-pagergrow: growth ahead of demand. A program that commits steadily
 * (streaming a level: 64 pages every 20 ms) then commits 32 MiB in one
 * VirtualAlloc (8192 pages; boot 187 committed 16-60 MiB at once) finds the
 * slots published: the manager keeps the headroom at the low-water mark
 * (NT: growth at 90 percent of the commit limit) instead of one extent,
 * which can never hold a 32 MiB burst. A growth costs 100 ms here. */
static void grow_ahead_burst(void)
{
    start(512, 61440, 59187, false);
    disk.grow_ms = 100;
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom - 2000);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    uint64_t waited = 0;
    for (unsigned n = 0; n < 200; n++) { /* 4 s of steady commits */
        uint64_t t = g_ticks;
        CHECK(ledger_admit(MM_USER_SHARED, 64, true));
        charged += 64; waited += g_ticks - t;
        drive(); drive();
    }
    uint64_t t = g_ticks;
    CHECK(ledger_admit(MM_USER_SHARED, 8192, true));
    charged += 8192;
    uint32_t burst = (uint32_t)(g_ticks - t);
    printf("TRACE fx-pagergrow steady commits waited %llu ms in total; the 32 MiB burst waited %u ms (extents=%u headroom before=%lld)\n",
           (unsigned long long)waited, burst, pager.extents, (long long)(ledger_commit_headroom() + 8192));
    CHECK(!burst && !waited);
#ifdef PAGER_AHEAD_EXTENTS
    CHECK(pager.stats.ahead_grows > 0);
    /* At the mark the growth stops. fx-hlperf3: one growth also covers the
     * commit rise of the last PAGER_RATE_WINDOW_MS, so the headroom settles
     * above the mark by at most one capped step and one extent, and once the
     * charge is flat for a window nothing more grows. */
    for (unsigned n = 0; n < 64; n++) drive();
    int64_t settled = ledger_commit_headroom(), low = low_water();
    CHECK(settled >= low && settled < low + (int64_t)(PAGER_GROW_MAX_EXTENTS + 1) * PAGER_EXTENT_SLOTS);
    unsigned flat = (unsigned)pager.stats.grows;
    for (unsigned n = 0; n < 2 * PAGER_RATE_WINDOW_MS / 10; n++) drive();
    CHECK(pager.stats.grows == flat && ledger_commit_headroom() == settled);
    unsigned grows = (unsigned)pager.stats.grows;
    /* Hysteresis: after an idle period the store shrinks only above the mark plus one extent. */
    ledger_promise(MM_USER_SHARED, 0, -8192); charged -= 8192;
    g_ticks += PAGER_SHRINK_IDLE_MS + 1;
    for (unsigned n = 0; n < 2 * PAGER_MAX_EXTENTS; n++) { g_ticks += 1000; manager(); }
    int64_t after = ledger_commit_headroom();
    CHECK(pager.stats.grows == grows && after >= low_water() + (int64_t)PAGER_EXTENT_SLOTS - 8);
    printf("PASS fx-pagergrow growth ahead: %llu growths ahead of demand, headroom settles at %lld (mark %lld), "
           "idle shrink stops at %lld without regrowing\n", (unsigned long long)pager.stats.ahead_grows,
           (long long)settled, (long long)low, (long long)after);
#endif
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    disk.grow_ms = 0;
}
/* fx-pagergrow: a commit wait ends as soon as its own pages are there:
 * here another thread's VirtualFree gives 4096 pages back during the first
 * sleep while the manager is stalled. Before fx-pagergrow the waiter slept
 * on until the extent it had asked for came (or 10 s passed). */
static uint32_t give_back;
static void give_back_sleep(void)
{
    g_ticks += 10;
    if (give_back) { ledger_promise(MM_USER_SHARED, 0, -(int32_t)give_back); give_back = 0; }
}
static void wait_covered(void)
{
    start(512, 61440, 59187, false);
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    uint32_t extents = pager.extents;
    memory_sleep = give_back_sleep; give_back = 4096; charged -= 4096;
    uint64_t t = g_ticks;
    CHECK(pager_commit_wait(4000));
    uint32_t waited = (uint32_t)(g_ticks - t);
    memory_sleep = drive;
    printf("TRACE fx-pagergrow covered wait: %u ms, extents %u->%u\n", waited, extents, pager.extents);
    CHECK(waited <= 20 && pager.extents == extents && !give_back);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    printf("PASS fx-pagergrow wait: a commit wait whose pages another thread gave back ends at the next tick (%u ms)\n", waited);
}
#ifdef PAGER_AHEAD_EXTENTS
/* fx-pagergrow: growth ahead of demand runs only while the disk can hold
 * the next extent above its reserve; it never leaves the manager blocked
 * (GROW_RETRY_MS) in front of a growth an admission needs, and the
 * fx-commitwait refusal is unchanged once the disk is full. */
static void grow_ahead_limits(void)
{
    /* 240 MiB free on a 4 GiB disk (reserve 204.8 MiB): the first extent
     * and one more fit, the low-water mark (two extents or more) does not. */
    start(512, 4096, 240, false);
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    for (unsigned n = 0; n < 64; n++) { g_ticks += 1000; manager(); }
    CHECK(pager.extents == 2 && ledger_commit_headroom() < low_water());
    CHECK(!pager_growable_pages() && !pager.grow_blocked && !pager.stats.grow_failures && !pager.stats.ahead_grows);
    CHECK(!pager_manager_ready(g_ticks));
    uint64_t t = g_ticks;
    CHECK(!ledger_admit(MM_USER_SHARED, (uint32_t)ledger_commit_headroom() + 1, true));
    uint32_t refused = (uint32_t)(g_ticks - t);
    CHECK(pager.extents == 2 && pager.grow_blocked && refused <= 20);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    printf("PASS fx-pagergrow limits: no growth ahead without room above the disk reserve (manager idle, never blocked), "
           "an admission the disk cannot hold is refused after %u ms\n", refused);
}
/* fx-pagergrow round 2 (review r1 finding 2): a refused growth ahead of
 * demand backs off only the ahead attempts. It never sets grow_blocked: the
 * growable space (call 76) stays reported and an admission that needs a
 * growth during the back-off gets its own attempt at once (round 1 refused
 * it for GROW_RETRY_MS). Repeated ahead refusals (a volume left read-only)
 * back off 30 s, 60 s, 120 s ... up to AHEAD_RETRY_MAX_MS. */
static void grow_ahead_retry(void)
{
    start(512, 61440, 59187, false);
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom - (int64_t)PAGER_EXTENT_SLOTS - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    CHECK(ledger_commit_headroom() >= (int64_t)PAGER_EXTENT_SLOTS && ledger_commit_headroom() < low_water());
    uint32_t extents = pager.extents, growable = pager_growable_pages();
    disk.grow_error = -PAGER_EIO;
    g_ticks += 1000; manager();
    CHECK(pager.extents == extents && pager.stats.grow_failures == 1 && !pager.stats.ahead_grows);
    CHECK(!pager.grow_blocked && pager_growable_pages() == growable && growable);
    disk.grow_error = 0;
    for (unsigned n = 0; n < 20; n++) { g_ticks += 1000; manager(); }
    CHECK(pager.extents == extents && pager.stats.grow_failures == 1 && !pager.stats.ahead_grows); /* backing off */
    /* A needed admission during the back-off grows on its own, at once. */
    uint32_t need = (uint32_t)ledger_commit_headroom() + 1;
    uint64_t t = g_ticks;
    CHECK(ledger_admit(MM_USER_SHARED, need, true));
    uint32_t needed_ms = (uint32_t)(g_ticks - t);
    /* fx-hlperf3: the waiter's growth also restores the mark (one barrier). */
    CHECK(pager.extents >= extents + 1 && needed_ms <= 20 && pager.stats.commit_growths >= 1);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)need);
    int64_t above = ledger_commit_headroom() - (int64_t)PAGER_EXTENT_SLOTS - 100;
    if (above > 0) { CHECK(ledger_commit(MM_USER_SHARED, (uint32_t)above)); charged += (uint32_t)above; }
    CHECK(ledger_commit_headroom() >= (int64_t)PAGER_EXTENT_SLOTS && ledger_commit_headroom() < low_water());
    /* Persistent refusal of the ahead attempts: 0, 30, 90, 210 and 450 s in
     * ten minutes (round 1: one every 30 s, 20 of them). */
    disk.grow_error = -PAGER_EIO;
    uint64_t failures = pager.stats.grow_failures;
    extents = pager.extents;
    for (unsigned n = 0; n < 600; n++) {
        g_ticks += 1000; manager();
        CHECK(!pager.grow_blocked && pager_growable_pages());
    }
    unsigned refused = (unsigned)(pager.stats.grow_failures - failures);
    printf("TRACE fx-pagergrow ahead back-off: %u refused ahead attempts in 600 s, backoff now %u ms\n", refused,
           pager.ahead_backoff);
    CHECK(refused == 5 && pager.extents == extents && pager.ahead_backoff == AHEAD_RETRY_MAX_MS);
    /* A needed admission still makes its own attempt, and its refusal is
     * the fx-commitwait one (same error, growth then blocked). */
    t = g_ticks;
    CHECK(!ledger_admit(MM_USER_SHARED, (uint32_t)ledger_commit_headroom() + 1, true));
    CHECK(pager.grow_blocked && g_ticks - t <= 20 && pager.stats.grow_failures == failures + refused + 1);
    disk.grow_error = 0;
    g_ticks += AHEAD_RETRY_MAX_MS; manager(); /* both blocks over: the next attempt grows and resets them */
    CHECK(pager.extents >= extents + 1 && !pager.grow_blocked && !pager.ahead_blocked && !pager.ahead_backoff);
    printf("PASS fx-pagergrow ahead retry: a refused growth ahead of demand backs off only the ahead attempts "
           "(growable space kept, %u refusals in 600 s), a needed admission grows on its own after %u ms\n",
           refused, needed_ms);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
}
#endif
/* ---- fx-pagergrow round 2 (review r1 findings 1, 3, 5) ---- */
/* Finding 1: a commit wait that ends because another thread released
 * commitment leaves no want behind. Round 1 kept want = extents + 1: the
 * manager then grew an extent nobody needed (reason=commit) and the store
 * could not shrink below it. Two cases: the manager runs after the release
 * and before the waiter (no growth for a covered waiter), and the waiter
 * leaves first (no growth afterwards, the file stays at its minimum). */
static uint32_t release_pages;
static void release_then_manager(void)
{
    g_ticks += 10;
    if (release_pages) { ledger_promise(MM_USER_SHARED, 0, -(int32_t)release_pages); release_pages = 0; }
    manager(); /* the manager runs before the waiter checks again */
}
static void wait_leaves_no_want(void)
{
    start(512, 61440, 59187, false);
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    uint32_t extents = pager.extents;
    uint64_t grows = pager.stats.grows;
    /* Enough comes back for the waiter and above the low-water mark. */
    release_pages = (uint32_t)low_water() + PAGER_EXTENT_SLOTS; charged -= release_pages;
    memory_sleep = release_then_manager;
    CHECK(pager_commit_wait(4000));
    memory_sleep = drive;
    printf("TRACE fx-pagergrow covered waiter: extents %u->%u, growths %llu\n", extents, pager.extents,
           (unsigned long long)(pager.stats.grows - grows));
    CHECK(pager.extents == extents && pager.stats.grows == grows && !release_pages);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    /* The waiter leaves first; then everything is released. */
    start(512, 61440, 59187, false);
    headroom = ledger_commit_headroom();
    charged = (uint32_t)(headroom - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    extents = pager.extents; grows = pager.stats.grows;
    memory_sleep = give_back_sleep; give_back = 4096; charged -= 4096;
    CHECK(pager_commit_wait(4000));
    memory_sleep = drive;
    CHECK(pager.want == 0);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    for (unsigned n = 0; n < 200; n++) { g_ticks += 1000; manager(); }
    printf("TRACE fx-pagergrow 200 s after the covered wait and the release: extents=%u want=%u growths=%llu\n",
           pager.extents, pager.want, (unsigned long long)(pager.stats.grows - grows));
    CHECK(pager.want == 0 && pager.extents == extents && pager.stats.grows == grows);
    CHECK(ledger_reconcile());
    printf("PASS fx-pagergrow covered wait: no growth for a waiter whose pages came back, no want left after it "
           "(extents stay %u)\n", extents);
}
/* Finding 3: a waiter that registers while a growth runs, which then fails,
 * ends at the refusal (stamped when the growth ended), not at its 10 s
 * deadline. With a growth ahead of demand that fails, the waiter's own
 * growth runs next. */
static struct grow_wait mid_wait;
static bool mid_listed;
static void register_mid_growth(void)
{
    disk.grow_hook = 0;
    g_ticks += 30; /* 30 ms into the growth */
    mid_wait = (struct grow_wait){ .pages = (uint32_t)ledger_commit_headroom() + 100, .want = pager.extents + 1,
                                   .start = g_ticks };
    if (mid_listed) { mid_wait.next = pager.waiting; pager.waiting = &mid_wait; waiters_update(); }
}
static void wait_during_failed_growth(void)
{
    /* A needed growth (headroom below one extent) fails 90 ms after it began. */
    start(512, 61440, 59187, false);
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    uint32_t extents = pager.extents;
    disk.grow_ms = 60; disk.grow_error = -PAGER_EIO; disk.grow_hook = register_mid_growth; mid_listed = false;
    g_ticks += 1000; manager();
    CHECK(pager.grow_blocked && pager.extents == extents && mid_wait.start);
    uint64_t t = g_ticks;
    while (!grow_done(&mid_wait) && g_ticks - mid_wait.start < PAGER_COMMIT_WAIT_MS) drive();
    uint32_t after = (uint32_t)(g_ticks - t);
    printf("TRACE fx-pagergrow waiter registered 30 ms into a needed growth that failed: ended %u ms after the "
           "refusal\n", after);
    CHECK(!after);
    disk.grow_error = 0; disk.grow_ms = 0;
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    /* A growth ahead of demand fails while a waiter registers: the waiter's
     * own growth runs at the next step (finding 2's rule). */
    start(512, 61440, 59187, false);
    headroom = ledger_commit_headroom();
    charged = (uint32_t)(headroom - (int64_t)PAGER_EXTENT_SLOTS - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    extents = pager.extents;
    disk.grow_ms = 60; disk.grow_error = -PAGER_EIO; disk.grow_hook = register_mid_growth; mid_listed = true;
    g_ticks += 1000; manager();
    CHECK(pager.extents == extents && !pager.grow_blocked && pager.ahead_blocked && !grow_done(&mid_wait));
    disk.grow_error = 0;
    t = g_ticks;
    while (!grow_done(&mid_wait) && g_ticks - mid_wait.start < PAGER_COMMIT_WAIT_MS) drive();
    after = (uint32_t)(g_ticks - t);
    waiter_leave(&mid_wait);
    printf("TRACE fx-pagergrow waiter registered 30 ms into a growth ahead of demand that failed: its own growth "
           "ended the wait %u ms later\n", after);
    /* fx-hlperf3: its growth adds the waiter's extent and the mark (one barrier). */
    CHECK(pager.extents >= extents + 1 && after <= 10 + 60 && !pager.waiting && !pager.want);
    disk.grow_ms = 0;
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    printf("PASS fx-pagergrow failed growth: a waiter that registered during it ends at the refusal (needed growth) "
           "or gets its own growth next (growth ahead of demand)\n");
}
/* Finding 5 (round 1 review): shutdown and a growth under way. */
static int mid_shutdown;
static void shutdown_mid_growth(void)
{
    disk.grow_hook = 0;
    void (*saved)(void) = memory_sleep;
    memory_sleep = stalled_manager;
    mid_shutdown = pager_shutdown();
    memory_sleep = saved;
}
static void quiesce_mid_growth(void) { disk.grow_hook = 0; pager.state = PAGER_QUIESCED; publish(); }
static void shutdown_during_growth(void)
{
    start(512, 61440, 59187, false);
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    uint32_t extents = pager.extents;
    /* The shutdown waits for the growth (bounded by DRAIN_MS: a growth that
     * never ends refuses the shutdown, as in-flight page I/O does); the file
     * is not closed under it. */
    disk.grow_hook = shutdown_mid_growth; mid_shutdown = 1;
    uint64_t t = g_ticks;
    g_ticks += 1000; manager();
    printf("TRACE fx-pagergrow shutdown during a growth: result=%d after %llu ms, detached=%u, extents %u->%u\n",
           mid_shutdown, (unsigned long long)(g_ticks - t - 1000), disk.detached ? 1u : 0u, extents, pager.extents);
    CHECK(mid_shutdown == -PAGER_EBUSY && !disk.detached && pager.state == PAGER_ACTIVE);
    CHECK(pager.extents >= extents + 1); /* fx-hlperf3: one growth, possibly several extents */
    /* A store quiesced while it grows publishes nothing; resumed, it maps
     * the extents the file already holds without a new allocation. */
    extents = pager.extents;
    uint32_t disk_extents = disk.extents;
    charged += (uint32_t)ledger_commit_headroom() - 100;
    CHECK(ledger_commit(MM_USER_SHARED, (uint32_t)ledger_commit_headroom() - 100));
    disk.grow_hook = quiesce_mid_growth;
    g_ticks += 1000; manager();
    uint32_t held = disk.extents - disk_extents;
    CHECK(pager.extents == extents && held >= 1 && pager.state == PAGER_QUIESCED);
    CHECK(!pager.grow_blocked && !pager.growing);
    CHECK(!pager_resume() && pager.state == PAGER_ACTIVE);
    unsigned reserves = reserve_calls;
    g_ticks += 1000; manager();
    CHECK(pager.extents >= extents + 1 && pager.extents - extents <= PAGER_GROW_MAX_EXTENTS);
    CHECK(pager.extents - extents > held ? reserve_calls == reserves + 1 && disk.extents == pager.extents
                                         : reserve_calls == reserves && disk.extents == disk_extents + held);
    CHECK(!pager_shutdown() && disk.detached);
    CHECK(!pager_resume() && pager.state == PAGER_ACTIVE);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    printf("PASS fx-pagergrow shutdown: waits for a growth under way before closing the file; a growth that ends "
           "after the quiesce publishes nothing and the resumed store maps it without a new allocation\n");
}
/* Review r1 finding 6: the redo when another thread changes the range
 * during the wait. A's VirtualAlloc(MEM_COMMIT) needs a growth; while it
 * waits (no pin held), thread B commits part of the range (within the
 * headroom), or releases the whole reservation. */
static struct uaddr *redo_space;
static uint32_t redo_base, redo_op;
static int redo_result;
static void redo_other(void)
{
    if (redo_space) {
        struct task *saved = g_current;
        g_current = &task_b;
        redo_result = redo_op == W32_VM_ALLOC ?
            ua_w32_change(redo_space, redo_base + PAGE_SIZE, 16 * PAGE_SIZE, W32_VM_ALLOC, W32_PAGE_READWRITE,
                          PROT_READ | PROT_WRITE, false) :
            ua_w32_release(redo_space, redo_base, false);
        g_current = saved;
        redo_space = 0;
    }
    drive();
}
static void redo_range_changed(void)
{
    for (unsigned k = 0; k < 2; k++) {
        start(512, 61440, 59187, false);
        struct uaddr u; CHECK(!ua_init(&u, &u)); u.win32 = true;
        struct task a = { .id = 97, .name = "hl" };
        g_current = &a;
        uint32_t base = 0x30000000u, pages = PAGER_EXTENT_SLOTS;
        hl_region(&u, base, pages * PAGE_SIZE);
        int64_t headroom = ledger_commit_headroom();
        uint32_t charged = (uint32_t)(headroom - 100);
        CHECK(ledger_commit(MM_USER_SHARED, charged));
        uint64_t before = snapshot().commit_ram[MM_USER_PRIVATE];
        redo_space = &u; redo_base = base; redo_op = k ? 0 : W32_VM_ALLOC; redo_result = -1;
        memory_sleep = redo_other;
        int err = hl_commit(&u, base, pages);
        memory_sleep = drive;
        uint64_t after = snapshot().commit_ram[MM_USER_PRIVATE];
        printf("TRACE fx-pagergrow redo after %s during the wait: result=%d other=%d private %+lld pages\n",
               k ? "a release" : "a partial commit", err, redo_result, (long long)(after - before));
        CHECK(!redo_result && !redo_space);
        if (!k) {
            /* Both commits count once: the range is committed as one. */
            CHECK(!err && after == before + pages);
            struct ua_extent *e = ua_find(&u, base);
            CHECK(e && e->w32_state == W32_MEM_COMMIT && e->base == base && e->end == base + pages * PAGE_SIZE);
        } else {
            /* The reservation is gone: CONFLICTING_ADDRESSES, nothing charged. */
            CHECK(err == -EEXIST && after == before && !ua_find(&u, base));
        }
        g_current = 0;
        end_process(&u);
        ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
        CHECK(ledger_reconcile());
    }
    puts("PASS fx-pagergrow redo: a commit that waited without its pin is repeated on the range as it is now "
         "(a partial commit by another thread charged once; a released reservation is CONFLICTING_ADDRESSES, "
         "nothing charged)");
}
/* ---- fx-hlperf3: growth without stalls ----
 * T23 boot 197 (Half-Life's first load, upd14j): eight growths of one
 * 16 MiB extent ahead of demand, 506-960 ms each (8.9 s in total), and two
 * commits waited 295 and 565 ms. A growth's cost is its one barrier queued
 * behind the game's own I/O (fx-hlperf2: 652 ms in the T23 volume model,
 * tests/host/fs/test_pagergrow.c), so the number of growths is the cost.
 * The load: the game streams 1 MiB commits every 50 ms (20 MiB/s) and makes
 * two large VirtualAllocs, 48 MiB 3.5 s in and 40 MiB 5.5 s in (boot 187:
 * 16-60 MiB in one call), 192 MiB in all, from 64 MiB above the low-water
 * mark: 128 MiB of it beyond the mark, eight extents of the one-extent
 * rule. While the manager waits for a barrier the game keeps committing
 * from the headroom (the growth hook); a commit the headroom cannot hold is
 * blocked from its due time until it is admitted, as pager_commit_wait
 * would hold it, and the commits after it wait behind it. */
#define LOAD_STEP_MS 50u
#define LOAD_STEP_PAGES 256u
#define LOAD_STEPS 104u
#define LOAD_BURSTS 2u
#define LOAD_GROW_MS 652u
/* A growth's cost split from the T23 volume model (test_pagergrow.c,
 * every flush behind 200 ms of game I/O): one extent 675 ms, seven 1093 ms
 * behind the same one barrier (eight: 1763 ms, the cache drains once more
 * at its ordered write limit): about 606 ms per barrier and 69 ms per
 * extent, scaled to the 652 ms growth above. One barrier holds
 * PAGER_GROW_MAX_EXTENTS extents with the cache at its 1 MiB dirty budget. */
#define LOAD_EXTENT_MS 66u
#define LOAD_BARRIER_MS (LOAD_GROW_MS - LOAD_EXTENT_MS)
static const struct { uint32_t ms, pages; } load_burst[LOAD_BURSTS] = { { 3500, 48u << 8 }, { 5500, 40u << 8 } };
static struct {
    uint64_t t0, blocked_due;
    unsigned next, bursts;
    bool blocked;
    uint32_t charged, during_growth;
} load;
static bool load_next(uint64_t *due, uint32_t *pages, bool *burst)
{
    uint64_t steady = load.t0 + (uint64_t)load.next * LOAD_STEP_MS;
    if (load.bursts < LOAD_BURSTS) {
        uint64_t big = load.t0 + load_burst[load.bursts].ms;
        if (load.next >= LOAD_STEPS || big <= steady) {
            *due = big; *pages = load_burst[load.bursts].pages; *burst = true; return true;
        }
    }
    if (load.next >= LOAD_STEPS) return false;
    *due = steady; *pages = LOAD_STEP_PAGES; *burst = false; return true;
}
static void load_take(bool burst, uint32_t pages)
{
    if (burst) load.bursts++; else load.next++;
    load.charged += pages;
}
/* Manager context, at the start of a growth's barrier: the commits due
 * before it ends, from the headroom, until one does not fit. */
static void load_during_growth(void)
{
    uint64_t end = g_ticks + disk.hook_ms, due; uint32_t pages; bool burst;
    while (!load.blocked && load_next(&due, &pages, &burst) && due < end) {
        if (!ledger_commit(MM_USER_SHARED, pages)) { load.blocked = true; load.blocked_due = due; break; }
        load_take(burst, pages); load.during_growth++;
    }
}
struct load_result { unsigned growths, extents, waits, late; uint32_t max_wait, total_wait, max_late, max_grow_extents; uint64_t reserves; };
static struct load_result load_run(const struct pager_backend *backend, const char *name)
{
    start_backend = backend; start(512, 61440, 59187, false); start_backend = &fake;
    disk.grow_ms = LOAD_BARRIER_MS; disk.extent_ms = LOAD_EXTENT_MS; disk.barrier_extents = PAGER_GROW_MAX_EXTENTS;
    /* RAM still holds 64 MiB above the mark; the rate samples see a flat
     * charge before the load starts. */
    int64_t headroom = ledger_commit_headroom(), low = low_water();
    CHECK(headroom > low + 16384);
    uint32_t pre = (uint32_t)(headroom - (low + 16384));
    CHECK(ledger_commit(MM_USER_SHARED, pre));
    for (unsigned n = 0; n < 50; n++) drive();
    unsigned grows = (unsigned)pager.stats.grows, extents = pager.extents, reserves = reserve_calls;
    memset(&load, 0, sizeof(load)); load.t0 = g_ticks;
    disk.grow_hook = load_during_growth;
    struct load_result r = { 0 };
    uint64_t due, free_at = 0; uint32_t pages; bool burst;
    while (load_next(&due, &pages, &burst)) {
        /* A growth inside drive() may take this commit (load_during_growth). */
        if (g_ticks < due) { drive(); continue; }
        /* Issued when due, or when the thread finished its previous commit;
         * a commit the growth hook could not admit was issued when due. */
        uint64_t issued = load.blocked ? load.blocked_due : due > free_at ? due : free_at;
        load.blocked = false;
        CHECK(ledger_admit(MM_USER_SHARED, pages, true));
        load_take(burst, pages);
        free_at = g_ticks;
        /* wait: the commit itself waited for a growth (a [pager] commit-wait
         * of at least PAGER_WAIT_RECORD_MS); late: the thread ran behind an
         * earlier commit's wait. */
        uint32_t wait = (uint32_t)(g_ticks - issued), late = (uint32_t)(issued - due);
        if (wait >= PAGER_WAIT_RECORD_MS) { r.waits++; r.total_wait += wait; }
        if (wait > r.max_wait) r.max_wait = wait;
        if (late) r.late++;
        if (late > r.max_late) r.max_late = late;
        if (pager.stats.last_grow_extents > r.max_grow_extents) r.max_grow_extents = pager.stats.last_grow_extents;
    }
    disk.grow_hook = 0;
    /* The growths the load set off, also those still under way after it. */
    for (unsigned n = 0; n < 1000; n++) drive();
    r.growths = (unsigned)pager.stats.grows - grows;
    r.extents = pager.extents - extents;
    r.reserves = reserve_calls - reserves;
    printf("TRACE fx-hlperf3 %s: 192 MiB load (128 MiB beyond the mark), %u growths (%u extents, at most %u at once, "
           "%llu reserve barriers), %u commits waited for a growth (>= %u ms), longest %u ms, %u ms in all; %u commits "
           "ran late behind them (at most %u ms); %u commits ran during growths; headroom 10 s later %lld (mark %lld)\n",
           name, r.growths, r.extents, r.max_grow_extents, (unsigned long long)r.reserves, r.waits,
           PAGER_WAIT_RECORD_MS, r.max_wait, r.total_wait, r.late, r.max_late, load.during_growth,
           (long long)ledger_commit_headroom(), (long long)low_water());
    CHECK(load.charged == LOAD_STEPS * LOAD_STEP_PAGES + load_burst[0].pages + load_burst[1].pages);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)(pre + load.charged));
    CHECK(ledger_reconcile());
    disk.grow_ms = disk.extent_ms = disk.barrier_extents = 0;
    return r;
}
static void hl_load_growth(void)
{
    struct load_result before = load_run(&one_extent, "one extent per growth (before)");
    struct load_result after = load_run(&fake, "growth by the commit rate");
    /* The model reproduces the trial: eight growths and commit waits of
     * several hundred ms (boot 197: 295 and 565 ms). */
    CHECK(before.growths >= 8 && before.waits >= 2 && before.max_wait > LOAD_GROW_MS / 2);
    /* Directive fx-hlperf3 item 1: a 128 MiB load grows at most twice, one
     * barrier per growth, and at most one of its commits waits, for less
     * than one growth (a 48 MiB call that arrives while the first barrier
     * runs and finds less headroom than it needs). */
    CHECK(after.growths >= 1 && after.growths <= 2 && after.extents >= 8 && after.reserves <= after.growths);
    CHECK(after.waits <= 1 && after.max_wait < LOAD_GROW_MS);
    CHECK(after.total_wait < before.total_wait && after.max_late <= after.max_wait);
    printf("PASS fx-hlperf3 growth by the commit rate: a 128 MiB load grows %u times (was %u), %u commit wait of "
           "%u ms (was %u waits, %u ms in all, longest %u ms)\n", after.growths, before.growths, after.waits,
           after.max_wait, before.waits, before.total_wait, before.max_wait);
}
/* A waiting commit larger than PAGER_GROW_MAX_EXTENTS (a 200 MiB
 * VirtualAlloc with no headroom) gets all of its extents in one growth. */
static void big_waiter(void)
{
    start(512, 61440, 59187, false);
    disk.grow_ms = LOAD_BARRIER_MS; disk.extent_ms = LOAD_EXTENT_MS; disk.barrier_extents = PAGER_GROW_MAX_EXTENTS;
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    unsigned grows = (unsigned)pager.stats.grows, reserves = reserve_calls;
    uint32_t pages = 200u << 8, extents = pager.extents;
    uint64_t t = g_ticks;
    CHECK(ledger_admit(MM_USER_SHARED, pages, true));
    charged += pages;
    uint32_t waited = (uint32_t)(g_ticks - t);
    printf("TRACE fx-hlperf3 200 MiB commit without headroom: %u growth(s), extents %u->%u, %u reserve barrier(s), "
           "waited %u ms\n", (unsigned)pager.stats.grows - grows, extents, pager.extents, reserve_calls - reserves, waited);
    /* Review r1: one growth, one reservation (one barrier) per
     * PAGER_GROW_MAX_EXTENTS of it. */
    uint32_t added = pager.extents - extents;
    CHECK(pager.stats.grows == grows + 1 && added > PAGER_GROW_MAX_EXTENTS);
    CHECK(reserve_calls == reserves + (added + PAGER_GROW_MAX_EXTENTS - 1) / PAGER_GROW_MAX_EXTENTS);
    /* It waits for its own extents' reservation, as one growth of each
     * would make it wait, and for no more. */
    uint32_t cost = reserve_ms(added);
    CHECK(waited >= cost && waited <= cost + 20);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    disk.grow_ms = disk.extent_ms = disk.barrier_extents = 0;
    puts("PASS fx-hlperf3 big commit: all of a waiter's extents in one growth (one reservation per 7 extents; it "
         "waits for its own extents only)");
}
/* Safety rules of fx-pagergrow with several extents: a growth stops
 * publishing at a quiesce between two backend calls (the file keeps the
 * reserved extents, the resumed store maps them without a new barrier);
 * a refused reservation publishes nothing and is a refusal; the disk
 * reserve bounds the count. */
static unsigned map_quiesce_after;
static int map_quiesce(void *ctx, uint32_t extent, struct pager_map *map)
{
    int e = d_grow(ctx, extent, map);
    if (map_quiesce_after && !--map_quiesce_after) { pager.state = PAGER_QUIESCED; publish(); }
    return e;
}
static const struct pager_backend quiescing = { .open = d_open, .grow = map_quiesce, .reserve = d_reserve,
    .shrink = d_shrink, .space = d_space, .submit = d_submit, .wait = d_wait, .cancel = d_cancel, .idle = d_idle,
    .writable = d_writable, .detach = d_detach, .reattach = d_reattach };
static void multi_extent_rules(void)
{
    start_backend = &quiescing; start(512, 61440, 59187, false); start_backend = &fake;
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    uint32_t extents = pager.extents, disk_extents = disk.extents;
    unsigned reserves = reserve_calls;
    /* Quiesced while the second extent is mapped: only the first is
     * published (a map that ends after the quiesce publishes nothing), the
     * rest stays in the file. */
    map_quiesce_after = 2;
    g_ticks += 1000; manager();
    CHECK(reserve_calls == reserves + 1 && disk.extents > disk_extents + 2);
    CHECK(pager.extents == extents + 1 && pager.state == PAGER_QUIESCED && !pager.growing && !pager.grow_blocked);
    uint32_t held = disk.extents;
    CHECK(!pager_resume() && pager.state == PAGER_ACTIVE);
    g_ticks += 1000; manager();
    /* The next growth maps the reserved extents first: no new barrier for them. */
    CHECK(pager.extents > extents + 1 && (pager.extents <= held || reserve_calls == reserves + 2));
    printf("TRACE fx-hlperf3 quiesce inside a growth: published 1 of %u reserved, resumed store at %u extents "
           "(file %u), reserve barriers %u\n", held - disk_extents, pager.extents, disk.extents,
           reserve_calls - reserves);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    /* A refused reservation publishes nothing and blocks a needed growth. */
    start(512, 61440, 59187, false);
    charged = (uint32_t)(ledger_commit_headroom() - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    extents = pager.extents; disk_extents = disk.extents;
    disk.grow_error = -PAGER_EIO;
    g_ticks += 1000; manager();
    CHECK(pager.extents == extents && disk.extents == disk_extents && pager.grow_blocked && pager.stats.grow_failures == 1);
    disk.grow_error = 0;
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    /* The disk reserve bounds the count: room for two extents above it. */
    start(512, 61440, 59187, false);
    disk.free_bytes = (uint64_t)disk_reserve(disk.capacity) + 2 * PAGER_EXTENT_BYTES + 4096;
    charged = (uint32_t)(ledger_commit_headroom() - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    extents = pager.extents;
    g_ticks += PAGER_SPACE_SAMPLE_MS + 1; manager();
    CHECK(pager.extents == extents + 2 && disk.free_bytes >= disk_reserve(disk.capacity));
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    puts("PASS fx-hlperf3 growth rules: a quiesce between two maps publishes nothing more (the resumed store maps "
         "the reserved extents first), a refused reservation is a refusal, the disk reserve bounds the count");
}

/* ---- fx-hlperf3 review r1 ----
 * Finding 1 (Medium): a multi-extent reservation that fails part-way leaves
 * the steps it accepted in the file, durable (pagefile.c extend_to takes the
 * barrier after a failed step). The pager neither mapped nor released them,
 * and on a nearly full disk every later growth was refused, because its
 * admission counts each extent it adds as new clusters, until the next
 * boot. The review's scenario: free = reserve + 4 extents + 4 KiB, a commit
 * of the headroom - 100, and a reservation that keeps 2 extents and fails;
 * k = 1: another writer takes the rest of the disk meanwhile (reserve +
 * 1 MiB left). Now the refusal gives the tail back at once, and the next
 * growth with room succeeds. */
static void partial_reservation(void)
{
    for (unsigned k = 0; k < 2; k++) {
        start(512, 61440, 59187, false);
        disk.free_bytes = disk_reserve(disk.capacity) + 4ull * PAGER_EXTENT_BYTES + 4096;
        uint32_t charged = (uint32_t)(ledger_commit_headroom() - 100);
        CHECK(ledger_commit(MM_USER_SHARED, charged));
        uint32_t extents = pager.extents;
        uint64_t failures = pager.stats.grow_failures, free_before = disk.free_bytes;
        unsigned reserves = reserve_calls, releases = disk.releases;
        CHECK(disk.extents == extents);
        disk.reserve_keep = 2; disk.reserve_fill = k != 0;
        g_ticks += 1000; manager();
        uint64_t left = k ? disk_reserve(disk.capacity) + (1u << 20) + 2ull * PAGER_EXTENT_BYTES : free_before;
        printf("TRACE fx-hlperf3 review r1 partial reservation%s: pager.extents=%u file extents=%u (before %u/%u) "
               "grow_failures=%llu blocked=%u released=%u free_mib_above_reserve=%llu\n",
               k ? " (another writer fills the disk)" : "", pager.extents, disk.extents, extents, extents,
               (unsigned long long)pager.stats.grow_failures, pager.grow_blocked ? 1u : 0u, disk.releases - releases,
               (unsigned long long)((disk.free_bytes - disk_reserve(disk.capacity)) >> 20));
        /* A refusal: nothing published, the tail released, the disk as
         * before the growth (k = 1: plus what the other writer took). */
        CHECK(reserve_calls == reserves + 1 && disk.releases == releases + 1);
        CHECK(pager.extents == extents && disk.extents == extents && disk.free_bytes == left);
        CHECK(pager.grow_blocked && pager.stats.grow_failures == failures + 1 && !pager.growing);
        /* The retry has room: before the fix every retry was refused. */
        g_ticks += GROW_RETRY_MS; manager();
        printf("TRACE fx-hlperf3 review r1 retry%s: pager.extents=%u file extents=%u grow_failures=%llu\n",
               k ? " (another writer fills the disk)" : "", pager.extents, disk.extents,
               (unsigned long long)pager.stats.grow_failures);
        CHECK(!pager.grow_blocked && pager.stats.grow_failures == failures + 1 && disk.extents == pager.extents);
        CHECK(k ? pager.extents == extents + 2 : pager.extents > extents && pager.extents <= extents + 4);
        CHECK(disk.free_bytes >= disk_reserve(disk.capacity));
        disk.reserve_fill = false;
        ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
        CHECK(ledger_reconcile());
    }
    /* The same class: the reservation succeeded and the third map failed
     * (an I/O error reading the chain): the two extents published stay, the
     * rest is released at once, and the growth counts as one that ended
     * early (result=, not a refusal). */
    start(512, 61440, 59187, false);
    uint32_t charged = (uint32_t)(ledger_commit_headroom() - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    uint32_t extents = pager.extents;
    uint64_t grows = pager.stats.grows, failures = pager.stats.grow_failures, free_before = disk.free_bytes;
    unsigned reserves = reserve_calls, releases = disk.releases;
    disk.map_fail = 3;
    g_ticks += 1000; manager();
    printf("TRACE fx-hlperf3 review r1 map failure: reserved %u, published %u, file extents %u, released %u\n",
           disk.max_reserve, pager.extents - extents, disk.extents, disk.releases - releases);
    CHECK(reserve_calls == reserves + 1 && disk.max_reserve > 2 && !disk.map_fail);
    CHECK(pager.extents == extents + 2 && disk.extents == pager.extents && disk.releases == releases + 1);
    CHECK(disk.free_bytes == free_before - 2ull * PAGER_EXTENT_BYTES);
    CHECK(pager.stats.grows == grows + 1 && pager.stats.last_grow_extents == 2 && pager.stats.grow_failures == failures);
    CHECK(!pager.grow_blocked && !pager.growing);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    /* A refusal that reserved nothing (the fault before the first step)
     * asks the backend for no change: the file already holds no more. */
    start(512, 61440, 59187, false);
    charged = (uint32_t)(ledger_commit_headroom() - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    extents = pager.extents; releases = disk.releases;
    unsigned shrinks = disk.shrink_calls;
    disk.grow_error = -PAGER_EIO;
    g_ticks += 1000; manager();
    CHECK(pager.extents == extents && disk.extents == extents && pager.grow_blocked);
    CHECK(disk.shrink_calls == shrinks + 1 && disk.releases == releases);
    disk.grow_error = 0;
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    puts("PASS fx-hlperf3 review r1 finding 1: a reservation that fails part-way (or a map after it) gives back what "
         "it did not publish; the disk is as before the growth and the next growth with room succeeds");
}
/* Review r1: several extents per growth only on an exact free count. While
 * FAT still counts its free clusters after mount (pf_space_exact false) the
 * sample is an upper bound: one extent per growth, without a reservation of
 * several; the next growth after the count is final adds several again. */
static void bound_sample_one_extent(void)
{
    start_backend = &counting; start(512, 61440, 59187, false); start_backend = &fake;
    disk.counting = true;
    uint32_t charged = (uint32_t)(ledger_commit_headroom() - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    uint32_t extents = pager.extents;
    unsigned reserves = reserve_calls;
    g_ticks += 1000; manager();
    CHECK(!pager.space_known && pager.extents == extents + 1 && disk.extents == pager.extents && reserve_calls == reserves);
    g_ticks += 1000; manager(); /* above one extent of headroom, nothing ahead while the count is a bound */
    CHECK(pager.extents == extents + 1 && reserve_calls == reserves);
    disk.counting = false;
    g_ticks += PAGER_SPACE_RETRY_MS; manager();
    printf("TRACE fx-hlperf3 review r1 bound sample: 1 extent while FAT counts, then %u in one growth (%u reservation)\n",
           pager.extents - extents - 1, reserve_calls - reserves);
    CHECK(pager.space_known && pager.extents > extents + 2 && reserve_calls == reserves + 1);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    puts("PASS fx-hlperf3 review r1: one extent per growth while the free count is an upper bound, several once it "
         "is exact");
}
/* Review r1 finding 2: a waiter's growth beyond PAGER_GROW_MAX_EXTENTS is
 * reserved in chunks of at most that many, and a quiesce is seen between
 * chunks: a quiesce during the first chunk of a 20-extent growth reserves no
 * second one (the shutdown waits for one chunk at most). The resumed store
 * maps the held chunk without a new reservation and reserves the rest. */
static void chunked_waiter(void)
{
    for (unsigned k = 0; k < 2; k++) {
        start(512, 61440, 59187, false);
        uint32_t charged = (uint32_t)(ledger_commit_headroom() - 100);
        CHECK(ledger_commit(MM_USER_SHARED, charged));
        /* 20 extents with room to spare in the last (each published extent
         * also charges its metadata page). */
        uint32_t extents = pager.extents, pages = 20u * PAGER_EXTENT_SLOTS - PAGER_EXTENT_SLOTS / 2;
        uint64_t grows = pager.stats.grows;
        unsigned reserves = reserve_calls, releases = disk.releases;
        disk.max_reserve = 0;
        if (k) disk.grow_hook = quiesce_mid_growth;
        bool admitted = ledger_admit(MM_USER_SHARED, pages, true);
        printf("TRACE fx-hlperf3 review r1 20-extent waiter%s: admitted=%u, %llu growth(s), %u reservation(s) of at "
               "most %u extents, published %u, file %u, state=%u\n", k ? " quiesced in its first chunk" : "",
               admitted ? 1u : 0u, (unsigned long long)(pager.stats.grows - grows), reserve_calls - reserves,
               disk.max_reserve, pager.extents - extents, disk.extents - extents, (unsigned)pager.state);
        if (!k) {
            CHECK(admitted && pager.stats.grows == grows + 1 && pager.extents == extents + 20);
            CHECK(reserve_calls == reserves + 3 && disk.max_reserve == PAGER_GROW_MAX_EXTENTS);
            CHECK(disk.extents == pager.extents);
            charged += pages;
        } else {
            CHECK(!admitted && pager.state == PAGER_QUIESCED && !pager.growing);
            CHECK(reserve_calls == reserves + 1 && disk.max_reserve == PAGER_GROW_MAX_EXTENTS);
            CHECK(pager.extents == extents && disk.extents == extents + PAGER_GROW_MAX_EXTENTS);
            CHECK(disk.releases == releases); /* a quiesced store keeps the tail */
            CHECK(!pager_resume() && pager.state == PAGER_ACTIVE);
            reserves = reserve_calls;
            CHECK(ledger_admit(MM_USER_SHARED, pages, true));
            charged += pages;
            CHECK(pager.extents == extents + 20 && disk.extents == pager.extents);
            CHECK(reserve_calls == reserves + 2); /* the held chunk is only mapped */
        }
        ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
        CHECK(ledger_reconcile());
    }
    puts("PASS fx-hlperf3 review r1 finding 2: a 20-extent waiter is reserved in chunks of 7 in one growth; a quiesce "
         "in the first chunk reserves no second, and the resumed store maps the held chunk");
}

int main(void)
{
    setvbuf(stdout, 0, _IOLBF, 0);
    ram = calloc(1, 512u << 20); CHECK(ram);
    held = calloc(512u * 256u, sizeof(*held)); CHECK(held);
    manual_limits(); boot_order(); profile(128); profile(256); profile(512);
    exhaustion(); io_failures(); prewrite_demand(); races(); order_control(); reboot(); bounds();
    keep_maxima(); commit_batch(); commit_anticipation(); commit_admit_anticipates(); commit_growable(); commit_growable_counting();
    boot187_shape(); grow_ahead_burst(); wait_covered();
    hl_load_growth(); big_waiter(); multi_extent_rules();
    partial_reservation(); bound_sample_one_extent(); chunked_waiter(); /* fx-hlperf3 review r1 */
#ifdef PAGER_AHEAD_EXTENTS
    grow_ahead_limits(); grow_ahead_retry();
#endif
    wait_leaves_no_want(); wait_during_failed_growth(); shutdown_during_growth(); redo_range_changed();
    CHECK(worst_out_us < 1000 && worst_in_us < 1000 && worst_slice_us < 1000);
    printf("PASS M4 pager checks=%u max_out_step_us=%u max_in_us=%u max_prewrite_slice_us=%u (host ASan CPU, I/O wait excluded)\n",
           checks, worst_out_us, worst_in_us, worst_slice_us);
    release_held(UINT32_MAX);
    for (unsigned i = 0; i < DISK_PAGES; i++) free(disk.page[i]);
    free(held); free(ram); return 0;
}
