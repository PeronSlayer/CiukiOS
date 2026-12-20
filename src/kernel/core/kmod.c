/* Loadable kernel driver modules: load, bindings, unbind and release, the
 * module records and the retired runs (docs/design/kernel-modules.md KM6,
 * KM8-KM10, KM12). Windows 98 loads a dynamic VxD per device and unloads it
 * when the device's enable count reaches zero (Win95 DDK S2AC0, S3505,
 * S3507); Linux v6.12 kernel/module/main.c load_module/delete_module give
 * the step order, the GOING state and the reverse-label rollback.
 * Kernel coupling goes through the kmod_plat_* hooks (core/kmod_platform.c)
 * so the host fixtures run this file unchanged.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/kmod.h>
#include <ciuki/sha256.h>

#define PAGE 4096u
#define MODULES_MAX 64u                /* manifest modules this kernel tracks */
#define RETIRED_RUNS_MAX 32u
#define WORK_MAX 16u
#define DRAIN_MS 2000u

struct module {
    enum kmod_module_state state;
    uint32_t record;                   /* record slot, KMOD_MODULES_MAX when none */
    uint32_t ro_va, ro_run_pages, ro_bytes, text_bytes, rw_va, rw_pages, rw_bytes;
    uint32_t init, exit;
    uint32_t provider_ops[CKM_PROVIDERS_MAX];
    uint32_t bindings, loads, unloads;
    uint8_t sha8[8];
    char reason[48];
};
struct binding {
    enum kmod_binding_state state;
    uint32_t generation, module, provider, entries;
    struct kmod_device dev;
    bool committed_point, attempt_open, activated;
};
struct run { uint32_t va, pages; };

static const struct kmod_manifest *manifest;
static struct kmod_manifest parsed;
static struct module modules[MODULES_MAX];
static struct binding bindings[KMOD_BINDINGS_MAX];
static struct kmod_record records[KMOD_MODULES_MAX];
static struct run retired[RETIRED_RUNS_MAX];
static unsigned retired_count;
static uint32_t retired_total;
static const struct kmod_class_ops *classes[CKM_CLASSES];
static uint32_t generation;
static char last_unloaded[CKM_NAME_BYTES];
static bool safe_mode_logged;
/* The unbind in progress (one at a time, under kmod_lock): checked frees
 * report into it. */
static struct {
    bool active;
    unsigned retained;
    const char *kind;                  /* the first table a checked free hit */
    const char *trigger;
    uint32_t binding;
} unbinding;

/* ---- small helpers ---- */
static void copy_text(char *out, unsigned size, const char *in)
{
    unsigned i = 0;
    if (in) for (; i + 1 < size && in[i]; i++) out[i] = in[i];
    out[i] = 0;
}
static void advance(void) { __atomic_add_fetch(&generation, 1, __ATOMIC_RELAXED); }
uint32_t kmod_generation(void) { return __atomic_load_n(&generation, __ATOMIC_RELAXED); }
static const char *class_name(uint32_t c)
{ return c == CKM_DISPLAY ? "display" : c == CKM_AUDIO ? "audio" : c == CKM_NET ? "net" : c == CKM_ADDIN ? "addin" : "unknown"; }
static void device_text(const struct kmod_device *d, char *out, unsigned size)
{
    if (!d) { copy_text(out, size, "none"); return; }
    if (d->kind == KMOD_DEVICE_ISAPNP) ksnprintf(out, size, "isapnp:%04x:%04x", d->vendor, d->device);
    else ksnprintf(out, size, "pci:%04x:%04x bdf=%02x:%02x.%u", d->vendor, d->device, d->bus, d->dev, d->fn);
}
static const struct kmod_manifest_module *mrec(uint32_t m) { return &manifest->modules[m]; }
static const char *mname(uint32_t m) { return mrec(m)->name; }
static uint32_t run_bytes(uint32_t pages) { return pages * PAGE; }

const struct kmod_manifest *kmod_manifest(void) { return manifest; }

const char *kmod_trigger_name(enum kmod_trigger t)
{
    switch (t) {
    case KMOD_TRIGGER_DISABLE: return "disable";
    case KMOD_TRIGGER_REMOVE: return "remove";
    case KMOD_TRIGGER_OVERRIDE: return "override";
    case KMOD_TRIGGER_POLICY: return "policy";
    case KMOD_TRIGGER_OWNER: return "owner";
    }
    return "unknown";
}

void kmod_class_register(unsigned class_id, const struct kmod_class_ops *ops)
{ if (class_id < CKM_CLASSES) classes[class_id] = ops; }

/* ---- 6. Records (KM12): fixed slots, single-store publication, seqlock ---- */
static void barrier(void) { __atomic_signal_fence(__ATOMIC_SEQ_CST); }
/* Every store to a record goes through REC_SET: host fixtures define
 * KMOD_RECORD_STORE_HOOK to run an NMI-style reader after each one. */
#ifdef KMOD_RECORD_STORE_HOOK
#define REC_SET(lvalue, value) do { (lvalue) = (value); barrier(); KMOD_RECORD_STORE_HOOK(); } while (0)
#else
#define REC_SET(lvalue, value) ((lvalue) = (value))
#endif
/* Publication order of each slot (writer side only): reuse takes the
 * oldest UNLOADED slot first. */
