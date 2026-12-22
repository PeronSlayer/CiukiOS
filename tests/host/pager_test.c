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
/* Worker queues run the other tasks for one 10 ms step. */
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
    bool tx_reserve;
    unsigned grow_calls, last_grow, reserve_uses;
    uint32_t released_tail;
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
    /* review r1 finding 1: shrink_keep fails a shrink before its first
     * step (tail unchanged); reserve_eagain makes reserve_keep's failure
     * -PAGER_EAGAIN instead of -PAGER_ENOSPC */
    bool shrink_keep, reserve_eagain;
    unsigned shrink_calls, releases;
    /* fx-pagergrow round 2: runs inside a growth of a new extent (what other
     * tasks do while the manager waits for the disk); a refused growth then
     * also takes grow_ms. */
    void (*grow_hook)(void);
    void (*shrink_hook)(void);
    void (*during)(struct pager_io *);
    struct pager_io *pending[4];
    bool cancelled[4];
    unsigned depth;
} disk;
static uint64_t disk_lba(uint32_t extent, uint32_t slot)
{ return 2048u + ((uint64_t)extent * PAGER_EXTENT_SLOTS + slot) * 8 + (disk.fragment ? (uint64_t)(slot / 1024) * 128 : 0); }
static int d_open(void *ctx, uint32_t *existing)
{
    (void)ctx; disk.opens++;
    if (disk.open_error) return disk.open_error;
    disk.tx_reserve = true; /* pf_open owns a full FAT transaction reserve */
    *existing = disk.extents; disk.detached = false; return 0;
}
static bool d_transaction(void)
{
    if (pmm_free_count() >= 13) return true;
    if (!disk.tx_reserve) return false;
    disk.reserve_uses++;
    return true;
}
static int d_grow(void *ctx, uint32_t extent, struct pager_map *map)
{
    (void)ctx;
    disk.grow_calls++; disk.last_grow = extent;
    disk.hook_ms = disk.grow_error ? disk.grow_ms : disk.grow_ms + disk.extent_ms;
    if (extent >= disk.extents && disk.grow_hook) disk.grow_hook();
    if (!d_transaction()) return -PAGER_ENOMEM;
    if (disk.grow_error) { if (extent >= disk.extents) g_ticks += disk.grow_ms; return disk.grow_error; }
    if (disk.released_tail && extent + 1 == disk.extents) {
        CHECK(disk.free_bytes >= disk.released_tail);
        disk.free_bytes -= disk.released_tail;
        disk.released_tail = 0;
    }
    if (extent >= disk.extents) {
        CHECK(extent == disk.extents && disk.free_bytes >= PAGER_EXTENT_BYTES);
        disk.free_bytes -= PAGER_EXTENT_BYTES; disk.extents++;
        g_ticks += disk.grow_ms + disk.extent_ms;
    }
    /* pagefile.c pf_grow extends the file durably before it walks the
     * chain, so a map failure of a new extent leaves it in the file. */
    if (disk.map_fail && !--disk.map_fail) return -PAGER_EIO;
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
    if (!d_transaction()) return -PAGER_ENOMEM;
    if (extents - disk.extents > disk.max_reserve) disk.max_reserve = extents - disk.extents;
    if (disk.grow_error) { g_ticks += disk.grow_ms; return disk.grow_error; }
    if (disk.reserve_keep) {
        uint32_t keep = disk.reserve_keep;
        disk.reserve_keep = 0;
        CHECK(disk.extents + keep < extents && disk.free_bytes >= (uint64_t)keep * PAGER_EXTENT_BYTES);
        g_ticks += reserve_ms(keep);
        disk.free_bytes -= (uint64_t)keep * PAGER_EXTENT_BYTES; disk.extents += keep;
        if (disk.reserve_fill) disk.free_bytes = disk_reserve(disk.capacity) + (1u << 20);
        return disk.reserve_eagain ? -PAGER_EAGAIN : -PAGER_ENOSPC;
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
    if (disk.shrink_hook) disk.shrink_hook();
    if (!d_transaction()) return -PAGER_ENOMEM;
    if (disk.shrink_keep) return -PAGER_EIO;
    if (disk.shrink_error) {
        CHECK(extents + 1 == disk.extents);
        if (!disk.released_tail) {
            disk.released_tail = PAGER_SHRINK_STEP;
            disk.free_bytes += disk.released_tail;
        }
        return disk.shrink_error;
    }
    /* fx-hlperf3 review r1: the release after a failed growth asks for the
     * published extents; a file that holds no more is left as it is. */
    CHECK(extents <= disk.extents);
    if (extents == disk.extents) return 0;
    disk.releases++;
    disk.free_bytes += (uint64_t)(disk.extents - extents) * PAGER_EXTENT_BYTES - disk.released_tail;
    disk.extents = extents; disk.released_tail = 0;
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
        while (pageout()) {
            work = true;
            /* The page-out worker now wakes the manager on completion. */
            if (pager_manager_ready(g_ticks)) manager();
        }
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
    /* A commit never waits for the file to open. Only the manager maps it. */
    CHECK(!pager_commit_wait(1) && g_ticks == tick && disk.opens == opens);
    manager();
    CHECK(pager_commit_wait(1) && disk.opens == opens + 1 && pager.extents == 2);
    CHECK(!pager.stats.grows && !pager.counts[ST_USED] && !pager.counts[ST_RESERVED]);
    pager_reset(); CHECK(!pager_attach(&fake, &disk)); pager_bootstrap_complete();
    memory_sleep = stalled_manager; tick = g_ticks;
    CHECK(!pager_commit_wait(1) && g_ticks == tick);
    CHECK(!pager.opened && disk.opens == opens + 1);
    memory_sleep = drive;
    disk.open_error = -PAGER_EIO;
    manager(); manager();
    CHECK(pager.state == PAGER_FAILED && disk.opens == opens + 2);
    CHECK(!pager_commit_wait(1));
    disk.open_error = 0;
    puts("TRACE M4 boot desktop=no manager I/O/no admission sleep until frame; retained_extents=2 empty; late_open=asynchronous; stalled_open=0ms; failed_open=one attempt");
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
    CHECK(v.pin_tokens == 1 && pager.spares == PAGER_GROW_MAX_EXTENTS);
    CHECK(resident(MM_PAGER) == PAGER_BATCH + 1 + pager.spares); /* bounce, live map and spares */
    /* fx-uiperf: the file can still grow to its 1 GiB maximum (2032 MiB
     * free, 205 MiB reserve): 63 extents, counted in the headroom call 76
     * reports (devices.c), as Windows 98's dynamic swap file. */
    CHECK(pager_growable_pages() == (PAGER_MAX_EXTENTS - 1) * PAGER_EXTENT_SLOTS);
    uint32_t keep = v.high + 2048, ws = keep + 8192;
    hold_until(keep);
    uint64_t baseline_commit = snapshot().commit_ram[MM_USER_PRIVATE];
    uint64_t t0 = host_us();
    struct uaddr u; CHECK(!ua_init(&u, &u));
    /* Charging pages beyond the current store does no disk work. */
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, ws * PAGE_SIZE, PROT_READ | PROT_WRITE, PROT_READ | PROT_WRITE, UA_ANON, 0));
    v = snapshot();
    CHECK(pager.extents == 1 && !pager.stats.commit_waits && v.commit_pagefile > v.swap_capacity);
    CHECK(ledger_commit_headroom() + pager_growable_pages() >= 0);
    for (uint32_t i = 0; i < ws; i++) store_page(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, mib));
    uint64_t t1 = host_us();
    struct pager_stats after_write; pager_snapshot(&after_write);
    for (uint32_t i = 0; i < ws; i++) CHECK(page_ok(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, mib)));
    uint64_t t2 = host_us();
    struct pager_stats s; pager_snapshot(&s);
    uint32_t grown = pager.extents; CHECK(grown >= 2 && !s.commit_waits);
    CHECK(s.pageouts >= ws - keep && s.pageins && !s.write_errors && !s.read_errors && !s.order_violations);
    /* fx-hlperf4 review r1, base 08f83402e, identical M4 workloads. */
    uint32_t base_out = mib == 128 ? 12253 : mib == 256 ? 13886 : 17035;
    CHECK(100 * s.pageouts <= 102 * base_out);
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

