/* SPDX-License-Identifier: MIT
 * f5-19b (fx-bc-w16rt): host tests of the Win16 runtime's selector manager,
 * global and local heaps, atoms, stub tables, MakeProcInstance thunks and
 * the LDT/RUN backends, on the mock host and on the real backends driven
 * through a fake CIUKI_SYS_W32 gate. Expected values come from Intel SDM
 * Vol. 3A 3.4.5 (descriptor encoding), the Win16 contract's P1/P3/P4/P6
 * tables, Microsoft Q61285 (protected-mode lock counts) and the Windows 3.1
 * SDK semantics, never from the implementation. Optional argv[1]: a
 * directory of NE images loaded and released with leak checks. */
#include "../../../sdk/win16/rt/rt16.h"
#include <dirent.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "rt16 test line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define EQ(a, b) do { checks++; unsigned long long _a = (unsigned long long)(a), _b = (unsigned long long)(b); \
    if (_a != _b) { fprintf(stderr, "rt16 test line %d: %s == %s (%llx != %llx)\n", __LINE__, #a, #b, _a, _b); exit(1); } } while (0)

static void *host_alloc(uint32_t n) { return calloc(1, n); }
static void host_free(void *p) { free(p); }
static uint8_t *space;

struct world {
    struct w16_mock mock;
    struct w16_selector_manager sel;
    struct w16_global_heap heap;
};
static struct world *W;

/* ---- the real backends over a fake gate that checks each record as
 * records.c does and forwards to the mock (the kernel's rules) ---- */
static unsigned gate_calls;
static uint32_t fake_gate(uint32_t number, uintptr_t a, uint32_t b, uint32_t c)
{
    CHECK(number == W16_SYS_W32 && c == 0);
    gate_calls++;
    const struct ciuki_w32_header *h = (const void *)a;
    CHECK(h->version == 1 && h->size == b && h->reserved == 0);
    if (h->operation == W32_LDT) {
        struct ciuki_w32_ldt_args *r = (void *)a;
        CHECK(b == 40 && r->error == 0);
        switch (r->action) {
        case W32_LDT_CREATE: CHECK(!r->selector && !r->low && !r->high); r->error = w16_ldt_mock_ops.create(&W->mock, r->count); break;
        case W32_LDT_ALLOC: { CHECK(!r->selector && !r->low && !r->high); uint16_t s = 0; r->error = w16_ldt_mock_ops.alloc(&W->mock, r->count, &s); r->selector = s; break; }
        case W32_LDT_FREE: CHECK(!r->low && !r->high); r->error = w16_ldt_mock_ops.release(&W->mock, (uint16_t)r->selector, r->count); break;
        case W32_LDT_SET: CHECK(!r->count); r->error = w16_ldt_mock_ops.set(&W->mock, (uint16_t)r->selector, r->low, r->high); break;
        case W32_LDT_GET: CHECK(!r->count && !r->low && !r->high); r->error = w16_ldt_mock_ops.get(&W->mock, (uint16_t)r->selector, &r->low, &r->high); break;
        default: CHECK(0);
        }
        return 0;
    }
    CHECK(h->operation == W32_WIN16 && b == 92);
    struct ciuki_w32_win16_args *r = (void *)a;
    CHECK(r->action == W32_W16_RUN && !r->event && !r->vector && !r->error_code && !r->address && !r->error);
    return w16_run_mock_ops.run(&W->mock, r) ? 0 : 0;
}
static struct w16_gate gate = { fake_gate };

static void world_init(struct world *w, uint32_t capacity, bool real)
{
    W = w;
    memset(space, 0, W16_MOCK_LINEAR_BYTES);
    w16_mock_init(&w->mock, space, host_alloc, host_free);
    EQ(w16_sel_init(&w->sel, real ? &w16_ldt_real_ops : &w16_ldt_mock_ops, real ? (void *)&gate : (void *)&w->mock,
                    capacity, CIUKI_W32_LOW, CIUKI_W32_APP_LIMIT), 0);
    EQ(w16_global_init(&w->heap, &w->sel, &w16_mock_memory_ops, &w->mock), 0);
}
static uint32_t commit(struct world *w, uint32_t bytes)
{
    uint32_t base = 0;
    EQ(w16_mock_memory_ops.commit(&w->mock, bytes, &base), 0);
    return base;
}
static void words(struct world *w, uint16_t sel, uint32_t *low, uint32_t *high) { EQ(w->sel.ops->get(w->sel.cookie, sel, low, high), 0); }
static uint32_t limit_of(struct world *w, uint16_t sel) { uint32_t l, h; words(w, sel, &l, &h); return w16_desc_limit_bytes(l, h); }
static uint32_t base_of(struct world *w, uint16_t sel) { uint32_t l, h; words(w, sel, &l, &h); return w16_desc_base(l, h); }
static bool present(struct world *w, uint16_t sel) { uint32_t l, h; words(w, sel, &l, &h); return (h >> 15) & 1u; }
static unsigned type_of(struct world *w, uint16_t sel) { uint32_t l, h; words(w, sel, &l, &h); return (h >> 8) & 0xfu; }

/* ---- mock LDT: the P1 operation table ---- */
static void test_mock_ldt(void)
{
    struct world w; W = &w;
    memset(space, 0, W16_MOCK_LINEAR_BYTES);
    w16_mock_init(&w.mock, space, host_alloc, host_free);
    uint16_t s;
    EQ(w16_ldt_mock_ops.alloc(&w.mock, 1, &s), 6);                 /* before CREATE */
    EQ(w16_ldt_mock_ops.create(&w.mock, 15), 87);
    EQ(w16_ldt_mock_ops.create(&w.mock, 8193), 87);
    EQ(w16_ldt_mock_ops.create(&w.mock, 16), 0);
    EQ(w16_ldt_mock_ops.create(&w.mock, 16), 183);
    EQ(w16_ldt_mock_ops.alloc(&w.mock, 0, &s), 87);
    EQ(w16_ldt_mock_ops.alloc(&w.mock, 257, &s), 87);
    EQ(w16_ldt_mock_ops.alloc(&w.mock, 4, &s), 0); EQ(s, 0x07);      /* index 0, TI=1, RPL 3 */
    EQ(w16_ldt_mock_ops.alloc(&w.mock, 2, &s), 0); EQ(s, 0x27);      /* index 4 */
    EQ(w16_ldt_mock_ops.release(&w.mock, 0x17, 1), 0);               /* index 2 */
    EQ(w16_ldt_mock_ops.alloc(&w.mock, 2, &s), 0); EQ(s, 0x37);      /* 6..7: index 2 is a run of 1 */
    EQ(w16_ldt_mock_ops.alloc(&w.mock, 1, &s), 0); EQ(s, 0x17);      /* lowest free */
    EQ(w16_ldt_mock_ops.release(&w.mock, 0x3f, 2), 6);               /* 7 allocated, 8 not: refused whole */
    EQ(w16_ldt_mock_ops.release(&w.mock, 0x14, 1), 87);              /* RPL 0 */
    EQ(w16_ldt_mock_ops.release(&w.mock, 0x7f, 2), 87);              /* past capacity 16 */
    uint32_t base = commit(&w, 0x1000), lo, hi;
    w16_desc_build(base, 0x1000, W16_DESC_DATA_RW, true, &lo, &hi);
    EQ(w16_ldt_mock_ops.set(&w.mock, 0x47, lo, hi), 6);              /* index 8 unallocated */
    EQ(w16_ldt_mock_ops.set(&w.mock, 0x07, lo, hi), 0);
    EQ(w16_ldt_mock_ops.set(&w.mock, 0x07, lo, hi | (1u << 22)), 0); /* D/B = 1 */
    w16_desc_build(base, 0x1001, W16_DESC_DATA_RW, true, &lo, &hi);
    EQ(w16_ldt_mock_ops.set(&w.mock, 0x07, lo, hi), 0);              /* fx-bc-w16c: only the base page must be mapped */
    w16_desc_build(base + 0x1000, 0x10, W16_DESC_DATA_RW, true, &lo, &hi);
    EQ(w16_ldt_mock_ops.set(&w.mock, 0x07, lo, hi), 87);             /* base page past the committed page */
    w16_desc_build(0x8000, 0x10, W16_DESC_DATA_RW, true, &lo, &hi);
    EQ(w16_ldt_mock_ops.set(&w.mock, 0x07, lo, hi), 87);             /* below CIUKI_W32_LOW */
    w16_desc_build(0, 1, W16_DESC_DATA_RW, false, &lo, &hi);
    EQ(w16_ldt_mock_ops.set(&w.mock, 0x07, lo, hi), 0);              /* P=0 placeholder */
    EQ(w16_ldt_mock_ops.get(&w.mock, 0x07, &lo, &hi), 0);
    EQ((hi >> 15) & 1u, 0);
}

/* ---- selector manager ---- */
static void test_selectors(bool real)
{
    static struct world w;
    world_init(&w, W16_LDT_CAPACITY, real);
    struct w16_selector_manager *m = &w.sel;
    EQ(m->used, 16);                                     /* entries 0-15 kept for INT 31h 000Dh */
    for (unsigned i = 0; i < 16; i++) EQ(m->entries[i].kind, W16_SEL_RESERVED_ENTRY);
    uint32_t base = commit(&w, 0x500000);                /* 5 MiB, page aligned */
    uint16_t s, t, a;

    EQ(w16_sel_alloc(m, base, 1, false, true, 0, &s), 0);
    EQ(s, 0x87); EQ(limit_of(&w, s), 0); EQ(base_of(&w, s), base); EQ(type_of(&w, s), 3);
    EQ(w16_sel_free(m, s), 0);
    EQ(w16_sel_alloc(m, base, 0x10000, false, true, 0, &s), 0);
    EQ(m->entries[W16_SEL_INDEX(s)].run, 1); EQ(limit_of(&w, s), 0xffff);
    EQ(w16_sel_free(m, s), 0);
    /* 64 KiB + 1: two tiles 8 apart; tile 0 covers the remaining 10001h bytes. */
    EQ(w16_sel_alloc(m, base, 0x10001, false, true, 0, &s), 0);
    EQ(limit_of(&w, s), 0x10000); EQ(limit_of(&w, s + 8), 0); EQ(base_of(&w, s + 8), base + 0x10000);
    EQ(w16_sel_free(m, s + 8), 6);                       /* a tile is not a block */
    EQ(w16_sel_free(m, s), 0);
    /* 1 MiB: 16 tiles, byte granular; 1 MiB + 1: tile 0 page granular (G=1). */
    EQ(w16_sel_alloc(m, base, 0x100000, false, true, 0, &s), 0);
    EQ(m->entries[W16_SEL_INDEX(s)].run, 16); EQ(limit_of(&w, s), 0xfffff);
    for (unsigned i = 0; i < 16; i++) { EQ(base_of(&w, (uint16_t)(s + 8 * i)), base + 0x10000u * i); EQ(limit_of(&w, (uint16_t)(s + 8 * i)), 0xfffffu - 0x10000u * i); }
    EQ(w16_sel_free(m, s), 0);
    EQ(w16_sel_alloc(m, base, 0x100001, false, true, 0, &s), 0);
    { uint32_t l, h; words(&w, s, &l, &h); EQ((h >> 23) & 1u, 1); EQ(limit_of(&w, s), 0x100fff); }
    EQ(limit_of(&w, s + 8), 0xf0000);
    EQ(m->entries[W16_SEL_INDEX(s)].run, 17);
    EQ(w16_sel_free(m, s), 0);
    EQ(w16_sel_alloc(m, base, 0x500000, false, true, 0, &s), 0); /* 80 tiles */
    EQ(m->entries[W16_SEL_INDEX(s)].run, 80); EQ(limit_of(&w, (uint16_t)(s + 79 * 8)), 0xffff);
    EQ(w16_sel_free(m, s), 0);
    EQ(w16_sel_alloc(m, base, W16_HUGE_MAX + 1u, false, true, 0, &s), 87);
    EQ(w16_sel_alloc(m, base, 0x10001, true, false, 0, &s), 87);  /* code is one tile */
    /* Window and mapping: nothing left allocated after a refusal. */
    uint32_t used = m->used, ldt_used = w.mock.allocated_count;
    EQ(w16_sel_alloc(m, 0x8000, 16, false, true, 0, &s), 87);
    EQ(w16_sel_alloc(m, base + 0x500000, 0x2000, false, true, 0, &s), 87); /* fx-bc-w16c: base page uncommitted */
    EQ(m->used, used); EQ(w.mock.allocated_count, ldt_used);
    /* Aliases: AllocDStoCSAlias, AllocCStoDSAlias, invalidated with the block. */
    EQ(w16_sel_alloc(m, base, 0x100, false, true, 0, &s), 0);
    EQ(w16_sel_alias(m, s, true, &a), 0);
    EQ(type_of(&w, a), 0xb); EQ(base_of(&w, a), base); EQ(limit_of(&w, a), 0xff);
    EQ(w16_sel_alias(m, a, false, &t), 0); EQ(type_of(&w, t), 3);
    EQ(w16_sel_free(m, s), 0);
    CHECK(!present(&w, a));                              /* the alias of freed backing */
    EQ(m->entries[W16_SEL_INDEX(a)].kind, W16_SEL_PLACEHOLDER);
    CHECK(!present(&w, t));                              /* review 1025 #3: aliases of aliases go too */
    EQ(m->entries[W16_SEL_INDEX(t)].kind, W16_SEL_PLACEHOLDER);
    EQ(w16_sel_free(m, a), 0); CHECK(!present(&w, t));
    EQ(w16_sel_free(m, t), 0);
    /* PrestoChangoSelector toggles code/data into an existing selector. */
    EQ(w16_sel_alloc(m, base, 0x40, false, true, 0, &s), 0);
    EQ(w16_sel_alloc_array(m, 1, 0, &t), 0);
    CHECK(!present(&w, t));
    EQ(w16_sel_presto(m, s, t), 0);
    EQ(type_of(&w, t), 0xb); EQ(base_of(&w, t), base); EQ(limit_of(&w, t), 0x3f);
    EQ(w16_sel_free(m, t), 0);
    /* AllocSelector copies the source's tiles (limit >> 16, plus one). */
    {
        uint16_t big, copy;
        EQ(w16_sel_alloc(m, base, 0x30000, false, true, 0, &big), 0);
        EQ(w16_sel_copy(m, big, &copy), 0);
        EQ(m->entries[W16_SEL_INDEX(copy)].run, 3);
        EQ(base_of(&w, (uint16_t)(copy + 16)), base + 0x20000); EQ(limit_of(&w, (uint16_t)(copy + 16)), 0xffff);
        EQ(w16_sel_free(m, big), 0);
        CHECK(!present(&w, copy) && !present(&w, (uint16_t)(copy + 16)));
        EQ(w16_sel_free(m, copy), 0);
        EQ(w16_sel_copy(m, 0, &copy), 0); CHECK(!present(&w, copy)); EQ(w16_sel_free(m, copy), 0);
    }
    /* Base, limit and access rights. */
    {
        uint32_t v; uint16_t r;
        EQ(w16_sel_set_limit(m, s, 0xfff), 0); EQ(w16_sel_get_limit(m, s, &v), 0); EQ(v, 0xfff);
        EQ(w16_sel_set_base(m, s, base + 0x10), 0); EQ(w16_sel_get_base(m, s, &v), 0); EQ(v, base + 0x10);
        EQ(w16_sel_set_base(m, s, base + 0x600000), 87); /* fx-bc-w16c: base page not committed */
        EQ(w16_sel_get_base(m, s, &v), 0); EQ(v, base + 0x10); /* unchanged */
        EQ(w16_sel_get_limit(m, s, &v), 0); EQ(v, 0xfff);
        EQ(w16_sel_access_rights(m, s, 0, 0, &r), 0);
        EQ(r, 0x00f3);                                   /* P, DPL 3, S, type 3; G/B/L/AVL 0 */
        EQ(w16_sel_access_rights(m, s, 1, 0x40f3, 0), 0); /* D/B = 1: f5-19e */
        EQ(w16_sel_access_rights(m, s, 1, 0x00fb, 0), 0);  /* to code */
        EQ(type_of(&w, s), 0xb);
        EQ(w16_sel_access_rights(m, s, 1, 0x0012, 0), 0);  /* P/DPL/S forced: becomes F2h */
        EQ(w16_sel_access_rights(m, s, 0, 0, &r), 0); EQ(r, 0x00f2);
        EQ(w16_sel_access_rights(m, s, 1, 0x00fe, 0), 87); /* conforming code */
        EQ(w16_sel_free(m, s), 0);
    }
    /* Pins: no index reuse while a frame or level refers to it. */
    {
        uint16_t x, y;
        EQ(w16_sel_alloc(m, base, 0x20000, false, true, 0, &x), 0);
        EQ(w16_sel_pin(m, (uint16_t)(x + 8)), 0); EQ(w16_sel_pin(m, (uint16_t)(x + 8)), 0);
        used = m->used;
        EQ(w16_sel_free(m, x), 0);
        EQ(m->used, used); CHECK(!present(&w, x) && !present(&w, (uint16_t)(x + 8)));
        CHECK(w.mock.allocated[W16_SEL_INDEX(x)]);
        EQ(w16_sel_free(m, x), 6);                       /* already freed */
        EQ(w16_sel_alloc(m, base, 0x10, false, true, 0, &y), 0);
        CHECK(y != x && y != x + 8);
        EQ(w16_sel_unpin(m, (uint16_t)(x + 8)), 0); EQ(m->used, used + 1);
        EQ(w16_sel_unpin(m, (uint16_t)(x + 8)), 0); EQ(m->used, used - 1);
        CHECK(!w.mock.allocated[W16_SEL_INDEX(x)]);
        EQ(w16_sel_unpin(m, (uint16_t)(x + 8)), 6);
        EQ(w16_sel_free(m, y), 0);
    }
    /* Rebase: in place, grow into free entries, move when they are taken. */
    {
        uint16_t x, y, al;
        EQ(w16_sel_alloc(m, base, 0x8000, false, true, 0, &x), 0);
        EQ(w16_sel_rebase(m, x, base, 0x18000, &y), 0);     /* the next entry is free: grows in place */
        EQ(y, x); EQ(base_of(&w, (uint16_t)(x + 8)), base + 0x10000); EQ(limit_of(&w, x), 0x17fff);
        EQ(w16_sel_alias(m, x, false, &al), 0);
        EQ(al, x + 16);
        EQ(w16_sel_rebase(m, x, base + 0x1000, 0x18000, &y), 0);  /* a move: same selectors */
        EQ(y, x); EQ(base_of(&w, al), base + 0x1000);    /* the alias followed */
        EQ(w16_sel_rebase(m, x, base, 0x30000, &y), 0);  /* the alias holds the next entry: a new run */
        CHECK(y != x); EQ(m->entries[W16_SEL_INDEX(y)].run, 3);
        CHECK(m->entries[W16_SEL_INDEX(x)].kind == W16_SEL_FREE && m->entries[W16_SEL_INDEX(x) + 1].kind == W16_SEL_FREE);
        EQ(m->entries[W16_SEL_INDEX(al)].alias_of, y); EQ(base_of(&w, al), base);
        x = y;
        uint16_t blocker = 0;
        EQ(w16_sel_pin(m, (uint16_t)(x + 16)), 0);
        EQ(w16_sel_rebase(m, x, base, 0x10000, &y), 170); /* a pinned tile is never released */
        EQ(m->entries[W16_SEL_INDEX(x)].run, 3);
        EQ(w16_sel_unpin(m, (uint16_t)(x + 16)), 0);
        EQ(w16_sel_free(m, x), 0); EQ(w16_sel_free(m, al), 0); (void)blocker;
    }
    /* INT 31h 000Dh: the first 16 entries. */
    EQ(w16_sel_specific(m, 0x0f, true), 0); EQ(w16_sel_specific(m, 0x0f, true), 170);
    EQ(w16_sel_specific(m, 0x87, true), 87);
    EQ(w16_sel_specific(m, 0x0f, false), 0); EQ(m->entries[1].kind, W16_SEL_RESERVED_ENTRY);
    EQ(m->used, 16);
    EQ(w16_mock_memory_ops.release(&w.mock, base, 0x500000), 0);
}

/* Random operations; after each the mirror and the backend agree. */
static uint32_t rng = 12345;
static uint32_t rnd(uint32_t n) { rng = rng * 1103515245u + 12345u; return (rng >> 8) % n; }
static void consistent(struct world *w)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < w->sel.capacity; i++) {
        const struct w16_selector *s = &w->sel.entries[i];
        CHECK((s->kind != W16_SEL_FREE) == (w->mock.allocated[i] != 0));
        if (s->kind == W16_SEL_FREE) continue;
        n++;
        uint32_t lo = (uint32_t)w->mock.ldt[i], hi = (uint32_t)(w->mock.ldt[i] >> 32);
        CHECK(((s->flags & W16_SELF_PRESENT) != 0) == (((hi >> 15) & 1u) != 0));
        if (s->flags & W16_SELF_PRESENT) { EQ(w16_desc_base(lo, hi), s->base); CHECK(w16_desc_limit_bytes(lo, hi) + 1u >= s->bytes); }
        if (s->alias_of) CHECK(w->sel.entries[W16_SEL_INDEX(s->alias_of)].kind != W16_SEL_FREE);
    }
    EQ(n, w->sel.used);
}
static void test_selector_properties(bool real, uint32_t capacity)
{
    static struct world w;
    world_init(&w, capacity, real);
    struct w16_selector_manager *m = &w.sel;
    uint32_t base = commit(&w, 0x400000);
    uint16_t live[256]; unsigned count = 0;
    for (unsigned step = 0; step < 4000; step++) {
        unsigned op = rnd(10);
        if ((op < 4 || !count) && count < 256) {
            uint32_t bytes = rnd(4) == 0 ? rnd(0x300000) + 1 : rnd(0x10000) + 1, at = base + (rnd(0x100) << 12);
            if (at + bytes > base + 0x400000) bytes = base + 0x400000 - at;
            uint32_t used = m->used, ldt = w.mock.allocated_count;
            uint16_t s;
            uint32_t e = w16_sel_alloc(m, at, bytes, false, true, 0, &s);
            if (e) { CHECK(e == 8); EQ(m->used, used); EQ(w.mock.allocated_count, ldt); }
            else live[count++] = s;
        } else if (op < 6) {
            unsigned k = rnd(count);
            EQ(w16_sel_free(m, live[k]), 0); live[k] = live[--count];
        } else if (op < 7) {
            uint16_t a; unsigned k = rnd(count);
            if (count < 256 && !w16_sel_alias(m, live[k], false, &a)) live[count++] = a;
        } else if (op < 8) {
            unsigned k = rnd(count); uint16_t y;
            const struct w16_selector *s = w16_sel_entry(m, live[k]);
            if (s && s->kind != W16_SEL_ALIAS && (s->flags & W16_SELF_PRESENT)) {
                uint32_t bytes = rnd(0x80000) + 1, at = base + (rnd(0x100) << 12);
                if (at + bytes > base + 0x400000) bytes = base + 0x400000 - at;
                uint32_t e = w16_sel_rebase(m, live[k], at, bytes, &y);
                if (!e) live[k] = y; else CHECK(e == 8);
            }
        } else if (op < 9) {
            unsigned k = rnd(count);
            if (!w16_sel_pin(m, live[k])) { EQ(w16_sel_free(m, live[k]), 0); EQ(w16_sel_unpin(m, live[k]), 0); live[k] = live[--count]; }
        } else {
            unsigned k = rnd(count); uint32_t v;
            if (!w16_sel_get_limit(m, live[k], &v) && w16_sel_entry(m, live[k])->kind != W16_SEL_PLACEHOLDER) {
                uint32_t e = w16_sel_set_limit(m, live[k], rnd(0x1000));
                CHECK(e == 0 || e == 87);
            }
        }
        consistent(&w);
    }
    while (count) EQ(w16_sel_free(m, live[--count]), 0);
    consistent(&w);
    EQ(m->used, 16); EQ(m->pinned, 0);
    /* Exhaustion inside a run: nothing is left allocated. */
    w.mock.fail_set_after = w.mock.sets + 3;
    uint16_t s;
    EQ(w16_sel_alloc(m, base, 0x50000, false, true, 0, &s), 8);
    EQ(m->used, 16); EQ(w.mock.allocated_count, 16);
    w.mock.fail_set_after = 0;
    w16_mock_memory_ops.release(&w.mock, base, 0x400000);
}
static void test_exhaustion(void)
{
    static struct world w;
    world_init(&w, 64, false);
    uint32_t base = commit(&w, 0x1000);
    uint16_t s; unsigned n = 0;
    while (!w16_sel_alloc(&w.sel, base, 16, false, true, 0, &s)) n++;
    EQ(n, 48); EQ(w.sel.used, 64); EQ(w.sel.peak, 64);
    EQ(w16_sel_alloc(&w.sel, base, 16, false, true, 0, &s), 8);
}