static uint32_t record_age[KMOD_MODULES_MAX], record_clock;
static uint32_t record_publish(uint32_t m, const struct module *mod)
{
    unsigned slot = KMOD_MODULES_MAX, oldest = KMOD_MODULES_MAX;
    for (unsigned i = 0; i < KMOD_MODULES_MAX; i++) {
        uint32_t s = __atomic_load_n(&records[i].state, __ATOMIC_RELAXED);
        if (s == KMOD_REC_FREE) { slot = i; break; }
        if (s == KMOD_REC_UNLOADED && (oldest == KMOD_MODULES_MAX || record_age[i] < record_age[oldest]))
            oldest = i;
    }
    bool reuse = slot == KMOD_MODULES_MAX;
    if (reuse) slot = oldest;
    if (slot == KMOD_MODULES_MAX) return KMOD_MODULES_MAX;
    record_age[slot] = ++record_clock;
    struct kmod_record *r = &records[slot];
    if (reuse) { REC_SET(r->seq, r->seq + 1u); barrier(); }
    const char *name = mname(m);
    for (unsigned k = 0, end = 0; k < sizeof(r->name); k++) {
        char c = end ? 0 : name[k];
        if (!c) end = 1;
        REC_SET(r->name[k], k + 1 < sizeof(r->name) ? c : 0);
    }
    REC_SET(r->ro_base, mod->ro_va); REC_SET(r->ro_bytes, mod->ro_bytes); REC_SET(r->text_bytes, mod->text_bytes);
    REC_SET(r->rw_base, mod->rw_va); REC_SET(r->rw_bytes, mod->rw_bytes);
    for (unsigned k = 0; k < sizeof(r->sha256); k++) REC_SET(r->sha256[k], mod->sha8[k]);
    REC_SET(r->loads, mod->loads);
    barrier();
    REC_SET(r->state, KMOD_REC_LIVE);  /* one aligned store publishes the slot */
    barrier();
    if (reuse) REC_SET(r->seq, r->seq + 1u);
    return slot;
}
static void record_state(uint32_t slot, uint32_t state)
{
    if (slot >= KMOD_MODULES_MAX) return;
    barrier();
    REC_SET(records[slot].state, state);
    barrier();
}
bool kmod_record_copy(unsigned i, struct kmod_record *out)
{
    if (i >= KMOD_MODULES_MAX) return false;
    const volatile struct kmod_record *r = &records[i];
    uint32_t seq = r->seq;
    barrier();
    out->seq = seq;
    out->state = r->state;
    for (unsigned k = 0; k < sizeof(out->name); k++) out->name[k] = r->name[k];
    out->ro_base = r->ro_base; out->ro_bytes = r->ro_bytes; out->text_bytes = r->text_bytes;
    out->rw_base = r->rw_base; out->rw_bytes = r->rw_bytes;
    for (unsigned k = 0; k < sizeof(out->sha256); k++) out->sha256[k] = r->sha256[k];
    out->loads = r->loads;
    barrier();
    if ((seq & 1u) || r->seq != seq || out->state == KMOD_REC_FREE) return false;
    out->name[sizeof(out->name) - 1] = 0;
    return true;
}
static const char hexdigits[] = "0123456789abcdef";
static unsigned put(char *out, unsigned at, unsigned size, const char *s)
{ while (*s && at + 1 < size) out[at++] = *s++; out[at < size ? at : size - 1] = 0; return at; }
static unsigned put_hex(char *out, unsigned at, unsigned size, uint32_t v, unsigned digits)
{
    char b[9];
    for (unsigned i = 0; i < digits; i++) b[i] = hexdigits[(v >> (4 * (digits - 1 - i))) & 15u];
    b[digits] = 0;
    return put(out, at, size, b);
}
/* NMI-safe: copies slots, formats with the local hex writer only. */
static bool lookup_address(uint32_t a, struct kmod_record *found, bool live_only)
{
    struct kmod_record r;
    for (unsigned pass = 0; pass < 2; pass++)
        for (unsigned i = 0; i < KMOD_MODULES_MAX; i++) {
            if (!kmod_record_copy(i, &r) || a < r.ro_base || a - r.ro_base >= r.ro_bytes) continue;
            bool unloaded = r.state == KMOD_REC_UNLOADED;
            if (pass == 0 && unloaded) continue;
            if (pass == 1 && (!unloaded || live_only)) continue;
            *found = r;
            return true;
        }
    return false;
}
bool kmod_symbolize(uint32_t address, char *out, size_t size)
{
    struct kmod_record r;
    if (!out || size < 2 || !lookup_address(address, &r, false)) return false;
    unsigned at = put(out, 0, (unsigned)size, r.name);
    at = put(out, at, (unsigned)size, "+0x");
    at = put_hex(out, at, (unsigned)size, address - r.ro_base, 1u + (address - r.ro_base > 0xfu) +
                 (address - r.ro_base > 0xffu) + (address - r.ro_base > 0xfffu) + (address - r.ro_base > 0xffffu) +
                 (address - r.ro_base > 0xfffffu));
    if (r.state == KMOD_REC_UNLOADED) put(out, at, (unsigned)size, " unloaded");
    return true;
}
bool kmod_owner_of(uint32_t address, char *name)
{
    struct kmod_record r;
    if (!lookup_address(address, &r, false)) return false;
    copy_text(name, CKM_NAME_BYTES, r.name);
    return true;
}
void kmod_panic_records(void (*emit)(const char *, void *), void *ctx)
{
    char line[128];
    struct kmod_record r;
    for (unsigned i = 0; i < KMOD_MODULES_MAX; i++) {
        if (!kmod_record_copy(i, &r) || (r.state != KMOD_REC_LIVE && r.state != KMOD_REC_DEFUNCT &&
                                         r.state != KMOD_REC_UNLOADING)) continue;
        unsigned at = put(line, 0, sizeof(line), r.name);
        at = put(line, at, sizeof(line), " ro="); at = put_hex(line, at, sizeof(line), r.ro_base, 8);
        at = put(line, at, sizeof(line), "+"); at = put_hex(line, at, sizeof(line), r.ro_bytes, 8);
        at = put(line, at, sizeof(line), " rw="); at = put_hex(line, at, sizeof(line), r.rw_base, 8);
        at = put(line, at, sizeof(line), "+"); at = put_hex(line, at, sizeof(line), r.rw_bytes, 8);
        at = put(line, at, sizeof(line), " sha256=");
        for (unsigned k = 0; k < 8; k++) at = put_hex(line, at, sizeof(line), r.sha256[k], 2);
        at = put(line, at, sizeof(line), r.state == KMOD_REC_DEFUNCT ? " state=defunct" :
                 r.state == KMOD_REC_UNLOADING ? " state=unloading" : " state=live");
        emit(line, ctx);
    }
    char name[CKM_NAME_BYTES];
    for (unsigned k = 0; k < sizeof(name); k++) name[k] = __atomic_load_n(&last_unloaded[k], __ATOMIC_RELAXED);
    name[sizeof(name) - 1] = 0;
    if (name[0]) { unsigned at = put(line, 0, sizeof(line), "last_unloaded="); put(line, at, sizeof(line), name); emit(line, ctx); }
}
uint32_t kmod_probe_ro_page(void)
{
    struct kmod_record r;
    for (unsigned i = 0; i < KMOD_MODULES_MAX; i++)
        if (kmod_record_copy(i, &r) && r.state == KMOD_REC_LIVE && r.ro_bytes) return r.ro_base;
    return 0;
}

/* ---- 7. Runs (KM6): the only two protection changes, the retired list ---- */
void kmod_run_unprotect(uint32_t va, uint32_t pages) { kmod_plat_protect(va, pages, true); }
void kmod_run_return(uint32_t va, uint32_t pages)
{
    kmod_run_unprotect(va, pages);
    __builtin_memset(kmod_plat_bytes(va), 0, run_bytes(pages));
    kmod_plat_pages_free(va, pages);
    kmod_plat_uncommit(pages);
}
uint32_t kmod_retired_pages(void) { return __atomic_load_n(&retired_total, __ATOMIC_RELAXED); }
/* Take a run off the list under its own short exclusion: the oldest
 * (index 0) or the first that holds `pages`. */
static bool retired_take(uint32_t pages, bool oldest, struct run *out)
{
    uint32_t f = kmod_plat_irq_save();
    for (unsigned i = 0; i < retired_count; i++) {
        if (!oldest && retired[i].pages < pages) continue;
        *out = retired[i];
        for (unsigned k = i + 1; k < retired_count; k++) retired[k - 1] = retired[k];
        retired_count--;
        retired_total -= out->pages;
        kmod_plat_irq_restore(f);
        return true;
    }
    kmod_plat_irq_restore(f);
    return false;
}
static void retire(uint32_t va, uint32_t pages)
{
    /* Unload step 11 (KM6 situation 2): writable, INT3, read-only again. */
    kmod_run_unprotect(va, pages);
    __builtin_memset(kmod_plat_bytes(va), 0xCC, run_bytes(pages));
    kmod_plat_protect(va, pages, false);
    struct run spill = {0};
    bool full = false;
    uint32_t f = kmod_plat_irq_save();
    if (retired_count == RETIRED_RUNS_MAX) { spill = retired[0]; full = true;
        for (unsigned k = 1; k < retired_count; k++) retired[k - 1] = retired[k];
        retired_count--; retired_total -= spill.pages; }
    retired[retired_count++] = (struct run){ va, pages };
    retired_total += pages;
    kmod_plat_irq_restore(f);
    if (full) kmod_run_return(spill.va, spill.pages);
    /* The watermark: trim the oldest runs above 256 pages. */
    struct run r;
    while (kmod_retired_pages() > KMOD_RETIRED_MAX_PAGES && retired_take(0, true, &r)) kmod_run_return(r.va, r.pages);
}
bool kmod_reclaim_step(void)
{
    struct run r;
    if (!retired_take(0, true, &r)) return false;
    kmod_run_return(r.va, r.pages);
    return true;
}

