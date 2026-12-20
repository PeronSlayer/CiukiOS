/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 4 (gen3, P6): the real kernel behind the seam of
 * tests/host/gallium_i915_kernel.h for the end-to-end test
 * (tests/host/test_gallium_i915_e2e.py): the Linux v6.1.100 i915 module port
 * on the shared linuxdrm layer (the host build of tests/host/test_i915_port.py
 * kernel_side), bound to the gen2/gen3 GPU model of i915_gpu_model.h, with
 * one open layer file per kernel.
 *
 * gallium_i915_kernel_open: the model reset for the chip, the layer's
 * platform installed once (the model's PLATFORM), i915_port_create with the
 * model's lease (gen3: the platform-reserved chipset flush page, decision
 * 5), linuxdrm_open. The one ioctl entry is the CiukiOS adapter's path for a
 * client's CONTROL_REF (linuxdrm/adapter.c): the argument copied in
 * (_IOC_SIZE bytes), linuxdrm_ioctl with this process's memory as the user
 * copies, linuxdrm_ioctl_out's bytes copied back (also after an error, as
 * drm_ioctl does). CG_DRM_IOCTL_PRESENT is served as the kernel platform's
 * present hook serves it (intel2d/i915_platform.c): round 8, the object read
 * through the GTT with its fence register (i915_port_present_gtt) into the
 * scanout, after which the client touches no plane. Round 8:
 * CG_DRM_IOCTL_MAP/UNMAP are the adapter's client mappings (linuxdrm/
 * adapter.c ld_map: linuxdrm_map, every page faulted through the module's
 * GTT fault handler) in this process (i915_aperture_host.c: the CPU's
 * accesses through the model's aperture, GTT and fences); the module's
 * revokes (fence steals, evictions) reach them through the layer's
 * platform unmap. With GALLIUM_I915_KERNEL_NO_PRESENT it
 * answers -ENOTTY (a kernel without the request). close: linuxdrm_close,
 * i915_port_destroy (proven idle, every window entry and register put back,
 * every page returned: the model's check_handback). renders = 1: the
 * batches run on the model, so the test checks pixels.
 *
 * A chip the port cannot bind on this model (outside the gen2/gen3 classes
 * it emulates) gets a kernel whose every request fails with -ENODEV, which
 * the client's family refuses before any object exists (the test's
 * refused() cases need only that). Round 5: the module binds every gen3
 * chip of the upstream table (E7221 and 945GME included, device.c
 * gen3_id); the E7221 kernel is bound, and the client refuses it (not in
 * the Gallium i915 driver's table), which closes the kernel unused. */
#include "i915_gpu_model.h"
static uint32_t fixture_generation=42;
#include "gallium_i915_kernel.h"
#include <drm/i915_drm.h>
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include "src/kernel/drivers/video/linuxdrm/adapter.h"
#include "src/kernel/drivers/video/intel2d/i915_platform.h"
#define I915_APERTURE_HOST_NO_ADAPTER 1
#include "i915_aperture_host.h"

/* ---- fx-i915 round 5: the production gen3 platform's environment ---------
 * GALLIUM_I915_KERNEL_PLATFORM binds the module through
 * intel2d/i915_platform.c. Its owner services (driver.c intel2d_i915_*) are
 * these, over the model and the real 2D engine (intel2d/engine.c) on the
 * gen3 chip, with driver.c's own bounds: the register lease
 * (intel2d_i915_mmio_ok), the GTT window of the hand-over, the flush page
 * the owner enabled (I915_IFPADDR = IFP_BUS | 1, as driver.c start() does
 * when the firmware left it disabled) and the configuration writes it
 * admits (intel2d_i915_config_write). The adapter's owner registration is
 * captured here: the shim reaches the platform's layout and present_bo
 * hooks directly (the adapter's CONTROL_REF path itself is the gen2
 * end-to-end's, tests/host/mesa_i915_kernel_test.c). */
static struct {
    struct intel_engine engine;
    struct fb_device fb;
    struct render3d_service *svc;
    const struct linuxdrm_ciuki_owner *owner;
    struct ciuki_drm_info info;
    uint16_t device, bridge;
    unsigned sections, takebacks, quarantines, losses, refused_mmio, refused_pte, refused_cfg, cfg_writes, klogs;
    char lastklog[200];
} own;
const struct drm_driver linuxdrm_ciuki_driver;
int linuxdrm_ciuki_register(const struct linuxdrm_ciuki_owner *o) { if (own.owner) return -EBUSY; own.owner = o; return 0; }
void linuxdrm_ciuki_unregister(const struct linuxdrm_ciuki_owner *o) { if (own.owner == o) own.owner = NULL; }
int intel2d_i915_view(struct intel2d_i915_view *v)
{
    if (!own.engine.active && !own.engine.handed) return -ENODEV;
    *v = (struct intel2d_i915_view){.engine = &own.engine, .fb = own.fb, .device = own.device, .bridge_device = own.bridge,
        .subsystem_vendor = 0x8086, .subsystem_device = own.device, .revision = 2, .mmio_bus = MMIO_BUS,
        .aperture_bus = GMADR_BUS, .aperture_bytes = APERTURE, .gtt_bus = GTT_BUS, .ifp_bus = IFP_BUS, .gen3 = true,
        /* Round 9: the model's firmware scanout lies in stolen memory 1:1
         * from GGTT 0 (model_reset), plane A on pipe A. */
        .stolen_bus = SCAN_BUS, .stolen_bytes = SCAN_BYTES, .plane_pipe = 0};
    return 0;
}
bool intel2d_i915_mmio_ok(uint32_t offset, unsigned bytes, bool write)
{
    bool ok = (bytes == 1 || bytes == 2 || bytes == 4) && !(offset & (bytes - 1u)) &&
        (offset + bytes <= 0x10000u || (!write && offset >= 0x10200u && offset + bytes <= 0x10204u) ||
         (!write && offset >= 0x70000u && offset + bytes <= 0x72000u));
    if (!ok) own.refused_mmio++;
    return ok;
}
uint32_t intel2d_i915_mmio_read(uint32_t offset, unsigned bytes) { return mmio_read(NULL, offset, bytes); }
void intel2d_i915_mmio_write(uint32_t offset, uint32_t value, unsigned bytes) { mmio_write(NULL, offset, value, bytes); }
uint32_t intel2d_i915_pte_read(unsigned index) { return pte_read(NULL, index); }
void intel2d_i915_pte_write(unsigned index, uint32_t pte)
{
    /* Round 10: the scanout lease takes its leased (firmware) values too. */
    bool lease = index < M.lease_pages && pte == SCAN_BUS + index * 4096u + 1u;
    if (!lease && (index < M.win_first || index - M.win_first >= M.win_pages)) { own.refused_pte++; return; }
    pte_write(NULL, index, pte);
}
unsigned intel2d_i915_pte_count(void) { return ENTRIES; }
int intel2d_i915_config_read(unsigned function, unsigned where, uint32_t *value, unsigned bytes)
{ return pci_read(NULL, function, where, value, bytes); }
int intel2d_i915_config_write(unsigned function, unsigned where, uint32_t value, unsigned bytes)
{
    if ((function == 1 && where == 0x60 && bytes == 4 && value == (IFP_BUS | 1u)) ||
        (function == 0 && where == 0xc0 && bytes == 1 && value <= 1u)) {
        own.cfg_writes++;
        return pci_write(NULL, function, where, value, bytes);
    }
    own.refused_cfg++;
    return -EPERM;
}
void intel2d_i915_ifp_write(uint32_t offset, uint32_t value) { ifp_write(NULL, offset, value); }
void intel2d_i915_clflush(void *address, unsigned long bytes) { clflush(NULL, address, bytes); }
void intel2d_i915_wbinvd(void) { wbinvd(NULL); }
bool intel2d_i915_live(void) { return !M.lost; }
uint64_t intel2d_i915_now_us(void) { return M.clock / 1000u; }
int intel2d_i915_handover(struct intel_handover *h)
{
    int e = intel_engine_handover(&own.engine, h);
    if (!e) { M.win_first = h->window_first; M.win_pages = h->window_pages; }
    return e;
}
int intel2d_i915_takeback(void) { own.takebacks++; return intel_engine_takeback(&own.engine, o_now(0) + INTEL_WAIT_US); }
int intel2d_i915_release(void) { return intel_engine_release(&own.engine); }   /* fx-intelops round 2 addendum: the owner stop */
void intel2d_i915_quarantine(const char *why) { own.quarantines++; intel_engine_quarantine(&own.engine, why); }
int fbdev_render3d_enter(uint32_t generation) { own.sections++; return generation == own.fb.generation ? 0 : -EBUSY; }
void fbdev_render3d_leave(void) { }
int linuxdrm_kernel_init(void) { model_platform_init(); return 0; }
uint32_t pmm_total_usable(void) { return 32768u; }
void klog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(own.lastklog, sizeof(own.lastklog), fmt, ap);
    va_end(ap);
    own.klogs++;
    if (getenv("I915_PORT_VERBOSE")) fprintf(stderr, "klog: %s\n", own.lastklog);
}
void render3d_init(struct render3d_service *s, const struct render3d_host *host, uint32_t generation,
                   const struct render3d_backend *backend, void *device, struct render3d_extent heap)
{
    (void)heap;
    s->host = *host; s->generation = generation; s->backend = backend; s->device = device; s->admission = true;
}
void render3d_device_lost(struct render3d_service *s) { own.losses++; s->quarantined = true; s->admission = false; }
static void *h_alloc(void *ctx, size_t bytes) { (void)ctx; return calloc(1, bytes); }
static void h_free(void *ctx, void *p) { (void)ctx; free(p); }
/* The 2D owner's gen3 publication: the flush-page write (driver.c publish:
 * the owner's lease 2). */
static int o_publish3(void *c, const void *p, unsigned bytes, struct intel_wait *w)
{ (void)c; (void)p; (void)bytes; (void)w; M.ifp_writes++; return 0; }
const struct render3d_backend *render3d_intel_i915_backend(void);

#define SHIM_SCAN_BYTES (1024u * 1024u)
struct shim {
    struct i915_port *port;
    struct linuxdrm_file *file;
    uint32_t pci;
    unsigned flags;
    unsigned live, presents, maps, unmaps;
    bool bound, platform;
};
/* Round 8: one client mapping (the adapter's ld_map record, restated). */
struct shim_map {
    struct shim_map *next;
    struct linuxdrm_mapping *mapping;
    const void *space;
    uint64_t offset;
    uint32_t pages, address;
    uint32_t *frames;                       /* frame | 1, 0 absent (revoked) */
    void *cookie;
};
static struct shim_map *shim_maps;
static int shim_frame(void *map, uint32_t index, uint32_t *frame, int *kernel)
{
    struct shim_map *r = map;
    *kernel = 0;
    if (!r->frames[index]) {
        struct linuxdrm_map_page pg;
        int e = linuxdrm_map_pages(r->mapping, index, 1, &pg);
        if (e) return e;
        r->frames[index] = (uint32_t)pg.frame | 1u;
        *kernel = 1;
    }
    *frame = r->frames[index] & ~0xFFFu;
    return 0;
}
/* linuxdrm_ciuki_revoke, for this shim's mappings. */
static void shim_revoke(const void *space, uint64_t offset, uint64_t bytes)
{
    uint64_t end = offset + bytes < offset ? UINT64_MAX : offset + bytes;
    for (struct shim_map *r = shim_maps; r; r = r->next) {
        uint64_t mend = r->offset + ((uint64_t)r->pages << 12);
        if (r->space != space || end <= r->offset || offset >= mend) continue;
        uint64_t a = offset > r->offset ? offset : r->offset, b = end < mend ? end : mend;
        uint32_t first = (uint32_t)((a - r->offset) >> 12), last = (uint32_t)((b - r->offset + 4095) >> 12);
        aph_revoke(r->cookie, first, last - first);
        for (uint32_t i = first; i < last; i++) r->frames[i] = 0;
    }
}
struct cg_map_record;
struct cg_unmap_record;
static int shim_map_request(struct linuxdrm_file *file, struct cg_map_record *m);
static int shim_unmap_request(const struct cg_unmap_record *u);
/* The kernel's owner hooks (i915_platform.c attach): this shim serves the
 * mappings itself (above), not through the adapter. */
void linuxdrm_kernel_owner_hooks(struct linuxdrm_ciuki_owner *o) { (void)o; }
static unsigned char *shim_scan;            /* the leased scanout the present writes (the platform's fb) */

static int u_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx;
    if (!address) return -EFAULT;
    memcpy(dst, (const void *)(uintptr_t)address, bytes);
    return 0;
}
static int u_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    (void)ctx;
    if (!address) return -EFAULT;
    memcpy((void *)(uintptr_t)address, src, bytes);
    return 0;
}
static const struct linuxdrm_user USER = { NULL, u_read, u_write };
/* The present's sink: only addresses inside the scanout (i915_platform.c). */
static int scan_read(void *ctx, void *dst, linuxdrm_u64 address, uint32_t bytes)
{
    (void)ctx; (void)dst; (void)address; (void)bytes;
    return -EFAULT;
}
static int scan_write(void *ctx, linuxdrm_u64 address, const void *src, uint32_t bytes)
{
    (void)ctx;
    uintptr_t first = (uintptr_t)shim_scan, end = first + SHIM_SCAN_BYTES;
    if (address < first || address > end || bytes > end - (uintptr_t)address) return -EFAULT;
    memcpy((void *)(uintptr_t)address, src, bytes);
    return 0;
}
static const struct linuxdrm_user SCAN = { NULL, scan_read, scan_write };

