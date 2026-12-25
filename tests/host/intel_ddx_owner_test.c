/* Original DDX/agpgart composed with the real Intel display transaction.
 * Only fbdev/registry/VMM and privileged I/O are modelled here.
 * SPDX-License-Identifier: MIT */
#define INTEL_DDX_GTT_FIXTURE_ONLY 1
#include "intel_ddx_gtt_test.c"
#include "../../src/kernel/drivers/video/intelddx/owner.h"
#include <ciuki/timing.h>
#include <ciuki/hw_delay.h>
#include <ciuki/fbdev_native.h>
extern unsigned xddx_references(uint32_t, uint32_t);
/* fx-intelops round 4 item 3: the transaction's i810 DRM module (the real
 * Linux v6.1.100 module, owner glue and libdrm provider, host-linked). */
#include "../../src/kernel/drivers/video/i810/drm_owner.h"
#include "../../src/kernel/drivers/video/i810/drm_provider.h"
#include "../../src/kernel/drivers/video/i810/mesa_module.h"
#ifndef __user
#define __user
#endif
#define CIUKI_DRM_PORT 1
#include "../../third_party/linux-dri1-drm/i810/i810_drm.h"
#include "../../sdk/mesa/drivers/i810/wire.h"
#include "intel_ddx_owner_mesa.h"
#include "../../sdk/mesa/drivers/i810/glx_wire.h"
void i810_drm_host_aperture_changed(void) { aperture_refresh(); }
void intel_module_backend_begin(void *,uint32_t,uint32_t,uint32_t,void (*)(void));
int intel_module_backend_exchange(void *,struct ciuki_w32_render3d_args *,void *);
void intel_module_backend_end(void);
static unsigned drm_pages, drm_logs;
void *i810_drm_host_alloc(size_t n);
void i810_drm_host_free(void *p, size_t n);
void *i810_drm_host_page(uint32_t *bus) { void *p = aligned_alloc(4096, 4096); if (p) { drm_pages++; *bus = 0x01ff0000u; } return p; }
void i810_drm_host_page_free(void *p, uint32_t bus) { CHECK(p && bus == 0x01ff0000u && drm_pages); drm_pages--; free(p); }
uint64_t i810_drm_host_now(void);
void i810_drm_host_delay(uint32_t us);
void i810_drm_host_log(const char *line) { (void)line; drm_logs++; }
struct uapi_version {                   /* include/uapi/drm/drm.h struct drm_version */
    int major, minor, patchlevel;
    size_t name_len; char *name; size_t date_len; char *date; size_t desc_len; char *desc;
};
#define DRM_IOC(dir, nr, bytes) (((uint32_t)(dir) << 30) | ((uint32_t)(bytes) << 16) | ('d' << 8) | (nr))

static struct resource resources[32];
static unsigned resource_count, change_begins, change_ends, commits, windows, host_allocs;
static unsigned fail_claim, fail_mapping, claim_calls, mapping_calls;
static unsigned fail_owner_alloc, owner_alloc_calls;
unsigned intel_owner_allocation_count(void) { return owner_alloc_calls; }
static bool changing, taken, stopped, fail_stop, fail_restore, lose_config;
static struct fb_device firmware, current;
static struct pci_func gpu, bridge;
static struct fn *igd;
static fbdev_native_provider_fn provider;
static void *provider_ctx;
static gen_t publication_serial;
static bool attached, fail_publish, retain_publish, fail_attach, fail_withdraw, fail_front_map;
static unsigned front_maps, front_unmaps, front_callbacks;
static int front_applied = VMM_CACHE_WC;
static const struct accel_ops *native_ops;
static struct fb_device native_frame;
static bool callback_reentry;
static int callback_error;
static int refused_front(void *ctx, const struct intel_ddx_front *front)
{ (void)ctx; (void)front; CHECK(false); return -5; }

const struct fb_device *fbdev_get(void) { return &current; }
const struct pci_func *display_driver_owner(void) { return &gpu; }
unsigned pci_count(void) { return 1; }
const struct pci_func *pci_get(unsigned i) { CHECK(!i); return &bridge; }
uint32_t i810_aperture_bytes(const struct pci_func *p) { CHECK(p == &gpu); return APERTURE; }
bool video_disjoint(uint32_t a, uint32_t an, uint32_t b, uint32_t bn)
{ return (uint64_t)a + an <= b || (uint64_t)b + bn <= a; }
int intel_owner_config(const struct pci_func *p, unsigned at, uint32_t *v)
{
    CHECK((p == &gpu || p == &bridge) && at < 256 && !(at & 3));
    *v = m_cfg_read(NULL, p->bus, (uint8_t)(p->dev << 3 | p->fn), (uint16_t)at, 4);
    if (p == &gpu && at == 0 && lose_config) *v = UINT32_MAX;
    return *v == UINT32_MAX ? -19 : 0;
}
uint64_t intel_owner_now(void) { return ++chip.now * 100; }
/* Deliberately a different epoch from the model's TSC. Broker deadlines
 * must come from the canonical scheduler clock, never raw TSC time. */
uint64_t deadline_after_ms(uint32_t ms) { return 9000000u + ms; }
uint32_t intel_owner_read(volatile uint8_t *p, unsigned width)
{ CHECK(changing || attached); return reg_read(&chip, (uint32_t)(p - chip.regs), width); }
void intel_owner_write(volatile uint8_t *p, unsigned width, uint32_t v)
{ CHECK(changing || attached); reg_write(&chip, (uint32_t)(p - chip.regs), width, v); }
uint8_t intel_owner_in(uint16_t port) { CHECK(changing || attached); return vga_in(&chip, port); }
void intel_owner_out(uint16_t port, uint8_t v) { CHECK(changing || attached); vga_out(&chip, port, v); }
void intel_owner_delay(unsigned us) { chip.now += us; }
void *intel_owner_alloc(size_t bytes)
{ if (++owner_alloc_calls == fail_owner_alloc) return NULL; void *p = calloc(1, bytes); if (p) host_allocs++; return p; }
void intel_owner_free(void *p, size_t bytes) { CHECK(p && bytes && host_allocs); host_allocs--; free(p); }
/* The module of this transaction allocates through the owner's counted
 * allocator; a foreign device (another owner's) has its own count. */
static bool foreign; static unsigned foreign_allocs;
void *i810_drm_host_alloc(size_t n)
{
    if (!foreign) return intel_owner_alloc(n);
    void *p = calloc(1, n); if (p) foreign_allocs++; return p;
}
void i810_drm_host_free(void *p, size_t n)
{
    if (!foreign) { intel_owner_free(p, n); return; }
    CHECK(p && foreign_allocs); foreign_allocs--; free(p);
}
uint64_t i810_drm_host_now(void) { return intel_owner_now(); }
/* fx-intelops round 6: the module writes the LP ring tail through its own
 * register mapping (I810_WRITE), not the DDX's register callback; the GPU
 * model runs the ring while the module waits (i810_wait_ring's udelay). */
