/* SPDX-License-Identifier: MIT; static Mesa attached to the qualified owner. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include "matrox3d.h"
#include "mesa_drm.h"
#include "mesa_dma.h"
#include "../drm/drm.h"
#include "../drm/dri1_irq_kernel.h"
/* fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.2): the client's
 * pinned DMA RAM: the WARP microcode, the primary ring and the DMA buffers
 * of the retained primary DMA (mesa_dma.h). The synchronous submission of a
 * verifier without the asynchronous ops uses the ring's first 16 KiB as its
 * primary stream and buffer 0 for its data. */
#define WARP_BYTES 32768u
#define RING_OFFSET WARP_BYTES
#define BUFFERS_OFFSET (RING_OFFSET+MGA_RING_BYTES)
#define DMA_BYTES (BUFFERS_OFFSET+MGA_RING_BUFFERS*MGA_RING_BUFFER_BYTES)
#define DMA_PAGES (DMA_BYTES/4096u)
/* The hold of a parked claim with no request before the display worker
 * releases it (Savage SAVAGE3D_MESA_HOLD_US, r128 R128_MESA_HOLD_US) and the
 * bound of one wait (a buffer, ring room, a fence): A7. */
#define MGA_MESA_HOLD_US 20000u
#define MGA_MESA_WAIT_US 2000000u
struct mga_client {
    struct render3d_service *service;
    struct matrox3d_device *device;
    struct mga_mesa_config config;
    struct mga_mesa_drm *module;
    struct mga_mesa_ring *ring;   /* fx-legacydrm round 6 */
    struct mm_pin pin;
    uint32_t physical;
    uint16_t command;
    bool master,attached;
};
/* drivers/fbdev.c; weak for the fixtures that model no mode change or no
 * presenter sleep. */
extern bool fbdev_change_pending(void) __attribute__((weak));
extern int fbdev_render3d_sleep(void) __attribute__((weak));
/* fx-legacydrm (docs/design/mesa-drm-port.md L.6): what Linux keeps once per
 * device: the fences, vbl_received and the original mga_irq.c on the shared
 * DRI1 core, in one module instance of the owner, alive while a client is
 * open (the X.Org DDX's MGA_INIT .. MGA_CLEANUP_DMA lifetime). */
static struct {
    struct mga_mesa_drm *device;
    struct matrox3d_device *owner;
    struct dri1_device vbl;
    unsigned clients;
    bool claimed;
    /* fx-legacydrm round 6 (L.12.2): the client whose ring owns the primary
     * DMA (started, bus mastering on, the 2D owner's state held back), and
     * its last request for the display worker's hold. */
    struct mga_client *retained;
    uint64_t queued_us;
} mga_dev;
#define MGA_DRI1_OWNER "matrox-dri1"
/* Real MMIO; IRQ context too. All ones once the 2D owner is gone. */
static uint32_t dev_read(void *ctx,unsigned reg) {
    struct matrox_engine *e=ctx;return e->active?e->io.read32(e->io.ctx,reg):UINT32_MAX;
}
static void dev_write(void *ctx,unsigned reg,uint32_t v) {
    struct matrox_engine *e=ctx;if(e->active) e->io.write32(e->io.ctx,reg,v);
}
static int dma_service(void *arg) { return mga_mesa_irq_poll(arg); }
/* The line's claim goes after mga_do_cleanup_dma's uninstall, or a failed install. */
static void irq_release(void) {
    if(!mga_dev.claimed) return;
    (void)dri1_kernel_bind(DRI1_DISPLAY_SLOT,NULL);
    int e=dri1_kernel_release(DRI1_DISPLAY_SLOT);
    if(e) klog("[3d] matrox-mesa irq release result=%d",e);else mga_dev.claimed=false;
}
/* drmCtlInstHandler of the X.Org DDX after MGA_INIT (xf86-video-mga 2.0.0
 * mga_dri.c 615-648 MGADRIIrqInit): the original mga_driver_irq_preinstall/
 * postinstall on the shared PCI line. Without a firmware-proven level route,
 * or on any failure, the device keeps the irq-free path ("falling back to
 * irq-free operation"), whose soft traps the owner's poll services. */