/* Drive the real slot allocator to the page-out watermark without
 * allocating gigabytes of host pages for the manager fault injections. */
static void fill_to(uint32_t left)
{
    while (pager.counts[ST_FREE] > left) {
        uint32_t want = pager.counts[ST_FREE] - left;
        uint32_t n = 0, h = slot_reserve(want < PAGER_BATCH ? want : PAGER_BATCH, &n);
        CHECK(h && n);
        for (uint32_t j = 0; j < n; j++) CHECK(pager_slot_commit(h + j));
    }
}
static void fill_slots(void) { fill_to(keep_floor() + PAGER_SLOT_LOW); }
static void empty_slots(void)
{
    for (unsigned x = 0; x < pager.extents; x++)
        for (unsigned i = 0; i < PAGER_EXTENT_SLOTS; i++)
            if (state_get(pager.extent[x], i) == ST_USED) state_set(pager.extent[x], i, ST_FREE);
    publish();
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
    CHECK(big == -ENOMEM && !pager.grow_blocked && pager.extents == 1 && !pager.stats.grow_failures);
    fill_slots(); manager();
    CHECK(!pager_growable_pages() && pager.grow_blocked && pager.stats.grow_failures);
    CHECK(!pager_manager_ready(pager.grow_retry) && !pager_manager_ready(pager.grow_retry + GROW_RETRY_MS - 1));
    CHECK(!pager_manager_step(pager.grow_retry + 1) && pager.grow_blocked);
    CHECK(pager_manager_ready(pager.grow_retry + GROW_RETRY_MS));
    empty_slots();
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
    CHECK(pager.stats.grows == grows); /* 64 pages leave ample free slots */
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
    fill_slots(); manager();
    CHECK(ua_map_at(&w, CIUKI_MMAP_BASE, over * PAGE_SIZE, 3, 3, UA_ANON, 0) == -ENOMEM && pager.grow_blocked);
    disk.grow_error = 0; g_ticks += GROW_RETRY_MS; manager(); empty_slots();
    CHECK(!ua_map_at(&w, CIUKI_MMAP_BASE, over * PAGE_SIZE, 3, 3, UA_ANON, 0) && pager.extents >= 2);
    CHECK(!ua_munmap(&w, CIUKI_MMAP_BASE, over * PAGE_SIZE));
    release_held(UINT32_MAX);
    uint32_t extents = pager.extents; disk.shrink_error = -PAGER_EIO;
    g_ticks += PAGER_SHRINK_IDLE_MS + 1; manager();
    /* P2. The last MiB is already free on disk. No remaining FREE slot
     * may point into it, even if a different file took it immediately. */
    uint32_t retired = extents - 1;
    CHECK(pager.extents == retired && !pager.extent[retired] && pager.stats.shrink_failures == 1);
    CHECK(pager.capacity == retired * PAGER_EXTENT_SLOTS && disk.released_tail == PAGER_SHRINK_STEP);
    uint64_t released = disk_lba(retired, PAGER_EXTENT_SLOTS - PAGER_SHRINK_STEP / PAGER_PAGE);
    for (unsigned x = 0; x < pager.extents; x++)
        for (unsigned i = 0; i < PAGER_EXTENT_SLOTS; i++) {
            uint64_t lba;
            if (state_get(pager.extent[x], i) == ST_FREE)
                CHECK(slot_lba(pager.extent[x], i, &lba) && lba < released);
        }
    unsigned grow_calls = disk.grow_calls;
    disk.shrink_error = 0;
    fill_slots(); manager(); empty_slots();
    CHECK(disk.grow_calls == grow_calls + 1 && disk.last_grow == retired && !disk.released_tail);
    CHECK(pager.extents == extents && pager.capacity == extents * PAGER_EXTENT_SLOTS && !pager.trim_pending);
    puts("PASS fx-hlperf4 P2 failed shrink, released 1 MiB, no stale slots, fresh grow before publication");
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
    printf("TRACE M4 grow_failure=blocked,retried shrink_failure=extent retired media_lost=EIO for %u swapped pages, resident pages intact\n", swapped);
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
    CHECK(pager_growable_pages() == 2 * PAGER_EXTENT_SLOTS);
    for (unsigned i = 0; i < 10; i++) { fill_slots(); g_ticks += 1000; manager(); }
    CHECK(pager.extents == 4 && disk.extents == 4);
    empty_slots(); g_ticks += PAGER_SHRINK_IDLE_MS + 1;
    for (unsigned i = 0; i < 10; i++) { g_ticks += 1000; manager(); }
    CHECK(pager.extents == 2 && disk.extents == 2);
    disk.extents = 6; /* a previous boot used a larger maximum */
    start(128, 4096, 2048, true); CHECK(pager.extents == 4 && disk.extents == 4);
    g30_performance.min_kib=16388; g30_performance.max_kib=20005;
    start(128,4096,2048,false);
    CHECK(pager.extents==2 && pager.capacity==20005/4);
    CHECK(state_get(pager.extent[1],20005/4-PAGER_EXTENT_SLOTS)==ST_BAD);
    fill_slots(); for (unsigned i=0;i<10;i++) { g_ticks+=1000; manager(); }
    CHECK(pager.extents==2 && pager.capacity==5001 && !pager_growable_pages());
    g30_performance.min_kib=16384;
    start(128,4096,2048,false);
    CHECK(pager.capacity==PAGER_EXTENT_SLOTS && pager_growable_pages()==5001-PAGER_EXTENT_SLOTS);
    uint32_t limit=(uint32_t)ledger_commit_headroom()+pager_growable_pages();
    CHECK(ledger_admit(MM_USER_PRIVATE,limit,true) && !ledger_admit(MM_USER_PRIVATE,1,true));
    ledger_promise(MM_USER_PRIVATE,0,-(int32_t)limit);
    CHECK(!pager_shutdown());
    disk.free_bytes=disk_reserve(disk.capacity);
    CHECK(!pager_resume() && !pager_growable_pages());
    g30_performance.min_kib=0; g30_performance.max_kib=5;
    start(128,4096,2048,false);
    CHECK(pager.state==PAGER_ACTIVE && !pager.extents);
    manager(); CHECK(!pager.extents && pager_growable_pages()==1);
    hold_until(1); manager(); CHECK(pager.extents==1 && pager.capacity==1);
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

        for (unsigned i = 0; i < 2 * PAGER_MAX_EXTENTS && !pager.grow_blocked && pager.extents < PAGER_MAX_EXTENTS; i++) {
            fill_slots(); g_ticks += 1000; manager();
            CHECK(pager_growable_pages() == expected - (pager.capacity - capacity)); /* follows each growth */
        }
        CHECK(pager.capacity - capacity == growable);
        CHECK(!pager_growable_pages());
        empty_slots();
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
/* Boot 187 exercised real Win32 reserve, commit, heap decommit and syscall
 * pins. Keep those paths in the load model. Since admission never sleeps,
 * interleave the neighbours at the boundary of each burst. */
#define HL_THREADS 3u
struct hl_thread { struct task task; unsigned step; uint32_t base; };
static struct hl_thread hl[HL_THREADS];
static struct uaddr *hl_space;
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
    uint32_t charged = (uint32_t)ledger_commit_headroom() - 100, committed = 0;
    CHECK(ledger_commit(MM_USER_SHARED, charged));
    for (unsigned k = 0; k < 3; k++) {
        uint32_t pages = need[k] * PAGER_EXTENT_SLOTS - 256;
        hl_region(&u, regions[k], need[k] * PAGER_EXTENT_BYTES);
        uint64_t t0 = g_ticks;
        CHECK(!hl_commit(&u, regions[k], pages));
        committed += pages;
        for (unsigned j = 0; j < 4; j++)
            for (unsigned i = 0; i < HL_THREADS; i++) {
                g_current = &hl[i].task;
                CHECK(!hl_op(&hl[i]));
                hl[i].step++;
            }
        g_current = &a;
        manager();
        CHECK(g_ticks == t0 && pager.extents == 1 && !pager.stats.commit_waits && !u.pins);
        g_ticks += 300;
    }
    CHECK(snapshot().commit_ram[MM_USER_PRIVATE] >= baseline + committed);
    g_current = 0;
    end_process(&u);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    disk.grow_ms = 0;
    puts("PASS fx-hlperf4 boot-187 Win32 commits 15/31/15 MiB and 36 neighbouring operations: no growth or wait");
}
/* A full disk after a promise cannot turn an unbacked page into
 * a successful eviction or cause another promise above the new ceiling. */
