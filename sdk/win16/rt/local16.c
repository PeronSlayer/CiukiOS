/* SPDX-License-Identifier: MIT
 * f5-19b (fx-bc-w16rt), lane heap-thunk: the local heap inside an automatic
 * data segment and the atom tables built on it.
 *
 * Observable layout (Windows 3.1 SDK LocalAlloc/LocalLock; Wine local.c as
 * reference behaviour, never copied): a fixed handle is the block's DGROUP
 * offset (0 mod 4); a movable handle is the DGROUP offset of a 4-byte entry
 * {WORD addr; BYTE flags; BYTE lock} in a handle table, 2 mod 4, so
 * *(WORD *)h is the block address as Windows programs expect. A handle table
 * is a fixed block {WORD count; entry[count]; WORD next}. LocalInit with
 * start 0 puts the heap at the end of the segment (P4) and writes
 * pLocalHeap (INSTANCEDATA 06h). Compaction moves unlocked movable blocks
 * down, then discards unlocked discardable ones, sending LN_MOVE,
 * LN_DISCARD and LN_OUTOFMEM to the LocalNotify procedure; the notification
 * may reenter the heap, so every pass restarts from the block table.
 * Atoms: InitAtomTable's bucket array {WORD size; WORD bucket[size]} at
 * INSTANCEDATA 08h; an atom entry {WORD next; WORD refs; BYTE len; name} is
 * a fixed block and the atom is C000h | (offset >> 2) (Wine atom.c). */
#include "rt16.h"

#define BLOCK_DATA 1u
#define BLOCK_TABLE 2u
static uint16_t round4(uint32_t n) { return (uint16_t)((n + 3u) & ~3u); }
static bool is_movable_handle(uint16_t h) { return (h & 3u) == 2u; }
static uint16_t entry_addr(const struct w16_local_heap *h, uint16_t off) { return w16_get16(h->segment + off); }
static void entry_set(struct w16_local_heap *h, uint16_t off, uint16_t addr, uint8_t flags, uint8_t lock)
{
    w16_put16(h->segment + off, addr); h->segment[off + 2] = flags; h->segment[off + 3] = lock;
}
static int find_block(const struct w16_local_heap *h, uint16_t offset)
{
    for (uint32_t i = 0; i < h->blocks_used; i++) if (h->blocks[i].offset == offset) return (int)i;
    return -1;
}
/* A movable handle must be a live entry inside a handle table. */
static bool valid_entry(const struct w16_local_heap *h, uint16_t handle)
{
    for (uint16_t t = h->tables; t; ) {
        uint16_t count = w16_get16(h->segment + t);
        if (handle >= t + 2u && handle < t + 2u + count * 4u && ((handle - t - 2u) & 3u) == 0)
            return h->segment[handle + 2] != W16_LHE_FREE;
        t = w16_get16(h->segment + t + 2u + count * 4u);
    }
    return false;
}

static void insert(struct w16_local_heap *h, uint16_t offset, uint16_t bytes, uint16_t handle, uint8_t flags, uint8_t used)
{
    uint32_t i = h->blocks_used;
    while (i > 0 && h->blocks[i - 1].offset > offset) { h->blocks[i] = h->blocks[i - 1]; i--; }
    h->blocks[i].offset = offset; h->blocks[i].bytes = bytes; h->blocks[i].handle = handle;
    h->blocks[i].flags = flags; h->blocks[i].used = used;
    h->blocks_used++;
}
static void remove_at(struct w16_local_heap *h, uint32_t i)
{
    for (; i + 1 < h->blocks_used; i++) h->blocks[i] = h->blocks[i + 1];
    h->blocks_used--;
}
/* First gap of `bytes` in [start, end); 0 when none. */
static uint16_t gap(const struct w16_local_heap *h, uint16_t bytes, uint16_t *largest)
{
    uint32_t cursor = round4(h->start), best = 0;
    uint16_t found = 0;
    for (uint32_t i = 0; i <= h->blocks_used; i++) {
        uint32_t limit = i < h->blocks_used ? h->blocks[i].offset : h->end;
        if (limit > cursor) {
            uint32_t span = limit - cursor;
            if (span > best) best = span;
            if (!found && span >= bytes) found = (uint16_t)cursor;
        }
        if (i < h->blocks_used) cursor = round4((uint32_t)h->blocks[i].offset + h->blocks[i].bytes);
    }
    if (largest) *largest = (uint16_t)(best > 0xffffu ? 0xffffu : best);
    return found;
}
static bool notify(struct w16_local_heap *h, unsigned message, uint16_t handle, uint16_t arg)
{
    if (!h->notify || h->in_notify) return message == W16_LN_DISCARD; /* default: discard allowed */
    h->in_notify++;
    bool r = h->notify(h->notify_cookie, message, handle, arg);
    h->in_notify--;
    return r;
}

