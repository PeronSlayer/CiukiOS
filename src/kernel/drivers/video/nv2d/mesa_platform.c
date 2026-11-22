/* SPDX-License-Identifier: GPL-2.0-only
 * fx-mesanv stage 2: platform glue of the Linux v3.3 nouveau DRM port on the
 * existing nv2d owner (NV04-NV2x only).
 *
 * - Services (nv_mesa_io): BAR0 through the owner's bounded MMIO accessors,
 *   its clock and delay, the kernel allocator, pinned DMA pages from one
 *   contiguous reservation of ram_budget bytes made at begin (the port's
 *   contract, nv_mesa.h), PCI bus mastering (Linux pci_set_master) only
 *   while the port is loaded.
 * - Hand-off: begin stops the 2D owner through its own stop path (idle,
 *   cursor hidden, inactive: the desktop draws in software meanwhile) before
 *   nouveau_load reprograms PFIFO, PGRAPH and instance memory; end runs the
 *   owner's setup and DM9 comparison again after nouveau_unload.
 * - Admission: a DRM-only render3d backend (no native features), qualified
 *   only after the hardware probe of this boot passed: the self-test check
 *   display.nouveau_port loads the port, runs a DRI2 swap through the 2D
 *   engine on the hidden heap, unloads it and gives the engines back. Without
 *   that proof every OpenGL client keeps the software provider (f7-26).
 * Kernel log records: "[3d] nouveau-mesa begin|end|probe|declined". */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/desktop.h>
#include <ciuki/fbdev.h>
#include <ciuki/display_driver.h>
#include "nv2d.h"
#include "mesa_owner.h"
#include "../render3d.h"
#include "../drm/drm.h"
const struct render3d_backend *render3d_nouveau_backend(void);

/* adapter.c: this owner's state for the port. */
struct nv2d_mesa_view { struct nv2d *engine; struct fb_device fb; uint32_t bar0, bar1, bar1_bytes, vram_bytes; uint16_t device; };
int nv2d_mesa_view(struct nv2d_mesa_view *);
int nv2d_mesa_stop(void);
int nv2d_mesa_restart(void);
void nv2d_mesa_unlend(void);
volatile uint8_t *nv2d_mesa_heap(uint32_t first, uint32_t bytes);

#define NV_MESA_RAM_BUDGET (8u * 1024u * 1024u)
#define NV_MESA_COOKIE_BYTES (16u * 1024u * 1024u)

static struct {
    struct nv_mesa_owner owner;
    struct nv2d_mesa_view view;
    volatile uint8_t *heap;
    uint32_t heap_first, heap_bytes;
    void *cookie;
    uint32_t pages_phys, pages_count;
    uint8_t *page_used;
    struct mm_pin pin;
    bool loaded, master, lost, probed, qualified;
    uint32_t qualified_generation;
} platform;

