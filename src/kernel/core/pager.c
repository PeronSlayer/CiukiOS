#include <ciuki/system_settings.h>
/* f0-49 backing store (M4): fixed page slots in 16 MiB extents of one
 * dynamic file, page-out of f0-48's modified queue, demand page-in, idle
 * prewrite and trailing shrink. Numbers are CiukiOS policy (pager.h).
 *
 * Slot metadata is cooperative-atomic: the F0 kernel is uniprocessor and
 * non-preemptible, no interrupt handler touches it, and no slot operation
 * sleeps or allocates. Only the ledger update takes IRQ exclusion. The
 * extent manager is the only path that allocates or enters the VFS.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/reclaim.h>
#include <ciuki/pager.h>
static unsigned pager_min_extents(void)
{
    const struct system_perf *p = system_performance ? system_performance() : 0;
    return p && p->vm == 1 ? (p->min_kib + 16383) / 16384 : PAGER_MIN_EXTENTS;
}
static unsigned pager_max_extents(void)
{
    const struct system_perf *p = system_performance ? system_performance() : 0;
    return p && p->vm == 1 ? (p->max_kib + 16383) / 16384 : PAGER_MAX_EXTENTS;
}

static uint32_t pager_extent_bytes(unsigned index)
{
    const struct system_perf *p = system_performance ? system_performance() : 0;
    uint32_t maximum = p && p->vm == 1 ? (p->max_kib / 4) * PAGER_PAGE : PAGER_MAX_EXTENTS * PAGER_EXTENT_BYTES;
    uint32_t first = index * PAGER_EXTENT_BYTES;
    return maximum <= first ? 0 : maximum - first < PAGER_EXTENT_BYTES ? maximum - first : PAGER_EXTENT_BYTES;
}

#include <ciuki/sync.h>
#include <ciuki/task.h>
#include <ciuki/timing.h>
#include <ciuki/cpustat.h>

#define ST_FREE 0u
#define ST_RESERVED 1u
#define ST_USED 2u
#define ST_BAD 3u
#define SECTORS_PER_PAGE (PAGER_PAGE / 512u)
#define SCAN_WORDS 256u          /* free-map words per reservation attempt */
#define RESERVE_WAITS 2000u      /* 1 ms each for a page-in request record */
#define WRITE_ERROR_LIMIT 4u     /* consecutive failed batches: stop page-out */
#define DRAIN_MS 30000u          /* shutdown wait for in-flight page I/O */
#define RECORD_MS 30000u
/* Handle = extent generation (13 bits) << 19 | (extent * 4096 + slot + 1). */
#define HANDLE_BITS 19u
#define HANDLE_MASK ((1u << HANDLE_BITS) - 1u)
#define GENERATION_MASK ((1u << (32u - HANDLE_BITS)) - 1u)

struct pager_extent {
    uint32_t state[PAGER_EXTENT_SLOTS / 16];   /* 2 bits per slot */
    uint32_t free_map[PAGER_EXTENT_SLOTS / 32]; /* 1 = free */
    struct pager_map map;
    uint32_t counts[4], hint, phys, generation;
};
_Static_assert(sizeof(struct pager_extent) <= 4096, "one metadata page per extent");

static struct {
    struct pager_extent *extent[PAGER_MAX_EXTENTS];
    /* Manager-owned, already charged to MM_PAGER before any disk wait. */
    struct pager_extent *spare[PAGER_GROW_MAX_EXTENTS];
    uint32_t spares;
    uint32_t extents, capacity, counts[4], inflight, cursor, write_errors, generation;
    enum pager_state state;
    int sticky;
    const struct pager_backend *backend;
    void *ctx;
    bool opened, boot_ready, grow_blocked, out_busy, workers, cancel_requested;
    uint64_t idle_since, last_demand, last_prewrite, last_record, last_violation, grow_retry;
    uint64_t grow_after; /* short backend ENOMEM delay, independent of disk headroom */
    /* fx-commitwait: the last disk sample (manager context only), read by
     * pager_growable_pages in any context. */
    uint64_t space_at;
    uint32_t space_ceiling; /* pages, including nominal extents at sample time */
    bool space_known;
    struct pager_io *speculative;
    uint8_t *bounce;
    uint32_t bounce_phys;
    struct mm_pin pin;
    struct reclaim_io retry[PAGER_BATCH * 2];
    bool retry_ok[PAGER_BATCH * 2];
    unsigned retries;
    struct kwait work, manager;
    /* fx-pagergrow round 2: a backend grow or shrink is under way (manager);
     * pager_shutdown waits for it before the backing file is closed. */
    bool growing, shrinking;
    bool trim_pending;
    uint32_t trim_extents; /* while trim_pending: the file may hold up to this many extents */
    uint64_t trim_after;
    bool grow_more; /* one follow-up to a successful urgent growth */
    struct pager_stats stats;
    uint8_t host_order;
} pager;

/* ---- time and order ---- */

static uint64_t pclock(void) { return cpu_path_clock ? cpu_path_clock() : ktime_cycles(); }
static uint64_t waited; /* cycles spent at safe points (I/O and reservation waits) */
/* CPU work since start, excluding the waits it contained: the R1 span. */
static uint32_t elapsed_us(uint64_t start, uint64_t waited_before)
{
    uint64_t d = pclock() - start, w = waited - waited_before;
    d = d > w ? d - w : 0;
    return g_tsc_per_ms ? (uint32_t)(d / g_tsc_per_ms * 1000 + (d % g_tsc_per_ms) * 1000 / g_tsc_per_ms) : 0;
}
static uint64_t now_ms(void) { return ktime_ticks(); }
static uint8_t *order_mask(void) { return g_current ? &g_current->pager_order : &pager.host_order; }
bool pager_order_check(enum pager_order level, uintptr_t site)
{
    if (level < PAGER_ORDER_ASPACE || level >= PAGER_ORDER_LEVELS) return false;
    uint8_t held = *order_mask();
    if (!(held >> (level - 1))) return true;
    pager.stats.order_violations++;
    uint64_t now = now_ms();
    if (!pager.last_violation || now - pager.last_violation >= 1000) {
        pager.last_violation = now ? now : 1;
        klog("[pager] order violation want=%u held=0x%x site=%p count=%u",
             (unsigned)level, (unsigned)held, (void *)site, pager.stats.order_violations);
    }
    return false;
}
bool pager_order_enter(enum pager_order level, uintptr_t site)
{
    if (!pager_order_check(level, site)) return false;
    *order_mask() |= (uint8_t)(1u << (level - 1));
    return true;
}
void pager_order_exit(enum pager_order level)
{
    if (level >= PAGER_ORDER_ASPACE && level < PAGER_ORDER_LEVELS)
        *order_mask() &= (uint8_t)~(1u << (level - 1));
}
#define SITE ((uintptr_t)__builtin_return_address(0))

/* ---- slot map ---- */