static void commit_ceiling(void)
{
    start(512, 61440, 59187, false);
    uint32_t limit = (uint32_t)ledger_commit_headroom() + pager_growable_pages();
    uint64_t before = g_ticks;
    pager.workers = true;
    unsigned wakes = irq_wakes;
    CHECK(!ledger_admit(MM_OWNERS, 1, true));
    CHECK(ledger_admit(MM_USER_SHARED, limit, false));
    CHECK(!ledger_admit(MM_USER_PRIVATE, 1, true));
    CHECK(!pager_manager_ready(g_ticks) && g_ticks == before && irq_wakes == wakes);
    disk.free_bytes = disk_reserve(disk.capacity);
    fill_slots();
    pager_anticipate(); CHECK(irq_wakes > wakes && pager_manager_ready(g_ticks));
    pager.workers = false;
    uint32_t live = pager.counts[ST_USED];
    manager();
    CHECK(pager.grow_blocked && pager.extents == 1 && pager.counts[ST_USED] == live);
    CHECK(!pager_growable_pages() && !ledger_admit(MM_USER_PRIVATE, 1, true));
    CHECK(!pager_manager_ready(g_ticks) && g_ticks == before);
    empty_slots();
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)limit);
    CHECK(ledger_reconcile());
    puts("PASS fx-hlperf4 ceiling, no commit wait, slot wake, full-disk backoff, live slots intact");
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
    fill_slots(); disk.grow_hook = shutdown_mid_growth; mid_shutdown = 1;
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
    fill_slots(); disk.grow_hook = quiesce_mid_growth;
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
    int64_t headroom = ledger_commit_headroom(), low = ledger_commit_limit() / 10;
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
         * of at least 20u); late: the thread ran behind an
         * earlier commit's wait. */
        uint32_t wait = (uint32_t)(g_ticks - issued), late = (uint32_t)(issued - due);
        if (wait >= 20u) { r.waits++; r.total_wait += wait; }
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
           20u, r.max_wait, r.total_wait, r.late, r.max_late, load.during_growth,
           (long long)ledger_commit_headroom(), (long long)low);
    CHECK(load.charged == LOAD_STEPS * LOAD_STEP_PAGES + load_burst[0].pages + load_burst[1].pages);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)(pre + load.charged));
    CHECK(ledger_reconcile());
    disk.grow_ms = disk.extent_ms = disk.barrier_extents = 0;
    return r;
}
static void hl_load_growth(void)
{
    struct load_result first = load_run(&one_extent, "single-extent backend");
    struct load_result next = load_run(&fake, "multi-extent backend");
    CHECK(!first.growths && !first.max_wait && !first.late);
    CHECK(!next.growths && !next.reserves && !next.max_wait && !next.late);
    uint32_t pages = (uint32_t)ledger_commit_headroom() + (200u << 8);
    uint64_t tick = g_ticks;
    CHECK(ledger_admit(MM_USER_SHARED, pages, true));
    manager();
    CHECK(g_ticks == tick && pager.extents == 1 && !pager.stats.commit_waits);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)pages);
    puts("PASS fx-hlperf4 192 MiB load and 200 MiB over physical headroom: no growth, no wait");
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
/* The multi-map probes inject faults into the second step. The first
 * barrier must already have delivered slots to the page-out worker. */