/* ---- global heap ---- */
static unsigned notify_calls; static bool notify_allow = true; static uint16_t notify_alloc;
static bool on_notify(void *cookie, uint16_t handle)
{
    struct w16_global_heap *g = cookie;
    notify_calls++;
    CHECK(w16_global_free(g, handle) == 6);             /* reentry cannot free the block in notification */
    if (!notify_alloc) EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE, 100, 0, &notify_alloc), 0); /* reentry */
    return notify_allow;
}
static void test_global(void)
{
    static struct world w;
    world_init(&w, W16_LDT_CAPACITY, false);
    struct w16_global_heap *g = &w.heap;
    uint16_t f, mv, d, h2;
    uint32_t far, used0 = w.sel.used;
    EQ(w16_global_alloc(g, W16_GMEM_FIXED, 10, 7, &f), 0);
    CHECK(f & 1u); EQ(w16_global_size(g, f), 32);         /* 32-byte granule */
    EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE, 100, 7, &mv), 0);
    CHECK(!(mv & 1u)); EQ(w16_global_handle(g, (uint16_t)(mv + 1)), w16_far((uint16_t)(mv + 1), mv)); /* handle = selector - 1 */
    EQ(w16_global_handle(g, f), w16_far(f, f));
    EQ(w16_global_size(g, mv), 128);
    /* Q61285: GlobalLock leaves a movable, nondiscardable block's count alone. */
    EQ(w16_global_lock(g, mv, &far), 0); EQ(far, w16_far((uint16_t)(mv + 1), 0));
    EQ(w16_global_flags(g, mv) & 0xff, 0);
    EQ(w16_global_fix(g, mv, true), 0); EQ(w16_global_flags(g, mv) & 0xff, 1);
    EQ(w16_global_fix(g, mv, false), 0); EQ(w16_global_flags(g, mv) & 0xff, 0);
    EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE | W16_GMEM_DISCARDABLE, 64, 7, &d), 0);
    EQ(w16_global_lock(g, d, &far), 0); EQ(w16_global_lock(g, d, &far), 0);
    EQ(w16_global_flags(g, d), W16_GMEM_DISCARDABLE | 2);
    EQ(w16_global_discard(g, d), 170);                  /* locked */
    bool still;
    EQ(w16_global_unlock(g, d, &still), 0); CHECK(still);
    EQ(w16_global_unlock(g, d, &still), 0); CHECK(!still);
    /* Movement keeps the handle and selector, and the bytes. */
    {
        uint32_t bytes; uint8_t *p = w16_global_pointer(g, mv, &bytes);
        for (unsigned i = 0; i < 128; i++) p[i] = (uint8_t)i;
        uint32_t old_base = w16_global_block_of(g, mv)->base;
        EQ(w16_global_realloc(g, mv, 0x3000, 0, &h2), 0); EQ(h2, mv);
        CHECK(w16_global_block_of(g, mv)->base != old_base);
        EQ(base_of(&w, (uint16_t)(mv + 1)), w16_global_block_of(g, mv)->base); EQ(limit_of(&w, (uint16_t)(mv + 1)), 0x2fff);
        p = w16_global_pointer(g, mv, &bytes);
        for (unsigned i = 0; i < 128; i++) EQ(p[i], i);
        EQ(w16_global_realloc(g, mv, 0x2000, 0, &h2), 0); EQ(h2, mv); EQ(limit_of(&w, (uint16_t)(mv + 1)), 0x1fff);
    }
    /* A fixed block grows past its pages only with GMEM_MOVEABLE; a selector
     * held in a frame (pinned) does not keep it in place (fx-inst-win16,
     * Wine 10.0 GlobalReAlloc16: only a page lock does). */
    {
        uint32_t old = w16_global_block_of(g, f)->base;
        EQ(w16_global_realloc(g, f, 0x2000, 0, &h2), 8);
        EQ(w16_global_size(g, f), 32); EQ(w16_global_block_of(g, f)->base, old);
        EQ(w16_global_realloc(g, f, 0x2000, W16_GMEM_MOVEABLE, &h2), 0); EQ(h2, f);
        EQ(w16_sel_pin(&w.sel, f), 0);
        EQ(w16_global_realloc(g, f, 0x9000, W16_GMEM_MOVEABLE, &h2), 0); EQ(h2, f);
        EQ(w16_global_size(g, f), 0x9000); EQ(limit_of(&w, f), 0x8fff);
        EQ(w16_global_realloc(g, f, 0x2000, W16_GMEM_MOVEABLE, &h2), 0);
        EQ(w16_sel_unpin(&w.sel, f), 0);
    }
    /* Discard: the handle survives with a not-present selector; realloc refills it. */
    EQ(w16_global_discard(g, d), 0);
    EQ(w16_global_flags(g, d), W16_GMEM_DISCARDABLE | W16_GMEM_DISCARDED); EQ(w16_global_size(g, d), 0);
    CHECK(!present(&w, (uint16_t)(d + 1)));
    EQ(w16_global_lock(g, d, &far), 6); EQ(far, 0);
    EQ(w16_global_realloc(g, d, 64, W16_GMEM_MOVEABLE, &h2), 0); EQ(h2, d); CHECK(present(&w, (uint16_t)(d + 1)));
    EQ(w16_global_realloc(g, d, 0, W16_GMEM_MOVEABLE, &h2), 0); EQ(w16_global_size(g, d), 0); /* realloc to 0 discards */
    EQ(w16_global_realloc(g, d, 0, 0, &h2), 87);
    /* GMEM_MODIFY changes the discardable flag only. */
    EQ(w16_global_realloc(g, mv, 0, W16_GMEM_MODIFY | W16_GMEM_DISCARDABLE, &h2), 0);
    EQ(w16_global_flags(g, mv) & W16_GMEM_DISCARDABLE, W16_GMEM_DISCARDABLE);
    EQ(w16_global_realloc(g, mv, 0, W16_GMEM_MODIFY, &h2), 0);
    EQ(w16_global_flags(g, mv) & W16_GMEM_DISCARDABLE, 0);
    /* Huge blocks: a tiled run; zero-size movable is a discarded handle. */
    {
        uint16_t hh, z;
        EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE, 0x28000, 7, &hh), 0);
        EQ(w.sel.entries[W16_SEL_INDEX(hh + 1)].run, 3); EQ(limit_of(&w, (uint16_t)(hh + 1 + 16)), 0x7fff);
        EQ(w16_global_handle(g, (uint16_t)(hh + 1 + 8)), w16_far((uint16_t)(hh + 1), hh)); /* a tile names its block */
        EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE, 0, 7, &z), 0); EQ(w16_global_flags(g, z), W16_GMEM_DISCARDED);
        EQ(w16_global_alloc(g, W16_GMEM_FIXED, 0, 7, &z), 87);
        EQ(w16_global_alloc(g, W16_GMEM_FIXED, W16_GLOBAL_MAX_BYTES + 1u, 7, &z), 8);
    }
    /* GlobalCompact under a budget: LRU discard, locks respected, results not constant. */
    {
        uint16_t b[4];
        g->budget = g->committed + 0x6000;
        for (unsigned i = 0; i < 4; i++) EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE | W16_GMEM_DISCARDABLE, 0x1000, 9, &b[i]), 0);
        EQ(w16_global_lock(g, b[0], &far), 0);           /* b[0] locked: kept */
        EQ(w16_global_lock(g, b[2], &far), 0); EQ(w16_global_unlock(g, b[2], &still), 0); /* b[2] recent */
        uint32_t before = w16_global_compact(g, 0);
        EQ(before, 0x2000);
        uint32_t after = w16_global_compact(g, 0x3000);
        EQ(after, 0x3000);
        EQ(w16_global_flags(g, b[1]) & W16_GMEM_DISCARDED, W16_GMEM_DISCARDED); /* least recent first */
        EQ(w16_global_flags(g, b[3]) & W16_GMEM_DISCARDED, 0);
        EQ(w16_global_flags(g, b[0]) & W16_GMEM_DISCARDED, 0);
        EQ(w16_global_compact(g, 0xffffffffu), 0x5000);   /* every unlocked discardable block */
        EQ(w16_global_flags(g, b[2]) & W16_GMEM_DISCARDED, W16_GMEM_DISCARDED);
        EQ(w16_global_flags(g, b[0]) & W16_GMEM_DISCARDED, 0);
        uint16_t big;
        EQ(w16_global_alloc(g, W16_GMEM_FIXED, 0x6000, 9, &big), 8); /* over budget, nothing to discard */
        EQ(w16_global_unlock(g, b[0], &still), 0);
        EQ(w16_global_alloc(g, W16_GMEM_FIXED, 0x6000, 9, &big), 0); /* discards b[0] on demand */
        EQ(w16_global_flags(g, b[0]) & W16_GMEM_DISCARDED, W16_GMEM_DISCARDED);
        EQ(w16_global_free_owner(g, 9), 5);
        g->budget = 0;
    }
    /* GlobalNotify: the callback reenters the heap and may refuse. */
    {
        uint16_t n;
        g->notify = on_notify; g->notify_cookie = g;
        EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE | W16_GMEM_DISCARDABLE | W16_GMEM_NOTIFY, 32, 7, &n), 0);
        notify_allow = false;
        EQ(w16_global_discard(g, n), 170); EQ(notify_calls, 1); EQ(w16_global_flags(g, n) & W16_GMEM_DISCARDED, 0);
        notify_allow = true;
        EQ(w16_global_discard(g, n), 0); EQ(notify_calls, 2); CHECK(notify_alloc != 0);
        EQ(w16_global_flags(g, n) & W16_GMEM_DISCARDED, W16_GMEM_DISCARDED);
        g->notify = 0;
    }
    /* Page locks stop movement and freeing. */
    {
        uint16_t c;
        EQ(w16_global_page_lock(g, mv, true, &c), 0); EQ(c, 1);
        EQ(w16_global_realloc(g, mv, 0x8000, 0, &h2), 8);
        EQ(w16_global_free(g, mv), 170);
        EQ(w16_global_page_lock(g, mv, false, &c), 0); EQ(c, 0);
    }
    /* GlobalDOSAlloc: paragraph identity, arena bounds, page sharing. */
    {
        uint32_t a1, a2, a3, full, before = w.mock.commit_bytes;
        EQ(w16_global_dos_alloc(g, 100, 7, &a1), 0);
        EQ(a1 >> 16, 0x1000); EQ(base_of(&w, (uint16_t)a1), 0x10000); EQ(limit_of(&w, (uint16_t)a1), 111); /* 7 paragraphs */
        EQ(w16_global_dos_alloc(g, 16, 7, &a2), 0); EQ(a2 >> 16, 0x1007);  /* shares the first page */
        EQ(w.mock.commit_bytes, before + 0x1000);
        EQ(w16_global_dos_free(g, (uint16_t)a1), 0);
        EQ(w.mock.commit_bytes, before + 0x1000);        /* a2 still uses the page */
        EQ(w16_global_dos_alloc(g, 0x90000, 7, &full), 8); EQ(full, 0);
        EQ(w16_global_dos_free(g, (uint16_t)a2), 0); EQ(w.mock.commit_bytes, before);
        EQ(w16_global_dos_alloc(g, 0x90000, 7, &full), 0);
        EQ(full >> 16, 0x1000); EQ(w.sel.entries[W16_SEL_INDEX((uint16_t)full)].run, 9);
        EQ(limit_of(&w, (uint16_t)(full + 8 * 8)), 0xffff);
        EQ(w16_global_dos_alloc(g, 16, 7, &a3), 8);
        uint16_t r;
        EQ(w16_global_realloc(g, (uint16_t)full, 0x80000, 0, &r), 0); EQ(r, (uint16_t)full);
        EQ(w16_global_dos_alloc(g, 0x10000, 7, &a3), 0); EQ(a3 >> 16, 0x9000);
        EQ(w16_global_dos_free(g, mv), 6);               /* not an arena block */
        EQ(w16_global_dos_free(g, (uint16_t)a3), 0); EQ(w16_global_dos_free(g, (uint16_t)full), 0);
        EQ(w.mock.commit_bytes, before);
    }
    /* Exhaustion and injected failures roll back completely. */
    {
        uint32_t live = g->live, committed = g->committed, used = w.sel.used;
        uint16_t z;
        w.mock.fail_commit_after = w.mock.commits + 1;
        EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE, 100, 7, &z), 8);
        w.mock.fail_set_after = w.mock.sets + 2;
        EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE, 0x30000, 7, &z), 8);
        w.mock.fail_set_after = 0; w.mock.fail_commit_after = 0;
        EQ(g->live, live); EQ(g->committed, committed); EQ(w.sel.used, used);
        uint32_t old = w16_global_block_of(g, mv)->base;
        w.mock.fail_set_after = w.mock.sets + 1;
        EQ(w16_global_realloc(g, mv, 0x9000, 0, &h2), 8);  /* failed realloc keeps the live object */
        w.mock.fail_set_after = 0;
        EQ(w16_global_block_of(g, mv)->base, old); EQ(w16_global_size(g, mv), 0x2000);
        EQ(base_of(&w, (uint16_t)(mv + 1)), old); EQ(g->committed, committed);
    }
    w16_global_free_owner(g, 7); w16_global_free_owner(g, 0);
    EQ(g->live, 0); EQ(g->committed, 0); EQ(w.sel.used, used0); EQ(w.mock.commit_bytes, 0);
}