static void irq_install(void) {
    const struct pci_func *pci=display_driver_owner();
    if(!pci || !mga_dev.device) return;
    if(mga_dev.claimed) irq_release();   /* a refused removal: retry first */
    if(mga_dev.claimed) return;
    int line=dri1_kernel_claim(DRI1_DISPLAY_SLOT,pci,MGA_DRI1_OWNER),e=line<0?line:0;
    if(!e) {
        mga_dev.claimed=true;
        e=mga_mesa_irq_init(mga_dev.device,&mga_dev.vbl,&dri1_kernel_platform,DRI1_DISPLAY_SLOT);
        if(!e) e=dri1_kernel_bind(DRI1_DISPLAY_SLOT,&mga_dev.vbl);
        if(!e) e=mga_mesa_irq_install(mga_dev.device,(unsigned)line);
    }
    klog("[3d] matrox-mesa irq pin=%u line=%d result=%d",pci->irq_pin,line,e);
    if(!e) return;
    if(line>0 && mga_dev.vbl.irq==(unsigned)line) return;   /* free_irq refused: member and claim kept */
    (void)mga_mesa_irq_uninstall(mga_dev.device);
    irq_release();
}
static int device_get(struct render3d_service *s,struct matrox3d_device *d,uint32_t chipset) {
    if(mga_dev.clients) {
        if(mga_dev.owner!=d) return -EBUSY;
        mga_dev.clients++;return 0;
    }
    const struct mga_mesa_host h={s->host.ctx,s->host.alloc,s->host.free,NULL,NULL,NULL};
    mga_dev.device=mga_mesa_device_create(&h,chipset,d->engine,dev_read,dev_write);
    if(!mga_dev.device) return -ENOMEM;
    mga_dev.owner=d;mga_dev.clients=1;
    irq_install();
    d->engine->dma_service=dma_service;d->engine->dma_service_arg=mga_dev.device;
    return 0;
}
static void device_put(void) {
    if(!mga_dev.clients || --mga_dev.clients) return;
    mga_dev.owner->engine->dma_service=NULL;mga_dev.owner->engine->dma_service_arg=NULL;
    (void)mga_mesa_irq_uninstall(mga_dev.device);   /* mga_do_cleanup_dma */
    mga_mesa_destroy(mga_dev.device);mga_dev.device=NULL;mga_dev.owner=NULL;
    irq_release();
}
static void *allocate(void *ctx,size_t bytes) {
    struct mga_client *m=ctx;return m->service->host.alloc(m->service->host.ctx,bytes);
}
static void release(void *ctx,void *p) {
    struct mga_client *m=ctx;m->service->host.free(m->service->host.ctx,p);
}
static int submit(void *ctx,const uint32_t *words,unsigned count,const void *vertices,unsigned bytes,const void *warp,unsigned code_bytes) {
    struct mga_client *m=ctx;
    if(count>16384/4 || bytes>65536 || code_bytes!=32768 || !m->physical || m->master ||
        (mm_pin_valid && !mm_pin_valid(&m->pin,m->service->generation))) return -EIO;
    if(mga_dev.retained) return -EBUSY;   /* fx-legacydrm round 6: never beside a running ring */
    memcpy(P2V(m->physical),warp,code_bytes);
    if(bytes) memcpy(P2V(m->physical+BUFFERS_OFFSET),vertices,bytes);
    memset(P2V(m->physical+RING_OFFSET),0,16384);
    memcpy(P2V(m->physical+RING_OFFSET),words,count*4u);
    __asm__ volatile("" ::: "memory");
    int e=matrox_dma_master(m->device->engine,true,&m->command);
    if(e) return e;
    m->master=true;
    e=matrox3d_mesa_submit(m->device,&m->config,m->module,words,count);
    if(m->device->engine->cpu_safe && !m->device->engine->quarantined) {
        int restore=matrox_dma_master(m->device->engine,false,&m->command);
        if(!restore) m->master=false;else e=restore;
    }
    return e;
}
/* --- fx-legacydrm round 6 (docs/design/mesa-drm-port.md L.12.2): the
 * retained primary DMA. Everything below runs inside the client's 3D
 * section (matrox3d_mesa_section: presenter held, drawing claim taken), the
 * display worker's poll included (under the render3d service reservation,
 * which also serialises every client request). --- */
