/* SPDX-License-Identifier: MIT
 * f5-19b (fx-bc-w16rt), lane sel: the Win16 host's selector manager.
 *
 * One LDT per host (P1); entries 0-15 kept free for INT 31h 000Dh; huge
 * blocks are runs of selectors 8 apart (__AHINCR) whose tile i covers the
 * remaining size bytes - i*64 KiB (Windows 3.1 SDK, "Huge memory"; Wine
 * selector.c SELECTOR_SetEntries as reference behaviour); aliases are
 * invalidated before their backing is released, and an index referenced by
 * a saved frame or a callback level (a pin) is never handed back to the
 * kernel until the last reference goes (P6 "Selector discipline"). Every
 * descriptor goes through the backend, so the mock applies the kernel's own
 * validator (desc16.h) and the real backend issues W32_LDT. */
#include "mixed16.h"

/* fx-inst-win16: an LDT selector (TI=1) names its entry whatever its RPL.
 * A data load checks max(CPL, RPL) <= DPL (Intel SDM Vol. 3A 5.7), which
 * every RPL passes for DPL 3, and Windows moveable global handles are the
 * selector minus one (RPL 2; Wine 10.0 krnl386.exe16/global.c
 * GLOBAL_CreateBlock), so programs load handles into DS/ES. Descriptor
 * operations reach the LDT backend with the RPL 3 selector. */
static inline bool valid_index(const struct w16_selector_manager *m, uint16_t sel, uint32_t *i)
{
    if (!(sel & 4u)) return false;
    *i = W16_SEL_INDEX(sel);
    return *i < m->capacity && m->entries[*i].kind != W16_SEL_FREE;
}
static unsigned type_of(bool code, bool writable)
{
    return code ? W16_DESC_CODE_ER : writable ? W16_DESC_DATA_RW : W16_DESC_DATA_RO;
}
/* Writes one descriptor through the backend and mirrors it in the entry. */
static uint32_t put(struct w16_selector_manager *m, uint32_t i, uint32_t base, uint32_t bytes,
                    bool code, bool writable, bool present)
{
    uint32_t low, high, e;
    if (present && !bytes) present = false;
    w16_desc_build(present ? base : 0, present ? bytes : 1, type_of(code, writable), present, &low, &high);
    if (m->entries[i].flags & W16_SELF_USE32) high |= 0x400000u;
    e = m->ops->set(m->cookie, W16_SEL_OF(i), low, high);
    if (e) return e;
    struct w16_selector *s = &m->entries[i];
    s->base = present ? base : 0; s->bytes = present ? bytes : 0;
    s->flags = (uint8_t)((s->flags & ~(W16_SELF_CODE | W16_SELF_WRITABLE | W16_SELF_PRESENT)) |
                         (code ? W16_SELF_CODE : 0) | (writable && !code ? W16_SELF_WRITABLE : 0) |
                         (present ? W16_SELF_PRESENT : 0));
    m->generation++;
    return 0;
}
static uint32_t tiles_for(uint32_t bytes) { return bytes ? (bytes + W16_TILE - 1u) / W16_TILE : 1u; }

static uint32_t reserve(struct w16_selector_manager *m, uint32_t count, uint32_t *index)
{
    uint16_t first = 0;
    uint32_t e = m->ops->alloc(m->cookie, count, &first), i;
    if (e) return e;
    if ((first & 7u) != 7u || W16_SEL_INDEX(first) + count > m->capacity) {
        m->ops->release(m->cookie, first, count);
        return W16_ERROR_INVALID_PARAMETER;
    }
    *index = W16_SEL_INDEX(first);
    for (i = 0; i < count; i++) {
        if (m->entries[*index + i].kind != W16_SEL_FREE) { /* backend and mirror disagree */
            m->ops->release(m->cookie, first, count);
            return W16_ERROR_INVALID_PARAMETER;
        }
    }
    for (i = 0; i < count; i++) {
        w16_zero(&m->entries[*index + i], sizeof m->entries[0]);
        m->entries[*index + i].kind = W16_SEL_PLACEHOLDER;
    }
    m->used += count;
    if (m->used > m->peak) m->peak = m->used;
    m->generation++;
    return 0;
}
static void unreserve(struct w16_selector_manager *m, uint32_t index, uint32_t count)
{
    m->ops->release(m->cookie, W16_SEL_OF(index), count);
    for (uint32_t i = 0; i < count; i++) { w16_zero(&m->entries[index + i], sizeof m->entries[0]); m->pins[index + i] = 0; }
    m->used -= count;
    m->generation++;
}

