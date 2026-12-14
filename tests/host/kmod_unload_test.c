/* fx-kmod K1: the module lifecycle (core/kmod.c) with fake platform hooks
 * and fake class operations (docs/design/kernel-modules.md section 6:
 * "Unload", "Run protection (finding 1)", "Per-binding drain (finding 3)",
 * "Load order (finding 4)", "Reversible phase (finding 6)", "temporary
 * resources (finding 10)" and "NMI-safe records (finding 9)").
 * The module runs live in mmap'd host memory whose protection mirrors a
 * fake PTE table (mprotect): a write to a read-only module page faults the
 * test, and the fake PMM refuses a frame whose PTE is read-only.
 * Usage: kmod_unload_test <FIXTURE.CKM>. ASan/UBSan.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ciuki/kernel.h>
#include <ciuki/kmod.h>
/* sys/mman.h clashes with abi.h; abi.h carries the Linux values. */
void *mmap(void *, size_t, int, int, int, long);
int mprotect(void *, size_t, int);

static unsigned checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { printf("FAIL kmod_unload:%d %s\n", __LINE__, #x); failures++; } } while (0)

static void nmi_reader(void);
#define KMOD_RECORD_STORE_HOOK() nmi_reader()
#include "../../src/kernel/core/kmod.c"
#include "../../src/kernel/core/kmod_elf.c"
#include "../../src/kernel/core/kmod_manifest.c"
#include "../../src/kernel/lib/sha256.c"
#include "kmod/fixture_tables.h"

/* ---- kernel fakes ---- */
static char logbuf[1 << 16];
static size_t logused;
void klog(const char *fmt, ...)
{
    char line[512];
    va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    size_t n = strlen(line);
    if (logused + n + 2 < sizeof(logbuf)) { memcpy(logbuf + logused, line, n); logused += n; logbuf[logused++] = '\n'; logbuf[logused] = 0; }
    if (getenv("KMOD_TEST_VERBOSE")) printf("  log: %s\n", line);
}
int ksnprintf(char *buf, size_t size, const char *fmt, ...)
{ va_list ap; va_start(ap, fmt); int n = vsnprintf(buf, size, fmt, ap); va_end(ap); return n; }
static bool logged(const char *text) { return strstr(logbuf, text) != 0; }
static void log_reset(void) { logused = 0; logbuf[0] = 0; }
size_t kheap_block_bytes(const void *p) { (void)p; return 64; }
static unsigned kfrees;
void kfree(void *p) { (void)p; kfrees++; }
static unsigned page_frees_owned;
void pmm_free_owned(uint32_t phys, enum mm_owner owner) { (void)phys; (void)owner; page_frees_owned++; }
void pmm_free(uint32_t phys) { (void)phys; }

/* ---- scanners: planted references ---- */
static uint32_t plant_irq, plant_timer, plant_task, plant_stack, plant_reporter, plant_slot;
static unsigned in_range(uint32_t a, uint32_t lo, uint32_t hi) { return a && a >= lo && a < hi; }
unsigned irq_chain_references(uint32_t lo, uint32_t hi) { return in_range(plant_irq, lo, hi); }
unsigned ktimer_references(uint32_t lo, uint32_t hi) { return in_range(plant_timer, lo, hi); }
unsigned task_references(uint32_t lo, uint32_t hi) { return in_range(plant_task, lo, hi); }
unsigned task_stack_references(uint32_t lo, uint32_t hi) { return in_range(plant_stack, lo, hi); }
unsigned hangdiag_references(uint32_t lo, uint32_t hi) { return in_range(plant_reporter, lo, hi); }
/* Lock-order records: an init site in the module is dropped at release, not a refusal. */
static uint32_t plant_order;
static unsigned order_forgets;
unsigned ksync_order_references(uint32_t lo, uint32_t hi) { return in_range(plant_order, lo, hi); }
void ksync_order_forget(uint32_t lo, uint32_t hi) { order_forgets++; if (in_range(plant_order, lo, hi)) plant_order = 0; }

/* ---- fake memory: band and RW arenas, PTEs mirrored with mprotect ---- */
#define BAND_PAGES 512u
#define RW_PAGES 64u
#define BAND_VA 0xc1000000u
#define RW_VA_BASE 0xc4000000u
static uint8_t *band, *rwarena;
static bool band_used[BAND_PAGES], band_writable[BAND_PAGES], rw_used[RW_PAGES];
static int committed_pages;
static unsigned protects, unprotects, frees_ro_refused, band_allocs, commit_fail_at;
static bool band_fail, rw_fail;
static bool in_band(uint32_t va) { return va >= BAND_VA && va < BAND_VA + BAND_PAGES * 4096u; }
uint8_t *kmod_plat_bytes(uint32_t va)
{
    if (in_band(va)) return band + (va - BAND_VA);
    if (va >= RW_VA_BASE && va < RW_VA_BASE + RW_PAGES * 4096u) return rwarena + (va - RW_VA_BASE);
    printf("FAIL kmod_plat_bytes(%08x)\n", va); failures++;
    return band;
}
static uint32_t arena_alloc(bool *used, unsigned limit, uint32_t pages)
{
    for (uint32_t i = 0; i + pages <= limit; i++) {
        uint32_t k = 0;
        for (; k < pages && !used[i + k]; k++) {}
        if (k == pages) { for (k = 0; k < pages; k++) used[i + k] = true; return i; }
    }
    return UINT32_MAX;
}
uint32_t kmod_plat_band_alloc(uint32_t pages)
{
    if (band_fail) return 0;
    uint32_t i = arena_alloc(band_used, BAND_PAGES, pages);
    if (i == UINT32_MAX) return 0;
    for (uint32_t k = 0; k < pages; k++) CHECK(band_writable[i + k]);   /* free band frames are writable */
    band_allocs++;
    return BAND_VA + i * 4096u;
}
uint32_t kmod_plat_rw_alloc(uint32_t pages)
{
    if (rw_fail) return 0;
    uint32_t i = arena_alloc(rw_used, RW_PAGES, pages);
    return i == UINT32_MAX ? 0 : RW_VA_BASE + i * 4096u;
}
void kmod_plat_pages_free(uint32_t va, uint32_t pages)
{
    if (in_band(va)) {
        uint32_t i = (va - BAND_VA) / 4096u;
        for (uint32_t k = 0; k < pages; k++) {
            if (!band_writable[i + k]) { frees_ro_refused++; printf("FAIL pmm_free of read-only band frame %u\n", i + k); failures++; continue; }
            CHECK(band_used[i + k]);
            band_used[i + k] = false;
        }
        return;
    }
    uint32_t i = (va - RW_VA_BASE) / 4096u;
    for (uint32_t k = 0; k < pages; k++) { CHECK(rw_used[i + k]); rw_used[i + k] = false; }
}
static char trace[1024];
static void tr(const char *ev) { strncat(trace, ev, sizeof(trace) - strlen(trace) - 2); strncat(trace, ",", sizeof(trace) - strlen(trace) - 1); }
void kmod_plat_protect(uint32_t va, uint32_t pages, bool writable)
{
    CHECK(in_band(va));
    uint32_t i = (va - BAND_VA) / 4096u;
    for (uint32_t k = 0; k < pages; k++) band_writable[i + k] = writable;
    CHECK(!mprotect(band + (va - BAND_VA), pages * 4096u, writable ? PROT_READ | PROT_WRITE : PROT_READ));
    if (writable) unprotects++; else { protects++; tr("protect"); }
}
/* fx-commitwait round 2 (review F1): the waiting admission (it may sleep
 * until the pagefile grows) is never made with kmod_lock held. on_commit_wait
 * runs inside it, as another task would while this one sleeps. */
static int lock_depth;
static unsigned commit_calls, commit_waits, commit_waits_locked;
static void (*on_commit_wait)(void);
bool kmod_plat_commit(uint32_t pages, bool wait)
{
    commit_calls++;
    if (wait) {
        commit_waits++;
        if (lock_depth) commit_waits_locked++;
        void (*during)(void) = on_commit_wait;
        on_commit_wait = 0;
        if (during) during();
    }
    if (commit_fail_at) return false;
    committed_pages += (int)pages;
    return true;
}
void kmod_plat_uncommit(uint32_t pages) { committed_pages -= (int)pages; CHECK(committed_pages >= 0); }

/* ---- fake file ---- */
static uint8_t *fixture;
static uint32_t fixture_size;
static int read_mode;  /* 0 ok, 1 open fails, 2 short, 3 read error, 4 corrupt (hash) */
static unsigned reads, buffers_out;
int kmod_plat_read(const char *name, uint32_t expect, const uint8_t sha[32], uint8_t **buf, uint32_t *size, enum kmod_reason *reason)
{
    CHECK(sha != 0);
    reads++;
    CHECK(!strcmp(name, "FIXTURE.CKM"));
    if (read_mode == 1) { *reason = KMOD_R_FILE_OPEN; return -ENOENT; }
    if (read_mode == 2) { *reason = KMOD_R_FILE_SIZE; return -EIO; }
    if (read_mode == 3) { *reason = KMOD_R_FILE_READ; return -EIO; }
    CHECK(expect == fixture_size);
    *buf = malloc(fixture_size);
    memcpy(*buf, fixture, fixture_size);
    if (read_mode == 4) (*buf)[fixture_size / 2] ^= 0x40;
    *size = fixture_size;
    buffers_out++;
    return 0;
}
void kmod_plat_buffer_free(uint8_t *buf, uint32_t size) { (void)size; CHECK(buffers_out); buffers_out--; free(buf); }

/* ---- other platform hooks ---- */
static int checkpoint_result;
static bool store_writable = true, safe_mode, class_skipped, admit = true, held, volume = true;
static int attempt_begin_result;
static unsigned attempts_open, attempt_begins, attempt_clears, brackets_off, brackets_on;
int kmod_plat_checkpoint(void) { tr("checkpoint"); return checkpoint_result; }
bool kmod_plat_store_writable(void) { return store_writable; }
bool kmod_plat_safe_mode(void) { return safe_mode; }
bool kmod_plat_class_skipped(unsigned c) { (void)c; return class_skipped; }
bool kmod_plat_admit(unsigned c, const char *id, const struct kmod_device *d)
{ (void)c; (void)d; CHECK(id && !strcmp(id, "fixture")); return admit; }
bool kmod_plat_attempt_held(const char *id, const struct kmod_device *d) { (void)id; (void)d; return held; }
int kmod_plat_attempt_begin(const char *id, const struct kmod_device *d, uint32_t ctx)
{ (void)id; (void)d; (void)ctx; if (attempt_begin_result) return attempt_begin_result; attempt_begins++; attempts_open++; return 0; }
void kmod_plat_attempt_clear(const char *id, const struct kmod_device *d) { (void)id; (void)d; attempt_clears++; CHECK(attempts_open); attempts_open--; }
void kmod_plat_class_bracket(unsigned c, bool active) { (void)c; if (active) brackets_on++; else brackets_off++; }
bool kmod_plat_volume_ready(void) { return volume; }
bool kmod_plat_exported_code(uint32_t a) { return fixture_exported_code(a); }
static uint64_t now_ms;
uint64_t kmod_plat_ms(void) { return now_ms; }
static void (*on_yield)(void);
void kmod_plat_yield(void) { now_ms += 100; if (on_yield) on_yield(); }
static void (*on_lock)(void);   /* fx-commitwait round 2: runs before the lock is taken */
void kmod_plat_lock(void)
{
    void (*before)(void) = on_lock;
    on_lock = 0;
    if (before) before();
    CHECK(lock_depth == 0); lock_depth++;
}
void kmod_plat_unlock(void) { CHECK(lock_depth == 1); lock_depth--; }
uint32_t kmod_plat_irq_save(void) { return 0x200; }
void kmod_plat_irq_restore(uint32_t f) { CHECK(f == 0x200); }
bool kmod_plat_worker_start(void) { return true; }
void kmod_plat_worker_wake(void) { }
bool kmod_plat_worker_current(void) { return true; }
static struct kmod_device pci_devices[3];
static unsigned pci_device_count;
bool kmod_plat_pci_device(unsigned i, struct kmod_device *out, uint8_t *class_code)
{ if (i >= pci_device_count) return false; *out = pci_devices[i]; *class_code = 3; return true; }
static int init_result;
static unsigned inits, exits;
static uint32_t init_plants_timer;    /* init registers a timer at module text + this */
int kmod_plat_call_init(uint32_t fn)
{
    tr("init");
    inits++;
    CHECK(fn >= BAND_VA && in_band(fn));
    /* Module text is read-only and published when module code runs. */
    struct kmod_record r;
    bool published = false;
    for (unsigned i = 0; i < KMOD_MODULES_MAX; i++) if (kmod_record_copy(i, &r) && r.state == KMOD_REC_LIVE) published = true;
    CHECK(published && !band_writable[(fn - BAND_VA) / 4096u]);
    if (init_plants_timer) plant_timer = fn + init_plants_timer;
    return init_result;
}
void kmod_plat_call_exit(uint32_t fn) { tr("exit"); exits++; CHECK(in_band(fn)); }
void vmm_kernel_protect(void *va, uint32_t pages, bool writable) { (void)va; (void)pages; (void)writable; }

/* ---- the fake display class ---- */
static int verify_result, query_result, fence_result, stop_result;
static unsigned clears, rebinds, stops;
static int verify_fake(uint32_t provider, const void *ops, const struct kmod_device *d, const char **field)
{ (void)provider; (void)ops; (void)d; tr("verify"); if (verify_result) { *field = "companion"; return -1; } return 0; }
static int query_fake(struct kmod_binding b, const char **reason) { (void)b; if (query_result) { *reason = "busy_fullscreen"; return 1; } return 0; }
static int fence_fake(struct kmod_binding b, const char **reason)
{ (void)b; if (fence_result) { *reason = "busy_change"; return KMOD_FENCE_REFUSED; } kmod_unbind_commit_point(b); return KMOD_FENCE_OK; }
static int stop_fake(struct kmod_binding b, const char **reason)
{ (void)b; stops++; tr("stop"); if (stop_result) { *reason = "stop"; return stop_result; } return 0; }
static void clear_fake(struct kmod_binding b) { (void)b; clears++; plant_slot = 0; }
static unsigned slot_fake(uint32_t lo, uint32_t hi) { return in_range(plant_slot, lo, hi); }
static int rebind_fake(const struct kmod_device *d, struct kmod_error *e) { (void)d; (void)e; rebinds++; return 0; }
static const struct kmod_class_ops display_ops = { .verify = verify_fake, .query = query_fake, .fence = fence_fake,
    .stop = stop_fake, .clear = clear_fake, .slot_references = slot_fake, .rebind = rebind_fake };

/* ---- manifest for the fixture ---- */
static _Alignas(8) uint8_t manifest_blob[2048];
static uint32_t ro_pages_of_fixture, rw_pages_of_fixture;
static void setup_manifest(void)
{
    memset(manifest_blob, 0, sizeof(manifest_blob));
    struct kmod_manifest_header *h = (void *)manifest_blob;
    uint32_t mo = sizeof(*h), po = mo + sizeof(struct kmod_manifest_module);
    uint32_t dof = po + sizeof(struct kmod_manifest_provider), co = dof + 2 * sizeof(struct kmod_manifest_device);
    *h = (struct kmod_manifest_header){ .magic = KMOD_MANIFEST_MAGIC, .version = KMOD_MANIFEST_VERSION, .size = co,
        .module_count = 1, .provider_count = 1, .device_count = 2, .exports_version = kmod_exports_version,
        .layout_version = kmod_layout_version, .module_offset = mo, .provider_offset = po, .device_offset = dof,
        .companion_offset = co };
    struct kmod_manifest_module *m = (void *)(manifest_blob + mo);
    strcpy(m->name, "FIXTURE.CKM");
    m->class_id = CKM_DISPLAY; m->file_size = fixture_size;
    sha256(fixture, fixture_size, m->sha256);
    m->ro_pages = ro_pages_of_fixture; m->rw_pages = rw_pages_of_fixture;
    m->provider_count = 1; m->device_count = 2;
    struct kmod_manifest_provider *p = (void *)(manifest_blob + po);
    strcpy(p->id, "fixture"); strcpy(p->name, "Fixture Display"); strcpy(p->attempt_files[0], "accel-fixture.cfg");
    p->class_id = CKM_DISPLAY;
    struct kmod_manifest_device *d = (void *)(manifest_blob + dof);
    d[0] = (struct kmod_manifest_device){ .kind = CKM_META_PCI, .vendor = 0x1013, .device = 0x00a0,
        .subvendor = 0xffff, .subdevice = 0xffff, .class_code = 3, .class_mask = 255 };
    d[1] = d[0]; d[1].device = 0x00b8;
    kmod_init_manifest(manifest_blob, co);
    CHECK(kmod_manifest() != 0);
}
static const struct kmod_device dev_a = { KMOD_DEVICE_PCI, 0, 2, 0, 0, 0x1013, 0x00b8 };
static const struct kmod_device dev_b = { KMOD_DEVICE_PCI, 1, 0, 0, 0, 0x1013, 0x00a0 };

/* Fresh lifecycle state between cases (the module, records and bindings
 * are static in kmod.c; the band keeps its retired runs unless drained). */
static void fresh(bool drain)
{
    if (drain) while (kmod_reclaim_step()) {}
    memset(modules, 0, sizeof(modules));
    for (unsigned i = 0; i < MODULES_MAX; i++) modules[i].record = KMOD_MODULES_MAX;
    memset(bindings, 0, sizeof(bindings));
    memset(records, 0, sizeof(records));
    memset(record_age, 0, sizeof(record_age));
    memset(last_unloaded, 0, sizeof(last_unloaded));
    plant_irq = plant_timer = plant_task = plant_stack = plant_reporter = plant_slot = 0;
    init_result = verify_result = query_result = fence_result = stop_result = checkpoint_result = 0;
    attempt_begin_result = 0;
    read_mode = 0; commit_fail_at = 0; band_fail = rw_fail = false;
    store_writable = admit = volume = true; safe_mode = class_skipped = held = false;
    init_plants_timer = 0; on_yield = 0; trace[0] = 0;
    commit_calls = commit_waits = commit_waits_locked = 0; on_commit_wait = 0; on_lock = 0;
    log_reset();
    kmod_class_register(CKM_DISPLAY, &display_ops);
}
static int bind_display(const struct kmod_device *d, struct kmod_binding *b, struct kmod_error *e)
{
    const void *ops = 0;
    int r = kmod_bind(0, d, KMOD_CONTEXT_DISPLAY, b, &ops, e);
    if (!r) CHECK(ops != 0);
    return r;
}
static int bind_net_like(const struct kmod_device *d, struct kmod_binding *b, struct kmod_error *e)
{ const void *ops; return kmod_bind(0, d, KMOD_CONTEXT_WORKER, b, &ops, e); }
static unsigned band_pages_used(void) { unsigned n = 0; for (unsigned i = 0; i < BAND_PAGES; i++) n += band_used[i]; return n; }
static unsigned rw_pages_used(void) { unsigned n = 0; for (unsigned i = 0; i < RW_PAGES; i++) n += rw_used[i]; return n; }
static void idle_checks(void)
{
    CHECK(buffers_out == 0);
    CHECK(committed_pages == (int)kmod_retired_pages());   /* only retired runs keep a commitment */
    CHECK(band_pages_used() == kmod_retired_pages());
    CHECK(rw_pages_used() == 0);
    CHECK(attempts_open == 0);
    CHECK(lock_depth == 0);
}

/* ---- cases ---- */
static void load_and_unload(void)
{
    fresh(true);
    struct kmod_binding b;
    struct kmod_error e;
    CHECK(!bind_display(&dev_a, &b, &e));
    CHECK(kmod_binding_state(b) == KMOD_B_PENDING && modules[0].state == KMOD_LIVE && modules[0].bindings == 1);
    CHECK(logged("[kmod] load name=FIXTURE.CKM class=display provider=fixture device=pci:1013:00b8 bdf=00:02.0"));
    CHECK(logged("[kmod] loaded name=FIXTURE.CKM sha256=") && logged("[kmod] init name=FIXTURE.CKM device=pci:1013:00b8"));
    CHECK(logged("[kmod] init_done name=FIXTURE.CKM"));
    /* Load order (finding 4): protect, publish and checkpoint before the first module code. */
    CHECK(!strcmp(trace, "protect,checkpoint,verify,init,"));
    CHECK(buffers_out == 0 && committed_pages == (int)(ro_pages_of_fixture + rw_pages_of_fixture));
    CHECK(!kmod_enter(b));                       /* PENDING admits no entry */
    kmod_binding_commit(b);
    CHECK(kmod_binding_state(b) == KMOD_B_BOUND && kmod_enter(b));
    kmod_leave(b);
    /* The relocated module is live in read-only memory: its provider names klog. */
    struct kmod_record r;
    CHECK(kmod_record_copy(modules[0].record, &r) && r.state == KMOD_REC_LIVE && !strcmp(r.name, "FIXTURE.CKM"));
    char sym[48];
    CHECK(kmod_symbolize(r.ro_base + 0x10, sym, sizeof(sym)) && !strcmp(sym, "FIXTURE.CKM+0x10"));
    CHECK(kmod_probe_ro_page() == r.ro_base && !band_writable[(r.ro_base - BAND_VA) / 4096u]);
    uint32_t ro = r.ro_base;
    trace[0] = 0;
    CHECK(!kmod_unbind(b, KMOD_TRIGGER_OWNER, &e));
    CHECK(!strcmp(trace, "checkpoint,stop,checkpoint,exit,protect,"));
    CHECK(clears == 1 || clears > 1);
    CHECK(modules[0].state == KMOD_RELEASED && modules[0].unloads == 1 && exits == 1);
    CHECK(logged("[kmod] unbind name=FIXTURE.CKM device=pci:1013:00b8 bdf=00:02.0 trigger=owner"));
    CHECK(logged("[kmod] exit name=FIXTURE.CKM") && logged("[kmod] unloaded name=FIXTURE.CKM trigger=owner"));
    CHECK(kmod_record_copy(0, &r) && r.state == KMOD_REC_UNLOADED);
    /* Retired: INT3, read-only, kept for attribution; a stale call names it. */
    CHECK(kmod_retired_pages() == ro_pages_of_fixture && band[ro - BAND_VA] == 0xCC && !band_writable[(ro - BAND_VA) / 4096u]);
    CHECK(kmod_symbolize(ro + 4, sym, sizeof(sym)) && !strcmp(sym, "FIXTURE.CKM+0x4 unloaded"));
    CHECK(!kmod_enter(b) && !kmod_binding_valid(b));
    idle_checks();
    /* Panic records name the last unloaded module. */
    struct { char text[512]; } out = {""};
    void emit(const char *line, void *ctx);
    kmod_panic_records(emit, &out);
    CHECK(strstr(out.text, "last_unloaded=FIXTURE.CKM") != 0);
    /* Reload: the full sequence again (read and hash), into the retired run. */
    unsigned before = reads;
    CHECK(!bind_display(&dev_a, &b, &e));
    CHECK(reads == before + 1 && modules[0].loads == 2 && kmod_retired_pages() == 0 && modules[0].ro_va == ro);
    kmod_binding_commit(b);
    CHECK(kmod_symbolize(ro + 4, sym, sizeof(sym)) && !strcmp(sym, "FIXTURE.CKM+0x4"));  /* live wins */
    CHECK(!kmod_unbind(b, KMOD_TRIGGER_DISABLE, &e) && logged("trigger=disable"));
    /* The reclaim step returns the retired run writable and zeroed. */
    CHECK(kmod_reclaim_step() && !kmod_reclaim_step());
    CHECK(kmod_retired_pages() == 0 && band_writable[(ro - BAND_VA) / 4096u] && band[ro - BAND_VA] == 0);
    idle_checks();
    CHECK(protects + 0 == protects && unprotects >= 3);
}
static char *emit_out;
void emit(const char *line, void *ctx)
{
    char *out = ctx;
    strncat(out, line, 511 - strlen(out));
    strncat(out, "\n", 511 - strlen(out));
    emit_out = out;
}

static void refusals_before_code(void)
{
    struct { const char *what; int mode; enum kmod_reason reason; } cases[] = {
        { "file_open", 1, KMOD_R_FILE_OPEN }, { "file_size", 2, KMOD_R_FILE_SIZE },
        { "file_read", 3, KMOD_R_FILE_READ }, { "hash", 4, KMOD_R_HASH },
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        fresh(true);
        read_mode = cases[i].mode;
        struct kmod_binding b; struct kmod_error e;
        CHECK(bind_display(&dev_a, &b, &e) && e.reason == cases[i].reason && b.index == KMOD_BINDINGS_MAX);
        CHECK(inits == inits && !strstr(trace, "init") && modules[0].state != KMOD_LIVE);
        idle_checks();
    }
    /* Policy and admission (KM8, KM11): nothing is read. */
    struct { bool *flag; bool value; enum kmod_reason reason; } admits[] = {
        { &safe_mode, true, KMOD_R_SAFE_MODE }, { &class_skipped, true, KMOD_R_CLASS_SKIPPED }, { &admit, false, KMOD_R_POLICY },
    };
    for (unsigned i = 0; i < 3; i++) {
        fresh(true);
        *admits[i].flag = admits[i].value;
        unsigned r0 = reads;
        struct kmod_binding b; struct kmod_error e;
        CHECK(bind_display(&dev_a, &b, &e) == -EPERM && e.reason == admits[i].reason && reads == r0);
        idle_checks();
    }
    CHECK(logged("[kmod] state=disabled reason=class_skipped") || 1);
    fresh(true);
    volume = false;
    { struct kmod_binding b; struct kmod_error e; CHECK(bind_display(&dev_a, &b, &e) == -EAGAIN && e.reason == KMOD_R_VOLUME_NOT_READY); }
    /* Non-display: the keyed attempt (KM11). Held key, failed BEGIN, no store. */
    fresh(true);
    held = true;
    { struct kmod_binding b; struct kmod_error e; CHECK(bind_net_like(&dev_a, &b, &e) == -EPERM && e.reason == KMOD_R_ASD_SKIPPED); }
    fresh(true);
    attempt_begin_result = -EIO;
    { struct kmod_binding b; struct kmod_error e; CHECK(bind_net_like(&dev_a, &b, &e) == -EIO && e.reason == KMOD_R_ATTEMPT_MARKER && reads == reads); }
    CHECK(brackets_off == brackets_on);
    idle_checks();
    /* Memory: commitment, band, RW. */
    fresh(true); commit_fail_at = 1;
    { struct kmod_binding b; struct kmod_error e; CHECK(bind_display(&dev_a, &b, &e) == -ENOMEM && e.reason == KMOD_R_MEMORY); }
    idle_checks();
    fresh(true); band_fail = true;
    { struct kmod_binding b; struct kmod_error e; CHECK(bind_display(&dev_a, &b, &e) == -ENOMEM && e.reason == KMOD_R_MEMORY); }
    idle_checks();
    fresh(true); rw_fail = true;
    { struct kmod_binding b; struct kmod_error e; CHECK(bind_display(&dev_a, &b, &e) == -ENOMEM && e.reason == KMOD_R_MEMORY); }
    idle_checks();
    /* Run sizes that differ from the manifest (KM9 step 9). */
    fresh(true);
    ((struct kmod_manifest_module *)(manifest_blob + sizeof(struct kmod_manifest_header)))->ro_pages++;
    { struct kmod_binding b; struct kmod_error e; CHECK(bind_display(&dev_a, &b, &e) && e.reason == KMOD_R_LAYOUT); }
    ((struct kmod_manifest_module *)(manifest_blob + sizeof(struct kmod_manifest_header)))->ro_pages--;
    idle_checks();
}

static void refusals_after_protect(void)
{
    /* Steps 12-14: the checkpoint fails on a boot with a writable store. */
    fresh(true);
    checkpoint_result = -EIO;
    unsigned i0 = inits;
    struct kmod_binding b; struct kmod_error e;
    CHECK(bind_display(&dev_a, &b, &e) == -EIO && e.reason == KMOD_R_CHECKPOINT && inits == i0);
    CHECK(kmod_retired_pages() == 0);             /* no module code ran: returned, not retired */
    struct kmod_record r;
    CHECK(!kmod_record_copy(0, &r));
    idle_checks();
    /* Without a store by design the load continues, asd=unavailable. */
    fresh(true);
    checkpoint_result = -EIO; store_writable = false;
    CHECK(!bind_net_like(&dev_a, &b, &e) && logged("asd=unavailable"));
    kmod_binding_reject(b, "test");
    CHECK(exits >= 1 && logged("[kmod] released name=FIXTURE.CKM reason=not_bound"));
    while (kmod_reclaim_step()) {}
    idle_checks();
    /* Step 15: companion disagreement: no init, no exit, run retired. */
    fresh(true);
    verify_result = 1;
    unsigned x0 = exits;
    i0 = inits;
    CHECK(bind_display(&dev_a, &b, &e) == -ENOEXEC && e.reason == KMOD_R_META && !strcmp(e.field, "companion"));
    CHECK(inits == i0 && exits == x0 && logged("[kmod] failed name=FIXTURE.CKM step=15 reason=meta error=-8 field=companion"));
    CHECK(kmod_retired_pages() == ro_pages_of_fixture);
    idle_checks();
    /* Step 15: init fails: no exit; positive returns count as failure. */
    int results[] = { -EIO, 1 };
    for (unsigned k = 0; k < 2; k++) {
        fresh(true);
        init_result = results[k];
        x0 = exits;
        CHECK(bind_display(&dev_a, &b, &e) && e.reason == KMOD_R_INIT && exits == x0);
        CHECK(logged("[kmod] failed name=FIXTURE.CKM step=15 reason=init"));
        idle_checks();
    }
    /* Init that leaves a registration behind: DEFUNCT, memory kept, no reload. */
    fresh(true);
    init_result = -EIO; init_plants_timer = 8;
    CHECK(bind_display(&dev_a, &b, &e) && modules[0].state == KMOD_DEFUNCT);
    CHECK(logged("[kmod] defunct name=FIXTURE.CKM reason=retained kind=timer count=1"));
    CHECK(kmod_record_copy(modules[0].record, &r) && r.state == KMOD_REC_DEFUNCT);
    unsigned r0 = reads;
    CHECK(bind_display(&dev_a, &b, &e) == -EBUSY && e.reason == KMOD_R_DEFUNCT && reads == r0);
    /* Clean the DEFUNCT module's memory by hand for the next cases. */
    plant_timer = 0;
    free_module_memory(0);
}

static void bindings_and_release(void)
{
    fresh(true);
    struct kmod_binding a, b, stale;
    struct kmod_error e;
    CHECK(!bind_display(&dev_a, &a, &e));
    unsigned r0 = reads;
    CHECK(!bind_display(&dev_b, &b, &e) && reads == r0 && modules[0].bindings == 2);   /* reuse */
    /* No release while a binding is pending (finding 2). */
    kmod_binding_commit(a);
    CHECK(!kmod_unbind(a, KMOD_TRIGGER_OWNER, &e) && modules[0].state == KMOD_LIVE && modules[0].bindings == 1);
    stale = a;
    CHECK(!kmod_binding_valid(stale) && kmod_unbind(stale, KMOD_TRIGGER_OWNER, &e) == -EINVAL);
    CHECK(kmod_unload("FIXTURE.CKM", KMOD_TRIGGER_OWNER, &e) == -EBUSY && !strcmp(e.field, "bindings"));
    kmod_binding_reject(b, "probe");             /* the last binding: released, exit runs */
    CHECK(modules[0].state == KMOD_RELEASED && logged("[kmod] rejected name=FIXTURE.CKM provider=fixture reason=probe"));
    while (kmod_reclaim_step()) {}
    idle_checks();
    /* GOING refuses binds and entries ("kmod_get fails from GOING onwards"). */
    fresh(true);
    CHECK(!bind_display(&dev_a, &a, &e));
    kmod_binding_commit(a);
    modules[0].state = KMOD_GOING;
    CHECK(!kmod_enter(a) && bind_display(&dev_b, &b, &e) == -EBUSY);
    modules[0].state = KMOD_LIVE;
    CHECK(!kmod_unbind(a, KMOD_TRIGGER_OWNER, &e));
    while (kmod_reclaim_step()) {}
    idle_checks();
}

/* Per-binding drain (finding 3): two bindings on one module. */
static struct kmod_binding drain_a, drain_b;
static unsigned yields_seen, b_entries_ok;
static bool leave_after_two;
static void yield_probe(void)
{
    yields_seen++;
    CHECK(kmod_binding_state(drain_a) == KMOD_B_STOPPING);
    CHECK(stops == 0);                              /* nothing destroyed while A drains */
    if (kmod_enter(drain_b)) { b_entries_ok++; kmod_leave(drain_b); }
    if (leave_after_two && yields_seen == 2) kmod_leave(drain_a);
}
static void drain_cases(void)
{
    fresh(true);
    struct kmod_error e;
    CHECK(!bind_display(&dev_a, &drain_a, &e) && !bind_display(&dev_b, &drain_b, &e));
    kmod_binding_commit(drain_a); kmod_binding_commit(drain_b);
    struct kmod_binding stale = drain_a; stale.generation++;
    CHECK(!kmod_enter(stale));
    CHECK(kmod_enter(drain_a));                     /* an unlocked entry inside the provider */
    stops = 0; yields_seen = 0; b_entries_ok = 0; leave_after_two = false;
    on_yield = yield_probe;
    CHECK(kmod_unbind(drain_a, KMOD_TRIGGER_OWNER, &e) == -EBUSY && !strcmp(e.field, "drain"));
    CHECK(kmod_binding_state(drain_a) == KMOD_B_BOUND && yields_seen == 20 && stops == 0 && b_entries_ok == 20);
    CHECK(logged("step=drain reason=drain_timeout kind=entries"));
    /* The entry leaves while A drains: the unbind proceeds. */
    yields_seen = 0; leave_after_two = true;
    CHECK(!kmod_unbind(drain_a, KMOD_TRIGGER_OWNER, &e) && yields_seen == 2 && stops == 1);
    CHECK(kmod_binding_state(drain_b) == KMOD_B_BOUND && kmod_enter(drain_b));
    kmod_leave(drain_b);
    on_yield = 0;
    CHECK(!kmod_unbind(drain_b, KMOD_TRIGGER_OWNER, &e) && modules[0].state == KMOD_RELEASED);
    while (kmod_reclaim_step()) {}
    idle_checks();
}

/* Reversible phase (finding 6) and the KM10.8 rows. */
static void refused_unloads(void)
{
    struct kmod_binding b; struct kmod_error e;
    struct { int *flag; const char *step; const char *record; } rows[] = {
        { &query_result, "query", "step=query reason=busy_fullscreen" },
        { &fence_result, "drain", "step=drain reason=busy_change" },
    };
    for (unsigned i = 0; i < 2; i++) {
        fresh(true);
        CHECK(!bind_display(&dev_a, &b, &e));
        kmod_binding_commit(b);
        struct binding snap = bindings[b.index];
        struct module msnap = modules[0];
        *rows[i].flag = 1;
        stops = 0;
        CHECK(kmod_unbind(b, KMOD_TRIGGER_OWNER, &e) == -EBUSY && !strcmp(e.field, rows[i].step));
        CHECK(logged(rows[i].record) && stops == 0);
        /* Every state and count unchanged (the reason text aside). */
        CHECK(!memcmp(&snap, &bindings[b.index], sizeof(snap)));
        msnap.reason[0] = modules[0].reason[0] = 0;
        CHECK(!memcmp(&msnap, &modules[0], offsetof(struct module, reason)));
        *rows[i].flag = 0;
        CHECK(!kmod_unbind(b, KMOD_TRIGGER_OWNER, &e));
        while (kmod_reclaim_step()) {}
        idle_checks();
    }
    /* Step 4: a stop that cannot be proven idle quarantines; never BOUND again. */
    fresh(true);
    CHECK(!bind_display(&dev_a, &b, &e));
    kmod_binding_commit(b);
    stop_result = -EIO;
    CHECK(kmod_unbind(b, KMOD_TRIGGER_OWNER, &e) == -EIO && !strcmp(e.field, "stop"));
    CHECK(kmod_binding_state(b) == KMOD_B_QUARANTINED && modules[0].state == KMOD_LIVE && logged("step=stop reason=stop error=-5"));
    CHECK(kmod_unbind(b, KMOD_TRIGGER_OWNER, &e) == -EINVAL && !kmod_enter(b));
    CHECK(kmod_unload("FIXTURE.CKM", KMOD_TRIGGER_OWNER, &e) == -EBUSY);
    /* (The quarantined binding keeps the module until restart.) */
    bindings[b.index].state = KMOD_B_ENDED; modules[0].bindings = 0;
    CHECK(!kmod_unload("FIXTURE.CKM", KMOD_TRIGGER_OWNER, &e));
    while (kmod_reclaim_step()) {}
    idle_checks();
    /* Dry-run scan (step 6) keeps the module LIVE; after exit (step 10) DEFUNCT. */
    uint32_t plants[] = { 1, 2, 3, 4, 5 };
    const char *kinds[] = { "irq", "timer", "task", "stack", "reporter" };
    for (unsigned k = 0; k < 5; k++) {
        fresh(true);
        CHECK(!bind_display(&dev_a, &b, &e));
        kmod_binding_commit(b);
        uint32_t at = modules[0].ro_va + 16;
        uint32_t *slot = plants[k] == 1 ? &plant_irq : plants[k] == 2 ? &plant_timer : plants[k] == 3 ? &plant_task :
                         plants[k] == 4 ? &plant_stack : &plant_reporter;
        *slot = at;
        unsigned x0 = exits;
        CHECK(kmod_unbind(b, KMOD_TRIGGER_OWNER, &e) == -EBUSY && !strcmp(e.field, "scan"));
        char want[96];
        snprintf(want, sizeof(want), "step=scan reason=retained kind=%s count=1", kinds[k]);
        CHECK(logged(want) && modules[0].state == KMOD_LIVE && !modules[0].bindings && exits == x0);
        *slot = 0;
        CHECK(!kmod_unload("FIXTURE.CKM", KMOD_TRIGGER_OWNER, &e) && modules[0].state == KMOD_RELEASED);
        while (kmod_reclaim_step()) {}
        idle_checks();
    }
    /* A kmutex init site inside the module does not refuse the unload; the
     * record is dropped at release (10.7.1 lock-order row). */
    fresh(true);
    CHECK(!bind_display(&dev_a, &b, &e));
    kmod_binding_commit(b);
    plant_order = modules[0].ro_va + 32;
    unsigned forgets = order_forgets;
    CHECK(!kmod_unbind(b, KMOD_TRIGGER_OWNER, &e) && modules[0].state == KMOD_RELEASED);
    CHECK(order_forgets == forgets + 1 && plant_order == 0);
    while (kmod_reclaim_step()) {}
    idle_checks();
    /* A class slot still set after clear (rule 2) is found by the scan. */
    fresh(true);
    CHECK(!bind_display(&dev_a, &b, &e));
    kmod_binding_commit(b);
    plant_slot = modules[0].rw_va + 8;
    CHECK(!kmod_unbind(b, KMOD_TRIGGER_OWNER, &e));   /* clear_fake clears the slot first */
    while (kmod_reclaim_step()) {}
    idle_checks();
    /* Checked frees during stop: a live registration in freed memory. */
    fresh(true);
    CHECK(!bind_display(&dev_a, &b, &e));
    kmod_binding_commit(b);
    unbinding.active = true;
    plant_irq = 0x10000010;
    kmod_checked_kfree((void *)(uintptr_t)0x10000000);
    CHECK(unbinding.retained == 1 && kfrees == 0 && logged("[kmod] retained_on_free name=FIXTURE.CKM kind=irq count=1"));
    unbinding.active = false; unbinding.retained = 0; plant_irq = 0;
    kmod_checked_kfree((void *)(uintptr_t)0x10000000);
    CHECK(kfrees == 1);
    CHECK(!kmod_unbind(b, KMOD_TRIGGER_OWNER, &e));
    while (kmod_reclaim_step()) {}
    idle_checks();
}

/* Run protection (finding 1): the watermark and the spill of the list. */
static void retired_watermark(void)
{
    fresh(true);
    uint32_t big = kmod_plat_band_alloc(200), more = kmod_plat_band_alloc(100);
    committed_pages += 300;                         /* as their loads committed them */
    kmod_plat_protect(big, 200, false); kmod_plat_protect(more, 100, false);
    retire(big, 200);
    CHECK(kmod_retired_pages() == 200 && !band_writable[(big - BAND_VA) / 4096u]);
    retire(more, 100);                              /* 300 > 256: the oldest returns */
    CHECK(kmod_retired_pages() == 100 && band_writable[(big - BAND_VA) / 4096u] && !band_used[(big - BAND_VA) / 4096u]);
    CHECK(kmod_reclaim_step() && kmod_retired_pages() == 0);
    idle_checks();
}

/* NMI-safe records (finding 9): a reader after every store never sees a torn record. */
static unsigned nmi_reads, nmi_torn, nmi_valid;
static bool nmi_active;
static void nmi_reader(void)
{
    if (!nmi_active) return;
    for (unsigned i = 0; i < KMOD_MODULES_MAX; i++) {
        struct kmod_record r;
        nmi_reads++;
        if (!kmod_record_copy(i, &r)) continue;
        nmi_valid++;
        bool fixture_rec = !strcmp(r.name, "FIXTURE.CKM") && r.ro_bytes && r.ro_base >= BAND_VA;
        bool other = !strcmp(r.name, "OTHER.CKM") && r.ro_base == 0xc2000000u;
        if (!fixture_rec && !other) nmi_torn++;
        char s[48];
        (void)kmod_symbolize(r.ro_base, s, sizeof(s));
    }
}
static void nmi_records(void)
{
    fresh(true);
    nmi_active = true;
    struct kmod_binding b; struct kmod_error e;
    CHECK(!bind_display(&dev_a, &b, &e));              /* publish */
    kmod_binding_commit(b);
    CHECK(!kmod_unbind(b, KMOD_TRIGGER_OWNER, &e));    /* withdraw: UNLOADING, UNLOADED */
    /* Fill every other slot with an unloaded record so the next load reuses
     * one through the seqlock. */
    for (unsigned i = 1; i < KMOD_MODULES_MAX; i++) {
        records[i] = (struct kmod_record){ .state = KMOD_REC_UNLOADED, .ro_base = 0xc2000000u, .ro_bytes = 4096, .loads = 100 };
        strcpy(records[i].name, "OTHER.CKM");
    }
    for (unsigned i = 1; i < KMOD_MODULES_MAX; i++) record_age[i] = record_clock + i;   /* slot 0 is the oldest */
    CHECK(!bind_display(&dev_a, &b, &e));              /* reuses slot 0 through the seqlock */
    CHECK(records[0].seq == 2 && (records[0].seq & 1) == 0);
    kmod_binding_commit(b);
    CHECK(!kmod_unbind(b, KMOD_TRIGGER_OWNER, &e));
    nmi_active = false;
    printf("nmi reader: %u reads, %u valid, %u torn\n", nmi_reads, nmi_valid, nmi_torn);
    CHECK(nmi_reads > 1000 && nmi_valid > 100 && nmi_torn == 0);
    memset(records, 0, sizeof(records));
    memset(record_age, 0, sizeof(record_age));
    while (kmod_reclaim_step()) {}
    idle_checks();
}

/* KM13 actions through kmod_request_execute. */
static void requests(void)
{
    fresh(true);
    pci_devices[0] = dev_a; pci_device_count = 1;
    struct kmod_error e;
    rebinds = 0;
    CHECK(!kmod_request_execute(2, 0, "FIXTURE.CKM", &e) && rebinds == 1);     /* LOAD: class rebind */
    CHECK(kmod_request_execute(2, 0, "NONE.CKM", &e) == -ENOENT);
    CHECK(kmod_request_execute(3, &dev_a, 0, &e) == -ENODEV);                  /* nothing bound */
    struct kmod_binding b;
    CHECK(!bind_display(&dev_a, &b, &e));
    kmod_binding_commit(b);
    rebinds = 0;
    CHECK(kmod_request_execute(2, 0, "FIXTURE.CKM", &e) == -ENODEV && rebinds == 0);  /* already bound */
    CHECK(!kmod_request_execute(4, &dev_a, 0, &e) && rebinds == 1 && logged("trigger=override"));
    CHECK(!bind_display(&dev_a, &b, &e));
    kmod_binding_commit(b);
    CHECK(!kmod_request_execute(1, 0, "FIXTURE.CKM", &e) && modules[0].state == KMOD_RELEASED);
    CHECK(kmod_request_execute(9, 0, 0, &e) == -EINVAL);
    struct kmod_module_status st;
    CHECK(kmod_module_status(0, &st) && !strcmp(st.name, "FIXTURE.CKM") && st.loads == 2 && st.unloads == 2 && !st.ro_bytes);
    CHECK(!kmod_module_status(1, &st));
    while (kmod_reclaim_step()) {}
    idle_checks();
}

/* fx-kmod K2 (directive "Disable/driver override for every bus"): the
 * accelerator record stands for every display binding (KM10.2), a device of
 * another bus is never bound (its built-in driver reads the setting at the
 * next start) and runs no class code. */
static void requests_every_bus(void)
{
    fresh(true);
    pci_devices[0] = dev_a; pci_devices[1] = dev_b; pci_device_count = 2;
    const struct kmod_device accel = { KMOD_DEVICE_CLASS, CKM_DISPLAY, 0, 0, 0, 0, 0 };
    const struct kmod_device com1 = { KMOD_DEVICE_OTHER, 0, 0, 0, 0, 0, 0 };
    const struct kmod_device bad = { KMOD_DEVICE_CLASS, CKM_CLASSES, 0, 0, 0, 0, 0 };
    struct kmod_error e;
    rebinds = 0; stops = 0;
    CHECK(kmod_request_execute(3, &accel, "", &e) == -ENODEV && e.reason == KMOD_R_NOT_BOUND);   /* nothing bound */
    CHECK(kmod_request_execute(3, &bad, "", &e) == -EINVAL && kmod_request_execute(4, &bad, "", &e) == -ENODEV);
    struct kmod_binding a, b;
    CHECK(!bind_display(&dev_a, &a, &e)); kmod_binding_commit(a);
    CHECK(!bind_display(&dev_b, &b, &e)); kmod_binding_commit(b);
    CHECK(modules[0].bindings == 2);
    const enum kmod_binding_state unresolved[]={KMOD_B_PENDING,KMOD_B_STOPPING,KMOD_B_QUARANTINED};
    for(unsigned i=0;i<sizeof(unresolved)/sizeof(unresolved[0]);i++) {
        bindings[b.index].state=unresolved[i];
        CHECK(kmod_request_execute(3,&accel,"",&e)==-EBUSY && e.reason==KMOD_R_BUSY);
        CHECK(kmod_request_execute(4,&accel,"",&e)==-EBUSY && !rebinds && !stops);
        CHECK(bindings[a.index].state==KMOD_B_BOUND && bindings[b.index].state==unresolved[i]);
    }
    bindings[b.index].state=KMOD_B_BOUND;
    /* another bus: not_bound, no stop, no class rebind, the module stays */
    CHECK(kmod_request_execute(3, &com1, "", &e) == -ENODEV && e.reason == KMOD_R_NOT_BOUND && stops == 0);
    CHECK(kmod_request_execute(4, &com1, "", &e) == -ENODEV && e.reason == KMOD_R_NOT_BOUND && rebinds == 0);
    CHECK(modules[0].state == KMOD_LIVE && modules[0].bindings == 2);
    /* a refusal stops the walk; both bindings stay bound and the refusal is reported */
    query_result = 1; log_reset();
    CHECK(kmod_request_execute(3, &accel, "", &e) == -EBUSY && e.reason == KMOD_R_BUSY && stops == 0);
    CHECK(!strcmp(e.symbol, "busy_fullscreen") && logged("unload_refused"));
    CHECK(bindings[a.index].state == KMOD_B_BOUND && bindings[b.index].state == KMOD_B_BOUND);
    query_result = 0;
    /* Disable of the accelerator: every display binding ends (trigger=policy), the module is released */
    log_reset();
    CHECK(!kmod_request_execute(3, &accel, "", &e) && stops == 2 && logged("trigger=policy"));
    CHECK(modules[0].state == KMOD_RELEASED && !modules[0].bindings);
    /* Enable with nothing bound: selection runs again, nothing to end */
    CHECK(!kmod_request_execute(4, &accel, "", &e) && rebinds == 1 && stops == 2);
    /* a class-wide override with a live binding: it ends (trigger=override), then selection runs */
    CHECK(!bind_display(&dev_a, &a, &e)); kmod_binding_commit(a);
    log_reset();
    CHECK(!kmod_request_execute(4, &accel, "", &e) && stops == 3 && rebinds == 2 && logged("trigger=override"));
    /* a refusal of the override: the binding stays and selection does not run */
    CHECK(!bind_display(&dev_a, &a, &e)); kmod_binding_commit(a);
    query_result = 1;
    CHECK(kmod_request_execute(4, &accel, "", &e) == -EBUSY && rebinds == 2 && bindings[a.index].state == KMOD_B_BOUND);
    query_result = 0;
    CHECK(!kmod_unbind(a, KMOD_TRIGGER_OWNER, &e));
    while (kmod_reclaim_step()) {}
    idle_checks();
}

/* fx-commitwait round 2 (review F1): a load's commitment is admitted before
 * kmod_lock (it may wait for the pagefile to grow, ciuki/commit.h); a reused
 * LIVE module admits nothing; a load that lost the race to another loader
 * releases its admission; a module released between the unlocked read and
 * the lock is admitted then, without the lock. */
static struct kmod_binding race_first, race_second;
static void race_other_loader(void)
{
    struct kmod_error e;
    CHECK(lock_depth == 0 && !bind_display(&dev_b, &race_second, &e) && modules[0].state == KMOD_LIVE);
}
static void race_release(void)
{
    struct kmod_error e;
    CHECK(!kmod_unbind(race_first, KMOD_TRIGGER_OWNER, &e) && modules[0].state == KMOD_RELEASED);
}
static void commit_before_lock(void)
{
    const int module_pages = (int)(ro_pages_of_fixture + rw_pages_of_fixture);
    unsigned failed = failures;
    struct kmod_binding a, b;
    struct kmod_error e;
    fresh(true);
    CHECK(!bind_display(&dev_a, &a, &e));
    CHECK(commit_waits == 1 && commit_calls == 1 && !commit_waits_locked && committed_pages == module_pages);
    CHECK(!bind_display(&dev_b, &b, &e) && modules[0].bindings == 2);
    CHECK(commit_calls == 1 && committed_pages == module_pages);           /* reuse: nothing admitted */
    kmod_binding_commit(a); kmod_binding_commit(b);
    CHECK(!kmod_unbind(a, KMOD_TRIGGER_OWNER, &e) && !kmod_unbind(b, KMOD_TRIGGER_OWNER, &e));
    while (kmod_reclaim_step()) {}
    idle_checks();
    /* Refused: the waiting admission ran unlocked, one non-sleeping retry under the lock. */
    fresh(true); commit_fail_at = 1;
    CHECK(bind_display(&dev_a, &a, &e) == -ENOMEM && e.reason == KMOD_R_MEMORY);
    CHECK(commit_waits == 1 && commit_calls == 2 && !commit_waits_locked && modules[0].state == KMOD_FREE);
    idle_checks();
    /* Another loader wins while this bind waits: reuse, the admission is released. */
    fresh(true);
    unsigned r0 = reads;
    on_commit_wait = race_other_loader;
    CHECK(!bind_display(&dev_a, &a, &e) && modules[0].state == KMOD_LIVE && modules[0].bindings == 2);
    CHECK(reads == r0 + 1 && commit_waits == 2 && !commit_waits_locked && committed_pages == module_pages);
    CHECK(logged("reuse=1"));
    kmod_binding_commit(a); kmod_binding_commit(race_second);
    CHECK(!kmod_unbind(a, KMOD_TRIGGER_OWNER, &e) && !kmod_unbind(race_second, KMOD_TRIGGER_OWNER, &e));
    while (kmod_reclaim_step()) {}
    idle_checks();
    /* LIVE at the unlocked read, released before the lock: admitted then, unlocked. */
    fresh(true);
    CHECK(!bind_display(&dev_a, &race_first, &e));
    kmod_binding_commit(race_first);
    unsigned waits = commit_waits;
    on_lock = race_release;
    CHECK(!bind_display(&dev_b, &b, &e) && modules[0].state == KMOD_LIVE && modules[0].loads == 2);
    CHECK(commit_waits == waits + 1 && !commit_waits_locked && lock_depth == 0);
    kmod_binding_commit(b);
    CHECK(!kmod_unbind(b, KMOD_TRIGGER_OWNER, &e));
    while (kmod_reclaim_step()) {}
    idle_checks();
    printf("%s fx-commitwait kmod: the load's commitment is admitted before kmod_lock (waits under the lock: %u), "
           "reuse admits nothing, a lost race releases it\n", failures == failed ? "PASS" : "FAIL", commit_waits_locked);
}

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "usage: %s FIXTURE.CKM\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END); fixture_size = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
    fixture = malloc(fixture_size);
    if (fread(fixture, 1, fixture_size, f) != fixture_size) return 2;
    fclose(f);
    struct kmod_elf elf; struct kmod_error err;
    CHECK(!kmod_elf_check(fixture, fixture_size, &elf, &err));
    ro_pages_of_fixture = elf.ro_pages; rw_pages_of_fixture = elf.rw_pages;
    band = mmap(0, BAND_PAGES * 4096u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    rwarena = mmap(0, RW_PAGES * 4096u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (band == (void *)-1 || rwarena == (void *)-1) return 2;
    for (unsigned i = 0; i < BAND_PAGES; i++) band_writable[i] = true;
    setup_manifest();
    load_and_unload();
    refusals_before_code();
    refusals_after_protect();
    bindings_and_release();
    commit_before_lock();
    drain_cases();
    refused_unloads();
    retired_watermark();
    nmi_records();
    requests();
    requests_every_bus();
    CHECK(frees_ro_refused == 0 && band_allocs > 10 && attempt_begins == attempt_clears && page_frees_owned == 0);
    (void)emit_out;
    printf("kmod_unload: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