/* struct cg_drm_present (sdk/gallium/cg_drm.h), restated: abi.h
 * struct ciuki_drm_present, 6 u32 (test_vmwgfx_port.py present_record
 * checks the two agree). */
struct cg_drm_present_record { uint32_t handle, offset, pitch, width, height, cpp; };
static int present(struct shim *s, const struct cg_drm_present_record *p);

static int shim_ioctl(void *ctx, unsigned long request, void *arg)
{
    struct shim *s = ctx;
    uint32_t cmd = (uint32_t)request, n = _IOC_SIZE(cmd);
    if (!s->bound) return -ENODEV;
    aph_sync();                        /* round 8: the client's stores through its maps, before the kernel runs */
    if (cmd == 0x40184303u) {                                  /* CG_DRM_IOCTL_PRESENT (cg_drm.h, abi.h) */
        if (s->flags & GALLIUM_I915_KERNEL_NO_PRESENT) return -ENOTTY;
        return present(s, arg);
    }
    if (cmd == 0xC0204301u) {                                  /* CG_DRM_IOCTL_MAP (cg_drm.h, abi.h) */
        int e = shim_map_request(s->file, arg);
        if (!e) s->maps++;
        if (M.error) { fprintf(stderr, "gallium e2e: model error %s after MAP\n", M.error); exit(1); }
        return e;
    }
    if (cmd == 0x40104302u) {                                  /* CG_DRM_IOCTL_UNMAP */
        int e = shim_unmap_request(arg);
        if (!e) s->unmaps++;
        return e;
    }
    unsigned char *copy = calloc(1, n ? n : 1);
    if (!copy) return -ENOMEM;
    if (n) memcpy(copy, arg, n);
    int e = linuxdrm_ioctl(s->file, cmd, copy, n, (linuxdrm_u64)(uintptr_t)arg, &USER);
    uint32_t out = linuxdrm_ioctl_out(linuxdrm_bound(), cmd, n);
    if (out) memcpy(arg, copy, out);
    if (!e && cmd == DRM_IOCTL_I915_GEM_CREATE) s->live++;
    if (!e && cmd == DRM_IOCTL_GEM_CLOSE) s->live--;
    free(copy);
    if (M.error) { fprintf(stderr, "gallium e2e: model error %s after request %08x\n", M.error, cmd); exit(1); }
    return e;
}