static void first_extent(void)
{
    uint32_t before = pager.extents;
    unsigned reserves = reserve_calls;
    fill_slots(); manager();
    CHECK(pager.extents == before + 1 && disk.extents == pager.extents && reserve_calls == reserves);
    CHECK(!slots_low() && pager_manager_ready(g_ticks));
}
static void multi_extent_rules(void)
{
    start_backend = &quiescing; start(512, 61440, 59187, false); start_backend = &fake;
    int64_t headroom = ledger_commit_headroom();
    uint32_t charged = (uint32_t)(headroom + 4 * PAGER_EXTENT_SLOTS - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged)); first_extent();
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
    fill_slots(); g_ticks += 1000; manager();
    /* The next growth maps the reserved extents first: no new barrier for them. */
    CHECK(pager.extents > extents + 1 && (pager.extents <= held || reserve_calls == reserves + 2));
    printf("TRACE fx-hlperf3 quiesce inside a growth: published 1 of %u reserved, resumed store at %u extents "
           "(file %u), reserve barriers %u\n", held - disk_extents, pager.extents, disk.extents,
           reserve_calls - reserves);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    /* A refused reservation publishes nothing and blocks a needed growth. */
    start(512, 61440, 59187, false);
    charged = (uint32_t)(ledger_commit_headroom() + 4 * PAGER_EXTENT_SLOTS - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged)); first_extent();
    extents = pager.extents; disk_extents = disk.extents;
    disk.grow_error = -PAGER_EIO;
    g_ticks += 1000; manager();
    CHECK(pager.extents == extents && disk.extents == disk_extents && pager.grow_blocked && pager.stats.grow_failures == 1);
    disk.grow_error = 0;
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    /* The disk reserve bounds the count: room for two extents above it. */
    start(512, 61440, 59187, false);
    charged = (uint32_t)(ledger_commit_headroom() + 4 * PAGER_EXTENT_SLOTS - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged)); first_extent();
    disk.free_bytes = disk_reserve(disk.capacity) + 2 * PAGER_EXTENT_BYTES + 4096;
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
        uint32_t charged = (uint32_t)(ledger_commit_headroom() + 5 * PAGER_EXTENT_SLOTS - 100);
        CHECK(ledger_commit(MM_USER_SHARED, charged)); first_extent();
        disk.free_bytes = disk_reserve(disk.capacity) + 4ull * PAGER_EXTENT_BYTES + 4096;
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
    uint32_t charged = (uint32_t)(ledger_commit_headroom() + 5 * PAGER_EXTENT_SLOTS - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged)); first_extent();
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
    charged = (uint32_t)(ledger_commit_headroom() + 4 * PAGER_EXTENT_SLOTS - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged)); first_extent();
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
    uint32_t charged = (uint32_t)(ledger_commit_headroom() + 6 * PAGER_EXTENT_SLOTS - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged)); first_extent();
    disk.counting = true;
    uint32_t extents = pager.extents;
    unsigned reserves = reserve_calls;
    g_ticks += 1000; manager();
    CHECK(!pager.space_known && pager.extents == extents + 1 && disk.extents == pager.extents && reserve_calls == reserves);
    g_ticks += 1000; manager(); /* above one extent of headroom, nothing ahead while the count is a bound */
    CHECK(pager.extents == extents + 1 && reserve_calls == reserves);
    disk.counting = false;
    first_extent();
    g_ticks += PAGER_SPACE_RETRY_MS; manager();
    printf("TRACE fx-hlperf3 review r1 bound sample: 1 extent while FAT counts, then %u in one growth (%u reservation)\n",
           pager.extents - extents - 2, reserve_calls - reserves);
    CHECK(pager.space_known && pager.extents > extents + 3 && reserve_calls == reserves + 1);
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    CHECK(ledger_reconcile());
    puts("PASS fx-hlperf3 review r1: one extent per growth while the free count is an upper bound, several once it "
         "is exact");
}
static void large_deficit(void)
{
    start(512, 61440, 59187, false);
    uint32_t pages = (uint32_t)ledger_commit_headroom() + 20u * PAGER_EXTENT_SLOTS;
    CHECK(ledger_admit(MM_USER_SHARED, pages, true));
    manager(); CHECK(pager.extents == 1);
    first_extent(); manager();
    CHECK(pager.extents == 2 + PAGER_GROW_MAX_EXTENTS && disk.max_reserve == PAGER_GROW_MAX_EXTENTS);
    CHECK(!pager_manager_ready(g_ticks));
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)pages);
    empty_slots(); CHECK(ledger_reconcile());
    puts("PASS fx-hlperf4 20-extent deficit: one urgent extent then one bounded reservation");
}

/* fx-hlperf4 review r1: neither zone can supply the manager with a frame.
 * The first two steps consume exactly the maps it brought to the fault. */