static uint32_t state_get(const struct pager_extent *x, uint32_t i) { return (x->state[i / 16] >> (i % 16 * 2)) & 3u; }
static void state_set(struct pager_extent *x, uint32_t i, uint32_t to)
{
    uint32_t from = state_get(x, i);
    if (from == to) return;
    x->state[i / 16] = (x->state[i / 16] & ~(3u << (i % 16 * 2))) | (to << (i % 16 * 2));
    x->counts[from]--; x->counts[to]++;
    pager.counts[from]--; pager.counts[to]++;
    if (from == ST_FREE) x->free_map[i / 32] &= ~(1u << (i % 32));
    if (to == ST_FREE) x->free_map[i / 32] |= 1u << (i % 32);
    if (to == ST_BAD) pager.capacity--;
}
static void publish(void)
{
    /* Only an active store admits new commitment; a quiesced or failed one
     * still accounts the slots that back existing pages. */
    uint32_t used = pager.counts[ST_USED] + pager.counts[ST_RESERVED];
    if (ledger_swap) ledger_swap(pager.state == PAGER_ACTIVE && !pager.sticky ? pager.capacity : used, used);
}
static struct pager_extent *slot_extent(uint32_t handle, uint32_t *index)
{
    if (!(handle & HANDLE_MASK)) return 0;
    uint32_t s = (handle & HANDLE_MASK) - 1, x = s / PAGER_EXTENT_SLOTS;
    /* A stale handle can never address a retired and republished extent. */
    if (x >= pager.extents || !pager.extent[x] || pager.extent[x]->generation != handle >> HANDLE_BITS) return 0;
    *index = s % PAGER_EXTENT_SLOTS;
    return pager.extent[x];
}
static bool slot_lba(const struct pager_extent *x, uint32_t i, uint64_t *lba)
{
    uint32_t lo = 0, hi = x->map.runs;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        const struct pager_run *r = &x->map.run[mid];
        if (i < r->first) hi = mid;
        else if (i - r->first >= r->count) lo = mid + 1;
        else { *lba = r->lba + (uint64_t)(i - r->first) * SECTORS_PER_PAGE; return true; }
    }
    return false;
}
bool pager_slot_readable(uint32_t handle)
{
    uint32_t i; struct pager_extent *x = slot_extent(handle, &i);
    return x && state_get(x, i) == ST_USED && pager.state != PAGER_FAILED;
}
bool pager_slot_commit(uint32_t handle)
{
    uint32_t i; struct pager_extent *x = slot_extent(handle, &i);
    if (!x) return false;
    uint32_t st = state_get(x, i);
    if (st == ST_RESERVED) { state_set(x, i, ST_USED); publish(); }
    return st == ST_RESERVED || st == ST_USED;
}
void pager_slot_free(uint32_t handle)
{
    uint32_t i; struct pager_extent *x = slot_extent(handle, &i);
    if (!x) return;
    uint32_t st = state_get(x, i);
    if (st == ST_RESERVED || st == ST_USED) { state_set(x, i, ST_FREE); publish(); }
}
static void slot_bad(uint32_t handle)
{
    uint32_t i; struct pager_extent *x = slot_extent(handle, &i);
    if (x && state_get(x, i) != ST_BAD) { state_set(x, i, ST_BAD); publish(); }
}
bool pager_online(void) { return pager.backend && pager.state == PAGER_ACTIVE; }
bool pager_can_reserve(void)
{ return pager.state == PAGER_ACTIVE && !pager.sticky && pager.counts[ST_FREE] > 0; }
static uint32_t keep_floor(void)
{
    return pager.capacity / 8 > 2 * PAGER_BATCH ? pager.capacity / 8 : 2 * PAGER_BATCH;
}
bool pager_keep_copy(void) { return pager.counts[ST_FREE] > keep_floor(); }
/* Up to want consecutive FREE slots in one contiguous LBA run, RESERVED for
 * the caller. Bounded scan; zero when none was found in this attempt. */
static uint32_t slot_reserve(uint32_t want, uint32_t *count)
{
    *count = 0;
    if (!pager_can_reserve() || !want) return 0;
    unsigned budget = SCAN_WORDS;
    for (uint32_t n = 0; n < pager.extents && budget; n++) {
        uint32_t xi = (pager.cursor + n) % pager.extents;
        struct pager_extent *x = pager.extent[xi];
        if (!x || !x->counts[ST_FREE]) continue;
        for (uint32_t w = 0; w < PAGER_EXTENT_SLOTS / 32 && budget; w++, budget--) {
            uint32_t word = (x->hint / 32 + w) % (PAGER_EXTENT_SLOTS / 32), bits = x->free_map[word];
            if (!bits) continue;
            uint32_t i = word * 32 + (uint32_t)__builtin_ctz(bits);
            uint64_t lba;
            if (!slot_lba(x, i, &lba)) { state_set(x, i, ST_BAD); continue; } /* defensive */
            uint32_t got = 1;
            for (uint64_t next; got < want && i + got < PAGER_EXTENT_SLOTS &&
                 state_get(x, i + got) == ST_FREE && slot_lba(x, i + got, &next) &&
                 next == lba + (uint64_t)got * SECTORS_PER_PAGE; got++) {}
            for (uint32_t k = 0; k < got; k++) state_set(x, i + k, ST_RESERVED);
            x->hint = (i + got) % PAGER_EXTENT_SLOTS; pager.cursor = xi;
            *count = got; publish();
            return (x->generation << HANDLE_BITS) | (xi * PAGER_EXTENT_SLOTS + i + 1);
        }
    }
    return 0;
}

/* ---- I/O ---- */

static int io_run(struct pager_io *io)
{
    if (!pager.backend) return -PAGER_EIO;
    int e; unsigned tries = 0;
    uint64_t begin = pclock();
    pager.inflight++;
    while ((e = pager.backend->submit(pager.ctx, io)) == -PAGER_EAGAIN && tries++ < RESERVE_WAITS)
        task_sleep_ms(1); /* the reserved record returns at its owner's completion */
    if (!e) {
        if (io->cls == PAGER_PREWRITE) {
            pager.speculative = io;
            if (pager.cancel_requested && pager.backend->cancel) pager.backend->cancel(pager.ctx, io);
        }
        e = pager.backend->wait(pager.ctx, io);
        if (pager.speculative == io) pager.speculative = 0;
    }
    pager.inflight--;
    waited += pclock() - begin;
    pager.idle_since = now_ms();
    return e;
}
void pager_demand(void)
{
    pager.last_demand = now_ms();
    /* Demand arrival cancels or deprioritises speculative writeback only;
     * mandatory page-out keeps its f1-83 aging and promotion. */
    if (pager.speculative && pager.backend && pager.backend->cancel) {
        if (pager.backend->cancel(pager.ctx, pager.speculative)) pager.stats.cancelled++;
    } else pager.cancel_requested = true;
}
int pager_page_in(uint32_t handle, void *buffer)
{
    uint64_t start = pclock(), before = waited;
    if (!pager_order_enter(PAGER_ORDER_SLOTS, SITE)) return -PAGER_EDEADLK;
    uint32_t i; uint64_t lba = 0;
    struct pager_extent *x = slot_extent(handle, &i);
    bool ok = x && buffer && state_get(x, i) == ST_USED && slot_lba(x, i, &lba) &&
              pager.backend && pager.state != PAGER_FAILED;
    pager_order_exit(PAGER_ORDER_SLOTS);
    int e = ok ? 0 : -PAGER_EIO;
    if (ok) {
        pager_demand();
        if (!pager_order_enter(PAGER_ORDER_IO, SITE)) return -PAGER_EDEADLK;
        struct pager_io io = { .buffer = buffer, .lba = lba, .bytes = PAGER_PAGE, .cls = PAGER_DEMAND };
        e = io_run(&io);
        pager_order_exit(PAGER_ORDER_IO);
    }
    uint32_t us = elapsed_us(start, before);
    pager.stats.in_us += us;
    if (us > pager.stats.max_in_us) pager.stats.max_in_us = us;
    if (e) {
        pager.stats.read_errors++;
        klog("[pager] page-in failure slot=%u result=%d state=%u", handle, e, (unsigned)pager.state);
        return e == -PAGER_EDEADLK ? e : -PAGER_EIO;
    }
    pager.stats.pageins++;
    pager.cancel_requested = false;
    return 0;
}

