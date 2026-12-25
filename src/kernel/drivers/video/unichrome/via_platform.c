/* SPDX-License-Identifier: MIT
 * The one display owner's Linux VIA services. All register programming is
 * in the pinned VIA module or OpenChrome master. No independent GPU probe. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/agp.h>
#include <ciuki/system_settings.h>
#include <ciuki/task.h>
#include "via_platform.h"
#include "via_drm/master.h"
#include "../drm/dri1_irq_kernel.h"
#include "../drm/shared_map.h"
#include "../xddx/include/xddx_services.h"

struct block {
    uint32_t phys, pages;
    struct mm_pin pin;
    struct block *next;
    size_t bytes;
    bool ddx;
};
static struct {
    struct uc_engine *engine;
    const struct pci_func *pci;
    volatile uint8_t *mmio;
    uint32_t vram_bytes;
    struct uc_via_master *master;
    struct uc_via_master_transport *transport;
    struct dri1_device irq;
    bool irq_claimed;
    struct block *blocks;
    void *ring_window, *heap_window;
    uint32_t ring_bytes, agp_base;
    bool agp_up;
    gen_t generation;
} kp;
extern bool fbdev_stop_task(void) __attribute__((weak));
/* Only the presenter's stop, after its own sync, may retire a quarantined
 * engine, including the original LeaveVT's temporary DMA snapshot. */
static bool stop_idle(void)
{ return fbdev_stop_task && fbdev_stop_task() && kp.engine && kp.engine->cpu_safe; }
#if __STDC_HOSTED__
extern void *uc_via_test_p2v(uint32_t);
#define VIA_P2V(p) uc_via_test_p2v(p)
#else
#define VIA_P2V(p) P2V(p)
#endif
static bool valid(void)
{
    return kp.engine && kp.engine->fb && kp.mmio && kp.generation && kp.engine->io.valid &&
        kp.engine->generation == kp.generation &&
        kp.engine->fb->generation == kp.generation &&
        kp.engine->io.valid(kp.engine->io.ctx);
}
static uint32_t read32(void *ctx, uint32_t reg)
{
    (void)ctx;
    return valid() && reg <= UC_MMIO_BYTES - 4 ? kp.engine->io.read(kp.engine->io.ctx, reg) : UINT32_MAX;
}
static void write32(void *ctx, uint32_t reg, uint32_t value)
{ (void)ctx; if (valid() && reg <= UC_MMIO_BYTES - 4) kp.engine->io.write(kp.engine->io.ctx, reg, value); }
static uint8_t read8(void *ctx, uint32_t reg)
{
    (void)ctx;
    return valid() && reg < UC_MMIO_BYTES ? kp.mmio[reg] : 255;
}
static void write8(void *ctx, uint32_t reg, uint8_t value)
{ (void)ctx; if (valid() && reg < UC_MMIO_BYTES) kp.mmio[reg] = value; }
static void *allocate(void *ctx, size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > (32u << 20) || !mm_pin || !mm_unpin) return NULL;
    uint32_t pages = (bytes + PAGE_SIZE - 1) / PAGE_SIZE + 1;
    uint32_t phys = pmm_alloc_contig(pages);
    if (!phys) return NULL;
    if ((uint64_t)phys+(uint64_t)pages*PAGE_SIZE>0x40000000u) {
        for(uint32_t i=0;i<pages;i++) pmm_free(phys+i*PAGE_SIZE);
        return NULL;
    }
    mm_claim(phys,pages,MM_DMA);
    struct block *b = VIA_P2V(phys);
    memset(b, 0, pages * PAGE_SIZE);
    b->phys = phys; b->pages = pages; b->bytes = bytes;
    b->pin = (struct mm_pin){ .generation = kp.engine->generation, .first_pfn = phys / PAGE_SIZE, .pages = pages, .address_mask = UINT32_MAX,
                             .alignment = PAGE_SIZE, .direction = MM_PIN_BIDIRECTIONAL };
    if (mm_pin(&b->pin)) {
        mm_release(phys,pages,MM_DMA);
        for (uint32_t i = 0; i < pages; i++) pmm_free(phys + i * PAGE_SIZE);
        return NULL;
    }
    b->next = kp.blocks; kp.blocks = b;
    return (uint8_t *)b + PAGE_SIZE;
}
static int release_block(void *ptr, bool ddx)
{
    if (!ptr) return 0;
    struct block **at = &kp.blocks;
    while (*at && (uint8_t *)*at + PAGE_SIZE != ptr) at = &(*at)->next;
    if (!*at) return -EINVAL;
    struct block *b = *at;
    if (b->ddx != ddx) return -EINVAL;
    uint32_t phys = b->phys, pages = b->pages;
    int err = mm_unpin(&b->pin, b->pin.generation);
    if (err) return err;
    *at = b->next;
    mm_release(phys,pages,MM_DMA);
    for (uint32_t i = 0; i < pages; i++) pmm_free(phys + i * PAGE_SIZE);
    return 0;
}
static void deallocate(void *ctx, void *ptr)
{
    (void)ctx;
    int err = release_block(ptr, false);
    if (err == -EINVAL) klog("[via-drm] unknown allocation retained");
    else if (err) klog("[via-drm] refused unpin retained");
}

