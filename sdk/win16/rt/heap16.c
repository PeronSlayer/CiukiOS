/* SPDX-License-Identifier: MIT
 * f5-19b (fx-bc-w16rt), lane heap-thunk: the Win16 global heap of one host.
 *
 * Rules (sources in docs/validation/fx-bc-w16rt.md):
 * - A movable block's handle is its selector - 1, a fixed block's handle is
 *   its selector (Wine global.c:128, contract P9).
 * - Protected-mode lock semantics (Microsoft Q61285, contract C03):
 *   GlobalLock counts only for discardable blocks and DGROUP; for other
 *   blocks GlobalFlags reports the GlobalFix count. Internal pins (saved
 *   frames, callback levels: the selector manager) stop movement and
 *   discarding but never show in GlobalFlags.
 * - Movement changes the base of the same selector run, never the handle,
 *   unless a huge block needs more tiles than the following free entries
 *   give (then the run moves, as Wine's SELECTOR_ReallocBlock).
 * - Discarding frees the pages and leaves a not-present selector, so the
 *   handle survives and a later GlobalReAlloc or segment reload refills it.
 * - GlobalDOSAlloc is first-fit on arena paragraphs 1000h..9FFFh with the
 *   identity linear = paragraph * 16 (P3). */
#include "rt16.h"

static inline uint16_t sel_of(uint16_t handle) { return W16_GLOBAL_SELECTOR_OF(handle); }
static uint32_t block_index(const struct w16_global_heap *g, uint16_t h)
{
    uint16_t sel = sel_of(h);
    uint32_t i;
    if ((sel & 7u) != 7u) return UINT32_MAX;
    i = W16_SEL_INDEX(sel);
    if (i >= W32_LDT_CAPACITY_MAX) return UINT32_MAX;
    /* A tile selector names its run's block. */
    while (i > 0 && !g->by_index[i] && g->sel->entries[i].kind != W16_SEL_FREE &&
           (g->sel->entries[i].flags & W16_SELF_HUGE_TILE)) i--;
    return g->by_index[i] ? g->by_index[i] - 1u : UINT32_MAX;
}
struct w16_global_block *w16_global_block_of(struct w16_global_heap *g, uint16_t h)
{
    uint32_t b = g ? block_index(g, h) : UINT32_MAX;
    return b == UINT32_MAX ? 0 : &g->blocks[b];
}
/* Handles must name the block exactly: a movable handle (even) or the
 * selector itself; the selector of a movable block also works (GlobalLock
 * takes either, as in Windows). */
static struct w16_global_block *lookup(struct w16_global_heap *g, uint16_t h)
{
    struct w16_global_block *b = w16_global_block_of(g, h);
    if (!b) return 0;
    if (h != b->handle && h != b->selector) return 0;
    return b;
}
static bool discardable(const struct w16_global_block *b) { return (b->flags & W16_GMEM_DISCARDABLE) != 0; }
static bool lock_counted(const struct w16_global_block *b) { return discardable(b) || (b->kind & W16_GBLOCK_DGROUP); }
static bool pinned(const struct w16_global_heap *g, const struct w16_global_block *b)
{
    uint32_t i = W16_SEL_INDEX(b->selector), n = g->sel->entries[i].run ? g->sel->entries[i].run : 1u;
    for (uint32_t t = 0; t < n; t++) if (g->sel->pins[i + t]) return true;
    return false;
}
static bool can_move(const struct w16_global_heap *g, const struct w16_global_block *b)
{
    return !b->lock_count && !b->page_lock && !pinned(g, b) && !(b->kind & W16_GBLOCK_ARENA);
}
static uint32_t round_size(uint32_t bytes) { return (bytes + W16_GLOBAL_GRANULE - 1u) & ~(W16_GLOBAL_GRANULE - 1u); }

uint32_t w16_global_init(struct w16_global_heap *g, struct w16_selector_manager *sel,
                         const struct w16_memory_ops *mem, void *mem_cookie)
{
    if (!g || !sel || !mem) return W16_ERROR_INVALID_PARAMETER;
    w16_zero(g, sizeof *g);
    g->sel = sel; g->mem = mem; g->mem_cookie = mem_cookie;
    return 0;
}