/* ---- local heap and atoms ---- */
static uint8_t dgroup[65536];
static unsigned moves, discards, ooms; static struct w16_local_heap *LH; static bool reenter;
static bool on_local(void *cookie, unsigned msg, uint16_t handle, uint16_t arg)
{
    (void)cookie; (void)handle; (void)arg;
    if (msg == W16_LN_MOVE) moves++;
    if (msg == W16_LN_DISCARD) discards++;
    if (msg == W16_LN_OUTOFMEM) ooms++;
    if (reenter && msg == W16_LN_MOVE) { reenter = false; CHECK(w16_local_alloc(LH, W16_LMEM_FIXED, 8) != 0); CHECK(w16_local_check(LH)); }
    return true;
}
static uint32_t grow_to(void *cookie, uint32_t bytes, uint8_t **segment) { (void)cookie; CHECK(bytes <= sizeof dgroup); *segment = dgroup; return 0; }
static void test_local(void)
{
    static struct w16_local_heap h;
    memset(dgroup, 0, sizeof dgroup);
    LH = &h;
    /* Stack 100h..2FFh in INSTANCEDATA: a heap over it is refused. */
    w16_put16(dgroup + W16_INSTANCEDATA_STACK_TOP, 0x100); w16_put16(dgroup + W16_INSTANCEDATA_STACK_BOTTOM, 0x2ff);
    EQ(w16_local_init(&h, dgroup, 0x1000, 0x87, 0x200, 0x800), 87);
    EQ(w16_local_init(&h, dgroup, 0x1000, 0x87, 0, 0x800), 0);    /* start 0: the segment's last 800h bytes */
    EQ(h.start, 0x800); EQ(h.end, 0x1000); EQ(w16_get16(dgroup + W16_INSTANCEDATA_LOCAL_HEAP), 0x800);
    uint16_t f = w16_local_alloc(&h, W16_LMEM_FIXED, 10);
    CHECK(f && !(f & 3u)); EQ(w16_local_size(&h, f), 12); EQ(w16_local_lock(&h, f), f); EQ(w16_local_handle(&h, f), f);
    uint16_t m1 = w16_local_alloc(&h, W16_LMEM_MOVEABLE | W16_LMEM_ZEROINIT, 0x40);
    CHECK((m1 & 3u) == 2u);                              /* entry offset 2 mod 4 */
    uint16_t a1 = w16_local_lock(&h, m1);
    EQ(w16_get16(dgroup + m1), a1);                      /* *(WORD *)h is the address */
    EQ(w16_local_flags(&h, m1), 1);
    EQ(w16_local_handle(&h, a1), m1);
    CHECK(w16_local_unlock(&h, m1) == false); EQ(w16_local_flags(&h, m1), 0);
    uint16_t m2 = w16_local_alloc(&h, W16_LMEM_MOVEABLE | (3u << 8), 0x40);  /* discardable level 3 */
    EQ(w16_local_flags(&h, m2), 0x300);
    uint16_t m3 = w16_local_alloc(&h, W16_LMEM_MOVEABLE, 0x40);
    memset(dgroup + w16_get16(dgroup + m3), 0x5a, 0x40);
    CHECK(w16_local_check(&h));
    /* Free m1: compaction moves m2 and m3 down; the fixed block stays. */
    h.notify = on_local; h.notify_cookie = 0;
    EQ(w16_local_free(&h, m1), 0); EQ(w16_local_free(&h, m1), m1);
    uint16_t old3 = w16_get16(dgroup + m3);
    reenter = true;
    uint16_t largest = w16_local_compact(&h, 0);
    CHECK(moves >= 2 && w16_get16(dgroup + m3) < old3);
    for (unsigned i = 0; i < 0x40; i++) EQ(dgroup[w16_get16(dgroup + m3) + i], 0x5a);
    CHECK(w16_local_check(&h)); CHECK(largest > 0);
    /* Locked blocks never move; LocalCompact(wanted) discards discardable ones. */
    EQ(w16_local_lock(&h, m3), w16_get16(dgroup + m3));
    uint16_t big = w16_local_alloc(&h, W16_LMEM_FIXED | W16_LMEM_NOCOMPACT, 0x780);
    EQ(big, 0);                                          /* no room without compaction */
    big = w16_local_alloc(&h, W16_LMEM_FIXED, 0x700);
    CHECK(discards >= 1 || big);
    CHECK(w16_local_check(&h));
    if (big) EQ(w16_local_free(&h, big), 0);
    /* m2 discarded: flags say so, lock fails, realloc refills the same handle. */
    if (w16_local_flags(&h, m2) & W16_LMEM_DISCARDED) {
        EQ(w16_local_lock(&h, m2), 0); EQ(w16_local_size(&h, m2), 0);
        EQ(w16_local_realloc(&h, m2, 0x20, W16_LMEM_MOVEABLE), m2); CHECK(w16_get16(dgroup + m2) != 0);
    }
    w16_local_unlock(&h, m3);
    /* LocalReAlloc: grow in place or move; fixed blocks move only with LMEM_MOVEABLE. */
    uint16_t g1 = w16_local_alloc(&h, W16_LMEM_FIXED, 8), g2 = w16_local_alloc(&h, W16_LMEM_FIXED, 8);
    CHECK(g1 && g2 && g2 > g1);
    EQ(w16_local_realloc(&h, g1, 0x40, W16_LMEM_FIXED), 0);
    uint16_t g1n = w16_local_realloc(&h, g1, 0x40, W16_LMEM_MOVEABLE);
    CHECK(g1n && g1n != g1);
    EQ(w16_local_realloc(&h, m3, 0x80, 0), m3); EQ(w16_local_size(&h, m3), 0x80);
    for (unsigned i = 0; i < 0x40; i++) EQ(dgroup[w16_get16(dgroup + m3) + i], 0x5a);
    EQ(w16_local_realloc(&h, m3, 0, W16_LMEM_MODIFY | (5u << 8)), m3); EQ(w16_local_flags(&h, m3), 0x500);
    EQ(w16_local_realloc(&h, m3, 0, W16_LMEM_MOVEABLE), m3); EQ(w16_local_flags(&h, m3) & W16_LMEM_DISCARDED, W16_LMEM_DISCARDED);
    CHECK(w16_local_check(&h));
    /* Out of memory: LN_OUTOFMEM, then growth of the segment when allowed. */
    uint16_t huge = w16_local_alloc(&h, W16_LMEM_FIXED, 0x2000);
    EQ(huge, 0); CHECK(ooms >= 1);
    h.grow = grow_to;
    huge = w16_local_alloc(&h, W16_LMEM_FIXED, 0x2000);
    CHECK(huge != 0); CHECK(h.segment_bytes > 0x1000); CHECK(w16_local_check(&h));
    uint16_t free_before = w16_local_count_free(&h);
    EQ(w16_local_free(&h, huge), 0); CHECK(w16_local_count_free(&h) >= free_before + 0x2000);
    EQ(w16_local_set_notify(&h, 0x12345678), 0); EQ(w16_local_set_notify(&h, 0), 0x12345678);
    h.notify = 0;

    /* Discard on demand, deterministic: a 140h-byte heap (84h of it the
     * first handle table), one discardable
     * block, a locked movable one, then a fixed request that fits only if
     * the discardable block goes (LN_DISCARD). */
    {
        static uint8_t seg2[0x200];
        static struct w16_local_heap k;
        EQ(w16_local_init(&k, seg2, sizeof seg2, 0x8f, 0, 0x140), 0);
        k.notify = on_local;
        uint16_t dsc = w16_local_alloc(&k, W16_LMEM_MOVEABLE | (1u << 8), 0x60);
        uint16_t lck = w16_local_alloc(&k, W16_LMEM_MOVEABLE, 0x20);
        CHECK(dsc && lck);
        CHECK(w16_local_lock(&k, lck) != 0);
        unsigned before = discards;
        EQ(w16_local_count_free(&k), 0x3c);
        uint16_t need = w16_local_alloc(&k, W16_LMEM_FIXED, 0x50);
        CHECK(need != 0); EQ(discards, before + 1);
        EQ(w16_local_flags(&k, dsc) & W16_LMEM_DISCARDED, W16_LMEM_DISCARDED);
        EQ(w16_local_flags(&k, lck), 1);                /* locked: neither moved nor discarded */
        CHECK(w16_local_check(&k));
        EQ(w16_local_free(&k, need), 0);
        EQ(w16_local_realloc(&k, dsc, 0x60, W16_LMEM_MOVEABLE), dsc);
        k.notify = 0;
    }
    /* Atoms: InitAtomTable, case-insensitive names, counts, integer atoms. */
    EQ(w16_atom_init(&h, 0), 0);
    uint16_t table = w16_get16(dgroup + W16_INSTANCEDATA_ATOM_TABLE);
    CHECK(table); EQ(w16_get16(dgroup + table), 37);
    uint16_t a = w16_atom_add(&h, "Ciuki");
    CHECK(a >= 0xc000);
    EQ(w16_atom_add(&h, "CIUKI"), a); EQ(w16_atom_find(&h, "ciuki"), a);
    char name[64];
    EQ(w16_atom_name(&h, a, name, sizeof name), 5); CHECK(!strcmp(name, "Ciuki"));
    EQ(w16_atom_name(&h, a, name, 3), 2); CHECK(!strcmp(name, "Ci"));
    uint16_t b2 = w16_atom_add(&h, "Woof");
    CHECK(b2 >= 0xc000 && b2 != a);
    EQ(w16_atom_add(&h, "#1234"), 1234); EQ(w16_atom_find(&h, "#1234"), 1234);
    EQ(w16_atom_name(&h, 1234, name, sizeof name), 5); CHECK(!strcmp(name, "#1234"));
    EQ(w16_atom_add(&h, "#49152"), 0);                   /* C000h is not an integer atom */
    EQ(w16_atom_add(&h, "#0"), 0); EQ(w16_atom_add(&h, ""), 0);
    EQ(w16_atom_delete(&h, a), 0); EQ(w16_atom_find(&h, "Ciuki"), a);  /* second reference */
    EQ(w16_atom_delete(&h, a), 0); EQ(w16_atom_find(&h, "Ciuki"), 0);
    EQ(w16_atom_name(&h, a, name, sizeof name), 0);      /* a stale atom names nothing */
    EQ(w16_atom_delete(&h, a), a);
    EQ(w16_atom_delete(&h, 1234), 0);
    char longname[300]; memset(longname, 'x', 299); longname[299] = 0;
    EQ(w16_atom_add(&h, longname), 0);
    for (unsigned i = 0; i < 200; i++) { char n[16]; snprintf(n, sizeof n, "atom%u", i); CHECK(w16_atom_add(&h, n) >= 0xc000); }
    for (unsigned i = 0; i < 200; i++) { char n[16]; snprintf(n, sizeof n, "ATOM%u", i); uint16_t x = w16_atom_find(&h, n); CHECK(x); EQ(w16_atom_name(&h, x, name, sizeof name), strlen(n)); }
    CHECK(w16_local_check(&h));
}

