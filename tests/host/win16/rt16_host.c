/* SPDX-License-Identifier: MIT
 * f5-19b (fx-bc-w16rt): a ctypes binding of the Win16 runtime on the mock
 * host, so tests/host/win16/test_rt16.py can drive the production loader
 * with fixtures laid out by scripts/win16/fixtures.py and compare the
 * results with hand-computed bytes. Never executes 16-bit code. */
#include "../../../sdk/win16/rt/rt16.h"
#include "../../../sdk/win16/rt/mixed16.h"
#include <stdlib.h>
#include <string.h>

static int impl;
static const struct w16_export kernel_rows[] = {
    { "KERNEL", "InitTask", 91, W16_EXPORT_STUB, W16_CC_REGISTER, 0, W16_RET_WORD, 0, 0, &impl },
    { "KERNEL", "WaitEvent", 30, W16_EXPORT_STUB, W16_CC_PASCAL, 2, W16_RET_WORD, 0, 0, &impl },
    { "KERNEL", "LoadLibrary", 95, W16_EXPORT_STUB, W16_CC_PASCAL, 4, W16_RET_WORD, 0, 0, &impl },
    { "KERNEL", "", 403, W16_EXPORT_STUB, W16_CC_PASCAL, 4, W16_RET_VOID, 0, 0, &impl },
    { "KERNEL", "", 667, W16_EXPORT_STUB, W16_CC_PASCAL, 4, W16_RET_LONG, 0, 0, &impl },
    { "KERNEL", "", 668, W16_EXPORT_STUB, W16_CC_PASCAL, 4, W16_RET_WORD, 0, 0, &impl },
    { "KERNEL", "__AHSHIFT", 113, W16_EXPORT_CONSTANT, 0, 0, W16_RET_VOID, 0, 3, 0 },
    { "KERNEL", "__AHINCR", 114, W16_EXPORT_CONSTANT, 0, 0, W16_RET_VOID, 0, 8, 0 },
    { "KERNEL", "__WINFLAGS", 178, W16_EXPORT_CONSTANT, 0, 0, W16_RET_VOID, 0, 0x0c29, 0 },
    { "KERNEL", "Win32sProbe", 500, W16_EXPORT_REFUSED, W16_CC_PASCAL, 0, W16_RET_WORD, 0, 0, 0 },
};
static const struct w16_export user_rows[] = {
    { "USER", "MessageBox", 1, W16_EXPORT_STUB, W16_CC_PASCAL, 12, W16_RET_WORD, 0, 0, &impl },
    { "USER", "InitApp", 5, W16_EXPORT_STUB, W16_CC_PASCAL, 2, W16_RET_WORD, 0, 0, &impl },
};
static const struct w16_builtin builtins[] = { { "KERNEL", kernel_rows, 10 }, { "USER", user_rows, 2 } };

struct file { char name[16]; uint8_t *bytes; uint32_t size; };
struct host {
    uint8_t *space;
    struct w16_mock mock;
    struct w16_selector_manager sel;
    struct w16_global_heap heap;
    struct w16_stub_table stubs;
    struct w16_loader ldr;
    struct file files[16]; unsigned file_count;
    uint8_t *images[1024]; unsigned image_count;
};
static void *host_alloc(uint32_t n) { return calloc(1, n); }
static void host_free(void *p) { free(p); }
static uint32_t open_file(void *cookie, const char *module, const uint8_t **bytes, uint32_t *size, char *path, uint32_t cap)
{
    struct host *h = cookie;
    for (unsigned i = 0; i < h->file_count; i++)
        if (!strcmp(h->files[i].name, module)) {
            *bytes = h->files[i].bytes; *size = h->files[i].size;
            strncpy(path, module, cap - 1); path[cap - 1] = 0;
            return 0;
        }
    return 2;
}