static uint64_t now_us(struct mga_client *m) { return m->device->engine->io.now_us(m->device->engine->io.ctx); }
static uint32_t ring_read(void *ctx,unsigned reg) { struct mga_client *m=ctx;return dev_read(m->device->engine,reg); }
static void ring_write(void *ctx,unsigned reg,uint32_t v) { struct mga_client *m=ctx;dev_write(m->device->engine,reg,v); }
static void ring_write8(void *ctx,unsigned reg,uint8_t v) {
    struct mga_client *m=ctx;struct matrox_engine *e=m->device->engine;
    if(e->active) e->io.write8(e->io.ctx,reg,v);
}
/* The module's udelay: busy, with a presenter sleep for every elapsed
 * millisecond (upstream's mga_do_dma_flush waits up to usec_timeout for the
 * engine before each kick; L.8.1: waits release the presenter). */
static void ring_delay(void *ctx,unsigned us) {
    struct mga_client *m=ctx;
    static uint64_t slept;
    uint64_t start=now_us(m);
    while(now_us(m)-start<us) __asm__ volatile("" ::: "memory");
    if(now_us(m)-slept>=1000u) { if(fbdev_render3d_sleep) (void)fbdev_render3d_sleep();slept=now_us(m); }
}
static bool ring_valid(struct mga_client *m) {
    const struct matrox3d_device *d=m->device;
    return d->qualified && !d->lost && d->engine->active && !d->engine->quarantined && d->generation==m->service->generation;
}
/* One step of a bounded wait: the ring's wrap progress, the polled soft
 * trap of the irq-free path (the module's handler; none while installed),
 * then the presenter for a scheduler tick. */
static void ring_wait_step(struct mga_client *m) {
    struct matrox_engine *e=m->device->engine;
    (void)mga_ring_service(m->ring);
    if(e->dma_service) (void)e->dma_service(e->dma_service_arg);
    if(fbdev_render3d_sleep) (void)fbdev_render3d_sleep();
    else ring_delay(m,1000);
}
/* A2: the ring drained (wrap ends and queued words run, soft traps
 * serviced), the primary DMA's idle proof, the 2D owner's state restored,
 * bus mastering off. A failure is the owner's loss (fault inside
 * matrox3d_mesa_ring_end: quarantine, everything pinned). */
static int ring_release(struct mga_client *m) {
    if(!m || mga_dev.retained!=m) return 0;
    struct matrox_engine *engine=m->device->engine;
    int e=0;
    for(unsigned pass=0;!e && mga_ring_service(m->ring);pass++) {
        if(pass==4) { e=-ETIMEDOUT;break; }
        engine->dma_pending=true;
        e=matrox_engine_dma_sync(engine);
    }
    if(!e) e=matrox3d_mesa_ring_end(m->device,&m->config);
    else (void)matrox3d_mesa_ring_end(m->device,&m->config);   /* records the fault */
    if(e) { klog("[3d] matrox-mesa release result=%d",e);return e; }
    mga_ring_stop(m->ring);
    e=matrox_dma_master(engine,false,&m->command);
    if(!e) m->master=false;
    mga_dev.retained=NULL;
    return e;
}
/* The first request after a release: another client's ring given back,
 * the microcode in the WARP pages, bus mastering, the 2D owner's baseline
 * and WARP setup (matrox3d_mesa_ring_begin), then the module's DMA start. */