uint32_t w16_local_init(struct w16_local_heap *h, uint8_t *segment, uint32_t segment_bytes, uint16_t selector,
                        uint16_t start, uint16_t end)
{
    if (!h || !segment || segment_bytes < W16_INSTANCEDATA_BYTES || segment_bytes > 65536u) return W16_ERROR_INVALID_PARAMETER;
    uint32_t s = start, e = end;
    if (!s) { if (e > segment_bytes) return W16_ERROR_INVALID_PARAMETER; s = segment_bytes - e; e = segment_bytes; }
    s = round4(s);
    if (s < W16_INSTANCEDATA_BYTES || e > segment_bytes || s + 16u > e) return W16_ERROR_INVALID_PARAMETER;
    uint16_t top = w16_get16(segment + W16_INSTANCEDATA_STACK_TOP), bottom = w16_get16(segment + W16_INSTANCEDATA_STACK_BOTTOM);
    if (bottom && top <= bottom && s <= bottom && e > top) return W16_ERROR_INVALID_PARAMETER; /* heap over the stack */
    w16_zero(h, sizeof *h);
    h->segment = segment; h->segment_bytes = segment_bytes; h->selector = selector;
    h->start = (uint16_t)s; h->end = (uint16_t)(e > 0xffffu ? 0xfffcu : e);
    h->stack_top = top; h->stack_bottom = bottom;
    w16_put16(segment + W16_INSTANCEDATA_LOCAL_HEAP, h->start);
    return 0;
}

/* Grows the heap with the segment when the heap ends at the segment end. */
static bool grow(struct w16_local_heap *h, uint32_t need)
{
    if (!h->grow || h->end < h->segment_bytes - 3u || h->segment_bytes >= 65536u) return false;
    uint32_t want = (h->segment_bytes + need + 0xffu) & ~0xffu;
    if (want > 65536u) want = 65536u;
    uint8_t *seg = 0;
    if (h->grow(h->grow_cookie, want, &seg) || !seg) return false;
    h->segment = seg; h->segment_bytes = want;
    h->end = (uint16_t)(want > 0xffffu ? 0xfffcu : want);
    return true;
}
static uint16_t place(struct w16_local_heap *h, uint16_t bytes, uint16_t flags)
{
    uint16_t at, largest;
    for (int pass = 0; pass < 4; pass++) {
        if ((at = gap(h, bytes, &largest))) return at;
        if (pass == 0 && !(flags & W16_LMEM_NOCOMPACT)) { w16_local_compact(h, bytes); continue; }
        if (pass <= 1 && grow(h, bytes)) continue;
        if (pass <= 2 && notify(h, W16_LN_OUTOFMEM, 0, bytes)) continue;
        break;
    }
    return 0;
}
static uint16_t new_table(struct w16_local_heap *h)
{
    uint16_t bytes = (uint16_t)(4u + W16_LOCAL_HANDLE_DELTA * 4u);
    if (h->blocks_used >= W16_LOCAL_BLOCKS_MAX) return 0;
    uint16_t at = place(h, bytes, W16_LMEM_NOCOMPACT);
    if (!at) return 0;
    w16_put16(h->segment + at, W16_LOCAL_HANDLE_DELTA);
    for (uint32_t i = 0; i < W16_LOCAL_HANDLE_DELTA; i++) entry_set(h, (uint16_t)(at + 2u + i * 4u), 0, W16_LHE_FREE, 0);
    w16_put16(h->segment + at + 2u + W16_LOCAL_HANDLE_DELTA * 4u, h->tables);
    insert(h, at, bytes, 0, 0, BLOCK_TABLE);
    h->tables = at;
    return at;
}
static uint16_t new_entry(struct w16_local_heap *h)
{
    for (int round = 0; round < 2; round++) {
        for (uint16_t t = h->tables; t; ) {
            uint16_t count = w16_get16(h->segment + t);
            for (uint16_t i = 0; i < count; i++) {
                uint16_t off = (uint16_t)(t + 2u + i * 4u);
                if (h->segment[off + 2] == W16_LHE_FREE) return off;
            }
            t = w16_get16(h->segment + t + 2u + count * 4u);
        }
        if (round == 0 && !new_table(h)) return 0;
    }
    return 0;
}