struct host *h_new(uint32_t capacity)
{
    struct host *h = calloc(1, sizeof *h);
    if (!h || !(h->space = calloc(1, W16_MOCK_LINEAR_BYTES))) return 0;
    w16_mock_init(&h->mock, h->space, host_alloc, host_free);
    if (w16_sel_init(&h->sel, &w16_ldt_mock_ops, &h->mock, capacity, CIUKI_W32_LOW, CIUKI_W32_APP_LIMIT) ||
        w16_global_init(&h->heap, &h->sel, &w16_mock_memory_ops, &h->mock) ||
        w16_stubs_init(&h->stubs, &h->heap) ||
        w16_ldr_init(&h->ldr, &h->heap, &h->stubs, builtins, 2, open_file, h)) return 0;
    return h;
}
void h_free(struct host *h)
{
    w16_ldr_destroy(&h->ldr); w16_stubs_destroy(&h->stubs);
    for (unsigned i = 0; i < h->file_count; i++) free(h->files[i].bytes);
    for (unsigned i = 0; i < h->image_count; i++) free(h->images[i]);
    free(h->space); free(h);
}
int h_add_file(struct host *h, const char *name, const uint8_t *bytes, uint32_t size)
{
    if (h->file_count == 16) return -1;
    struct file *f = &h->files[h->file_count++];
    strncpy(f->name, name, sizeof f->name - 1);
    f->bytes = malloc(size ? size : 1); memcpy(f->bytes, bytes, size); f->size = size;
    return 0;
}
uint32_t h_load(struct host *h, const uint8_t *bytes, uint32_t size, uint32_t flags, uint32_t *slot, struct w16_load_error *e)
{
    if (h->image_count == 1024) return 8;
    uint8_t *copy = malloc(size ? size : 1);
    memcpy(copy, bytes, size);
    h->images[h->image_count++] = copy;     /* the snapshot outlives the module */
    return w16_ldr_load(&h->ldr, copy, size, "TEST.EXE", flags, slot, e);
}
const char *h_rule(uint32_t rule) { return ne_rule_name(rule); }
uint32_t h_release(struct host *h, uint32_t slot) { return w16_ldr_release(&h->ldr, slot); }
void h_counts(struct host *h, uint32_t *out)
{
    out[0] = h->sel.used; out[1] = h->heap.live; out[2] = h->heap.committed; out[3] = h->mock.meta_live;
    out[4] = h->stubs.count; out[5] = h->mock.allocated_count; out[6] = h->stubs.selector; out[7] = h->sel.pinned;
}
uint32_t h_module(struct host *h, uint32_t slot, uint16_t *out)
{
    const struct w16_module *m = &h->ldr.modules[slot];
    if (slot >= W16_MODULES_MAX || m->state == W16_MOD_FREE) return 6;
    out[0] = m->handle; out[1] = m->usage; out[2] = m->dgroup; out[3] = m->instance[0];
    out[4] = m->state; out[5] = (uint16_t)m->image->segment_count; out[6] = m->instances;
    return 0;
}
uint32_t h_find(struct host *h, const char *name, uint32_t *slot) { return w16_ldr_find(&h->ldr, name, slot); }
/* Segment n: selector, handle, state, and up to `cap` bytes. */
uint32_t h_segment(struct host *h, uint32_t slot, uint32_t seg, uint16_t *info, uint8_t *out, uint32_t cap, uint32_t *bytes)
{
    const struct w16_module *m = &h->ldr.modules[slot];
    if (slot >= W16_MODULES_MAX || m->state == W16_MOD_FREE || !seg || seg > m->image->segment_count) return 6;
    info[0] = m->seg_selector[seg - 1]; info[1] = m->seg_handle[seg - 1]; info[2] = m->seg_state[seg - 1];
    *bytes = 0;
    uint8_t *p = w16_global_pointer(&h->heap, m->seg_handle[seg - 1], bytes);
    if (p) memcpy(out, p, *bytes < cap ? *bytes : cap);
    return 0;
}
uint32_t h_block(struct host *h, uint16_t handle, uint8_t *out, uint32_t cap, uint32_t *bytes)
{
    *bytes = 0;
    uint8_t *p = w16_global_pointer(&h->heap, handle, bytes);
    if (!p) return 6;
    memcpy(out, p, *bytes < cap ? *bytes : cap);
    return 0;
}
uint32_t h_descriptor(struct host *h, uint16_t sel, uint32_t *low, uint32_t *high) { return w16_sel_descriptor(&h->sel, sel, low, high); }
uint32_t h_stub(struct host *h, const char *module, uint16_t ordinal, uint32_t *far)
{
    for (unsigned b = 0; b < 2; b++) {
        if (strcmp(builtins[b].name, module)) continue;
        const struct w16_export *x = w16_exports_find(builtins[b].exports, builtins[b].count, ordinal, "", 0);
        if (!x) return 127;
        for (uint32_t i = W16_STUB_FIRST_API; i < h->stubs.count; i++)
            if (h->stubs.entries[i].export_entry == x) { *far = w16_far(h->stubs.selector, (uint16_t)(i * W16_STUB_BYTES)); return 0; }
        return 2;   /* not bound */
    }
    return 126;
}
/* fx-bc-w16c: the Windows 3.x/9x undefined-dynalink policy and its stubs. */
void h_set_dynalink(struct host *h, uint32_t on) { h->ldr.dynalink = on ? W16_LDR_UNDEFINED_DYNALINK : 0; }
uint32_t h_undefined_imports(struct host *h) { return h->ldr.undefined_imports; }
/* Undefined stub for (binding, ordinal): its far pointer, or 0 when absent. */
uint32_t h_undefined_stub(struct host *h, uint16_t binding, uint16_t ordinal)
{
    for (uint32_t i = W16_STUB_FIRST_API; i < h->stubs.count; i++)
        if (!h->stubs.entries[i].export_entry && h->stubs.entries[i].module_index == binding && h->stubs.entries[i].ordinal == ordinal)
            return w16_far(h->stubs.selector, (uint16_t)(i * W16_STUB_BYTES));
    return 0;
}
uint32_t h_entry(struct host *h, uint32_t slot, uint16_t ordinal, uint32_t *far) { return w16_ldr_entry(&h->ldr, slot, ordinal, far); }
uint32_t h_proc(struct host *h, uint32_t slot, const char *name, uint32_t *far) { return w16_ldr_proc(&h->ldr, slot, name, far); }
uint32_t h_regs(struct host *h, uint32_t slot, uint32_t kind, uint16_t instance, uint16_t prev, uint16_t psp, struct w16_regs *r)
{
    return w16_entry_regs(&h->ldr, slot, (enum w16_entry_kind)kind, instance, prev, psp, r);
}
uint32_t h_new_instance(struct host *h, uint32_t slot, uint16_t *inst) { return w16_ldr_new_instance(&h->ldr, slot, inst); }
uint32_t h_free_instance(struct host *h, uint32_t slot, uint16_t inst) { return w16_ldr_free_instance(&h->ldr, slot, inst); }
uint32_t h_discard(struct host *h, uint32_t slot, uint16_t seg) { return w16_ldr_discard_segment(&h->ldr, slot, seg); }
uint32_t h_reload(struct host *h, uint32_t slot, uint16_t seg) { return w16_ldr_reload_segment(&h->ldr, slot, seg); }
uint32_t h_selfload(struct host *h, uint32_t slot, uint32_t *out) { return w16_ldr_selfload_entries(&h->ldr, slot, &out[0], &out[1], &out[2]); }
uint32_t h_selfload_accept(struct host *h, uint32_t slot, uint16_t seg, uint16_t handle) { return w16_ldr_selfload_accept(&h->ldr, slot, seg, handle); }
uint32_t h_res_find(struct host *h, uint32_t slot, uint32_t type, const char *tname, uint32_t name, const char *nname, uint16_t *r)
{
    return w16_res_find(&h->ldr, slot, type, tname, name, nname, r);
}
uint32_t h_res_size(struct host *h, uint32_t slot, uint16_t r) { return w16_res_size(&h->ldr, slot, r); }
uint32_t h_res_load(struct host *h, uint32_t slot, uint16_t r, uint16_t *handle) { return w16_res_load(&h->ldr, slot, r, handle); }
uint32_t h_res_lock(struct host *h, uint32_t slot, uint16_t handle, uint32_t *far) { return w16_res_lock(&h->ldr, slot, handle, far); }
uint32_t h_res_free(struct host *h, uint32_t slot, uint16_t handle) { return w16_res_free(&h->ldr, slot, handle); }
uint16_t h_global_flags(struct host *h, uint16_t handle) { return w16_global_flags(&h->heap, handle); }
uint32_t h_global_discard(struct host *h, uint16_t handle) { return w16_global_discard(&h->heap, handle); }
uint32_t h_sizes(void) { return (uint32_t)(sizeof(struct w16_load_error) | (sizeof(struct w16_regs) << 16)); }
/* fx-inst-win16: module database, self-load adoption, RPL-agnostic
 * selectors and Wine-rule segment growth. */