static void exhausted_zones(void)
{
    start(512, 61440, 59187, false);
    hold_until(0);
    uint32_t pages = (uint32_t)ledger_commit_headroom() + 20 * PAGER_EXTENT_SLOTS;
    CHECK(ledger_admit(MM_USER_SHARED, pages, true));
    fill_to(keep_floor() + PAGER_SLOT_LOW + 1);
    CHECK(!pager_growth_pending() && pager_keep_copy());
    fill_slots();
    CHECK(!pmm_zone_free(ZONE_DMA) && !pmm_zone_free(ZONE_NORMAL) && pager_manager_ready(g_ticks));
    first_extent();
    CHECK(pager.spares == PAGER_GROW_MAX_EXTENTS - 1);
    manager();
    CHECK(!pager.spares && disk.max_reserve == PAGER_GROW_MAX_EXTENTS - 1 && !disk.shrink_calls);
    CHECK(pager.extents == 1 + PAGER_GROW_MAX_EXTENTS && disk.extents == pager.extents);
    CHECK(disk.reserve_uses == PAGER_GROW_MAX_EXTENTS + 1); /* grow, reserve, six maps */
    /* No frames left at all. Retry the very next step without a disk call. */
    fill_slots();
    uint32_t before = pager_growable_pages();
    unsigned calls = disk.grow_calls;
    CHECK(before && !pager_manager_step(g_ticks) && !pager.stats.grow_failures && disk.grow_calls == calls);
    CHECK(!pager.grow_blocked && pager_growable_pages() == before && pager_manager_ready(g_ticks));
    CHECK(!disk.shrink_calls && disk.extents == pager.extents);
    release_held(1); manager();
    CHECK(pager.extents == 2 + PAGER_GROW_MAX_EXTENTS && pager_growable_pages() == before - PAGER_EXTENT_SLOTS);
    empty_slots(); ledger_promise(MM_USER_SHARED, 0, -(int32_t)pages);
    release_held(PAGER_GROW_MAX_EXTENTS); manager();
    CHECK(pager.spares == PAGER_GROW_MAX_EXTENTS && !pmm_free_count() && ledger_reconcile());
    release_held(UINT32_MAX);
    puts("PASS fx-hlperf4 empty zones: 1 + 6 maps, no trim, empty pool retries next step, spares refilled");
}

static void take_last_frame(void)
{
    CHECK(pager.growing && pager_growth_pending() && pmm_free_count() == 1);
    hold_until(0);
    if (disk.grow_error) fill_slots(); /* page-out reaches the mark while reserve sleeps */
    disk.grow_hook = 0;
}
static void reservation_race(void)
{
    start(512, 61440, 59187, false);
    uint32_t pages = (uint32_t)ledger_commit_headroom() + 20 * PAGER_EXTENT_SLOTS;
    CHECK(ledger_admit(MM_USER_SHARED, pages, true));
    first_extent();
    hold_until(1);
    uint32_t before = pager_growable_pages(), capacity = pager.capacity, free_before = pager.counts[ST_FREE];
    unsigned reserves = reserve_calls;
    /* A competing allocation during reserve, plus an allocation refusal
     * in the backend. Neither is evidence that the disk is full. */
    disk.grow_hook = take_last_frame; disk.grow_error = -PAGER_ENOMEM;
    manager();
    CHECK(reserve_calls == reserves + 1 && !disk.grow_hook && !pmm_free_count());
    CHECK(!pager.grow_blocked && pager_growable_pages() == before);
    CHECK(!pager_manager_ready(g_ticks) && pager_growth_pending());
    CHECK(pager.capacity == capacity && disk.extents == pager.extents && !disk.releases);
    g_ticks += PAGER_SPACE_RETRY_MS - 1; manager();
    CHECK(!pager_manager_ready(g_ticks) && pager_growth_pending() && disk.shrink_calls == 1);
    /* Once the urgent slots return, a delayed follow-up alone does not
     * need the longer fault allowance. Retry the original reservation. */
    empty_slots(); fill_to(free_before);
    CHECK(!pager_growth_pending());
    g_ticks++;
    CHECK(pager_manager_ready(g_ticks));
    /* Repeat the race with a successful backend. Every reserved extent
     * must publish even though the last free PMM frame was stolen. */
    release_held(1); disk.grow_hook = take_last_frame; disk.grow_error = 0;
    manager();
    CHECK(reserve_calls == reserves + 2 && !disk.grow_hook && !pmm_free_count());
    CHECK(!pager.grow_blocked && pager.capacity == capacity + PAGER_GROW_MAX_EXTENTS * PAGER_EXTENT_SLOTS);
    CHECK(pager_growable_pages() + pager.capacity == before + capacity && !disk.releases);
    empty_slots(); ledger_promise(MM_USER_SHARED, 0, -(int32_t)pages);
    release_held(UINT32_MAX); CHECK(ledger_reconcile());
    puts("PASS fx-hlperf4 last frame stolen during reserve: ENOMEM keeps ceiling, retry publishes all maps");
}

static void retry_tick(void)
{
    g_ticks += 10;
    manager(); /* even unsolicited timer wakes must respect grow_after */
}
static void backend_retry(void)
{
    start(128, 4096, 2048, false);
    struct uaddr u; CHECK(!ua_init(&u, &u));
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 2 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    store_page(&u, CIUKI_MMAP_BASE, 1); /* establish the page table */
    hold_until(0); fill_to(0);
    uint32_t before = pager_growable_pages();
    unsigned calls = disk.grow_calls;
    disk.tx_reserve = false; /* negative control for the RAM-aware backend */
    for (unsigned i = 0; i < 100; i++) retry_tick();
    unsigned second = disk.grow_calls - calls;
    CHECK(second && second <= 2 && disk.shrink_calls == second && pager.stats.grow_failures == second);
    CHECK(!pager_manager_ready(g_ticks) && pager_growth_pending() && !pager.grow_blocked);
    CHECK(before && pager_growable_pages() == before);
    uint64_t began = g_ticks;
    calls = disk.grow_calls; memory_sleep = retry_tick;
    CHECK(ua_fault(&u, CIUKI_MMAP_BASE + PAGE_SIZE, 6) == -ENOMEM);
    unsigned fault = disk.grow_calls - calls;
    CHECK(g_ticks - began == GROW_RETRY_MS && fault && fault <= 31);
    CHECK(pager.stats.grow_failures == second + fault && disk.shrink_calls == second + fault);
    CHECK(!pager.grow_blocked && pager_growable_pages() == before);
    disk.tx_reserve = true;
    /* Review r3 finding 1: a backend -FS_EAGAIN (== -PAGER_EAGAIN) after real
     * work takes the same 1 s delay as ENOMEM, not the 10 ms no-map retry. */
    g_ticks += PAGER_SPACE_RETRY_MS;
    disk.grow_error = -PAGER_EAGAIN;
    unsigned eagain_failures = pager.stats.grow_failures;
    calls = disk.grow_calls;
    for (unsigned i = 0; i < 100; i++) retry_tick();
    unsigned again = disk.grow_calls - calls;
    CHECK(again && again <= 2 && pager.stats.grow_failures == eagain_failures + again);
    CHECK(!pager_manager_ready(g_ticks) && pager_growth_pending() && !pager.grow_blocked);
    CHECK(pager_growable_pages() == before);
    CHECK(disk.reserve_uses); /* the EAGAIN attempts did real backend work */
    disk.grow_error = 0; memory_sleep = drive;
    unsigned uses = disk.reserve_uses;
    g_ticks += PAGER_SPACE_RETRY_MS; manager();
    CHECK(pager.extents == 2 && disk.reserve_uses == uses + 1);
    release_held(UINT32_MAX); empty_slots(); finish_process(&u); CHECK(ledger_reconcile());
    printf("PASS fx-hlperf4 P1 backend ENOMEM, grows per second=%u during 30000 ms fault=%u; backend EAGAIN per second=%u; recovered\n", second, fault, again);
}