static bool valid(void)
{
    return platform.view.engine && !platform.view.engine->quarantined && !platform.lost &&
        platform.view.engine->io.valid && platform.view.engine->io.valid(platform.view.engine->io.ctx);
}
static uint32_t read32(void *ctx, uint32_t reg)
{
    (void)ctx;
    if (!valid() || reg >= NV2D_MMIO_BYTES || (reg & 3u)) return UINT32_MAX;
    return platform.view.engine->io.read(platform.view.engine->io.ctx, reg);
}
static void write32(void *ctx, uint32_t reg, uint32_t value)
{
    (void)ctx;
    if (!valid() || reg >= NV2D_MMIO_BYTES || (reg & 3u)) { platform.lost = true; return; }
    platform.view.engine->io.write(platform.view.engine->io.ctx, reg, value);
}
static uint8_t read8(void *ctx, uint32_t reg)
{
    (void)ctx;
    if (!valid() || reg >= NV2D_MMIO_BYTES) return 0xff;
    return platform.view.engine->io.read8(platform.view.engine->io.ctx, reg);
}
static void write8(void *ctx, uint32_t reg, uint8_t value)
{
    (void)ctx;
    if (!valid() || reg >= NV2D_MMIO_BYTES) { platform.lost = true; return; }
    platform.view.engine->io.write8(platform.view.engine->io.ctx, reg, value);
}
static uint64_t now_ns(void *ctx)
{
    (void)ctx;
    return platform.view.engine ? platform.view.engine->io.now(platform.view.engine->io.ctx) * 1000u : 0;
}
static void delay_us(void *ctx, unsigned us)
{
    (void)ctx;
    if (platform.view.engine) platform.view.engine->io.delay(platform.view.engine->io.ctx, us);
}
static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > 512u * 1024u - 16) return NULL;
    uint32_t *p = desktop_buffer_alloc((uint32_t)bytes + 16, MM_IO_REQUEST);
    if (p) { *p = (uint32_t)bytes + 16; return p + 4; }
    return NULL;
}
static void deallocate(void *ctx, void *pointer)
{
    (void)ctx;
    if (pointer) { uint32_t *p = (uint32_t *)pointer - 4; desktop_buffer_free(p, *p, MM_IO_REQUEST); }
}
/* One page of the contiguous, pinned reservation (below 1 GiB). */
static void *dma_page(void *ctx, uint32_t *bus)
{
    (void)ctx;
    for (uint32_t i = 0; i < platform.pages_count; i++) if (!platform.page_used[i]) {
        platform.page_used[i] = 1;
        *bus = platform.pages_phys + i * PAGE_SIZE;
        return P2V(*bus);
    }
    return NULL;
}
static void dma_page_free(void *ctx, void *pointer, uint32_t bus)
{
    (void)ctx;
    uint32_t i = (bus - platform.pages_phys) / PAGE_SIZE;
    if (bus < platform.pages_phys || i >= platform.pages_count || !platform.page_used[i] || pointer != P2V(bus)) {
        platform.lost = true;
        return;
    }
    platform.page_used[i] = 0;
}
/* Linux pci_set_master: the NV04 push-buffer fetch over PCI and every GART
 * object are bus-master cycles. */
static int bus_master(void *ctx, int enabled)
{
    (void)ctx;
    const struct pci_func *p = display_driver_owner();
    if (!p) return -ENODEV;
    uint32_t f = irq_save();
    outl(0xcf8, 0x80000004u | (uint32_t)p->bus << 16 | (uint32_t)p->dev << 11 | (uint32_t)p->fn << 8);
    uint16_t old = cpu_inw(0xcfc), next = enabled ? (old | 4u) : (old & ~4u);
    int e = old == 0xffffu || !(old & 2u) ? -EIO : 0;
    if (!e) { cpu_outw(0xcfc, next); if (cpu_inw(0xcfc) != next) e = -EIO; }
    irq_restore(f);
    platform.master = enabled && !e;
    return e;
}
static void log_line(void *ctx, const char *line)
{
    (void)ctx;
    if (line && line[0] == '<' && line[1] <= '4') klog("[3d] nouveau-mesa linux %s", line + 3);
}
static const struct nv_mesa_io io = {.alloc = allocate, .free = deallocate, .read = read32, .write = write32,
    .read8 = read8, .write8 = write8, .now_ns = now_ns, .delay_us = delay_us, .dma_alloc = dma_page,
    .dma_free = dma_page_free, .bus_master = bus_master, .log = log_line};

static void release_pages(void)
{
    if (platform.pages_count) {
        if (mm_unpin && mm_unpin(&platform.pin, platform.owner.generation)) { platform.lost = true; return; }
        for (uint32_t i = 0; i < platform.pages_count; i++) mm_free(platform.pages_phys + i * PAGE_SIZE, MM_DMA);
    }
    if (platform.page_used) deallocate(NULL, platform.page_used);
    platform.page_used = NULL;
    platform.pages_count = 0;
}