/* ---- stubs, export tables and thunks ---- */
static int impl;
static void test_stubs(void)
{
    static struct world w;
    world_init(&w, W16_LDT_CAPACITY, false);
    static struct w16_stub_table t;
    EQ(w16_stubs_init(&t, &w.heap), 0);
    uint32_t bytes;
    uint8_t *code = w16_global_pointer(&w.heap, t.handle, &bytes);
    EQ(bytes, 4096);
    for (unsigned i = 0; i < 1024; i++) { EQ(code[4 * i], 0xcd); EQ(code[4 * i + 1], 0xf0); EQ(code[4 * i + 2], 0xcc); EQ(code[4 * i + 3], 0xcc); }
    EQ(type_of(&w, t.selector), 0xb);
    EQ(w16_stubs_return_address(&t), w16_far(t.selector, 0));
    static const struct w16_export x[] = {
        { "KERNEL", "InitTask", 91, W16_EXPORT_STUB, W16_CC_REGISTER, 0, W16_RET_WORD, 0, 0, &impl },
        { "KERNEL", "GlobalAlloc", 15, W16_EXPORT_STUB, W16_CC_PASCAL, 6, W16_RET_WORD, 0, 0, &impl },
        { "USER", "wsprintf", 420, W16_EXPORT_STUB, W16_CC_CDECL, 0, W16_RET_WORD, 0, 0, &impl },
        { "KERNEL", "__AHINCR", 114, W16_EXPORT_CONSTANT, 0, 0, W16_RET_VOID, 0, 8, 0 },
    };
    uint32_t bad, far, far2;
    EQ(w16_exports_check(x, 4, &bad), 0);
    EQ(w16_stubs_bind(&t, 0, &x[0], &far), 0); EQ(far, w16_far(t.selector, 4));
    EQ(w16_stubs_bind(&t, 0, &x[1], &far), 0); EQ(far, w16_far(t.selector, 8));
    EQ(w16_stubs_bind(&t, 0, &x[0], &far2), 0); EQ(far2, w16_far(t.selector, 4)); /* one stub per export */
    EQ(w16_stubs_bind(&t, 0, &x[3], &far), 0); EQ(far, 0xffff0008u);               /* equate: FFFF:value */
    EQ(w16_stubs_lookup(&t, t.selector, 8), 2); EQ(w16_stubs_lookup(&t, t.selector, 0), 0);
    EQ(w16_stubs_lookup(&t, t.selector, 6), -1); EQ(w16_stubs_lookup(&t, t.selector, 12), -1);
    EQ(w16_stubs_lookup(&t, (uint16_t)(t.selector + 8), 4), -1);
    CHECK(t.entries[2].export_entry == &x[1]);
    EQ(W16_GP_ERROR_CODE(W16_STUB_INT), 0x782);          /* INT F0h through no gate: #GP(F0h*8+2) */
    /* Growth keeps the selector and every bound stub. */
    static struct w16_export many[3000];
    for (unsigned i = 0; i < 3000; i++) many[i] = (struct w16_export){ "GDI", "", (uint16_t)(i + 1), W16_EXPORT_STUB, W16_CC_PASCAL, 2, W16_RET_WORD, 0, 0, &impl };
    uint16_t sel = t.selector;
    for (unsigned i = 0; i < 3000; i++) EQ(w16_stubs_bind(&t, 1, &many[i], &far), 0);
    EQ(t.selector, sel); EQ(far, w16_far(sel, (uint16_t)(4 * 3002)));
    EQ(w16_stubs_lookup(&t, sel, 4), 1); CHECK(t.entries[1].export_entry == &x[0]);
    code = w16_global_pointer(&w.heap, t.handle, &bytes); EQ(bytes, 16384); EQ(code[4 * 4000], 0xcd);
    /* The checker refuses malformed rows. */
    struct w16_export y[2] = { x[1], x[1] };
    EQ(w16_exports_check(y, 2, &bad), 87); EQ(bad, 1);          /* duplicate ordinal */
    y[1].ordinal = 16; EQ(w16_exports_check(y, 2, &bad), 87);   /* duplicate name, any case */
    y[1].name = "GLOBALREALLOC"; EQ(w16_exports_check(y, 2, &bad), 0);
    y[1].arg_bytes = 5; EQ(w16_exports_check(y, 2, &bad), 87);  /* Pascal pops words */
    y[1] = x[0]; y[1].ordinal = 92; y[1].name = "X"; y[1].arg_bytes = 2; EQ(w16_exports_check(y, 2, &bad), 87); /* register: 0 */
    y[1] = x[1]; y[1].module = "kernel"; y[1].ordinal = 17; y[1].name = "Y"; EQ(w16_exports_check(y, 2, &bad), 87);
    y[1] = x[3]; y[1].implementation = &impl; EQ(w16_exports_check(y, 2, &bad), 87);
    y[1] = x[3]; y[1].constant = 0x10000; EQ(w16_exports_check(y, 2, &bad), 87);
    y[1] = x[1]; y[1].ordinal = 18; y[1].name = "Z"; y[1].implementation = 0; EQ(w16_exports_check(y, 2, &bad), 87);
    y[1].kind = W16_EXPORT_REFUSED; EQ(w16_exports_check(y, 2, &bad), 0); /* a named refusal needs no body */
    /* KERNEL equates against the contract's manifest (P3 ordinals, P4 values). */
    static const struct { uint16_t ordinal; const char *name; uint32_t value; } manifest[] = {
        { 113, "__AHSHIFT", 3 }, { 114, "__AHINCR", 8 }, { 178, "__WINFLAGS", 0x0c29 },
        { 173, "__ROMBIOS", 0 }, { 174, "__A000H", 0 }, { 179, "__D000H", 0 }, { 181, "__B000H", 0 },
        { 182, "__B800H", 0 }, { 183, "__0000H", 0 }, { 190, "__E000H", 0 }, { 193, "__0040H", 0 },
        { 194, "__F000H", 0 }, { 195, "__C000H", 0 },
    };
    EQ(w16_kernel_equate_count, 13);
    EQ(w16_exports_check(w16_kernel_equates, w16_kernel_equate_count, &bad), 0);
    for (unsigned i = 0; i < 13; i++) {
        const struct w16_export *e = w16_exports_find(w16_kernel_equates, w16_kernel_equate_count, manifest[i].ordinal, "", 0);
        CHECK(e && !strcmp(e->name, manifest[i].name) && e->kind == W16_EXPORT_CONSTANT && e->constant == manifest[i].value);
        CHECK(w16_exports_find(w16_kernel_equates, w16_kernel_equate_count, 0, manifest[i].name, (uint32_t)strlen(manifest[i].name)) == e);
    }
    EQ(W16_WINFLAGS, 0x0001u | 0x0008u | 0x0020u | 0x0400u | 0x0800u); /* WF_PMODE|CPU486|ENHANCED|80x87|PAGING */

    /* MakeProcInstance: B8 sel EA off seg; libraries get the procedure back. */
    static struct w16_thunk_segment s;
    EQ(w16_thunks_init(&s, &w.heap, 3), 0);
    uint32_t th;
    EQ(w16_thunk_make(&s, 0x01af0123, 0x2b7, true, &th), 0); EQ(th, 0x01af0123);
    EQ(w16_thunk_make(&s, 0x01af0123, 0x2b7, false, &th), 0); EQ(th, w16_far(s.selector, 0));
    code = w16_global_pointer(&w.heap, s.handle, &bytes);
    static const uint8_t want[8] = { 0xb8, 0xb7, 0x02, 0xea, 0x23, 0x01, 0xaf, 0x01 };
    CHECK(!memcmp(code, want, 8));
    uint32_t th2; EQ(w16_thunk_make(&s, 0x01af0200, 0x2b7, false, &th2), 0); EQ(th2, w16_far(s.selector, 8));
    EQ(w16_thunk_free(&s, th), 0);
    for (unsigned i = 0; i < 8; i++) EQ(code[i], 0xcc);
    CHECK(w16_thunk_stale(&s, s.selector, 1));          /* INT 3 trap: IP after the CC */
    CHECK(!w16_thunk_stale(&s, s.selector, 9));
    EQ(w16_thunk_free(&s, th), 6); EQ(w16_thunk_free(&s, th + 1), 6);
    EQ(w16_thunk_make(&s, 0x01af0300, 0x2b7, false, &th), 0); EQ(th, w16_far(s.selector, 16)); /* fresh slots first */
    unsigned made = 3;
    while (!w16_thunk_make(&s, 0x01af0300, 0x2b7, false, &th)) made++;
    EQ(made - 1u, W16_PROC_THUNKS_MAX); EQ(s.count, W16_PROC_THUNKS_MAX); /* one of them was freed */
    w16_thunks_destroy(&s);
    w16_stubs_destroy(&t);
    EQ(w.heap.live, 0); EQ(w.mock.commit_bytes, 0);
}