/* ---- memory ---- */
static uint32_t charge(struct w16_global_heap *g, uint32_t bytes)
{
    if (g->budget && bytes > g->budget - g->committed) {
        w16_global_compact(g, bytes);
        if (bytes > g->budget - g->committed) return W16_ERROR_NOT_ENOUGH_MEMORY;
    }
    return 0;
}
static void account(struct w16_global_heap *g, uint32_t bytes, bool add)
{
    if (add) { g->committed += bytes; if (g->committed > g->peak) g->peak = g->committed; }
    else g->committed -= bytes;
}
static uint32_t pages_commit(struct w16_global_heap *g, uint32_t bytes, uint32_t *base)
{
    uint32_t e = charge(g, w16_pages(bytes));
    if (e) return e;
    e = g->mem->commit(g->mem_cookie, w16_pages(bytes), base);
    if (!e) account(g, w16_pages(bytes), true);
    return e;
}
static void pages_release(struct w16_global_heap *g, uint32_t base, uint32_t bytes)
{
    if (!bytes) return;
    g->mem->release(g->mem_cookie, base, w16_pages(bytes));
    account(g, w16_pages(bytes), false);
}
/* Arena pages are shared by neighbouring paragraph blocks: reference counts. */
static uint32_t arena_pages(struct w16_global_heap *g, uint32_t base, uint32_t bytes, bool take)
{
    uint32_t first = (base - W16_ARENA_BASE) / W16_PAGE, last = (base + bytes - 1u - W16_ARENA_BASE) / W16_PAGE, p, e;
    if (!take) {
        for (p = first; p <= last; p++)
            if (!--g->arena_refs[p]) { g->mem->release(g->mem_cookie, W16_ARENA_BASE + p * W16_PAGE, W16_PAGE); account(g, W16_PAGE, false); }
        return 0;
    }
    for (p = first; p <= last; p++) {
        if (g->arena_refs[p]) continue;
        e = charge(g, W16_PAGE);
        if (!e) e = g->mem->commit_at(g->mem_cookie, W16_ARENA_BASE + p * W16_PAGE, W16_PAGE);
        if (e) {
            while (p-- > first) if (!g->arena_refs[p]) { g->mem->release(g->mem_cookie, W16_ARENA_BASE + p * W16_PAGE, W16_PAGE); account(g, W16_PAGE, false); }
            return e;
        }
        account(g, W16_PAGE, true);
    }
    for (p = first; p <= last; p++) g->arena_refs[p]++;
    return 0;
}
static bool para_used(const struct w16_global_heap *g, uint32_t p)
{
    p -= W16_ARENA_PARAGRAPH_FIRST;
    return (g->arena_used[p / 8] >> (p % 8)) & 1u;
}
static void para_mark(struct w16_global_heap *g, uint32_t first, uint32_t count, bool used)
{
    for (uint32_t p = first - W16_ARENA_PARAGRAPH_FIRST, n = 0; n < count; n++, p++) {
        if (used) g->arena_used[p / 8] |= (uint8_t)(1u << (p % 8));
        else g->arena_used[p / 8] &= (uint8_t)~(1u << (p % 8));
    }
}
static uint32_t para_fit(const struct w16_global_heap *g, uint32_t count)
{
    uint32_t run = 0;
    for (uint32_t p = W16_ARENA_PARAGRAPH_FIRST; p < W16_ARENA_PARAGRAPH_END; p++) {
        run = para_used(g, p) ? 0 : run + 1;
        if (run == count) return p + 1 - count;
    }
    return 0;
}

