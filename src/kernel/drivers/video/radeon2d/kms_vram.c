/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 6: the VRAM radeon2d lends the R300/R4xx KMS module
 * (kms_vram.h has the sizes and their upstream lines). Pure code: no
 * register is programmed here and every kernel service comes through
 * struct radeon_kms_vram_ops. */
#include "kms_vram.h"

#define KV_EIO 5
#define KV_ENOMEM 12
#define KV_EBUSY 16
#define KV_EINVAL 22
#define KV_PAGE 4096u

static uint64_t page_up(uint64_t v) { return (v + KV_PAGE - 1u) & ~(uint64_t)(KV_PAGE - 1u); }
static uint64_t page_down(uint64_t v) { return v & ~(uint64_t)(KV_PAGE - 1u); }
static uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1u) / a * a; }

/* RADEONLog2 (radeon_exa.c 78-91): the index of the highest set bit. */
static unsigned log2_floor(uint64_t v)
{
    unsigned bits = 0;
    while (v >>= 1) bits++;
    return bits;
}

/* The DDX's texture heap for what remains after the back and depth
 * buffers (radeon_exa.c 819-835): FBTexPercent percent, a whole number of
 * the texture regions, none below the minimum (the textures then live in
 * GTT, as the DDX's would in the GART). */
static uint64_t textures(uint64_t rest)
{
    uint64_t t = rest / 100u * RADEON_KMS_VRAM_TEX_PERCENT;
    if (t < RADEON_KMS_VRAM_TEX_REGIONS) return 0;
    unsigned l = log2_floor(t / RADEON_KMS_VRAM_TEX_REGIONS);
    if (l < RADEON_KMS_VRAM_TEX_LOG_MIN) l = RADEON_KMS_VRAM_TEX_LOG_MIN;
    t = (t >> l) << l;
    return t >= RADEON_KMS_VRAM_TEX_MIN ? t : 0;
}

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
    if (minimum > RADEON_KMS_HEAP_MAX) return refuse(plan, "heap_cap", -KV_ENOMEM);
    if (reserved >= end) return refuse(plan, "no_room", -KV_ENOMEM);
    /* The free runs of [reserved, end) between the live claims, each scored
     * by the heap the DDX sizing gives it; the largest heap wins, the lower
     * run on a tie (a smaller window). */
    uint64_t best_first = 0, best_size = 0, best_tex = 0;
    bool window_short = false;
    for (uint64_t at = skip_busy(in, reserved); at < end;) {
        uint64_t stop = run_stop(in, at, end), size = stop > at ? stop - at : 0;
        if (size >= minimum) {
            uint64_t tex = textures(size - minimum);
            uint64_t want = minimum + tex;
            if (want > RADEON_KMS_HEAP_MAX) { want = RADEON_KMS_HEAP_MAX; tex = want - minimum; }
            if (in->window_max && at + want > in->window_max) {
                window_short = true;
                want = in->window_max > at ? page_down(in->window_max - at) : 0;
                tex = want > minimum ? want - minimum : 0;
            }
            if (want >= minimum && want > best_size) { best_first = at; best_size = want; best_tex = tex; }
        }
        /* Past the claim that ended the run (a claim starting inside the
         * page at `at` ends a run of no pages). */
        uint64_t next = skip_busy(in, stop > at ? stop : at + KV_PAGE);
        at = next > at ? next : at + KV_PAGE;
    }
    if (!best_size) return refuse(plan, window_short ? "window" : "no_room", -KV_ENOMEM);
    plan->first = (uint32_t)best_first;
    plan->end = (uint32_t)(best_first + best_size);
    plan->textures = (uint32_t)best_tex;
    plan->target = (uint32_t)best_size;
    plan->refusal = 0;
    return 0;
}

int radeon_kms_vram_take(struct radeon_kms_vram_hold *h, const struct radeon_kms_vram_ops *ops,
                         const struct radeon_kms_vram_in *in, uint32_t phys)
{
    if (!h || !ops || !in || !ops->claim || !ops->release || !ops->reserve || !ops->map || !ops->revoke)
        return -KV_EINVAL;
    if (h->held) return -KV_EBUSY;
    if (h->window && h->phys != phys) { h->reason = "window_moved"; return -KV_EINVAL; }
    if (!phys || (phys & (KV_PAGE - 1u)) || (uint64_t)phys + in->vram > 0x100000000ull) {
        h->reason = "layout";
        return -KV_EINVAL;
    }
    struct radeon_kms_vram_busy busy[RADEON_KMS_VRAM_BUSY_MAX];
    unsigned n = ops->busy ? ops->busy(ops->ctx, phys, in->vram, busy, RADEON_KMS_VRAM_BUSY_MAX) : 0;
    if (n > RADEON_KMS_VRAM_BUSY_MAX) { h->reason = "inventory"; return -KV_EBUSY; }
    struct radeon_kms_vram_in q = *in;
    q.busy = busy;
    q.busy_count = n;
    /* The window is reserved once per boot (the kernel's virtual window
     * allocator never frees): a later hold fits the first one's span. */
    if (h->window && (!q.window_max || q.window_max > h->capacity)) q.window_max = h->capacity;
    struct radeon_kms_vram_plan p;
    int e = radeon_kms_vram_plan(&q, &p);
    if (e) { h->plan = p; h->reason = p.refusal; return e; }
    if (!h->window) {
        void *w = ops->reserve(ops->ctx, p.end);
        if (!w) { h->reason = "window_reserve"; return -KV_ENOMEM; }
        h->window = w;
        h->capacity = p.end;
        h->phys = phys;
    }
    int handle = -1;
    uint32_t generation = 0;
    e = ops->claim(ops->ctx, phys + p.first, phys + p.end, &handle, &generation);
    if (e) { h->reason = "claim"; return e < 0 ? e : -KV_EBUSY; }
    bool wc = false;
    char *want = (char *)h->window + p.first;
    void *mapped = ops->map(ops->ctx, want, h->capacity - p.first, phys + p.first, p.end - p.first, &wc);
    if (mapped != want) {
        if (mapped) ops->revoke(ops->ctx, mapped, p.end - p.first);
        (void)ops->release(ops->ctx, handle, generation);
        h->reason = "mapping";
        return -KV_ENOMEM;
    }
    h->handle = handle;
    h->generation = generation;
    h->plan = p;
    h->wc = wc;
    h->held = true;
    h->reason = 0;
    return 0;
}

int radeon_kms_vram_give(struct radeon_kms_vram_hold *h, const struct radeon_kms_vram_ops *ops)
{
    if (!h || !ops) return -KV_EINVAL;
    if (!h->held) return 0;
    /* The mapping goes first: the claim's release proof is that nothing of
     * this owner maps the range any more. */
    ops->revoke(ops->ctx, (char *)h->window + h->plan.first, h->plan.end - h->plan.first);
    h->held = false;
    int e = ops->release(ops->ctx, h->handle, h->generation);
    h->handle = -1;
    if (e) h->reason = "release";
    return e < 0 ? e : (e ? -KV_EIO : 0);
}