/* ---- page-out worker ---- */

static void complete(struct reclaim_io *io, bool ok)
{
    if (reclaim_writeback_complete(io, ok)) return;
    /* A fault held the object: retry on a later step, never drop the hold. */
    if (reclaim_writeback_live(io) && pager.retries < ARRAY_SIZE(pager.retry)) {
        pager.retry[pager.retries] = *io; pager.retry_ok[pager.retries++] = ok;
    }
}
static bool retry_completions(void)
{
    unsigned n = pager.retries; bool progress = false;
    pager.retries = 0;
    for (unsigned i = 0; i < n; i++) {
        struct reclaim_io io = pager.retry[i]; bool ok = pager.retry_ok[i];
        if (reclaim_writeback_complete(&io, ok)) progress = true;
        else if (reclaim_writeback_live(&io)) { pager.retry[pager.retries] = io; pager.retry_ok[pager.retries++] = ok; }
    }
    return progress;
}
static void write_group(struct reclaim_io *io, bool *ok, unsigned first, unsigned last, bool speculative)
{
    uint32_t i; uint64_t lba = 0;
    struct pager_extent *x = slot_extent(io[first].slot, &i);
    int e = x && slot_lba(x, i, &lba) ? 0 : -PAGER_EIO;
    if (!e) {
        if (!pager_order_enter(PAGER_ORDER_IO, SITE)) e = -PAGER_EDEADLK;
        else {
            struct pager_io r = { .buffer = pager.bounce + first * PAGER_PAGE, .lba = lba,
                .bytes = (last - first) * PAGER_PAGE, .cls = speculative ? PAGER_PREWRITE : PAGER_MANDATORY,
                .write = true };
            e = io_run(&r);
            pager_order_exit(PAGER_ORDER_IO);
        }
    }
    for (unsigned k = first; k < last; k++) {
        ok[k] = !e; io[k].written = !e;
        /* A failed write retires its slot; the resident dirty page survives.
         * A cancelled speculative write leaves the slot reusable. */
        if (e && e != -PAGER_ECANCELED && e != -PAGER_EDEADLK) slot_bad(io[k].slot);
    }
    if (!e) { pager.write_errors = 0; return; }
    if (e == -PAGER_ECANCELED) { pager.stats.cancelled += last - first; return; }
    pager.stats.write_errors += last - first;
    if (e != -PAGER_EDEADLK && ++pager.write_errors >= WRITE_ERROR_LIMIT && !pager.sticky) {
        pager.sticky = -PAGER_EIO; publish();
        klog("[pager] sticky write error result=%d capacity=%u used=%u", e, pager.capacity, pager.counts[ST_USED]);
    }
}
bool pager_pageout_step(void)
{
    if (!pager.backend || !pager.bounce || pager.out_busy) return false;
    bool progress = retry_completions();
    struct reclaim_io io[PAGER_BATCH];
    bool ok[PAGER_BATCH] = { 0 };
    unsigned n = 0;
    bool speculative = false;
    if (!pager_order_enter(PAGER_ORDER_PAGEOUT, SITE)) return progress;
    pager.out_busy = true;
    uint64_t start = pclock(), before = waited;
    /* Mandatory entries first; a batch never mixes speculative writes. */
    while (n < PAGER_BATCH && reclaim_writeback_take_class(&io[n], false)) n++;
    if (!n) {
        speculative = true;
        while (n < PAGER_BATCH && reclaim_writeback_take_class(&io[n], true)) n++;
    }
    if (!n) goto out;
    progress = true;
    bool admit = pager.state == PAGER_ACTIVE && !pager.sticky &&
                 (!pager.backend->writable || pager.backend->writable(pager.ctx));
    for (unsigned k = 0; k < n; k++) {
        io[k].slot = 0; io[k].written = false;
        if (!reclaim_writeback_prepare(&io[k], admit ? pager.bounce + k * PAGER_PAGE : 0))
            io[k].outcome = RECLAIM_DEFER;
    }
    if (pager_order_enter(PAGER_ORDER_SLOTS, SITE)) {
        for (unsigned k = 0; k < n;) {
            if (io[k].outcome != RECLAIM_WRITE || io[k].slot) { k++; continue; }
            unsigned m = k;
            while (m < n && io[m].outcome == RECLAIM_WRITE && !io[m].slot) m++;
            uint32_t got, h = slot_reserve(m - k, &got);
            if (!h) { for (; k < m; k++) io[k].outcome = RECLAIM_DEFER; continue; }
            for (uint32_t j = 0; j < got; j++) io[k + j].slot = h + j;
            k += got;
        }
        pager_order_exit(PAGER_ORDER_SLOTS);
    } else for (unsigned k = 0; k < n; k++) if (io[k].outcome == RECLAIM_WRITE && !io[k].slot) io[k].outcome = RECLAIM_DEFER;
    for (unsigned k = 0; k < n;) {
        if (io[k].outcome != RECLAIM_WRITE) {
            ok[k] = io[k].outcome == RECLAIM_CLEAN;
            if (io[k].outcome == RECLAIM_CLEAN) pager.stats.clean_discards += !io[k].prewrite;
            if (io[k].outcome == RECLAIM_DEFER) pager.stats.deferred++;
            k++; continue;
        }
        uint32_t i; uint64_t lba = 0, next;
        struct pager_extent *x = slot_extent(io[k].slot, &i);
        if (x) slot_lba(x, i, &lba);
        unsigned m = k + 1;
        while (m < n && io[m].outcome == RECLAIM_WRITE && (x = slot_extent(io[m].slot, &i)) &&
               slot_lba(x, i, &next) && next == lba + (uint64_t)(m - k) * SECTORS_PER_PAGE) m++;
        write_group(io, ok, k, m, speculative);
        k = m;
    }
    for (unsigned k = 0; k < n; k++) {
        bool was_out = !io[k].prewrite && io[k].outcome != RECLAIM_DEFER && io[k].outcome != RECLAIM_GONE && ok[k];
        if (io[k].prewrite && io[k].written) pager.stats.prewrites++;
        if (was_out && io[k].written) pager.stats.pageouts++;
        complete(&io[k], ok[k]);
    }
    {
        uint32_t us = elapsed_us(start, before);
        pager.stats.out_us += us;
        if (us > pager.stats.max_out_us) pager.stats.max_out_us = us;
    }
out:
    pager.out_busy = false;
    pager_order_exit(PAGER_ORDER_PAGEOUT);
    /* Wake before page-in starts giving up clean copies. */
    if (n && pager.counts[ST_FREE] <= keep_floor() + PAGER_SLOT_LOW) pager_anticipate();
    return progress;
}

/* ---- idle prewrite ---- */