uint32_t w16_sel_init(struct w16_selector_manager *m, const struct w16_ldt_ops *ops, void *cookie,
                      uint32_t capacity, uint32_t window_low, uint32_t window_high)
{
    uint32_t e, index;
    if (!m || !ops || capacity < W32_LDT_CAPACITY_MIN || capacity > W32_LDT_CAPACITY_MAX ||
        window_low >= window_high) return W16_ERROR_INVALID_PARAMETER;
    w16_zero(m, sizeof *m);
    m->ops = ops; m->cookie = cookie; m->capacity = capacity;
    m->window_low = window_low; m->window_high = window_high;
    e = ops->create(cookie, capacity);
    if (e) return e;
    e = reserve(m, W16_LDT_RESERVED, &index);
    if (e) return e;
    if (index != 0) { unreserve(m, index, W16_LDT_RESERVED); return W16_ERROR_INVALID_PARAMETER; }
    for (uint32_t i = 0; i < W16_LDT_RESERVED; i++) m->entries[i].kind = W16_SEL_RESERVED_ENTRY;
    return 0;
}

const struct w16_selector *w16_sel_entry(const struct w16_selector_manager *m, uint16_t sel)
{
    uint32_t i;
    return valid_index(m, sel, &i) ? &m->entries[i] : 0;
}
uint32_t w16_sel_descriptor(const struct w16_selector_manager *m, uint16_t sel, uint32_t *low, uint32_t *high)
{
    uint32_t i;
    if (!valid_index(m, sel, &i)) return W16_ERROR_INVALID_HANDLE;
    return m->ops->get(m->cookie, W16_SEL_OF(i), low, high);
}

/* Fills tiles [index, index + count) for a block at base. */
static uint32_t fill(struct w16_selector_manager *m, uint32_t index, uint32_t count, uint32_t base,
                     uint32_t bytes, bool code, bool writable)
{
    for (uint32_t t = 0; t < count; t++) {
        uint32_t rem = bytes > t * W16_TILE ? bytes - t * W16_TILE : 0;
        uint32_t e = put(m, index + t, base + t * W16_TILE, rem, code, writable, bytes != 0);
        if (e) return e;
        m->entries[index + t].run = t ? 0 : (uint16_t)count;
        m->entries[index + t].flags = (uint8_t)((m->entries[index + t].flags & ~(W16_SELF_HUGE_HEAD | W16_SELF_HUGE_TILE)) |
            (count > 1 ? (t ? W16_SELF_HUGE_TILE : W16_SELF_HUGE_HEAD) : 0));
    }
    return 0;
}

uint32_t w16_sel_alloc(struct w16_selector_manager *m, uint32_t base, uint32_t bytes, bool code,
                       bool writable, uint16_t owner, uint16_t *selector)
{
    uint32_t count, index, e;
    if (!m || !selector || bytes > W16_HUGE_MAX) return W16_ERROR_INVALID_PARAMETER;
    if (code && bytes > W16_TILE) return W16_ERROR_INVALID_PARAMETER; /* code segments are one tile */
    count = tiles_for(bytes);
    e = reserve(m, count, &index);
    if (e) return e;
    e = fill(m, index, count, base, bytes, code, writable);
    if (e) { unreserve(m, index, count); return e; }
    for (uint32_t t = 0; t < count; t++) {
        m->entries[index + t].kind = bytes ? (code ? W16_SEL_CODE : W16_SEL_DATA) : W16_SEL_PLACEHOLDER;
        m->entries[index + t].owner = owner;
    }
    *selector = W16_SEL_OF(index);
    return 0;
}

uint32_t w16_sel_alloc_array(struct w16_selector_manager *m, uint32_t count, uint16_t owner, uint16_t *selector)
{
    uint32_t index, e;
    if (!m || !selector || !count || count > W16_SELECTOR_RUN_MAX) return W16_ERROR_INVALID_PARAMETER;
    e = reserve(m, count, &index);
    if (e) return e;
    for (uint32_t t = 0; t < count; t++) {
        e = put(m, index + t, 0, 0, false, true, false);
        if (e) { unreserve(m, index, count); return e; }
        m->entries[index + t].owner = owner;
        m->entries[index + t].run = t ? 0 : (uint16_t)count;
        if (count > 1) m->entries[index + t].flags |= t ? W16_SELF_HUGE_TILE : W16_SELF_HUGE_HEAD;
    }
    *selector = W16_SEL_OF(index);
    return 0;
}