static void fault_service(void)
{
    CHECK(pager_growth_pending() && !pager_can_reserve() && !pmm_free_count());
    manager();
    CHECK(pager.extents == 2 && pager_can_reserve() && !disk.max_reserve && disk.reserve_uses == 1);
    CHECK(pageout() && pager.stats.pageouts && pmm_free_count());
}
static void committed_fault_wait(void)
{
    start(512, 61440, 59187, false);
    struct uaddr u; CHECK(!ua_init(&u, &u));
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 9 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    uint32_t va = CIUKI_MMAP_BASE + 8 * PAGE_SIZE;
    queue_eight(&u); hold_until(0);
    uint32_t pages = (uint32_t)ledger_commit_headroom() + 20 * PAGER_EXTENT_SLOTS;
    CHECK(ledger_admit(MM_USER_SHARED, pages, true) && ledger_commit_headroom() == -20 * (int64_t)PAGER_EXTENT_SLOTS);
    memory_sleep = stalled_manager;
    uint64_t start_ms = g_ticks;
    CHECK(!pager_growth_pending() && ua_fault(&u, va, 6) == -ENOMEM);
    CHECK(g_ticks - start_ms == FRAME_WAIT_TRIES * 10);
    /* Test both halves of the wait predicate with individual 10 ms wakes. */
    pager.growing = true;
    start_ms = g_ticks;
    CHECK(!pager_manager_ready(g_ticks) && ua_fault(&u, va, 6) == -ENOMEM);
    CHECK(g_ticks - start_ms == GROW_RETRY_MS);
    pager.growing = false;
    fill_to(0);
    start_ms = g_ticks;
    CHECK(pager_manager_ready(g_ticks) && ua_fault(&u, va, 6) == -ENOMEM);
    CHECK(g_ticks - start_ms == GROW_RETRY_MS);
    /* The actual first growth runs in manager context. Its new slots let
     * the queued dirty pages release frames for the ninth page's fault. */
    disk.grow_ms = 8000; memory_sleep = fault_service;
    start_ms = g_ticks;
    CHECK(!ua_fault(&u, va, 6) && g_ticks - start_ms == disk.grow_ms && g_ticks - start_ms < GROW_RETRY_MS);
    CHECK(pager.stats.last_grow_extents == 1 && pager_manager_ready(g_ticks) && !pager.stats.commit_waits);
    memory_sleep = drive;
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)pages);
    release_held(UINT32_MAX); end_process(&u); empty_slots();
    CHECK(ledger_reconcile());
    puts("PASS fx-hlperf4 committed fault, 20-extent deficit: first slot and frame in 8000 ms, limits 5000/30000 ms");
}

static void idle_prewrite_margin(void)
{
    start(128, 4096, 2048, false);
    struct uaddr u; CHECK(!ua_init(&u, &u));
    CHECK(!ua_map_at(&u, CIUKI_MMAP_BASE, 3200 * PAGE_SIZE, 3, 3, UA_ANON, 0));
    for (uint32_t i = 0; i < 3200; i++) store_page(&u, CIUKI_MMAP_BASE + i * PAGE_SIZE, pattern(i, 3));
    uint32_t high = snapshot().high;
    hold_until(high + high / 4);
    CHECK(!ledger_pressure());
    unsigned calls = disk.grow_calls;
    struct task *saved = g_current;
    g_current = &pager_task;
    for (unsigned i = 0; i < 1200; i++) {
        g_ticks += PAGER_PREWRITE_GAP_MS;
        pager_prewrite_step(g_ticks);
        while (pager_pageout_step()) {}
        manager();
    }
    g_current = saved;
    uint32_t mark = keep_floor() + PAGER_SLOT_LOW;
    CHECK(pager.counts[ST_FREE] > mark && pager.counts[ST_FREE] <= mark + PAGER_BATCH);
    CHECK(pager.stats.prewrites && !pager.stats.pageouts && pager.extents == 1 && !pager.stats.commit_waits);
    CHECK(disk.grow_calls == calls && !pager_manager_ready(g_ticks));
    printf("PASS fx-hlperf4 P3 idle prewrites=%llu free=%u pageouts=0 extents=1 commit_waits=0\n",
           (unsigned long long)pager.stats.prewrites, pager.counts[ST_FREE]);
    release_held(UINT32_MAX); finish_process(&u); CHECK(ledger_reconcile());
}

static void check_trim_ceiling(void)
{
    CHECK(pager.shrinking && pager.space_known && pager_growable_pages() == 20005 / 4 - PAGER_EXTENT_SLOTS);
    disk.shrink_hook = 0;
}
static void idle_shrink_admission(void)
{
    start_backend = &counting; start(512, 61440, 59187, false); start_backend = &fake;
    fill_slots(); manager();
    /* A trim would leave 1,536 free slots, above the old 1,024 mark
     * but too few to protect clean copies and the growth margin. */
    g_ticks += PAGER_SHRINK_IDLE_MS + 1; manager();
    CHECK(pager.extents == 2 && !disk.shrink_calls && !pager_manager_ready(g_ticks));
    for (unsigned i = 0; i < 4; i++) { fill_slots(); manager(); }
    empty_slots(); CHECK(pager.extents == 6);
    g_ticks += PAGER_SHRINK_IDLE_MS + 1;
    for (unsigned i = 5; i >= 3; i--) {
        manager();
        CHECK(pager.extents == i && disk.extents == i && pager.space_known && pager.space_at == g_ticks);
        uint32_t pages = (uint32_t)ledger_commit_headroom() + PAGER_EXTENT_SLOTS;
        CHECK(ledger_admit(MM_USER_SHARED, pages, true));
        ledger_promise(MM_USER_SHARED, 0, -(int32_t)pages);
    }
    disk.counting = true; manager();
    CHECK(pager.extents == 2 && !pager.space_known && !pager_growable_pages());
    disk.counting = false; manager();
    CHECK(pager.extents == 1 && pager_growable_pages() && !pager.stats.commit_waits && ledger_reconcile());
    /* An exact resample at a partial maximum must not expose the unused
     * part of that last map during a subsequent sleeping trim. */
    g30_performance.vm = 1; g30_performance.min_kib = 16384; g30_performance.max_kib = 20005;
    start(128, 4096, 2048, false);
    fill_slots(); manager(); empty_slots();
    CHECK(pager.capacity == 20005 / 4);
    disk.shrink_hook = check_trim_ceiling;
    g_ticks += PAGER_SHRINK_IDLE_MS + 1; manager();
    CHECK(!disk.shrink_hook && pager.extents == 1 && pager_growable_pages() == 20005 / 4 - PAGER_EXTENT_SLOTS);
    g30_performance = system_perf_default();
    puts("PASS fx-hlperf4 idle shrink: headroom + 4096 admitted immediately, inexact count and partial maximum bounded");
}

