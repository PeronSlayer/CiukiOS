/* SPDX-License-Identifier: MIT
 * f5-19b (fx-bc-w16rt), lane ldr: NE module instantiation over the selector
 * manager and the global heap (contract §5, §5.1, §5.2, P4).
 *
 * - The f5-19a parser and relocator are used unchanged; every refusal keeps
 *   its rule name (struct w16_load_error.rule).
 * - Every segment gets its global block and selector before any dependency
 *   is loaded, so cyclic imports between DLLs bind to known selectors.
 * - Imports resolve to builtin stubs or constants (thunk16.c) or to the
 *   entries of loaded NE modules (constant entries as FFFFh:value);
 *   a missing module or entry fails the load with the module and the
 *   ordinal or name (§5.1). Name lookups are case-insensitive.
 * - Exported prologs are patched after relocation (P4; Wine ne_segment.c
 *   as reference behaviour): `1E 58 90` / `8C D8 90` become `B8 dgroup`
 *   when the entry's flag bit 1 is set, else `90 90 ..` for exported
 *   entries of MULTIPLEDATA modules.
 * - A failed load releases everything it allocated (selectors, blocks,
 *   stubs stay shared and immutable) and the uses it added to dependencies.
 * - Discardable code is reloaded from the immutable image and relocated
 *   again; data segments are never discarded (§5.1). */
#include "rt16.h"
#include "mixed16.h"

#define BIND_BUILTIN 0x8000u
#define BIND_SLOT(b) ((uint32_t)((b) & 0x3fffu) - 1u)
struct ctx { struct w16_loader *l; uint32_t slot; struct w16_load_error *error; };

static void text_copy(char *dst, uint32_t cap, const uint8_t *src, uint32_t len, bool upper)
{
    uint32_t n = len < cap - 1u ? len : cap - 1u;
    for (uint32_t i = 0; i < n; i++) dst[i] = upper ? w16_upper((char)src[i]) : (char)src[i];
    dst[n] = 0;
}
static bool same_name(const char *a, const uint8_t *b, uint32_t blen)
{
    uint32_t i = 0;
    for (; i < blen; i++) if (!a[i] || w16_upper(a[i]) != w16_upper((char)b[i])) return false;
    return a[i] == 0;
}
static bool same_cstr(const char *a, const char *b)
{
    uint32_t n = 0;
    while (b[n]) n++;
    return same_name(a, (const uint8_t *)b, n);
}
static void set_error(struct w16_load_error *e, uint32_t error, uint32_t rule)
{
    if (e && !e->error) { e->error = error; e->rule = rule; }
}

uint32_t w16_ldr_init(struct w16_loader *l, struct w16_global_heap *heap, struct w16_stub_table *stubs,
                      const struct w16_builtin *builtins, uint32_t builtin_count, w16_open_fn open, void *cookie)
{
    if (!l || !heap || !stubs) return W16_ERROR_INVALID_PARAMETER;
    w16_zero(l, sizeof *l);
    l->heap = heap; l->stubs = stubs; l->builtins = builtins; l->builtin_count = builtin_count;
    l->open = open; l->open_cookie = cookie;
    l->work = heap->mem->meta_alloc(heap->mem_cookie, sizeof *l->work);
    return l->work ? 0 : W16_ERROR_NOT_ENOUGH_MEMORY;
}
static const struct w16_memory_ops *mem(const struct w16_loader *l) { return l->heap->mem; }
static void meta_free(const struct w16_loader *l, void *p) { if (p) mem(l)->meta_free(l->heap->mem_cookie, p); }

uint32_t w16_ldr_find(const struct w16_loader *l, const char *name, uint32_t *slot)
{
    for (uint32_t i = 0; i < W16_MODULES_MAX; i++)
        if (l->modules[i].state != W16_MOD_FREE && !l->releasing[i] && same_cstr(l->modules[i].name, name)) { *slot = i; return 0; }
    return W16_ERROR_MOD_NOT_FOUND;
}
/* fx-inst-win16: KERNEL.GetModuleHandle by name (Wine 10.0
 * dlls/krnl386.exe16/ne_module.c GetModuleHandle16): a module whose name is
 * NAME (the resident-name-table name, compared exactly, then without regard
 * to case: Wine's "Winword 6" quickfix), else the module whose file has the
 * base name NAME names after the last '\', '/' or ':' (case-insensitive,
 * extension kept: "ADOBERSC.DLL" finds the module ADOBERSC.DLL whatever name
 * its .DEF gave). InstallShield 3's loader asks by file name after its
 * LoadLibrary and unloads the library when this answers 0. */
uint32_t w16_ldr_find_loaded(const struct w16_loader *l, const char *name, uint32_t *slot)
{
    if (!w16_ldr_find(l, name, slot)) return 0;
    const char *base = name;
    for (const char *c = name; *c; c++) if (*c == '\\' || *c == '/' || *c == ':') base = c + 1;
    for (uint32_t i = 0; i < W16_MODULES_MAX; i++) {
        if (l->modules[i].state == W16_MOD_FREE || l->releasing[i]) continue;
        const char *file = l->modules[i].path, *name_at = file;
        for (const char *c = file; *c; c++) if (*c == '\\' || *c == '/' || *c == ':') name_at = c + 1;
        if (*name_at && same_cstr(name_at, base)) { *slot = i; return 0; }
    }
    return W16_ERROR_MOD_NOT_FOUND;
}
static int builtin_of(const struct w16_loader *l, const uint8_t *name, uint32_t len)
{
    for (uint32_t i = 0; i < l->builtin_count; i++)
        if (same_name(l->builtins[i].name, name, len)) return (int)i;
    /* KRNL386/KRNL286 are KERNEL's file names (§5 "Dependencies"). */
    if (same_name("KRNL386", name, len) || same_name("KRNL286", name, len))
        for (uint32_t i = 0; i < l->builtin_count; i++) if (same_cstr(l->builtins[i].name, "KERNEL")) return (int)i;
    return -1;
}

/* ---- entries ---- */
static uint32_t entry_far(const struct w16_module *m, uint16_t ordinal, uint32_t *far)
{
    const struct ne_image *n = m->image;
    if (!ordinal || ordinal > n->entry_count) return W16_ERROR_PROC_NOT_FOUND;
    const struct ne_entry *e = &n->entries[ordinal - 1];
    if (e->kind == NE_UNUSED) return W16_ERROR_PROC_NOT_FOUND;
    if (e->kind == NE_CONSTANT) { *far = w16_far(0xffffu, e->offset); return 0; }
    *far = w16_far(m->seg_selector[e->segment - 1], e->offset);
    return 0;
}
static uint16_t ordinal_of(const struct w16_module *m, const uint8_t *name, uint32_t len)
{
    const struct ne_image *n = m->image;
    if (len > 1 && name[0] == '#') {
        uint32_t v = 0;
        for (uint32_t i = 1; i < len; i++) { if (name[i] < '0' || name[i] > '9') return 0; v = v * 10u + (name[i] - '0'); if (v > 0xffffu) return 0; }
        return (uint16_t)v;
    }
    for (uint32_t i = 0; i < n->name_count; i++) {
        const struct ne_name *x = &n->names[i];
        if (!x->ordinal || x->text.length != len) continue;
        uint32_t k = 0;
        for (; k < len; k++) if (w16_upper((char)n->bytes[x->text.offset + k]) != w16_upper((char)name[k])) break;
        if (k == len) return x->ordinal;
    }
    return 0;
}
uint32_t w16_ldr_entry(const struct w16_loader *l, uint32_t slot, uint16_t ordinal, uint32_t *farptr)
{
    if (slot >= W16_MODULES_MAX || l->modules[slot].state == W16_MOD_FREE) return W16_ERROR_INVALID_HANDLE;
    return entry_far(&l->modules[slot], ordinal, farptr);
}
uint32_t w16_ldr_proc(const struct w16_loader *l, uint32_t slot, const char *name, uint32_t *farptr)
{
    uint32_t len = 0;
    if (slot >= W16_MODULES_MAX || l->modules[slot].state == W16_MOD_FREE || !name) return W16_ERROR_INVALID_HANDLE;
    while (name[len]) len++;
    uint16_t ordinal = ordinal_of(&l->modules[slot], (const uint8_t *)name, len);
    return ordinal ? entry_far(&l->modules[slot], ordinal, farptr) : W16_ERROR_PROC_NOT_FOUND;
}