static int reserve_pages(void)
{
    uint32_t pages = NV_MESA_RAM_BUDGET / PAGE_SIZE;
    if (!mm_pin || !mm_unpin) return -EOPNOTSUPP;
    platform.page_used = allocate(NULL, pages);
    if (!platform.page_used) return -ENOMEM;
    memset(platform.page_used, 0, pages);
    uint32_t p = pmm_alloc_contig(pages);
    if (!p) { release_pages(); return -ENOMEM; }
    if ((uint64_t)p + NV_MESA_RAM_BUDGET > 0x40000000ull || !vmm_cache_alias_ok(p, NV_MESA_RAM_BUDGET, 0)) {
        for (uint32_t i = 0; i < pages; i++) pmm_free(p + i * PAGE_SIZE);
        release_pages();
        return -ENOMEM;
    }
    mm_claim(p, pages, MM_DMA);
    platform.pin = (struct mm_pin){.generation = platform.owner.generation, .first_pfn = p / PAGE_SIZE, .pages = pages,
        .address_mask = UINT32_MAX, .alignment = PAGE_SIZE, .direction = MM_PIN_BIDIRECTIONAL};
    if (mm_pin(&platform.pin)) { mm_release(p, pages, MM_DMA); release_pages(); return -ENOMEM; }
    platform.pages_phys = p;
    platform.pages_count = pages;
    return 0;
}

/* The heap: VRAM from the first 1 MiB boundary after the scanout to below
 * the 512 KiB of instance memory nouveau keeps at the top (nv04_instmem.c),
 * which also holds the owner's 128 KiB tail. */
static int layout(struct nv_mesa_config *c)
{
    uint32_t first = (platform.view.fb.size + 0xfffffu) & ~0xfffffu;
    uint32_t end = platform.view.vram_bytes - (1u << 20);
    if (end <= first || end - first < (4u << 20)) return -ENOSPC;
    if (!platform.heap) {
        platform.heap = nv2d_mesa_heap(first, end - first);
        if (!platform.heap) return -EBUSY;
        platform.heap_first = first;
        platform.heap_bytes = end - first;
    }
    if (!platform.cookie) platform.cookie = vmm_reserve_mmio(NV_MESA_COOKIE_BYTES);
    if (!platform.cookie) return -ENOMEM;
    c->bar0 = platform.view.bar0;
    c->bar1 = platform.view.bar1;
    c->bar1_bytes = platform.view.bar1_bytes;
    c->vram_bytes = platform.view.vram_bytes;
    c->irq = display_driver_owner() ? display_driver_owner()->irq_line : 0;
    if (!c->irq) c->irq = 0xff; /* drm_irq_install needs a line number; none is requested */
    c->mmio_cookie = (uintptr_t)platform.cookie;
    c->heap = platform.heap;
    c->heap_first = platform.heap_first;
    c->heap_bytes = platform.heap_bytes;
    c->ram_budget = NV_MESA_RAM_BUDGET;
    c->scanout_offset = 0;
    c->scanout_pitch = platform.view.fb.pitch;
    return 0;
}

static int begin(void *ctx, struct nv_mesa_config *c)
{
    (void)ctx;
    if (platform.loaded || platform.lost) return -EBUSY;
    int e = nv2d_mesa_view(&platform.view);
    if (!e && (platform.view.device < 0x0020 || nv2d_architecture(platform.view.device) >= 0x30)) e = -EOPNOTSUPP;
    if (!e) e = layout(c);
    if (!e) e = reserve_pages();
    if (!e) {
        e = nv2d_mesa_stop();
        if (e) release_pages();
    }
    platform.loaded = !e;
    klog("[3d] nouveau-mesa begin pci=10de:%04x result=%d heap_first=%u heap_bytes=%u ram=%u",
         platform.view.device, e, platform.heap_first, platform.heap_bytes, NV_MESA_RAM_BUDGET);
    return e;
}