static void trim_retry_wait(void)
{
    CHECK(pager.shrinking && pager.extents == pager_min_extents());
    g_ticks += 37; /* backend completion, not entry, starts the next backoff */
}
static void idle_trim_retry(void)
{
    start(128, 4096, 2048, false);
    uint64_t free = disk.free_bytes;
    fill_slots(); manager(); empty_slots();
    CHECK(pager.extents == 2 && disk.free_bytes == free - PAGER_EXTENT_BYTES);
    unsigned calls = disk.grow_calls, shrinks = disk.shrink_calls;
    disk.shrink_error = -PAGER_EIO;
    g_ticks += PAGER_SHRINK_IDLE_MS + 1; manager();
    CHECK(pager.extents == pager_min_extents() && disk.extents == 2);
    CHECK(disk.shrink_calls == shrinks + 1 && disk.released_tail == PAGER_SHRINK_STEP);
    uint64_t after = g_ticks + GROW_RETRY_MS;
    for (unsigned i = 1; i < GROW_RETRY_MS; i++) {
        g_ticks++; manager();
        CHECK(disk.shrink_calls == shrinks + 1);
    }
    disk.shrink_hook = trim_retry_wait;
    g_ticks = after; manager(); /* another failure rearms from completion */
    CHECK(disk.shrink_calls == shrinks + 2 && pager.trim_pending && !pager.shrinking);
    CHECK(pager.trim_after == g_ticks + GROW_RETRY_MS && pager.space_at == g_ticks);
    disk.shrink_error = 0;
    after = pager.trim_after;
    g_ticks = after - 1; manager(); CHECK(disk.shrink_calls == shrinks + 2);
    g_ticks = after;
    pager.inflight = 1; manager(); CHECK(disk.shrink_calls == shrinks + 2);
    pager.inflight = 0;
    pager.idle_since = g_ticks; manager(); CHECK(disk.shrink_calls == shrinks + 2);
    g_ticks += PAGER_SHRINK_IDLE_MS; manager();
    CHECK(disk.shrink_calls == shrinks + 3 && disk.extents == pager.extents);
    CHECK(disk.free_bytes == free && !disk.released_tail && disk.grow_calls == calls);
    CHECK(!pager.trim_pending && !pager.shrinking && pager.space_at == g_ticks && pager.space_known);
    disk.shrink_hook = NULL;
    g_ticks += GROW_RETRY_MS; manager(); CHECK(disk.shrink_calls == shrinks + 3);
    fill_slots(); manager(); empty_slots();
    CHECK(disk.grow_calls == calls + 1 && disk.extents == 2 && pager.extents == 2);
    CHECK(disk.free_bytes == free - PAGER_EXTENT_BYTES && ledger_reconcile());
    puts("PASS fx-hllows failed trim at minimum: bounded completion-based retries, idle/no-I/O gate, tail released and space sampled before growth");
}

/* fx-hllows: the same tail after a growth whose release failed. The map of
 * the new extent fails after pf_grow extended the file, the release trim
 * fails too, and the store is at its minimum, so shrink_one cannot trim
 * it. The idle retry releases it before the next growth is admitted. */
static void release_trim_retry(void)
{
    start(128, 4096, 2048, false);
    CHECK(pager.extents == pager_min_extents() && disk.extents == pager.extents && !pager.trim_pending);
    uint64_t free = disk.free_bytes, failures = pager.stats.grow_failures;
    unsigned calls = disk.grow_calls, shrinks = disk.shrink_calls;
    disk.map_fail = 1; disk.shrink_error = -PAGER_EIO;
    fill_slots(); manager();
    CHECK(!disk.map_fail && disk.grow_calls == calls + 1 && disk.shrink_calls == shrinks + 1);
    CHECK(pager.extents == pager_min_extents() && disk.extents == pager.extents + 1);
    CHECK(disk.released_tail == PAGER_SHRINK_STEP && disk.free_bytes == free - PAGER_EXTENT_BYTES + PAGER_SHRINK_STEP);
    CHECK(pager.grow_blocked && pager.stats.grow_failures == failures + 1);
    uint64_t after = g_ticks + GROW_RETRY_MS; /* from the failed release's completion */
    empty_slots(); disk.shrink_error = 0;
    /* No growth is due: the retry is the only path that can release it. */
    for (uint64_t t = g_ticks + 1000; t < after; t += 1000) {
        g_ticks = t; manager();
        CHECK(disk.shrink_calls == shrinks + 1 && disk.grow_calls == calls + 1);
    }
    g_ticks = after; manager();
    printf("TRACE fx-hllows release retry at +%u ms: shrink calls=%u file extents=%u published=%u tail_mib=%llu\n",
           GROW_RETRY_MS, disk.shrink_calls - shrinks, disk.extents, pager.extents,
           (unsigned long long)((free - disk.free_bytes) >> 20));
    CHECK(disk.shrink_calls == shrinks + 2 && disk.grow_calls == calls + 1);
    CHECK(disk.extents == pager.extents && disk.free_bytes == free && !disk.released_tail);
    CHECK(!pager.trim_pending && !pager.shrinking && pager.space_at == g_ticks);
    g_ticks += GROW_RETRY_MS; manager(); CHECK(disk.shrink_calls == shrinks + 2);
    fill_slots(); manager(); empty_slots();
    CHECK(disk.grow_calls == calls + 2 && pager.extents == pager_min_extents() + 1 && disk.extents == pager.extents);
    CHECK(disk.free_bytes == free - PAGER_EXTENT_BYTES && !pager.trim_pending && ledger_reconcile());
    puts("PASS fx-hllows failed release after a failed growth at the minimum: retried after GROW_RETRY_MS, tail "
         "released before the next growth");
}