/* ---- blocks ---- */
static struct w16_global_block *slot(struct w16_global_heap *g)
{
    for (uint32_t i = 0; i < W16_GLOBAL_BLOCKS_MAX; i++) if (!(g->blocks[i].kind & W16_GBLOCK_LIVE)) return &g->blocks[i];
    return 0;
}
static void index_block(struct w16_global_heap *g, struct w16_global_block *b)
{
    g->by_index[W16_SEL_INDEX(b->selector)] = (uint16_t)(b - g->blocks + 1);
}
static uint32_t alloc_common(struct w16_global_heap *g, uint16_t flags, uint32_t bytes, uint16_t owner,
                             uint8_t kind, uint16_t *handle)
{
    struct w16_global_block *b;
    uint32_t base = 0, size, e;
    uint16_t sel;
    bool movable = (flags & W16_GMEM_MOVEABLE) != 0, code = (kind & W16_GBLOCK_CODE) != 0;
    if (!g || !handle) return W16_ERROR_INVALID_PARAMETER;
    *handle = 0;
    if (bytes > W16_GLOBAL_MAX_BYTES || (code && bytes > W16_TILE)) return W16_ERROR_NOT_ENOUGH_MEMORY;
    if (!bytes && !movable) return W16_ERROR_INVALID_PARAMETER;
    if (!(b = slot(g))) return W16_ERROR_NOT_ENOUGH_MEMORY;
    size = round_size(bytes);
    if (size && (e = pages_commit(g, size, &base))) return e;
    e = w16_sel_alloc(g->sel, base, size, code, !(kind & W16_GBLOCK_READONLY), owner, &sel);
    if (e) { pages_release(g, base, size); return e; }
    w16_zero(b, sizeof *b);
    b->base = base; b->bytes = size; b->selector = sel; b->owner = owner;
    b->flags = (uint16_t)(flags & (W16_GMEM_MOVEABLE | W16_GMEM_DDESHARE | W16_GMEM_NOTIFY |
                                  (movable ? W16_GMEM_DISCARDABLE : 0)));
    b->handle = movable ? W16_GLOBAL_HANDLE_OF(sel) : sel;
    b->kind = (uint8_t)(kind | W16_GBLOCK_LIVE | (size ? 0 : W16_GBLOCK_DISCARDED));
    index_block(g, b);
    g->lru[b - g->blocks] = ++g->stamp;
    g->live++;
    *handle = b->handle;
    return 0;
}
uint32_t w16_global_alloc(struct w16_global_heap *g, uint16_t flags, uint32_t bytes, uint16_t owner, uint16_t *handle)
{
    return alloc_common(g, flags, bytes, owner, 0, handle);
}
uint32_t w16_global_alloc_ex(struct w16_global_heap *g, uint16_t flags, uint32_t bytes, uint16_t owner,
                             uint8_t kind, uint16_t *handle)
{
    return alloc_common(g, flags, bytes, owner, (uint8_t)(kind & (W16_GBLOCK_CODE | W16_GBLOCK_DGROUP | W16_GBLOCK_READONLY)), handle);
}
uint32_t w16_global_alloc_code(struct w16_global_heap *g, uint16_t flags, uint32_t bytes, uint16_t owner, uint16_t *handle)
{
    return alloc_common(g, flags, bytes, owner, W16_GBLOCK_CODE, handle);
}

static void release_block(struct w16_global_heap *g, struct w16_global_block *b)
{
    /* Descriptors and aliases go first (P6), then the pages. */
    g->by_index[W16_SEL_INDEX(b->selector)] = 0;
    w16_sel_free(g->sel, b->selector);
    if (b->kind & W16_GBLOCK_ARENA) {
        para_mark(g, b->arena_paragraph, b->bytes / 16u, false);
        arena_pages(g, b->base, b->bytes, false);
    } else if (!(b->kind & W16_GBLOCK_DISCARDED)) pages_release(g, b->base, b->bytes);
    w16_zero(b, sizeof *b);
    g->live--;
}
uint32_t w16_global_free(struct w16_global_heap *g, uint16_t h)
{
    struct w16_global_block *b = lookup(g, h);
    if (!b || (b->kind & W16_GBLOCK_NOTIFYING)) return W16_ERROR_INVALID_HANDLE;
    if (b->page_lock) return W16_ERROR_BUSY;
    release_block(g, b);
    return 0;
}
uint32_t w16_global_free_owner(struct w16_global_heap *g, uint16_t owner)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < W16_GLOBAL_BLOCKS_MAX; i++)
        if ((g->blocks[i].kind & W16_GBLOCK_LIVE) && g->blocks[i].owner == owner) { g->blocks[i].page_lock = 0; release_block(g, &g->blocks[i]); n++; }
    return n;
}