/* ---- relocation binding ---- */
static int resolve_fail(struct ctx *c, const struct ne_image *n, uint16_t module, uint16_t ordinal, struct ne_string name)
{
    if (c->error && !c->error->error) {     /* the failing import, named (§5.1) */
        c->error->module_index = module; c->error->ordinal = ordinal;
        text_copy(c->error->module, W16_MODULE_NAME, n->bytes + n->modules[module - 1].offset, n->modules[module - 1].length, true);
        text_copy(c->error->name, W16_EXPORT_NAME_MAX, n->bytes + name.offset, name.length, false);
    }
    return -1;
}
static int resolve(void *arg, const struct ne_image *n, uint16_t module, uint16_t ordinal,
                   struct ne_string name, struct ne_address *out)
{
    struct ctx *c = arg;
    struct w16_module *m = &c->l->modules[c->slot];
    uint32_t far = 0;
    uint16_t b = m->bindings[module - 1];
    if (b & BIND_BUILTIN) {
        const struct w16_builtin *bi = &c->l->builtins[b & ~BIND_BUILTIN];
        const struct w16_export *x = w16_exports_find(bi->exports, bi->count, ordinal,
                                                      (const char *)n->bytes + name.offset, name.length);
        if (!x && (c->l->dynalink & W16_LDR_UNDEFINED_DYNALINK)) {
            if (w16_stubs_bind_undefined(c->l->stubs, b, ordinal, &far)) return resolve_fail(c, n, module, ordinal, name);
            c->l->undefined_imports++;
        } else if (!x || w16_stubs_bind(c->l->stubs, (uint16_t)(b & ~BIND_BUILTIN), x, &far))
            return resolve_fail(c, n, module, ordinal, name);
    } else {
        const struct w16_module *t = &c->l->modules[BIND_SLOT(b)];
        uint16_t o = ordinal ? ordinal : ordinal_of(t, n->bytes + name.offset, name.length);
        /* An invalid ordinal stays a load refusal; a name nothing exports is
         * Windows' undefined dynalink (KB Q94952 distinguishes the two). */
        if (!o && !ordinal && (c->l->dynalink & W16_LDR_UNDEFINED_DYNALINK)) {
            if (w16_stubs_bind_undefined(c->l->stubs, b, 0, &far)) return resolve_fail(c, n, module, ordinal, name);
            c->l->undefined_imports++;
        } else if (!o || entry_far(t, o, &far)) return resolve_fail(c, n, module, ordinal, name);
    }
    out->selector = (uint16_t)(far >> 16); out->offset = far & 0xffffu;
    return 0;
}

/* A store of every segment for the relocator; discarded or absent segments
 * are represented by the scratch buffer (only their selectors are read). */
static struct ne_buffer *make_store(struct w16_loader *l, struct w16_module *m, uint8_t **scratch)
{
    uint32_t count = m->image->segment_count, bytes;
    struct ne_buffer *store = mem(l)->meta_alloc(l->heap->mem_cookie, (count ? count : 1u) * sizeof *store);
    *scratch = mem(l)->meta_alloc(l->heap->mem_cookie, NE_SEGMENT_BYTES);
    if (!store || !*scratch) { meta_free(l, store); meta_free(l, *scratch); return 0; }
    for (uint32_t i = 0; i < count; i++) {
        uint8_t *p = m->seg_state[i] == W16_SEG_LOADED ? w16_global_pointer(l->heap, m->seg_handle[i], &bytes) : 0;
        store[i].bytes = p ? p : *scratch;
        store[i].size = p ? bytes : NE_SEGMENT_BYTES;
        store[i].selector = m->seg_selector[i];
        /* fx-inst-win16: a segment the self-loader has not allocated yet
         * has hSeg 0; Wine's fixups use SEL(hSeg) = 1 for it. */
        if (!store[i].selector && m->selfload && m->state == W16_MOD_LOADING) store[i].selector = 1;
    }
    return store;
}
static uint32_t load_and_relocate(struct w16_loader *l, uint32_t slot, uint16_t segno, struct ne_buffer *store,
                                  struct w16_load_error *error)
{
    struct w16_module *m = &l->modules[slot];
    struct ne_error ne;
    struct ctx c = { l, slot, error };
    if (ne_load_segment_ex(m->image, segno, store[segno - 1], m->policy, &ne) ||
        ne_relocate_segment_ex(m->image, segno, store, m->image->segment_count, resolve, &c, l->work, m->policy, &ne)) {
        set_error(error, ne.rule == NE_IMPORT_MISSING ? W16_ERROR_PROC_NOT_FOUND : W16_ERROR_BAD_FORMAT, ne.rule);
        if (error) error->segment = segno;
        return error ? error->error : W16_ERROR_BAD_FORMAT;
    }
    return 0;
}

uint32_t w16_ldr_patch_prologs(struct w16_loader *l, uint32_t slot, uint16_t segno)
{
    struct w16_module *m = &l->modules[slot];
    const struct ne_image *n = m->image;
    uint32_t bytes;
    if (!segno || segno > n->segment_count || (n->segments[segno - 1].flags & NE_SEG_DATA)) return W16_ERROR_INVALID_PARAMETER;
    uint8_t *code = w16_global_pointer(l->heap, m->seg_handle[segno - 1], &bytes);
    if (!code) return W16_ERROR_INVALID_HANDLE;
    uint16_t dgroup = m->dgroup ? m->seg_selector[m->dgroup - 1] : 0;
    for (uint32_t k = 0; k < n->entry_count; k++) {
        const struct ne_entry *e = &n->entries[k];
        if ((e->kind != NE_FIXED && e->kind != NE_MOVABLE) || e->segment != segno || (uint32_t)e->offset + 3u > bytes) continue;
        uint8_t *p = code + e->offset;
        if (!((p[0] == 0x1e && p[1] == 0x58 && p[2] == 0x90) || (p[0] == 0x8c && p[1] == 0xd8 && p[2] == 0x90))) continue;
        if (e->flags & W16_ENTRY_FLAG_SINGLE_DATA) {
            if (!dgroup) continue;
            p[0] = W16_PROLOG_MOV_AX_IMM; w16_put16(p + 1, dgroup);
        } else if (m->data_model == 2u && (e->flags & W16_ENTRY_FLAG_EXPORTED)) {
            p[0] = W16_PROLOG_NOP; p[1] = W16_PROLOG_NOP;
        }
    }
    return 0;
}

/* ---- load / release ---- */
static void destroy(struct w16_loader *l, uint32_t slot)
{
    struct w16_module *m = &l->modules[slot];
    if (m->handle) {
        for (uint32_t i = 1; i < W16_TASKS_MAX; i++) if (m->instance[i]) w16_global_free(l->heap, m->instance[i]);
        w16_global_free_owner(l->heap, m->handle);
    } else {
        for (uint32_t i = 0; m->image && i < m->image->segment_count; i++)
            if (m->seg_handle[i]) w16_global_free(l->heap, m->seg_handle[i]);
    }
    meta_free(l, m->bindings);
    meta_free(l, m->res_handle);
    meta_free(l, m->res_usage);
    meta_free(l, m->image);
    w16_zero(m, sizeof *m);
}
/* Module lifetimes (review 1514). Every import of an NE module is a
 * counted use, cycle back edges included, so a module's usage is its
 * outside uses (tasks, LoadLibrary, LoadModule) plus its incoming import
 * edges. When a release leaves a module in use, its strongly connected
 * component (the modules that import it, directly or not, and that it
 * imports) is collected as a unit if nothing outside the component uses
 * any member: every member's usage equals the edges into it from members.
 * A collected component releases its imports of outside modules, then all
 * members are destroyed. Cycles of any length unload with their last
 * outside use; a cycle held from outside keeps every member and every
 * import of every member. `releasing[]` marks members being collected. */
