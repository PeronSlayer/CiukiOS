/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 6-7: the VRAM radeon2d lends the R300/R4xx KMS module and
 * the module's on-demand aperture mappings (kms_vram.h has the sizes and
 * their upstream lines). Pure code: no register is programmed here and
 * every kernel service comes through struct radeon_kms_vram_ops. */
#include "kms_vram.h"

#define KV_EIO 5
#define KV_ENOMEM 12
#define KV_EBUSY 16
#define KV_EINVAL 22
#define KV_PAGE 4096u

static uint64_t page_up(uint64_t v) { return (v + KV_PAGE - 1u) & ~(uint64_t)(KV_PAGE - 1u); }
static uint64_t page_down(uint64_t v) { return v & ~(uint64_t)(KV_PAGE - 1u); }
static uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1u) / a * a; }

static int refuse(struct radeon_kms_vram_plan *plan, const char *why, int e)
{
    plan->first = plan->end = 0;
    plan->refusal = why;
    return e;
}

/* The end of the free run starting at `at` (the first claim above it, or
 * `end`), or `at` itself when a claim covers it. */
static uint64_t run_stop(const struct radeon_kms_vram_in *in, uint64_t at, uint64_t end)
{
    uint64_t stop = end;
    for (unsigned i = 0; i < in->busy_count; i++) {
        const struct radeon_kms_vram_busy *b = &in->busy[i];
        if (b->first >= b->end || b->end <= at) continue;
        if (b->first <= at) return at;
        if (b->first < stop) stop = b->first;
    }
    return page_down(stop);
}

/* Past every claim covering `at`. */
static uint64_t skip_busy(const struct radeon_kms_vram_in *in, uint64_t at)
{
    for (bool moved = true; moved;) {
        moved = false;
        for (unsigned i = 0; i < in->busy_count; i++) {
            const struct radeon_kms_vram_busy *b = &in->busy[i];
            if (b->first < b->end && b->first <= at && b->end > at) { at = page_up(b->end); moved = true; }
        }
    }
    return at;
}

int radeon_kms_vram_plan(const struct radeon_kms_vram_in *in, struct radeon_kms_vram_plan *plan)
{
    if (!plan) return -KV_EINVAL;
    *plan = (struct radeon_kms_vram_plan){0};
    if (!in) return refuse(plan, "layout", -KV_EINVAL);
    uint64_t vram = page_down(in->vram);
    if (!vram || !in->width || !in->height || (in->cpp != 2 && in->cpp != 4) ||
        (uint64_t)in->width * in->cpp > in->pitch || (in->cursor && ((in->cursor & (KV_PAGE - 1u)) ||
        in->cursor >= vram)) || in->busy_count > RADEON_KMS_VRAM_BUSY_MAX || (in->busy_count && !in->busy))
        return refuse(plan, "layout", -KV_EINVAL);
    uint64_t page = (uint64_t)in->pitch * in->height;
    /* The 2D part: every listed mode's scanout and the current mode's
     * lease flip page ([page, 2 * page)). */
    uint64_t reserved = page_up(in->scanout > 2u * page ? in->scanout : 2u * page);
    uint64_t end = in->cursor ? in->cursor : vram;
    plan->reserved = (uint32_t)(reserved > end ? end : reserved);
    uint64_t gart = (uint64_t)(in->gart_mib ? in->gart_mib : RADEON_KMS_VRAM_GART_MIB) << 20;
    uint64_t statics = page_up(RADEON_KMS_VRAM_STOLEN) + page_up(gart / KV_PAGE * 4u);
    uint64_t back = page_up(page);
    uint64_t depth = page_up(align_up(in->height, 16) * align_up(in->width, 32) * in->cpp);
    uint64_t minimum = statics + back + depth;
    plan->statics = (uint32_t)statics;
    plan->back = (uint32_t)back;
    plan->depth = (uint32_t)depth;
    plan->minimum = minimum > UINT32_MAX ? UINT32_MAX : (uint32_t)minimum;
    if (reserved >= end) return refuse(plan, "no_room", -KV_ENOMEM);
    /* Round 7 (D21/D22 replaced): the largest free run of [reserved, end)
     * between the live claims is the heap, the lower one on a tie. */
    uint64_t best_first = 0, best_size = 0;
    for (uint64_t at = skip_busy(in, reserved); at < end;) {
        uint64_t stop = run_stop(in, at, end), size = stop > at ? stop - at : 0;
        if (size >= minimum && size > best_size) { best_first = at; best_size = size; }
        /* Past the claim that ended the run (a claim starting inside the
         * page at `at` ends a run of no pages). */
        uint64_t next = skip_busy(in, stop > at ? stop : at + KV_PAGE);
        at = next > at ? next : at + KV_PAGE;
    }
    if (!best_size) return refuse(plan, "no_room", -KV_ENOMEM);
    plan->first = (uint32_t)best_first;
    plan->end = (uint32_t)(best_first + best_size);
    plan->rest = (uint32_t)(best_size - minimum);
    plan->refusal = 0;
    return 0;
}