/* struct cg_drm_map / cg_drm_unmap (sdk/gallium/cg_drm.h), restated:
 * abi.h struct ciuki_drm_map / ciuki_drm_unmap. */
struct cg_map_record { uint64_t offset, bytes; uint32_t prot, pad; uint64_t address; } __attribute__((packed, aligned(4)));
struct cg_unmap_record { uint64_t address, bytes; } __attribute__((packed, aligned(4)));
_Static_assert(sizeof(struct cg_map_record) == sizeof(struct ciuki_drm_map), "map record");
_Static_assert(sizeof(struct cg_unmap_record) == sizeof(struct ciuki_drm_unmap), "unmap record");
static int shim_map_request(struct linuxdrm_file *file, struct cg_map_record *m)
{
    static const struct aph_ops ops = {.frame = shim_frame, .rw = ap_frame_rw, .is_aperture = ap_is_aperture};
    aph_init(&ops);
    model_revoke_hook = shim_revoke;
    if (m->pad || (m->prot != 1 && m->prot != 3)) return -EINVAL;       /* adapter.c ld_map */
    struct shim_map *r = calloc(1, sizeof(*r));
    CHECK(r);
    int e = linuxdrm_map(file, m->offset, m->bytes, (m->prot & 2u) != 0, &r->mapping, &r->space);
    if (e) { free(r); return e; }
    r->offset = m->offset;
    r->pages = linuxdrm_map_size(r->mapping);
    r->frames = calloc(r->pages, sizeof(uint32_t));
    CHECK(r->frames);
    for (uint32_t i = 0; i < r->pages && !e; i++) {          /* MAP_POPULATE, as ld_map */
        struct linuxdrm_map_page pg;
        e = linuxdrm_map_pages(r->mapping, i, 1, &pg);
        if (!e) r->frames[i] = (uint32_t)pg.frame | 1u;
    }
    if (!e) e = aph_map(r, r->pages, m->prot, &r->address, &r->cookie);
    if (e) {
        (void)linuxdrm_unmap(r->mapping);
        free(r->frames); free(r);
        return e;
    }
    r->next = shim_maps; shim_maps = r;
    m->address = r->address;
    return 0;
}
static int shim_unmap_request(const struct cg_unmap_record *u)
{
    for (struct shim_map **at = &shim_maps; *at; at = &(*at)->next) {
        struct shim_map *r = *at;
        if (r->address != u->address || ((uint64_t)r->pages << 12) != ((u->bytes + 4095u) & ~(uint64_t)4095u)) continue;
        (void)aph_unmap(r->cookie);
        *at = r->next;
        CHECK(!linuxdrm_unmap(r->mapping));
        free(r->frames); free(r);
        return 0;
    }
    return -EINVAL;
}

