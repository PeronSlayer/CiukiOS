/* SPDX-License-Identifier: MIT
 * fx-gap61 (G5) Mach64: platform glue of the drm.git mach64 module port on
 * the existing Mach64 2D owner (driver.c/engine.c). No PCI probe, BAR
 * sizing, PCI command write, bus mastering, AGP or CRTC/PLL/LCD access
 * (fx-legacydrm: the interrupt instance writes CRTC_INT_CNTL only, on a
 * firmware-proven routed line): the module runs in pseudo-DMA (MMIO) mode through the owner's
 * register page, its heap is a registry claim of unused VRAM between the
 * scanout and the cursor page, and the 2D context is restored after every
 * submission (X.Org ATIMach64Sync). The firmware's mode, panel programming
 * and the E500's firmware-first input lease (hardware-baseline.md) are
 * untouched. Log lines: docs/validation/fx-mesamach64.md. */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/fbdev.h>
#include <ciuki/display_driver.h>
#include "engine.h"
#include "mesa_drm.h"
#include "../render3d.h"
#include "../drm/drm.h"
#include "../drm/dri1_irq_kernel.h"
struct m64_engine *mach64_mesa_display(uint32_t generation);
static struct {
    struct mach64_mesa_owner owner;
    struct mach64_mesa_device device;
    struct m64_engine *engine;
    struct render3d_service *service;
    volatile uint8_t *linear;
    void *window;
    uint32_t capacity, bus_cntl, heap_first, heap_bytes;
    int claim;
    gen_t claim_generation;
    bool reserved, lost, announced;
    /* fx-legacydrm: the device instance of the original mach64_irq.c on the
     * shared DRI1 core (kernel slot DRI1_DISPLAY_SLOT), while a client is
     * open; irq_claimed while the line's registry claim is held. */
    struct mach64_mesa *irqdev;
    struct dri1_device vbl;
    bool irq_claimed;
} platform={.claim=-1};
static bool valid(void)
{
    return platform.engine && platform.engine->active && !platform.engine->quarantined &&
        platform.engine->fb.generation==platform.owner.generation && !platform.lost;
}
/* DRM register offsets (block 1 at 0x000, block 0 at 0x400) sit 0x800 into
 * the owner's BAR2 register page (registers3d.h M64_PAGE). */
static uint32_t read_register(void *ctx,unsigned reg)
{
    (void)ctx;
    if (!valid() || reg>=MACH64_MESA_REGISTER_BYTES || (reg&3u)) return UINT32_MAX;
    return platform.engine->io.read(platform.engine->io.ctx,0x800u+reg);
}
static int write_register(void *ctx,unsigned reg,uint32_t value)
{
    (void)ctx;
    /* The module's own pseudo-DMA register set only (mesa/port.c applies
     * the same list before calling here). */
    if (!valid() || !mach64_mesa_writable(reg)) return -EACCES;
    platform.engine->cpu_safe=false; platform.engine->touched=true;
    platform.engine->io.write(platform.engine->io.ctx,0x800u+reg,value);
    platform.engine->render3d_writes++;
    return 0;
}
static void delay_us(void *ctx,unsigned us)
{
    (void)ctx;
    if (!platform.engine) return;
    uint64_t start=platform.engine->io.now(platform.engine->io.ctx);
    /* Time and iteration bound: a stopped clock cannot hang the worker. */
    for (unsigned i=0;i<4096 && platform.engine->io.now(platform.engine->io.ctx)-start<us;i++)
        __asm__ volatile("pause" ::: "memory");
}
static void log_line(void *ctx,const char *line) { (void)ctx; klog("%s",line); }
/* fx-legacydrm: the interrupt instance's register access, IRQ context too:
 * CRTC_INT_CNTL (DRM offset 0x418) is its one writable register (the
 * client's pseudo-DMA allow-list never admits it). All ones once the 2D
 * owner is gone; a quarantined engine still lets the vblank be acknowledged. */