uint32_t w16_global_lock(struct w16_global_heap *g, uint16_t h, uint32_t *farptr)
{
    struct w16_global_block *b = lookup(g, h);
    if (farptr) *farptr = 0;
    if (!b) return W16_ERROR_INVALID_HANDLE;
    if (b->kind & W16_GBLOCK_DISCARDED) return W16_ERROR_INVALID_HANDLE;
    if (lock_counted(b)) {
        if (b->lock_count == 0xffu) return W16_ERROR_BUSY;
        b->lock_count++;
    }
    g->lru[b - g->blocks] = ++g->stamp;
    if (farptr) *farptr = w16_far(b->selector, 0);
    return 0;
}
uint32_t w16_global_unlock(struct w16_global_heap *g, uint16_t h, bool *still_locked)
{
    struct w16_global_block *b = lookup(g, h);
    if (!b) return W16_ERROR_INVALID_HANDLE;
    if (lock_counted(b) && b->lock_count) b->lock_count--;
    if (still_locked) *still_locked = b->lock_count != 0;
    return 0;
}
uint32_t w16_global_fix(struct w16_global_heap *g, uint16_t h, bool fix)
{
    struct w16_global_block *b = lookup(g, h);
    if (!b) return W16_ERROR_INVALID_HANDLE;
    if (fix) { if (b->lock_count == 0xffu) return W16_ERROR_BUSY; b->lock_count++; }
    else if (b->lock_count) b->lock_count--;
    return 0;
}
uint32_t w16_global_page_lock(struct w16_global_heap *g, uint16_t h, bool lock, uint16_t *count)
{
    struct w16_global_block *b = lookup(g, h);
    if (!b) return W16_ERROR_INVALID_HANDLE;
    if (lock) { if (b->page_lock == 0xffu) return W16_ERROR_BUSY; b->page_lock++; }
    else if (b->page_lock) b->page_lock--;
    if (count) *count = b->page_lock;
    return 0;
}
uint32_t w16_global_size(const struct w16_global_heap *g, uint16_t h)
{
    const struct w16_global_block *b = lookup((struct w16_global_heap *)g, h);
    return b && !(b->kind & W16_GBLOCK_DISCARDED) ? b->bytes : 0;
}
uint16_t w16_global_flags(const struct w16_global_heap *g, uint16_t h)
{
    const struct w16_global_block *b = lookup((struct w16_global_heap *)g, h);
    if (!b) return 0;
    return (uint16_t)((b->flags & (W16_GMEM_DISCARDABLE | W16_GMEM_DDESHARE)) |
                      ((b->kind & W16_GBLOCK_DISCARDED) ? W16_GMEM_DISCARDED : 0) | b->lock_count);
}
uint32_t w16_global_handle(const struct w16_global_heap *g, uint16_t selector)
{
    const struct w16_global_block *b = w16_global_block_of((struct w16_global_heap *)g, selector);
    return b ? w16_far(b->selector, b->handle) : 0;
}
uint8_t *w16_global_pointer(struct w16_global_heap *g, uint16_t h, uint32_t *bytes)
{
    struct w16_global_block *b = lookup(g, h);
    if (!b || (b->kind & W16_GBLOCK_DISCARDED)) return 0;
    if (bytes) *bytes = b->bytes;
    return g->mem->pointer(g->mem_cookie, b->base, b->bytes);
}