static int ring_ensure(struct mga_client *m) {
    if(mga_dev.retained==m) return 0;
    if(!ring_valid(m)) return -EIO;
    int e=mga_dev.retained?ring_release(mga_dev.retained):0;
    if(e) return e;
    uint32_t code_bytes=0;
    const void *code=mga_mesa_microcode(m->module,&code_bytes);
    if(!code || code_bytes!=WARP_BYTES || (mm_pin_valid && !mm_pin_valid(&m->pin,m->service->generation))) return -EIO;
    memcpy(P2V(m->physical),code,WARP_BYTES);
    __asm__ volatile("" ::: "memory");
    e=matrox_dma_master(m->device->engine,true,&m->command);
    if(e) return e;
    m->master=true;
    e=matrox3d_mesa_ring_begin(m->device,&m->config,m->module);
    if(!e) e=mga_ring_start(m->ring);
    if(e) {
        /* Nothing was kicked: the engine stayed idle; give bus mastering back
         * unless the owner was lost (then everything stays pinned). */
        klog("[3d] matrox-mesa ring start result=%d",e);
        if(m->device->engine->cpu_safe && !m->device->engine->quarantined &&
           !matrox_dma_master(m->device->engine,false,&m->command)) m->master=false;
        return e;
    }
    mga_dev.retained=m;
    return 0;
}
static int buffer_op(void *ctx,uint32_t *bus) {
    struct mga_client *m=ctx;
    int e=ring_ensure(m);if(e) return e;
    unsigned index;uint8_t *cpu;uint64_t start=now_us(m);
    while((e=mga_ring_buffer(m->ring,&index,bus,&cpu))==-EBUSY) {
        if(!ring_valid(m) || now_us(m)-start>=MGA_MESA_WAIT_US) return -EBUSY;
        ring_wait_step(m);
    }
    return e;
}
static int queue_op(void *ctx,const uint32_t *words,unsigned count,const void *vertices,unsigned bytes) {
    struct mga_client *m=ctx;
    int e=ring_ensure(m);if(e) return e;
    int index=-1;
    if(bytes) {
        unsigned slot;uint32_t bus;uint8_t *cpu;
        if(bytes>MGA_RING_BUFFER_BYTES) return -EINVAL;
        e=mga_ring_buffer(m->ring,&slot,&bus,&cpu);   /* the buffer the verifier reserved */
        if(e) return e;
        memcpy(cpu,vertices,bytes);
        __asm__ volatile("" ::: "memory");
        index=(int)slot;
    }
    uint64_t start=now_us(m);
    while((e=mga_ring_queue(m->ring,words,count,index))==-EBUSY) {
        if(!ring_valid(m) || now_us(m)-start>=MGA_MESA_WAIT_US) return -EBUSY;
        ring_wait_step(m);
    }
    if(!e) mga_dev.queued_us=now_us(m);
    return e;
}
static bool asynchronous(const struct mga_client *m) { return m->ring!=NULL; }
static int ring_section(struct mga_client *m) { return matrox3d_mesa_section(m->device,NULL); }
/* Leaving parks the claim while this client's ring runs; a lost owner, a
 * pending mode change or no retained ring leave it (a mode change after
 * the ring's release: L.8.1). */
static void ring_unsection(struct mga_client *m) {
    bool keep=mga_dev.retained && ring_valid(m);
    if(keep && fbdev_change_pending && fbdev_change_pending()) keep=!ring_release(mga_dev.retained) && mga_dev.retained;
    matrox3d_mesa_unsection(m->device,keep);
}
/* Before any path that enters the 2D/3D owner on its own (transfers,
 * presents, guards, close): a retained ring given back first. */
static int ring_drop(struct mga_client *m) {
    if(!mga_dev.retained) return 0;
    int e=ring_section(m);if(e) return e;
    e=ring_release(mga_dev.retained);
    matrox3d_mesa_unsection(m->device,false);
    return e;
}
/* WAIT_FENCE on the retained ring: the original mga_wait_fence answers
 * from the device's last_fence_retired. Its interrupt (or, irq-free, the
 * polled original handler) retires a fence when the primary DMA reaches its
 * SOFTRAP; the wait for that runs here, bounded, with presenter sleeps and
 * the ring's wrap progress, so the original wait finds it retired instead of
 * sleeping 3 s with the presenter held. Contained upstream gap: fence N is
 * mga_set_fence's next_fence_to_post before its increment (mga_state.c
 * 1054-1055) and its SOFTRAP raises last_fence_retired from N to N+1
 * (mga_irq.c 79), but mga_driver_fence_wait (mga_irq.c 128-131) is satisfied
 * once last_fence_retired reaches N, before fence N's own trap ran; Mesa's
 * glFinish (mgaioctl.c 493-495: SET_FENCE then WAIT_FENCE of that fence)
 * would return before its last batch. The wait here is for fence N's own
 * trap (last_fence_retired > N); the original answer follows unchanged. A
 * fence never posted, or not retired within the bound, is answered as
 * upstream answers (the last retired). */