#define M64_DRI1_OWNER "mach64-dri1"
static bool irq_valid(void)
{
    return platform.engine && platform.engine->active && platform.engine->fb.generation==platform.owner.generation;
}
static uint32_t irq_read(void *ctx,unsigned reg)
{
    (void)ctx;
    if (!irq_valid() || reg>=MACH64_MESA_REGISTER_BYTES || (reg&3u)) return UINT32_MAX;
    return platform.engine->io.read(platform.engine->io.ctx,0x800u+reg);
}
static int irq_write(void *ctx,unsigned reg,uint32_t value)
{
    (void)ctx;
    if (!irq_valid() || reg!=0x418u) return -EACCES;
    platform.engine->io.write(platform.engine->io.ctx,0x800u+reg,value);
    return 0;
}
static void *irq_alloc(void *ctx,size_t n) { (void)ctx; return platform.service ? platform.service->host.alloc(platform.service->host.ctx,n) : NULL; }
static void irq_free(void *ctx,void *p) { (void)ctx; if (platform.service) platform.service->host.free(platform.service->host.ctx,p); }
/* drmCtlUninstHandler (atidri.c ATIDRICloseScreen 1356), then the line's claim. */
static void irq_remove(void)
{
    if (platform.irqdev) {
        (void)mach64_mesa_irq_uninstall(platform.irqdev);   /* refused: a gated member, retried below */
        mach64_mesa_irq_destroy(platform.irqdev); platform.irqdev=NULL;
    }
    platform.owner.irq=0;
    if (!platform.irq_claimed) return;
    (void)dri1_kernel_bind(DRI1_DISPLAY_SLOT,NULL);
    int e=dri1_kernel_release(DRI1_DISPLAY_SLOT);
    if (e) klog("[3d] mach64-mesa irq release result=%d",e); else platform.irq_claimed=false;
}
/* xf86-video-mach64 6.9.6 atidri.c 923-955 ATIDRIIrqInit after
 * ATIDRIKernelInit: drmCtlInstHandler, "Falling back to irq-free operation"
 * on failure. Without a firmware-proven level route or on any failure the
 * module stays irq-free (MACH64_PARAM_IRQ_NR 0, Mesa VBLANK_FLAG_NO_IRQ). */