void i810_drm_host_delay(uint32_t us) { run_ring(&chip); intel_owner_delay(us); }
static void owner_run_ring(void) { run_ring(&chip); }
const struct resource *registry_get(unsigned i) { return i < resource_count ? &resources[i] : NULL; }
int registry_activate(int h, gen_t g)
{ CHECK(h >= 0 && (unsigned)h < resource_count && resources[h].generation == g); resources[h].state = RS_ACTIVE; return 0; }
bool xddx_extent(uint32_t p, uint32_t bytes) { return p >= 0x100000 && bytes && p <= UINT32_MAX - bytes; }
bool xddx_resource_valid(const struct xddx_resource *r)
{
    return r && r->handle >= 0 && (unsigned)r->handle < resource_count &&
        resources[r->handle].generation == r->generation && resources[r->handle].state == RS_ACTIVE;
}
int xddx_claim(struct xddx_resource *r, enum res_type type, uint32_t base, uint32_t bytes, const char *name)
{
    CHECK(changing && taken && !stopped && resource_count < 32);
    if (++claim_calls == fail_claim) return -12;
    for (unsigned i = 0; i < resource_count; i++) if (resources[i].state == RS_ACTIVE && resources[i].type == type)
        CHECK(video_disjoint(base, bytes, resources[i].start, resources[i].end - resources[i].start));
    r->handle = (int)resource_count; r->generation = resource_count + 10;
    r->physical = base; r->bytes = bytes;
    resources[resource_count++] = (struct resource){.type = type, .start = base, .end = base + bytes,
        .owner = name, .generation = r->generation, .state = RS_ACTIVE};
    return 0;
}
int xddx_map(struct xddx_resource *r, bool fb)
{
    CHECK(xddx_resource_valid(r) && !fb);
    if (++mapping_calls == fail_mapping) return -12;
    r->window = malloc(1); CHECK(r->window); windows++;
    r->mapped = r->physical == REG_PHYS ? chip.regs : chip.vga;
    return 0;
}
int xddx_release(struct xddx_resource *r, registry_idle_proof_fn proof)
{
    if (r->handle < 0) return 0;
    CHECK(proof(r->handle, r->generation));
    resources[r->handle].state = RS_RELEASED; r->mapped = NULL; r->handle = -1;
    return 0;
}
void *vmm_reserve_mmio(uint32_t bytes)
{
    CHECK(bytes == APERTURE && changing && taken);
    if (++mapping_calls == fail_mapping) return NULL;
    void *p = malloc(1); CHECK(p); windows++; return p;
}
void *vmm_replace_framebuffer(void *window, uint32_t capacity, uint32_t base, uint32_t bytes)
{
    CHECK(window && capacity == APERTURE && base == FB_PHYS && bytes == APERTURE && changing);
    if (++mapping_calls == fail_mapping) return NULL;
    return chip.fb;
}
void vmm_revoke_mmio(void *p, uint32_t bytes)
{ CHECK(p == chip.fb && bytes == APERTURE && changing); }
void vmm_release_mmio(void *p, uint32_t bytes)
{ CHECK(p && windows && bytes); windows--; free(p); }
void *vmm_ioremap(uint32_t phys, uint32_t bytes, int mode, int *applied)
{
    CHECK((changing || attached) && taken && !front_maps && mode == VMM_CACHE_WC && phys >= FB_PHYS &&
        phys - FB_PHYS < APERTURE && bytes <= APERTURE - (phys - FB_PHYS));
    if (fail_front_map) return NULL;
    *applied = front_applied; front_maps++;
    return chip.fb + phys - FB_PHYS;
}
void vmm_iounmap(void *p, uint32_t bytes)
{ CHECK(front_maps == 1 && p >= (void *)chip.fb && bytes); front_maps--; front_unmaps++; }
static int native_mapped(void *ctx, const struct fb_device *fb, int applied)
{
    CHECK(ctx == provider_ctx && front_maps == 1 && fb->mapped == chip.fb && fb->present &&
        fb->width == native_frame.width && fb->height == native_frame.height &&
        fb->size == native_frame.size && fb->pitch == native_frame.pitch && fb->bpp == native_frame.bpp &&
        applied == front_applied);
    front_callbacks++;
    if (callback_reentry) {
        struct intel_ddx_owner *o = provider_ctx;
        CHECK(intel_ddx_owner_end(o) == -16 && !o->closing);
        CHECK(intel_ddx_front_release(o->ddx, o) == -16);
        CHECK(intel_ddx_leave(o->ddx) == -16 && intel_ddx_destroy(o->ddx) == -16);
        CHECK(intel_ddx_fill(o->ddx, 0, 0, 1, 1, 0xffff) == -16);
    }
    return callback_error;
}
int fbdev_native_publish(const struct fbdev_aperture_lease *lease, const struct fb_device *fb,
                         fbdev_native_provider_fn fn, void *ctx, gen_t *out)
{
    CHECK(changing && taken && !provider && !attached && lease->generation == 5 && !fb->mapped);
    native_frame = *fb;
    if (fail_publish && !retain_publish) return -12;
    provider = fn; provider_ctx = ctx;
    int e = fn(ctx, native_mapped, ctx);
    if (e) { provider = NULL; provider_ctx = NULL; return e; }
    if (fail_publish) return -12; /* failed view close: token remains zero */
    *out = ++publication_serial;
    return 0;
}
int fbdev_native_attach(const struct fbdev_aperture_lease *lease, gen_t token, unsigned flags,
                        const struct accel_ops *ops)
{
    CHECK(changing && taken && !attached && provider && lease->generation == 5 && token && !flags && ops);
    int e = provider(provider_ctx, native_mapped, provider_ctx);
    if (e) return e;
    if (fail_attach) return -12;
    current = native_frame; current.mapped = chip.fb; current.present = true;
    current.handle = lease->handle; current.generation = lease->generation;
    attached = true; changing = false; native_ops = ops;
    return 0;
}
bool fbdev_native_attached(void) { return attached; }
int fbdev_native_handback(gen_t token, int (*fn)(void *))
{ CHECK(changing && token && fn); return 0; }
static int host_ddc_unavailable(void *ctx, struct xddx_regs *r)
{ const struct xddx_bios_lease *lease = ctx; CHECK(r && lease->deadline_ms == deadline_after_ms(2000)); return -95; }
static void *host_ddc_alloc(void *ctx, unsigned n, uint32_t *linear)
{ (void)ctx; (void)n; (void)linear; return NULL; }
static void host_ddc_free(void *ctx, void *p, unsigned n)
{ (void)ctx; (void)p; (void)n; CHECK(false); }
static const void *host_ddc_view(void *ctx, uint32_t linear)
{ (void)ctx; (void)linear; return NULL; }
void biosvm_xddx_ddc_services(const struct xddx_bios_lease *lease, struct xddx_services *out)
{
    CHECK(lease && lease->handles[0] >= 0 && lease->handles[3] >= 0);
    *out = (struct xddx_services){.ctx = (void *)lease, .int10 = host_ddc_unavailable,
        .real_alloc = host_ddc_alloc, .real_free = host_ddc_free, .real_view = host_ddc_view};
}
int fbdev_native_withdraw(const struct fbdev_aperture_lease *lease, gen_t token)
{
    CHECK(changing && !attached && lease->generation == 5 && !front_maps);
    (void)token;
    if (!provider) return -22;
    if (fail_withdraw) return -16;
    provider = NULL; provider_ctx = NULL;
    return 0;
}
static unsigned stop_abandons;
int fbdev_change_begin(void)
{
    CHECK(!changing);
    if (attached) {
        int e = native_ops->stop(native_ops->ctx);
        /* fbdev.c change_admit (2719-2742): a transient (-EBUSY, -EAGAIN,
         * -EINTR) or unsafe (CPU not ready) stop refuses the change; any
         * other refused stop abandons the accelerator and the change goes on,
         * held until it ends. */
        if (e && (e == -16 || e == -11 || e == -4 || !native_ops->cpu_ready(native_ops->ctx))) return e;
        if (e) stop_abandons++;
        native_ops = NULL; attached = false;
        /* Native attach consumed the first change without ending aperture
         * ownership. This change only withdraws its display mapping. */
    } else change_begins++;
    changing = true;
    /* fbdev stops the incumbent and revokes its scanout before returning. */
    current.present = false; current.mapped = NULL;
    return 0;
}
int fbdev_change_take_aperture(uint32_t base, uint32_t bytes, const char *name, struct fbdev_aperture_lease *out)
{
    CHECK(changing && !taken && base == FB_PHYS && bytes == APERTURE);
    if (++claim_calls == fail_claim) return -12;
    CHECK(!resource_count); resource_count = 1;
    resources[0] = (struct resource){.type = RES_MMIO, .start = base, .end = base + bytes,
        .owner = name, .generation = 5, .state = RS_CLAIMED};
    *out = (struct fbdev_aperture_lease){0, 5, base, base + bytes}; taken = true;
    return 0;
}
/* fx-intelops round 10: runs once inside an owner's teardown (its stop
 * proof), where the teardown yields in the kernel. */