static int present(struct shim *s, const struct cg_drm_present_record *p)
{
    if (s->platform) {
        /* The production present: the platform's present_bo (round 7: the
         * GTT view of the client's object into the leased scanout at (0,0)); then the
         * scanout rows must be the object's. */
        struct ciuki_drm_present r = {p->handle, p->offset, p->pitch, p->width, p->height, p->cpp};
        unsigned blt0 = M.scanline_waits;
        int e = own.owner->present_bo(own.owner->ctx, s->file, &r, &own.info);
        if (e) return e;
        /* Round 9 (contract 20.3): the production present is the X
         * server's blitter copy into the initial plane object (one
         * scan-line wait each). */
        CHECK(M.scanline_waits == blt0 + 1);
        /* Round 8: compared with the object as the CPU reads it through
         * the GTT and its fence (the model's aperture: an X-tiled window
         * colour buffer). */
        uint32_t row = p->width * p->cpp;
        unsigned char *rows = malloc((size_t)row * p->height);
        CHECK(rows);
        CHECK(!i915_port_present_gtt(s->file, p->handle, p->offset, p->pitch, row, p->height,
                                     (uint64_t)(uintptr_t)rows, row, &USER));
        for (uint32_t y = 0; y < p->height; y++)
            CHECK(!memcmp(rows + (size_t)y * row, own.fb.mapped + (size_t)y * own.fb.pitch, row));
        /* fx-gpuhist round 25 (lead decision 2): the window present's GTT
         * path reads the object the adapter holds (linuxdrm_bo_hold), never
         * the handle: the same rows. */
        struct drm_gem_object *frame = NULL;
        CHECK(!linuxdrm_bo_hold(s->file, p->handle, &frame) && frame);
        unsigned char *again = malloc((size_t)row * p->height);
        CHECK(again);
        CHECK(!i915_port_present_gtt_object(s->file, frame, p->offset, p->pitch, row, p->height,
                                            (uint64_t)(uintptr_t)again, row, &USER));
        CHECK(!memcmp(again, rows, (size_t)row * p->height));
        CHECK(i915_port_present_gtt_object(s->file, NULL, p->offset, p->pitch, row, p->height,
                                           (uint64_t)(uintptr_t)again, row, &USER) == -EINVAL);
        linuxdrm_bo_put(s->file, frame);
        free(again);
        free(rows);
        s->presents++;
        return 0;
    }
    if (!p->width || !p->height || !p->cpp || (uint64_t)p->width * p->cpp > p->pitch) return -EINVAL;
    uint32_t row = p->width * p->cpp;
    if ((uint64_t)row * p->height > SHIM_SCAN_BYTES) return -EINVAL;
    /* Round 8: through the GTT and the fence, as present_bo reads it. */
    int e = i915_port_present_gtt(s->file, p->handle, p->offset, p->pitch, row, p->height,
                                  (uint64_t)(uintptr_t)shim_scan, row, &SCAN);
    if (e) return e;
    s->presents++;
    return 0;
}