bool pager_prewrite_step(uint64_t now)
{
    if (!pager_online() || pager.sticky || !pager.bounce) return false;
    if (now - pager.last_prewrite < PAGER_PREWRITE_GAP_MS) return false;
    if (pager.last_demand && now - pager.last_demand < PAGER_DEMAND_QUIET_MS) return false;
    struct mm_ledger v; ledger_snapshot(&v);
    /* A speculative batch must leave mandatory reclaim above the growth
     * mark even when the last queued copy completes. */
    if (v.pressure || v.zone[ZONE_NORMAL].free > v.high + v.high / 2) return false;
    if (pager.counts[ST_FREE] <= keep_floor() + PAGER_SLOT_LOW + PAGER_BATCH) return false;
    if (pager.backend->idle && !pager.backend->idle(pager.ctx)) return false;
    pager.last_prewrite = now;
    pager.cancel_requested = false;
    uint64_t start = pclock(), before = waited;
    unsigned queued = reclaim_prewrite_slice(PAGER_PREWRITE_QUEUE);
    uint32_t us = elapsed_us(start, before);
    if (us > pager.stats.max_slice_us) pager.stats.max_slice_us = us;
    return queued != 0;
}

/* ---- extent manager (sleepable, PAGER_ORDER_MANAGER) ---- */

static uint64_t disk_reserve(uint64_t capacity)
{
    uint64_t percent = capacity / 100 * PAGER_RESERVE_PERCENT;
    return percent > PAGER_RESERVE_FLOOR ? percent : PAGER_RESERVE_FLOOR;
}
/* fx-hlperf4: the manager grows on slot consumption. The zero-minimum
 * configuration needs its first extent when reclaim is under pressure,
 * since reclaim cannot queue page-out until a slot exists. */
static bool slots_low(void)
{
    if (pager.counts[ST_FREE] > keep_floor() + PAGER_SLOT_LOW) return false;
    if (!pager.capacity) return ledger_pressure();
    return pager.counts[ST_USED] || pager.counts[ST_RESERVED];
}
static int64_t commit_headroom(void) { return ledger_commit_headroom ? ledger_commit_headroom() : 0; }
/* Only the step after an urgent publication can batch a remaining deficit.
 * Recheck demand in case the pages or the charge went away in between. */
static uint32_t followup_count(void)
{
    if (!pager.grow_more || !(pager.counts[ST_USED] || pager.counts[ST_RESERVED])) return 0;
    int64_t headroom = commit_headroom();
    if (headroom >= 0) return 0;
    uint64_t count = ((uint64_t)-headroom + PAGER_EXTENT_SLOTS - 1) / PAGER_EXTENT_SLOTS;
    return count < PAGER_GROW_MAX_EXTENTS ? (uint32_t)count : PAGER_GROW_MAX_EXTENTS;
}
static struct pager_extent *alloc_extent(void)
{
    uint32_t phys = pmm_alloc();
    if (!phys) return 0;
    mm_claim(phys, 1, MM_PAGER);
    struct pager_extent *x = P2V(phys);
    x->phys = phys;
    return x;
}
static void refill_spares(uint32_t want)
{
    while (pager.spares < want && pager.spares < PAGER_GROW_MAX_EXTENTS && pmm_free_count()) {
        struct pager_extent *x = alloc_extent();
        if (!x) break;
        pager.spare[pager.spares++] = x;
    }
}
/* Validate a map and publish its slots: runs sorted, disjoint, in range;
 * every slot outside a run is failed capacity, never admitted. */
static bool map_valid(const struct pager_map *m)
{
    if (m->runs > PAGER_RUNS) return false;
    uint32_t end = 0;
    for (uint32_t r = 0; r < m->runs; r++) {
        const struct pager_run *run = &m->run[r];
        if (!run->count || run->first < end || run->first > PAGER_EXTENT_SLOTS ||
            run->count > PAGER_EXTENT_SLOTS - run->first) return false;
        end = run->first + run->count;
    }
    return true;
}
static void install_extent(struct pager_extent *x)
{
    pager.generation = (pager.generation + 1) & GENERATION_MASK;
    if (!pager.generation) pager.generation = 1;
    x->generation = pager.generation;
    for (unsigned s = 0; s < 4; s++) pager.counts[s] += x->counts[s];
    pager.extent[pager.extents++] = x;
    pager.capacity += x->counts[ST_FREE];
    publish();
}
static int publish_extent(uint32_t index, const struct pager_map *map)
{
    if (index != pager.extents || index >= pager_max_extents() || !map_valid(map)) return -PAGER_EIO;
    struct pager_extent *x = pager.spares ? pager.spare[--pager.spares] : alloc_extent();
    if (!x) return -PAGER_ENOMEM;
    uint32_t phys = x->phys;
    memset(x, 0, sizeof(*x));
    x->phys = phys; x->map = *map;
    for (uint32_t i = 0; i < PAGER_EXTENT_SLOTS / 16; i++) x->state[i] = 0xffffffffu; /* all BAD */
    x->counts[ST_BAD] = PAGER_EXTENT_SLOTS;
    for (uint32_t r = 0; r < map->runs; r++)
        for (uint32_t i = map->run[r].first; i < map->run[r].first + map->run[r].count && i < pager_extent_bytes(index) / PAGER_PAGE; i++) {
            x->state[i / 16] &= ~(3u << (i % 16 * 2));
            x->free_map[i / 32] |= 1u << (i % 32);
            x->counts[ST_BAD]--; x->counts[ST_FREE]++;
        }
    install_extent(x);
    return 0;
}
static void retire_extent(uint32_t index)
{
    struct pager_extent *x = pager.extent[index];
    for (unsigned s = 0; s < 4; s++) pager.counts[s] -= x->counts[s];
    pager.capacity -= x->counts[ST_FREE];
    pager.extent[index] = 0;
    if (pager.cursor >= index) pager.cursor = 0;
    publish();
}
/* fx-commitwait: one disk sample for growth and for pager_growable_pages.
 * Manager context (PAGER_ORDER_MANAGER): space() may take the volume lock. */
/* Round 2: a free count that is still an upper bound (FAT counting its free
 * clusters after mount, vfs_free_space_known) is not a sample:
 * pager_growable_pages counts 0 until the count is final. grow_one keeps
 * using the bound, as before: the extension itself fails if it does not fit. */
static int space_sample(uint64_t *free, uint64_t *capacity, uint32_t *unit)
{
    *free = *capacity = 0;
    int e = pager.backend->space ? pager.backend->space(pager.ctx, free, capacity) : -PAGER_EIO;
    *unit = pager.backend->allocation_unit ? pager.backend->allocation_unit(pager.ctx) : PAGER_PAGE;
    bool exact = !e && (!pager.backend->space_exact || pager.backend->space_exact(pager.ctx));
    pager.space_known = exact && *unit && *unit <= PAGER_EXTENT_BYTES;
    if (pager.space_known) {
        /* Compute once in manager context. Charge an extent against this
         * ceiling as soon as it is published, even inside a multi-map grow.
         * Holes/bad slots in published maps never become growable again. */
        uint64_t reserve = disk_reserve(*capacity), left = *free > reserve ? *free - reserve : 0;
        /* A shrink can expose the last extent's allowance while the trim
         * sleeps. Never count the slack above a partial manual maximum. */
        uint32_t pages = pager.extents ? (pager.extents - 1) * PAGER_EXTENT_SLOTS +
                         pager_extent_bytes(pager.extents - 1) / PAGER_PAGE : 0;
        for (uint32_t x = pager.extents; x < pager_max_extents(); x++) {
            uint32_t size = pager_extent_bytes(x), needed = (size + *unit - 1) / *unit * *unit;
            if (!size || left < needed) break;
            left -= needed;
            pages += size / PAGER_PAGE;
        }
        pager.space_ceiling = pages;
    }
    pager.space_at = now_ms();
    return e;
}
/* fx-pagergrow round 2: an extent is grown and published only by an active
 * store. pager_shutdown quiesces the store and waits for a growth under way
 * (pager.growing); one that ends after the quiesce publishes nothing (the
 * file keeps the clusters, and a resumed store maps them as its next
 * extent: pf_grow only maps an extent the file already holds). */