static void (*mid_teardown)(void);
int fbdev_aperture_quiesce(const struct fbdev_aperture_lease *l, registry_idle_proof_fn proof)
{
    if (mid_teardown) { void (*hook)(void) = mid_teardown; mid_teardown = NULL; hook(); }
    CHECK(changing && taken && !stopped && !windows && !host_allocs && !live_pages);
    if (fail_stop) return -16;
    CHECK(proof(l->handle, l->generation)); stopped = true;
    resources[0].state = RS_QUIESCING; return 0;
}
int fbdev_aperture_restore(const struct fbdev_aperture_lease *l, const struct fb_device *fb)
{
    CHECK(changing && taken && stopped && l->generation == 5 && fb->phys == firmware.phys);
    if (fail_restore) return -12;
    current = *fb; resources[0].state = RS_RELEASED; taken = stopped = false; commits++;
    return 0;
}
int fbdev_change_commit(const struct fb_device *fb)
{ CHECK(changing && !taken); current = *fb; commits++; return 0; }
void fbdev_change_end(void)
{ CHECK(changing && !taken && current.present && current.mapped && !windows); changing = false; change_ends++; }
static int other_access;
static int refused_access(void *ctx) { (void)ctx; return other_access; }
static int other_none(void *ctx) { (void)ctx; return -19; }
static int other_mode(void *ctx, uint32_t m) { (void)ctx; (void)m; return -19; }
static int other_info(void *ctx, int *a, int *b, uint32_t *c, uint32_t *d, uint32_t *e)
{ (void)ctx; (void)a; (void)b; (void)c; (void)d; (void)e; return -19; }
static int other_alloc(void *ctx, uint32_t a, uint32_t b, uint32_t *c, uint32_t *d) { (void)ctx; (void)a; (void)b; (void)c; (void)d; return -19; }
static int other_key(void *ctx, uint32_t k) { (void)ctx; (void)k; return -19; }
static int other_bind(void *ctx, uint32_t k, uint32_t p) { (void)ctx; (void)k; (void)p; return -19; }
static const struct ci810_agp_ops other_agp = {other_none, other_none, other_mode, other_info, other_alloc, other_bind,
                                               other_key, other_key};