uint16_t w16_local_alloc(struct w16_local_heap *h, uint16_t flags, uint32_t bytes)
{
    bool movable = (flags & W16_LMEM_MOVEABLE) != 0;
    uint16_t size, at, handle = 0;
    if (!h || bytes > 0xfff0u) return 0;
    if (!bytes && !movable) return 0;
    if (h->blocks_used >= W16_LOCAL_BLOCKS_MAX - 1u) return 0;
    if (movable) {
        if (!(handle = new_entry(h))) return 0;
        uint8_t eflags = (uint8_t)((flags & W16_LMEM_DISCARDABLE) >> 8);
        if (!bytes) { entry_set(h, handle, 0, (uint8_t)(eflags | W16_LHE_DISCARDED), 0); return handle; }
        entry_set(h, handle, 0, eflags, 0);  /* reserve before placing: compaction may run */
    }
    size = round4(bytes);
    at = place(h, size, flags);
    if (!at) { if (handle) entry_set(h, handle, 0, W16_LHE_FREE, 0); return 0; }
    if (flags & W16_LMEM_ZEROINIT) w16_zero(h->segment + at, size);
    insert(h, at, size, handle, (uint8_t)(movable ? W16_LMEM_MOVEABLE : 0), BLOCK_DATA);
    if (handle) { w16_put16(h->segment + handle, at); return handle; }
    return at;
}