static uint32_t head_of(const struct w16_selector_manager *m, uint32_t i)
{
    while (i > 0 && (m->entries[i].flags & W16_SELF_HUGE_TILE)) i--;
    return i;
}
static uint32_t run_of(const struct w16_selector_manager *m, uint32_t head)
{
    return m->entries[head].run ? m->entries[head].run : 1u;
}
static bool run_pinned(const struct w16_selector_manager *m, uint32_t head)
{
    for (uint32_t t = 0, n = run_of(m, head); t < n; t++) if (m->pins[head + t]) return true;
    return false;
}
/* The entry of [index, index + count) that j's alias chain reaches (an
 * alias of an alias of a tile, at any depth), or UINT32_MAX. */
static uint32_t chain_target(const struct w16_selector_manager *m, uint32_t j, uint32_t index, uint32_t count)
{
    for (uint32_t steps = 0; steps < m->capacity && m->entries[j].alias_of; steps++) {
        j = W16_SEL_INDEX(m->entries[j].alias_of);
        if (j >= m->capacity || m->entries[j].kind == W16_SEL_FREE) return UINT32_MAX;
        if (j >= index && j < index + count) return j;
    }
    return UINT32_MAX;
}
/* The alias family of [index, index + count): for every selector outside
 * the run whose alias chain reaches it, the tile it reaches (offset + 1;
 * 0 = not a member). Computed completely before any member changes: a
 * dropped intermediate alias breaks the chains above it (review 1442).
 * One table per process: the runtime mutates selectors only under the
 * group token, and nothing below re-enters family(). */
static uint16_t family_target[W32_LDT_CAPACITY_MAX]; /* run offset + 1, up to 256 */
static uint32_t family(const struct w16_selector_manager *m, uint32_t index, uint32_t count)
{
    uint32_t n = 0;
    w16_zero(family_target, sizeof family_target);
    for (uint32_t j = W16_LDT_RESERVED; j < m->capacity; j++) {
        if (m->entries[j].kind == W16_SEL_FREE || (j >= index && j < index + count)) continue;
        uint32_t t = chain_target(m, j, index, count);
        if (t != UINT32_MAX) { family_target[j] = (uint16_t)(t - index + 1u); n++; }
    }
    return n;
}
static inline bool member(uint32_t j) { return family_target[j] != 0; }
static inline uint32_t member_target(uint32_t index, uint32_t j) { return index + family_target[j] - 1u; }
/* Not present, keeping the descriptor's code/data type and rights so a
 * refill (discarded segment reload, realloc) rebuilds the same kind. */
static uint32_t hide(struct w16_selector_manager *m, uint32_t j)
{
    const struct w16_selector *s = &m->entries[j];
    return put(m, j, 0, 0, (s->flags & W16_SELF_CODE) != 0, (s->flags & W16_SELF_WRITABLE) != 0, false);
}
/* Every alias of [index, index + count), direct or transitive, becomes a
 * not-present placeholder; its index stays allocated to its owner (§7, P6). */
static void drop_aliases(struct w16_selector_manager *m, uint32_t index, uint32_t count)
{
    if (!family(m, index, count)) return;
    for (uint32_t j = W16_LDT_RESERVED; j < m->capacity; j++) {
        if (!member(j)) continue;
        hide(m, j);
        m->entries[j].kind = W16_SEL_PLACEHOLDER; m->entries[j].alias_of = 0;
    }
}
uint32_t w16_sel_free(struct w16_selector_manager *m, uint16_t sel)
{
    uint32_t i, n;
    if (!m || !valid_index(m, sel, &i)) return W16_ERROR_INVALID_HANDLE;
    if (m->entries[i].kind == W16_SEL_RESERVED_ENTRY || (m->entries[i].flags & W16_SELF_HUGE_TILE) ||
        (m->entries[i].flags & W16_SELF_DEFERRED_FREE)) return W16_ERROR_INVALID_HANDLE;
    n = run_of(m, i);
    drop_aliases(m, i, n);
    if (run_pinned(m, i)) {
        /* Not present now (a later RUN entry or resume sees a stale frame),
         * the indices released at the last unpin. */
        for (uint32_t t = 0; t < n; t++) hide(m, i + t);
        m->entries[i].flags |= W16_SELF_DEFERRED_FREE;
        return 0;
    }
    unreserve(m, i, n);
    return 0;
}