/* ---- 10.7 retained-reference scan ---- */
struct scan { unsigned count; const char *kind; };
static void scan_add(struct scan *s, const char *kind, unsigned n)
{ if (n && !s->count) s->kind = kind; s->count += n; }
static void scan_range(struct scan *s, uint32_t lo, uint32_t hi, unsigned class_id, bool stacks)
{
    if (lo >= hi) return;
    if (irq_chain_references) scan_add(s, "irq", irq_chain_references(lo, hi));
    if (ktimer_references) scan_add(s, "timer", ktimer_references(lo, hi));
    if (ksync_references) scan_add(s, "sync", ksync_references(lo, hi));
    if (task_references) scan_add(s, "task", task_references(lo, hi));
    if (stacks && task_stack_references) scan_add(s, "stack", task_stack_references(lo, hi));
    if (kwork_references) scan_add(s, "work", kwork_references(lo, hi));
    if (hangdiag_references) scan_add(s, "reporter", hangdiag_references(lo, hi));
    if (gameport_references) scan_add(s, "gameport", gameport_references(lo, hi));
    if (dri1_references) scan_add(s, "dri1", dri1_references(lo, hi));
    /* Lock-order records keep copied names; an init site inside the module
     * is a number only, dropped at release (10.7.1), never a refusal. */
    if (class_id < CKM_CLASSES && classes[class_id] && classes[class_id]->slot_references)
        scan_add(s, "slot", classes[class_id]->slot_references(lo, hi));
}
static struct scan scan_module(uint32_t m)
{
    struct scan s = {0};
    const struct module *mod = &modules[m];
    scan_range(&s, mod->ro_va, mod->ro_va + run_bytes(mod->ro_run_pages), mrec(m)->class_id, true);
    if (mod->rw_pages) scan_range(&s, mod->rw_va, mod->rw_va + run_bytes(mod->rw_pages), mrec(m)->class_id, false);
    return s;
}

/* ---- Checked frees (KM10.4 step 4.5) ---- */
static bool checked_range(uint32_t lo, uint32_t hi)
{
    if (!unbinding.active) return true;
    struct scan s = {0};
    scan_range(&s, lo, hi, CKM_CLASSES, false);
    if (!s.count) return true;
    unbinding.retained += s.count;
    if (!unbinding.kind) unbinding.kind = s.kind;
    klog("[kmod] retained_on_free name=%s kind=%s count=%u",
         unbinding.binding < KMOD_BINDINGS_MAX ? mname(bindings[unbinding.binding].module) : "?", s.kind, s.count);
    return false;
}
void kmod_checked_kfree(void *p)
{
    size_t bytes = kheap_block_bytes(p);
    uint32_t lo = (uint32_t)(uintptr_t)p;
    if (p && bytes && !checked_range(lo, lo + (uint32_t)bytes)) return;   /* kept, never reused */
    kfree(p);
}
void kmod_checked_pmm_free_owned(uint32_t phys, enum mm_owner owner)
{
    uint32_t va = (uint32_t)(uintptr_t)P2V(phys);
    if (!checked_range(va, va + PAGE)) return;
    mm_free(phys, owner);
}
void kmod_checked_pmm_free(uint32_t phys)
{
    uint32_t va = (uint32_t)(uintptr_t)P2V(phys);
    if (!checked_range(va, va + PAGE)) return;
    pmm_free(phys);
}

/* ---- Bindings and entries (KM10.3) ---- */
static struct binding *handle(struct kmod_binding h)
{
    if (h.index >= KMOD_BINDINGS_MAX || !h.generation) return 0;
    struct binding *b = &bindings[h.index];
    return b->generation == h.generation && b->state != KMOD_B_FREE && b->state != KMOD_B_ENDED ? b : 0;
}
bool kmod_binding_valid(struct kmod_binding h) { return handle(h) != 0; }
enum kmod_binding_state kmod_binding_state(struct kmod_binding h)
{
    if (h.index >= KMOD_BINDINGS_MAX) return KMOD_B_FREE;
    struct binding *b = &bindings[h.index];
    return b->generation == h.generation ? b->state : KMOD_B_ENDED;
}
int kmod_binding_module(struct kmod_binding h) { struct binding *b = handle(h); return b ? (int)b->module : -1; }
int kmod_binding_provider(struct kmod_binding h) { struct binding *b = handle(h); return b ? (int)b->provider : -1; }
bool kmod_enter(struct kmod_binding h)
{
    uint32_t f = kmod_plat_irq_save();
    struct binding *b = handle(h);
    bool ok = b && b->state == KMOD_B_BOUND && modules[b->module].state == KMOD_LIVE;
    if (ok) b->entries++;
    kmod_plat_irq_restore(f);
    return ok;
}
void kmod_leave(struct kmod_binding h)
{
    uint32_t f = kmod_plat_irq_save();
    if (h.index < KMOD_BINDINGS_MAX && bindings[h.index].generation == h.generation && bindings[h.index].entries)
        bindings[h.index].entries--;
    kmod_plat_irq_restore(f);
}
static bool same_device(const struct kmod_device *a, const struct kmod_device *b)
{
    return a->kind == b->kind && a->vendor == b->vendor && a->device == b->device &&
           (a->kind == KMOD_DEVICE_ISAPNP || (a->bus == b->bus && a->dev == b->dev && a->fn == b->fn));
}
struct kmod_binding kmod_binding_of(const struct kmod_device *dev)
{
    for (unsigned i = 0; dev && i < KMOD_BINDINGS_MAX; i++) {
        struct binding *b = &bindings[i];
        if (b->state != KMOD_B_FREE && b->state != KMOD_B_ENDED && same_device(&b->dev, dev))
            return (struct kmod_binding){ i, b->generation };
    }
    return KMOD_BINDING_NONE;
}
static struct kmod_binding binding_new(uint32_t m, uint32_t provider, const struct kmod_device *dev, bool attempt)
{
    for (unsigned i = 0; i < KMOD_BINDINGS_MAX; i++) {
        struct binding *b = &bindings[i];
        if (b->state != KMOD_B_FREE && b->state != KMOD_B_ENDED) continue;
        uint32_t g = b->generation + 1u;
        if (!g) g = 1;
        *b = (struct binding){ .state = KMOD_B_PENDING, .generation = g, .module = m, .provider = provider,
                               .dev = *dev, .attempt_open = attempt };
        modules[m].bindings++;
        return (struct kmod_binding){ i, g };
    }
    return KMOD_BINDING_NONE;
}
static void attempt_close(struct binding *b)
{
    if (!b->attempt_open) return;
    b->attempt_open = false;
    uint32_t cls = mrec(b->module)->class_id;
    kmod_plat_attempt_clear(manifest->providers[b->provider].id, &b->dev);
    kmod_plat_class_bracket(cls, true);
}
static void binding_end(struct binding *b)
{
    attempt_close(b);
    b->state = KMOD_B_ENDED;
    b->generation++;
    if (!b->generation) b->generation = 1;
    if (modules[b->module].bindings) modules[b->module].bindings--;
    advance();
}