typedef uint8_t module_set[W16_MODULES_MAX / 8u];
static inline bool in_set(const uint8_t *s, uint32_t k) { return (s[k / 8] >> (k % 8)) & 1u; }
static inline void add_set(uint8_t *s, uint32_t k) { s[k / 8] |= (uint8_t)(1u << (k % 8)); }
static bool live_module(const struct w16_loader *l, uint32_t k)
{
    return l->modules[k].state != W16_MOD_FREE && !l->releasing[k] && l->modules[k].bindings;
}
static uint32_t edge_target(const struct w16_module *m, uint32_t i)
{
    uint16_t b = m->bindings[i];
    return !b || (b & BIND_BUILTIN) ? UINT32_MAX : BIND_SLOT(b);
}
/* Modules reachable from `start` along import edges (forward) or reaching
 * it (backward). */
static void reach(const struct w16_loader *l, uint32_t start, bool forward, uint8_t *out)
{
    uint32_t stack[W16_MODULES_MAX], top = 0;
    w16_zero(out, sizeof(module_set));
    add_set(out, start); stack[top++] = start;
    while (top) {
        uint32_t k = stack[--top];
        for (uint32_t j = 0; j < W16_MODULES_MAX; j++) {
            if (in_set(out, j) || !live_module(l, j)) continue;
            const struct w16_module *from = &l->modules[forward ? k : j];
            uint32_t to = forward ? j : k;
            for (uint32_t i = 0; i < from->image->module_count; i++)
                if (edge_target(from, i) == to) { add_set(out, j); stack[top++] = j; break; }
        }
    }
}
static void collect(struct w16_loader *l, const uint8_t *component)
{
    for (uint32_t k = 0; k < W16_MODULES_MAX; k++) if (in_set(component, k)) l->releasing[k] = 1;
    /* Windows order: a DLL's WEP runs when it is freed, before the DLLs it
     * imports are released. Members are marked first, so a WEP that loads
     * or frees modules never reaches a member being collected. */
    if (l->retire)
        for (uint32_t k = 0; k < W16_MODULES_MAX; k++) if (in_set(component, k)) l->retire(l->retire_cookie, k);
    for (uint32_t k = 0; k < W16_MODULES_MAX; k++) {
        if (!in_set(component, k)) continue;
        const struct w16_module *m = &l->modules[k];
        for (uint32_t i = 0; i < m->image->module_count; i++) {
            uint32_t t = edge_target(m, i);
            if (t != UINT32_MAX && !in_set(component, t)) w16_ldr_release(l, t);
        }
    }
    for (uint32_t k = 0; k < W16_MODULES_MAX; k++)
        if (in_set(component, k)) { destroy(l, k); l->releasing[k] = 0; }
}
uint32_t w16_ldr_release(struct w16_loader *l, uint32_t slot)
{
    if (!l || slot >= W16_MODULES_MAX || !live_module(l, slot) || !l->modules[slot].usage) return 0;
    struct w16_module *m = &l->modules[slot];
    module_set component, forward, backward;
    w16_zero(component, sizeof component);
    if (--m->usage) {
        reach(l, slot, true, forward);
        reach(l, slot, false, backward);
        for (uint32_t k = 0; k < sizeof component; k++) component[k] = (uint8_t)(forward[k] & backward[k]);
        for (uint32_t k = 0; k < W16_MODULES_MAX; k++) {
            if (!in_set(component, k)) continue;
            uint32_t inside = 0;
            for (uint32_t j = 0; j < W16_MODULES_MAX; j++) {
                if (!in_set(component, j)) continue;
                const struct w16_module *from = &l->modules[j];
                for (uint32_t i = 0; i < from->image->module_count; i++) inside += edge_target(from, i) == k;
            }
            if (l->modules[k].usage != inside) return m->usage;   /* used from outside: kept */
        }
    } else add_set(component, slot);
    collect(l, component);
    return 0;
}
void w16_ldr_destroy(struct w16_loader *l)
{
    if (!l || !l->heap) return;
    for (uint32_t i = 0; i < W16_MODULES_MAX; i++) if (l->modules[i].state != W16_MOD_FREE) destroy(l, i);
    meta_free(l, l->work);
    w16_zero(l, sizeof *l);
}

/* fx-inst-win16: the module database is the Windows in-memory module table
 * that Wine 10.0 dlls/krnl386.exe16/ne_module.c build_module() creates (and
 * NE_LoadDLLs completes): the 40h-byte NE header, then the segment table in
 * 10-byte entries {filepos, size, flags, minsize, hSeg}, the resource,
 * resident-name, module-reference (module handles once bound) and
 * imported-name tables, the entry table converted to bundles
 * (build_bundle_data) and the OFSTRUCT file information. The header's
 * near pointers name these tables; 02h is the usage count, 08h the DGROUP
 * segment entry, 0Ah the OFSTRUCT. Self-loaders read and write it through
 * the module handle (DS = hModule; segment table at [22h], cseg at [1Ch]).
 * Only Windows' own layout is kept: Wine's extra fields after 40h are not. */
#define DB_HEADER 0x40u
#define DB_SEGMENT 10u
static uint16_t raw16(const struct ne_image *n, uint32_t at) { return w16_get16(n->bytes + n->ne_offset + at); }
/* build_bundle_data: {first, last, next} bundles of 5-byte {type, flags,
 * segnum, offs} entries; skipped ordinals start a new bundle. */
