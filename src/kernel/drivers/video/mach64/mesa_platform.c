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
 * untouched. Log lines: docs/validation/fx-mesamach64.md.
 * fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.4): bus-master
 * DMA, the DDX's default DMAMode "async": pinned DMA memory for the
 * descriptor ring and buffers, PCI bus mastering while a bus-master client
 * is open, the kick/test registers (mach64_mesa_bm_register) admitted, and
 * the L.8.1 retained claim (park between requests, the display worker's
 * hold, release = the module's idle and the 2D context restored). */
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
#include <ciuki/cpu.h>
struct m64_engine *mach64_mesa_display(uint32_t generation);
/* fx-legacydrm round 6: weak for the fixtures that model no mode change or
 * no presenter sleep. */
extern bool fbdev_change_pending(void) __attribute__((weak));
extern int fbdev_render3d_sleep(void) __attribute__((weak));
/* The hold of a parked bus-master run with no request before the display
 * worker releases it (Savage SAVAGE3D_MESA_HOLD_US, r128 R128_MESA_HOLD_US). */
#define M64_MESA_HOLD_US 20000u
/* The pinned DMA runs of one client: descriptor ring, buffers, test page. */
#define M64_DMA_SLOTS 4u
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
    /* fx-legacydrm round 6 (L.12.4): pinned DMA runs, PCI bus mastering
     * (master), the instance whose bus master runs after its last request
     * (retained) under a parked claim (parked), when that request was
     * queued, whether a section is held (the module's delays sleep the
     * presenter only then) and when it last slept. */
    struct { void *pointer; uint32_t physical, pages, bytes; struct mm_pin pin; } dma[M64_DMA_SLOTS];
    bool master, parked, in_section;
    struct mach64_mesa *retained;
    uint64_t queued_us, slept_us;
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
     * the same list before calling here); fx-legacydrm round 6: plus the
     * bus-master kick and DMA-test registers while bus mastering is on. */
    if (!valid() || (!mach64_mesa_writable(reg) && !(platform.master && mach64_mesa_bm_register(reg)))) return -EACCES;
    platform.engine->cpu_safe=false; platform.engine->touched=true;
    platform.engine->io.write(platform.engine->io.ctx,0x800u+reg,value);
    platform.engine->render3d_writes++;
    return 0;
}
static uint64_t now_us(void) { return platform.engine ? platform.engine->io.now(platform.engine->io.ctx) : 0; }
static void delay_us(void *ctx,unsigned us)
{
    (void)ctx;
    if (!platform.engine) return;
    uint64_t start=platform.engine->io.now(platform.engine->io.ctx);
    /* Time and iteration bound: a stopped clock cannot hang the worker. */
    for (unsigned i=0;i<4096 && platform.engine->io.now(platform.engine->io.ctx)-start<us;i++)
        __asm__ volatile("pause" ::: "memory");
    /* fx-legacydrm round 6 (L.8.1): the module's waits for a late bus
     * master (freelist, ring space, idle; up to its usec_timeout) release
     * the presenter for a scheduler tick per elapsed millisecond, the claim
     * kept. */
    uint64_t now=now_us();
    if (platform.in_section && platform.master && fbdev_render3d_sleep && now-platform.slept_us>=1000u) {
        (void)fbdev_render3d_sleep(); platform.slept_us=now_us();
    }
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
    if (!e) klog("[3d] mach64-mesa open width=%u height=%u color=%u depth=16 pitch=%u front=%u back=%u depth_offset=%u texture=%u texture_bytes=%u granularity=%u",
        c->width,c->height,c->color_bits,c->pitch,c->front,c->back,c->depth,c->texture,c->texture_bytes,c->texture_log2_granularity);
    return e;
}
/* fx-gpuhist round 26 (lead decision 2): the client's colour plane is RGB565; a 16 bpp desktop that is X1R5G5B5 (user32
 * reports it as 16 bpp, the framebuffer's bpp may read 15) takes the conversion inside the copy, as the X server's pixman
 * composite does before the scanout is written. DRM_CONVERT_NONE for every layout the blit serves as before. */