uint32_t w16_sel_copy(struct w16_selector_manager *m, uint16_t source, uint16_t *selector)
{
    uint32_t i, count, index, e, low, high;
    if (!m || !selector) return W16_ERROR_INVALID_PARAMETER;
    if (!source) return w16_sel_alloc_array(m, 1, 0, selector);
    if (!valid_index(m, source, &i) || m->entries[i].kind == W16_SEL_RESERVED_ENTRY) return W16_ERROR_INVALID_HANDLE;
    /* AllocSelector copies as many selectors as the source limit spans
     * (one per 64 KiB), within the source's run. */
    e = m->ops->get(m->cookie, W16_SEL_OF(i), &low, &high);
    if (e) return e;
    count = w16_desc_present(high) ? (w16_desc_limit_bytes(low, high) >> 16) + 1u : 1u;
    {
        uint32_t head = head_of(m, i), avail = head + run_of(m, head) - i;
        if (count > avail) count = avail;
    }
    e = reserve(m, count, &index);
    if (e) return e;
    for (uint32_t t = 0; t < count; t++) {
        const struct w16_selector *s = &m->entries[i + t];
        m->entries[index + t].flags |= s->flags & W16_SELF_USE32;
        e = put(m, index + t, s->base, s->bytes, (s->flags & W16_SELF_CODE) != 0,
                (s->flags & W16_SELF_WRITABLE) != 0, (s->flags & W16_SELF_PRESENT) != 0);
        if (e) { unreserve(m, index, count); return e; }
        m->entries[index + t].kind = (s->flags & W16_SELF_PRESENT) ? W16_SEL_ALIAS : W16_SEL_PLACEHOLDER;
        m->entries[index + t].alias_of = (s->flags & W16_SELF_PRESENT) ? W16_SEL_OF(i + t) : 0;
        m->entries[index + t].owner = s->owner;
        m->entries[index + t].run = t ? 0 : (uint16_t)count;
        if (count > 1) m->entries[index + t].flags |= t ? W16_SELF_HUGE_TILE : W16_SELF_HUGE_HEAD;
    }
    *selector = W16_SEL_OF(index);
    return 0;
}

uint32_t w16_sel_alias(struct w16_selector_manager *m, uint16_t source, bool code, uint16_t *selector)
{
    uint32_t i, index, e;
    if (!m || !selector) return W16_ERROR_INVALID_PARAMETER;
    if (!valid_index(m, source, &i) || !(m->entries[i].flags & W16_SELF_PRESENT)) return W16_ERROR_INVALID_HANDLE;
    const struct w16_selector *s = &m->entries[i];
    if (code && s->bytes > W16_TILE && !(s->flags & W16_SELF_USE32)) return W16_ERROR_INVALID_PARAMETER;
    e = reserve(m, 1, &index);
    if (e) return e;
    m->entries[index].flags |= s->flags & W16_SELF_USE32;
    e = put(m, index, s->base, s->bytes, code, !code, true);
    if (e) { unreserve(m, index, 1); return e; }
    m->entries[index].kind = W16_SEL_ALIAS;
    m->entries[index].alias_of = W16_SEL_OF(i);
    m->entries[index].owner = s->owner;
    *selector = W16_SEL_OF(index);
    return 0;
}

uint32_t w16_sel_presto(struct w16_selector_manager *m, uint16_t source, uint16_t destination)
{
    uint32_t i, d, e;
    if (!m || !valid_index(m, source, &i) || !valid_index(m, destination, &d) ||
        !(m->entries[i].flags & W16_SELF_PRESENT) || m->entries[d].kind == W16_SEL_RESERVED_ENTRY ||
        (m->entries[d].flags & (W16_SELF_HUGE_HEAD | W16_SELF_HUGE_TILE))) return W16_ERROR_INVALID_HANDLE;
    const struct w16_selector *s = &m->entries[i];
    bool code = !(s->flags & W16_SELF_CODE);   /* code <-> data */
    if (code && s->bytes > W16_TILE && !(s->flags & W16_SELF_USE32)) return W16_ERROR_INVALID_PARAMETER;
    uint8_t previous_width = m->entries[d].flags & W16_SELF_USE32;
    m->entries[d].flags = (m->entries[d].flags & ~W16_SELF_USE32) | (s->flags & W16_SELF_USE32);
    e = put(m, d, s->base, s->bytes, code, !code, true);
    if (e) m->entries[d].flags = (m->entries[d].flags & ~W16_SELF_USE32) | previous_width;
    if (e) return e;
    if (d != i) { m->entries[d].kind = W16_SEL_ALIAS; m->entries[d].alias_of = W16_SEL_OF(i); }
    return 0;
}