static uint32_t bundles(uint8_t *db, uint32_t at, uint32_t limit, const uint8_t *t, uint32_t length)
{
    uint32_t bundle = at, entry = at + 6u, i = 0;
    uint16_t first = 0, last = 0;
    if (entry > limit) return 0;
    w16_zero(db + at, 6);
    while (i < length) {
        uint8_t count = t[i++], type;
        if (!count) break;
        if (i >= length) return 0;
        type = t[i++];
        if (type) {
            last = (uint16_t)(last + count);
            for (uint32_t k = 0; k < count; k++) {
                uint8_t flags, segment; uint16_t offset;
                if (type == 0xffu) {
                    if (i + 6u > length) return 0;
                    flags = t[i]; segment = t[i + 3]; offset = w16_get16(t + i + 4); i += 6u;
                } else {
                    if (i + 3u > length) return 0;
                    flags = t[i]; segment = type; offset = w16_get16(t + i + 1); i += 3u;
                }
                if (entry + 5u > limit) return 0;
                db[entry] = type; db[entry + 1] = flags; db[entry + 2] = segment; w16_put16(db + entry + 3, offset);
                entry += 5u;
            }
        } else if (first == last) {
            first = (uint16_t)(first + count); last = (uint16_t)(last + count);
        } else {
            if (entry + 6u > limit) return 0;
            w16_put16(db + bundle, first); w16_put16(db + bundle + 2, last); w16_put16(db + bundle + 4, (uint16_t)entry);
            bundle = entry; first = last = (uint16_t)(last + count); entry += 6u;
            w16_zero(db + bundle, 6);
        }
    }
    w16_put16(db + bundle, first); w16_put16(db + bundle + 2, last); w16_put16(db + bundle + 4, 0);
    return entry;
}
static uint32_t module_db(struct w16_loader *l, struct w16_module *m)
{
    const struct ne_image *n = m->image;
    const uint8_t *h = n->bytes + n->ne_offset;
    uint32_t avail = n->size - n->ne_offset, bytes;
    uint32_t cseg = raw16(n, 0x1c), cmod = raw16(n, 0x1e), segtab = raw16(n, 0x22), rsrc = raw16(n, 0x24),
             res = raw16(n, 0x26), mod = raw16(n, 0x28), imp = raw16(n, 0x2a), ent = raw16(n, 0x04),
             cbent = raw16(n, 0x06), cmovent = raw16(n, 0x30), path = 0;
    if (cseg != n->segment_count || cmod != n->module_count || segtab + cseg * 8u > avail || res > avail ||
        mod < res || mod > avail || imp > avail || ent < imp || ent + cbent > avail || mod + cmod * 2u > avail)
        return W16_ERROR_BAD_FORMAT;
    uint32_t rsrc_bytes = rsrc < res ? res - rsrc : 0;
    uint32_t spare = cbent > cmovent * 6u ? 2u * (cbent - cmovent * 6u) : 0;
    while (m->path[path]) path++;
    uint32_t size = DB_HEADER + cseg * DB_SEGMENT + rsrc_bytes + (mod - res) + cmod * 2u + (ent - imp) +
                    cbent + 6u + spare + 8u + path + 1u;
    if (size > 0xfff0u) return W16_ERROR_BAD_FORMAT;
    uint32_t e = w16_global_alloc(l->heap, W16_GMEM_FIXED | W16_GMEM_ZEROINIT, size, 0, &m->handle);
    if (e) return e;
    uint8_t *db = w16_global_pointer(l->heap, m->handle, &bytes);
    w16_global_block_of(l->heap, m->handle)->owner = m->handle;   /* FarSetOwner16(hModule, hModule) */
    w16_zero(db, size);
    w16_copy(db, h, DB_HEADER);
    w16_put16(db + 0x02, 0);                                        /* count */
    if (!(n->flags & NE_MODULE_LIBRARY) && raw16(n, 0x12) < 0x1400u) w16_put16(db + 0x12, 0x1400u);
    w16_put16(db + 0x0c, (uint16_t)(raw16(n, 0x0c) & ~(0x0020u | 0x0010u)));  /* ~(BUILTIN|WIN32) */
    uint32_t at = DB_HEADER;
    m->db_segtab = (uint16_t)at; w16_put16(db + 0x22, (uint16_t)at);
    for (uint32_t i = 0; i < cseg; i++, at += DB_SEGMENT) w16_copy(db + at, h + segtab + i * 8u, 8);
    w16_put16(db + 0x24, (uint16_t)(rsrc_bytes ? at : 0));
    if (rsrc_bytes) { w16_copy(db + at, h + rsrc, rsrc_bytes); at += rsrc_bytes; }
    w16_put16(db + 0x26, (uint16_t)at); w16_copy(db + at, h + res, mod - res); at += mod - res;
    m->db_modtab = (uint16_t)(cmod ? at : 0); w16_put16(db + 0x28, m->db_modtab);
    if (cmod) { w16_copy(db + at, h + mod, cmod * 2u); at += cmod * 2u; }
    w16_put16(db + 0x2a, (uint16_t)at); w16_copy(db + at, h + imp, ent - imp); at += ent - imp;
    w16_put16(db + 0x04, (uint16_t)at);
    uint32_t limit = at + cbent + 6u + spare;
    if (!bundles(db, at, limit, h + ent, cbent)) return W16_ERROR_BAD_FORMAT;
    at = limit;
    w16_put16(db + 0x0a, (uint16_t)at);                              /* OFSTRUCT */
    db[at] = (uint8_t)(8u + path); db[at + 1] = 1;                   /* cBytes, fFixedDisk */
    w16_copy(db + at + 8, m->path, path); at += 8u + path + 1u;
    w16_put16(db + 0x08, (uint16_t)(m->dgroup ? m->db_segtab + (m->dgroup - 1u) * DB_SEGMENT : 0));
    w16_put16(db + 0x06, 0); w16_put16(db + 0x38, 0); w16_put16(db + 0x3a, 0);
    m->db_bytes = (uint16_t)at;
    return 0;
}
/* The handles the loader knows, written into the database: each segment's
 * hSeg with ALLOCATED/LOADED (NE_CreateSegment, NE_LoadSegment) and each
 * module reference as the bound module's handle (NE_LoadDLLs). */
uint32_t w16_ldr_db_sync(struct w16_loader *l, uint32_t slot)
{
    struct w16_module *m;
    uint32_t bytes;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE) return W16_ERROR_INVALID_HANDLE;
    uint8_t *db = w16_global_pointer(l->heap, m->handle, &bytes);
    if (!db || bytes < m->db_bytes) return W16_ERROR_INVALID_HANDLE;
    w16_put16(db + 0x02, m->usage);
    for (uint32_t i = 0; i < m->image->segment_count; i++) {
        uint8_t *e = db + m->db_segtab + i * DB_SEGMENT;
        uint16_t flags = w16_get16(e + 4);
        if (m->seg_handle[i]) flags |= W16_NE_SEG_ALLOCATED;
        if (m->seg_state[i] == W16_SEG_LOADED) flags |= W16_NE_SEG_LOADED;
        w16_put16(e + 4, flags);
        if (m->seg_handle[i]) w16_put16(e + 8, m->seg_handle[i]);
    }
    for (uint32_t j = 0; m->db_modtab && m->bindings && j < m->image->module_count; j++) {
        uint16_t b = m->bindings[j], handle = 0;
        if (b & BIND_BUILTIN) handle = (uint16_t)(W16_BUILTIN_HANDLE + (b & ~BIND_BUILTIN));
        else if (b && BIND_SLOT(b) < W16_MODULES_MAX) handle = l->modules[BIND_SLOT(b)].handle;
        if (handle) w16_put16(db + m->db_modtab + j * 2u, handle);
    }
    return 0;
}
uint32_t w16_ldr_db_segment(struct w16_loader *l, uint32_t slot, uint16_t segno, uint16_t *handle, uint16_t *flags,
                            int write)
{
    struct w16_module *m;
    uint32_t bytes;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE ||
        !segno || segno > m->image->segment_count) return W16_ERROR_INVALID_HANDLE;
    uint8_t *db = w16_global_pointer(l->heap, m->handle, &bytes);
    if (!db || bytes < m->db_bytes) return W16_ERROR_INVALID_HANDLE;
    uint8_t *e = db + m->db_segtab + (segno - 1u) * DB_SEGMENT;
    if (write) { w16_put16(e + 8, *handle); w16_put16(e + 4, *flags); return 0; }
    if (handle) *handle = w16_get16(e + 8);
    if (flags) *flags = w16_get16(e + 4);
    return 0;
}
static uint32_t segments(struct w16_loader *l, struct w16_module *m)
{
    const struct ne_image *n = m->image;
    for (uint32_t i = 0; i < n->segment_count; i++) {
        const struct ne_segment *s = &n->segments[i];
        bool data = (s->flags & NE_SEG_DATA) != 0;
        /* fx-inst-win16, Wine 10.0 ne_segment.c NE_CreateSegment: "selfloader
         * allocates segment itself" for every segment but the first. */
        if (m->selfload && i) continue;
        uint32_t bytes = (m->dgroup == i + 1u) ? n->autodata_bytes : s->allocation;
        uint16_t flags = (uint16_t)(((s->flags & NE_SEG_MOVABLE) ? W16_GMEM_MOVEABLE : 0) |
                                    ((s->flags & (NE_SEG_MOVABLE | NE_SEG_DISCARDABLE)) == (NE_SEG_MOVABLE | NE_SEG_DISCARDABLE) && !data ? W16_GMEM_DISCARDABLE : 0));
        uint8_t kind = (uint8_t)(data ? ((m->dgroup == i + 1u ? W16_GBLOCK_DGROUP : 0) | ((s->flags & NE_SEG_READONLY) ? W16_GBLOCK_READONLY : 0))
                                      : W16_GBLOCK_CODE);
        uint32_t e = w16_global_alloc_ex(l->heap, flags, bytes ? bytes : 1u, m->handle, kind, &m->seg_handle[i]);
        if (e) return e;
        m->seg_selector[i] = W16_GLOBAL_SELECTOR_OF(m->seg_handle[i]);
        if (s->flags & NE_SEG_FLAG_32BIT) {
            e = w16_sel_width(l->heap->sel, m->seg_selector[i], true);
            if (e) return e;
        }
    }
    if (m->dgroup) m->instance[0] = m->seg_handle[m->dgroup - 1];
    return 0;
}
static uint32_t bind_modules(struct w16_loader *l, uint32_t slot, struct w16_load_error *error, uint32_t *bound)
{
    const struct ne_image *n = l->modules[slot].image;
    for (uint32_t i = 0; i < n->module_count; i++) {
        const uint8_t *name = n->bytes + n->modules[i].offset;
        uint32_t len = n->modules[i].length, dep;
        char text[W16_MODULE_NAME];
        int b = builtin_of(l, name, len);
        *bound = i;
        if (b >= 0) { l->modules[slot].bindings[i] = (uint16_t)(BIND_BUILTIN | (uint32_t)b); continue; }
        text_copy(text, sizeof text, name, len, true);
        if (len < W16_MODULE_NAME && !w16_ldr_find(l, text, &dep)) {
            /* Counted even when it closes a cycle with a module still
             * loading: release collects whole components (review 1514). */
            l->modules[dep].usage++;
        } else {
            const uint8_t *bytes = 0; uint32_t size = 0; char path[W16_MODULE_PATH];
            struct w16_load_error sub;
            w16_zero(&sub, sizeof sub);
            path[0] = 0;
            if (len >= W16_MODULE_NAME || !l->open || l->open(l->open_cookie, text, &bytes, &size, path, sizeof path) || !bytes) {
                set_error(error, W16_ERROR_MOD_NOT_FOUND, NE_IMPORT_MISSING);
                if (error) { error->module_index = (uint16_t)(i + 1u); text_copy(error->module, W16_MODULE_NAME, name, len, true); }
                return W16_ERROR_MOD_NOT_FOUND;
            }
            uint32_t e = w16_ldr_load(l, bytes, size, path, l->modules[slot].policy, &dep, &sub);
            if (e) {
                if (error && !error->error) { *error = sub; if (!error->module_index) error->module_index = (uint16_t)(i + 1u); }
                return e;
            }
        }
        l->modules[slot].bindings[i] = (uint16_t)(dep + 1u);
        /* fx-inst-win16: Wine NE_LoadDLLs runs a self-loading DLL's loader
         * before the importer's fixups; this loader relocates synchronously
         * without guest code, so an implicit import of a self-loading DLL
         * is refused by name (LoadLibrary of one is served by the host). */
        if (l->modules[dep].state == W16_MOD_SELFLOAD) {
            *bound = i + 1u;
            set_error(error, W16_ERROR_NOT_SUPPORTED, NE_SELFLOAD);
            if (error) { error->module_index = (uint16_t)(i + 1u); text_copy(error->module, W16_MODULE_NAME, name, len, true); }
            return W16_ERROR_NOT_SUPPORTED;
        }
    }
    *bound = n->module_count;
    return 0;
}

