/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 3 (port plan P3): platform glue of the Linux v6.1.100 i915
 * port (intel2d/i915) on the intel2d owner, gen2 (830M, 845G, 852GM/855GM,
 * 865G). docs/design/f7-family-intel-gen2-gen3.md section 14.
 *
 * - Services (i915_port_io): the owner's register, GTT and configuration
 *   leases (driver.c, i915_platform.h), its clock, the kernel allocator,
 *   WBINVD and CLFLUSH, and page runs (lead decision 2): one physically
 *   contiguous, pinned, zeroed PMM run per request, below 1 GiB in the
 *   direct map with no other cache alias, charged to MM_DMA and pinned with
 *   the display generation until the port gives it back. The port holds at
 *   most ram_pages at once: the render3d resident ceiling (R3D_RAM_LIMIT,
 *   32 MiB), the budget the shared linuxdrm layer applies until a board
 *   measurement replaces it (gpu-platform-complete.md 4.4, 12.2), or the
 *   window if smaller.
 * - begin (DRM OPEN or the probe, inside the presenter 3D section): the
 *   owner's hand-over (intel_engine_handover: idle proof, ring stopped,
 *   registers and GTT restored) gives the window, the part of the aperture
 *   Linux's GEM would manage less what the firmware and this owner keep,
 *   and the HWS_PGA/HWSTAM values the port puts back.
 * - end (after the section): the take-back through the owner's activation
 *   path (fbdev_accel_probe: ring start and the 2D self-check under the
 *   presenter); a lost or faulted port keeps the owner stopped and its runs
 *   pinned (the hardware may still use them), recorded, never freed.
 * - Admission: a DRM-only render3d backend (no native features), qualified
 *   only after this boot's hardware probe passed: the self-test check (3d,
 *   display_driver.qualify_3d) hands the engine over, creates the port, runs
 *   i915_port_selftest (two COLOR_BLT batches through the verifier, read
 *   back), destroys it and takes the engine back. Without that proof every
 *   OpenGL client keeps the software provider (Windows 98 model: the DIB
 *   engine draws what the adapter does not accelerate, RSKT wrkc24_3.htm
 *   208, 214).
 * Kernel log records: "[3d] i915 begin|end|probe|declined|run". */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/desktop.h>
#include <ciuki/fbdev.h>
#include <ciuki/display_driver.h>
#include "intel2d.h"
#include "i915_platform.h"
#include "i915_drm.h"
#include "../render3d.h"
#include "../drm/drm.h"
const struct render3d_backend *render3d_intel_i915_backend(void);

#define I915_RUNS 2048u                     /* page runs held at once (objects with pages) */
#define I915_ALLOC_MAX (512u * 1024u - 16u)  /* the port's largest allocation: the window's saved PTEs */

struct run { uint32_t phys, pages; struct mm_pin pin; };
static struct {
    struct intel_i915_owner owner;
    struct intel2d_i915_view view;
    struct intel_handover handed;
    struct run *runs;
    uint32_t nruns, run_pages, retained_pages;
    bool loaded, lost, probed, qualified;
    uint32_t qualified_generation, generation;
} platform;

static bool valid(void *ctx)
{
    (void)ctx;
    return platform.loaded && !platform.lost && platform.view.engine && !platform.view.engine->quarantined &&
        intel2d_i915_live();
}
static uint32_t mmio_read(void *ctx, uint32_t offset, unsigned bytes)
{
    (void)ctx;
    if (!valid(NULL) || !intel2d_i915_mmio_ok(offset, bytes, false)) return UINT32_MAX;
    return intel2d_i915_mmio_read(offset, bytes);
}
static void mmio_write(void *ctx, uint32_t offset, uint32_t value, unsigned bytes)
{
    (void)ctx;
    if (!valid(NULL) || !intel2d_i915_mmio_ok(offset, bytes, true)) { platform.lost = true; return; }
    intel2d_i915_mmio_write(offset, value, bytes);
}
static int pci_read(void *ctx, unsigned function, unsigned where, uint32_t *value, unsigned bytes)
{
    (void)ctx;
    return intel2d_i915_config_read(function, where, value, bytes);
}
static uint32_t pte_read(void *ctx, unsigned index)
{
    (void)ctx;
    return valid(NULL) ? intel2d_i915_pte_read(index) : 0;
}
static void pte_write(void *ctx, unsigned index, uint32_t pte)
{
    (void)ctx;
    /* The port confines its writes to the window (port.c GTT gate); this is
     * the owner's own bound. */
    if (!valid(NULL) || index < platform.handed.window_first ||
        index - platform.handed.window_first >= platform.handed.window_pages) { platform.lost = true; return; }
    intel2d_i915_pte_write(index, pte);
}
static void do_wbinvd(void *ctx) { (void)ctx; wbinvd(); }
static void do_clflush(void *ctx, void *address, unsigned long bytes) { (void)ctx; intel2d_i915_clflush(address, bytes); }
static uint64_t now_ns(void *ctx) { (void)ctx; return intel2d_i915_now_us() * 1000u; }
static void relax(void *ctx) { (void)ctx; __asm__ volatile("pause" ::: "memory"); }
static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > I915_ALLOC_MAX) return NULL;
    uint32_t *p = desktop_buffer_alloc((uint32_t)bytes + 16, MM_IO_REQUEST);
    if (p) { *p = (uint32_t)bytes + 16; return p + 4; }
    return NULL;
}
static void deallocate(void *ctx, void *pointer)
{
    (void)ctx;
    if (pointer) { uint32_t *p = (uint32_t *)pointer - 4; desktop_buffer_free(p, *p, MM_IO_REQUEST); }
}
static void log_line(void *ctx, const char *line)
{
    (void)ctx;
    if (line && line[0] == '[') klog("[3d] i915 %s", line);
}