static unsigned convert_mode(const struct mach64_mesa_config *c,const struct fb_device *fb)
{
    if (!fb || c->color_bits!=16 || (fb->bpp!=16 && fb->bpp!=15)) return DRM_CONVERT_NONE;
    if (fb->red_size!=5 || fb->green_size!=5 || fb->blue_size!=5 || fb->red_pos!=10 || fb->green_pos!=5 || fb->blue_pos) return DRM_CONVERT_NONE;
    return drm_frame_conversion(fb,false);
}
/* The conversion copy. Linux v6.1 mach64_state.c mach64_dma_dispatch_swap and xf86-video-mach64 6.9.7 only blit (one format);
 * the X server never lets the CPU touch a surface the engine may still render into: xorg-server exa/exa.c
 * ExaDoPrepareAccess -> exaWaitSync (xorg-server 1.7.7, third_party/xorg-server-headers/src/exa.c:338) -> the driver's
 * WaitMarker, here xf86-video-mach64 6.9.7 atimach64exa.c Mach64WaitMarker (109) = ATIMach64Sync (the engine's bounded idle wait, ops.sync). The plane is read through the heap's CPU mapping (platform.linear,
 * the mapping the guards and transfers use), the scanout only written; the engine is not programmed, so the owner's 2D
 * context stays as it was. A failed idle wait is the engine's own fault (m64 sync quarantines), as the blit's would be. */
static int convert(const struct mach64_mesa_config *c,const struct fb_device *fb,uint32_t offset,const uint32_t (*rect)[6],
                   unsigned count,unsigned mode)
{
    if (!valid()) return -EACCES;
    if (!platform.linear || !fb->mapped || fb->windowed || offset<platform.heap_first) return -EOPNOTSUPP;
    uint64_t bytes=(uint64_t)c->pitch*2u*c->height;
    if (offset-platform.heap_first>platform.heap_bytes || bytes>platform.heap_bytes-(offset-platform.heap_first)) return -EOPNOTSUPP;
    int e=idle(NULL);
    if (e) return e;
    e=drm_convert_copy(fb,platform.linear+(offset-platform.heap_first),c->pitch*2u,bytes,rect,count,mode);
    platform.engine->io.drain(platform.engine->io.ctx);
    return e;
}
static int present(void *ctx,const struct mach64_mesa_config *c,const struct fb_device *fb)
{
    (void)ctx;
    unsigned mode=convert_mode(c,fb);
    if (!fb || fb->generation!=platform.owner.generation || (fb->bpp!=c->color_bits && !mode) ||
        fb->width<c->width || fb->height<c->height || !valid()) return -EACCES;
    if (mode) {
        const uint32_t whole[1][6]={{0,0,0,0,c->width,c->height}};
        return convert(c,fb,c->front,whole,1,mode);
    }
    /* Trusted descriptors: the visible scanout is addressed only here,
     * after the shared dispatcher's lease check. */
    return m64_present_offscreen(platform.engine,c->front,c->pitch,c->width,c->height);
}
/* fx-gpuhist round 24 (lead decision 4): the windowed swap, the named
 * private plane (front or back, `offset`) copied box by box into the
 * window's visible boxes on the scanout, as Linux v6.1 mach64_state.c
 * mach64_dma_dispatch_swap copies back to front per cliprect. The client's
 * plane has the window's size; the boxes are admitted against it and the
 * screen (drm_window_boxes_check). Same format rule as present; round 26: a
 * 5:5:5 desktop gets the converting copy (convert) instead of the blits. */
static int present_window(void *ctx,const struct mach64_mesa_config *c,const struct fb_device *fb,uint32_t offset,
                          const struct render3d_window *w)
{
    (void)ctx;
    unsigned mode=convert_mode(c,fb);
    if (!fb || !w || fb->generation!=platform.owner.generation || (fb->bpp!=c->color_bits && !mode) || !valid()) return -EACCES;
    if (offset!=c->front && offset!=c->back) return -EINVAL;
    int e=drm_window_boxes_check(w,fb,c->width,c->height);
    if (e) return e;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    unsigned count=drm_window_rects(w,rect);
    if (mode && count) return convert(c,fb,offset,rect,count,mode);
    return m64_present_rects(platform.engine,offset,c->pitch,rect,count);
}
/* fx-legacydrm round 6 (L.12.4): pinned, physically contiguous DMA memory
 * below 4 GiB at an align-aligned bus address (the 16 KiB descriptor ring is
 * size-aligned, as the DRM's _DRM_CONSISTENT map). The run is taken with
 * the alignment's slack and trimmed to the aligned pages. */