/* Resolves a handle to its block index; -2 for a discarded movable handle. */
static int resolve(const struct w16_local_heap *h, uint16_t handle)
{
    if (!h || !handle) return -1;
    if (is_movable_handle(handle)) {
        if (!valid_entry(h, handle)) return -1;
        uint16_t addr = entry_addr(h, handle);
        if (!addr) return -2;
        int i = find_block(h, addr);
        return i >= 0 && h->blocks[i].handle == handle ? i : -1;
    }
    int i = find_block(h, handle);
    return i >= 0 && h->blocks[i].used == BLOCK_DATA && !h->blocks[i].handle ? i : -1;
}
uint16_t w16_local_free(struct w16_local_heap *h, uint16_t handle)
{
    int i = resolve(h, handle);
    if (i == -1) return handle;
    if (i >= 0) remove_at(h, (uint32_t)i);
    if (is_movable_handle(handle)) entry_set(h, handle, 0, W16_LHE_FREE, 0);
    return 0;
}
uint16_t w16_local_lock(struct w16_local_heap *h, uint16_t handle)
{
    int i = resolve(h, handle);
    if (i < 0) return 0;
    if (!is_movable_handle(handle)) return handle;
    if (h->segment[handle + 3] < 0xffu) h->segment[handle + 3]++;
    return h->blocks[i].offset;
}
bool w16_local_unlock(struct w16_local_heap *h, uint16_t handle)
{
    if (!h || !is_movable_handle(handle) || !valid_entry(h, handle)) return false;
    if (h->segment[handle + 3]) h->segment[handle + 3]--;
    return h->segment[handle + 3] != 0;
}
uint16_t w16_local_size(const struct w16_local_heap *h, uint16_t handle)
{
    int i = resolve(h, handle);
    return i >= 0 ? h->blocks[i].bytes : 0;
}
uint16_t w16_local_flags(const struct w16_local_heap *h, uint16_t handle)
{
    if (!h || !is_movable_handle(handle) || !valid_entry(h, handle)) return 0;
    uint8_t f = h->segment[handle + 2];
    return (uint16_t)(((f & W16_LHE_DISCARDABLE) << 8) | ((f & W16_LHE_DISCARDED) ? W16_LMEM_DISCARDED : 0) | h->segment[handle + 3]);
}
uint16_t w16_local_handle(const struct w16_local_heap *h, uint16_t address)
{
    int i = h ? find_block(h, address) : -1;
    if (i < 0 || h->blocks[i].used != BLOCK_DATA) return 0;
    return h->blocks[i].handle ? h->blocks[i].handle : address;
}
uint16_t w16_local_count_free(const struct w16_local_heap *h)
{
    uint32_t cursor = round4(h->start), total = 0;
    for (uint32_t i = 0; i <= h->blocks_used; i++) {
        uint32_t limit = i < h->blocks_used ? h->blocks[i].offset : h->end;
        if (limit > cursor) total += limit - cursor;
        if (i < h->blocks_used) cursor = round4((uint32_t)h->blocks[i].offset + h->blocks[i].bytes);
    }
    return (uint16_t)(total > 0xffffu ? 0xffffu : total);
}
uint32_t w16_local_set_notify(struct w16_local_heap *h, uint32_t proc)
{
    uint32_t old = h->notify_proc;
    h->notify_proc = proc;
    return old;
}

static bool movable_unlocked(const struct w16_local_heap *h, const struct w16_local_block *b)
{
    return b->used == BLOCK_DATA && b->handle && !h->segment[b->handle + 3];
}
/* One compaction pass: moves the first movable unlocked block that has a
 * gap below it; returns true when it moved something. */
static bool slide_once(struct w16_local_heap *h)
{
    uint32_t cursor = round4(h->start);
    for (uint32_t i = 0; i < h->blocks_used; i++) {
        struct w16_local_block *b = &h->blocks[i];
        if (b->offset > cursor && movable_unlocked(h, b)) {
            uint16_t old = b->offset, handle = b->handle;
            w16_copy(h->segment + cursor, h->segment + old, b->bytes);
            b->offset = (uint16_t)cursor;
            w16_put16(h->segment + handle, b->offset);
            h->moves++;
            notify(h, W16_LN_MOVE, handle, old);
            return true;
        }
        cursor = round4((uint32_t)b->offset + b->bytes);
    }
    return false;
}
static bool discard_once(struct w16_local_heap *h)
{
    for (uint32_t i = 0; i < h->blocks_used; i++) {
        struct w16_local_block *b = &h->blocks[i];
        if (!movable_unlocked(h, b) || !(h->segment[b->handle + 2] & W16_LHE_DISCARDABLE)) continue;
        uint16_t handle = b->handle;
        if (!notify(h, W16_LN_DISCARD, handle, 0)) continue;
        int j = resolve(h, handle);            /* the callback may have changed the heap */
        if (j < 0 || h->segment[handle + 3]) return true;
        remove_at(h, (uint32_t)j);
        h->segment[handle + 2] |= W16_LHE_DISCARDED;
        w16_put16(h->segment + handle, 0);
        h->discards++;
        return true;
    }
    return false;
}
uint16_t w16_local_compact(struct w16_local_heap *h, uint32_t wanted)
{
    uint16_t largest = 0;
    for (uint32_t guard = 0; guard < 4u * W16_LOCAL_BLOCKS_MAX; guard++) {
        gap(h, 0xffffu, &largest);
        if (wanted && wanted != 0xffffffffu && largest >= wanted) break;
        if (slide_once(h)) continue;
        if (wanted && discard_once(h)) continue;
        break;
    }
    gap(h, 0xffffu, &largest);
    return largest;
}