/* Internal: no map frame in hand and no disk work done (review r3 finding 1).
 * Positive, so no backend error code (-PAGER_* or -FS_*) can collide. */
#define GROW_NO_MAP 1
/* fx-hllows (hlperf4 review r3 finding 2): a failed trim or release may
 * leave a tail beyond the published extents. Trim again at the published
 * count (pagefile.c pf_shrink changes nothing when the file holds no
 * more); a failure re-arms the backoff from completion. */
/* review r1 finding 1 (lead, 2026-12-22): arm the retry with the most the
 * file can hold after the failed call; while a retry is pending the bound
 * only grows, so a later, shorter failure does not lower it. */
static void arm_trim(uint32_t held)
{
    if (!pager.trim_pending || pager.trim_extents < held) pager.trim_extents = held;
    pager.trim_pending = true;
    pager.trim_after = now_ms() + GROW_RETRY_MS;
}
static void retry_trim(void)
{
    if (!pager.backend->shrink) { pager.trim_pending = false; return; }
    if (!pager.backend->shrink(pager.ctx, pager.extents)) pager.trim_pending = false;
    else pager.trim_after = now_ms() + GROW_RETRY_MS;
}
static int grow_for(const char *reason, uint32_t count)
{
    if (pager.extents >= pager_max_extents()) return -PAGER_ENOSPC;
    if (pager.state != PAGER_ACTIVE) return -PAGER_ECANCELED;
    /* A map shortage retries in 10 ms. Avoid repeated volume queries and
     * disk failure logs until we have at least one frame to publish. */
    if (!pager.spares) refill_spares(1);
    if (!pager.spares) return GROW_NO_MAP;
    uint64_t begin = now_ms();
    uint64_t free = 0, capacity = 0;
    uint32_t unit, first = pager.extents;
    pager.growing = true;
    /* The admission below charges every extent as new clusters, but grow
     * adopts a kept tail without allocating it: on a nearly full volume a
     * growth that came before the idle retry would be refused while the
     * file holds the space. Release the tail first, under the same backoff. */
    if (pager.trim_pending && begin >= pager.trim_after) retry_trim();
    int e = space_sample(&free, &capacity, &unit);
    if (!unit || unit > PAGER_EXTENT_BYTES) { pager.growing = false; return -PAGER_EIO; }
    /* fx-hlperf3 review r1: several extents only on an exact free count.
     * While FAT still counts its free clusters after mount the sample is an
     * upper bound (fat_free_estimate), and a reservation admitted from it
     * can fail part-way: one extent per growth then, as before fx-hlperf3
     * (its own extension fails if it does not fit). */
    if (!pager.space_known && count > 1) count = 1;
    /* grow_one's admission for every extent of the growth: free >= reserve
     * + the rounded sizes of all of them; the count shrinks to what fits. */
    uint64_t needed = 0;
    uint32_t fit = 0;
    if (count > pager_max_extents() - first) count = pager_max_extents() - first;
    for (; fit < count; fit++) {
        uint64_t size = pager_extent_bytes(first + fit);
        size = (size + unit - 1) / unit * unit;
        if (!size || free < disk_reserve(capacity) + needed + size) break;
        needed += size;
    }
    if (!e && !fit) e = -PAGER_ENOSPC;
    if (!e && pager.state != PAGER_ACTIVE) e = -PAGER_ECANCELED;
    /* Claim the actual frames before reserve/grow can sleep. Another task
     * may consume every remaining free frame during the disk barrier. */
    if (!e && fit > pager.spares) refill_spares(fit);
    if (fit > pager.spares) fit = pager.spares;
    /* At most one pool's worth per barrier. Stop at a quiesce between
     * calls, and publish each extent only after its map is complete. */
    uint32_t added = 0, runs = 0;
    bool allocated = !e && fit; /* a backend call may extend the file */
    if (!e && fit > 1 && pager.backend->reserve) e = pager.backend->reserve(pager.ctx, first + fit);
    while (!e && added < fit) {
        if (pager.state != PAGER_ACTIVE) { e = -PAGER_ECANCELED; break; }
        struct pager_map map;
        e = pager.backend->grow(pager.ctx, pager.extents, &map);
        if (!e && pager.state != PAGER_ACTIVE) e = -PAGER_ECANCELED;
        if (!e) e = publish_extent(pager.extents, &map);
        if (!e) { added++; runs += map.runs; }
    }
    /* Review r1: a growth that ends early in an active store gives back what
     * it reserved and did not publish: a reservation that failed part-way
     * (its accepted steps are durable, pagefile.c extend_to) or a map that
     * failed after it. The file is trimmed to the published extents, so no
     * swap space stays held until the next boot and the next growth's
     * admission (which counts every extent it adds as new clusters) sees the
     * disk as it is. A quiesced store keeps the tail for the resumed store to
     * map (above); the next open adopts its whole extents and trims a part. */
    /* fx-hllows: a published growth clears the retry only when it reaches
     * trim_extents, the most the file can hold after the failed call (the
     * retired extent for a trim, first + fit for a release); one that adopts
     * part of a longer tail leaves it armed (review r1 finding 1). A release
     * that fails keeps a tail of its own: arm retry_trim (idle step or next
     * growth) from completion, as shrink_one does. */
    if (added && pager.extents >= pager.trim_extents) pager.trim_pending = false;
    int release = 0;
    if (e && allocated && pager.state == PAGER_ACTIVE && pager.backend->shrink) {
        release = pager.backend->shrink(pager.ctx, pager.extents);
        if (release) arm_trim(first + fit);
        else pager.trim_pending = false;
    }
    pager.growing = false;
    uint32_t ms = (uint32_t)(now_ms() - begin);
    if (!added) {
        pager.stats.grow_failures++;
        klog("[pager] grow extents=%u result=%d free_mib=%u reserve_mib=%u ms=%u reason=%s count=%u release=%d",
             pager.extents, e, (unsigned)(free >> 20), (unsigned)(disk_reserve(capacity) >> 20), ms, reason, fit,
             release);
        return e ? e : -PAGER_EIO;
    }
    pager.stats.grows++;
    pager.stats.grown_extents += added;
    pager.stats.last_grow_extents = added;
    pager.stats.last_grow_ms = ms;
    if (ms > pager.stats.max_grow_ms) pager.stats.max_grow_ms = ms;
    uint64_t used = 0;
    for (uint32_t i = 0; i < added; i++) used += (pager_extent_bytes(first + i) + unit - 1) / unit * unit;
    /* fx-pagergrow: ms is the whole backend growth (cache-accepted FAT
     * reservation, one durability barrier, chain map) on the manager.
     * fx-hlperf3: added= the extents this growth published (one barrier
     * per PAGER_GROW_MAX_EXTENTS), result= an error that ended it early;
     * review r1: release= the trim of what it did not publish (0: none
     * needed or done; an error: fx-hllows retry_trim releases it later). */
    klog("[pager] grow extents=%u capacity=%u runs=%u free_mib=%u ms=%u reason=%s headroom=%lld slots_free=%u added=%u result=%d release=%d",
         pager.extents, pager.capacity, runs, (unsigned)((free > used ? free - used : 0) >> 20), ms,
         reason, (long long)commit_headroom(), pager.counts[ST_FREE], added, e, release);
    return 0;
}
static int grow_one(void)
{
    int e = grow_for("minimum", 1);
    return e == GROW_NO_MAP ? -PAGER_ENOMEM : e;
}
static bool open_store(void)
{
    uint32_t existing = 0;
    int e = pager.backend->open ? pager.backend->open(pager.ctx, &existing) : 0;
    if (e) {
        pager.opened = true; /* completed failure must not spin the manager */
        pager.state = PAGER_FAILED; publish();
        klog("[pager] attach result=%d swap=none commit=ram", e);
        return false;
    }
    if (existing > pager_max_extents()) {
        /* At boot no slot has an owner yet. Enforce a lowered manual maximum
         * on the physical backing file before mapping any retained extent. */
        e = pager.backend->shrink ? pager.backend->shrink(pager.ctx, pager_max_extents()) : -PAGER_EIO;
        if (e) {
            pager.opened = true; pager.state = PAGER_FAILED; publish();
            klog("[pager] manual maximum resize result=%d swap=none commit=ram", e);
            return false;
        }
        existing = pager_max_extents();
    }
    /* Existing extents (kept across boots) are mapped, never trusted:
     * every slot starts FREE, newly exposed anonymous pages are zeroed. */
    for (uint32_t i = 0; i < existing; i++) {
        struct pager_map map;
        e = pager.backend->grow(pager.ctx, i, &map);
        if (!e) e = publish_extent(i, &map);
        if (e) break;
    }
    pager.opened = true;
    pager.state = PAGER_ACTIVE;
    while (!e && pager.extents < pager_min_extents()) e = grow_one();
    if (!pager.extents && pager_min_extents()) {
        pager.state = PAGER_FAILED; publish();
        klog("[pager] attach result=%d swap=none commit=ram", e ? e : -PAGER_ENOSPC);
        return false;
    }
    /* A retained file or zero minimum can open without calling grow_for. */
    if (!pager.space_at) {
        uint64_t free, capacity; uint32_t unit;
        (void)space_sample(&free, &capacity, &unit);
    }
    refill_spares(PAGER_GROW_MAX_EXTENTS);
    pager.idle_since = now_ms();
    publish();
    klog("[pager] attach extents=%u capacity=%u result=%d", pager.extents, pager.capacity, e);
    return true;
}
static bool shrink_one(uint64_t now)
{
    if (pager.extents <= pager_min_extents()) return false;
    uint32_t index = pager.extents - 1;
    struct pager_extent *x = pager.extent[index];
    /* Never relocate: only a trailing extent without live slots goes, and
     * never below the commitment it backs plus one extent of headroom. */
    if (x->counts[ST_USED] || x->counts[ST_RESERVED]) return false;
    if (commit_headroom() - (int64_t)x->counts[ST_FREE] < PAGER_EXTENT_SLOTS) return false;
    if ((pager.counts[ST_USED] || pager.counts[ST_RESERVED]) &&
        pager.counts[ST_FREE] - x->counts[ST_FREE] <= keep_floor() + PAGER_SLOT_LOW) return false;
    pager.extents--;
    retire_extent(index);
    pager.shrinking = true;
    int e = pager.backend->shrink ? pager.backend->shrink(pager.ctx, pager.extents) : 0;
    /* Even a failed trim may have released clusters. Only a fresh grow
     * can establish ownership and publish a new map for this index. */
    if (e) {
        pager.stats.shrink_failures++;
        arm_trim(pager.extents + 1);
    } else {
        pager.stats.shrinks++;
        pager.trim_pending = false;
    }
    if (pager.spares < PAGER_GROW_MAX_EXTENTS) pager.spare[pager.spares++] = x;
    else mm_free(x->phys, MM_PAGER);
    /* Keep the last ceiling through the trim, then sample the actual disk. */
    uint64_t free, capacity; uint32_t unit;
    (void)space_sample(&free, &capacity, &unit);
    pager.shrinking = false;
    (void)now; /* consecutive trailing extents may follow on later steps */
    klog("[pager] shrink extents=%u capacity=%u result=%d", pager.extents, pager.capacity, e);
    return true;
}
/* Both the worker predicate and timer-driven steps respect the backoff. */
static bool growth_possible(uint64_t now)
{
    return pager.state == PAGER_ACTIVE && !pager.sticky && pager.extents < pager_max_extents() &&
           now >= pager.grow_after && !(pager.grow_blocked && now - pager.grow_retry < GROW_RETRY_MS);
}
bool pager_manager_step(uint64_t now)
{
    if (!pager.backend || !pager.boot_ready) return false;
    if (!pager_order_enter(PAGER_ORDER_MANAGER, SITE)) return false;
    bool progress = false;
    if (!pager.opened) { progress = open_store(); goto out; }
    if (pager.state != PAGER_ACTIVE || pager.sticky) goto out;
    /* fx-commitwait: the growable part of commit (pager_growable_pages)
     * follows the disk; a growth refreshes it too. Round 2: while the free
     * count is not final, sampled again every PAGER_SPACE_RETRY_MS. */
    if (!pager.space_at || now - pager.space_at >= PAGER_SPACE_SAMPLE_MS ||
        (!pager.space_known && now - pager.space_at >= PAGER_SPACE_RETRY_MS)) {
        uint64_t free, capacity; uint32_t unit;
        (void)space_sample(&free, &capacity, &unit);
    }
    if (pager.grow_blocked && now - pager.grow_retry >= GROW_RETRY_MS)
        pager.grow_blocked = false;
    bool urgent = slots_low();
    uint32_t count = urgent ? 1 : followup_count();
    if (!count) pager.grow_more = false;
    if (count && growth_possible(now)) {
        uint64_t began = now_ms();
        int e = grow_for("pageout", count);
        if (!e) {
            pager.grow_more = urgent && pager.backend->reserve && pager.space_known && commit_headroom() < 0;
        } else if (e == -PAGER_ENOMEM || e == -PAGER_EAGAIN) {
            /* The backend may already have done disk work (a transaction
             * can also return -FS_EAGAIN when the volume moved under it).
             * Keep the commit allowance, but delay the next attempt from
             * completion. */
            pager.grow_after = now_ms() + PAGER_SPACE_RETRY_MS;
        } else if (e != -PAGER_ECANCELED && e != GROW_NO_MAP) {
            pager.grow_blocked = true;
            pager.grow_retry = now + (now_ms() - began);
        }
        /* No map yet (GROW_NO_MAP): let the worker sleep a tick and retry
         * without withdrawing growable commit or entering the disk backoff. */
        progress = e != GROW_NO_MAP;
        pager.idle_since = now;
    } else if (now - pager.idle_since >= PAGER_SHRINK_IDLE_MS && !pager.inflight &&
               !reclaim_writeback_waiting()) {
        if (pager.trim_pending && now >= pager.trim_after) {
            /* A failed trim retired its map but may still hold clusters.
             * Retry even at the minimum, without publishing any slots. */
            pager.shrinking = true;
            retry_trim();
            uint64_t free, capacity; uint32_t unit;
            (void)space_sample(&free, &capacity, &unit);
            pager.shrinking = false;
            progress = true;
        } else progress = shrink_one(now);
    }
out:
    if (pager.state == PAGER_ACTIVE) refill_spares(PAGER_GROW_MAX_EXTENTS);
    pager_order_exit(PAGER_ORDER_MANAGER);
    return progress;
}
bool pager_manager_ready(uint64_t now)
{
    if (!pager.boot_ready || !pager.backend) return false;
    if (!pager.opened) return true;
    return growth_possible(now) && (slots_low() || followup_count());
}
bool pager_growth_pending(void)
{
    uint64_t now = now_ms();
    return pager.growing || (now < pager.grow_after && slots_low()) || pager_manager_ready(now);
}
void pager_anticipate(void)
{
    if (!pager.workers || !pager.boot_ready || !pager.backend || !pager.opened ||
        !slots_low() || !growth_possible(now_ms())) return;
    pager.stats.anticipations++;
    kwait_wake_irq(&pager.manager, false);
}
uint32_t pager_growable_pages(void)
{
    if (!pager.backend || pager.state != PAGER_ACTIVE || pager.sticky || pager.grow_blocked || !pager.space_known)
        return 0;
    uint32_t mapped = pager.extents * PAGER_EXTENT_SLOTS;
    return pager.space_ceiling > mapped ? pager.space_ceiling - mapped : 0;
}
/* The shared admission API retries after dropping pins or locks. No
 * sleeps, growth requests or synchronous opens, even on a full disk. */