/* A DDX snapshot borrows the same pinned-run resolver as the real master,
 * never a guessed physical address for an ordinary kpages allocation. */
void *uc_via_kernel_dma_alloc(struct uc_engine *e, gen_t generation, size_t bytes)
{
    if (e != kp.engine || generation != kp.generation || !valid() ||
        !kp.master || !e->drm || (e->quarantined && !e->recovering && !stop_idle())) return NULL;
    struct uc_via_stats stats;
    uc_via_stats_get(e->drm, &stats);
    if (stats.lost && !stats.recovering) return NULL;
    void *p = allocate(NULL, bytes);
    if (p) kp.blocks->ddx = true;
    return p;
}
int uc_via_kernel_dma_free(struct uc_engine *e, gen_t generation, void *ptr, size_t bytes)
{
    if (e != kp.engine || generation != kp.generation || !valid()) return -ESTALE;
    struct block *b = kp.blocks;
    while (b && (uint8_t *)b + PAGE_SIZE != ptr) b = b->next;
    if (!b || !b->ddx || b->bytes != bytes) return -EINVAL;
    if (!kp.master || !e->drm) return -ENODEV;
    struct uc_via_stats stats;
    uc_via_stats_get(e->drm, &stats);
    if ((stats.lost && !stats.recovering) || (e->quarantined && !e->recovering && !stop_idle())) return -EIO;
    if (stats.pinned_pages || stats.staging_buffers) return -EBUSY;
    return release_block(ptr, true);
}
static void *page_alloc(void *ctx) { return allocate(ctx, PAGE_SIZE); }
static uint32_t bus(void *ctx, const void *ptr)
{
    (void)ctx; uintptr_t p = (uintptr_t)ptr;
    for (struct block *b = kp.blocks; b; b = b->next) {
        uintptr_t start = (uintptr_t)b + PAGE_SIZE;
        if (p >= start && p - start < (b->pages - 1) * PAGE_SIZE) return b->phys + (p - (uintptr_t)b);
    }
    return 0;
}
/* Every owned run is pinned from allocation until free, including descriptor
 * pages. GUP's per-call refs in services.c never outlive the allocation. */