static void *dma_alloc(void *ctx,uint32_t bytes,uint32_t align,uint32_t *bus)
{
    (void)ctx;
    if (!bytes || (bytes&4095u) || bytes>256u*1024u || !align || (align&(align-1u)) || align<4096u || align>65536u ||
        !mm_pin || !mm_unpin || !bus) return NULL;
    unsigned slot=0; while (slot<M64_DMA_SLOTS && platform.dma[slot].pointer) slot++;
    if (slot==M64_DMA_SLOTS) return NULL;
    uint32_t pages=bytes/PAGE_SIZE,slack=align/PAGE_SIZE-1u,first=pmm_alloc_contig(pages+slack);
    if (!first) return NULL;
    uint32_t p=(first+align-1u)&~(align-1u);
    for (uint32_t a=first;a<p;a+=PAGE_SIZE) pmm_free(a);
    for (uint32_t a=p+bytes;a<first+(pages+slack)*PAGE_SIZE;a+=PAGE_SIZE) pmm_free(a);
    if ((uint64_t)p+bytes>0x40000000ull || !vmm_cache_alias_ok(p,bytes,0)) goto fail;
    for (uint32_t i=0;i<pages;i++) {
        uint32_t phys=p+i*PAGE_SIZE,pte=vmm_kernel_pte((uint32_t)(uintptr_t)P2V(phys));
        if ((pte&~4095u)!=phys || (pte&(PTE_P|PTE_W|PTE_U))!=(PTE_P|PTE_W)) goto fail;
    }
    mm_claim(p,pages,MM_DMA);
    struct mm_pin pin={.generation=platform.owner.generation,.first_pfn=p/PAGE_SIZE,.pages=pages,
        .address_mask=UINT32_MAX,.alignment=align,.direction=MM_PIN_TO_DEVICE};
    if (mm_pin(&pin)) { mm_release(p,pages,MM_DMA); goto fail; }
    platform.dma[slot].pointer=P2V(p); platform.dma[slot].physical=p; platform.dma[slot].pages=pages;
    platform.dma[slot].bytes=bytes; platform.dma[slot].pin=pin;
    *bus=p;
    return P2V(p);
fail:
    for (uint32_t i=0;i<pages;i++) pmm_free(p+i*PAGE_SIZE);
    return NULL;
}
static void dma_free(void *ctx,void *pointer,uint32_t bytes,uint32_t bus)
{
    (void)ctx;
    for (unsigned slot=0;slot<M64_DMA_SLOTS;slot++) if (platform.dma[slot].pointer==pointer &&
        platform.dma[slot].physical==bus && platform.dma[slot].bytes==bytes) {
        if (mm_unpin(&platform.dma[slot].pin,platform.owner.generation)) { lost(NULL,"dma_unpin",-EIO); return; }
        for (uint32_t i=0;i<platform.dma[slot].pages;i++) mm_free(bus+i*PAGE_SIZE,MM_DMA);
        memset(&platform.dma[slot],0,sizeof(platform.dma[slot]));
        return;
    }
    lost(NULL,"dma_free",-EINVAL);
}
/* Linux pci_set_master / its reverse: the PCI command register's bus-master
 * bit of the display function (the descriptor and buffer fetches are
 * bus-master cycles). Memory decode must already be on. */
static int master(void *ctx,int enabled)
{
    (void)ctx;
    const struct pci_func *p=display_driver_owner();
    if (!p || (enabled && !valid())) return -ENODEV;
    uint32_t f=irq_save();
    outl(0xcf8,0x80000004u|(uint32_t)p->bus<<16|(uint32_t)p->dev<<11|(uint32_t)p->fn<<8);
    uint16_t old=cpu_inw(0xcfc),next=enabled ? (uint16_t)(old|4u) : (uint16_t)(old&~4u);
    int e=old==0xffffu || !(old&2u) ? -EIO : 0;
    if (!e) { cpu_outw(0xcfc,next); if (cpu_inw(0xcfc)!=next) e=-EIO; }
    irq_restore(f);
    if (!e) platform.master=enabled!=0;
    klog("[3d] mach64-mesa bus-master enable=%d result=%d",enabled,e);
    return e;
}
/* L.8.1 release: the module's idle (ring drained, bus master stopped, its
 * used buffers released) and the 2D context back. Presenter held (the
 * client's section). A failure is the owner's loss. */