/* ---- page runs (decision 2) ------------------------------------------------ */
static void *run_alloc(void *ctx, uint32_t pages, uint32_t *bus)
{
    (void)ctx;
    if (!pages || !platform.runs || platform.nruns >= I915_RUNS || !mm_pin || !mm_unpin || pages > 0x40000u) return NULL;
    uint32_t bytes = pages * PAGE_SIZE, p = pmm_alloc_contig(pages);
    if (!p) return NULL;
    if ((uint64_t)p + bytes > 0x40000000ull || !vmm_cache_alias_ok(p, bytes, 0)) {
        for (uint32_t i = 0; i < pages; i++) pmm_free(p + i * PAGE_SIZE);
        return NULL;
    }
    mm_claim(p, pages, MM_DMA);
    struct run *r = &platform.runs[platform.nruns];
    r->pin = (struct mm_pin){.generation = platform.generation, .first_pfn = p / PAGE_SIZE, .pages = pages,
        .address_mask = UINT32_MAX, .alignment = PAGE_SIZE, .direction = MM_PIN_BIDIRECTIONAL};
    if (mm_pin(&r->pin)) {
        for (uint32_t i = 0; i < pages; i++) mm_free(p + i * PAGE_SIZE, MM_DMA);
        return NULL;
    }
    r->phys = p; r->pages = pages;
    platform.nruns++; platform.run_pages += pages;
    memset(P2V(p), 0, bytes);
    *bus = p;
    return P2V(p);
}
static void run_free(void *ctx, void *cpu, uint32_t bus, uint32_t pages)
{
    (void)ctx;
    for (uint32_t i = 0; i < platform.nruns; i++) {
        struct run *r = &platform.runs[i];
        if (r->phys != bus || r->pages != pages || cpu != P2V(bus)) continue;
        if (mm_unpin(&r->pin, platform.generation)) { platform.lost = true; return; }   /* stays claimed */
        for (uint32_t k = 0; k < pages; k++) mm_free(bus + k * PAGE_SIZE, MM_DMA);
        platform.run_pages -= pages;
        platform.runs[i] = platform.runs[--platform.nruns];
        return;
    }
    platform.lost = true;                          /* not a run of this platform */
}
static const struct i915_port_io io = {.mmio_read = mmio_read, .mmio_write = mmio_write, .pci_read = pci_read,
    .pte_read = pte_read, .pte_write = pte_write, .wbinvd = do_wbinvd, .clflush = do_clflush, .now_ns = now_ns,
    .relax = relax, .alloc = allocate, .free = deallocate, .log = log_line, .valid = valid,
    .run_alloc = run_alloc, .run_free = run_free};