uint16_t w16_local_realloc(struct w16_local_heap *h, uint16_t handle, uint32_t bytes, uint16_t flags)
{
    if (!h || bytes > 0xfff0u) return 0;
    bool movable = is_movable_handle(handle);
    if (flags & W16_LMEM_MODIFY) {
        if (!movable || !valid_entry(h, handle)) return 0;
        h->segment[handle + 2] = (uint8_t)((h->segment[handle + 2] & ~W16_LHE_DISCARDABLE) | ((flags & W16_LMEM_DISCARDABLE) >> 8));
        return handle;
    }
    int i = resolve(h, handle);
    if (i == -1) return 0;
    if (!bytes) {
        if (!movable || i < 0) return i == -2 ? handle : 0;
        if (h->segment[handle + 3] || !(flags & W16_LMEM_MOVEABLE)) return 0;
        remove_at(h, (uint32_t)i);
        h->segment[handle + 2] |= W16_LHE_DISCARDED; w16_put16(h->segment + handle, 0);
        return handle;
    }
    uint16_t size = round4(bytes);
    if (i == -2) {                           /* refill a discarded handle */
        uint16_t at = place(h, size, flags);
        if (!at) return 0;
        insert(h, at, size, handle, W16_LMEM_MOVEABLE, BLOCK_DATA);
        w16_put16(h->segment + handle, at); h->segment[handle + 2] &= (uint8_t)~W16_LHE_DISCARDED;
        if (flags & W16_LMEM_ZEROINIT) w16_zero(h->segment + at, size);
        return handle;
    }
    struct w16_local_block *b = &h->blocks[i];
    uint32_t limit = (uint32_t)i + 1 < h->blocks_used ? h->blocks[i + 1].offset : h->end;
    if ((uint32_t)b->offset + size <= limit) {   /* in place */
        if (size > b->bytes && (flags & W16_LMEM_ZEROINIT)) w16_zero(h->segment + b->offset + b->bytes, size - b->bytes);
        b->bytes = size;
        return handle;
    }
    bool may_move = movable ? !h->segment[handle + 3] : (flags & W16_LMEM_MOVEABLE) != 0;
    if (!may_move) return 0;
    uint16_t old = b->offset, old_bytes = b->bytes;
    b->used = 0;                              /* keep it out of compaction while placing */
    uint16_t at = place(h, size, flags | W16_LMEM_NOCOMPACT);
    i = find_block(h, old);
    if (!at) { h->blocks[i].used = BLOCK_DATA; return 0; }
    w16_copy(h->segment + at, h->segment + old, old_bytes);
    if (flags & W16_LMEM_ZEROINIT) w16_zero(h->segment + at + old_bytes, size - old_bytes);
    remove_at(h, (uint32_t)i);
    insert(h, at, size, movable ? handle : 0, (uint8_t)(movable ? W16_LMEM_MOVEABLE : 0), BLOCK_DATA);
    if (movable) { w16_put16(h->segment + handle, at); return handle; }
    return at;
}