static void irq_install(void)
{
    if (platform.irqdev) return;   /* installed for the open client already */
    platform.owner.irq=0;
    const struct pci_func *pci=display_driver_owner();
    if (!pci || !platform.service) return;
    if (platform.irq_claimed) irq_remove();   /* a refused removal: retry first */
    if (platform.irq_claimed) return;
    const struct mach64_mesa_host h={.alloc=irq_alloc,.free=irq_free,.read=irq_read,.write=irq_write};
    platform.irqdev=mach64_mesa_irq_create(&h);
    if (!platform.irqdev) return;
    int line=dri1_kernel_claim(DRI1_DISPLAY_SLOT,pci,M64_DRI1_OWNER),e=line<0?line:0;
    if (!e) {
        platform.irq_claimed=true;
        e=mach64_mesa_irq_init(platform.irqdev,&platform.vbl,&dri1_kernel_platform,DRI1_DISPLAY_SLOT);
        if (!e) e=dri1_kernel_bind(DRI1_DISPLAY_SLOT,&platform.vbl);
        if (!e) e=mach64_mesa_irq_install(platform.irqdev,(unsigned)line);
    }
    klog("[3d] mach64-mesa irq pin=%u line=%d result=%d",pci->irq_pin,line,e);
    if (!e) { platform.owner.irq=(uint32_t)line; return; }
    if (line>0 && platform.vbl.irq==(unsigned)line) return;   /* free_irq refused: member and claim kept */
    irq_remove();
}
static void release_irq(void *ctx) { (void)ctx; irq_remove(); }
static int wait_vblank(void *ctx,struct dri1_wait_vblank *w)
{
    (void)ctx;
    return platform.irqdev && platform.owner.irq ? mach64_mesa_irq_wait_vblank(platform.irqdev,w) : -EOPNOTSUPP;
}
static void lost(void *ctx,const char *why,int e)
{
    (void)ctx;
    if (!platform.lost) klog("[3d] mach64-mesa quarantine reason=%s error=%d",why ? why : "owner",e);
    platform.lost=true; platform.owner.ready=0;
    if (platform.engine && !platform.engine->quarantined) m64_quarantine(platform.engine,"mesa_drm_failure");
    if (platform.service) { platform.service->quarantined=true; platform.service->admission=false; }
}
static int idle(void *ctx)
{
    (void)ctx;
    if (!valid()) return -ENODEV;
    int e=platform.engine->ops.sync(platform.engine);
    return e;
}
static int restore(void *ctx)
{
    (void)ctx;
    if (!valid()) return -ENODEV;
    return m64_dri_restore(platform.engine,platform.bus_cntl);
}
static int memory(void *ctx,uint32_t at,void *data,uint32_t bytes,int write)
{
    (void)ctx;
    if (!valid() || !platform.linear || at<platform.heap_first || bytes>platform.heap_bytes ||
        at-platform.heap_first>platform.heap_bytes-bytes) return -EINVAL;
    int e=idle(NULL);
    if (e) return e;
    volatile uint8_t *p=platform.linear+(at-platform.heap_first);
    uint8_t *d=data;
    if (write) for (uint32_t i=0;i<bytes;i++) p[i]=d[i];
    else for (uint32_t i=0;i<bytes;i++) d[i]=p[i];
    platform.engine->io.drain(platform.engine->io.ctx);
    return 0;
}
static void extents(const struct mach64_mesa_config *c,uint32_t at[4],uint32_t bytes[4])
{
    uint32_t color=(c->pitch*(c->color_bits/8u)*c->height+4095u)&~4095u,depth=(c->pitch*2u*c->height+4095u)&~4095u;
    at[0]=c->front; at[1]=c->back; at[2]=c->depth; at[3]=c->texture;
    bytes[0]=bytes[1]=color; bytes[2]=depth; bytes[3]=c->texture_bytes;
}
static int guards(void *ctx,const struct mach64_mesa_config *c)
{
    (void)ctx;
    int e=idle(NULL);
    if (e) return e;
    if (!platform.linear) return -ENODEV;
    uint32_t at[4],bytes[4]; extents(c,at,bytes);
    for (unsigned i=0;i<4;i++) for (unsigned j=0;j<4096;j++)
        if (platform.linear[at[i]-platform.heap_first-4096u+j]!=0x5a ||
            platform.linear[at[i]-platform.heap_first+bytes[i]+j]!=0x5a) return -EIO;
    return 0;
}
static int initialize(void *ctx,const struct mach64_mesa_config *c)
{
    (void)ctx;
    if (!platform.reserved || !platform.linear || c->heap_first!=platform.heap_first ||
        c->heap_bytes!=platform.heap_bytes) return -EBUSY;
    int e=idle(NULL);
    if (e) return e;
    for (uint32_t j=0;j<c->heap_bytes;j++) {
        platform.linear[j]=0;
        if ((j&65535u)==65535u) {
            fbdev_render3d_yield();
            if (!valid() || fbdev_render3d_interrupted()) return -EINTR;
        }
    }
    uint32_t at[4],bytes[4]; extents(c,at,bytes);
    for (unsigned i=0;i<4;i++) for (unsigned j=0;j<4096;j++) {
        platform.linear[at[i]-c->heap_first-4096u+j]=0x5a;
        platform.linear[at[i]-c->heap_first+bytes[i]+j]=0x5a;
    }
    platform.engine->io.drain(platform.engine->io.ctx);
    e=guards(NULL,c);
    if (!e) irq_install();
    if (!e) klog("[3d] mach64-mesa open width=%u height=%u color=%u depth=16 pitch=%u front=%u back=%u depth_offset=%u texture=%u texture_bytes=%u granularity=%u mode=pseudo-dma",
        c->width,c->height,c->color_bits,c->pitch,c->front,c->back,c->depth,c->texture,c->texture_bytes,c->texture_log2_granularity);
    return e;
}
static int present(void *ctx,const struct mach64_mesa_config *c,const struct fb_device *fb)
{
    (void)ctx;
    if (!fb || fb->generation!=platform.owner.generation || fb->bpp!=c->color_bits ||
        fb->width<c->width || fb->height<c->height || !valid()) return -EACCES;
    /* Trusted descriptors: the visible scanout is addressed only here,
     * after the shared dispatcher's lease check. */
    return m64_present_offscreen(platform.engine,c->front,c->pitch,c->width,c->height);
}
/* mesalock (docs/validation/mesalock.md): the module's pseudo-DMA register
 * stream, its idle proofs, the CPU heap copies and m64_dri_restore use the
 * GUI engine and the 2D context that the desktop's 2D requests and cursor,
 * stop/LeaveVT and the DOS mode provider also use under the fbdev presenter.
 * A Mesa DRM operation runs under the render3d service reservation (the
 * display worker's poll, or since fx-q3cpu round 4 a CONTROL in the calling
 * thread) without it (display_present_drm_control releases lease_lock
 * before dispatching), so
 * the dispatcher client (mesa_owner.c) runs each operation that reaches the
 * engine inside one presenter 3D section (fbdev_render3d_enter: presenter
 * mutex, drawing claim, 2D engine synchronised), as the Savage owner
 * brackets its BCI (savage3d.c enter) and the tdfx platform its FIFO lend.
 * initialize's fbdev_render3d_yield needs that section held. A refused
 * section (mode change, generation, busy presenter) touched nothing. */