/* ---- Release (KM10.5 steps 6-12) ---- */
static void set_reason(uint32_t m, const char *step, const char *reason)
{
    if (step) ksnprintf(modules[m].reason, sizeof(modules[m].reason), "%s:%s", step, reason);
    else copy_text(modules[m].reason, sizeof(modules[m].reason), reason);
}
static void free_module_memory(uint32_t m)
{
    struct module *mod = &modules[m];
    record_state(mod->record, KMOD_REC_UNLOADING);
    if (ksync_order_forget) ksync_order_forget(mod->ro_va, mod->ro_va + run_bytes(mod->ro_run_pages));
    if (xddx_forget) xddx_forget(mod->ro_va, mod->ro_va + run_bytes(mod->ro_run_pages));   /* fx-kmod K2 */
    retire(mod->ro_va, mod->ro_run_pages);
    if (mod->rw_pages) {
        __builtin_memset(kmod_plat_bytes(mod->rw_va), 0, run_bytes(mod->rw_pages));
        kmod_plat_pages_free(mod->rw_va, mod->rw_pages);
        kmod_plat_uncommit(mod->rw_pages);
    }
    record_state(mod->record, KMOD_REC_UNLOADED);
    for (unsigned k = 0; k < CKM_NAME_BYTES; k++)
        __atomic_store_n(&last_unloaded[k], k < sizeof(mrec(m)->name) ? mrec(m)->name[k] : 0, __ATOMIC_RELAXED);
    mod->state = KMOD_RELEASED;
    mod->ro_va = mod->rw_va = 0;
}
static void defunct(uint32_t m, const struct scan *s)
{
    modules[m].state = KMOD_DEFUNCT;
    record_state(modules[m].record, KMOD_REC_DEFUNCT);
    set_reason(m, "defunct", "retained");
    klog("[kmod] defunct name=%s reason=retained kind=%s count=%u", mname(m), s->kind, s->count);
    advance();
}
/* Steps 6-12. `ran_init`: exit is owed. Returns 0 when released. */
static int release(uint32_t m, const char *trigger, bool ran_init, uint64_t started, struct kmod_error *err)
{
    struct module *mod = &modules[m];
    if (mod->bindings) return 0;           /* a binding is pending or alive: nothing to release */
    struct scan s = scan_module(m);        /* 6. dry run */
    if (s.count) {
        klog("[kmod] unload_refused name=%s device=none step=scan reason=retained kind=%s count=%u",
             mname(m), s.kind, s.count);
        set_reason(m, "scan", "retained");
        if (err) { err->reason = KMOD_R_BUSY; err->error = -EBUSY; copy_text(err->field, sizeof(err->field), "scan"); }
        advance();
        return -EBUSY;
    }
    mod->state = KMOD_GOING;               /* 7. kmod_bind and kmod_enter fail from here */
    uint32_t entries = 0;                  /* 8. none by construction */
    for (unsigned i = 0; i < KMOD_BINDINGS_MAX; i++)
        if (bindings[i].module == m && bindings[i].state != KMOD_B_FREE) entries += bindings[i].entries;
    if (entries) {
        mod->state = KMOD_LIVE;
        klog("[kmod] unload_refused name=%s device=none step=entries reason=entries", mname(m));
        set_reason(m, "entries", "entries");
        if (err) { err->reason = KMOD_R_BUSY; err->error = -EBUSY; copy_text(err->field, sizeof(err->field), "entries"); }
        advance();
        return -EBUSY;
    }
    if (ran_init && mod->exit) {           /* 9. */
        klog("[kmod] exit name=%s", mname(m));
        (void)kmod_plat_checkpoint();
        kmod_plat_call_exit(mod->exit);
    }
    s = scan_module(m);                    /* 10. */
    if (s.count) { defunct(m, &s); if (err) { err->reason = KMOD_R_DEFUNCT; err->error = -EBUSY; } return -EBUSY; }
    free_module_memory(m);                 /* 11. */
    mod->unloads++;
    advance();
    klog("[kmod] unloaded name=%s trigger=%s ms=%llu", mname(m), trigger,
         (unsigned long long)(kmod_plat_ms() - started));
    return 0;
}

/* ---- Load (KM9) ---- */
static void report_import(const char *symbol, enum kmod_reason r, void *ctx)
{
    const char *name = ctx;
    klog("[kmod] failed name=%s step=8 reason=%s error=%d symbol=%s", name, kmod_reason_name(r),
         r == KMOD_R_IMPORT_MISSING ? -ENOENT : -ENOEXEC, symbol);
}
static bool exported_code(uint32_t a, void *ctx) { (void)ctx; return kmod_plat_exported_code(a); }
static int refuse(uint32_t m, unsigned step, struct kmod_error *err, enum kmod_reason r, int error, const char *field)
{
    err->reason = r;
    err->error = error;
    if (field) copy_text(err->field, sizeof(err->field), field);
    char extra[96] = "";
    if (err->symbol[0]) ksnprintf(extra, sizeof(extra), " symbol=%s", err->symbol);
    else if (err->field[0]) ksnprintf(extra, sizeof(extra), " field=%s", err->field);
    else if (r == KMOD_R_RELOCATION_TYPE) ksnprintf(extra, sizeof(extra), " type=%u", err->type);
    klog("[kmod] failed name=%s step=%u reason=%s error=%d%s", mname(m), step, kmod_reason_name(r), error, extra);
    set_reason(m, 0, kmod_reason_name(r));
    advance();
    return error;
}
static bool admitted(uint32_t m, uint32_t provider, const struct kmod_device *dev, struct kmod_error *err)
{
    uint32_t cls = mrec(m)->class_id;
    if (kmod_plat_safe_mode()) {
        if (!safe_mode_logged) { safe_mode_logged = true; klog("[kmod] state=disabled reason=safe_mode"); }
        refuse(m, 1, err, KMOD_R_SAFE_MODE, -EPERM, 0);
        return false;
    }
    if (kmod_plat_class_skipped(cls)) {
        klog("[kmod] state=disabled reason=class_skipped class=%s", class_name(cls));
        refuse(m, 1, err, KMOD_R_CLASS_SKIPPED, -EPERM, 0);
        return false;
    }
    if (!kmod_plat_admit(cls, manifest->providers[provider].id, dev)) {
        refuse(m, 1, err, KMOD_R_POLICY, -EPERM, 0);
        return false;
    }
    return true;
}