static uint32_t discard(struct w16_global_heap *g, struct w16_global_block *b)
{
    if (b->kind & (W16_GBLOCK_DISCARDED | W16_GBLOCK_NOTIFYING)) return 0;
    if ((b->kind & W16_GBLOCK_BUSY) || !(b->flags & W16_GMEM_MOVEABLE) || !can_move(g, b)) return W16_ERROR_BUSY;
    if ((b->flags & W16_GMEM_NOTIFY) && g->notify) {
        /* GlobalNotify: the callback may reenter the heap; this block cannot
         * be freed or discarded again until it returns. */
        uint16_t handle = b->handle;
        b->kind |= W16_GBLOCK_NOTIFYING;
        bool allow = g->notify(g->notify_cookie, handle);
        b = lookup(g, handle);
        if (!b) return W16_ERROR_INVALID_HANDLE;
        b->kind &= (uint8_t)~W16_GBLOCK_NOTIFYING;
        if (!allow || !can_move(g, b)) return W16_ERROR_BUSY;
    }
    uint32_t e = w16_sel_invalidate(g->sel, b->selector);
    if (e) return e;
    pages_release(g, b->base, b->bytes);
    b->base = 0; b->bytes = 0;
    b->kind |= W16_GBLOCK_DISCARDED;
    return 0;
}
uint32_t w16_global_discard(struct w16_global_heap *g, uint16_t h)
{
    struct w16_global_block *b = lookup(g, h);
    if (!b) return W16_ERROR_INVALID_HANDLE;
    return discard(g, b);
}
/* Discards unlocked discardable blocks, least recently locked first, until
 * `wanted` bytes are available (all of them for 0xFFFFFFFF). Returns the
 * largest block GlobalAlloc can now satisfy. */
uint32_t w16_global_compact(struct w16_global_heap *g, uint32_t wanted)
{
    for (;;) {
        uint32_t avail = g->budget ? g->budget - g->committed : W16_GLOBAL_MAX_BYTES;
        if (avail > W16_GLOBAL_MAX_BYTES) avail = W16_GLOBAL_MAX_BYTES;
        if (wanted != 0xffffffffu && avail >= wanted) return avail;
        uint32_t best = UINT32_MAX;
        for (uint32_t i = 0; i < W16_GLOBAL_BLOCKS_MAX; i++) {
            const struct w16_global_block *b = &g->blocks[i];
            if (!(b->kind & W16_GBLOCK_LIVE) || (b->kind & (W16_GBLOCK_DISCARDED | W16_GBLOCK_NOTIFYING | W16_GBLOCK_BUSY)) ||
                !discardable(b) || !can_move(g, b)) continue;
            if (best == UINT32_MAX || g->lru[i] < g->lru[best]) best = i;
        }
        if (best == UINT32_MAX || discard(g, &g->blocks[best])) return avail;
    }
}