uint32_t w16_sel_get_base(const struct w16_selector_manager *m, uint16_t sel, uint32_t *base)
{
    uint32_t low, high, e = w16_sel_descriptor(m, sel, &low, &high);
    if (!e) *base = w16_desc_base(low, high);
    return e;
}
uint32_t w16_sel_get_limit(const struct w16_selector_manager *m, uint16_t sel, uint32_t *limit)
{
    uint32_t low, high, e = w16_sel_descriptor(m, sel, &low, &high);
    if (!e) *limit = w16_desc_limit_bytes(low, high);
    return e;
}
static uint32_t rewrite(struct w16_selector_manager *m, uint16_t sel, uint32_t base, uint32_t bytes)
{
    uint32_t i;
    if (!valid_index(m, sel, &i) || m->entries[i].kind == W16_SEL_RESERVED_ENTRY) return W16_ERROR_INVALID_HANDLE;
    const struct w16_selector *s = &m->entries[i];
    bool code = (s->flags & W16_SELF_CODE) != 0;
    uint32_t e = put(m, i, base, bytes, code, (s->flags & W16_SELF_WRITABLE) != 0, true);
    if (!e && m->entries[i].kind == W16_SEL_PLACEHOLDER) m->entries[i].kind = code ? W16_SEL_CODE : W16_SEL_DATA;
    return e;
}
uint32_t w16_sel_set_base(struct w16_selector_manager *m, uint16_t sel, uint32_t base)
{
    uint32_t low, high, e = w16_sel_descriptor(m, sel, &low, &high);
    if (e) return e;
    return rewrite(m, sel, base, w16_desc_present(high) ? w16_desc_limit_bytes(low, high) + 1u : 1u);
}
uint32_t w16_sel_set_limit(struct w16_selector_manager *m, uint16_t sel, uint32_t limit)
{
    uint32_t low, high, e = w16_sel_descriptor(m, sel, &low, &high);
    if (e) return e;
    if (limit == 0xffffffffu) return W16_ERROR_INVALID_PARAMETER;
    return rewrite(m, sel, w16_desc_base(low, high), limit + 1u);
}

/* SelectorAccessRights (KERNEL.196) and DPMI 0.9 function 0009h: the
 * access byte (type, S, DPL, P) in the low byte, the 386 nibble (AVL, L,
 * D/B, G) in bits 12-15. A set always yields P=1, DPL 3, S=1; the
 * validator refuses D/B=1 (50) and every other illegal form (87). */
uint32_t w16_sel_access_rights(struct w16_selector_manager *m, uint16_t sel, unsigned op,
                               uint16_t value, uint16_t *rights)
{
    uint32_t i = 0, low, high, e = w16_sel_descriptor(m, sel, &low, &high);
    if (e) return e;
    if (op == 0) {
        if (rights) *rights = (uint16_t)(((high >> 8) & 0xffu) | (((high >> 16) & 0xf0u) << 8));
        return 0;
    }
    if (op != 1) return W16_ERROR_INVALID_PARAMETER;
    valid_index(m, sel, &i);
    if (m->entries[i].kind == W16_SEL_RESERVED_ENTRY) return W16_ERROR_INVALID_HANDLE;
    high = (high & ~0x00f0ff00u) | ((uint32_t)((value & 0xffu) | 0xf0u) << 8) | ((uint32_t)((value >> 12) & 0xfu) << 20);
    e = m->ops->set(m->cookie, W16_SEL_OF(i), low, high);
    if (e) return e;
    struct w16_selector *s = &m->entries[i];
    uint32_t start, bytes;
    bool code = w16_desc_code(high);
    s->flags = (uint8_t)((s->flags & ~(W16_SELF_CODE | W16_SELF_WRITABLE | W16_SELF_PRESENT)) |
                         (code ? W16_SELF_CODE : 0) | (w16_desc_writable_data(high) ? W16_SELF_WRITABLE : 0) |
                         W16_SELF_PRESENT);
    s->flags = (s->flags & ~W16_SELF_USE32) | (w16_desc_big(high) ? W16_SELF_USE32 : 0);
    if (w16_desc_extent(low, high, &start, &bytes)) { s->base = w16_desc_base(low, high); s->bytes = w16_desc_limit_bytes(low, high) + 1u; }
    if (s->kind == W16_SEL_PLACEHOLDER) s->kind = code ? W16_SEL_CODE : W16_SEL_DATA;
    m->generation++;
    return 0;
}