/* A failed load (at any depth) undoes its whole transaction before any
 * module is freed (review 1522): every module created since it started
 * (itself, the dependencies it loaded, their cycles) leaves the live set
 * first, then their imports of modules older than the transaction are
 * released through the ordinary path (an ancestor still loading keeps its
 * own pending use; an older module may be collected), then all of them are
 * destroyed. No module older than the transaction can import one created
 * in it, so nothing outside keeps a reference into a freed module. */
static void rollback(struct w16_loader *l, uint32_t since)
{
    bool in_t[W16_MODULES_MAX];
    for (uint32_t k = 0; k < W16_MODULES_MAX; k++) {
        in_t[k] = l->modules[k].state != W16_MOD_FREE && l->born[k] >= since;
        if (in_t[k]) l->releasing[k] = 1;
    }
    for (uint32_t k = 0; k < W16_MODULES_MAX; k++) {
        const struct w16_module *m = &l->modules[k];
        if (!in_t[k] || !m->bindings) continue;
        for (uint32_t i = 0; i < m->image->module_count; i++) {
            uint32_t t = edge_target(m, i);
            if (t != UINT32_MAX && !in_t[t]) w16_ldr_release(l, t);
        }
    }
    for (uint32_t k = 0; k < W16_MODULES_MAX; k++)
        if (in_t[k]) { destroy(l, k); l->releasing[k] = 0; l->born[k] = 0; }
}
uint32_t w16_ldr_load(struct w16_loader *l, const uint8_t *bytes, uint32_t size, const char *path,
                      uint32_t flags, uint32_t *slot_out, struct w16_load_error *error)
{
    struct ne_error ne;
    struct w16_module *m;
    uint32_t slot = W16_MODULES_MAX, e, bound = 0;
    if (error) w16_zero(error, sizeof *error);
    if (!l || !bytes || !slot_out) return W16_ERROR_INVALID_PARAMETER;
    if (l->depth >= W16_MODULES_MAX) { set_error(error, W16_ERROR_NOT_ENOUGH_MEMORY, NE_LIMIT); return W16_ERROR_NOT_ENOUGH_MEMORY; }
    struct ne_image *image = mem(l)->meta_alloc(l->heap->mem_cookie, sizeof *image);
    if (!image) return W16_ERROR_NOT_ENOUGH_MEMORY;
    if (ne_parse(bytes, size, image, &ne) ||
        ne_load_policy_ex(image, ((flags & W16_LDR_ALLOW_SELFLOAD) ? NE_POLICY_SELFLOAD : 0) | ((flags & W16_LDR_ALLOW_USE32) ? NE_POLICY_USE32 : 0) |
                         ((flags & W16_LDR_ALLOW_OSFIXUP) ? NE_POLICY_OSFIXUP : 0), &ne)) {
        meta_free(l, image);
        set_error(error, W16_ERROR_BAD_FORMAT, ne.rule);
        return W16_ERROR_BAD_FORMAT;
    }
    char name[W16_MODULE_NAME] = { 0 };
    for (uint32_t i = 0; i < image->name_count; i++)
        if (!image->names[i].nonresident && !image->names[i].ordinal) {
            text_copy(name, sizeof name, bytes + image->names[i].text.offset, image->names[i].text.length, true);
            break;
        }
    if (name[0] && !w16_ldr_find(l, name, &slot)) {
        meta_free(l, image);
        l->modules[slot].usage++;
        *slot_out = slot;
        return 0;
    }
    for (slot = 0; slot < W16_MODULES_MAX && l->modules[slot].state != W16_MOD_FREE; slot++) {}
    uint32_t since = ++l->births;                /* this transaction's first creation */
    if (slot == W16_MODULES_MAX) { meta_free(l, image); set_error(error, W16_ERROR_NOT_ENOUGH_MEMORY, NE_LIMIT); return W16_ERROR_NOT_ENOUGH_MEMORY; }
    m = &l->modules[slot];
    w16_zero(m, sizeof *m);
    l->born[slot] = since;
    m->state = W16_MOD_LOADING; m->usage = 1; m->image = image; m->bytes = bytes; m->size = size;
    m->data_model = (uint8_t)(image->flags & NE_MODULE_DATA_MASK);
    m->library = (image->flags & NE_MODULE_LIBRARY) != 0;
    m->selfload = image->selfload_state != 0;
    m->policy = (m->selfload ? NE_POLICY_SELFLOAD : 0) | ((flags & W16_LDR_ALLOW_USE32) ? NE_POLICY_USE32 : 0) |
                ((flags & W16_LDR_ALLOW_OSFIXUP) ? NE_POLICY_OSFIXUP : 0);
    m->dgroup = m->data_model ? image->autodata : 0;
    for (uint32_t i = 0; i < W16_MODULE_NAME - 1u && name[i]; i++) m->name[i] = name[i];
    if (path) for (uint32_t i = 0; i < W16_MODULE_PATH - 1u && path[i]; i++) m->path[i] = path[i];
    m->bindings = mem(l)->meta_alloc(l->heap->mem_cookie, (image->module_count ? image->module_count : 1u) * sizeof(uint16_t));
    if (!m->bindings) { e = W16_ERROR_NOT_ENOUGH_MEMORY; goto fail; }
    {
        uint32_t resources = image->resource_count ? image->resource_count : 1u;
        m->res_handle = mem(l)->meta_alloc(l->heap->mem_cookie, resources * sizeof(uint16_t));
        m->res_usage = mem(l)->meta_alloc(l->heap->mem_cookie, resources * sizeof(uint16_t));
        if (!m->res_handle || !m->res_usage) { e = W16_ERROR_NOT_ENOUGH_MEMORY; goto fail; }      /* meta_alloc zeroes */
    }
    if ((e = module_db(l, m)) || (e = segments(l, m))) { set_error(error, e, NE_OK); goto fail; }
    l->depth++;
    e = bind_modules(l, slot, error, &bound);
    l->depth--;
    if (e) goto fail;
    {
        uint8_t *scratch;
        uint32_t loaded = m->selfload ? 1u : image->segment_count;
        for (uint32_t i = 0; i < loaded; i++) m->seg_state[i] = W16_SEG_LOADED;
        struct ne_buffer *store = make_store(l, m, &scratch);
        if (!store) { e = W16_ERROR_NOT_ENOUGH_MEMORY; goto fail; }
        for (uint32_t i = 0; i < loaded && !e; i++) e = load_and_relocate(l, slot, (uint16_t)(i + 1u), store, error);
        meta_free(l, store); meta_free(l, scratch);
        if (e) goto fail;
        for (uint32_t i = 0; i < loaded; i++)
            if (!(image->segments[i].flags & NE_SEG_DATA)) w16_ldr_patch_prologs(l, slot, (uint16_t)(i + 1u));
    }
    if (m->selfload) {
        /* Segment 1 holds the self-load table: MyAlloc (KERNEL.668),
         * EntryAddrProc (KERNEL.667) and SetOwner (KERNEL.403) are written
         * as far pointers to KERNEL's stubs (P4). */
        static const uint16_t ord[3] = { 668, 667, 403 };
        static const uint16_t at[3] = { W16_SELFLOAD_MY_ALLOC, W16_SELFLOAD_ENTRY_ADDR_PROC, W16_SELFLOAD_SET_OWNER };
        uint32_t seg_bytes;
        uint8_t *seg1 = w16_global_pointer(l->heap, m->seg_handle[0], &seg_bytes);
        int k = builtin_of(l, (const uint8_t *)"KERNEL", 6);
        for (uint32_t i = 0; i < 3; i++) {
            const struct w16_export *x = k >= 0 ? w16_exports_find(l->builtins[k].exports, l->builtins[k].count, ord[i], "", 0) : 0;
            uint32_t far;
            if (!x || !seg1 || seg_bytes < NE_SELFLOAD_BYTES || w16_stubs_bind(l->stubs, (uint16_t)k, x, &far)) {
                e = W16_ERROR_PROC_NOT_FOUND; set_error(error, e, NE_SELFLOAD);
                if (error) { error->ordinal = ord[i]; text_copy(error->module, W16_MODULE_NAME, (const uint8_t *)"KERNEL", 6, false); }
                goto fail;
            }
            w16_put16(seg1 + at[i], (uint16_t)far); w16_put16(seg1 + at[i] + 2, (uint16_t)(far >> 16));
        }
        m->state = W16_MOD_SELFLOAD;
    } else m->state = W16_MOD_READY;
    m->instances = m->dgroup ? 1 : 0;
    w16_ldr_db_sync(l, slot);
    *slot_out = slot;
    return 0;
fail:
    set_error(error, e, NE_OK);
    rollback(l, since);
    return e;
}