int radeon_kms_vram_take(struct radeon_kms_vram_hold *h, const struct radeon_kms_vram_ops *ops,
                         const struct radeon_kms_vram_in *in, uint32_t phys)
{
    if (!h || !ops || !in || !ops->claim || !ops->release || !ops->reserve || !ops->map || !ops->revoke)
        return -KV_EINVAL;
    if (h->held) return -KV_EBUSY;
    if (!phys || (phys & (KV_PAGE - 1u)) || !in->vram || (uint64_t)phys + in->vram > 0x100000000ull) {
        h->reason = "layout";
        return -KV_EINVAL;
    }
    if (h->io.live) { h->reason = "io_live"; return -KV_EBUSY; }   /* unreachable: give refuses first */
    struct radeon_kms_vram_busy busy[RADEON_KMS_VRAM_BUSY_MAX];
    unsigned n = ops->busy ? ops->busy(ops->ctx, phys, in->vram, busy, RADEON_KMS_VRAM_BUSY_MAX) : 0;
    if (n > RADEON_KMS_VRAM_BUSY_MAX) { h->reason = "inventory"; return -KV_EBUSY; }
    struct radeon_kms_vram_in q = *in;
    q.busy = busy;
    q.busy_count = n;
    struct radeon_kms_vram_plan p;
    int e = radeon_kms_vram_plan(&q, &p);
    if (e) { h->plan = p; h->reason = p.refusal; return e; }
    /* The io window is reserved once per boot (the kernel's virtual window
     * allocator never frees), at most the aperture's size. */
    if (!h->io.window) {
        uint32_t capacity = (uint32_t)page_up(in->vram) < RADEON_KMS_IO_WINDOW ? (uint32_t)page_up(in->vram)
                                                                                : RADEON_KMS_IO_WINDOW;
        void *w = ops->reserve(ops->ctx, capacity);
        if (!w) { h->reason = "window_reserve"; return -KV_ENOMEM; }
        h->io.window = w;
        h->io.capacity = capacity;
    }
    int handle = -1;
    uint32_t generation = 0;
    e = ops->claim(ops->ctx, phys + p.first, phys + p.end, &handle, &generation);
    if (e) { h->reason = "claim"; return e < 0 ? e : -KV_EBUSY; }
    h->phys = phys;
    h->vram = (uint32_t)page_down(in->vram);
    h->handle = handle;
    h->generation = generation;
    h->plan = p;
    h->held = true;
    h->reason = 0;
    return 0;
}

int radeon_kms_vram_give(struct radeon_kms_vram_hold *h, const struct radeon_kms_vram_ops *ops)
{
    if (!h || !ops) return -KV_EINVAL;
    if (!h->held) return 0;
    /* The claim's release proof is that nothing of this owner maps VRAM:
     * a module that still maps (never after a clean unload, which iounmaps
     * everything) keeps the claim. */
    if (h->io.live) { h->reason = "io_live"; return -KV_EBUSY; }
    h->held = false;
    int e = ops->release(ops->ctx, h->handle, h->generation);
    h->handle = -1;
    if (e) h->reason = "release";
    return e < 0 ? e : (e ? -KV_EIO : 0);
}

