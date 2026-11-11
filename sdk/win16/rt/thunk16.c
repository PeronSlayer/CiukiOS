/* SPDX-License-Identifier: MIT
 * f5-19b (fx-bc-w16rt), lane heap-thunk: the 16->32 stub segment, the typed
 * export-table checker, KERNEL's equates and MakeProcInstance thunks (P4
 * "Transitions", "MakeProcInstance and FreeProcInstance").
 *
 * A stub is `CD F0 CC CC`: INT F0h has no IDT gate a ring-3 caller may use,
 * so it raises #GP with error code F0h*8+2 and CS:IP at the INT instruction
 * (Intel SDM Vol. 3A 6.12.1.1); the RUN loop finds the export by IP / 4.
 * Stub 0 is the 32->16 callback return address. Equates resolve to the
 * constant entry form selector FFFFh : value (the NE constant-entry rule of
 * ne_relocate_segment and Wine NE_GetEntryPointEx), never to a stub. A
 * MakeProcInstance thunk is `B8 sel EA off seg`; FreeProcInstance fills its
 * eight bytes with CC so a stale call becomes a #BP event with a name. */
#include "rt16.h"

static const struct w16_stub_bytes stub_pattern = { 0xcd, W16_STUB_INT, 0xcc, 0xcc };

uint32_t w16_stubs_init(struct w16_stub_table *t, struct w16_global_heap *heap)
{
    uint32_t e, bytes;
    if (!t || !heap) return W16_ERROR_INVALID_PARAMETER;
    w16_zero(t, sizeof *t);
    t->heap = heap;
    t->entries = heap->mem->meta_alloc(heap->mem_cookie, W16_STUB_INITIAL * sizeof *t->entries);
    if (!t->entries) return W16_ERROR_NOT_ENOUGH_MEMORY;
    e = w16_global_alloc_code(heap, W16_GMEM_FIXED, W16_STUB_INITIAL * W16_STUB_BYTES, 0, &t->handle);
    if (e) { heap->mem->meta_free(heap->mem_cookie, t->entries); t->entries = 0; return e; }
    t->selector = t->handle;
    uint8_t *code = w16_global_pointer(heap, t->handle, &bytes);
    for (uint32_t i = 0; i < W16_STUB_INITIAL; i++) w16_copy(code + i * W16_STUB_BYTES, &stub_pattern, W16_STUB_BYTES);
    t->capacity = W16_STUB_INITIAL;
    t->count = W16_STUB_FIRST_API;           /* stub 0: the return stub */
    return 0;
}
void w16_stubs_destroy(struct w16_stub_table *t)
{
    if (!t || !t->heap) return;
    if (t->handle) w16_global_free(t->heap, t->handle);
    if (t->entries) t->heap->mem->meta_free(t->heap->mem_cookie, t->entries);
    w16_zero(t, sizeof *t);
}
static uint32_t grow(struct w16_stub_table *t)
{
    uint32_t want = t->capacity * 2u, bytes;
    uint16_t handle;
    if (t->capacity >= W16_STUBS_PER_SEGMENT) return W16_ERROR_NOT_ENOUGH_MEMORY;
    if (want > W16_STUBS_PER_SEGMENT) want = W16_STUBS_PER_SEGMENT;
    struct w16_stub_entry *n = t->heap->mem->meta_alloc(t->heap->mem_cookie, want * sizeof *n);
    if (!n) return W16_ERROR_NOT_ENOUGH_MEMORY;
    /* The stub segment keeps its selector: a fixed block moved by realloc. */
    uint32_t e = w16_global_realloc(t->heap, t->handle, want * W16_STUB_BYTES, W16_GMEM_MOVEABLE, &handle);
    if (e || handle != t->handle) { t->heap->mem->meta_free(t->heap->mem_cookie, n); return e ? e : W16_ERROR_INVALID_HANDLE; }
    uint8_t *code = w16_global_pointer(t->heap, t->handle, &bytes);
    for (uint32_t i = t->capacity; i < want; i++) w16_copy(code + i * W16_STUB_BYTES, &stub_pattern, W16_STUB_BYTES);
    w16_copy(n, t->entries, t->capacity * sizeof *n);
    t->heap->mem->meta_free(t->heap->mem_cookie, t->entries);
    t->entries = n; t->capacity = want;
    return 0;
}
uint32_t w16_stubs_bind(struct w16_stub_table *t, uint16_t module_index, const struct w16_export *x, uint32_t *farptr)
{
    if (!t || !x || !farptr) return W16_ERROR_INVALID_PARAMETER;
    if (x->kind == W16_EXPORT_CONSTANT) {
        if (x->constant > 0xffffu) return W16_ERROR_INVALID_PARAMETER;
        *farptr = w16_far(0xffffu, (uint16_t)x->constant);
        return 0;
    }
    if (x->kind != W16_EXPORT_STUB && x->kind != W16_EXPORT_REFUSED) return W16_ERROR_INVALID_PARAMETER;
    for (uint32_t i = W16_STUB_FIRST_API; i < t->count; i++)
        if (t->entries[i].export_entry == x) { *farptr = w16_far(t->selector, (uint16_t)(i * W16_STUB_BYTES)); return 0; }
    if (t->count == t->capacity) { uint32_t e = grow(t); if (e) return e; }
    uint32_t i = t->count++;
    t->entries[i].module_index = module_index; t->entries[i].ordinal = x->ordinal; t->entries[i].export_entry = x;
    *farptr = w16_far(t->selector, (uint16_t)(i * W16_STUB_BYTES));
    return 0;
}
/* fx-bc-w16c: the Windows 3.x/9x loader binds an import it cannot resolve
 * to the "Call to Undefined Dynalink" handler instead of refusing the load
 * (Raymond Chen, The Old New Thing, 2006-07-17; KB Q96336). One stub per
 * (importing binding, ordinal) with no export entry: calling it is a named
 * fault, never a dummy address. `module_index` is the importer's binding
 * value (0x8000|builtin or module slot + 1); ordinal 0 marks a name import. */