/* ---- review 1025 regressions (runtime classes) ---- */
static void test_review_1025_part(int part)
{
    static struct world w;
    world_init(&w, W16_LDT_CAPACITY, false);
    struct w16_global_heap *g = &w.heap;
    uint16_t h, r, a1, a2, a3;
    uint32_t bytes, far;
    if (part == 2 || !part) {
    /* #2: a discarded code block refills as execute/read code, read-only
     * data as read-only data (the descriptor type survives the discard). */
    EQ(w16_global_alloc_code(g, W16_GMEM_MOVEABLE | W16_GMEM_DISCARDABLE, 0x100, 1, &h), 0);
    EQ(type_of(&w, (uint16_t)(h + 1)), 0xb);
    EQ(w16_global_discard(g, h), 0);
    EQ(w16_global_realloc(g, h, 0x100, W16_GMEM_MOVEABLE, &r), 0); EQ(r, h);
    EQ(type_of(&w, (uint16_t)(h + 1)), 0xb);
    EQ(w16_global_alloc_ex(g, W16_GMEM_MOVEABLE | W16_GMEM_DISCARDABLE, 0x100, 1, W16_GBLOCK_READONLY, &h), 0);
    EQ(type_of(&w, (uint16_t)(h + 1)), 0x1);
    EQ(w16_global_discard(g, h), 0);
    EQ(w16_global_realloc(g, h, 0x100, W16_GMEM_MOVEABLE, &r), 0);
    EQ(type_of(&w, (uint16_t)(h + 1)), 0x1);
    }
    if (part == 3 || !part) {
    /* #3: block -> alias A -> alias B -> alias C: freeing the block hides all,
     * discarding hides all, a move carries all. */
    EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE | W16_GMEM_DISCARDABLE, 0x200, 1, &h), 0);
    EQ(w16_sel_alias(&w.sel, (uint16_t)(h + 1), false, &a1), 0);
    EQ(w16_sel_alias(&w.sel, a1, true, &a2), 0);
    EQ(w16_sel_alias(&w.sel, a2, false, &a3), 0);
    EQ(w16_global_realloc(g, h, 0x3000, 0, &r), 0);
    uint32_t moved = w16_global_block_of(g, h)->base;
    EQ(base_of(&w, a1), moved); EQ(base_of(&w, a2), moved); EQ(base_of(&w, a3), moved); EQ(type_of(&w, a2), 0xb);
    EQ(w16_global_discard(g, h), 0);
    CHECK(!present(&w, a1) && !present(&w, a2) && !present(&w, a3));
    EQ(w16_global_realloc(g, h, 0x200, W16_GMEM_MOVEABLE, &r), 0);
    CHECK(present(&w, a1) && present(&w, a3)); EQ(type_of(&w, a2), 0xb);
    EQ(w16_global_free(g, h), 0);
    CHECK(!present(&w, a1) && !present(&w, a2) && !present(&w, a3));
    EQ(w16_sel_free(&w.sel, a3), 0); EQ(w16_sel_free(&w.sel, a2), 0); EQ(w16_sel_free(&w.sel, a1), 0);
    }
    if (part == 5 || !part) {
    /* #5: growing an unlocked discardable block under a budget never
     * discards its own source: it fails and keeps the bytes. */
    w16_global_free_owner(g, 1);                         /* nothing else to discard */
    g->budget = g->committed + 0x2000;
    EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE | W16_GMEM_DISCARDABLE, 0x1000, 2, &h), 0);
    uint8_t *p = w16_global_pointer(g, h, &bytes); p[0] = 0x5a;
    EQ(w16_global_realloc(g, h, 0x2000, 0, &r), 8);
    p = w16_global_pointer(g, h, &bytes); CHECK(p); EQ(p[0], 0x5a); EQ(bytes, 0x1000);
    EQ(w16_global_flags(g, h) & W16_GMEM_DISCARDED, 0);
    EQ(w16_global_free(g, h), 0);
    g->budget = 0;
    }
    if (part == 6 || !part) {
    /* #6: a DOS block whose next LDT entry is taken cannot grow past its
     * selector run; it keeps its selector and stays usable. */
    uint32_t dx_ax; uint16_t blocker;
    EQ(w16_global_dos_alloc(g, 0x10000, 3, &dx_ax), 0);
    uint16_t dos = (uint16_t)dx_ax;
    EQ(w16_sel_alloc(&w.sel, 0x10000, 16, false, true, 3, &blocker), 0);
    EQ(blocker, dos + 8);
    EQ(w16_global_realloc(g, dos, 0x20000, 0, &r), 8);
    EQ(w16_global_size(g, dos), 0x10000);
    EQ(w16_global_lock(g, dos, &far), 0); EQ(far >> 16, dos); CHECK(present(&w, dos));
    EQ(w16_sel_free(&w.sel, blocker), 0);
    EQ(w16_global_realloc(g, dos, 0x20000, 0, &r), 0); EQ(r, dos);   /* now in place */
    EQ(w.sel.entries[W16_SEL_INDEX(dos)].run, 2);
    EQ(w16_global_dos_free(g, dos), 0);
    }
    if (part == 7 || !part) {
    /* review 1442 #1: data block -> code alias A -> data alias B; growing the
     * block past 64 KiB drops A (code is one tile) and B must still follow
     * the block (targets fixed before any alias changes), then go with it. */
    uint16_t blk, ca, da;
    EQ(w16_global_alloc(g, W16_GMEM_MOVEABLE, 0x100, 4, &blk), 0);
    EQ(w16_sel_alias(&w.sel, (uint16_t)(blk + 1), true, &ca), 0);
    EQ(w16_sel_alias(&w.sel, ca, false, &da), 0);
    EQ(w16_global_realloc(g, blk, 0x20000, 0, &r), 0);
    uint16_t head = w16_global_block_of(g, r)->selector;
    CHECK(!present(&w, ca)); EQ(w.sel.entries[W16_SEL_INDEX(ca)].kind, W16_SEL_PLACEHOLDER);
    CHECK(present(&w, da)); EQ(base_of(&w, da), w16_global_block_of(g, r)->base); EQ(type_of(&w, da), 3);
    EQ(w.sel.entries[W16_SEL_INDEX(da)].alias_of, head);           /* flattened to its tile */
    EQ(w16_global_free(g, r), 0);
    CHECK(!present(&w, da)); EQ(w.sel.entries[W16_SEL_INDEX(da)].kind, W16_SEL_PLACEHOLDER);
    EQ(w16_sel_free(&w.sel, da), 0); EQ(w16_sel_free(&w.sel, ca), 0);
    }
    w16_global_free_owner(g, 1);
    EQ(g->live, 0); EQ(w.mock.commit_bytes, 0); EQ(w.sel.used, 16);
}