static void owner_flush(void *ctx)
{
    m_flush(ctx);
    uint32_t pte = I810_PTE(0) & ~4095u;
    if (pte >= RAM_BASE && pte < RAM_BASE + RAM_PAGES * 4096u) aperture_refresh();
}
static void initialize(uint16_t device)
{
    setup(); model.flush_caches = owner_flush;
    ram_fd = memfd_create("i81x-owner-pages", 0);
    CHECK(ram_fd >= 0 && !ftruncate(ram_fd, (off_t)RAM_PAGES * 4096u));
    free(cpu_ram); cpu_ram = mmap(NULL, (size_t)RAM_PAGES * 4096u, PROT_READ | PROT_WRITE, MAP_SHARED, ram_fd, 0);
    CHECK(cpu_ram != MAP_FAILED);
    igd = model_i810(true);
    set_bar0(igd, FB_PHYS, APERTURE);
    put32(&fns[0], 0x70, APERTURE == (32u << 20) ? 0x10000 : 0);
    put16(igd, 2, device);
    put16(&fns[0], 2, device == 0x1132 ? 0x1130 : device - 1);
    init(&chip); free(chip.fb); free(chip.regs);
    chip.fb = mmap(NULL, APERTURE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    chip.regs = (uint8_t *)i810_mmio;
    CHECK(chip.fb != MAP_FAILED);
    wr(chip.regs + 0x2090, 2, 0x7b);
    wr(chip.regs + 0x2030, 4, 0x80); wr(chip.regs + 0x2034, 4, 0x20);
    wr(chip.regs + 0x2040, 4, 0x40); wr(chip.regs + 0x2044, 4, 0x10);
    struct ciuki_agp_pci req = requester_of(igd);
    gpu = (struct pci_func){.bus = req.bus, .dev = req.dev, .fn = req.fn,
        .vendor = req.vendor, .device = req.device, .class_code = 3, .command = 7};
    memcpy(gpu.bar, req.bar, sizeof(gpu.bar)); put16(igd, 4, 7);
    bridge = (struct pci_func){.vendor = 0x8086, .device = 0x7120, .class_code = 6};
    firmware = (struct fb_device){.width = 640, .height = 480, .pitch = 1280, .size = 1280 * 480,
        .phys = FB_PHYS, .mapped = (void *)1, .bpp = 16, .present = true, .handle = 0, .generation = 1};
    current = firmware;
}
static void empty(void)
{
    CHECK(!changing && !taken && !stopped && !host_allocs && !windows && !live_pages && !live_allocs && !pinned_total &&
        !provider && !provider_ctx && !attached && !front_maps && !native_ops);
    for (unsigned i = 0; i < resource_count; i++) CHECK(resources[i].state == RS_RELEASED);
    resource_count = claim_calls = mapping_calls = 0;
    CHECK(current.present && current.phys == firmware.phys && current.pitch == firmware.pitch);
}
/* fx-intelops round 10 (review r3 finding 3): driver.c's record() hook,
 * tests/host/intel_ddx_record_host.c. */
struct task;
struct intel_ddx_owner *record_host_owner(void);
void record_host_quarantine(void);
void record_host_record(void);
bool record_host_run_worker(void);
void record_host_worker_refused(bool refused);
void record_host_advance_ms(unsigned ms);
void record_host_counts(unsigned *created, unsigned *reaped, unsigned *logs);
const char *record_host_last_log(void);
int record_host_unbind_ready(void);
bool record_host_release(void);
int record_host_end_on(bool worker);
int record_host_native_stop_other(void);
void record_host_arm(void);
bool record_host_service_open(void);
bool record_host_service_live(void);
void record_host_service_users(uint32_t users);
void record_host_service_counts(unsigned *closes, unsigned *live_allocations);
static unsigned nested_records, nested_refusals;
/* Round 11 (review r4 finding 1): an orphaned module client whose close
 * yields, as the production rollback does (ci810_lock's bounded QUIESCENT
 * wait, i810_drm_owner_close_file's 1 ms sleeps). During that yield fbdev's
 * stop runs on another task (the fallback guard or a batch recovery,
 * native_ops->stop) and a second reaper runs over the same owner (the
 * review's probe). The close itself is the module's own client close. */
static struct {
    struct i810_drm_orphan orphan;           /* first: the reap's record */
    struct i810_mesa_module *client;
    unsigned closes, frees, before_stops;
    int stop, reap;
} yielding;
static int yielding_close(struct i810_drm_orphan *p)
{
    CHECK(p == &yielding.orphan);
    if (++yielding.closes == 1) {
        yielding.stop = record_host_native_stop_other();
        yielding.reap = i810_drm_owner_reap(record_host_owner()->drm);
    }
    int e = i810_mesa_module_close(yielding.client);
    if (!e) { yielding.client = NULL; yielding.frees++; }
    return e;
}
static int counted_before_stop(void *ctx) { (void)ctx; yielding.before_stops++; return 0; }
static void record_during_teardown(void)
{
    /* Another drawing thread records while the worker's teardown yields:
     * the request goes to the running worker; a second owner_end, on
     * another task or on the worker's outside fbdev's change, is refused. */
    record_host_record(); nested_records++;
    if (record_host_end_on(false) == -16) nested_refusals++;
    if (record_host_end_on(true) == -16) nested_refusals++;
}
static void record_scenarios(const struct xddx_layout *layout, const struct xddx_mode *mode)
{
    unsigned created, reaped, logs, ends = change_ends;
    record_host_advance_ms(1000);
    struct intel_ddx_owner *rec = record_host_owner();
    /* 1. Quarantine, then records on drawing threads: one worker, nothing
     * torn down on the drawing thread; the worker restores the firmware. */
    CHECK(!intel_ddx_owner_begin(rec, &gpu, layout, mode));
    CHECK(!intel_ddx_owner_publish(rec) && attached && !changing && rec->changing);
    record_host_quarantine();
    record_host_record(); record_host_record();
    record_host_counts(&created, &reaped, &logs);
    CHECK(created == 1 && !reaped && !logs && attached && rec->changing && rec->ddx && change_ends == ends);
    CHECK(record_host_unbind_ready() == -16 && !record_host_release());   /* the worker runs module code */
    CHECK(record_host_run_worker());
    empty();
    record_host_counts(&created, &reaped, &logs);
    CHECK(!rec->changing && logs == 1 && strstr(record_host_last_log(), "firmware desktop restored"));
    CHECK(change_ends == ends + 1);
    CHECK(!record_host_unbind_ready());
    record_host_counts(&created, &reaped, &logs); CHECK(created == 1 && reaped == 1);
    /* 2. Two interleaved records: one during the worker's teardown (it
     * yields at the stop proof). Exactly one teardown; the nested owner_end
     * calls are refused. */
    ends = change_ends;
    CHECK(!intel_ddx_owner_begin(rec, &gpu, layout, mode));
    CHECK(!intel_ddx_owner_publish(rec) && attached);
    record_host_quarantine();
    record_host_advance_ms(200);
    record_host_record();
    mid_teardown = record_during_teardown;
    CHECK(record_host_run_worker());
    CHECK(!mid_teardown && nested_records == 1 && nested_refusals == 2);
    empty();
    record_host_counts(&created, &reaped, &logs);
    CHECK(created == 2 && logs == 2 && change_ends == ends + 1 && !rec->changing);
    CHECK(!record_host_unbind_ready());
    /* 3. A refused handback (an open DRM file keeps the module) does not
     * hold fbdev's change: the preflight refuses before change_begin. A
     * later record retries after HANDBACK_RETRY_MS. */
    CHECK(!intel_ddx_owner_begin(rec, &gpu, layout, mode));
    CHECK(!intel_ddx_owner_publish(rec) && attached);
    const struct xddx_drm_ops *dops = rec->services.drm;
    void *file = NULL;
    CHECK(!dops->open(rec->services.drm_ctx, "i810", NULL, &file) && file);
    record_host_quarantine();
    record_host_advance_ms(200);
    record_host_record();
    CHECK(record_host_run_worker());
    record_host_counts(&created, &reaped, &logs);
    CHECK(created == 3 && logs == 3 && strstr(record_host_last_log(), "handback refused error=-16"));
    CHECK(attached && !changing && native_ops && rec->changing && rec->ddx && !rec->ending);
    /* Round 11 (review r4 finding 4): the same refusal after the interval
     * is retried and counted, not logged again. */
    record_host_advance_ms(100);
    record_host_record();
    CHECK(record_host_run_worker());
    record_host_counts(&created, &reaped, &logs);
    CHECK(created == 4 && reaped == 3 && logs == 3 && attached && !changing && rec->changing);
    CHECK(!dops->close(rec->services.drm_ctx, file));
    record_host_record();                                   /* within the retry interval: reaped, not restarted */
    record_host_counts(&created, &reaped, &logs); CHECK(created == 4 && reaped == 4);
    /* 4. No worker memory: deferred (another error: logged), and retried
     * after HANDBACK_RETRY_MS like a refusal (round 11, finding 4). */
    record_host_advance_ms(100);
    record_host_worker_refused(true);
    record_host_record();
    record_host_counts(&created, &reaped, &logs);
    CHECK(created == 4 && logs == 4 && strstr(record_host_last_log(), "deferred reason=worker_memory") && attached);
    record_host_worker_refused(false);
    record_host_record();                                   /* within the interval: no new attempt */
    record_host_counts(&created, &reaped, &logs);
    CHECK(created == 4 && logs == 4 && !record_host_run_worker() && attached);
    record_host_advance_ms(100);
    record_host_record();
    CHECK(record_host_run_worker());
    empty();
    record_host_counts(&created, &reaped, &logs);
    CHECK(created == 5 && logs == 5 && strstr(record_host_last_log(), "firmware desktop restored refused=3"));
    /* 6. Round 11 (review r4 finding 2): a GL program's client on the
     * render3d service (driver.c attach, drm.c OPEN of the i810 Mesa
     * driver). In use (drm_users): the handback refuses before fbdev's
     * change, holds nothing and keeps the client; once idle, the retried
     * worker's preflight closes it exactly once (render_stop, as
     * native_stop would) and restores the firmware desktop. */
    CHECK(record_host_release());               /* a fresh display record (the quarantine is the boot's) */
    rec = record_host_owner();
    CHECK(!intel_ddx_owner_begin(rec, &gpu, layout, mode));
    CHECK(!intel_ddx_owner_publish(rec) && attached);
    record_host_arm();
    CHECK(record_host_service_open() && record_host_service_live());
    unsigned closes, live;
    record_host_quarantine();
    record_host_service_users(1);
    record_host_advance_ms(100);
    record_host_record();
    CHECK(record_host_service_live());          /* the drawing thread closes nothing */
    CHECK(record_host_run_worker());
    record_host_counts(&created, &reaped, &logs);
    record_host_service_counts(&closes, &live);
    CHECK(created == 6 && logs == 6 && strstr(record_host_last_log(), "handback refused error=-16"));
    CHECK(attached && !changing && native_ops && rec->changing && !rec->ending && !closes && live);
    CHECK(record_host_service_live());
    record_host_service_users(0);
    record_host_advance_ms(100);
    record_host_record();
    CHECK(record_host_run_worker());
    record_host_service_counts(&closes, &live);
    if (closes != 1 || live) fprintf(stderr, "render3d: closes %u live allocations %u\n", closes, live);
    CHECK(closes == 1 && !live && !record_host_service_live());
    empty();
    record_host_counts(&created, &reaped, &logs);
    CHECK(created == 7 && logs == 7 && strstr(record_host_last_log(), "firmware desktop restored refused=1"));
    /* 7. Round 11 (review r4 finding 1): the worker's preflight reaps an
     * orphan whose close yields; meanwhile fbdev's stop on another task and
     * a second reaper both refuse (-EBUSY) without touching the owner (the
     * other task's stop never reaches before_stop): the orphan is closed and
     * freed exactly once, and the handback completes. */
    CHECK(!intel_ddx_owner_begin(rec, &gpu, layout, mode));
    CHECK(!intel_ddx_owner_publish(rec) && attached);
    rec->before_stop = counted_before_stop; rec->stop_ctx = NULL;
    struct i810_mesa_module_screen orphan_screen;
    CHECK(!i810_mesa_module_open(&yielding.client, &orphan_screen) && yielding.client);
    yielding.orphan.close = yielding_close;
    i810_drm_owner_orphan(rec->drm, &yielding.orphan);
    record_host_quarantine();
    record_host_advance_ms(100);
    record_host_record();
    CHECK(record_host_run_worker());
    if (yielding.closes != 1 || yielding.frees != 1 || yielding.stop != -16 || yielding.reap != -16)
        fprintf(stderr, "orphan: closes %u frees %u stop %d reap %d before_stops %u\n", yielding.closes,
                yielding.frees, yielding.stop, yielding.reap, yielding.before_stops);
    CHECK(yielding.closes == 1 && yielding.frees == 1 && !yielding.client);
    CHECK(yielding.stop == -16 && yielding.reap == -16);
    CHECK(yielding.before_stops == 2);          /* the worker's preflight and its own nested stop only */
    empty();
    record_host_counts(&created, &reaped, &logs);
    CHECK(created == 8 && logs == 8 && strstr(record_host_last_log(), "firmware desktop restored refused=0"));
    /* 5. The order (finding 3): a lost module whose retirement proof
     * answers -EIO (PGTBL_ER set) while the CPU may still draw. unbind's
     * owner_end refuses without fbdev's change held. The preflight refuses
     * before fbdev_change_begin; without it the native stop refuses inside
     * the admission, as unsafe (owner_end set `closing`, so cpu_ready is
     * false), which fbdev does not abandon either (the model above). */
    CHECK(!intel_ddx_owner_begin(rec, &gpu, layout, mode));
    CHECK(!intel_ddx_owner_publish(rec) && attached);
    chip.hang = true;
    CHECK(ci810_quiescent(i810_drm_owner_device(rec->drm)) == -5);
    chip.hang = false; run_ring(&chip);
    wr(chip.regs + 0x2024, 4, 1);
    CHECK(native_ops->cpu_ready(native_ops->ctx));
    unsigned abandons = stop_abandons;
    CHECK(record_host_unbind_ready() == -5 && attached && !changing && native_ops && stop_abandons == abandons);
    wr(chip.regs + 0x2024, 4, 0);
    CHECK(!record_host_unbind_ready()); empty();
    CHECK(!record_host_unbind_ready() && record_host_release());
    printf("PASS i810 record(): a quarantine's handback runs once on its worker, never on the drawing thread; "
           "interleaved records give one teardown and a nested owner_end is refused; a refused handback holds no "
           "fbdev change and is retried after %u ms, logged once per error and counted; a worker allocation failure "
           "is retried after the same interval; an orphan whose close yields is closed once while another task's "
           "stop and a second reap refuse; an idle render3d GL client is closed once by the preflight, one in use "
           "refuses with nothing held; a refused retirement proof holds no fbdev change\n", 100u);
}
int main(int argc, char **argv)
{
    initialize(argc == 2 ? (uint16_t)strtoul(argv[1], NULL, 16) : 0x7121);
    const struct xddx_layout layout = {16, 16, 640};
    const struct xddx_mode mode = {640, 480, 60};
    struct intel_ddx_owner owner = {0}, second = {0};
    uint32_t saved[16384]; memcpy(saved, &I810_PTE(0), sizeof(saved));
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    /* Sweep startup allocations, before runtime Mesa/GLX allocations add
     * unrelated ordinals that no later owner_begin can reach. */
    unsigned allocations = owner_alloc_calls;
    struct xddx *ddx = intel_ddx_owner_port(&owner);
    CHECK(ddx && changing && taken && !current.present);
    /* fx-intelops round 11: the handover's retained owner record (context
     * and callbacks), the KM10.7 scanner of the RETAINS export. */
    uint32_t owner_lo = (uint32_t)(uintptr_t)&owner;   /* the kernel's 32-bit address vocabulary */
    CHECK(owner_lo <= UINT32_MAX - sizeof(owner));
    CHECK(ciuki_agp_i81x_references(owner_lo, owner_lo + (uint32_t)sizeof(owner)) == 1);
    CHECK(ciuki_agp_i81x_references(0, UINT32_MAX) >= 1 && !ciuki_agp_i81x_references(0, 0));
    struct xddx_regs ddc_query = {.num = 0x10, .ax = 0x4f15};
    CHECK(owner.services.int10(&owner, &ddc_query) == -95);
    CHECK(owner.drm && i810_drm_owner_live() == owner.drm && owner.services.drm == &i810_drm_provider_ops &&
          owner.services.drm_ctx == owner.drm);
    void *invalid = NULL;
    CHECK(owner.services.map(&owner, XDDX_MAP_FRAMEBUFFER, FB_PHYS, 0, &invalid) < 0 && !invalid);
    CHECK(owner.services.map(&owner, XDDX_MAP_FRAMEBUFFER, FB_PHYS + 4096, 4096, &invalid) < 0 && !invalid);
    CHECK(intel_ddx_owner_begin(&second, &gpu, &layout, &mode) == -16);
    CHECK(!intel_ddx_fill(ddx, 13, 17, 29, 11, 0x1234));
    /* fx-intelops round 6: the DRI1 build's pitch list {512, 1024, 2048,
     * 4096} (i810_driver.c 516-520) under xf86Mode.c 1366-1372 gives every
     * 640- and 832-wide layout a 1024-pixel displayWidth: the front pitch. */
    const unsigned S = 1024;
    CHECK(intel_ddx_display_width(ddx) == S);
    for (unsigned y = 17; y < 28; y++) for (unsigned x = 13; x < 42; x++) CHECK(rd(chip.fb + (y * S + x) * 2, 2) == 0x1234);
    /* fx-intelops round 6 item D: the DDX's DRI1 screen (I810DRIScreenInit,
     * I810_INIT, DRIFinishScreenInit) as the transaction published it from
     * DRIGetDeviceInfo, and a Mesa i810 client of the module through
     * i810/mesa_module.c: an upload into the back buffer under the QUIESCENT
     * lock, then I810_SWAP, the module's blit on the X server's LP ring into
     * the X front, between two native requests of the server. */
    struct i810_drm_screen published;
    CHECK(i810_drm_owner_screen(owner.drm, &published));
    CHECK(published.width == 640 && published.height == 480 && published.cpp == 2 && published.pitch == S * 2 &&
          published.front_offset == 0 && published.back_offset >= S * 2 * 480 && published.depth_offset &&
          published.back_offset != published.depth_offset && published.texture_bytes && published.sarea_token &&
          published.sarea_priv_offset);
    struct i810_mesa_module *gl = NULL;
    struct i810_mesa_module_screen gl_screen;
    CHECK(!i810_mesa_module_open(&gl, &gl_screen) && gl && gl_screen.pitch == S * 2 &&
          gl_screen.back != published.back_offset && gl_screen.front != 0 && gl_screen.width == 640);
    uint16_t row[8];
    for (unsigned k = 0; k < 8; k++) row[k] = (uint16_t)(0x0f00 + k);
    for (unsigned y = 40; y < 44; y++)
        CHECK(!i810_mesa_module_access(gl, gl_screen.back + y * gl_screen.pitch + 50 * 2, row, sizeof(row), true));
    struct cm_i810_wire swap;
    memset(&swap, 0, sizeof(swap));
    swap.state.nbox = 1;
    swap.state.boxes[0] = (struct drm_clip_rect){50, 40, 58, 44};
    CHECK(!i810_mesa_module_control(gl, DRM_I810_SWAP, &swap, sizeof(swap)));
    run_ring(&chip);
    struct i810_mesa_surface desktop = {chip.fb, 640, 480, S * 2, S * 2 * 480, 16};
    const uint32_t first_box[1][6] = {{50,40,50,40,8,4}};
    CHECK(!i810_mesa_module_present(gl, false, &desktop, first_box, 1));
    for (unsigned y = 40; y < 44; y++) for (unsigned x = 50; x < 58; x++)
        CHECK(rd(chip.fb + (y * S + x) * 2, 2) == 0x0f00 + (x - 50));
    CHECK(!intel_ddx_fill(ddx, 13, 17, 29, 11, 0x1234));
    /* Mesa 7.11.2 i810 itself on the published screen (intel_ddx_owner_mesa.c):
     * glClear of colour and depth is the module's I810_CLEAR into the back and
     * depth buffers, SwapBuffers its I810_SWAP into the private front, both on the
     * X server's LP ring; then the server draws again. */
    struct cm_i810_glx_wire hello = {.version=CM_I810_GLX_VERSION,.op=CM_GLX_HELLO};
    CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&hello,sizeof(hello)) && hello.hardware);
    CHECK(intel_ddx_destroy(ddx)==-EBUSY); /* an empty authenticated connection pins its screen */
    struct {struct cm_i810_glx_wire header;struct cm_i810_glx_config configs[8];} bad_configs = {
        .header={.version=CM_I810_GLX_VERSION,.op=CM_GLX_CONFIG,.config_count=8}};
    CHECK(i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&bad_configs,sizeof(bad_configs))==-EINVAL);
    CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&hello,sizeof(hello)) && hello.hardware);
    struct intel_owner_mesa_stats mesa;
    CHECK(!intel_owner_mesa_frame(gl, &gl_screen, owner_run_ring, &mesa));
    CHECK(mesa.depth_bits == 16 && !mesa.gl_error && !mesa.swap && !mesa.cost_error && mesa.ioctls >= 2 &&
          mesa.submissions >= 2);
    CHECK(!mesa.glx_error && mesa.rollbacks == 2 && mesa.exits == 2 && mesa.glx_ops[CM_GLX_HELLO] && mesa.glx_ops[CM_GLX_CONFIG] &&
        mesa.glx_ops[CM_GLX_CONTEXT] && mesa.glx_ops[CM_GLX_CONTEXT_COMMIT] &&
        mesa.glx_ops[CM_GLX_DRAWABLE] && mesa.glx_ops[CM_GLX_DRAWABLE_COMMIT] &&
        mesa.glx_ops[CM_GLX_BIND] && mesa.glx_ops[CM_GLX_SWAP] &&
        mesa.glx_ops[CM_GLX_CONTEXT_DESTROY] && mesa.glx_ops[CM_GLX_DRAWABLE_DESTROY]);
    /* Production remote + DRI + DIX limits, including pending objects. */
    hello.op=CM_GLX_HELLO;
    CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&hello,sizeof(hello)));
    struct cm_i810_glx_wire object={.version=CM_I810_GLX_VERSION,.op=CM_GLX_CONTEXT,.format=1};
    for (unsigned i=0;i<16;i++) CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&object,sizeof(object)));   /* round 10: 16 */
    CHECK(i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&object,sizeof(object))==-ENOSPC);
    object.op=CM_GLX_DRAWABLE; object.width=64; object.height=64;
    for (unsigned i=0;i<64;i++) CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&object,sizeof(object)));
    CHECK(i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&object,sizeof(object))==-ENOSPC);
    object.op=CM_GLX_EXIT;
    CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&object,sizeof(object)));
    run_ring(&chip);
    const uint32_t whole[1][6] = {{0,0,0,0,640,480}};
    CHECK(!i810_mesa_module_present(gl, false, &desktop, whole, 1));
    for (unsigned y = 0; y < 480; y += 479) for (unsigned x = 0; x < 640; x += 213)
        CHECK(rd(chip.fb + (y * S + x) * 2, 2) == 0xf800);
    CHECK(rd(chip.fb + (239 * S + 639) * 2, 2) == 0xf800);
    CHECK(!intel_ddx_fill(ddx, 13, 17, 29, 11, 0x1234));
    for (unsigned y = 17; y < 28; y++) CHECK(rd(chip.fb + (y * S + 13) * 2, 2) == 0x1234);
    CHECK(!i810_mesa_module_close(gl));
    intel_module_backend_begin(chip.fb,640,480,S*2,owner_run_ring);
    CHECK(!intel_owner_mesa_device_frame(intel_module_backend_exchange,NULL));
    intel_module_backend_end();
    CHECK(rd(chip.fb,2)==0x001f && rd(chip.fb+(63*S+63)*2,2)==0x001f);
    CHECK(!intel_ddx_copy(ddx, 13, 17, 16, 19, 20, 7));
    CHECK(!intel_ddx_dpms(ddx, 3) && !intel_ddx_dpms(ddx, 0));
    CHECK(!intel_ddx_handoff_3d(ddx));
    CHECK(intel_ddx_fill(ddx, 0, 0, 1, 1, 0xffff) < 0);
    CHECK(!intel_ddx_handback_2d(ddx));
    CHECK(!intel_ddx_fill(ddx, 0, 0, 1, 1, 0xabcd));
    /* A completed head/tail alone does not permit release after an engine
     * fault: retain the DDX, its AGP pages and all leases before unbinding. */
    uint32_t live_before = live_pages;
    wr(chip.regs + 0x2090, 2, 0);
    CHECK(intel_ddx_owner_end(&owner) < 0 && owner.ddx && live_pages == live_before && changing && !owner.faulted);
    CHECK(!intel_ddx_owner_port(&owner));
    wr(chip.regs + 0x2090, 2, 0x7b);
    /* A lost device refuses CPU/I/O/AGP cleanup and retains the transaction. */
    lose_config = true;
    CHECK(!intel_ddx_owner_port(&owner));
    CHECK(owner.services.agp_acquire(&owner) < 0);
    CHECK(intel_ddx_owner_end(&owner) < 0 && changing && taken && owner.ddx);
    lose_config = false;
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!ciuki_agp_i81x_references(0, UINT32_MAX));      /* round 11: released by the handover's end */
    CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    for (unsigned fail = 1; fail <= 6; fail++) {
        fail_claim = fail;
        CHECK(intel_ddx_owner_begin(&owner, &gpu, &layout, &mode) < 0);
        empty(); CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    }
    fail_claim = 0;
    for (unsigned fail = 1; fail <= 4; fail++) {
        fail_mapping = fail;
        CHECK(intel_ddx_owner_begin(&owner, &gpu, &layout, &mode) < 0);
        empty(); CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    }
    fail_mapping = 0;
    for (unsigned fail = 1; fail <= allocations; fail++) {
        fail_owner_alloc = fail; owner_alloc_calls = 0;
        int e = intel_ddx_owner_begin(&owner, &gpu, &layout, &mode);
        if (!e || owner.changing) {
            int end = intel_ddx_owner_end(&owner);
            if (end) fprintf(stderr, "allocation %u: begin %d, end %d (ddx %d drm %d lent %d)\n", fail, e, end,
                             !!owner.ddx, !!owner.drm, owner.lent);
            CHECK(!end);
        }
        empty(); CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    }
    fail_owner_alloc = 0;
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    corrupt_on_flush = &I810_PTE(7);
    CHECK(intel_ddx_owner_end(&owner) < 0 && !owner.ddx && owner.lent && changing && taken && windows && live_pages);
    corrupt_on_flush = NULL;
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    fail_stop = true;
    CHECK(intel_ddx_owner_end(&owner) == -16 && changing && taken && !owner.ddx && !owner.lent);
    fail_stop = false; fail_restore = true;
    CHECK(intel_ddx_owner_end(&owner) == -12 && owner.stopped && changing && taken);
    fail_restore = false;
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    lose_config = true;
    CHECK(!intel_ddx_owner_port(&owner) && owner.faulted && !owner.closing);
    lose_config = false;
    CHECK(!intel_ddx_owner_port(&owner)); /* recovered reads do not re-admit drawing */
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    chip.hang = true; live_before = live_pages;
    ddx = intel_ddx_owner_port(&owner); CHECK(ddx);
    CHECK(intel_ddx_fill(ddx, 0, 0, 1, 1, 0x55aa) < 0);
    CHECK(!intel_ddx_owner_port(&owner));
    CHECK(intel_ddx_owner_end(&owner) < 0 && owner.ddx && live_pages == live_before && changing);
    chip.hang = false; run_ring(&chip); /* independently observed retirement, no reset */
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    /* Production native-front provider over the actual upstream allocation.
     * The same PTEs and physical-page aliases back GPU and CPU drawing. */
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    ddx = intel_ddx_owner_port(&owner); CHECK(ddx);
    callback_reentry = true;
    CHECK(!intel_ddx_owner_publish(&owner)); callback_reentry = false;
    CHECK(attached && !changing && current.present && owner.front_reference && provider && front_callbacks == 2);
    CHECK(!intel_ddx_owner_port(&owner));
    CHECK(current.width == 640 && current.height == 480 && current.pitch == S * 2 && current.size == S * 2 * 480 &&
        current.bpp == 16 && current.red_size == 5 && current.green_size == 6 && current.red_pos == 11);
    CHECK(intel_ddx_leave(ddx) == -16 && intel_ddx_close(ddx) == -16 && intel_ddx_destroy(ddx) == -16 &&
        intel_ddx_enter(ddx, &layout, &mode) == -16 && intel_ddx_handoff_3d(ddx) == -16);
    CHECK(intel_ddx_front_release(ddx, &second) == -13);
    struct intel_ddx_front unchanged = {.bytes = 77};
    CHECK(intel_ddx_front_retain(ddx, &second, &unchanged) == -16 && unchanged.bytes == 77);
    CHECK(intel_ddx_front_retain(ddx, NULL, &unchanged) == -22 && unchanged.bytes == 77);
    CHECK(intel_ddx_front_access(ddx, &second, refused_front, NULL) == -13);
    CHECK(intel_ddx_front_access(ddx, &owner, NULL, NULL) == -22);
    CHECK(xddx_references((uint32_t)(uintptr_t)&owner, (uint32_t)(uintptr_t)&owner + 1) >= 1);
    CHECK(native_ops->capabilities(&owner) == 3 && native_ops->cpu_ready(&owner));
    const struct fb_rect rectangle = {13, 17, 29, 11};
    CHECK(!native_ops->fill_rect(&owner, &rectangle, 0x5678));
    CHECK(rd(chip.fb + (17 * S + 13) * 2, 2) == 0x5678 && native_ops->cpu_ready(&owner));
    CHECK(!native_ops->copy_rect(&owner, &rectangle, 16, 19));
    CHECK(rd(chip.fb + (19 * S + 16) * 2, 2) == 0x5678);
    uint8_t pattern[8]; memset(pattern, 0x55, sizeof(pattern));
    CHECK(!native_ops->pattern_rect(&owner, &rectangle, pattern, 0x1234, 0xffff));
    for (unsigned y = 17; y < 28; y++) for (unsigned x = 13; x < 42; x++)
        CHECK(rd(chip.fb + (y * S + x) * 2, 2) == (x & 1 ? 0x1234u : 0xffffu));
    struct accel_cursor cursor = {.mask = {0xffffffff}, .image = {0x80000000},
        .foreground = 0xf800, .background = 0x07e0};
    CHECK(!native_ops->cursor_set(&owner, &cursor));
    CHECK(chip.pal[12] == 0 && chip.pal[13] == 255 && chip.pal[14] == 0 &&
        chip.pal[15] == 255 && chip.pal[16] == 0 && chip.pal[17] == 0);
    cursor.exact_rgb = true; cursor.foreground_rgb = 0x123456; cursor.background_rgb = 0xabcdef;
    CHECK(!native_ops->cursor_set(&owner, &cursor));
    CHECK(chip.pal[12] == 0xab && chip.pal[13] == 0xcd && chip.pal[14] == 0xef &&
        chip.pal[15] == 0x12 && chip.pal[16] == 0x34 && chip.pal[17] == 0x56);
    CHECK(!native_ops->cursor_move(&owner, 12, 24) && !native_ops->cursor_show(&owner, true));
    uint32_t cursor_phys = rd(chip.regs + 0x70084, 4);
    CHECK(cursor_phys >= RAM_BASE && cursor_phys <= RAM_BASE + RAM_PAGES * 4096u - 1024);
    const uint8_t *cursor_pixels = cpu_ram + cursor_phys - RAM_BASE;
    for (unsigned y = 0; y < 64; y++) for (unsigned x = 0; x < 16; x++) {
        uint8_t expected = x < 8 ? (!y && x < 4 ? 0 : 255) : (!y && x == 8 ? 128 : 0);
        CHECK(cursor_pixels[y * 16 + x] == expected);
    }
    CHECK(!native_ops->dpms(&owner, 3) && !native_ops->dpms(&owner, 0));
    CHECK(provider(provider_ctx, native_mapped, provider_ctx) == 0 && !front_maps);
    callback_error = -11;
    CHECK(provider(provider_ctx, native_mapped, provider_ctx) == -11 && !front_maps);
    callback_error = 0; fail_front_map = true;
    CHECK(provider(provider_ctx, native_mapped, provider_ctx) == -12 && !front_maps);
    fail_front_map = false; front_applied = VMM_CACHE_UC;
    CHECK(!provider(provider_ctx, native_mapped, provider_ctx) && !front_maps);
    front_applied = VMM_CACHE_WC;
    fail_withdraw = true; live_before = live_pages;
    CHECK(intel_ddx_owner_end(&owner) == -16 && changing && !attached && provider &&
        owner.front_reference && owner.ddx && live_pages == live_before);
    CHECK(!intel_ddx_owner_port(&owner));
    fail_withdraw = false;
    CHECK(!intel_ddx_owner_end(&owner)); empty(); CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    /* Failed publish before/after view retention and failed attach all keep
     * the original allocation until checked withdrawal/close. */
    for (unsigned retain = 0; retain < 2; retain++) {
        CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
        fail_publish = true; retain_publish = retain;
        CHECK(intel_ddx_owner_publish(&owner) == -12 && owner.front_reference && changing);
        fail_publish = retain_publish = false;
        CHECK(!intel_ddx_owner_end(&owner)); empty(); CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    }
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    fail_attach = true;
    CHECK(intel_ddx_owner_publish(&owner) == -12 && owner.publication && changing && owner.front_reference);
    fail_attach = false;
    CHECK(!intel_ddx_owner_publish(&owner) && attached && !changing);
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    /* Packed 24-bit native front uses its original pitch and RGB masks. */
    const struct xddx_layout packed = {24, 24, 640};
    chip.cpp = 3;
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &packed, &mode));
    CHECK(!intel_ddx_owner_publish(&owner) && current.bpp == 24 && current.pitch == S * 3 &&
        current.size == S * 3 * 480 && current.red_size == 8 && current.red_pos == 16 && current.green_pos == 8);
    CHECK(!native_ops->fill_rect(&owner, &rectangle, 0x123456));
    CHECK(chip.fb[(17 * S + 13) * 3] == 0x56 && chip.fb[(17 * S + 13) * 3 + 2] == 0x12);
    CHECK(!intel_ddx_owner_end(&owner)); empty(); chip.cpp = 2;
    const struct xddx_layout padded = {16, 15, 832};
    const struct xddx_mode wide = {800, 600, 60};
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &padded, &wide));
    CHECK(!intel_ddx_owner_publish(&owner) && current.width == 800 && current.height == 600 &&
        current.pitch == S * 2 && current.size == S * 2 * 600 && current.red_pos == 10 && current.rsvd_size == 1);
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    CHECK(!intel_ddx_owner_publish(&owner)); live_before = live_pages;
    lose_config = true;
    CHECK(provider(provider_ctx, native_mapped, provider_ctx) < 0 && !front_maps && owner.faulted);
    CHECK(intel_ddx_owner_end(&owner) < 0 && attached && owner.front_reference && live_pages == live_before);
    lose_config = false;
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    CHECK(!intel_ddx_owner_publish(&owner)); live_before = live_pages; chip.hang = true;
    CHECK(native_ops->fill_rect(&owner, &rectangle, 0) < 0 && !native_ops->cpu_ready(&owner));
    CHECK(intel_ddx_owner_end(&owner) < 0 && attached && provider && owner.front_reference && live_pages == live_before);
    chip.hang = false; run_ring(&chip);
    CHECK(!intel_ddx_owner_end(&owner)); empty(); CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    /* Indexed publication uses the existing desktop palette policy through
     * the original DDX DAC loader, with the original palette restored. */
    const struct xddx_layout indexed = {8, 8, 640}; chip.cpp = 1;
    uint8_t saved_palette[768]; memcpy(saved_palette, chip.pal, sizeof(saved_palette));
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &indexed, &mode));
    CHECK(!intel_ddx_owner_publish(&owner) && attached && current.bpp == 8 && current.red_size == 3 && current.blue_size == 2);
    for (unsigned i = 0; i < 256; i++) {
        CHECK(chip.pal[i * 3] == (i >> 5) * 9 * 255u / 63u);
        CHECK(chip.pal[i * 3 + 1] == ((i >> 2) & 7) * 9 * 255u / 63u);
        CHECK(chip.pal[i * 3 + 2] == (i & 3) * 21 * 255u / 63u);
    }
    CHECK(!native_ops->fill_rect(&owner, &rectangle, 0xe7) && chip.fb[17 * S + 13] == 0xe7);
    CHECK(!intel_ddx_owner_end(&owner)); empty(); chip.cpp = 2;
    CHECK(!memcmp(saved_palette, chip.pal, sizeof(saved_palette)));
    /* fx-intelops round 4 item 3: the module through the X server's provider,
     * its retention of the aperture, and its creation refusal. */
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    const struct xddx_drm_ops *dops = owner.services.drm;
    char busid[32]; snprintf(busid, sizeof(busid), "pci:0000:%02x:%02x.%u", gpu.bus, gpu.dev, gpu.fn);
    void *file = NULL, *none = NULL;
    CHECK(dops->open(owner.services.drm_ctx, "i915", NULL, &none) == -19 && !none);
    CHECK(!dops->open(owner.services.drm_ctx, "i810", busid, &file) && file);
    char name[8] = {0};
    struct uapi_version v = {.name_len = sizeof(name) - 1, .name = name};
    CHECK(!dops->ioctl(owner.services.drm_ctx, file, DRM_IOC(3, 0, sizeof(v)), &v, sizeof(v)));
    CHECK(v.major == 1 && v.minor == 4 && !strcmp(name, "i810"));
    lose_config = true;                                          /* a lost transaction refuses the file */
    CHECK(dops->ioctl(owner.services.drm_ctx, file, DRM_IOC(3, 0, sizeof(v)), &v, sizeof(v)) < 0);
    lose_config = false;
    /* an open DRM file keeps the module, so the aperture stays lent */
    CHECK(intel_ddx_owner_end(&owner) == -16 && owner.ddx && owner.drm && owner.lent && changing && taken);
    CHECK(!dops->close(owner.services.drm_ctx, file));
    /* an i8103d borrow in progress keeps it too */
    CHECK(!i810_drm_exclusive_begin(1000));
    CHECK(intel_ddx_owner_end(&owner) == -16 && owner.drm && owner.lent);
    i810_drm_exclusive_end();
    CHECK(!intel_ddx_owner_end(&owner)); empty(); CHECK(!i810_drm_owner_live() && !drm_pages);
    CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    /* a ring timeout while a client holds the module's DRM lock: the owner's
     * stop proof (stopped_engine + ci810_engine_idle) keeps the DDX until it
     * unlocks, then the open files keep the module until they close */
    struct uapi_map { unsigned long offset, size; int type, flags; void *handle; int mtrr; };
    struct uapi_lock { int context, flags; };
    CHECK(!intel_ddx_owner_begin(&owner, &gpu, &layout, &mode));
    dops = owner.services.drm;
    /* fx-intelops round 6: the DDX is the module's DRI1 master (DRIScreenInit
     * created the lock SAREA, I810DRIScreenInit ran I810_INIT); the second
     * lock SAREA a test master made before is refused as in Linux. */
    void *intruder = NULL, *client = NULL;
    CHECK(!dops->open(owner.services.drm_ctx, "i810", NULL, &intruder) && intruder);
    struct uapi_map sarea = {.size = 0x2000, .type = 2 /* _DRM_SHM */, .flags = 0x20 /* _DRM_CONTAINS_LOCK */};
    CHECK(dops->ioctl(owner.services.drm_ctx, intruder, DRM_IOC(3, 0x15, sizeof(sarea)), &sarea, sizeof(sarea)) < 0);
    CHECK(!dops->close(owner.services.drm_ctx, intruder));
    CHECK(!dops->open(owner.services.drm_ctx, "i810", NULL, &client) && client);
    chip.hang = true;
    ddx = intel_ddx_owner_port(&owner); CHECK(ddx);
    CHECK(intel_ddx_fill(ddx, 0, 0, 1, 1, 0x55aa) < 0);
    /* the request's DRI block released the server's lock: the client takes it */
    struct uapi_lock lock = {.context = (int)ci810_context(client)};
    CHECK(!dops->ioctl(owner.services.drm_ctx, client, DRM_IOC(1, 0x2a, sizeof(lock)), &lock, sizeof(lock)));
    chip.hang = false; run_ring(&chip);
    CHECK(intel_ddx_owner_end(&owner) < 0 && owner.ddx && owner.drm && changing);
    /* a native request waits for the client's lock, bounded, and is refused */
    CHECK(intel_ddx_sync(owner.ddx) == -16);
    CHECK(!dops->ioctl(owner.services.drm_ctx, client, DRM_IOC(1, 0x2b, sizeof(lock)), &lock, sizeof(lock)));
    CHECK(intel_ddx_owner_end(&owner) == -16 && owner.ddx && owner.drm && owner.lent);
    CHECK(!dops->close(owner.services.drm_ctx, client));
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    /* A lost module with client storage must still retire to firmware.
     * The independent proof refuses while the modeled ring cannot drain. */
    CHECK(!intel_ddx_owner_begin(&owner,&gpu,&layout,&mode));
    CHECK(!intel_ddx_owner_publish(&owner));
    gl=NULL;
    CHECK(!i810_mesa_module_open(&gl,&gl_screen));
    /* fx-intelops round 10 (review r3 finding 10): the client holds a live
     * GLX context (HELLO, CONTEXT, COMMIT: a DRM context of the module) when
     * the device is lost; its close (EXIT: DRIDestroyContextPriv and
     * drmDestroyContext on the lost, retired device) must complete. */
    struct cm_i810_glx_wire lost_glx={.version=CM_I810_GLX_VERSION,.op=CM_GLX_HELLO};
    CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&lost_glx,sizeof(lost_glx)));
    CHECK(lost_glx.hardware);                       /* a new server generation: CONFIG needed */
    /* The pinned provider's set (i810screen.c i810FillInModes, intel_port.c
     * glx_configs_valid): RGB565, depth 16, stencil 0/8, single/double,
     * accumulation 0/16. */
    struct {struct cm_i810_glx_wire header;struct cm_i810_glx_config configs[8];} lost_configs = {
        .header={.version=CM_I810_GLX_VERSION,.op=CM_GLX_CONFIG,.config_count=8}};
    for (unsigned i=0;i<8;i++) {
        struct cm_i810_glx_config *k=&lost_configs.configs[i];
        unsigned accum=i&4u ? 16u : 0u, stencil=i&2u ? 8u : 0u;
        k->red=5; k->green=6; k->blue=5; k->depth=16; k->stencil=stencil; k->double_buffer=i&1u;
        k->accum_red=k->accum_green=k->accum_blue=accum; k->transparent=0x8000u;
        k->rating=(accum || stencil) ? 0x8001u : 0x8000u;
    }
    CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&lost_configs,sizeof(lost_configs)));
    lost_glx=(struct cm_i810_glx_wire){.version=CM_I810_GLX_VERSION,.op=CM_GLX_CONTEXT,.format=1};
    CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&lost_glx,sizeof(lost_glx)) && lost_glx.context);
    lost_glx.op=CM_GLX_CONTEXT_COMMIT;
    CHECK(!i810_mesa_module_control(gl,CM_I810_GLX_COMMAND,&lost_glx,sizeof(lost_glx)));
    memset(&swap,0,sizeof(swap));
    swap.state.nbox=1; swap.state.boxes[0]=(struct drm_clip_rect){0,0,8,8};
    swap.clear=(drm_i810_clear_t){0x1234,0,I810_BACK};
    run_ring(&chip);
    CHECK(!i810_mesa_module_control(gl,DRM_I810_CLEAR,&swap,sizeof(swap)));
    chip.hang=true;
    CHECK(ci810_quiescent(i810_drm_owner_device(owner.drm))==-5);
    owner.faulted=true; owner.cpu_safe=false;
    CHECK(i810_mesa_module_close(gl)<0 && !owner.cpu_safe);
    chip.hang=false; run_ring(&chip);
    struct ci810_stats lost_stats; ci810_stats_get(i810_drm_owner_device(owner.drm), &lost_stats);
    CHECK(lost_stats.lost);
    CHECK(!i810_mesa_module_close(gl));              /* EXIT on the lost device released the context */
    CHECK(!intel_ddx_owner_end(&owner)); empty();
    CHECK(!memcmp(saved,&I810_PTE(0),sizeof(saved)));
    record_scenarios(&layout, &mode);
    CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    /* another live module device: the transaction refuses and rolls back */
    static uint8_t other_mmio[0x80000], other_aperture[1u << 20];
    const struct i810_drm_owner_desc other_desc = {.ctx = NULL, .pci_device = 0x7121, .mmio = other_mmio,
        .mmio_bus = 0xf0000000u, .mmio_bytes = sizeof(other_mmio), .aperture = other_aperture,
        .aperture_bus = 0xe0000000u, .aperture_bytes = sizeof(other_aperture), .access = refused_access,
        .set_master = refused_access, .agp = &other_agp};
    struct i810_drm_owner *other = NULL;
    other_access = 0;
    foreign = true; CHECK(!i810_drm_owner_create(&other_desc, &other) && other && foreign_allocs); foreign = false;
    CHECK(intel_ddx_owner_begin(&owner, &gpu, &layout, &mode) == -16 && !owner.changing && !owner.drm);
    foreign = true; CHECK(!i810_drm_owner_destroy(other) && !foreign_allocs); foreign = false; empty();
    CHECK(!memcmp(saved, &I810_PTE(0), sizeof(saved)));
    printf("PASS i810 DRM module of the transaction: provider open/VERSION, lost-authority refusal, open file and i8103d borrow retain the aperture, ring timeout with a client holding the DRM lock retains the DDX until unlock, live-device refusal rolls back\n");
    CHECK(change_begins == change_ends && commits == change_ends);
    CHECK(!munmap(chip.fb, APERTURE) && !munmap(cpu_ram, (size_t)RAM_PAGES * 4096u));
    free(dev_ram); CHECK(!close(ram_fd));
    printf("PASS %04x %u MiB i810 candidate display transaction + original DDX/agpgart: exclusive aperture, real pixels, lost-authority/writer retention, every claim/map/%u allocation failure, checked stop/restore retry and fresh session\n", gpu.device, APERTURE >> 20, allocations);
    printf("PASS retained native front: original 8/15/16/24-bit layouts/palette/padded pitch, scoped CPU maps (%u unmapped), 2D/cursor/DPMS, topology pin, callback exclusion, UC/WC, publication/attach/withdraw failures, attached loss/hang retention and retry\n", front_unmaps);
    return 0;
}