static int release_run(void)
{
    if (!platform.retained) return 0;
    struct mach64_mesa *m=platform.retained;
    int e=mach64_mesa_release(m);
    platform.retained=NULL;
    if (e) lost(NULL,"bus_master_release",e);
    return e;
}
static void retain(void *ctx,struct mach64_mesa *m)
{
    (void)ctx;
    if (platform.retained && platform.retained!=m) (void)release_run();
    platform.retained=m;
    if (m) platform.queued_us=now_us();
}
static int drop(void *ctx) { (void)ctx; return release_run(); }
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
    int e=-EIO;
    /* fx-legacydrm round 6 (L.8.1): a parked bus-master run's claim taken
     * back, else a new section. */
    if (platform.parked) { e=fbdev_render3d_resume(platform.owner.generation); platform.parked=false; }
    if (e) e=fbdev_render3d_enter(platform.owner.generation);
    if (e) return e;
    if (!valid()) { fbdev_render3d_leave(); return -EACCES; }
    platform.in_section=true; platform.slept_us=now_us();
    return 0;
}
static void section_leave(void *ctx)
{
    (void)ctx;
    platform.in_section=false;
    /* A quarantined client (owner.ready cleared) or a lost owner never
     * parks; a pending mode change releases instead of parking. The run's
     * queued buffers write only the client's private planes (the verifier's
     * targets): nothing it queued writes the scanout. */
    bool keep=platform.retained && valid() && platform.owner.ready;
    if (keep && fbdev_change_pending && fbdev_change_pending()) keep=!release_run() && platform.retained;
    if (keep) {
        fbdev_render3d_park_screen(true);
        platform.parked=true; fbdev_render3d_park(); return;
    }
    fbdev_render3d_leave();
}
/* The display worker's maintenance (drm_driver.poll under the service
 * reservation): a parked run idle for M64_MESA_HOLD_US, or with a mode change
 * waiting, is released and its claim left. A refused section waits for the
 * next poll. */
static int poll(void *ctx)
{
    (void)ctx;
    bool change=fbdev_change_pending && fbdev_change_pending();
    if (!platform.parked || (!change && now_us()-platform.queued_us<M64_MESA_HOLD_US)) return 0;
    int e=section_enter(NULL); if (e) return e==-EBUSY ? 0 : e;
    e=release_run();
    section_leave(NULL);
    return e;
}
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
    /* This is Mesa's independent heap. Retire a lazily acquired 2D resident
     * heap before claiming the cached Mesa plan, with mode revocation pinned. */
    int e=fbdev_render3d_prepare(platform.owner.generation);
    if (e) return e;
    platform.claim=registry_claim(RES_MMIO,physical,physical+platform.heap_bytes,"mach64-mesa-heap",false);
    if (platform.claim<0) { e=platform.claim; platform.claim=-1; fbdev_render3d_prepared(); return e; }
    platform.claim_generation=registry_get((unsigned)platform.claim)->generation;
    e=registry_activate(platform.claim,platform.claim_generation);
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
        fbdev_render3d_prepared();
        return e;
    }
    platform.reserved=true;
    fbdev_render3d_prepared();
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
     * the cursor in the last page under the 0x7ff000 register alias) and
     * inside the firmware's VBE total (fx-e500cursor: the cursor page is
     * ATIPreInit's, from MEM_CNTL; on the Armada E500 it lies above the
     * 8323072-byte VBE total, which stays the bound). */
    uint32_t first=(engine->fb.size+4095u)&~4095u;
    uint32_t end=engine->vram_bytes;
    if (engine->cursor && engine->cursor_offset<end) end=engine->cursor_offset;
    end&=~4095u;
    if (end<=first || end-first<2u*1024u*1024u) return -ENOMEM;
    uint32_t bus=engine->io.read(engine->io.ctx,0x800u+0x4a0u); /* BUS_CNTL */
    if (bus==UINT32_MAX) return -EIO;
    if (!platform.engine) platform.bus_cntl=bus;
    platform.engine=engine; platform.heap_first=first; platform.heap_bytes=end-first;
    const struct pci_func *pci=display_driver_owner();
    platform.owner=(struct mach64_mesa_owner){.chipset=pci ? pci->device : 0,.generation=generation,.ready=1,
        .read=read_register,.write=write_register,.delay=delay_us,.memory=memory,.restore=restore,
        .log=log_line,.idle=idle,.initialize=initialize,.guards=guards,.present=present,.present_window=present_window,.lost=lost,
        .enter=section_enter,.leave=section_leave,.release=release_irq,.wait_vblank=wait_vblank,
        .dma_alloc=dma_alloc,.dma_free=dma_free,.master=master,.retain=retain,.drop=drop,.poll=poll};
    platform.device=(struct mach64_mesa_device){.owner=&platform.owner,.heap_first=first,.heap_bytes=end-first};
    if (!platform.announced) {
        platform.announced=true;
        klog("[3d] mach64-mesa owner=ready pci=1002:%04x vram=%u scanout=%u heap_first=%u heap_bytes=%u bus_cntl=%08x driver=mesa-7.11.2-mach64 drm=libdrm-2.4.14-mach64 mode=dma-async-or-pseudo-dma",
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
/* fx-kmod K2 (KM10.5): MACH64.CKM's exit returns the Mesa platform's aperture window once the heap is released. */
void mach64_mesa_module_release(void)
{
    if (platform.linear || platform.claim>=0) return;
    if (platform.window) vmm_release_mmio(platform.window,platform.capacity);
    platform.window=NULL; platform.capacity=0;
}