uint32_t w16_stubs_bind_undefined(struct w16_stub_table *t, uint16_t module_index, uint16_t ordinal, uint32_t *farptr)
{
    if (!t || !farptr) return W16_ERROR_INVALID_PARAMETER;
    for (uint32_t i = W16_STUB_FIRST_API; i < t->count; i++)
        if (!t->entries[i].export_entry && t->entries[i].module_index == module_index && t->entries[i].ordinal == ordinal) {
            *farptr = w16_far(t->selector, (uint16_t)(i * W16_STUB_BYTES)); return 0;
        }
    if (t->count == t->capacity) { uint32_t e = grow(t); if (e) return e; }
    uint32_t i = t->count++;
    t->entries[i].module_index = module_index; t->entries[i].ordinal = ordinal; t->entries[i].export_entry = 0;
    *farptr = w16_far(t->selector, (uint16_t)(i * W16_STUB_BYTES));
    return 0;
}
int32_t w16_stubs_lookup(const struct w16_stub_table *t, uint16_t cs, uint16_t ip)
{
    if (!t || cs != t->selector || ip % W16_STUB_BYTES || ip / W16_STUB_BYTES >= t->count) return -1;
    return (int32_t)(ip / W16_STUB_BYTES);
}
uint32_t w16_stubs_return_address(const struct w16_stub_table *t)
{
    return w16_far(t->selector, W16_STUB_RETURN * W16_STUB_BYTES);
}

/* ---- the typed export table checker ---- */
static bool module_ok(const char *m)
{
    uint32_t n = 0;
    if (!m) return false;
    for (; m[n]; n++) {
        char c = m[n];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    }
    return n >= 1 && n <= 8;
}
static uint32_t length(const char *s) { uint32_t n = 0; if (s) while (s[n]) n++; return n; }
static bool same_text(const char *a, const char *b, uint32_t bn)
{
    uint32_t i = 0;
    for (; i < bn; i++) if (!a[i] || w16_upper(a[i]) != w16_upper(b[i])) return false;
    return a[i] == 0;
}
static bool same_module(const char *a, const char *b) { return same_text(a, b, length(b)); }
uint32_t w16_exports_check(const struct w16_export *x, uint32_t count, uint32_t *bad)
{
    for (uint32_t i = 0; i < count; i++) {
        const struct w16_export *e = &x[i];
        bool ok = module_ok(e->module) && e->name && length(e->name) < W16_EXPORT_NAME_MAX &&
                  (e->ordinal || e->name[0]) && !e->reserved && e->returns <= W16_RET_LONG;
        if (ok && e->kind == W16_EXPORT_CONSTANT)
            ok = !e->implementation && e->constant <= 0xffffu && !e->arg_bytes && e->returns == W16_RET_VOID;
        else if (ok && (e->kind == W16_EXPORT_STUB || e->kind == W16_EXPORT_REFUSED))
            ok = e->convention >= W16_CC_PASCAL && e->convention <= W16_CC_REGISTER && !(e->arg_bytes & 1u) &&
                 (e->convention != W16_CC_REGISTER || !e->arg_bytes) && !e->constant &&
                 (e->kind == W16_EXPORT_REFUSED || e->implementation);
        else ok = false;
        for (uint32_t j = 0; ok && j < i; j++) {
            if (!same_module(x[j].module, e->module)) continue;
            if (e->ordinal && x[j].ordinal == e->ordinal) ok = false;
            else if (e->name[0] && same_text(x[j].name, e->name, length(e->name))) ok = false;
        }
        if (!ok) { if (bad) *bad = i; return W16_ERROR_INVALID_PARAMETER; }
    }
    return 0;
}
const struct w16_export *w16_exports_find(const struct w16_export *x, uint32_t count, uint16_t ordinal,
                                          const char *name, uint32_t name_bytes)
{
    if(!name_bytes && !ordinal)return 0; /* name-only builtins never invent ordinals */
    for (uint32_t i = 0; i < count; i++) {
        if (name_bytes ? (x[i].name[0] && same_text(x[i].name, name, name_bytes)) : x[i].ordinal == ordinal)
            return &x[i];
    }
    return 0;
}