static unsigned shim_live(void *ctx) { return ((struct shim *)ctx)->live; }

static void platform_close(struct shim *s)
{
    const struct render3d_backend *backend = render3d_intel_i915_backend();
    CHECK(!linuxdrm_close(s->file));
    /* Round 10 (contract 21): the production platform lent the whole
     * stolen range; the plane object is at its fixed GGTT address, bound
     * with the leased values; the ring and the scratch are stolen objects. */
    struct i915_port_stats live;
    CHECK(!intel_i915_stats(&live));
    if (!live.front_fixed || live.front_gtt || !live.ring_stolen || !live.scratch_stolen ||
        live.stolen_pages != SCAN_BYTES / 4096u || live.lease_writes != M.lease_pages) {
        fprintf(stderr, "gallium e2e platform %04x: front_fixed %d gtt %x ring %d scratch %d stolen %u lease %u/%u\n",
                s->pci, live.front_fixed, live.front_gtt, live.ring_stolen, live.scratch_stolen, live.stolen_pages,
                live.lease_writes, M.lease_pages);
        exit(1);
    }
    backend->unreserve(own.svc->device);                       /* drm.c after the last close: unbind, take-back */
    struct i915_port_stats st;
    CHECK(intel_i915_stats(&st) == -ENODEV);                   /* no module bound */
    if (own.takebacks != 2 || own.quarantines || own.losses || own.svc->quarantined || !own.engine.active ||
        own.engine.handed || own.refused_mmio || own.refused_pte || own.refused_cfg) {
        fprintf(stderr, "gallium e2e platform %04x: takebacks %u quarantines %u losses %u refused mmio/pte/cfg %u/%u/%u %s / %s\n",
                s->pci, own.takebacks, own.quarantines, own.losses, own.refused_mmio, own.refused_pte, own.refused_cfg,
                own.lastklog, M.lastlog);
        exit(1);
    }
    /* Taken back: the 2D ring draws again (gen3 publication through the
     * flush page), then the owner stops and everything is as at boot. */
    struct fb_rect rect = {0, 0, 8, 4};
    CHECK(!own.engine.ops.fill_rect(&own.engine, &rect, 0x0000ff00u));
    uint32_t px; memcpy(&px, own.fb.mapped, 4); CHECK(px == 0x0000ff00u);
    CHECK(!intel_engine_stop(&own.engine));
    backend->detach(own.svc, own.svc->device);
    CHECK(!own.owner);
    free(own.svc);
    own.svc = NULL;
    M.gtt_outside = 0;                                          /* the 2D owner's own entries (checked by its stop) */
    if (M.allocs != M.frees) model_dump_live();
    check_handback();
    printf("  platform %04x: probe qualified the gen3 backend, reserve = gen3 hand-over + bind, family %u layout, "
           "%u presents into the scanout, unreserve = unbind + take-back (2D fill after it), %u sections, "
           "%u admitted configuration writes, %u flush-page writes, no access outside the owner's leases\n", s->pci,
           own.info.driver, s->presents, own.sections, own.cfg_writes, M.ifp_writes);
}