bool pager_commit_wait(uint32_t pages)
{
    if (!pager.boot_ready || !pager_online() || pager.sticky || (g_current && g_current->preempt_holds)) return false;
    if (!pager_order_check(PAGER_ORDER_MANAGER, SITE)) return false;
    return commit_headroom() + pager_growable_pages() >= (int64_t)pages;
}

void pager_bootstrap_complete(void)
{
    if (pager.boot_ready) return;
    pager.boot_ready = true;
    if (pager.workers) kwait_wake_all(&pager.manager);
}

/* ---- lifecycle ---- */

void pager_snapshot(struct pager_stats *out)
{
    *out = pager.stats;
    out->state = pager.state; out->extents = pager.extents; out->capacity = pager.capacity;
    out->free = pager.counts[ST_FREE]; out->reserved = pager.counts[ST_RESERVED];
    out->used = pager.counts[ST_USED]; out->bad = pager.counts[ST_BAD];
    out->inflight = pager.inflight; out->sticky = pager.sticky; out->grow_blocked = pager.grow_blocked;
    out->generation = pager.generation;
}
static bool resources(void)
{
    if (pager.bounce) return true;
    /* Minimum I/O resources stay resident and pinned: one batch of bounce
     * pages for page-out snapshots (one f0-43 token, CPU and device use). */
    uint32_t phys = pmm_alloc_contig(PAGER_BATCH);
    if (!phys) return false;
    mm_claim(phys, PAGER_BATCH, MM_PAGER);
    pager.pin = (struct mm_pin){ .generation = 1, .first_pfn = phys / PAGE_SIZE, .pages = PAGER_BATCH,
        .address_mask = UINT32_MAX, .alignment = PAGE_SIZE, .direction = MM_PIN_BIDIRECTIONAL };
    if (mm_pin && mm_pin(&pager.pin)) {
        klog("[pager] bounce pin refused");
        pager.pin.ticket = 0;
    }
    pager.bounce_phys = phys;
    pager.bounce = P2V(phys);
    return true;
}
int pager_attach(const struct pager_backend *backend, void *ctx)
{
    if (!backend || !backend->grow || !backend->submit || !backend->wait) return -PAGER_EIO;
    if (pager.backend) return -PAGER_EBUSY;
    if (!resources()) return -PAGER_ENOMEM;
    pager.backend = backend; pager.ctx = ctx;
    pager.state = PAGER_OFF;
    if (pager.workers) kwait_wake_all(&pager.manager);
    return 0;
}
static void drain_queue(void)
{
    struct reclaim_io io;
    while (reclaim_writeback_take(&io)) { io.outcome = RECLAIM_DEFER; io.slot = 0; complete(&io, false); }
}
int pager_shutdown(void)
{
    if (!pager.backend || pager.state == PAGER_OFF) return 0;
    if (pager.state == PAGER_ACTIVE) pager.state = PAGER_QUIESCED;
    publish();
    uint64_t deadline = now_ms() + DRAIN_MS;
    /* fx-pagergrow round 2: also a growth or shrink already under way on
     * the manager: the backing file is closed only after it returned. */
    while ((pager.inflight || pager.out_busy || pager.growing || pager.shrinking) && now_ms() < deadline) task_sleep_ms(1);
    if (pager.inflight || pager.out_busy || pager.growing || pager.shrinking) {
        if (pager.state == PAGER_QUIESCED) pager.state = PAGER_ACTIVE;
        publish();
        klog("[pager] shutdown live=%u inflight=%u growing=%u result=%d", pager.counts[ST_USED], pager.inflight,
             pager.growing || pager.shrinking ? 1u : 0u, -PAGER_EBUSY);
        return -PAGER_EBUSY;
    }
    drain_queue();
    int e = pager.backend->detach ? pager.backend->detach(pager.ctx) : 0;
    klog("[pager] shutdown live=%u inflight=0 result=%d", pager.counts[ST_USED], e);
    return e;
}
int pager_resume(void)
{
    if (!pager.backend || pager.state != PAGER_QUIESCED) return 0;
    if (!pager_order_enter(PAGER_ORDER_MANAGER, SITE)) return -PAGER_EDEADLK;
    int e = pager.backend->reattach ? pager.backend->reattach(pager.ctx) : 0;
    /* The reopened file must still own exactly the published runs. */
    for (uint32_t i = 0; !e && i < pager.extents; i++) {
        struct pager_map map;
        e = pager.backend->grow(pager.ctx, i, &map);
        if (!e && memcmp(&map, &pager.extent[i]->map, sizeof(map))) e = -PAGER_EIO;
    }
    /* The disk may have changed during quiesce. Do not revive the old
     * commitment ceiling until the store has a fresh exact count. */
    if (!e) {
        uint64_t free, capacity; uint32_t unit;
        (void)space_sample(&free, &capacity, &unit);
    }
    pager.state = e ? PAGER_FAILED : PAGER_ACTIVE;
    publish();
    pager_order_exit(PAGER_ORDER_MANAGER);
    klog("[pager] resume extents=%u result=%d", pager.extents, e);
    return e;
}
void pager_media_lost(void)
{
    if (!pager.backend) return;
    pager.state = PAGER_FAILED; pager.sticky = -PAGER_EIO;
    publish();
    klog("[pager] media lost live=%u", pager.counts[ST_USED]);
}
bool pager_volume_live(void)
{ return pager.backend && (pager.counts[ST_USED] || pager.counts[ST_RESERVED] || pager.inflight); }
void pager_wake(void)
{
    if (pager.workers) kwait_wake_irq(&pager.work, false);
}
/* fx-idlework: the record repeats only what changed. An idle store printed
 * the same all-zero line every 30 s, a protected boot-log line, so each one
 * was its own disk write; unchanged counters wait for a 10 min heartbeat. */