static int pin(void *ctx, const void *p) { return bus(ctx, p) ? 0 : -EFAULT; }
static void unpin(void *ctx, const void *p) { (void)ctx; (void)p; }
static void *map_ring(void *ctx, uint32_t address, uint32_t bytes)
{
    (void)ctx;
    if (!valid() || !kp.agp_up) return NULL;
    void **window;
    if(address==kp.agp_base && bytes==30u*1024*1024) window=&kp.heap_window;
    else if(address==kp.agp_base+30u*1024*1024 && bytes==2u*1024*1024) window=&kp.ring_window;
    else return NULL;
    if(*window) return NULL;
    *window=vmm_reserve_mmio(bytes);
    if(!*window) return NULL;
    void *p=vmm_replace_mmio(*window,bytes,address,bytes);
    if(!p) { vmm_release_mmio(*window,bytes);*window=NULL;return NULL; }
    if(window==&kp.ring_window) kp.ring_bytes=bytes;
    return p;
}
static void unmap_ring(void *ctx, void *ptr, uint32_t bytes)
{
    (void)ctx;
    if(ptr==kp.ring_window && bytes==kp.ring_bytes) {
        vmm_release_mmio(ptr,bytes);kp.ring_window=NULL;kp.ring_bytes=0;
    } else if(ptr==kp.heap_window && bytes==30u*1024*1024) {
        vmm_release_mmio(ptr,bytes);kp.heap_window=NULL;
    }
}
static uint64_t now(void *ctx) { (void)ctx; return kp.engine->io.now(kp.engine->io.ctx); }
static void sleep_us(void *ctx, uint32_t us)
{ (void)ctx; task_sleep_ms((us + 999u) / 1000u); }
/* fx-chromerec Part 7 (review r4 finding 2): sync.c thread_context's rule
 * for a blocking operation (interrupts on, a running task). The panic path
 * runs with interrupts off (panic's irq_save). Module code reads the task
 * through task_current (fx-kmod K2); EFLAGS.IF is read on the i686 kernel. */
static bool may_sleep(void *ctx)
{
    (void)ctx;
    const struct task *t = task_current();
#if defined(__i386__)
    if (!(read_eflags() & 0x200u)) return false;
#endif
    return t && t->state == T_RUNNING;
}
static unsigned long save_irq(void *ctx)
{ (void)ctx; return dri1_kernel_platform.lock(dri1_kernel_platform.ctx); }
static void restore_irq(void *ctx, unsigned long flags)
{ (void)ctx; dri1_kernel_platform.unlock(dri1_kernel_platform.ctx, flags); }
static bool dispatch(void *ctx) { return uc_via_irq_handler(ctx) != 0; }
/* VIA owns its cooked vblank counter. The shared core is used here only
 * for the physical line and callback lifetime; its own counter is unused. */