/* Round 5: what the gen3 model's depth, blend and cube/volume paths did
 * during this kernel's frames (the pixel checks are the test's). */
static void model_coverage(const struct shim *s)
{
    const struct gen3_3d *g = &M.g3;
    if (g->depth_pass || g->depth_fail || g->blended || g->cube_texels || g->volume_texels)
        printf("  model %04x: depth test pass %u fail %u, depth writes %u, blended %u, alpha-test kills %u, "
               "cube texels %u, volume texels %u\n", s->pci, g->depth_pass, g->depth_fail, g->depth_writes, g->blended,
               g->alpha_killed, g->cube_texels, g->volume_texels);
    /* Round 7: upstream's default tiling reached the 3D engine (X-tiled
     * colour buffer and textures, read in tiles by the model). */
    if (g->tiled_pixels || g->tiled_texels || M.fenced_spans)
        printf("  model %04x: tiled pixels %u, tiled texels %u, fenced blit spans %u, swizzled accesses %u\n", s->pci,
               g->tiled_pixels, g->tiled_texels, M.fenced_spans, M.swizzled_spans);
    /* Round 8: the client's GTT maps (the module's GTT mmap path). */
    if (s->maps)
        printf("  maps %04x: %u GTT maps / %u unmaps, %u pages loaded through the aperture (%u CPU spans through a "
               "fence), %u written back, %u revoked pages, %u faults the module answered again\n", s->pci, s->maps,
               s->unmaps, aps.aperture_pages, M.cpu_fenced_spans, aps.writebacks, aps.revoked_pages, aps.kernel_faults);
}

static void shim_close(void *ctx)
{
    struct shim *s = ctx;
    if (s->bound) model_coverage(s);
    if (shim_maps || s->maps != s->unmaps || aps.failure) {
        fprintf(stderr, "gallium e2e %04x: maps left %s, %u maps %u unmaps, failure %s\n", s->pci, shim_maps ? "yes" : "no",
                s->maps, s->unmaps, aps.failure ? aps.failure : "-");
        exit(1);
    }
    if (s->platform && s->bound) { platform_close(s); free(s); return; }
    if (s->bound) {
        CHECK(!linuxdrm_close(s->file));
        int e = i915_port_destroy(s->port);
        if (e) { fprintf(stderr, "gallium e2e: destroy %04x: %d %s %s\n", s->pci, e, M.error ? M.error : "-", M.lastlog); exit(1); }
        if (M.allocs != M.frees) model_dump_live();     /* diagnosis before check_handback's verdict */
        check_handback();
        for (uint32_t i = WINDOW_PAGES; i < M.win_pages; i++) CHECK(M.gtt[WINDOW_FIRST + i] == 0);   /* round 7: the whole lease */
    }
    free(s);
}