static uint32_t resize(struct w16_global_heap *g, uint16_t h, uint32_t bytes, uint16_t flags, uint16_t *result,
                       bool wine_move)
{
    struct w16_global_block *b = lookup(g, h);
    uint32_t size, e, base;
    uint16_t sel;
    if (result) *result = 0;
    if (!b || !result) return W16_ERROR_INVALID_HANDLE;
    if (flags & W16_GMEM_MODIFY) {
        if (b->flags & W16_GMEM_MOVEABLE) {
            b->flags = (uint16_t)((b->flags & ~W16_GMEM_DISCARDABLE) | (flags & W16_GMEM_DISCARDABLE));
            if (flags & W16_GMEM_DDESHARE) b->flags |= W16_GMEM_DDESHARE;
        }
        *result = b->handle;
        return 0;
    }
    if (!bytes) {
        if (!(flags & W16_GMEM_MOVEABLE) || !(b->flags & W16_GMEM_MOVEABLE)) return W16_ERROR_INVALID_PARAMETER;
        b->kind &= (uint8_t)~W16_GBLOCK_BUSY;    /* an explicit discard of this very block */
        e = discard(g, b);
        if (!e) *result = b->handle;
        return e;
    }
    if (bytes > W16_GLOBAL_MAX_BYTES || ((b->kind & W16_GBLOCK_CODE) && bytes > W16_TILE)) return W16_ERROR_NOT_ENOUGH_MEMORY;
    size = round_size(bytes);
    if (b->kind & W16_GBLOCK_ARENA) {
        /* In place only (INT 31h 0102h semantics). */
        uint32_t have = b->bytes / 16u, want = (size + 15u) / 16u, p;
        /* A DOS block keeps its selector (INT 31h 0102h names it by DX): no
         * growth that would need a new selector run. */
        if (!w16_sel_fits_in_place(g->sel, b->selector, want * 16u)) return W16_ERROR_NOT_ENOUGH_MEMORY;
        if (want > have)
            for (p = b->arena_paragraph + have; p < b->arena_paragraph + want; p++)
                if (p >= W16_ARENA_PARAGRAPH_END || para_used(g, p)) return W16_ERROR_NOT_ENOUGH_MEMORY;
        /* New page references first, old ones after: shared pages never drop to 0. */
        if ((e = arena_pages(g, b->base, want * 16u, true))) return e;
        e = w16_sel_rebase(g->sel, b->selector, b->base, want * 16u, &sel);
        if (e) { arena_pages(g, b->base, want * 16u, false); return e; }
        if (sel != b->selector) {                /* cannot happen after the check; never return a stale one */
            g->by_index[W16_SEL_INDEX(b->selector)] = 0; b->selector = b->handle = sel; index_block(g, b);
        }
        arena_pages(g, b->base, have * 16u, false);
        if (want > have) para_mark(g, b->arena_paragraph + have, want - have, true);
        else para_mark(g, b->arena_paragraph + want, have - want, false);
        b->bytes = want * 16u;
        *result = b->handle;
        return 0;
    }
    bool discarded = (b->kind & W16_GBLOCK_DISCARDED) != 0;
    if (!discarded && w16_pages(size) == w16_pages(b->bytes)) {
        base = b->base;              /* same pages: resize in place */
    } else {
        /* fx-inst-win16: in protected mode a block moves in linear memory
         * while its selector stays, so a GlobalLock count or a selector held
         * in a frame does not keep it in place: Wine 10.0 GlobalReAlloc16
         * reallocates in place only for a page lock (HeapReAlloc with
         * HEAP_REALLOC_IN_PLACE_ONLY). A fixed block still needs
         * GMEM_MOVEABLE to move (Windows 3.1 SDK, GlobalReAlloc), except for
         * a local heap's DS segment (wine_move: LOCAL_GrowHeap). */
        bool stuck = b->page_lock || (b->kind & W16_GBLOCK_ARENA);
        if (!discarded && (wine_move ? stuck :
                           (stuck || (!(b->flags & W16_GMEM_MOVEABLE) && !(flags & W16_GMEM_MOVEABLE))))) {
            if (size > w16_pages(b->bytes)) return W16_ERROR_NOT_ENOUGH_MEMORY;
        }
        if (!discarded && size <= w16_pages(b->bytes)) base = b->base;  /* shrink in place */
        else if ((e = pages_commit(g, size, &base))) return e;
    }
    uint16_t handle = b->handle;
    e = w16_sel_rebase(g->sel, b->selector, base, size, &sel);
    b = lookup(g, handle);
    if (e) { if (base != b->base || discarded) pages_release(g, base, size); return e; }
    if (base != b->base || discarded) {
        if (!discarded) {
            uint8_t *from = g->mem->pointer(g->mem_cookie, b->base, b->bytes), *to = g->mem->pointer(g->mem_cookie, base, size);
            if (from && to) w16_copy(to, from, size < b->bytes ? size : b->bytes);
            pages_release(g, b->base, b->bytes);
        }
    } else if (w16_pages(size) < w16_pages(b->bytes)) {
        g->mem->release(g->mem_cookie, b->base + w16_pages(size), w16_pages(b->bytes) - w16_pages(size));
        account(g, w16_pages(b->bytes) - w16_pages(size), false);
    }
    if ((flags & W16_GMEM_ZEROINIT) && size > b->bytes && !discarded) {
        uint8_t *p = g->mem->pointer(g->mem_cookie, base, size);
        if (p) w16_zero(p + b->bytes, size - b->bytes);
    }
    if (sel != b->selector) {
        g->by_index[W16_SEL_INDEX(b->selector)] = 0;
        b->selector = sel;
        b->handle = (b->flags & W16_GMEM_MOVEABLE) ? W16_GLOBAL_HANDLE_OF(sel) : sel;
        index_block(g, b);
    }
    b->base = base; b->bytes = size;
    b->kind &= (uint8_t)~W16_GBLOCK_DISCARDED;
    *result = b->handle;
    return 0;
}