static int section_enter(void *ctx)
{
    (void)ctx;
    int e=fbdev_render3d_enter(platform.owner.generation);
    if (e) return e;
    if (!valid()) { fbdev_render3d_leave(); return -EACCES; }
    return 0;
}
static void section_leave(void *ctx) { (void)ctx; fbdev_render3d_leave(); }
static bool release_proof(int handle,gen_t generation)
{
    if (handle!=platform.claim || generation!=platform.claim_generation) return false;
    if (platform.linear) { vmm_revoke_mmio((void *)platform.linear,platform.heap_bytes); platform.linear=NULL; }
    return true;
}
static int reserve(void *ctx)
{
    (void)ctx;
    if (platform.reserved || platform.lost || !valid()) return -EBUSY;
    uint32_t physical=platform.engine->fb.phys+platform.heap_first;
    if (physical<platform.engine->fb.phys || platform.heap_bytes>UINT32_MAX-physical) return -EINVAL;
    platform.claim=registry_claim(RES_MMIO,physical,physical+platform.heap_bytes,"mach64-mesa-heap",false);
    if (platform.claim<0) { int e=platform.claim; platform.claim=-1; return e; }
    platform.claim_generation=registry_get((unsigned)platform.claim)->generation;
    int e=registry_activate(platform.claim,platform.claim_generation);
    if (!e) {
        if (!platform.window) {
            /* One VA window for every admitted mode (Mach64 aperture). */
            platform.capacity=8u*1024u*1024u;
            platform.window=vmm_reserve_mmio(platform.capacity);
        }
        platform.linear=platform.window ? vmm_replace_mmio(platform.window,platform.capacity,physical,platform.heap_bytes) : NULL;
        if (!platform.linear) e=-ENOMEM;
    }
    if (e) {
        (void)registry_quiesce(platform.claim,platform.claim_generation,release_proof);
        if (!registry_release(platform.claim,platform.claim_generation)) platform.claim=-1;
        return e;
    }
    platform.reserved=true;
    return 0;
}
static void unreserve(void *ctx)
{
    (void)ctx;
    if (platform.claim>=0) {
        const struct resource *r=registry_get((unsigned)platform.claim);
        int e=r && r->state==RS_ACTIVE ? registry_quiesce(platform.claim,platform.claim_generation,release_proof) : 0;
        if (!e) e=registry_release(platform.claim,platform.claim_generation);
        if (e) { lost(NULL,"heap_release",e); return; }
        platform.claim=-1;
    }
    platform.reserved=false;
}
/* Called by the 2D owner's stop (engine.render3d_stop) before its own idle
 * proof: a live client refuses, a released heap lets the mode change. */