static int unused_vblank_enable(void *ctx,unsigned pipe) { (void)ctx;(void)pipe;return 0; }
static void unused_vblank_disable(void *ctx,unsigned pipe) { (void)ctx;(void)pipe; }
static int request_irq(void *ctx, struct uc_via_device *device, int irq)
{
    (void)ctx;
    int line = dri1_kernel_claim(DRI1_DISPLAY_SLOT, kp.pci, "unichrome-drm");
    if (line < 0) {
        if(line!=-ENODEV) klog("[via-drm] IRQ route/claim fault error=%d; polling",line);
        return -ENODEV;
    }
    kp.irq_claimed = true;
    if (line != irq) {
        klog("[via-drm] IRQ route mismatch requested=%d routed=%d; polling",irq,line);
        return -EINVAL;
    }
    const struct dri1_driver driver = { .ctx = device, .name = "via", .irq_handler = dispatch,
        .enable_vblank = unused_vblank_enable, .disable_vblank = unused_vblank_disable };
    int e = dri1_init(&kp.irq, &driver, &dri1_kernel_platform, DRI1_DISPLAY_SLOT, 1);
    if (!e) e = dri1_kernel_bind(DRI1_DISPLAY_SLOT, &kp.irq);
    if (!e) e = dri1_irq_install(&kp.irq, irq);
    if(e) {
        klog("[via-drm] IRQ install fault error=%d; polling",e);
        /* No new interrupt enters VIA after a failed attach. A refused
         * detach/claim release is retained until the owner's stop. */
        if(!dri1_kernel_release(DRI1_DISPLAY_SLOT)) {
            (void)dri1_kernel_bind(DRI1_DISPLAY_SLOT,NULL);kp.irq_claimed=false;
        }
        return -ENODEV;
    }
    return 0;
}
static void free_irq(void *ctx, int irq)
{
    (void)ctx; (void)irq;
    /* Even a refused detach masks further calls into the VIA module. The
     * platform object stays alive until release below succeeds. */
    (void)dri1_irq_uninstall(&kp.irq);
}
static int irq_detached(void *ctx)
{
    (void)ctx;
    /* A refused chain removal stays masked and retained. Retry only its
     * existing detach transaction, before lending the device to firmware. */
    if (kp.irq.irq_enabled) return -EBUSY;
    int e=kp.irq.irq ? dri1_irq_detach(&kp.irq) : 0;
    if (!e && kp.irq_claimed) {
        e=dri1_kernel_release(DRI1_DISPLAY_SLOT);
        if (!e) {
            (void)dri1_kernel_bind(DRI1_DISPLAY_SLOT,NULL);
            kp.irq_claimed=false;
        }
    }
    return e;
}
static struct ciuki_agp_pci pci_requester(void)
{
    const struct pci_func *p = kp.pci;
    struct ciuki_agp_pci r = { .bus = p->bus, .dev = p->dev, .fn = p->fn, .header_type = p->header_type,
        .vendor = p->vendor, .device = p->device, .sub_vendor = p->sub_vendor, .sub_device = p->sub_device,
        .class_code = p->class_code, .subclass = p->subclass, .prog_if = p->prog_if, .revision = p->revision };
    memcpy(r.bar, p->bar, sizeof(r.bar)); return r;
}
static int set_master(void *ctx)
{
    (void)ctx; struct ciuki_agp_pci r = pci_requester();
    return ciuki_agp_pci_master ? ciuki_agp_pci_master(&r) : -ENODEV;
}
static int agp_acquire(void *ctx)
{
    (void)ctx;
    /* Reuse the existing explicit off setting. auto follows OpenChrome's
     * default on; no VIA-specific key or new admission condition. */
    if(system_agp_mode()==SYSTEM_AGP_OFF) {
        klog("[via-drm] AGP disabled by existing setting; PCI fallback");return -ENODEV;
    }
    if (!ciuki_agp_bringup || !ciuki_agp_drm_acquire) return -ENODEV;
    struct ciuki_agp_pci r = pci_requester(); struct ciuki_agp_status s = {0};
    int e = ciuki_agp_bringup(&r, &s);
    if (!e) e = ciuki_agp_drm_acquire();
    if (!e) { kp.agp_up = true; kp.agp_base = s.aperture_base; }
    else klog("[via-drm] AGP refused error=%d reason=%s; PCI fallback", e, s.reason ? s.reason : "unavailable");
    return e;
}
static int agp_release(void *ctx)
{ (void)ctx; int e = ciuki_agp_drm_release ? ciuki_agp_drm_release() : -ENODEV; if (!e) kp.agp_up = false; return e; }
static int agp_info(void *ctx, uint32_t *mode, uint32_t *base, uint16_t *vendor, uint16_t *device)
{
    (void)ctx; struct ciuki_agp_info i;
    int e = ciuki_agp_drm_info ? ciuki_agp_drm_info(&i) : -ENODEV;
    if (!e) { *mode = i.mode; *base = i.aperture_base; *vendor = i.bridge_vendor; *device = i.bridge_device; }
    return e;
}
static int agp_enable(void *ctx, uint32_t mode) { (void)ctx; return ciuki_agp_drm_enable ? ciuki_agp_drm_enable(mode) : -ENODEV; }
static int agp_alloc(void *ctx, uint32_t bytes, uint32_t *handle)
{ (void)ctx; return ciuki_agp_drm_alloc ? ciuki_agp_drm_alloc(bytes, handle) : -ENODEV; }
static int agp_bind(void *ctx, uint32_t handle, uint32_t offset)
{ (void)ctx; uint32_t address; return ciuki_agp_drm_bind ? ciuki_agp_drm_bind(handle, offset, &address) : -ENODEV; }
static int agp_unbind(void *ctx, uint32_t handle) { (void)ctx; return ciuki_agp_drm_unbind ? ciuki_agp_drm_unbind(handle) : -ENODEV; }
static int agp_free(void *ctx, uint32_t handle) { (void)ctx; return ciuki_agp_drm_free ? ciuki_agp_drm_free(handle) : -ENODEV; }
static void log_line(void *ctx, const char *line) { (void)ctx; klog("[via-drm] %s", line); }
static int quiesce(struct uc_engine *e)
{
    if (e != kp.engine || !valid()) return -ESTALE;
    if (!e->drm) return 0;
    struct uc_via_stats stats;uc_via_stats_get(e->drm,&stats);
    if (stats.parked) return -EAGAIN;
    int err = uc_via_engine_claim(e->drm);
    if (!err) uc_via_engine_release(e->drm);
    else { e->cpu_safe=false;uc_engine_quarantine(e,"via_drm_quiesce_failed"); }
    return err;
}
static int start_mode(struct uc_engine *e, uint32_t first, uint32_t bytes, bool defer_engine)
{
    if (e != kp.engine) return -EINVAL;
    if (kp.master) return e->drm ? 0 : -EBUSY;
    if (kp.blocks || kp.irq_claimed) return -EBUSY;
    if (!valid()) return -ENODEV;
    struct uc_via_master_config c = { .device = kp.pci->device, .heap_first = first, .heap_bytes = bytes,
        .defer_engine=defer_engine,
        .irq = kp.pci->irq_line > 0 && kp.pci->irq_line < 16 ? kp.pci->irq_line : 0,
        .platform = { .mmio = kp.mmio, .mmio_bus = kp.pci->bar[1] & ~15u, .mmio_bytes = UC_MMIO_BYTES,
            .read32 = read32, .write32 = write32, .read8 = read8, .write8 = write8,
            .fb_bus = e->fb->phys, .fb_bytes = kp.vram_bytes, .alloc = allocate, .free = deallocate,
            .page_alloc = page_alloc, .page_free = deallocate, .virt_to_bus = bus, .pin = pin, .unpin = unpin,
            .ioremap = map_ring, .iounmap = unmap_ring, .now_us = now, .sleep_us = sleep_us,
            .request_irq = request_irq, .free_irq = free_irq, .irq_detached = irq_detached, .may_sleep = may_sleep,
            .irq_save = save_irq, .irq_restore = restore_irq,
            .set_master = set_master, .vformat = kvsnprintf, .log = log_line },
        .agp = { .acquire = agp_acquire, .release = agp_release, .info = agp_info, .enable = agp_enable,
            .alloc = agp_alloc, .bind = agp_bind, .unbind = agp_unbind, .free = agp_free } };
    kp.master = uc_via_master_start(&c);
    e->drm = uc_via_master_device(kp.master);
    if (!e->drm) { klog("[via-drm] module initialization refused; PIO fallback"); return 0; }
    struct uc_via_stats s; uc_via_stats_get(e->drm, &s);
    klog("[via-drm] owner=UNICHROM.CKM ring=%u irq=%s maps=%u lost=%u", s.ring_up,
         s.irq_line ? "line" : "polled", s.maps_ready, s.lost);
    if (s.lost) { e->cpu_safe=false;uc_engine_quarantine(e, "via_drm_fault"); return -EIO; }
    /* via_driver_irq_postinstall supplied the upstream CRTC vblank kick.
     * Ordinary mode changes retire the master. Retained DOS sessions park
     * this same master and reinstall through the original VT transaction. */
    return 0;
}
static int start(struct uc_engine *e,uint32_t first,uint32_t bytes)
{ return start_mode(e,first,bytes,false); }
static int stop(struct uc_engine *e)
{
    if (e != kp.engine) return -EINVAL;
    /* A last-client close returns its resources but the DDX still owns
     * the screen, SAREA and descriptors. Display retirement unbinds first. */
    if (kp.transport) return valid() ? 0 : -ESTALE;
    for (struct block *b = kp.blocks; b; b = b->next)
        if (b->ddx) return -EBUSY;
    int err = kp.master ? uc_via_master_stop(kp.master) : 0;
    if (err) return err;
    kp.master = NULL; e->drm = NULL;
    if (kp.irq_claimed) {
        err = dri1_kernel_release(DRI1_DISPLAY_SLOT);
        if (!err) { (void)dri1_kernel_bind(DRI1_DISPLAY_SLOT, NULL); kp.irq_claimed = false; }
    }
    return err ? err : kp.blocks ? -EBUSY : 0;
}
static void *shared_create(void *backing) { return drm_shared_map_create(backing,8192); }
static int shared_control(void *m,uint32_t pid,uint32_t cmd,void *r,uint32_t n)
{ return drm_shared_map_control(m,pid,cmd,r,n); }
static int shared_close(void *m) { return drm_shared_map_close(m); }
void uc_via_kernel_bind(struct uc_engine *e, const struct pci_func *pci, volatile uint8_t *mmio, uint32_t vram_bytes)
{
    if (kp.master || kp.irq_claimed || kp.blocks) return;
    kp.engine = e; kp.pci = pci; kp.mmio = mmio; kp.vram_bytes = vram_bytes;
    kp.generation = e->generation;
    e->drm_start = start; e->drm_stop = stop; e->drm_quiesce = quiesce;
    e->drm_map_create = shared_create; e->drm_map_control = shared_control; e->drm_map_close = shared_close;
}
static bool ddx_generation(void *ctx,uint64_t generation)
{
    /* A quarantined engine admits its own recovery/retirement scope
     * (fx-chromerec) and the presenter's idle-proven stop (fx-chromefin). */
    if (ctx!=kp.engine || generation!=kp.generation || !valid()) return false;
    return !kp.engine->quarantined || kp.engine->recovering || stop_idle();
}
static int ddx_authorize(void *ctx)
{ return ddx_generation(ctx,kp.generation) ? 0 : -ESTALE; }
int uc_via_kernel_ddx_bind(struct uc_engine *e,struct xddx_services *services)
{
    if (e!=kp.engine || !services || !valid()) return -ESTALE;
    if (kp.transport) return -EBUSY;
    uint32_t first=(e->fb->size+4095u)&~4095u;
    if (first<e->fb->size || first>=kp.vram_bytes) return -EINVAL;
    int error=start_mode(e,first,kp.vram_bytes-first,true);
    if (error || !kp.master) return error ? error : -ENODEV;
    char bus[64];
    ksnprintf(bus,sizeof(bus),"pci:%04x:%02x:%02x.%u",0,kp.pci->bus,kp.pci->dev,kp.pci->fn);
    error=uc_via_master_transport_bind(kp.master,e,kp.generation,ddx_generation,bus,&kp.transport);
    if (error) return error;
    services->drm=&uc_via_master_drm_ops;
    services->drm_ctx=kp.transport;
    services->dri1_authorize=ddx_authorize;
    services->dri1_attach=uc_via_master_ddx_attach;
    services->dri1_retire=uc_via_master_ddx_retire;
    services->dri1_vt=uc_via_master_ddx_vt;
    return 0;
}
int uc_via_kernel_ddx_unbind(struct uc_engine *e)
{
    if (e!=kp.engine || !valid()) return -ESTALE;
    int error=kp.transport ? uc_via_master_transport_unbind(kp.transport) : 0;
    if (error) return error;
    kp.transport=NULL;
    return stop(e);
}
int uc_via_kernel_session_rebind(struct uc_engine *e,gen_t old)
{
    if (e!=kp.engine || !kp.transport || old!=kp.generation || !e->session_away ||
        !e->fb || !e->fb->present || !registry_valid(e->fb->handle,e->generation) ||
        e->generation!=e->fb->generation || !e->io.valid(e->io.ctx)) return -ESTALE;
    kp.generation=e->generation;
    int error=uc_via_master_transport_rebind(kp.transport,old,kp.generation);
    if (error) kp.generation=old;
    /* Pinned RAM retains its original mm_pin identity until mm_unpin. Its
     * allocation does not become a new physical pin on a display change. */
    return error;
}