/* ---- RUN backends ---- */
static void test_run(void)
{
    static struct world w;
    world_init(&w, W16_LDT_CAPACITY, false);
    uint32_t base = commit(&w, 0x2000);
    uint16_t cs, ss;
    EQ(w16_sel_alloc(&w.sel, base, 0x100, true, false, 0, &cs), 0);
    EQ(w16_sel_alloc(&w.sel, base + 0x1000, 0x1000, false, true, 0, &ss), 0);
    static struct ciuki_w32_win16_args script[1];
    script[0].cs = cs; script[0].eip = 0x20; script[0].ss = ss; script[0].esp = 0xff0;
    script[0].event = W32_W16_EXCEPTION; script[0].vector = 13; script[0].error_code = 0x782;
    w.mock.script = script; w.mock.script_count = 1;
    struct ciuki_w32_win16_args a;
    memset(&a, 0, sizeof a);
    a.cs = cs; a.eip = 0x10; a.ss = ss; a.esp = 0xffe; a.ds = ss;
    a.cs = ss;
    EQ(w16_run_real_ops.run(&gate, &a), 87);            /* a data selector as CS */
    a.cs = cs; a.eip = 0x100;
    EQ(w16_run_real_ops.run(&gate, &a), 87);            /* IP past the limit */
    a.eip = 0x10;
    EQ(w16_run_real_ops.run(&gate, &a), 0);
    EQ(a.event, 1); EQ(a.vector, 13); EQ(a.error_code, 0x782); EQ(a.eip, 0x20); EQ(a.header.operation, W32_WIN16); EQ(a.header.size, 92);
    EQ(w16_run_mock_ops.run(&w.mock, &a), 87);          /* script exhausted */
}