/* ---- instances ---- */
uint32_t w16_ldr_new_instance(struct w16_loader *l, uint32_t slot, uint16_t *instance)
{
    struct w16_module *m;
    uint32_t e, k, bytes;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state != W16_MOD_READY || !instance) return W16_ERROR_INVALID_HANDLE;
    if (!m->dgroup) { *instance = m->handle; return 0; }
    if (m->data_model != 2u) { *instance = m->instance[0]; return 0; }  /* SINGLEDATA: one DGROUP */
    /* fx-inst-win16: a self-loaded DGROUP exists only as the self-loader
     * produced it (Wine NE_GetInstance: the DGROUP entry's hSeg); it is the
     * first task's instance. Wine has no second-instance path for
     * self-loading programs (NE_LoadSegment returns early once the segment
     * is LOADED), so a second concurrent instance is refused by name. */
    if (m->selfload) {
        if (m->selfload_instance) return W16_ERROR_NOT_SUPPORTED;
        m->selfload_instance = 1; *instance = m->instance[0]; return 0;
    }
    /* fx-inst-win16: the first task of an executable uses the module's own DGROUP, the segment its code
     * relocations name (Wine 10.0 dlls/krnl386.exe16/ne_module.c NE_StartTask: the first instance is
     * NE_DoLoadModule's NE_GetInstance, only a second instance creates and loads another DGROUP). ACME's
     * ACMSETUP.EXE loads DS from such a relocation (mov ax,DGROUP; mov ds,ax) inside callbacks, so a copy
     * would hide the globals its WinMain initialized. The segment is handed out once: a later task of a
     * module that is still loaded gets a freshly loaded copy. */
    if (!m->library && !m->first_instance_taken && m->instance[0]) {
        m->first_instance_taken = 1; *instance = m->instance[0]; return 0;
    }
    for (k = 1; k < W16_TASKS_MAX && m->instance[k]; k++) {}
    if (k == W16_TASKS_MAX) return W16_ERROR_NOT_ENOUGH_MEMORY;
    uint16_t handle;
    const struct ne_segment *s = &m->image->segments[m->dgroup - 1];
    e = w16_global_alloc_ex(l->heap, (s->flags & NE_SEG_MOVABLE) ? W16_GMEM_MOVEABLE : 0, m->image->autodata_bytes,
                            m->handle, W16_GBLOCK_DGROUP, &handle);
    if (e) return e;
    if ((s->flags & NE_SEG_FLAG_32BIT) &&
        (e = w16_sel_width(l->heap->sel, W16_GLOBAL_SELECTOR_OF(handle), true))) {
        w16_global_free(l->heap, handle); return e;
    }
    uint8_t *scratch;
    struct ne_buffer *store = make_store(l, m, &scratch);
    if (!store) { w16_global_free(l->heap, handle); return W16_ERROR_NOT_ENOUGH_MEMORY; }
    store[m->dgroup - 1].bytes = w16_global_pointer(l->heap, handle, &bytes);
    store[m->dgroup - 1].size = bytes;
    store[m->dgroup - 1].selector = W16_GLOBAL_SELECTOR_OF(handle);
    e = load_and_relocate(l, slot, m->dgroup, store, 0);
    meta_free(l, store); meta_free(l, scratch);
    if (e) { w16_global_free(l->heap, handle); return e; }
    m->instance[k] = handle; m->instances++;
    *instance = handle;
    return 0;
}
uint32_t w16_ldr_free_instance(struct w16_loader *l, uint32_t slot, uint16_t instance)
{
    struct w16_module *m;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE) return W16_ERROR_INVALID_HANDLE;
    if (m->selfload && m->selfload_instance && instance == m->instance[0]) { m->selfload_instance = 0; return 0; }
    if (m->first_instance_taken && instance == m->instance[0]) return 0;   /* the module's own DGROUP lives and dies with the module */
    for (uint32_t k = 1; k < W16_TASKS_MAX; k++)
        if (m->instance[k] && m->instance[k] == instance) {
            w16_global_free(l->heap, instance); m->instance[k] = 0; m->instances--;
            return 0;
        }
    return W16_ERROR_INVALID_HANDLE;
}