bool w16_local_check(const struct w16_local_heap *h)
{
    uint32_t end = h->start;
    for (uint32_t i = 0; i < h->blocks_used; i++) {
        const struct w16_local_block *b = &h->blocks[i];
        if (b->offset < end || (b->offset & 3u) || (uint32_t)b->offset + b->bytes > h->end || !b->used) return false;
        if (b->handle && (!is_movable_handle(b->handle) || entry_addr(h, b->handle) != b->offset)) return false;
        end = (uint32_t)b->offset + b->bytes;
    }
    for (uint16_t t = h->tables; t; ) {
        uint16_t count = w16_get16(h->segment + t);
        for (uint16_t k = 0; k < count; k++) {
            uint16_t off = (uint16_t)(t + 2u + k * 4u), addr = entry_addr(h, off);
            if (h->segment[off + 2] == W16_LHE_FREE || !addr) continue;
            int j = find_block(h, addr);
            if (j < 0 || h->blocks[j].handle != off) return false;
        }
        t = w16_get16(h->segment + t + 2u + count * 4u);
    }
    return true;
}

/* ---- atoms ---- */
#define ATOM_OF(off) ((uint16_t)(W16_ATOM_FIRST | ((off) >> 2)))
#define OFF_OF(atom) ((uint16_t)(((atom) & W16_ATOM_MAX) << 2))
static uint32_t name_length(const char *s) { uint32_t n = 0; while (s[n]) n++; return n; }
static bool integer_atom(const char *name, uint16_t *value)
{
    uint32_t v = 0, i = 1;
    if (name[0] != '#') return false;
    if (!name[1]) return false;
    for (; name[i]; i++) {
        if (name[i] < '0' || name[i] > '9') return false;
        v = v * 10u + (uint32_t)(name[i] - '0');
        if (v > 0xffffu) return false;
    }
    *value = (uint16_t)v;
    return true;
}
static uint16_t table_of(const struct w16_local_heap *h) { return w16_get16(h->segment + W16_INSTANCEDATA_ATOM_TABLE); }
static uint16_t bucket(const struct w16_local_heap *h, uint16_t table, const char *name, uint32_t len)
{
    uint32_t sum = len;
    for (uint32_t i = 0; i < len; i++) sum = sum * 31u + (uint8_t)w16_upper(name[i]);
    return (uint16_t)(table + 2u + (sum % w16_get16(h->segment + table)) * 2u);
}
static bool same(const struct w16_local_heap *h, uint16_t entry, const char *name, uint32_t len)
{
    if (h->segment[entry + 4] != len) return false;
    for (uint32_t i = 0; i < len; i++) if (w16_upper((char)h->segment[entry + 5 + i]) != w16_upper(name[i])) return false;
    return true;
}
uint32_t w16_atom_init(struct w16_local_heap *h, uint16_t buckets)
{
    if (!h) return W16_ERROR_INVALID_PARAMETER;
    if (table_of(h)) return 0;
    if (!buckets) buckets = W16_ATOM_TABLE_DEFAULT;
    uint16_t t = w16_local_alloc(h, W16_LMEM_FIXED | W16_LMEM_ZEROINIT, 2u + buckets * 2u);
    if (!t) return W16_ERROR_NOT_ENOUGH_MEMORY;
    w16_put16(h->segment + t, buckets);
    w16_put16(h->segment + W16_INSTANCEDATA_ATOM_TABLE, t);
    return 0;
}
uint16_t w16_atom_find(const struct w16_local_heap *h, const char *name)
{
    uint16_t v, table;
    uint32_t len = name ? name_length(name) : 0;
    if (!len) return 0;
    if (integer_atom(name, &v)) return v && v < W16_ATOM_FIRST ? v : 0;
    if (len > W16_ATOM_NAME_MAX || !(table = table_of(h))) return 0;
    for (uint16_t e = w16_get16(h->segment + bucket(h, table, name, len)); e; e = w16_get16(h->segment + e))
        if (same(h, e, name, len)) return ATOM_OF(e);
    return 0;
}
uint16_t w16_atom_add(struct w16_local_heap *h, const char *name)
{
    uint16_t v, table, e;
    uint32_t len = name ? name_length(name) : 0;
    if (!len) return 0;
    if (integer_atom(name, &v)) return v && v < W16_ATOM_FIRST ? v : 0;
    if (len > W16_ATOM_NAME_MAX) return 0;
    if (w16_atom_init(h, 0) || !(table = table_of(h))) return 0;
    uint16_t slot = bucket(h, table, name, len);
    for (e = w16_get16(h->segment + slot); e; e = w16_get16(h->segment + e)) {
        if (same(h, e, name, len)) {
            uint16_t refs = w16_get16(h->segment + e + 2);
            if (refs < 0xffffu) w16_put16(h->segment + e + 2, (uint16_t)(refs + 1u));
            return ATOM_OF(e);
        }
    }
    e = w16_local_alloc(h, W16_LMEM_FIXED, 5u + len + 1u);
    if (!e) return 0;
    table = table_of(h); slot = bucket(h, table, name, len);   /* the heap may have grown */
    w16_put16(h->segment + e, w16_get16(h->segment + slot));
    w16_put16(h->segment + e + 2, 1);
    h->segment[e + 4] = (uint8_t)len;
    for (uint32_t i = 0; i < len; i++) h->segment[e + 5 + i] = (uint8_t)name[i];
    h->segment[e + 5 + len] = 0;
    w16_put16(h->segment + slot, e);
    return ATOM_OF(e);
}
static bool atom_entry(const struct w16_local_heap *h, uint16_t atom, uint16_t *entry)
{
    uint16_t table = table_of(h), off = OFF_OF(atom);
    if (atom < W16_ATOM_FIRST || !table) return false;
    int i = find_block(h, off);
    if (i < 0 || h->blocks[i].used != BLOCK_DATA || h->blocks[i].handle || off == table) return false;
    uint32_t len = h->segment[off + 4];
    if (!len || h->blocks[i].bytes < 5u + len) return false;
    /* It must be linked in its bucket: a stale atom names nothing. */
    for (uint16_t e = w16_get16(h->segment + bucket(h, table, (const char *)h->segment + off + 5, len)); e; e = w16_get16(h->segment + e))
        if (e == off) { *entry = off; return true; }
    return false;
}
uint16_t w16_atom_delete(struct w16_local_heap *h, uint16_t atom)
{
    uint16_t e;
    if (atom && atom < W16_ATOM_FIRST) return 0;
    if (!atom_entry(h, atom, &e)) return atom;
    uint16_t refs = w16_get16(h->segment + e + 2);
    if (--refs) { w16_put16(h->segment + e + 2, refs); return 0; }
    uint16_t slot = bucket(h, table_of(h), (const char *)h->segment + e + 5, h->segment[e + 4]);
    for (uint16_t prev = slot, cur = w16_get16(h->segment + slot); cur; prev = cur, cur = w16_get16(h->segment + cur)) {
        if (cur == e) { w16_put16(h->segment + prev, w16_get16(h->segment + cur)); break; }
    }
    w16_local_free(h, e);
    return 0;
}
uint32_t w16_atom_name(const struct w16_local_heap *h, uint16_t atom, char *buffer, uint32_t bytes)
{
    uint16_t e;
    uint32_t n = 0;
    if (!buffer || !bytes || !atom) return 0;
    if (atom < W16_ATOM_FIRST) {
        char digits[6]; uint32_t d = 0;
        for (uint32_t v = atom; v; v /= 10u) digits[d++] = (char)('0' + v % 10u);
        if (bytes < 2) { buffer[0] = 0; return 0; }
        buffer[n++] = '#';
        while (d && n + 1 < bytes) buffer[n++] = digits[--d];
        buffer[n] = 0;
        return n;
    }
    if (!atom_entry(h, atom, &e)) { buffer[0] = 0; return 0; }
    uint32_t len = h->segment[e + 4];
    for (; n < len && n + 1 < bytes; n++) buffer[n] = (char)h->segment[e + 5 + n];
    buffer[n] = 0;
    return n;
}