#define RECORD_IDLE_MS 600000u
static bool record_same(const struct pager_stats *a, const struct pager_stats *b)
{
    return a->state == b->state && a->extents == b->extents && a->capacity == b->capacity && a->free == b->free &&
           a->used == b->used && a->reserved == b->reserved && a->bad == b->bad && a->pageouts == b->pageouts &&
           a->pageins == b->pageins && a->prewrites == b->prewrites && a->clean_discards == b->clean_discards &&
           a->write_errors == b->write_errors && a->read_errors == b->read_errors &&
           a->order_violations == b->order_violations && a->max_out_us == b->max_out_us && a->max_in_us == b->max_in_us &&
           a->commit_waits == b->commit_waits && a->commit_growths == b->commit_growths &&
           a->anticipations == b->anticipations && a->ahead_grows == b->ahead_grows &&
           a->max_grow_ms == b->max_grow_ms && a->last_grow_ms == b->last_grow_ms &&
           a->max_wait_ms == b->max_wait_ms && a->waits_unneeded == b->waits_unneeded &&
           a->grown_extents == b->grown_extents;
}
void pager_poll(uint64_t now)
{
    static struct pager_stats printed;
    static uint64_t printed_at;
    if (!pager.backend || (pager.last_record && now - pager.last_record < RECORD_MS)) return;
    pager.last_record = now ? now : 1;
    struct pager_stats s; pager_snapshot(&s);
    if (printed_at && record_same(&s, &printed) && now - printed_at < RECORD_IDLE_MS) return;
    printed = s; printed_at = now ? now : 1;
    /* Preserve commit=waits/growths/anticipations. The first two stay
     * zero. The third counts manager wakes under actual slot pressure. */
    klog("[pager] stats state=%u extents=%u capacity=%u free=%u used=%u reserved=%u bad=%u out=%llu in=%llu pre=%llu clean=%llu err=%llu/%llu viol=%u max_us=%u/%u commit=%llu/%llu/%llu",
         s.state, s.extents, s.capacity, s.free, s.used, s.reserved, s.bad,
         (unsigned long long)s.pageouts, (unsigned long long)s.pageins, (unsigned long long)s.prewrites,
         (unsigned long long)s.clean_discards, (unsigned long long)s.write_errors,
         (unsigned long long)s.read_errors, s.order_violations, s.max_out_us, s.max_in_us,
         (unsigned long long)s.commit_waits, (unsigned long long)s.commit_growths,
         (unsigned long long)s.anticipations);
    /* fx-pagergrow: a second statistics line (the first one is near the
     * 254-byte klog limit; the "[pager] stats " prefix keeps the boot log's
     * statistics treatment). growth=grows/ahead-of-demand/failures,
     * grow_ms=slowest/last growth, wait_ms=longest commit wait, unneeded=
     * waits whose pages came without a growth of their own. */
    /* fx-hlperf3: extents=all extents the growths added/those of the last one. */
    if (s.grows || s.commit_waits)
        klog("[pager] stats growth=%llu/%llu/%llu grow_ms=%u/%u wait_ms=%u unneeded=%llu extents=%llu/%u",
             (unsigned long long)s.grows, (unsigned long long)s.ahead_grows, (unsigned long long)s.grow_failures,
             s.max_grow_ms, s.last_grow_ms, s.max_wait_ms, (unsigned long long)s.waits_unneeded,
             (unsigned long long)s.grown_extents, s.last_grow_extents);
}
#ifndef PAGER_HOST_MODEL
static bool work_ready(void *arg)
{ (void)arg; return reclaim_writeback_waiting() || pager.retries; }
/* fx-sessionr2: work_ready stays true while a completion waits for an
 * object a faulting thread holds (ua_page_finish: o->busy until its page-in
 * I/O ends). A pass that moved nothing sleeps a tick, so the holder and the
 * storage worker run whatever their priority, instead of a requeue at the
 * slice end that only peers and higher levels can use. */