/* ---- loader sweep over a directory of NE images ---- */
static const struct w16_export kernel_rows[] = {
    { "KERNEL", "InitTask", 91, W16_EXPORT_STUB, W16_CC_REGISTER, 0, W16_RET_WORD, 0, 0, &impl },
    { "KERNEL", "LoadLibrary", 95, W16_EXPORT_STUB, W16_CC_PASCAL, 4, W16_RET_WORD, 0, 0, &impl },
    { "KERNEL", "", 403, W16_EXPORT_STUB, W16_CC_PASCAL, 4, W16_RET_VOID, 0, 0, &impl },
    { "KERNEL", "", 667, W16_EXPORT_STUB, W16_CC_PASCAL, 4, W16_RET_LONG, 0, 0, &impl },
    { "KERNEL", "", 668, W16_EXPORT_STUB, W16_CC_PASCAL, 4, W16_RET_WORD, 0, 0, &impl },
};
static const struct w16_export user_rows[] = {
    { "USER", "MessageBox", 1, W16_EXPORT_STUB, W16_CC_PASCAL, 12, W16_RET_WORD, 0, 0, &impl },
};
static void sweep(const char *dir)
{
    static struct world w;
    static struct w16_stub_table stubs;
    static struct w16_loader ldr;
    static const struct w16_builtin builtins[] = { { "KERNEL", kernel_rows, 5 }, { "USER", user_rows, 1 } };
    DIR *d = opendir(dir);
    CHECK(d);
    world_init(&w, W16_LDT_CAPACITY, false);
    EQ(w16_stubs_init(&stubs, &w.heap), 0);
    EQ(w16_ldr_init(&ldr, &w.heap, &stubs, builtins, 2, 0, 0), 0);
    uint32_t used = w.sel.used, live = w.heap.live, meta = w.mock.meta_live, loaded = 0, refused = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[1024]; snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        FILE *f = fopen(path, "rb"); CHECK(f);
        static uint8_t buf[1 << 20]; size_t n = fread(buf, 1, sizeof buf, f); fclose(f);
        for (uint32_t flags = 0; flags <= W16_LDR_ALLOW_SELFLOAD; flags++) {
            uint32_t slot; struct w16_load_error err;
            uint32_t r = w16_ldr_load(&ldr, buf, (uint32_t)n, path, flags, &slot, &err);
            if (r) { refused++; CHECK(err.error == r); }
            else { loaded++; EQ(w16_ldr_release(&ldr, slot), 0); }
            EQ(w.sel.used, used); EQ(w.heap.live, live); EQ(w.mock.meta_live, meta);
            /* Truncations and byte flips must never break the invariants. */
            for (uint32_t cut = 0; cut < n && flags == 0; cut += 97) {
                r = w16_ldr_load(&ldr, buf, cut, path, W16_LDR_ALLOW_SELFLOAD, &slot, &err);
                if (!r) EQ(w16_ldr_release(&ldr, slot), 0);
                EQ(w.sel.used, used); EQ(w.heap.live, live);
            }
        }
    }
    closedir(d);
    printf("rt16 sweep: loaded=%u refused=%u\n", loaded, refused);
    CHECK(loaded > 0 && refused > 0);
    w16_ldr_destroy(&ldr); w16_stubs_destroy(&stubs);
    EQ(w.heap.live, 0); EQ(w.mock.meta_live, 0); EQ(w.mock.commit_bytes, 0);
}

int main(int argc, char **argv)
{
    space = calloc(1, W16_MOCK_LINEAR_BYTES);
    CHECK(space);
    const char *only = getenv("RT16_ONLY");      /* one review regression at a time, for old-code checks */
    if (only) { test_review_1025_part(atoi(only)); printf("rt16: part %s checks=%u\n", only, checks); return 0; }
    test_mock_ldt();
    test_selectors(false);
    test_selectors(true);
    unsigned before = gate_calls;
    test_selector_properties(false, W16_LDT_CAPACITY);
    test_selector_properties(true, 256);
    CHECK(gate_calls > before);
    test_exhaustion();
    test_global();
    test_local();
    test_stubs();
    test_run();
    test_review_1025_part(0);
    if (argc > 1) sweep(argv[1]);
    free(space);
    printf("rt16: checks=%u\n", checks);
    return 0;
}