/* fx-hllows: demand comes back before the idle retry on a nearly full
 * volume. The admission charges a whole extent although the growth would
 * adopt the kept tail; without a retry before it every growth is refused
 * and the idle retry never runs while demand lasts. */
/* review r1 finding 1 (lead, 2026-12-22): a failed multi-extent reservation
 * and a failed release leave three held extents; an urgent growth adopts
 * one of them and must keep the retry armed, so the rest is trimmed or
 * adopted later instead of staying held until the next boot */
static void partial_release_retry(void)
{
    start(512, 61440, 59187, false);
    uint32_t charged = (uint32_t)(ledger_commit_headroom() + 5 * PAGER_EXTENT_SLOTS - 100);
    CHECK(ledger_commit(MM_USER_SHARED, charged)); first_extent();
    disk.free_bytes = disk_reserve(disk.capacity) + 8ull * PAGER_EXTENT_BYTES;
    uint32_t extents = pager.extents;
    disk.reserve_keep = 3; disk.reserve_eagain = disk.shrink_keep = true;
    g_ticks += 1000; manager();
    CHECK(pager.extents == extents && disk.extents == extents + 3 && pager.trim_pending);
    disk.reserve_eagain = disk.shrink_keep = false;
    ledger_promise(MM_USER_SHARED, 0, -(int32_t)charged);
    fill_slots(); g_ticks += 1000; manager();
    CHECK(pager.extents == extents + 1 && disk.extents == extents + 3 && pager.trim_pending);
    disk.free_bytes = disk_reserve(disk.capacity) + 2ull * PAGER_SHRINK_STEP; /* another writer fills the volume */
    unsigned shrinks = disk.shrink_calls; pager.space_at = 0;
    for (unsigned i = 0; i < 4 * GROW_RETRY_MS / 1000; i++) { fill_slots(); g_ticks += 1000; manager(); }
    CHECK(disk.shrink_calls == shrinks + 1 && pager.extents == extents + 3 && disk.extents == pager.extents);
    CHECK(!pager.trim_pending);
    empty_slots(); CHECK(ledger_reconcile());
}
static void demand_trim_retry(void)
{
    start(128, 4096, 2048, false);
    fill_slots(); manager(); empty_slots();
    CHECK(pager.extents == 2);
    disk.shrink_error = -PAGER_EIO;
    g_ticks += PAGER_SHRINK_IDLE_MS + 1; manager();
    CHECK(pager.extents == pager_min_extents() && disk.extents == 2 && disk.released_tail == PAGER_SHRINK_STEP);
    uint64_t failed = g_ticks;
    disk.shrink_error = 0;
    disk.free_bytes = disk_reserve(disk.capacity) + 2ull * PAGER_SHRINK_STEP; /* adoption needs one step */
    unsigned grows = disk.grow_calls, shrinks = disk.shrink_calls;
    uint64_t refusals = pager.stats.grow_failures, released = 0, grown = 0;
    g_ticks = failed + 1000; fill_slots();
    for (uint64_t t = failed + 1000; t <= failed + 4 * (uint64_t)GROW_RETRY_MS; t += 1000) {
        g_ticks = t; manager();
        if (!released && disk.extents == pager.extents) released = t - failed;
        if (!grown && pager.extents == 2) grown = t - failed;
    }
    printf("TRACE fx-hllows demand before the idle retry: refusals=%llu tail released at +%llu ms, grown at +%llu ms, "
           "trim calls=%u grow calls=%u\n", (unsigned long long)(pager.stats.grow_failures - refusals),
           (unsigned long long)released, (unsigned long long)grown, disk.shrink_calls - shrinks, disk.grow_calls - grows);
    /* One refusal inside the backoff, then the first growth after it
     * releases the tail and is admitted on the space it freed. */
    CHECK(released && grown == released && released <= GROW_RETRY_MS + 1000);
    CHECK(pager.stats.grow_failures == refusals + 1 && disk.shrink_calls == shrinks + 1);
    CHECK(disk.grow_calls == grows + 1 && disk.extents == 2 && !disk.released_tail && !pager.trim_pending);
    CHECK(disk.free_bytes == disk_reserve(disk.capacity) + 2ull * PAGER_SHRINK_STEP + PAGER_EXTENT_BYTES -
                             PAGER_SHRINK_STEP - PAGER_EXTENT_BYTES);
    empty_slots(); CHECK(ledger_reconcile());
    puts("PASS fx-hllows failed trim at minimum, demand before the idle retry: one refusal inside the backoff, then the "
         "tail is released before the growth's admission");
}

int main(void)
{
    setvbuf(stdout, 0, _IOLBF, 0);
    ram = calloc(1, 512u << 20); CHECK(ram);
    held = calloc(512u * 256u, sizeof(*held)); CHECK(held);
    manual_limits(); boot_order(); profile(128); profile(256); profile(512);
    exhaustion(); io_failures(); prewrite_demand(); races(); order_control(); reboot(); bounds();
    keep_maxima(); commit_batch(); boot187_shape(); commit_ceiling(); commit_growable(); commit_growable_counting();
    hl_load_growth(); multi_extent_rules(); partial_reservation(); bound_sample_one_extent();
    large_deficit(); exhausted_zones(); reservation_race(); backend_retry(); committed_fault_wait();
    idle_prewrite_margin(); idle_shrink_admission(); idle_trim_retry(); release_trim_retry(); demand_trim_retry(); partial_release_retry();
    shutdown_during_growth();
    CHECK(worst_out_us < 1000 && worst_in_us < 1000 && worst_slice_us < 1000);
    printf("PASS M4 pager checks=%u max_out_step_us=%u max_in_us=%u max_prewrite_slice_us=%u (host ASan CPU, I/O wait excluded)\n",
           checks, worst_out_us, worst_in_us, worst_slice_us);
    release_held(UINT32_MAX);
    for (unsigned i = 0; i < DISK_PAGES; i++) free(disk.page[i]);
    free(held); free(ram); return 0;
}