int kmod_bind(uint32_t provider, const struct kmod_device *dev, uint32_t context,
              struct kmod_binding *out, const void **ops, struct kmod_error *err)
{
    struct kmod_error local;
    if (!err) err = &local;
    __builtin_memset(err, 0, sizeof(*err));
    *out = KMOD_BINDING_NONE;
    if (ops) *ops = 0;
    if (!manifest || !dev || provider >= manifest->header->provider_count) {
        err->reason = KMOD_R_UNKNOWN_MODULE; err->error = -ENOENT;
        return -ENOENT;
    }
    uint32_t m = manifest->providers[provider].module, index = manifest->providers[provider].index;
    const struct kmod_manifest_module *rec = mrec(m);
    if (m >= MODULES_MAX) { err->reason = KMOD_R_UNKNOWN_MODULE; err->error = -ENOENT; return -ENOENT; }
    if (!kmod_plat_volume_ready()) {
        err->reason = KMOD_R_VOLUME_NOT_READY; err->error = -EAGAIN;
        return -EAGAIN;
    }
    /* fx-commitwait round 2 (review F1): step 3's commitment is admitted
     * before kmod_lock, where the admission may wait for the pagefile to
     * grow (ciuki/commit.h) without stalling every bind, unbind and the
     * worker behind the lock. Its size comes from the static manifest. The
     * unlocked state read only decides whether a load is likely: a LIVE
     * module is reused and needs none; a module that is not LIVE any more
     * under the lock is admitted then, with the lock released, once. Every
     * locked path that does not load releases it (at unlock). */
    uint32_t need = (rec->file_size + PAGE - 1u) / PAGE + rec->ro_pages + rec->rw_pages, precommitted = 0;
    bool commit_tried = false;
    if (__atomic_load_n(&modules[m].state, __ATOMIC_RELAXED) != KMOD_LIVE) {
        precommitted = kmod_plat_commit(need, true) ? need : 0;
        commit_tried = true;
    }
relock:
    kmod_plat_lock();
    struct module *mod = &modules[m];
    char device[48];
    device_text(dev, device, sizeof(device));
    int e = 0;
    bool display = context == KMOD_CONTEXT_DISPLAY;
    if (mod->state == KMOD_DEFUNCT) { e = refuse(m, 1, err, KMOD_R_DEFUNCT, -EBUSY, 0); goto unlock; }
    if (mod->state == KMOD_GOING || mod->state == KMOD_LOADING) { e = refuse(m, 1, err, KMOD_R_BUSY, -EBUSY, 0); goto unlock; }
    /* 1. Admit. */
    if (!admitted(m, provider, dev, err)) { e = err->error; goto unlock; }
    if (!display && kmod_plat_attempt_held(manifest->providers[provider].id, dev)) {
        e = refuse(m, 1, err, KMOD_R_ASD_SKIPPED, -EPERM, 0);
        goto unlock;
    }
    /* Step 1 has no side effect on success: run it again after the wait. */
    if (mod->state != KMOD_LIVE && !commit_tried) {
        kmod_plat_unlock();
        precommitted = kmod_plat_commit(need, true) ? need : 0;
        commit_tried = true;
        goto relock;
    }
    /* 2. Attempt: durable device-keyed BEGIN (display: its worker's DM8 BEGIN). */
    bool store = kmod_plat_store_writable(), attempt = false;
    if (!display && store) {
        kmod_plat_class_bracket(rec->class_id, false);
        if (kmod_plat_attempt_begin(manifest->providers[provider].id, dev, context)) {
            kmod_plat_class_bracket(rec->class_id, true);
            e = refuse(m, 2, err, KMOD_R_ATTEMPT_MARKER, -EIO, 0);
            goto unlock;
        }
        attempt = true;
    }
    if (mod->state == KMOD_LIVE) {
        /* "A module is loaded at most once at a time. A second binding reuses it." */
        struct kmod_binding b = binding_new(m, provider, dev, attempt);
        if (b.index == KMOD_BINDINGS_MAX) {
            if (attempt) { kmod_plat_attempt_clear(manifest->providers[provider].id, dev); kmod_plat_class_bracket(rec->class_id, true); }
            e = refuse(m, 16, err, KMOD_R_MEMORY, -ENOMEM, "bindings");
            goto unlock;
        }
        *out = b;
        if (ops) *ops = (const void *)(uintptr_t)mod->provider_ops[index];
        klog("[kmod] bound name=%s provider=%s device=%s reuse=1", mname(m), manifest->providers[provider].id, device);
        goto unlock;
    }
    uint64_t started = kmod_plat_ms();
    klog("[kmod] load name=%s class=%s provider=%s device=%s%s", mname(m), class_name(rec->class_id),
         manifest->providers[provider].id, device, display || store ? "" : " asd=unavailable");
    mod->state = KMOD_LOADING;
    uint32_t file_pages = (rec->file_size + PAGE - 1u) / PAGE, committed = 0;  /* need = file + ro + rw */
    uint8_t *file = 0;
    uint32_t size = 0, ro_va = 0, ro_run = 0, rw_va = 0;
    bool reused = false;
    struct kmod_elf *elf = 0;
    enum kmod_reason why = KMOD_OK;
    unsigned step = 3;
    /* 3. Commit: admitted before the lock (above); a refused waiting
     * admission gets one non-sleeping retry here. */
    if (!precommitted && kmod_plat_commit(need, false)) precommitted = need;
    if (!precommitted) { why = KMOD_R_MEMORY; e = -ENOMEM; goto rollback; }
    committed = need; precommitted = 0;
    /* 4. Read: handle and table closed by the platform on every path. */
    step = 4;
    e = kmod_plat_read(rec->name, rec->file_size, rec->sha256, &file, &size, &why);
    if (e) { if (why == KMOD_OK) why = KMOD_R_FILE_READ; file = 0; goto rollback; }
    if (size != rec->file_size) { why = KMOD_R_FILE_SIZE; e = -EIO; goto rollback; }
    /* 5. Verify. */
    step = 5;
    {
        uint8_t digest[32];
        sha256(file, size, digest);
        if (__builtin_memcmp(digest, rec->sha256, sizeof(digest))) { why = KMOD_R_HASH; e = -EIO; goto rollback; }
        __builtin_memcpy(mod->sha8, digest, sizeof(mod->sha8));
    }
    /* 6-7. ELF and the descriptor symbol (the buffer's first page holds the
     * parse state: it is never module memory). */
    step = 6;
    static struct kmod_elf elf_state;      /* kmod_lock serializes loads */
    elf = &elf_state;
    if (kmod_elf_check(file, size, elf, err)) { why = err->reason; e = err->error; goto rollback; }
    /* 8. Imports. */
    step = 8;
    if (kmod_elf_imports(elf, kmod_export_find, 0, report_import, (void *)rec->name, err)) {
        why = err->reason; e = err->error; goto rollback;
    }
    /* 9. Allocate. */
    step = 9;
    if (elf->ro_pages != rec->ro_pages || elf->rw_pages != rec->rw_pages) { why = KMOD_R_LAYOUT; e = -ENOEXEC; goto rollback; }
    struct run reuse;
    if (retired_take(elf->ro_pages, false, &reuse)) {
        /* KM6 situation 3: writable before step 10 copies a byte into it. */
        kmod_run_unprotect(reuse.va, reuse.pages);
        ro_va = reuse.va; ro_run = reuse.pages; reused = true;
        kmod_plat_uncommit(rec->ro_pages);   /* the run keeps its own commitment */
        committed -= rec->ro_pages;
    } else {
        ro_va = kmod_plat_band_alloc(elf->ro_pages);
        ro_run = elf->ro_pages;
        if (!ro_va) { ro_run = 0; why = KMOD_R_MEMORY; e = -ENOMEM; goto rollback; }
    }
    if (elf->rw_pages && !(rw_va = kmod_plat_rw_alloc(elf->rw_pages))) { why = KMOD_R_MEMORY; e = -ENOMEM; goto rollback; }
    /* 10. Copy and relocate. */
    step = 10;
    if (kmod_elf_place(elf, ro_va, kmod_plat_bytes(ro_va), rw_va, rw_va ? kmod_plat_bytes(rw_va) : 0,
                       kmod_export_find, 0, err)) { why = err->reason; e = err->error; goto rollback; }
    /* 11. Validate the relocated descriptor. */
    step = 11;
    {
        struct kmod_info_copy info;
        struct kmod_validate_ctx v = { .manifest = manifest, .module = m, .ro_va = ro_va, .rw_va = rw_va,
            .ro_buf = kmod_plat_bytes(ro_va), .schemas = kmod_schemas, .schema_count = kmod_schema_count,
            .class_schema = kmod_class_schema, .exports_version = kmod_exports_version,
            .layout_version = kmod_layout_version, .exported_code = exported_code };
        if (kmod_elf_validate(elf, &v, &info, err)) { why = err->reason; e = err->error; goto rollback; }
        mod->init = info.init; mod->exit = info.exit;
        for (unsigned i = 0; i < CKM_PROVIDERS_MAX; i++) mod->provider_ops[i] = info.provider_ops[i];
    }
    mod->ro_va = ro_va; mod->ro_run_pages = ro_run; mod->ro_bytes = elf->ro_bytes;
    mod->text_bytes = elf->text_bytes; mod->rw_va = rw_va; mod->rw_pages = elf->rw_pages;
    mod->rw_bytes = elf->rw_bytes;
    uint32_t relocs = elf->relocations, imports = elf->imports;
    /* 12. Protect; the file buffer and its commitment go. */
    step = 12;
    kmod_plat_protect(ro_va, ro_run, false);
    kmod_plat_buffer_free(file, size); file = 0;
    kmod_plat_uncommit(file_pages); committed -= file_pages;
    /* 13. Publish before any module code runs. */
    mod->loads++;
    mod->record = record_publish(m, mod);
    if (mod->record == KMOD_MODULES_MAX) { why = KMOD_R_MEMORY; e = -ENOMEM; goto rollback_protected; }
    klog("[kmod] loaded name=%s sha256=%02x%02x%02x%02x%02x%02x%02x%02x ro=%08x+%u rw=%08x+%u relocs=%u imports=%u ms=%llu",
         mname(m), mod->sha8[0], mod->sha8[1], mod->sha8[2], mod->sha8[3], mod->sha8[4], mod->sha8[5],
         mod->sha8[6], mod->sha8[7], ro_va, mod->ro_bytes, rw_va, mod->rw_bytes, relocs, imports,
         (unsigned long long)(kmod_plat_ms() - started));
    /* 14. Durable breadcrumb. */
    step = 14;
    klog("[kmod] init name=%s device=%s", mname(m), device);
    if (kmod_plat_checkpoint() && store) { why = KMOD_R_CHECKPOINT; e = -EIO; goto rollback_protected; }
    /* 15. Behavioural checks, then init: the first module code. */
    step = 15;
    {
        const struct kmod_class_ops *c = classes[rec->class_id];
        const char *field = 0;
        if (c && c->verify && c->verify(provider, (const void *)(uintptr_t)mod->provider_ops[index], dev, &field)) {
            why = KMOD_R_META; e = -ENOEXEC;
            copy_text(err->field, sizeof(err->field), field ? field : "verify");
            goto rollback_ran;
        }
        if (mod->init) {
            int r = kmod_plat_call_init(mod->init);
            if (r) {
                why = KMOD_R_INIT; e = r < 0 ? r : -EIO;
                ksnprintf(err->field, sizeof(err->field), "init");
                klog("[kmod] failed name=%s step=15 reason=init error=%d", mname(m), r);
                set_reason(m, 0, "init");
                err->reason = why; err->error = e;
                advance();
                goto rollback_init_failed;
            }
        }
        klog("[kmod] init_done name=%s", mname(m));
    }
    /* 16. Bind: the subsystem commits or rejects. */
    mod->state = KMOD_LIVE;
    *out = binding_new(m, provider, dev, attempt);
    if (out->index == KMOD_BINDINGS_MAX) {
        why = KMOD_R_MEMORY; e = -ENOMEM;
        refuse(m, 16, err, why, e, "bindings");
        release(m, "not_bound", true, started, 0);
        goto unlock;
    }
    if (ops) *ops = (const void *)(uintptr_t)mod->provider_ops[index];
    set_reason(m, 0, "");
    advance();
    goto unlock;

rollback_init_failed:
    /* init undid itself: no exit (KM3); the scan decides retire or DEFUNCT. */
    mod->exit = 0;
    goto ran_common;
rollback_ran:
    refuse(m, step, err, why, e, err->field[0] ? err->field : 0);
ran_common: {
        struct scan s = scan_module(m);
        if (s.count) defunct(m, &s);
        else free_module_memory(m);
        if (attempt) { kmod_plat_attempt_clear(manifest->providers[provider].id, dev); kmod_plat_class_bracket(rec->class_id, true); }
        if (s.count) e = e ? e : -EBUSY;
        goto unlock;
    }
rollback_protected:
    /* Steps 12-14: no module code ran: return the run writable. */
    refuse(m, step, err, why, e, 0);
    record_state(mod->record, KMOD_REC_FREE);
    mod->record = KMOD_MODULES_MAX;
    kmod_run_return(ro_va, ro_run);
    if (rw_va) { __builtin_memset(kmod_plat_bytes(rw_va), 0, run_bytes(mod->rw_pages)); kmod_plat_pages_free(rw_va, mod->rw_pages); kmod_plat_uncommit(mod->rw_pages); }
    mod->state = KMOD_RELEASED;
    mod->ro_va = mod->rw_va = 0;
    if (attempt) { kmod_plat_attempt_clear(manifest->providers[provider].id, dev); kmod_plat_class_bracket(rec->class_id, true); }
    goto unlock;
rollback:
    /* Before step 12: the run never left the writable state. */
    refuse(m, step, err, why, e, 0);
    if (file) kmod_plat_buffer_free(file, size);
    if (ro_va) {
        __builtin_memset(kmod_plat_bytes(ro_va), 0, run_bytes(ro_run));
        kmod_plat_pages_free(ro_va, ro_run);
        if (reused) kmod_plat_uncommit(ro_run);   /* a fresh run's pages are in `committed` */
    }
    if (rw_va) { __builtin_memset(kmod_plat_bytes(rw_va), 0, run_bytes(rec->rw_pages)); kmod_plat_pages_free(rw_va, rec->rw_pages); }
    if (committed) kmod_plat_uncommit(committed);
    mod->state = mod->loads ? KMOD_RELEASED : KMOD_FREE;
    if (attempt) { kmod_plat_attempt_clear(manifest->providers[provider].id, dev); kmod_plat_class_bracket(rec->class_id, true); }
unlock:
    if (precommitted) kmod_plat_uncommit(precommitted);   /* reused, refused or lost the race: no load */
    kmod_plat_unlock();
    return e;
}