static void pageout_worker(void *arg)
{
    (void)arg;
    for (;;) {
        kwait_wait_until(&pager.work, work_ready, 0, deadline_after_ms(PAGER_PREWRITE_GAP_MS));
        bool progress = false;
        for (unsigned n = 0; n < 4 && pager_pageout_step(); n++) progress = true;
        pager_prewrite_step(now_ms());
        if (!progress && pager.retries) task_sleep_ms(1);
        else kpreempt_point();
    }
}
static bool manager_ready(void *arg)
{ (void)arg; return pager_manager_ready(now_ms()); }
static void manager_worker(void *arg)
{
    (void)arg;
    for (;;) {
        kwait_wait_until(&pager.manager, manager_ready, 0, deadline_after_ms(1000));
        /* A step without progress (store not openable yet, growth refused)
         * blocks before the next one: never a pass loop without a
         * scheduling point. */
        if (!pager_manager_step(now_ms())) task_sleep_ms(10);
    }
}
/* Pin the worker stack's PFNs through its kernel PTE vector (one token). */
static void pin_stack(struct task *t, struct mm_pin *pin)
{
    uint32_t va = (uint32_t)(uintptr_t)t->kstack, pages = KSTACK_SIZE / PAGE_SIZE;
    if (!mm_pin || ((va >> 22) != ((va + KSTACK_SIZE - 1) >> 22))) return;
    uint32_t *pd = P2V(vmm_kernel_pd()), table = pd[va >> 22] & ~4095u;
    *pin = (struct mm_pin){ .generation = 1, .first_pfn = vmm_kernel_pte(va) / PAGE_SIZE, .pages = pages,
        .address_mask = UINT32_MAX, .alignment = PAGE_SIZE, .direction = MM_PIN_CPU,
        .pfn_table = table, .first_entry = (va >> 12) & 1023u };
    if (mm_pin(pin)) { klog("[pager] stack pin refused task=%s", t->name); pin->ticket = 0; }
}
void pager_init(void)
{
    static struct mm_pin stack_pins[2];
    kwait_init(&pager.work); kwait_init(&pager.manager);
    /* Runtime diagnostic boots do not launch the normal desktop. */
    if (g_boot.flags & (CBI_F_TEST_REQUEST | CBI_F_HW_CHECK)) pager_bootstrap_complete();
    if (!resources()) { klog("[pager] resources unavailable"); return; }
    struct task *out = task_create_kernel("pager", pageout_worker, 0, P_NORMAL);
    struct task *man = out ? task_create_kernel("pagerman", manager_worker, 0, P_NORMAL) : 0;
    if (!out || !man) {
        /* fx-kstart: a created, never started task is reaped (biosvm.c). */
        if (out) { task_kill(out, -ENOMEM); task_reap(out); }
        klog("[pager] workers unavailable"); return;
    }
    pin_stack(out, &stack_pins[0]); pin_stack(man, &stack_pins[1]);
    pager.workers = true;
    task_start(out); task_start(man);
}
#endif