/* The block being resized is marked busy for the whole operation, so the
 * compaction its own allocation may trigger never discards its contents. */
uint32_t w16_global_realloc(struct w16_global_heap *g, uint16_t h, uint32_t bytes, uint16_t flags, uint16_t *result)
{
    struct w16_global_block *b = lookup(g, h);
    if (!b) { if (result) *result = 0; return W16_ERROR_INVALID_HANDLE; }
    if (b->kind & W16_GBLOCK_BUSY) { if (result) *result = 0; return W16_ERROR_BUSY; }
    uint32_t index = (uint32_t)(b - g->blocks);
    b->kind |= W16_GBLOCK_BUSY;
    uint32_t e = resize(g, h, bytes, flags, result, false);
    g->blocks[index].kind &= (uint8_t)~W16_GBLOCK_BUSY;
    return e;
}
/* fx-inst-win16: a local heap's DS segment grows as Wine 10.0
 * krnl386.exe16/local.c LOCAL_GrowHeap does it (GlobalReAlloc16 of the
 * segment): the block may move while its selector is in a frame or locked;
 * only a page lock keeps it in place. The selector stays. */
uint32_t w16_global_grow_segment(struct w16_global_heap *g, uint16_t h, uint32_t bytes, uint16_t *result)
{
    struct w16_global_block *b = lookup(g, h);
    if (!b) { if (result) *result = 0; return W16_ERROR_INVALID_HANDLE; }
    if (b->kind & W16_GBLOCK_BUSY) { if (result) *result = 0; return W16_ERROR_BUSY; }
    uint32_t index = (uint32_t)(b - g->blocks);
    b->kind |= W16_GBLOCK_BUSY;
    uint32_t e = resize(g, h, bytes, 0, result, true);
    g->blocks[index].kind &= (uint8_t)~W16_GBLOCK_BUSY;
    return e;
}
uint32_t w16_global_dos_alloc(struct w16_global_heap *g, uint32_t bytes, uint16_t owner, uint32_t *dx_ax)
{
    struct w16_global_block *b;
    uint32_t count, p, base, e;
    uint16_t sel;
    if (!g || !dx_ax) return W16_ERROR_INVALID_PARAMETER;
    *dx_ax = 0;
    count = (bytes + 15u) / 16u;
    if (!count || count > W16_ARENA_PARAGRAPH_END - W16_ARENA_PARAGRAPH_FIRST) return W16_ERROR_NOT_ENOUGH_MEMORY;
    if (!(b = slot(g)) || !(p = para_fit(g, count))) return W16_ERROR_NOT_ENOUGH_MEMORY;
    base = p * 16u;
    if ((e = arena_pages(g, base, count * 16u, true))) return e;
    e = w16_sel_alloc(g->sel, base, count * 16u, false, true, owner, &sel);
    if (e) { arena_pages(g, base, count * 16u, false); return e; }
    uint8_t *mem = g->mem->pointer(g->mem_cookie, base, count * 16u);
    if (mem) w16_zero(mem, count * 16u);
    para_mark(g, p, count, true);
    w16_zero(b, sizeof *b);
    b->base = base; b->bytes = count * 16u; b->selector = sel; b->handle = sel; b->owner = owner;
    b->kind = W16_GBLOCK_LIVE | W16_GBLOCK_ARENA; b->arena_paragraph = p;
    index_block(g, b);
    g->live++;
    *dx_ax = w16_far((uint16_t)p, sel);
    return 0;
}
uint32_t w16_global_dos_free(struct w16_global_heap *g, uint16_t selector)
{
    struct w16_global_block *b = lookup(g, selector);
    if (!b || !(b->kind & W16_GBLOCK_ARENA)) return W16_ERROR_INVALID_HANDLE;
    release_block(g, b);
    return 0;
}