void kmod_binding_commit(struct kmod_binding h)
{
    kmod_plat_lock();
    struct binding *b = handle(h);
    if (b && b->state == KMOD_B_PENDING) {
        b->state = KMOD_B_BOUND;
        char device[48];
        device_text(&b->dev, device, sizeof(device));
        klog("[kmod] bound name=%s provider=%s device=%s", mname(b->module), manifest->providers[b->provider].id, device);
        advance();
    }
    kmod_plat_unlock();
}
void kmod_binding_activated(struct kmod_binding h)
{
    kmod_plat_lock();
    struct binding *b = handle(h);
    if (b) { b->activated = true; attempt_close(b); }
    kmod_plat_unlock();
}
void kmod_binding_reject(struct kmod_binding h, const char *reason)
{
    kmod_plat_lock();
    struct binding *b = handle(h);
    if (b && b->state == KMOD_B_PENDING) {
        uint32_t m = b->module;
        klog("[kmod] rejected name=%s provider=%s reason=%s", mname(m), manifest->providers[b->provider].id,
             reason ? reason : "rejected");
        binding_end(b);
        if (!modules[m].bindings && modules[m].state == KMOD_LIVE) {
            /* KM9 step 16: every provider rejected; exit runs (KM3). */
            klog("[kmod] released name=%s reason=not_bound", mname(m));
            release(m, "not_bound", true, kmod_plat_ms(), 0);
        }
    }
    kmod_plat_unlock();
}