static void fence_wait(struct mga_client *m,const void *data,uint32_t bytes) {
    uint32_t fence,posted,retired;
    if(!mga_dev.device || !mga_mesa_fence_request(data,bytes,&fence)) return;
    uint64_t start=now_us(m);
    for(;;) {
        mga_mesa_fence_state(mga_dev.device,&posted,&retired,NULL);
        if((int32_t)(retired-fence)>0 || (int32_t)(posted-fence)<=0) return;
        if(!ring_valid(m) || now_us(m)-start>=MGA_MESA_WAIT_US) return;
        ring_wait_step(m);
    }
}
/* The display worker's maintenance (drm_driver.poll, drm_reap, under the
 * service reservation): a parked ring idle for MGA_MESA_HOLD_US, or with a
 * mode change waiting, is released (A2) and its claim left. A refused
 * section is retried at the next poll. */
static int poll(void *p) {
    struct mga_client *m=p;
    if(!m || mga_dev.retained!=m || !m->device->ring_parked) return 0;
    bool change=fbdev_change_pending && fbdev_change_pending();
    if(!change && now_us(m)-mga_dev.queued_us<MGA_MESA_HOLD_US) return 0;
    int e=ring_section(m);if(e) return e==-EBUSY?0:e;
    e=ring_release(m);
    matrox3d_mesa_unsection(m->device,false);
    return e;
}
static void free_dma(struct mga_client *m) {
    if(!m->physical) return;
    if(m->pin.ticket && mm_unpin) (void)mm_unpin(&m->pin,m->pin.generation);
    for(unsigned i=0;i<DMA_PAGES;i++) mm_free(m->physical+i*4096,MM_DMA);
    m->service->ram_bytes-=DMA_BYTES;m->physical=0;
}
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *info,void **out) {
    struct matrox3d_device *d=s->device;
    if(!d || !d->qualified || !d->fullsize_qualified || d->lost || a->width>d->mode_width || a->height>d->mode_height ||
        a->format!=d->engine->fb.bpp || (a->format!=16 && a->format!=32) || (a->levels!=16 && a->levels!=24) || (a->format==16 && a->levels!=16)) return -EOPNOTSUPP;
    struct mga_mesa_config c={.chipset=d->g400?2u:1u,.width=a->width,.height=a->height,.color_bits=a->format,
        .depth_bits=a->levels,.heap_first=s->heap_first,.heap_bytes=s->heap_end-s->heap_first};
    c.color_pitch=(c.width*(c.color_bits/8)+31u)&~31u;
    c.depth_pitch=c.color_pitch/(c.color_bits/8)*(c.depth_bits==16?2u:4u);
    uint32_t surface=(c.color_pitch*c.height+4095u)&~4095u;
    uint32_t depth=(c.depth_pitch*c.height+4095u)&~4095u;
    c.front=c.heap_first+4096;c.back=c.front+surface+8192;c.depth=c.back+surface+8192;
    c.texture=c.depth+depth+8192;
    if(c.texture>s->heap_end || s->heap_end-c.texture<4096u+256u*1024u) return -ENOMEM;
    c.texture_bytes=(s->heap_end-c.texture-4096u)&~65535u;
    *info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=2,.chipset=c.chipset,.generation=s->generation,
        .width=c.width,.height=c.height,.color_bits=c.color_bits,.depth_bits=c.depth_bits,.heap_first=c.heap_first,.heap_bytes=c.heap_bytes,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,.texture=c.texture,.texture_bytes=c.texture_bytes,
        .aperture_pitch=8192,
        /* fx-d3d89 round 3 (abi.h CIUKI_DRM_INFO_PRESENT_PLANE): present_plane serves PRESENT_PLANE. */
        .flags=CIUKI_DRM_INFO_PRESENT_PLANE};
    *out=NULL;if(a->kind==CIUKI_DRM_QUERY) return 0;
    int e=s->backend->reserve ? s->backend->reserve(d) : 0;
    if(e) return e;
    struct mga_client *m=s->host.alloc(s->host.ctx,sizeof(*m));
    if(!m) { if(s->backend->unreserve) s->backend->unreserve(d);return -ENOMEM; }
    memset(m,0,sizeof(*m));m->service=s;m->device=d;m->config=c;
    if(s->ram_bytes>R3D_RAM_LIMIT-DMA_BYTES) {
        s->host.free(s->host.ctx,m);if(s->backend->unreserve) s->backend->unreserve(d);return -ENOMEM;
    }
    m->physical=pmm_alloc_contig(DMA_PAGES);
    if(!m->physical) {
        s->host.free(s->host.ctx,m);if(s->backend->unreserve) s->backend->unreserve(d);return -ENOMEM;
    }
    mm_claim(m->physical,DMA_PAGES,MM_DMA);s->ram_bytes+=DMA_BYTES;
    m->pin=(struct mm_pin){.generation=s->generation,.first_pfn=m->physical/4096,.pages=DMA_PAGES,
        .address_mask=UINT32_MAX,.alignment=256,.direction=MM_PIN_TO_DEVICE};
    e=mm_pin?mm_pin(&m->pin):0;
    m->config.warp_bus=m->physical;m->config.vertex_bus=m->physical+BUFFERS_OFFSET;m->config.primary_bus=m->physical+RING_OFFSET;
    if(!e) {
        /* fx-legacydrm round 6 (L.12.2): the retained primary DMA over the
         * client's pinned ring and buffers; the verifier reserves and queues. */
        const struct mga_ring_host rh={m,allocate,release,ring_read,ring_write,ring_write8,ring_delay};
        m->ring=mga_ring_create(&rh,c.chipset,P2V(m->physical+RING_OFFSET),m->physical+RING_OFFSET,
                                P2V(m->physical+BUFFERS_OFFSET),m->physical+BUFFERS_OFFSET);
        struct mga_mesa_host h={m,allocate,release,submit,m->ring?buffer_op:NULL,m->ring?queue_op:NULL};
        m->module=m->ring?mga_mesa_create(&h,&m->config):NULL;
        if(!m->module) e=-ENOMEM;
    }
    if(!e) e=device_get(s,d,c.chipset);
    if(!e) { m->attached=true;mga_mesa_attach(m->module,mga_dev.device); }
    if(!e) e=ring_drop(m);   /* fx-legacydrm round 6: another client's parked ring first */
    /* Scrub all private VRAM before exposing any attachment or texture. */
    uint32_t zeros[128]={0};
    for(unsigned plane=0;!e && plane<4;plane++) {
        uint32_t n=plane?c.width*c.height*(plane==3?(c.depth_bits==16?2u:4u):c.color_bits/8):c.texture_bytes;
        for(uint32_t at=0;!e && at<n;) {
            uint32_t bytes=n-at;if(bytes>sizeof(zeros)) bytes=sizeof(zeros);
            e=matrox3d_mesa_transfer(d,&c,plane+CIUKI_DRM_TEXTURE,at,zeros,bytes,true);at+=bytes;
            if(!e && !(at&65535u)) kpreempt_point();
        }
    }
    if(!e) e=matrox3d_mesa_guards(d,&c,true,false);
    if(e) {
        if(m->attached) device_put();mga_mesa_destroy(m->module);mga_ring_destroy(m->ring);
        free_dma(m);s->host.free(s->host.ctx,m);
        if(s->backend->unreserve) s->backend->unreserve(d);return e;
    }
    *out=m;return 0;
}
static int close_device(void *p) {
    if(!p) return 0;struct mga_client *m=p;
    if(m->service->busy || m->service->queued) return -EBUSY;
    /* fx-legacydrm round 6: a retained ring is given back (drained, idle
     * proof, 2D state, bus mastering off) before the guards and the pages. */
    int e=ring_drop(m);
    if(e) return e;
    if(m->master) return -EBUSY;
    e=m->service->backend->idle(m->device);
    if(!e) e=matrox3d_mesa_guards(m->device,&m->config,false,true);
    if(e) return e;
    mga_mesa_destroy(m->module);mga_ring_destroy(m->ring);
    if(m->attached) device_put();
    struct render3d_service *s=m->service;struct matrox3d_device *d=m->device;
    free_dma(m);s->host.free(s->host.ctx,m);
    if(s->backend->unreserve) s->backend->unreserve(d);return 0;
}
static int control(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct mga_client *m=p;if(a->format || a->sequence_lo || a->sequence_hi) return -EINVAL;
    if(!asynchronous(m)) return m->master?-EINVAL:mga_mesa_control(m->module,a->resource,data,bytes);
    /* fx-legacydrm round 6 (L.12.2): every request inside the client's
     * section; it parks while the ring runs. */
    int e=ring_section(m);if(e) return e;
    if(mga_mesa_is_wait_fence(a->resource)) fence_wait(m,data,bytes);
    e=mga_mesa_control(m->module,a->resource,data,bytes);
    ring_unsection(m);
    return e;
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    struct mga_client *m=p;
    int e=ring_drop(m);if(e) return e;   /* fx-legacydrm round 6 */
    if(m->master) return -EBUSY;
    return matrox3d_mesa_transfer(m->device,&m->config,region,at,data,bytes,write);
}
static int present(void *p,const struct fb_device *fb) {
    struct mga_client *m=p;
    /* fx-legacydrm round 6: PRESENT ends the frame's ring (drained, the 2D
     * owner's state back) before the 2D blit, so nothing queued writes the
     * scanout after it (L.8.1). */
    int e=ring_drop(m);if(e) return e;
    if(m->master) return -EBUSY;
    e=matrox3d_mesa_guards(m->device,&m->config,false,false);
    return e?e:matrox3d_mesa_present(m->device,&m->config,fb);
}
static int present_plane(void *p,const struct fb_device *fb,uint32_t plane) {
    struct mga_client *m=p;
    int e=ring_drop(m);if(e) return e;   /* fx-legacydrm round 6 */
    if(m->master) return -EBUSY;
    e=matrox3d_mesa_guards(m->device,&m->config,false,false);
    struct mga_mesa_config source=m->config;
    if(plane==CIUKI_DRM_BACK) { source.front=m->config.back;source.back=m->config.front; }
    return e?e:matrox3d_mesa_present(m->device,&source,fb);
}
/* fx-gpuhist round 24 (lead decision 4): PRESENT_WINDOW of a window
 * drawable's client (drm.c drm_present_window, boxes placed and clipped by
 * core/display_drawable.c): as present_plane, the retained ring given back
 * first (drained, its idle proof, the 2D owner's state: nothing queued
 * writes the scanout after the copy), the guards proven, then one BITBLT per
 * visible box of the named plane (matrox3d_mesa_present_rects, Linux v6.1
 * mga_state.c mga_dma_dispatch_swap per cliprect). No box: the ring's
 * release and the engine's idle proof alone (the desktop's finish). The
 * copy is synchronous, so R3D_WINDOW_RELEASE/ASYNC/REPAINT need nothing
 * else (FRONT is intact). A refused box set, plane or screen touched
 * nothing; an engine failure is the owner's fault (matrox3d.c fault), as
 * for present. */