int mach64_mesa_owner_stop(struct m64_engine *engine)
{
    if (platform.engine!=engine) return 0;
    if (platform.service && platform.service->drm) return -EBUSY;
    unreserve(NULL);
    if (platform.reserved) return -EBUSY;
    platform.owner.ready=0;
    if (platform.service) render3d_device_lost(platform.service);
    platform.service=NULL; platform.engine=NULL; platform.announced=false;
    return 0;
}
static int prepare(uint32_t generation)
{
    struct m64_engine *engine=mach64_mesa_display(generation);
    if (!engine || platform.lost) return -ENODEV;
    if (platform.engine && platform.owner.generation!=generation) return -EBUSY;
    /* Unused VRAM after the scanout, below the cursor page (driver.c keeps
     * the cursor in the last page under the 0x7ff000 register alias). */
    uint32_t first=(engine->fb.size+4095u)&~4095u;
    uint32_t end=(engine->cursor ? engine->cursor_offset : engine->vram_bytes)&~4095u;
    if (end<=first || end-first<2u*1024u*1024u) return -ENOMEM;
    uint32_t bus=engine->io.read(engine->io.ctx,0x800u+0x4a0u); /* BUS_CNTL */
    if (bus==UINT32_MAX) return -EIO;
    if (!platform.engine) platform.bus_cntl=bus;
    platform.engine=engine; platform.heap_first=first; platform.heap_bytes=end-first;
    const struct pci_func *pci=display_driver_owner();
    platform.owner=(struct mach64_mesa_owner){.chipset=pci ? pci->device : 0,.generation=generation,.ready=1,
        .read=read_register,.write=write_register,.delay=delay_us,.memory=memory,.restore=restore,
        .log=log_line,.idle=idle,.initialize=initialize,.guards=guards,.present=present,.lost=lost,
        .enter=section_enter,.leave=section_leave,.release=release_irq,.wait_vblank=wait_vblank};
    platform.device=(struct mach64_mesa_device){.owner=&platform.owner,.heap_first=first,.heap_bytes=end-first};
    if (!platform.announced) {
        platform.announced=true;
        klog("[3d] mach64-mesa owner=ready pci=1002:%04x vram=%u scanout=%u heap_first=%u heap_bytes=%u bus_cntl=%08x driver=mesa-7.11.2-mach64 drm=libdrm-2.4.14-mach64 mode=pseudo-dma",
            platform.owner.chipset,engine->vram_bytes,engine->fb.size,first,end-first,platform.bus_cntl);
    }
    return 0;
}
static int attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    int e=prepare(generation);
    if (e) return e;
    if (platform.service) return -EBUSY;
    render3d_init(s,host,generation,mach64_mesa_backend(),&platform.device,
        (struct render3d_extent){platform.heap_first,platform.heap_bytes});
    platform.service=s;
    return 0;
}
static void detach(struct render3d_service *s,void *ctx)
{ (void)ctx; if (platform.service==s && !platform.reserved) platform.service=NULL; }
static bool qualified(void *device,uint32_t generation)
{
    const struct mach64_mesa_device *d=device;
    return d && d->owner && d->owner->ready && d->owner->generation==generation;
}
static int unavailable(void *owner) { (void)owner; return -EOPNOTSUPP; }
static void nothing(void *owner) { (void)owner; }
static int no_layout(void *owner,struct render3d_resource *r) { (void)owner; (void)r; return -EOPNOTSUPP; }
static int no_validate(void *owner,const struct render3d_request *q,struct render3d_resource *const r[R3D_REFS])
{ (void)owner; (void)q; (void)r; return -EOPNOTSUPP; }
static void quarantine(void *owner) { (void)owner; lost(NULL,"backend",-EIO); }
static void caps(void *owner,struct ciuki_r3d_caps *out) { (void)owner; *out=(struct ciuki_r3d_caps){0}; }
/* The DRM path only: no render3d hardware contexts (features 0). */
const struct render3d_backend *mach64_mesa_backend(void)
{
    static const struct render3d_backend backend={.drm=&mach64_mesa_drm_driver,.qualified=qualified,
        .layout=no_layout,.validate=no_validate,.enter=unavailable,.leave=nothing,.execute=no_validate,
        .idle=unavailable,.quarantine=quarantine,.query_caps=caps,.prepare=prepare,.attach=attach,
        .reserve=reserve,.unreserve=unreserve,.detach=detach,.resident_bytes=MACH64_MESA_RESIDENT_BYTES};
    return &backend;
}