/* Aliases follow their target tile after a move or resize, transitively. */
static void follow_aliases(struct w16_selector_manager *m, uint32_t index, uint32_t count)
{
    if (!family(m, index, count)) return;
    for (uint32_t j = W16_LDT_RESERVED; j < m->capacity; j++) {
        if (!member(j)) continue;
        struct w16_selector *s = &m->entries[j];
        uint32_t t = member_target(index, j);         /* fixed before any member changed */
        const struct w16_selector *target = &m->entries[t];
        bool code = (s->flags & W16_SELF_CODE) != 0;
        if (s->kind != W16_SEL_ALIAS) continue;
        if (!(target->flags & W16_SELF_PRESENT) || (code && target->bytes > W16_TILE && !(s->flags & W16_SELF_USE32)) ||
            put(m, j, target->base, target->bytes, code, (s->flags & W16_SELF_WRITABLE) != 0, true)) {
            hide(m, j);
            s->kind = W16_SEL_PLACEHOLDER; s->alias_of = 0;
        } else {
            /* Flattened to its tile: an alias of an alias maps the same bytes,
             * and a later free or move still finds it if an intermediate
             * alias was dropped here. */
            s->alias_of = W16_SEL_OF(t);
        }
    }
}
/* Would the backend's lowest-free-run rule hand out exactly [at, at + k)? */
static bool next_run_is(const struct w16_selector_manager *m, uint32_t at, uint32_t k)
{
    uint32_t run = 0;
    for (uint32_t i = 0; i < m->capacity; i++) {
        run = m->entries[i].kind == W16_SEL_FREE ? run + 1 : 0;
        if (run == k) return i + 1 - k == at;
    }
    return false;
}
bool w16_sel_fits_in_place(const struct w16_selector_manager *m, uint16_t head_sel, uint32_t bytes)
{
    uint32_t i;
    if (!m || !valid_index(m, head_sel, &i) || bytes > W16_HUGE_MAX) return false;
    uint32_t old = run_of(m, i), want = tiles_for(bytes);
    return want <= old || next_run_is(m, i + old, want - old);
}
uint32_t w16_sel_rebase(struct w16_selector_manager *m, uint16_t head_sel, uint32_t base, uint32_t bytes,
                        uint16_t *selector)
{
    uint32_t i, old, want, e, index;
    if (!m || !selector || bytes > W16_HUGE_MAX) return W16_ERROR_INVALID_PARAMETER;
    if (!valid_index(m, head_sel, &i) || (m->entries[i].flags & W16_SELF_HUGE_TILE) ||
        m->entries[i].kind == W16_SEL_RESERVED_ENTRY || m->entries[i].kind == W16_SEL_ALIAS) return W16_ERROR_INVALID_HANDLE;
    bool code = (m->entries[i].flags & W16_SELF_CODE) != 0;
    bool writable = (m->entries[i].flags & W16_SELF_WRITABLE) != 0; /* kept across discard (hide) */
    uint8_t kind = bytes ? (code ? W16_SEL_CODE : W16_SEL_DATA) : W16_SEL_PLACEHOLDER;
    uint16_t owner = m->entries[i].owner;
    uint8_t width = m->entries[i].flags & W16_SELF_USE32;                       /* f5-19e */
    if (code && bytes > W16_TILE && !width) return W16_ERROR_INVALID_PARAMETER;
    old = run_of(m, i); want = tiles_for(bytes);
    if (want < old && run_pinned(m, i)) {
        for (uint32_t t = want; t < old; t++) if (m->pins[i + t]) return W16_ERROR_BUSY;
    }
    uint32_t old_base = m->entries[i].base, old_bytes = m->entries[i].bytes;
    bool old_present = (m->entries[i].flags & W16_SELF_PRESENT) != 0;
    if (want <= old || next_run_is(m, i + old, want - old)) {
        if (want > old) {
            uint32_t extra;
            e = reserve(m, want - old, &extra);
            if (e) return e;
            if (extra != i + old) { unreserve(m, extra, want - old); return W16_ERROR_INVALID_PARAMETER; }
        }
        for (uint32_t t = old; t < want; t++) m->entries[i + t].flags |= width;   /* new tiles keep D/B */
        e = fill(m, i, want, base, bytes, code, writable);
        if (e) {
            /* A failed move or resize keeps the old live object (contract §7). */
            if (want > old) unreserve(m, i + old, want - old);
            fill(m, i, old, old_base, old_present ? old_bytes : 0, code, writable);
            return e;
        }
        for (uint32_t t = 0; t < want; t++) { m->entries[i + t].kind = kind; m->entries[i + t].owner = owner; }
        if (want < old) { drop_aliases(m, i + want, old - want); unreserve(m, i + want, old - want); }
        follow_aliases(m, i, want);
        *selector = W16_SEL_OF(i);
        return 0;
    }
    /* A new run: the block's selector changes (Wine SELECTOR_ReallocBlock does
     * the same when the following entries are taken). */
    if (run_pinned(m, i)) return W16_ERROR_BUSY;
    e = reserve(m, want, &index);
    if (e) return e;
    for (uint32_t t = 0; t < want; t++) m->entries[index + t].flags |= width;
    e = fill(m, index, want, base, bytes, code, writable);
    if (e) { unreserve(m, index, want); return e; }
    for (uint32_t t = 0; t < want; t++) { m->entries[index + t].kind = kind; m->entries[index + t].owner = owner; }
    for (uint32_t j = W16_LDT_RESERVED; j < m->capacity; j++) {
        struct w16_selector *s = &m->entries[j];
        uint32_t t;
        if (!s->alias_of) continue;
        t = W16_SEL_INDEX(s->alias_of);
        if (t >= i && t < i + old) s->alias_of = (t - i) < want ? W16_SEL_OF(index + (t - i)) : 0;
    }
    unreserve(m, i, old);
    follow_aliases(m, index, want);
    *selector = W16_SEL_OF(index);
    return 0;
}