static uint16_t bridge_of(uint32_t pci)
{
    switch (pci) {
    case 0x2582: return 0x2580;   /* 915G */
    case 0x258a: return 0x2588;   /* E7221 */
    case 0x2592: return 0x2590;   /* 915GM */
    case 0x2772: return 0x2770;   /* 945G */
    case 0x27a2: return 0x27a0;   /* 945GM */
    case 0x27ae: return 0x27ac;   /* 945GME */
    case 0x3582: return 0x3580;   /* 855GM */
    default: return 0;
    }
}

/* Round 5: the production gen3 path, as at boot then at the first OPEN:
 * the 2D owner reserves and starts its ring and self-checks; first-OPEN
 * functional bring-up admits the backend (intel_i915_probe: hand-over,
 * bind, two verified COLOR_BLT batches read back, unbind, take-back); the
 * backend attaches (the adapter's owner registration) and lays out the
 * client (family 14); drm.c's reserve hands the engine over and binds the
 * module; the client is a layer file on the bound device. */
static int platform_open(struct shim *s, struct gallium_i915_kernel *k)
{
    (void)k;
    memset(&own, 0, sizeof(own));
    own.device = (uint16_t)s->pci; own.bridge = bridge_of(s->pci);
    M.ifpaddr = IFP_BUS | 1u;                                   /* driver.c start(): the owner enabled its page */
    own.fb = (struct fb_device){.width = 256, .height = 128, .pitch = 1024, .size = 1024u * 128u, .phys = GMADR_BUS,
        .mapped = M.scan, .bpp = 32, .present = true, .handle = 1, .generation = ++fixture_generation, .red_size = 8, .red_pos = 16,
        .green_size = 8, .green_pos = 8, .blue_size = 8};
    /* Round 10: the scanout entries the platform leases to the module. */
    M.lease_pages = (own.fb.pitch * own.fb.height + 4095u) / 4096u;
    owner_io = (struct intel_io){0, o_read, o_write, o_pte, o_set_pte, o_publish3, o_status, o_now, o_relax, o_valid};
    CHECK(!intel_reserve(&own.engine, &own.fb, &owner_io, (uint32_t *)(M.window + RAM_PAGES * 4096u),
                         WINDOW_BUS + RAM_PAGES * 4096u, ENTRIES, own.device));
    CHECK(!intel_engine_start(&own.engine));
    CHECK(!intel_engine_selfcheck(&own.engine, o_now(0) + INTEL_WAIT_US));
    const struct render3d_backend *backend = render3d_intel_i915_backend();
    int e = backend->prepare(own.fb.generation);
    if (e) { fprintf(stderr, "gallium e2e platform %04x: probe %d %s / %s\n", s->pci, e, own.lastklog, M.lastlog); exit(1); }
    CHECK(own.engine.active && !own.engine.handed && own.takebacks == 1);
    CHECK(backend->drm == &linuxdrm_ciuki_driver && backend->qualified(NULL, own.fb.generation));
    own.svc = calloc(1, sizeof(*own.svc));
    CHECK(own.svc);
    const struct render3d_host host = {.alloc = h_alloc, .free = h_free};
    CHECK(!backend->attach(own.svc, &host, own.fb.generation) && own.owner);
    /* fx-gpuhist round 26 (lead decision 2): no conversion hook, because no desktop of this owner has the other 16-bit
     * layout (intel_mode_valid admits only R5G6B5 at 16 bpp); the adapter then refuses such a window present. */
    {
        struct fb_device d555 = own.fb;
        d555.bpp = 16; d555.red_size = 5; d555.green_size = 5; d555.blue_size = 5; d555.red_pos = 10; d555.green_pos = 5;
        d555.pitch = 1024; d555.size = 1024u * 128u;
        CHECK(!intel_mode_valid(&d555) && !own.owner->present_window_convert && own.owner->present_window_bo);
        d555.green_size = 6; d555.red_pos = 11;
        CHECK(intel_mode_valid(&d555));                          /* 5:6:5: the layout of the Gallium i915 client */
    }
    struct ciuki_w32_render3d_args oa = {.kind = CIUKI_DRM_OPEN, .format = 32, .levels = 24, .width = 256, .height = 128};
    CHECK(!own.owner->layout(own.owner->ctx, own.svc, &oa, &own.info));
    CHECK(own.info.driver == 14u && own.info.chipset == s->pci);   /* CG_FAMILY_I915: the Gallium i915 client */
    /* fx-intelops round 5: the buffer-object reply sdk/mesa/device.c
     * bo_device_open admits (no heap, texture, AGP or aperture image). */
    CHECK(!own.info.heap_first && !own.info.heap_bytes && !own.info.texture && !own.info.texture_bytes &&
          !own.info.agp_texture && !own.info.agp_texture_bytes && !own.info.aperture_pitch);
    /* fx-intelops round 5: the Gallium i915 screen renders no Z16 (Mesa
     * 21.3.9 i915_screen.c depth_supported), so a D16 QUERY or OPEN is
     * refused; no depth and Z24 are the family's. The reply is untouched. */
    {
        struct ciuki_drm_info none = own.info, spare = {0};
        struct ciuki_w32_render3d_args d16 = oa, d0 = oa;
        d16.levels = 16; d0.levels = 0;
        CHECK(own.owner->layout(own.owner->ctx, own.svc, &d16, &spare) == -EOPNOTSUPP && !spare.version);
        d16.kind = CIUKI_DRM_QUERY;
        CHECK(own.owner->layout(own.owner->ctx, own.svc, &d16, &spare) == -EOPNOTSUPP && !spare.version);
        CHECK(!own.owner->layout(own.owner->ctx, own.svc, &d0, &spare) && !spare.depth_bits && spare.driver == 14u);
        CHECK(!memcmp(&none, &own.info, sizeof(none)));
    }
    e = backend->reserve(own.svc->device);
    if (e) { fprintf(stderr, "gallium e2e platform %04x: reserve %d %s / %s\n", s->pci, e, own.lastklog, M.lastlog); exit(1); }
    CHECK(own.engine.handed);                                   /* the 2D path is stopped while the module runs */
    e = linuxdrm_open(linuxdrm_bound(), 77, 0, &s->file);
    if (e) { fprintf(stderr, "gallium e2e platform %04x: open %d %s\n", s->pci, e, M.lastlog); exit(1); }
    s->bound = s->platform = true;
    return 0;
}