/* ---- the owner: hand-over and take-back ------------------------------------ */
static int begin(void *ctx, struct i915_port_config *cfg, struct intel_i915_scanout *scan)
{
    (void)ctx;
    if (platform.loaded || platform.lost) return -EBUSY;
    platform.generation = platform.owner.generation;   /* the runs' pins follow the display generation */
    int e = intel2d_i915_view(&platform.view);
    if (e) return e;
    if (!platform.runs) {
        platform.runs = allocate(NULL, I915_RUNS * sizeof(struct run));
        if (!platform.runs) return -ENOMEM;
    }
    platform.nruns = 0; platform.run_pages = 0;
    e = intel2d_i915_handover(&platform.handed);
    if (e) {
        klog("[3d] i915 begin pci=8086:%04x result=%d", platform.view.device, e);
        return e;
    }
    platform.loaded = true;
    uint32_t budget = R3D_RAM_LIMIT / PAGE_SIZE;
    *cfg = (struct i915_port_config){.pci_device = platform.view.device, .bridge_device = platform.view.bridge_device,
        .subsystem_vendor = platform.view.subsystem_vendor, .subsystem_device = platform.view.subsystem_device,
        .revision = platform.view.revision, .mmio_bus = platform.view.mmio_bus,
        .aperture_bus = platform.view.aperture_bus, .aperture_bytes = platform.view.aperture_bytes, .gtt_bus = 0,
        .gtt_first = platform.handed.window_first, .gtt_count = platform.handed.window_pages,
        .ram_pages = platform.handed.window_pages < budget ? platform.handed.window_pages : budget,
        .hws_pga = platform.handed.hws, .hwstam = platform.handed.hwstam};
    *scan = (struct intel_i915_scanout){.cpu = platform.view.fb.mapped, .pitch = platform.view.fb.pitch,
        .width = platform.view.fb.width, .height = platform.view.fb.height, .cpp = platform.view.fb.bpp / 8u};
    klog("[3d] i915 begin pci=8086:%04x result=0 window_first=%u window_pages=%u ram_pages=%u",
         platform.view.device, cfg->gtt_first, cfg->gtt_count, cfg->ram_pages);
    return 0;
}
static int end(void *ctx, int lost)
{
    (void)ctx;
    if (!platform.loaded) return 0;
    int e = lost || platform.lost ? -EIO : 0;
    if (!e && platform.nruns) e = -EIO;            /* a clean destroy gave every run back */
    if (!e) e = intel2d_i915_takeback();
    else {
        /* The hardware may still use the runs: they stay claimed and pinned. */
        platform.retained_pages += platform.run_pages;
        intel2d_i915_quarantine("i915_port_lost");
    }
    klog("[3d] i915 end result=%d lost=%d retained_runs=%u retained_pages=%u", e, lost || platform.lost,
         e ? platform.nruns : 0u, platform.retained_pages);
    if (e) { platform.lost = true; platform.runs = NULL; }   /* the table is the record of the retained runs */
    platform.loaded = false;
    return e;
}
/* As nv2d's mesalock: the hand-over, every port operation that reaches the
 * engine and the probe run inside one presenter 3D section; end's take-back
 * takes the presenter itself, after the section. */
static int section_enter(void *ctx)
{
    (void)ctx;
    if (platform.lost) return -EACCES;
    return fbdev_render3d_enter(platform.owner.generation);
}
static void section_leave(void *ctx) { (void)ctx; fbdev_render3d_leave(); }

/* ---- DRM-only backend ------------------------------------------------------ */
static bool qualified(void *device, uint32_t generation)
{
    (void)device;
    return platform.qualified && !platform.lost && platform.qualified_generation == generation;
}
static void quarantine(void *device)
{
    (void)device;
    platform.lost = true;
    platform.owner.ready = 0;
}
static int attach(struct render3d_service *s, const struct render3d_host *host, uint32_t generation)
{
    if (!platform.qualified || platform.lost || platform.qualified_generation != generation) {
        klog("[3d] i915 declined reason=%s", platform.lost ? "lost" : platform.probed ? "probe_failed" :
             "hardware_probe_required");
        return -ENODEV;
    }
    platform.owner.generation = generation;
    platform.owner.ready = 1;
    /* No VRAM heap: GEM objects live in page runs, bound in the window. */
    render3d_init(s, host, generation, render3d_intel_i915_backend(), &platform.owner, (struct render3d_extent){0, 0});
    return 0;
}
static const struct render3d_backend backend = {.drm = &intel_i915_drm_driver, .features = 0, .qualified = qualified,
                                                .quarantine = quarantine, .attach = attach};
const struct render3d_backend *render3d_intel_i915_backend(void) { return &backend; }

/* ---- hardware probe (self-test check 3d) ----------------------------------- */
int intel_i915_probe(uint32_t generation)
{
    platform.generation = generation;
    platform.owner = (struct intel_i915_owner){.io = &io, .generation = generation, .ready = 1, .begin = begin,
        .end = end, .enter = section_enter, .leave = section_leave};
    int e = section_enter(NULL);
    if (e) {
        klog("[3d] i915 probe refused=%d", e);
        return e;
    }
    struct i915_port_config cfg;
    struct intel_i915_scanout scan;
    e = begin(NULL, &cfg, &scan);
    bool loaded = !e;
    int lost = 0;
    if (!e) {
        platform.owner.pci_device = platform.view.device;
        struct i915_port *port = NULL;
        e = i915_port_create(&io, &cfg, &port);
        if (!e) {
            e = i915_port_selftest(port, 0, 0x00c0ffeeu);
            struct i915_port_stats st;
            i915_port_stats(port, &st);
            klog("[3d] i915 probe platform=%s ver=%u window=%u ram=%u runs_peak_pages=%u batches=%u refused=%u "
                 "selftest=%d", st.platform ? st.platform : "-", st.graphics_ver, st.window_pages, st.ram_pages,
                 st.pages_peak, st.verified_batches, st.refused_batches, e);
            int d = i915_port_destroy(port);
            if (d == -ENODEV) { (void)i915_port_abandon(port); lost = 1; }
            else if (d) lost = 1;
            if (!e) e = d;
        }
    }
    section_leave(NULL);
    if (loaded) {
        int r = end(NULL, lost);
        if (!e) e = r;
    }
    platform.probed = true;
    platform.qualified = !e;
    platform.qualified_generation = generation;
    klog("[3d] i915 probe result=%d qualified=%d", e, platform.qualified);
    return e;
}