static int end(void *ctx, int lost)
{
    (void)ctx;
    if (!platform.loaded) return 0;
    if (platform.master) (void)bus_master(NULL, 0);
    int e = lost || platform.lost ? -EIO : 0;
    if (!e) release_pages();
    if (!e && !platform.lost) e = nv2d_mesa_restart();
    else nv2d_mesa_unlend();
    platform.loaded = false;
    klog("[3d] nouveau-mesa end result=%d lost=%d", e, lost || platform.lost);
    if (e) platform.lost = true;
    return e;
}

/* mesalock (docs/validation/mesalock.md): while the port is loaded nouveau
 * owns PFIFO, PGRAPH and instance memory, and the stopped 2D owner (lent,
 * nv2d.h) refuses its own stop. The hand-off (begin: the owner's stop path),
 * nouveau_load, every ioctl, the DRI2 present, the poll and nouveau_unload
 * still run beside the desktop's cursor, LeaveVT and the DOS mode provider,
 * all of which run under the fbdev presenter, and a Mesa DRM operation runs
 * under the render3d service reservation (the display worker's poll, or
 * since fx-q3cpu round 4 a CONTROL in the calling thread) without it
 * (display_present_drm_control releases lease_lock before dispatching). So the dispatcher client (mesa_owner.c)
 * and the hardware probe run each of them inside one presenter 3D section
 * (fbdev_render3d_enter), as the Savage owner brackets its BCI. end's
 * take-back (nv2d_mesa_restart: fbdev_accel_probe takes the presenter
 * itself) runs after the section. A refused section touched nothing. */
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
        klog("[3d] nouveau-mesa declined reason=%s", platform.lost ? "lost" : platform.probed ? "probe_failed" :
             "hardware_probe_required");
        return -ENODEV;
    }
    platform.owner.generation = generation;
    platform.owner.ready = 1;
    render3d_init(s, host, generation, render3d_nouveau_backend(), &platform.owner,
                  (struct render3d_extent){platform.heap_first, platform.heap_bytes});
    return 0;
}
static const struct render3d_backend backend = {.drm = &nv_mesa_drm_driver, .features = 0, .qualified = qualified,
                                                .quarantine = quarantine, .attach = attach};
const struct render3d_backend *render3d_nouveau_backend(void) { return &backend; }

/* ---- hardware probe (self-test check display.nouveau_port) ------------------- */
int nv2d_mesa_probe(uint32_t generation)
{
    struct nv_mesa_config c = {.width = 64, .height = 64, .cpp = 4, .zcpp = 4};
    platform.owner = (struct nv_mesa_owner){.io = &io, .generation = generation, .ready = 1, .begin = begin, .end = end,
        .enter = section_enter, .leave = section_leave};
    /* The hand-off, load, swap and unload in one section; end after it. */
    int e = section_enter(NULL);
    if (e) {
        klog("[3d] nouveau-mesa probe refused=%d", e);
        return e;
    }
    e = begin(NULL, &c);
    bool loaded = !e;
    if (!e && c.cpp * 8u != platform.view.fb.bpp) e = -EOPNOTSUPP;
    struct nv_mesa *nv = NULL;
    if (!e) {
        platform.owner.pci_device = platform.view.device;
        c.pci_device = platform.view.device;
        e = nv_mesa_create(&io, &c, &nv);
        if (!e) {
            struct nv_mesa_stats st;
            e = nv_mesa_swap(nv);
            nv_mesa_get_stats(nv, &st);
            klog("[3d] nouveau-mesa probe load chipset=%02x vram=%u fb=%u gart=%u swap=%d interrupts=%u",
                 st.chipset, st.vram_bytes, st.fb_available, st.gart_bytes, e, (unsigned)st.interrupts);
            int d = nv_mesa_destroy(nv);
            if (!e) e = d;
        }
    }
    section_leave(NULL);
    if (loaded) {
        int r = end(NULL, e == -EIO);
        if (!e) e = r;
    }
    platform.probed = true;
    platform.qualified = !e;
    platform.qualified_generation = generation;
    klog("[3d] nouveau-mesa probe result=%d qualified=%d", e, platform.qualified);
    return e;
}