uint32_t h_global_alloc(struct host *h, uint16_t flags, uint32_t bytes, uint16_t owner, uint32_t code, uint16_t *handle)
{ return w16_global_alloc_ex(&h->heap, flags, bytes, owner, code ? W16_GBLOCK_CODE : 0, handle); }
uint32_t h_global_lock(struct host *h, uint16_t handle, uint32_t *far) { return w16_global_lock(&h->heap, handle, far); }
uint32_t h_grow(struct host *h, uint16_t handle, uint32_t bytes, uint16_t *result) { return w16_global_grow_segment(&h->heap, handle, bytes, result); }
uint32_t h_realloc(struct host *h, uint16_t handle, uint32_t bytes, uint16_t flags, uint16_t *result) { return w16_global_realloc(&h->heap, handle, bytes, flags, result); }
uint32_t h_pin(struct host *h, uint16_t sel) { return w16_sel_pin(&h->sel, sel); }
uint32_t h_unpin(struct host *h, uint16_t sel) { return w16_sel_unpin(&h->sel, sel); }
uint32_t h_linear(struct host *h, uint16_t sel, uint32_t offset, uint32_t *linear)
{ return w16_linear32(&h->sel, (struct w16_address32){offset, sel, 0}, 1, false, linear); }
uint32_t h_global_base(struct host *h, uint16_t handle) { struct w16_global_block *b = w16_global_block_of(&h->heap, handle); return b ? b->base : 0; }
uint32_t h_global_owner(struct host *h, uint16_t handle) { struct w16_global_block *b = w16_global_block_of(&h->heap, handle); return b ? b->owner : 0xffffffffu; }
uint32_t h_adopt(struct host *h, uint32_t slot, uint16_t seg, uint16_t handle, uint16_t task) { return w16_ldr_selfload_adopt(&h->ldr, slot, seg, handle, task); }
uint32_t h_complete(struct host *h, uint32_t slot) { return w16_ldr_selfload_complete(&h->ldr, slot); }
uint32_t h_db_segment(struct host *h, uint32_t slot, uint16_t seg, uint16_t *handle, uint16_t *flags, int write)
{ return w16_ldr_db_segment(&h->ldr, slot, seg, handle, flags, write); }
uint32_t h_db_entry(struct host *h, uint32_t slot, uint16_t ordinal, uint32_t *far) { return w16_ldr_db_entry(&h->ldr, slot, ordinal, far); }