uint32_t w16_sel_invalidate(struct w16_selector_manager *m, uint16_t head_sel)
{
    uint32_t i, n, e;
    if (!m || !valid_index(m, head_sel, &i) || (m->entries[i].flags & W16_SELF_HUGE_TILE)) return W16_ERROR_INVALID_HANDLE;
    n = run_of(m, i);
    family(m, i, n);                             /* before the tiles change */
    for (uint32_t t = 0; t < n; t++)
        if ((e = hide(m, i + t))) return e;
    for (uint32_t j = W16_LDT_RESERVED; j < m->capacity; j++)
        if (member(j) && m->entries[j].kind == W16_SEL_ALIAS) hide(m, j);
    return 0;
}

uint32_t w16_sel_pin(struct w16_selector_manager *m, uint16_t sel)
{
    uint32_t i;
    if (!m || !valid_index(m, sel, &i)) return W16_ERROR_INVALID_HANDLE;
    if (m->pins[i] == 0xffffu) return W16_ERROR_BUSY;
    if (!m->pins[i]++) { m->entries[i].flags |= W16_SELF_PINNED; m->pinned++; }
    return 0;
}
uint32_t w16_sel_unpin(struct w16_selector_manager *m, uint16_t sel)
{
    uint32_t i, head;
    if (!m || !valid_index(m, sel, &i) || !m->pins[i]) return W16_ERROR_INVALID_HANDLE;
    if (--m->pins[i]) return 0;
    m->entries[i].flags &= (uint8_t)~W16_SELF_PINNED; m->pinned--;
    head = head_of(m, i);
    if ((m->entries[head].flags & W16_SELF_DEFERRED_FREE) && !run_pinned(m, head))
        unreserve(m, head, run_of(m, head));
    return 0;
}