/* ---- discard and reload ---- */
uint32_t w16_ldr_discard_segment(struct w16_loader *l, uint32_t slot, uint16_t segno)
{
    struct w16_module *m;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE ||
        !segno || segno > m->image->segment_count) return W16_ERROR_INVALID_HANDLE;
    if (m->image->segments[segno - 1].flags & NE_SEG_DATA) return W16_ERROR_NOT_SUPPORTED;
    if (m->seg_state[segno - 1] != W16_SEG_LOADED) return W16_ERROR_INVALID_PARAMETER;
    if (!(w16_global_flags(l->heap, m->seg_handle[segno - 1]) & W16_GMEM_DISCARDABLE)) return W16_ERROR_ACCESS_DENIED;
    uint32_t e = w16_global_discard(l->heap, m->seg_handle[segno - 1]);
    if (!e) m->seg_state[segno - 1] = W16_SEG_DISCARDED;
    return e;
}
uint32_t w16_ldr_reload_segment(struct w16_loader *l, uint32_t slot, uint16_t segno)
{
    struct w16_module *m;
    uint16_t handle;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE ||
        !segno || segno > m->image->segment_count) return W16_ERROR_INVALID_HANDLE;
    if (m->seg_state[segno - 1] == W16_SEG_LOADED) return 0;
    uint32_t e = w16_global_realloc(l->heap, m->seg_handle[segno - 1], m->image->segments[segno - 1].allocation,
                                    W16_GMEM_MOVEABLE, &handle);
    if (e) return e;
    if (handle != m->seg_handle[segno - 1]) return W16_ERROR_INVALID_HANDLE;
    m->seg_state[segno - 1] = W16_SEG_LOADED;
    uint8_t *scratch;
    struct ne_buffer *store = make_store(l, m, &scratch);
    if (!store) e = W16_ERROR_NOT_ENOUGH_MEMORY;
    else e = load_and_relocate(l, slot, segno, store, 0);
    meta_free(l, store); meta_free(l, scratch);
    if (e) {
        /* Never leave a half-loaded segment behind: discard it again. */
        w16_global_discard(l->heap, m->seg_handle[segno - 1]);
        m->seg_state[segno - 1] = W16_SEG_DISCARDED;
        return e;
    }
    return w16_ldr_patch_prologs(l, slot, segno);
}

/* ---- self-load ---- */
uint32_t w16_ldr_selfload_entries(const struct w16_loader *l, uint32_t slot, uint32_t *boot_app,
                                  uint32_t *load_app_seg, uint32_t *exit_proc)
{
    const struct w16_module *m;
    uint32_t bytes;
    if (!l || slot >= W16_MODULES_MAX || !(m = &l->modules[slot])->selfload || m->state == W16_MOD_FREE) return W16_ERROR_INVALID_HANDLE;
    const uint8_t *s = w16_global_pointer((struct w16_global_heap *)l->heap, m->seg_handle[0], &bytes);
    if (!s || bytes < NE_SELFLOAD_BYTES) return W16_ERROR_BAD_FORMAT;
    if (boot_app) *boot_app = (uint32_t)w16_get16(s + W16_SELFLOAD_BOOT_APP) | ((uint32_t)w16_get16(s + W16_SELFLOAD_BOOT_APP + 2) << 16);
    if (load_app_seg) *load_app_seg = (uint32_t)w16_get16(s + W16_SELFLOAD_LOAD_APP_SEG) | ((uint32_t)w16_get16(s + W16_SELFLOAD_LOAD_APP_SEG + 2) << 16);
    if (exit_proc) *exit_proc = (uint32_t)w16_get16(s + W16_SELFLOAD_EXIT_PROC) | ((uint32_t)w16_get16(s + W16_SELFLOAD_EXIT_PROC + 2) << 16);
    return 0;
}
/* fx-inst-win16: a segment block the self-loader allocated (MyAlloc,
 * GlobalAlloc) and recorded in the database becomes the module's segment
 * (Wine 10.0 NE_LoadSegment stores LoadAppSeg's handle as hSeg and marks
 * it LOADED). It must be live, owned by the module or by the loading task,
 * of the segment's type, at least the segment's initialized bytes, and not
 * already another segment of the module. Segment 1 is the loader's own.
 * Wine fixes up no prologs for self-loaded segments; the self-loader asks
 * for that with PatchCodeHandle. */
uint32_t w16_ldr_selfload_adopt(struct w16_loader *l, uint32_t slot, uint16_t segno, uint16_t handle, uint16_t task_owner)
{
    struct w16_module *m;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state != W16_MOD_SELFLOAD ||
        !segno || segno > m->image->segment_count) return W16_ERROR_INVALID_HANDLE;
    if (segno == 1u) return handle && (handle == m->seg_handle[0] || handle == m->seg_selector[0]) ? 0 : W16_ERROR_ACCESS_DENIED;
    struct w16_global_block *b = handle ? w16_global_block_of(l->heap, handle) : 0;
    const struct ne_segment *s = &m->image->segments[segno - 1];
    if (!b || !(b->kind & W16_GBLOCK_LIVE) || (b->kind & W16_GBLOCK_DISCARDED) || b->handle == m->handle ||
        (b->owner != m->handle && (!task_owner || b->owner != task_owner)) ||
        ((b->kind & W16_GBLOCK_CODE) != 0) == ((s->flags & NE_SEG_DATA) != 0) || b->bytes < s->initialized_size)
        return W16_ERROR_ACCESS_DENIED;
    for (uint32_t i = 0; i < m->image->segment_count; i++)
        if (i != segno - 1u && m->seg_handle[i] == b->handle) return W16_ERROR_ACCESS_DENIED;
    if ((s->flags & NE_SEG_FLAG_32BIT) && w16_sel_width(l->heap->sel, b->selector, true)) return W16_ERROR_ACCESS_DENIED;
    b->owner = m->handle;
    if (m->dgroup == segno) { b->kind |= W16_GBLOCK_DGROUP; m->instance[0] = b->handle; }
    m->seg_handle[segno - 1] = b->handle; m->seg_selector[segno - 1] = b->selector;
    m->seg_state[segno - 1] = W16_SEG_LOADED;
    return w16_ldr_db_sync(l, slot);
}
uint32_t w16_ldr_selfload_complete(struct w16_loader *l, uint32_t slot)
{
    struct w16_module *m;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state != W16_MOD_SELFLOAD) return W16_ERROR_INVALID_HANDLE;
    for (uint32_t i = 0; i < m->image->segment_count; i++) if (m->seg_state[i] != W16_SEG_LOADED) return W16_ERROR_INVALID_PARAMETER;
    m->state = W16_MOD_READY;
    return w16_ldr_db_sync(l, slot);
}
/* The kernel-side test interface of the earlier protocol: adopt, then
 * READY once every segment is the module's. */
uint32_t w16_ldr_selfload_accept(struct w16_loader *l, uint32_t slot, uint16_t segno, uint16_t handle)
{
    uint32_t e = w16_ldr_selfload_adopt(l, slot, segno, handle, 0);
    if (e) return e;
    struct w16_module *m = &l->modules[slot];
    for (uint32_t i = 0; i < m->image->segment_count; i++) if (m->seg_state[i] != W16_SEG_LOADED) return 0;
    return w16_ldr_selfload_complete(l, slot);
}
/* EntryAddrProc16 = NE_GetEntryPointEx on the database: a constant entry
 * gives FFFFh:value, any other the selector of the hSeg the database holds
 * for its segment (0 while the self-loader has not allocated it). */
uint32_t w16_ldr_db_entry(const struct w16_loader *l, uint32_t slot, uint16_t ordinal, uint32_t *farptr)
{
    const struct w16_module *m;
    uint32_t bytes;
    if (!l || !farptr || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE) return W16_ERROR_INVALID_HANDLE;
    if (m->state != W16_MOD_SELFLOAD) return entry_far(m, ordinal, farptr);
    const struct ne_image *n = m->image;
    if (!ordinal || ordinal > n->entry_count || n->entries[ordinal - 1].kind == NE_UNUSED) return W16_ERROR_PROC_NOT_FOUND;
    const struct ne_entry *e = &n->entries[ordinal - 1];
    if (e->kind == NE_CONSTANT) { *farptr = w16_far(0xffffu, e->offset); return 0; }
    const uint8_t *db = w16_global_pointer((struct w16_global_heap *)l->heap, m->handle, &bytes);
    if (!db || bytes < m->db_bytes) return W16_ERROR_INVALID_HANDLE;
    uint16_t handle = w16_get16(db + m->db_segtab + (e->segment - 1u) * DB_SEGMENT + 8u);
    const struct w16_global_block *b = handle ? w16_global_block_of((struct w16_global_heap *)l->heap, handle) : 0;
    *farptr = w16_far(b ? b->selector : 0, e->offset);
    return 0;
}