/* ---- Unbind (KM10.4) ---- */
void kmod_unbind_commit_point(struct kmod_binding h)
{
    struct binding *b = handle(h);
    if (!b || b->committed_point) return;
    b->committed_point = true;
    char device[48];
    device_text(&b->dev, device, sizeof(device));
    klog("[kmod] unbind name=%s device=%s trigger=%s", mname(b->module), device,
         unbinding.trigger ? unbinding.trigger : "request");
    (void)kmod_plat_checkpoint();
}
static int unbind_refused(struct binding *b, const char *step, const char *reason, struct kmod_error *err, int error)
{
    char device[48];
    device_text(&b->dev, device, sizeof(device));
    klog("[kmod] unload_refused name=%s device=%s step=%s reason=%s", mname(b->module), device, step, reason);
    set_reason(b->module, step, reason);
    if (err) { err->reason = KMOD_R_BUSY; err->error = error; copy_text(err->field, sizeof(err->field), step);
               copy_text(err->symbol, sizeof(err->symbol), reason); }
    advance();
    return error;
}
static int unbind_locked(struct kmod_binding h, enum kmod_trigger trigger, struct kmod_error *err, bool *released)
{
    struct binding *b = handle(h);
    if (!b || b->state != KMOD_B_BOUND) {
        if (err) { err->reason = KMOD_R_NOT_BOUND; err->error = -EINVAL; }
        return -EINVAL;
    }
    uint32_t m = b->module, cls = mrec(m)->class_id;
    const struct kmod_class_ops *c = classes[cls];
    const char *reason = 0;
    uint64_t started = kmod_plat_ms();
    /* 1. Query: no side effect. */
    if (c && c->query && c->query(h, &reason)) {
        klog("[kmod] query name=%s result=refused reason=%s", mname(m), reason ? reason : "busy");
        return unbind_refused(b, "query", reason ? reason : "busy", err, -EBUSY);
    }
    klog("[kmod] query name=%s result=ok", mname(m));
    /* 2. Fence the binding, drain its unlocked entries (2 s). */
    uint32_t f = kmod_plat_irq_save();
    b->state = KMOD_B_STOPPING;
    kmod_plat_irq_restore(f);
    while (__atomic_load_n(&b->entries, __ATOMIC_RELAXED)) {
        if (kmod_plat_ms() - started >= DRAIN_MS) {
            f = kmod_plat_irq_save();
            b->state = KMOD_B_BOUND;
            kmod_plat_irq_restore(f);
            return unbind_refused(b, "drain", "drain_timeout kind=entries", err, -EBUSY);
        }
        kmod_plat_unlock();          /* an entry may need a path that takes kmod_lock */
        kmod_plat_yield();
        kmod_plat_lock();
        if (!handle(h)) return -EINVAL;
    }
    /* 3. Subsystem fence, reversible. */
    __builtin_memset(&unbinding, 0, sizeof(unbinding));
    unbinding.active = true;
    unbinding.binding = h.index;
    unbinding.trigger = kmod_trigger_name(trigger);
    if (c && c->fence && c->fence(h, &reason) == KMOD_FENCE_REFUSED) {
        unbinding.active = false;
        f = kmod_plat_irq_save();
        b->state = KMOD_B_BOUND;
        kmod_plat_irq_restore(f);
        b->committed_point = false;
        return unbind_refused(b, "drain", reason ? reason : "busy_change", err, -EBUSY);
    }
    /* 4. Point of no return. */
    kmod_unbind_commit_point(h);
    int e = c && c->stop ? c->stop(h, &reason) : 0;
    if (!e && unbinding.retained) { e = -EBUSY; reason = "retained_on_free"; }
    if (e) {
        unbinding.active = false;
        b->state = KMOD_B_QUARANTINED;
        b->committed_point = false;
        char why[64];
        if (reason && !__builtin_strcmp(reason, "retained_on_free"))
            ksnprintf(why, sizeof(why), "retained_on_free kind=%s count=%u", unbinding.kind ? unbinding.kind : "?", unbinding.retained);
        else ksnprintf(why, sizeof(why), "%s error=%d", reason ? reason : "stop", e);
        const char *step = reason && !__builtin_strcmp(reason, "handback") ? "handback" : "stop";
        return unbind_refused(b, step, why, err, e);
    }
    unbinding.active = false;
    /* 5. End: the class clears every retained pointer. */
    if (c && c->clear) c->clear(h);
    b->committed_point = false;
    binding_end(b);
    if (!modules[m].bindings) {
        *released = true;
        return release(m, kmod_trigger_name(trigger), true, started, err);
    }
    return 0;
}
int kmod_unbind(struct kmod_binding h, enum kmod_trigger trigger, struct kmod_error *err)
{
    if (err) __builtin_memset(err, 0, sizeof(*err));
    bool released = false;
    kmod_plat_lock();
    int e = unbind_locked(h, trigger, err, &released);
    kmod_plat_unlock();
    return e;
}
int kmod_unload(const char *name, enum kmod_trigger trigger, struct kmod_error *err)
{
    if (err) __builtin_memset(err, 0, sizeof(*err));
    int m = manifest ? kmod_manifest_module_find(manifest, name) : -1;
    if (m < 0 || m >= (int)MODULES_MAX) {
        if (err) { err->reason = KMOD_R_UNKNOWN_MODULE; err->error = -ENOENT; }
        return -ENOENT;
    }
    kmod_plat_lock();
    int e = 0;
    bool any = false, released = false;
    for (unsigned i = 0; i < KMOD_BINDINGS_MAX && !e; i++) {
        struct binding *b = &bindings[i];
        if (b->module != (uint32_t)m || b->state != KMOD_B_BOUND) continue;
        any = true;
        e = unbind_locked((struct kmod_binding){ i, b->generation }, trigger, err, &released);
    }
    if (!e && !released && modules[m].state == KMOD_LIVE && !modules[m].bindings) {
        e = release((uint32_t)m, kmod_trigger_name(trigger), true, kmod_plat_ms(), err);
        any = true;
    } else if (!e && modules[m].state == KMOD_LIVE && modules[m].bindings) {
        /* A pending or quarantined binding: never released (KM8, KM10.8). */
        if (err) { err->reason = KMOD_R_BUSY; err->error = -EBUSY; copy_text(err->field, sizeof(err->field), "bindings"); }
        e = -EBUSY;
    }
    kmod_plat_unlock();
    if (!any && !e && err) { err->reason = KMOD_R_NOT_BOUND; err->error = 0; }
    return e;
}

/* fx-kmod K2 (KM10.2, "a policy that excludes a class or device"): every
 * bound binding of one class ends, as for a disabled accelerator record
 * (CIUKI_DEVICE_ACCELERATOR_ID). The first refusal stops the walk; the
 * binding that refused stays bound and reported (KM10.8), the ones already
 * ended stay ended, and the persisted setting applies at the next start.
 * -ENODEV with KMOD_R_NOT_BOUND when no binding of the class is bound. */
static int unbind_class(uint32_t cls, enum kmod_trigger trigger, struct kmod_error *err)
{
    if (err) __builtin_memset(err, 0, sizeof(*err));
    kmod_plat_lock();
    int e = 0;
    bool any = false;
    /* Preflight every member before ending any binding. An unresolved
     * pending/stopping/quarantined binding must never be bypassed by rebind. */
    for (unsigned i=0;i<KMOD_BINDINGS_MAX;i++) {
        struct binding *b=&bindings[i];
        if (b->state==KMOD_B_FREE || b->state==KMOD_B_ENDED) continue;
        uint32_t bcls=mrec(b->module)->class_id;
        if (bcls!=cls && !(cls==CKM_DISPLAY && bcls==CKM_ADDIN)) continue;
        if (b->state!=KMOD_B_BOUND) {
            const char *why=b->state==KMOD_B_QUARANTINED ? "quarantined" : "binding_pending";
            e=unbind_refused(b,"state",why,err,-EBUSY);
            kmod_plat_unlock(); return e;
        }
    }
    for (unsigned i = 0; i < KMOD_BINDINGS_MAX && !e; i++) {
        struct binding *b = &bindings[i];
        if (b->state != KMOD_B_BOUND) continue;
        uint32_t bcls = mrec(b->module)->class_id;
        if (bcls != cls && !(cls == CKM_DISPLAY && bcls == CKM_ADDIN)) continue;
        bool released = false;
        any = true;
        e = unbind_locked((struct kmod_binding){ i, b->generation }, trigger, err, &released);
    }
    kmod_plat_unlock();
    if (!any) {
        if (err) { err->reason = KMOD_R_NOT_BOUND; err->error = -ENODEV; }
        return -ENODEV;
    }
    return e;
}