/* ---- the module's ioremaps (round 7) ------------------------------------------ */
static bool page_used(const struct radeon_kms_io *io, uint32_t p) { return io->used[p >> 5] & (1u << (p & 31u)); }
static void page_mark(struct radeon_kms_io *io, uint32_t first, uint32_t count, bool used)
{
    for (uint32_t p = first; p < first + count; p++) {
        if (used) io->used[p >> 5] |= 1u << (p & 31u);
        else io->used[p >> 5] &= ~(1u << (p & 31u));
    }
}

void *radeon_kms_io_map(struct radeon_kms_vram_hold *h, const struct radeon_kms_vram_ops *ops, uint32_t offset,
                        uint32_t bytes, int caching, bool *wc)
{
    bool ignored;
    if (!wc) wc = &ignored;
    *wc = false;
    if (!h || !ops || !ops->map || !h->held || !h->io.window || !bytes || (uint64_t)offset + bytes > h->vram ||
        (caching != RADEON_KMS_IO_CACHED && caching != RADEON_KMS_IO_WC && caching != RADEON_KMS_IO_UC)) {
        if (h) h->io.refusals++;
        return 0;
    }
    struct radeon_kms_io *io = &h->io;
    unsigned slot = RADEON_KMS_IO_MAPS;
    for (unsigned i = 0; i < RADEON_KMS_IO_MAPS; i++) if (!io->maps[i].pages) { slot = i; break; }
    uint64_t span = page_up((uint64_t)(offset & (KV_PAGE - 1u)) + bytes);
    uint32_t pages = (uint32_t)(span / KV_PAGE), need = pages + 1u;   /* + an unmapped guard page */
    uint32_t total = io->capacity / KV_PAGE, first = total, run = 0;
    for (uint32_t p = 0; slot < RADEON_KMS_IO_MAPS && need <= total && p < total; p++) {
        if (page_used(io, p)) { run = 0; continue; }
        if (++run == need) { first = p + 1u - need; break; }
    }
    if (first == total) { io->refusals++; return 0; }
    void *at = (char *)io->window + (uint64_t)first * KV_PAGE;
    /* Never a weaker type than asked: an uncached request stays uncached; a
     * cached or write-combined one is write-combined where the kernel can,
     * else uncached (VRAM is never mapped write-back). */
    void *v = ops->map(ops->ctx, at, pages * KV_PAGE, h->phys + offset, bytes, caching == RADEON_KMS_IO_UC, wc);
    if (v != (char *)at + (offset & (KV_PAGE - 1u))) {
        if (v) ops->revoke(ops->ctx, v, bytes);
        *wc = false;
        io->refusals++;
        return 0;
    }
    if (caching == RADEON_KMS_IO_UC && *wc) {   /* an op that ignored `uncached`: refused */
        ops->revoke(ops->ctx, v, bytes);
        *wc = false;
        io->refusals++;
        return 0;
    }
    page_mark(io, first, need, true);
    io->maps[slot].first = first;
    io->maps[slot].pages = need;
    io->maps[slot].address = v;
    io->maps[slot].bytes = bytes;
    io->live++;
    io->total++;
    if (*wc) io->wc++;
    else io->uc++;
    io->pages_live += need;
    if (io->pages_live > io->peak_pages) io->peak_pages = io->pages_live;
    return v;
}

void radeon_kms_io_unmap(struct radeon_kms_vram_hold *h, const struct radeon_kms_vram_ops *ops, void *address,
                         uint32_t bytes)
{
    if (!h || !ops || !address) return;
    struct radeon_kms_io *io = &h->io;
    for (unsigned i = 0; i < RADEON_KMS_IO_MAPS; i++) {
        if (!io->maps[i].pages || io->maps[i].address != address || io->maps[i].bytes != bytes) continue;
        ops->revoke(ops->ctx, address, bytes);
        page_mark(io, io->maps[i].first, io->maps[i].pages, false);
        io->pages_live -= io->maps[i].pages;
        io->maps[i].pages = 0;
        io->maps[i].address = 0;
        io->live--;
        return;
    }
}