/* ---- entry registers (P4 table) ---- */
uint32_t w16_entry_regs(const struct w16_loader *l, uint32_t slot, enum w16_entry_kind kind, uint16_t instance,
                        uint16_t prev_instance, uint16_t psp, struct w16_regs *r)
{
    const struct w16_module *m;
    uint32_t far;
    if (!l || !r || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state != W16_MOD_READY) return W16_ERROR_INVALID_HANDLE;
    const struct ne_image *n = m->image;
    w16_zero(r, sizeof *r);
    uint16_t ds = instance ? W16_GLOBAL_SELECTOR_OF(instance) : 0;
    if (kind == W16_ENTRY_WEP) {
        if (w16_ldr_proc(l, slot, "WEP", &far)) return W16_ERROR_PROC_NOT_FOUND;
        r->cs = (uint16_t)(far >> 16); r->ip = (uint16_t)far;
        r->ds = m->dgroup ? ds : 0;
        return 0;
    }
    if (!n->cs) return W16_ERROR_PROC_NOT_FOUND;   /* resource-only modules run no entry code */
    r->cs = m->seg_selector[n->cs - 1]; r->ip = n->ip;
    r->flags = 0x0202u;
    if (kind == W16_ENTRY_LIBRARY) {
        r->ecx = m->dgroup ? n->heap : 0;
        r->edi = m->dgroup ? instance : m->handle;
        r->ds = m->dgroup ? ds : 0;
        return 0;                                  /* SS:SP: the caller's stack */
    }
    if (kind != W16_ENTRY_PROGRAM || !m->dgroup || !instance) return W16_ERROR_INVALID_PARAMETER;
    /* A task needs a data stack segment (Appendix K: SS is zero only in a
     * library) and SP 0 is computed only on DGROUP (P4): checked here, at task
     * creation, so the structural load of such a module stays as f5-19a's. */
    if (!n->ss || n->ss > n->segment_count || !(n->segments[n->ss - 1].flags & NE_SEG_DATA) ||
        (n->ss != m->dgroup && !n->sp)) return W16_ERROR_BAD_FORMAT;
    r->ebx = n->stack; r->ecx = n->heap;
    r->esi = prev_instance; r->edi = instance;
    r->ds = ds; r->es = psp;
    if (n->ss == m->dgroup) {
        r->ss = ds;
        r->esp = n->sp ? n->sp : ((n->segments[m->dgroup - 1].allocation + n->stack) & ~1u);
    } else {
        r->ss = m->seg_selector[n->ss - 1];
        r->esp = n->sp;
    }
    return 0;
}

/* ---- resources ---- */
static bool id_matches(const struct ne_image *n, const struct ne_id *id, uint32_t integer, const char *text)
{
    if (text && text[0] == '#') {
        uint32_t v = 0;
        for (uint32_t i = 1; text[i]; i++) { if (text[i] < '0' || text[i] > '9') return false; v = v * 10u + (uint32_t)(text[i] - '0'); if (v > 0x7fffu) return false; }
        integer = v; text = 0;
    }
    if (!text) return id->integer && id->integer == integer;
    return !id->integer && same_name(text, n->bytes + id->text.offset, id->text.length);
}
uint32_t w16_res_find(const struct w16_loader *l, uint32_t slot, uint32_t type, const char *type_name,
                      uint32_t name, const char *name_text, uint16_t *hrsrc)
{
    const struct w16_module *m;
    if (!l || !hrsrc || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE) return W16_ERROR_INVALID_HANDLE;
    *hrsrc = 0;
    const struct ne_image *n = m->image;
    for (uint32_t i = 0; i < n->resource_count; i++)
        if (id_matches(n, &n->resources[i].type, type, type_name) && id_matches(n, &n->resources[i].name, name, name_text)) {
            *hrsrc = (uint16_t)(i + 1u);
            return 0;
        }
    return 1814u; /* ERROR_RESOURCE_NAME_NOT_FOUND */
}
static const struct ne_resource *resource(const struct w16_loader *l, uint32_t slot, uint16_t hrsrc)
{
    const struct w16_module *m;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE ||
        !hrsrc || hrsrc > m->image->resource_count) return 0;
    return &m->image->resources[hrsrc - 1];
}
uint32_t w16_res_size(const struct w16_loader *l, uint32_t slot, uint16_t hrsrc)
{
    const struct ne_resource *r = resource(l, slot, hrsrc);
    return r ? r->size : 0;
}
uint32_t w16_res_locate(const struct w16_loader *l, uint32_t slot, uint16_t hrsrc, uint32_t *file_offset, uint32_t *bytes)
{
    const struct ne_resource *r = resource(l, slot, hrsrc);
    if (!r) return W16_ERROR_INVALID_HANDLE;
    *file_offset = r->file_offset; *bytes = r->size;
    return 0;
}
static uint32_t fill_resource(struct w16_loader *l, uint32_t slot, uint32_t i)
{
    struct w16_module *m = &l->modules[slot];
    const struct ne_resource *r = &m->image->resources[i];
    uint32_t bytes;
    uint8_t *p = w16_global_pointer(l->heap, m->res_handle[i], &bytes);
    if (!p) return W16_ERROR_INVALID_HANDLE;
    uint32_t n = r->size < bytes ? r->size : bytes;
    if (r->file_offset > m->size || n > m->size - r->file_offset) return W16_ERROR_BAD_FORMAT;
    w16_copy(p, m->bytes + r->file_offset, n);
    return 0;
}
uint32_t w16_res_load(struct w16_loader *l, uint32_t slot, uint16_t hrsrc, uint16_t *handle)
{
    const struct ne_resource *r = resource(l, slot, hrsrc);
    if (!r || !handle) return W16_ERROR_INVALID_HANDLE;
    struct w16_module *m = &l->modules[slot];
    uint32_t i = hrsrc - 1u, e;
    *handle = 0;
    if (m->res_handle[i]) {
        if (m->res_usage[i] == 0xffffu) return W16_ERROR_BUSY;
        m->res_usage[i]++;
        *handle = m->res_handle[i];
        return 0;
    }
    /* Resource flags: 0010h movable, 1000h discardable (Appendix K). */
    uint16_t flags = (uint16_t)(W16_GMEM_MOVEABLE | ((r->flags & 0x1000u) ? W16_GMEM_DISCARDABLE : 0));
    e = w16_global_alloc(l->heap, flags, r->size ? r->size : 1u, m->handle, &m->res_handle[i]);
    if (e) return e;
    if ((e = fill_resource(l, slot, i))) { w16_global_free(l->heap, m->res_handle[i]); m->res_handle[i] = 0; return e; }
    m->res_usage[i] = 1;
    *handle = m->res_handle[i];
    return 0;
}
static int resource_of_handle(const struct w16_module *m, uint16_t handle)
{
    for (uint32_t i = 0; i < m->image->resource_count; i++) if (handle && m->res_handle[i] == handle) return (int)i;
    return -1;
}
uint32_t w16_res_lock(struct w16_loader *l, uint32_t slot, uint16_t handle, uint32_t *farptr)
{
    struct w16_module *m;
    uint16_t h;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE) return W16_ERROR_INVALID_HANDLE;
    int i = resource_of_handle(m, handle);
    if (i < 0) return W16_ERROR_INVALID_HANDLE;
    if (w16_global_flags(l->heap, handle) & W16_GMEM_DISCARDED) {
        const struct ne_resource *r = &m->image->resources[i];
        uint32_t e = w16_global_realloc(l->heap, handle, r->size ? r->size : 1u, W16_GMEM_MOVEABLE, &h);
        if (e) return e;
        if (h != handle) return W16_ERROR_INVALID_HANDLE;
        if ((e = fill_resource(l, slot, (uint32_t)i))) return e;
    }
    return w16_global_lock(l->heap, handle, farptr);
}
uint32_t w16_res_free(struct w16_loader *l, uint32_t slot, uint16_t handle)
{
    struct w16_module *m;
    if (!l || slot >= W16_MODULES_MAX || (m = &l->modules[slot])->state == W16_MOD_FREE) return W16_ERROR_INVALID_HANDLE;
    int i = resource_of_handle(m, handle);
    if (i < 0) return W16_ERROR_INVALID_HANDLE;
    if (--m->res_usage[i]) return 0;
    w16_global_free(l->heap, handle);
    m->res_handle[i] = 0;
    return 0;
}