/* ---- Control requests (KM13) ---- */
extern int ndis_installed_kmod(const struct kmod_device *,bool) __attribute__((weak));
int kmod_request_execute(uint32_t action, const struct kmod_device *dev, const char *name, struct kmod_error *err)
{
    struct kmod_error local;
    if (!err) err = &local;
    __builtin_memset(err, 0, sizeof(*err));
    if(ndis_installed_kmod && dev && (dev->kind==KMOD_DEVICE_PCI || dev->kind==KMOD_DEVICE_CM) && (action==3 || action==4)) {
        int e=ndis_installed_kmod(dev,action==4);
        if(e!=-ENODEV) { if(e) { err->reason=KMOD_R_BUSY;err->error=e; }return e; }
    }
    if (!manifest) { err->reason = KMOD_R_UNKNOWN_MODULE; err->error = -ENOENT; return -ENOENT; }
    switch (action) {
    case 1: /* CIUKI_DRIVER_UNLOAD_MODULE */
        return kmod_unload(name, KMOD_TRIGGER_OWNER, err);
    case 2: { /* CIUKI_DRIVER_LOAD_MODULE: rebind the unbound devices its IDs match */
        int m = kmod_manifest_module_find(manifest, name);
        if (m < 0) { err->reason = KMOD_R_UNKNOWN_MODULE; err->error = -ENOENT; return -ENOENT; }
        const struct kmod_manifest_module *rec = mrec((uint32_t)m);
        const struct kmod_class_ops *c = classes[rec->class_id];
        if (!c || !c->rebind) { err->reason = KMOD_R_NOT_BOUND; err->error = -ENODEV; return -ENODEV; }
        int result = -ENODEV;
        struct kmod_device d;
        uint8_t class_code;
        for (unsigned i = 0; kmod_plat_pci_device(i, &d, &class_code); i++) {
            bool match = false;
            for (uint32_t k = 0; k < rec->device_count && !match; k++) {
                const struct kmod_manifest_device *x = &manifest->devices[rec->first_device + k];
                match = x->kind == CKM_META_PCI && x->vendor == d.vendor && x->device == d.device &&
                        (class_code & x->class_mask) == x->class_code;
            }
            if (!match || kmod_binding_of(&d).index != KMOD_BINDINGS_MAX) continue;
            result = c->rebind(&d, err);
            if (!result) break;
        }
        if (result == -ENODEV && !err->reason) err->reason = KMOD_R_NOT_BOUND;
        if (result) err->error = result;
        return result;
    }
    case 3: { /* CIUKI_DRIVER_UNBIND_DEVICE */
        if (dev && dev->kind == KMOD_DEVICE_CLASS) {      /* fx-kmod K2: the accelerator record, every display binding */
            if (dev->bus == 0 || dev->bus >= CKM_CLASSES) { err->error = -EINVAL; return -EINVAL; }
            return unbind_class(dev->bus, KMOD_TRIGGER_POLICY, err);
        }
        struct kmod_binding b = kmod_binding_of(dev);
        if (b.index == KMOD_BINDINGS_MAX) { err->reason = KMOD_R_NOT_BOUND; err->error = -ENODEV; return -ENODEV; }
        return kmod_unbind(b, KMOD_TRIGGER_DISABLE, err);
    }
    case 4: { /* CIUKI_DRIVER_BIND_DEVICE: a driver override applies at once */
        if (!dev) { err->error = -EINVAL; return -EINVAL; }
        if (dev->kind == KMOD_DEVICE_OTHER) {                /* fx-kmod K2: a built-in driver, at the next start */
            err->reason = KMOD_R_NOT_BOUND; err->error = -ENODEV;
            return -ENODEV;
        }
        if (dev->kind == KMOD_DEVICE_CLASS) {                /* fx-kmod K2: Enable or a class-wide override */
            uint32_t cls = dev->bus;
            if (cls == 0 || cls >= CKM_CLASSES || !classes[cls] || !classes[cls]->rebind) {
                err->reason = KMOD_R_NOT_BOUND; err->error = -ENODEV;
                return -ENODEV;
            }
            int e = unbind_class(cls, KMOD_TRIGGER_OVERRIDE, err);
            if (e && e != -ENODEV) return e;               /* a refusal: the binding stays (KM10.8) */
            __builtin_memset(err, 0, sizeof(*err));
            e = classes[cls]->rebind(dev, err);           /* selection runs again under the new profile */
            if (cls == CKM_DISPLAY && classes[CKM_ADDIN] && classes[CKM_ADDIN]->rebind) {
                int addin = classes[CKM_ADDIN]->rebind(NULL, err);
                if (!e && addin && addin != -ENODEV) e = addin;
            }
            if (!e) __builtin_memset(err, 0, sizeof(*err));
            return e;
        }
        struct kmod_binding b = kmod_binding_of(dev);
        uint32_t cls = 0;
        if (b.index != KMOD_BINDINGS_MAX) {
            cls = mrec(bindings[b.index].module)->class_id;
            int e = kmod_unbind(b, KMOD_TRIGGER_OVERRIDE, err);
            if (e) return e;
        }
        for (unsigned c = 1; c < CKM_CLASSES; c++) {
            if (cls && c != cls) continue;
            if (classes[c] && classes[c]->rebind) {
                int e = classes[c]->rebind(dev, err);
                if (!e || cls) return e;
            }
        }
        err->reason = KMOD_R_NOT_BOUND; err->error = -ENODEV;
        return -ENODEV;
    }
    }
    err->error = -EINVAL;
    return -EINVAL;
}

/* ---- Worker ---- */
static struct { void (*fn)(void *); void *arg; } work[WORK_MAX];
static unsigned work_head, work_count;
bool kmod_worker_queue(void (*fn)(void *), void *arg)
{
    uint32_t f = kmod_plat_irq_save();
    bool ok = fn && work_count < WORK_MAX;
    if (ok) { work[(work_head + work_count) % WORK_MAX].fn = fn; work[(work_head + work_count) % WORK_MAX].arg = arg; work_count++; }
    kmod_plat_irq_restore(f);
    if (ok) kmod_plat_worker_wake();
    return ok;
}
bool kmod_worker_run_one(void)
{
    uint32_t f = kmod_plat_irq_save();
    if (!work_count) { kmod_plat_irq_restore(f); return false; }
    void (*fn)(void *) = work[work_head].fn;
    void *arg = work[work_head].arg;
    work_head = (work_head + 1u) % WORK_MAX;
    work_count--;
    kmod_plat_irq_restore(f);
    fn(arg);
    return true;
}
bool kmod_worker_current(void) { return kmod_plat_worker_current(); }

/* ---- Status ---- */
bool kmod_module_status(unsigned m, struct kmod_module_status *out)
{
    if (!manifest || m >= manifest->header->module_count || m >= MODULES_MAX) return false;
    const struct module *mod = &modules[m];
    *out = (struct kmod_module_status){ .state = mod->state, .bindings = mod->bindings, .loads = mod->loads,
        .unloads = mod->unloads, .ro_bytes = mod->state == KMOD_LIVE || mod->state == KMOD_DEFUNCT ? mod->ro_bytes : 0,
        .rw_bytes = mod->state == KMOD_LIVE || mod->state == KMOD_DEFUNCT ? mod->rw_bytes : 0 };
    copy_text(out->name, sizeof(out->name), mname(m));
    __builtin_memcpy(out->sha256, mrec(m)->sha256, sizeof(out->sha256));
    copy_text(out->reason, sizeof(out->reason), mod->reason);
    return true;
}

void kmod_init_manifest(const void *blob, size_t bytes)
{
    manifest = 0;
    if (blob && bytes && kmod_manifest_parse(blob, bytes, &parsed)) manifest = &parsed;
    for (unsigned i = 0; i < MODULES_MAX; i++) modules[i] = (struct module){ .record = KMOD_MODULES_MAX };
}
void kmod_init_report(void)
{
    if (!manifest) { klog("[kmod] manifest modules=0 reason=absent_or_invalid"); return; }
    const struct kmod_manifest_header *h = manifest->header;
    klog("[kmod] manifest modules=%u providers=%u ids=%u exports=%u exports_version=%08x layout_version=%08x band=%08x-%08x",
         h->module_count, h->provider_count, h->device_count, kmod_exports_count, kmod_exports_version,
         kmod_layout_version, KMOD_BAND_START, KMOD_BAND_END);
    if (h->exports_version != kmod_exports_version || h->layout_version != kmod_layout_version)
        klog("[kmod] manifest version mismatch exports=%08x layout=%08x", h->exports_version, h->layout_version);
    if (kmod_plat_safe_mode() && !safe_mode_logged) { safe_mode_logged = true; klog("[kmod] state=disabled reason=safe_mode"); }
}