static int present_window(void *p,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    struct mga_client *m=p;
    if(plane!=CIUKI_DRM_FRONT && plane!=CIUKI_DRM_BACK) return -EINVAL;
    if(!fb || drm_window_boxes_check(w,fb,m->config.width,m->config.height)) return -EINVAL;
    if(fb->generation!=m->device->generation || (fb->bpp!=m->config.color_bits && !matrox3d_mesa_convert_mode(&m->config,fb))) return -EACCES;
    int e=ring_drop(m);if(e) return e;
    if(m->master) return -EBUSY;
    e=matrox3d_mesa_guards(m->device,&m->config,false,false);
    if(e) return e;
    uint32_t rect[R3D_WINDOW_BOXES][6];
    unsigned count=drm_window_rects(w,rect);
    return matrox3d_mesa_present_rects(m->device,&m->config,fb,plane==CIUKI_DRM_BACK?m->config.back:m->config.front,rect,count);
}
/* fx-legacydrm: DRM_IOCTL_WAIT_VBLANK on the device's installed interrupt,
 * in the calling thread without the reservation (Linux DRM_UNLOCKED). */
static int wait_vblank(void *p,struct ciuki_drm_wait_vblank *w) {
    (void)p;
    if(!mga_dev.device || !mga_mesa_irq(mga_dev.device)) return -EOPNOTSUPP;
    struct dri1_wait_vblank v={w->type,w->sequence,0,0};
    int e=mga_mesa_wait_vblank(mga_dev.device,&v);
    *w=(struct ciuki_drm_wait_vblank){v.type,v.sequence,v.tval_sec,v.tval_usec};
    return e;
}
const struct drm_driver matrox_mesa_drm_driver={.id=2,.open=open_device,.close=close_device,.control=control,.transfer=transfer,.present=present,.present_plane=present_plane,
    .present_window=present_window /* fx-gpuhist round 24 */,.control_out=mga_mesa_reply_bytes,.wait_vblank=wait_vblank,.poll=poll};