uint32_t w16_sel_specific(struct w16_selector_manager *m, uint16_t sel, bool allocate)
{
    uint32_t i = W16_SEL_INDEX(sel);
    if (!m || (sel & 7u) != 7u || i >= W16_LDT_RESERVED) return W16_ERROR_INVALID_PARAMETER;
    struct w16_selector *s = &m->entries[i];
    if (allocate) {
        if (s->kind != W16_SEL_RESERVED_ENTRY) return W16_ERROR_BUSY;
        uint32_t e = put(m, i, 0, 0, false, true, false);
        if (e) return e;
        s->kind = W16_SEL_PLACEHOLDER;
        return 0;
    }
    if (s->kind == W16_SEL_RESERVED_ENTRY || m->pins[i]) return W16_ERROR_INVALID_HANDLE;
    drop_aliases(m, i, 1);
    uint32_t e = put(m, i, 0, 0, false, true, false);
    if (e) return e;
    w16_zero(s, sizeof *s);
    s->kind = W16_SEL_RESERVED_ENTRY;
    return 0;
}

/* f5-19e: change D/B transactionally, retaining every other descriptor bit. */
uint32_t w16_sel_width(struct w16_selector_manager *m, uint16_t sel, bool big)
{
    sel = (uint16_t)(sel | 3u);
    uint32_t low, high, e = w16_sel_descriptor(m, sel, &low, &high);
    if (e) return e;
    if (m->entries[W16_SEL_INDEX(sel)].kind == W16_SEL_RESERVED_ENTRY) return W16_ERROR_INVALID_HANDLE;
    high = (high & ~0x400000u) | (big ? 0x400000u : 0);
    e = m->ops->set(m->cookie, sel, low, high);
    if (!e) {
        struct w16_selector *s = &m->entries[W16_SEL_INDEX(sel)];
        s->flags = (s->flags & ~W16_SELF_USE32) | (big ? W16_SELF_USE32 : 0);
        m->generation++;
    }
    return e;
}
uint32_t w16_sel_descriptor_set(struct w16_selector_manager *m,uint16_t sel,uint32_t low,uint32_t high)
{
    uint32_t i;
    if(!m || !valid_index(m,sel,&i) || m->entries[i].kind==W16_SEL_RESERVED_ENTRY)return 6;
    uint32_t error=m->ops->set(m->cookie,W16_SEL_OF(i),low,high);if(error)return error;
    struct w16_selector *s=&m->entries[i];
    s->base=w16_desc_base(low,high);s->bytes=w16_desc_present(high)?w16_desc_limit_bytes(low,high)+1u:0;
    s->flags=(s->flags&~(W16_SELF_CODE|W16_SELF_PRESENT|W16_SELF_WRITABLE|W16_SELF_USE32))|
        (w16_desc_code(high)?W16_SELF_CODE:0)|(w16_desc_present(high)?W16_SELF_PRESENT:0)|
        (w16_desc_writable_data(high)?W16_SELF_WRITABLE:0)|(w16_desc_big(high)?W16_SELF_USE32:0);
    s->kind=!w16_desc_present(high)?W16_SEL_PLACEHOLDER:w16_desc_code(high)?W16_SEL_CODE:W16_SEL_DATA;
    m->generation++;return 0;
}
uint32_t w16_linear32(const struct w16_selector_manager *m, struct w16_address32 a,
                      uint32_t bytes, bool write, uint32_t *linear)
{
    uint32_t low, high, e;
    if (!m || !linear || a.reserved) return W16_ERROR_INVALID_PARAMETER;
    e = w16_sel_descriptor(m, a.selector, &low, &high);
    if (e) return e;
    if (!w16_desc_present(high) || w16_desc_system(high) || w16_desc_long(high) ||
        w16_desc_dpl(high) != 3 || (write ? !w16_desc_writable_data(high) :
        (w16_desc_code(high) && !w16_desc_readable_code(high)))) return W16_ERROR_ACCESS_DENIED;
    uint32_t limit = w16_desc_limit_bytes(low, high), last = a.offset;
    if (bytes && bytes - 1 > UINT32_MAX - last) return W16_ERROR_INVALID_PARAMETER;
    if (bytes) last += bytes - 1;
    if (w16_desc_expand_down(high) ?
        (a.offset <= limit || (!w16_desc_big(high) && last > 0xffffu)) : last > limit)
        return W16_ERROR_INVALID_PARAMETER;
    uint32_t base = w16_desc_base(low, high);
    if (base > UINT32_MAX - last || base + a.offset < m->window_low ||
        base + last >= m->window_high) return W16_ERROR_INVALID_PARAMETER;
    *linear = base + a.offset;
    return 0;
}