int gallium_i915_kernel_open(struct gallium_i915_kernel *k, uint32_t pci_device, unsigned flags)
{
    struct shim *s = calloc(1, sizeof(*s));
    if (!s) return -ENOMEM;
    s->pci = pci_device;
    s->flags = flags;
    k->ioctl = shim_ioctl;
    k->live_objects = shim_live;
    k->close = shim_close;
    k->ctx = s;
    k->renders = 1;
    if (!M.window) {
        model_memory_alloc();
        shim_scan = aligned_alloc(4096, SHIM_SCAN_BYTES);
        CHECK(M.window && M.scan && shim_scan);
    }
    uint16_t bridge = bridge_of(pci_device);
    if (!bridge) return 0;                                      /* not a chip the model emulates: unbound */
    bool gen3 = pci_device != 0x3582;
    model_platform_init();                                      /* once, before the counters of model_reset */
    model_reset((uint16_t)pci_device, bridge, gen3);
    if ((flags & GALLIUM_I915_KERNEL_PLATFORM) && gen3) return platform_open(s, k);
    struct i915_port_config cfg = config((uint16_t)pci_device, bridge, gen3);
    /* Round 7: the lease of production (owner decision 2026-11-25 14:35:
     * the chip's whole aperture for 3D), here every GTT entry from
     * WINDOW_FIRST to the end of the model's aperture (32 MiB) and the
     * model's RAM for the page runs. Upstream's default tiling makes every
     * gen3 texture and window colour buffer an X-tiled object whose fenced
     * binding is a power of two of at least 1 MiB, aligned to its size
     * (Linux v6.1.100 gem/i915_gem_tiling.c i915_gem_fence_size and
     * i915_gem_fence_alignment); the 2 MiB window of rounds 4-6 has no room
     * for two of them beside the ring (execbuffer -ENOSPC). */
    cfg.gtt_count = ENTRIES - WINDOW_FIRST;
    cfg.ram_pages = RAM_PAGES;
    M.win_pages = cfg.gtt_count;
    int e = i915_port_create(&IO, &cfg, &s->port);
    if (e) { fprintf(stderr, "gallium e2e: create %04x: %d (%s) %s\n", pci_device, e, M.error ? M.error : "-", M.lastlog); exit(1); }
    e = linuxdrm_open(i915_port_device(s->port), 77, 0, &s->file);
    if (e) { fprintf(stderr, "gallium e2e: open %04x: %d %s\n", pci_device, e, M.lastlog); exit(1); }
    s->bound = true;
    return 0;
}