/* KERNEL's equates (P3, P4). The real-memory selectors are 0 here: the
 * integration lane copies these rows into its KERNEL table with the
 * selectors it creates for the synthetic BIOS areas at host start. */
#define EQU(o, n, v) { "KERNEL", n, o, W16_EXPORT_CONSTANT, 0, 0, W16_RET_VOID, 0, v, 0 }
const struct w16_export w16_kernel_equates[] = {
    EQU(113, "__AHSHIFT", W16_HUGE_SHIFT),
    EQU(114, "__AHINCR", W16_HUGE_INCREMENT),
    EQU(173, "__ROMBIOS", 0),
    EQU(174, "__A000H", 0),
    EQU(178, "__WINFLAGS", W16_WINFLAGS),
    EQU(179, "__D000H", 0),
    EQU(181, "__B000H", 0),
    EQU(182, "__B800H", 0),
    EQU(183, "__0000H", 0),
    EQU(190, "__E000H", 0),
    EQU(193, "__0040H", 0),
    EQU(194, "__F000H", 0),
    EQU(195, "__C000H", 0),
};
const uint32_t w16_kernel_equate_count = sizeof w16_kernel_equates / sizeof w16_kernel_equates[0];

/* ---- MakeProcInstance thunks ---- */
#define BIT(a, i) (((a)[(i) / 8] >> ((i) % 8)) & 1u)
#define SET(a, i) ((a)[(i) / 8] |= (uint8_t)(1u << ((i) % 8)))
#define CLR(a, i) ((a)[(i) / 8] &= (uint8_t)~(1u << ((i) % 8)))
uint32_t w16_thunks_init(struct w16_thunk_segment *s, struct w16_global_heap *heap, uint16_t owner)
{
    uint32_t bytes;
    if (!s || !heap) return W16_ERROR_INVALID_PARAMETER;
    w16_zero(s, sizeof *s);
    s->heap = heap;
    uint32_t e = w16_global_alloc_code(heap, W16_GMEM_FIXED, W16_PROC_THUNKS_MAX * W16_PROC_THUNK_BYTES, owner, &s->handle);
    if (e) return e;
    s->selector = s->handle;
    uint8_t *code = w16_global_pointer(heap, s->handle, &bytes);
    for (uint32_t i = 0; i < bytes; i++) code[i] = W16_PROC_THUNK_FREED;
    return 0;
}
uint32_t w16_thunk_make(struct w16_thunk_segment *s, uint32_t proc, uint16_t instance, bool library, uint32_t *thunk)
{
    uint32_t bytes, slot = UINT32_MAX;
    if (!s || !thunk) return W16_ERROR_INVALID_PARAMETER;
    *thunk = 0;
    if (library) { *thunk = proc; return 0; }     /* a library's procedure needs no thunk */
    for (uint32_t i = 0; i < W16_PROC_THUNKS_MAX && slot == UINT32_MAX; i++)
        if (!BIT(s->used, i) && !BIT(s->freed, i)) slot = i;
    for (uint32_t i = 0; i < W16_PROC_THUNKS_MAX && slot == UINT32_MAX; i++)
        if (!BIT(s->used, i)) slot = i;           /* reuse the oldest freed slot last */
    if (slot == UINT32_MAX) return W16_ERROR_NOT_ENOUGH_MEMORY;
    uint8_t *p = w16_global_pointer(s->heap, s->handle, &bytes) + slot * W16_PROC_THUNK_BYTES;
    p[0] = 0xb8; w16_put16(p + 1, instance);
    p[3] = 0xea; w16_put16(p + 4, (uint16_t)proc); w16_put16(p + 6, (uint16_t)(proc >> 16));
    SET(s->used, slot); CLR(s->freed, slot); s->count++;
    *thunk = w16_far(s->selector, (uint16_t)(slot * W16_PROC_THUNK_BYTES));
    return 0;
}
uint32_t w16_thunk_free(struct w16_thunk_segment *s, uint32_t thunk)
{
    uint32_t bytes, off = thunk & 0xffffu, slot = off / W16_PROC_THUNK_BYTES;
    if (!s || (thunk >> 16) != s->selector || off % W16_PROC_THUNK_BYTES || slot >= W16_PROC_THUNKS_MAX ||
        !BIT(s->used, slot)) return W16_ERROR_INVALID_HANDLE;
    uint8_t *p = w16_global_pointer(s->heap, s->handle, &bytes) + off;
    for (uint32_t i = 0; i < W16_PROC_THUNK_BYTES; i++) p[i] = W16_PROC_THUNK_FREED;
    CLR(s->used, slot); SET(s->freed, slot); s->count--;
    return 0;
}
bool w16_thunk_stale(const struct w16_thunk_segment *s, uint16_t cs, uint16_t ip)
{
    uint32_t slot = ip / W16_PROC_THUNK_BYTES;
    return s && cs == s->selector && slot < W16_PROC_THUNKS_MAX && BIT(s->freed, slot) && !BIT(s->used, slot);
}
void w16_thunks_destroy(struct w16_thunk_segment *s)
{
    if (!s || !s->heap) return;
    if (s->handle) w16_global_free(s->heap, s->handle);
    w16_zero(s, sizeof *s);
}
