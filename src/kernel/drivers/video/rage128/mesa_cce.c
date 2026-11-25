/* SPDX-License-Identifier: MIT
 * Kernel personality for the complete Linux PCI GART and CCE lifecycle.
 * No PCI discovery, client addresses, Linux fd or user mappings. */
#include "mesa_cce.h"
#include "../drm/dri1_irq.h"
#define CIUKI_R128_DRM_PORT 1
#define CIUKI_R128_HW_PORT 1
#define r128_mesa r128_cce
#define r128_mesa_read r128_cce_mmio_read
#define r128_mesa_write r128_cce_mmio_write
#define r128_do_cce_idle r128_hw_do_cce_idle
#define r128_do_cleanup_cce r128_hw_do_cleanup_cce
#define r128_cce_init r128_hw_cce_init
#define r128_cce_start r128_hw_cce_start
#define r128_cce_stop r128_hw_cce_stop
#define r128_cce_reset r128_hw_cce_reset
#define r128_cce_idle r128_hw_cce_idle
#define r128_engine_reset r128_hw_engine_reset
#define r128_fullscreen r128_hw_fullscreen
#define r128_freelist_reset r128_hw_freelist_reset
/* fx-legacydrm round 4: the original r128_wait_ring of this transport; the
 * client verifier keeps its own staging r128_wait_ring (mesa_drm.c). */
#define r128_wait_ring r128_hw_wait_ring
#define drm_ati_pcigart_init r128_hw_ati_pcigart_init
#define drm_ati_pcigart_cleanup r128_hw_ati_pcigart_cleanup
#include "mesa_drm_port.h"
#include "../../../../../third_party/linux-dri1-drm/r128/r128_drv.h"
struct page { uint32_t phys; };
struct drm_sg_mem { void *virtual;unsigned long pages;struct page **pagelist;dma_addr_t *busaddr; };
struct dma_device { struct r128_cce *owner; };
struct pci_dev { struct dma_device dev; };
struct drm_dma_handle { uint32_t size,busaddr;void *vaddr; };
typedef struct drm_dma_handle drm_dma_handle_t;
struct r128_cce {
    struct r128_cce_host host;
    struct firmware firmware;
    struct drm_device device;
    struct pci_dev pci;
    struct drm_sg_mem sg;
    struct page pages[R128_CCE_DMA_BYTES/4096];
    struct page *pagelist[R128_CCE_DMA_BYTES/4096];
    dma_addr_t busaddr[R128_CCE_DMA_BYTES/4096];
    drm_local_map_t maps[4];
    drm_r128_sarea_t sarea;
    uint32_t physical,saved_chunk,saved_aperture;
    int aperture_installed;
    int error,started;
    /* fx-legacydrm round 3 (lead decision 6): between r128_cce_suspend and
     * r128_cce_resume; gen_int_cntl is the DDX's info->gen_int_cntl. */
    int suspended;
    uint32_t gen_int_cntl;
    /* fx-legacydrm round 4 (L.8.2): the DMA buffers of the original
     * freelist (dev->dma), the one client's drm_file (buf->file_priv once a
     * buffer was handed out, as r128_cce_get_buffers sets it), the buffer
     * reserved for the next queued request, and the last age queued. */
    struct drm_buf bufs[R128_CCE_BUFFERS];
    drm_r128_buf_priv_t buf_priv[R128_CCE_BUFFERS];
    struct drm_buf *buflist[R128_CCE_BUFFERS];
    struct drm_device_dma dma;
    struct drm_file file;
    struct drm_buf *reserved;
    uint32_t last_age;
    int aged;
};
_Static_assert(sizeof(struct r128_cce)+sizeof(drm_r128_private_t)+R128_CCE_DMA_BYTES+32768u<512u*1024u,"transport resident reservation");
uint32_t r128_cce_mmio_read(struct r128_cce *c,unsigned reg) {
    return c->host.io.read(c->host.io.ctx,reg);
}
void r128_cce_mmio_write(struct r128_cce *c,unsigned reg,uint32_t value) {
    if(!c->error) c->error=c->host.io.write(c->host.io.ctx,reg,value);
}
void r128_cce_mmio_write_byte(struct r128_cce *c,unsigned reg,uint8_t value) {
    if(!c->error)c->error=c->host.write_byte(c->host.io.ctx,reg,value);
}
static void *zalloc(struct drm_device *dev,size_t n) {
    struct r128_cce *c=dev->port;void *p=c->host.io.alloc(c->host.io.ctx,n);
    if(p) memset(p,0,n);return p;
}
static void dealloc(struct drm_device *dev,void *p) {
    struct r128_cce *c=dev->port;if(p)c->host.io.free(c->host.io.ctx,p);
}
static drm_local_map_t *findmap(struct drm_device *dev,uintptr_t at) {
    for(unsigned i=1;i<4;i++) if(dev->port->maps[i].offset==at) return &dev->port->maps[i];
    return NULL;
}
static void *dma_alloc(struct dma_device *dev,uint32_t bytes,uint32_t *bus,unsigned flags) {
    (void)flags;return dev->owner->host.dma_alloc(dev->owner->host.io.ctx,bytes,bus);
}
static void dma_free(struct dma_device *dev,uint32_t bytes,void *p,uint32_t bus) {
    dev->owner->host.dma_free(dev->owner->host.io.ctx,p,bytes,bus);
}
static dma_addr_t dma_map(struct dma_device *dev,struct page *page,unsigned at,unsigned bytes,unsigned direction) {
    (void)direction;struct r128_cce *c=dev->owner;
    if(at || bytes!=4096 || page<c->pages || page>=c->pages+R128_CCE_DMA_BYTES/4096) return 0;
    return page->phys;
}
static void delay(struct r128_cce *c,unsigned us) { c->host.delay_us(c->host.io.ctx,us); }
#undef kmalloc
#undef kfree
#undef udelay
#define kmalloc(n,f) zalloc(dev,(n))
#define kzalloc(n,f) zalloc(dev,(n))
#define kfree(p) dealloc(dev,(p))
#define udelay(n) delay(dev_priv->port,(n))
#define IS_ENABLED(n) 0
#define PAGE_SIZE 4096u
#define DMA_BIDIRECTIONAL 0
#define DMA_BIT_MASK(n) UINT32_MAX
#define to_pci_dev(p) ((struct pci_dev *)(p))
#define atomic_set(p,v) (*(p)=(v))
/* The pinned x86 PCI owner has a fixed 32-bit physical DMA aperture. */
#define dma_set_mask(d,m) ((void)(d),(m)!=UINT32_MAX)
#define dma_alloc_coherent(d,n,b,f) dma_alloc((d),(n),(b),(f))
#define dma_free_coherent(d,n,p,b) dma_free((d),(n),(p),(b))
#define dma_map_page(d,p,a,n,f) dma_map((d),(p),(a),(n),(f))
#define dma_mapping_error(d,a) ((void)(d),!(a))
#define dma_unmap_page(d,a,n,f) ((void)(d),(void)(a),(void)(n),(void)(f))
/* Only MAIN/PCI is admitted; these VRAM helpers are unreachable. */
#define memset_io(d,v,n) memset((d),(v),(n))
#define writel(v,p) (*(volatile uint32_t *)(p)=(v))
#define drm_legacy_getsarea(d) (&(d)->port->maps[0])
#define drm_legacy_findmap(d,a) findmap((d),(a))
/* fx-legacydrm: r128_do_cleanup_cce's "if (dev->irq_enabled)
 * drm_legacy_irq_uninstall(dev)" uninstalls the shared core's interrupt
 * (Linux v6.1.100 drm_irq.c 115-160); without one only the flag existed. */
static int r128_hw_irq_uninstall(struct drm_device *d);
#define drm_legacy_irq_uninstall(d) r128_hw_irq_uninstall(d)
static unsigned order_base_2(unsigned n) { unsigned bits=0;while((1u<<bits)<n)bits++;return bits; }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#include "../../../../../third_party/linux-dri1-drm/r128/ati_pcigart.c"
#include "../../../../../third_party/linux-dri1-drm/r128/r128_cce.c"
/* fx-legacydrm: the original r128_irq.c (Linux v6.1.100) on the shared DRI1
 * core: the CRTC vblank interrupt, its software counter vbl_received and
 * drm_handle_vblank. */
#define atomic_read(p) (*(volatile const int *)(p))
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define drm_handle_vblank(d,p) ((d)->vbl?dri1_handle_vblank((d)->vbl,(p)):false)
#include "../../../../../third_party/linux-dri1-drm/r128/r128_irq.c"
#pragma clang diagnostic pop

/* Upstream frees dev_private right after, whatever this returns: a refused
 * free_irq leaves only a gated member that no longer enters the module (the
 * core stops dispatching once r128_driver_irq_uninstall masked GEN_INT_CNTL);
 * the platform retries the removal in dri1_kernel_release. */
static int r128_hw_irq_uninstall(struct drm_device *d) {
    if(!d->vbl) { d->irq_enabled=0;return 0; }
    return dri1_irq_uninstall(d->vbl);
}
/* The hooks of Linux v6.1.100 r128_drv.c's struct drm_driver over the core;
 * ctx is the transport's struct drm_device. */
static void hook_irq_enabled(void *ctx,bool on) { ((struct drm_device *)ctx)->irq_enabled=on; }
static void hook_preinstall(void *ctx) { r128_driver_irq_preinstall(ctx); }
static int hook_postinstall(void *ctx) { return r128_driver_irq_postinstall(ctx); }
static void hook_uninstall(void *ctx) { r128_driver_irq_uninstall(ctx); }
/* Bounded failure (platform glue, not module logic): an all-ones
 * GEN_INT_STATUS (the 2D owner no longer valid, or the device gone) is not
 * this device's interrupt: the acknowledge could not be written, and the
 * shared chain's unclaimed-pass detection must be able to mask the line. */
static bool hook_handler(void *ctx) {
    struct drm_device *dev=ctx;drm_r128_private_t *dev_priv=dev->dev_private;
    if(!dev_priv || R128_READ(R128_GEN_INT_STATUS)==0xffffffffu)return false;
    return r128_driver_irq_handler(0,ctx)==IRQ_HANDLED;
}
static int hook_enable(void *ctx,unsigned pipe) { return r128_enable_vblank(ctx,pipe); }
static void hook_disable(void *ctx,unsigned pipe) { r128_disable_vblank(ctx,pipe); }
static uint32_t hook_counter(void *ctx,unsigned pipe) { return r128_get_vblank_counter(ctx,pipe); }
int r128_cce_irq_init(struct r128_cce *c,struct dri1_device *vbl,const struct dri1_platform *platform,unsigned slot) {
    if(!c || !c->started || c->error || !vbl || !platform || c->device.vbl) return -EINVAL;
    const struct dri1_driver hooks={.ctx=&c->device,.name="r128",.irq_enabled=hook_irq_enabled,
        .irq_preinstall=hook_preinstall,.irq_postinstall=hook_postinstall,.irq_uninstall=hook_uninstall,
        .irq_handler=hook_handler,.enable_vblank=hook_enable,.disable_vblank=hook_disable,
        .get_vblank_counter=hook_counter};
    /* r128_driver_load: drm_vblank_init(dev, 1); max_vblank_count stays 0
     * (vbl_received is a software count: one vblank an interrupt). */
    int e=dri1_init(vbl,&hooks,platform,slot,1);
    if(e) return e;
    c->device.vbl=vbl;return 0;
}
int r128_cce_irq_install(struct r128_cce *c,unsigned irq) {
    if(!c || !c->started || c->error || !c->device.vbl || !irq) return -EINVAL;
    int e=dri1_irq_install(c->device.vbl,irq);
    if(!e) return c->error;
    if(c->device.vbl->irq) { c->error=-EBUSY;return -EBUSY; }   /* free_irq refused: keep everything */
    c->device.vbl=NULL;return e;
}
int r128_cce_wait_vblank(struct r128_cce *c,struct dri1_wait_vblank *w) {
    if(!c || !c->started || !c->device.vbl) return -EOPNOTSUPP;
    return dri1_wait_vblank(c->device.vbl,w);
}
unsigned r128_cce_irq(const struct r128_cce *c) {
    return c && c->device.vbl && c->device.vbl->irq_enabled ? c->device.vbl->irq : 0u;
}

struct r128_cce *r128_cce_create(const struct r128_cce_host *h,const void *fw,size_t bytes) {
    if(!h || !h->io.alloc || !h->io.free || !h->io.read || !h->io.write || !h->io.idle ||
       !h->dma_alloc || !h->dma_free || !h->write_byte || !h->master || !h->barrier || !h->delay_us || !fw || bytes!=2048) return NULL;
    struct r128_cce *c=h->io.alloc(h->io.ctx,sizeof(*c));if(!c)return NULL;
    memset(c,0,sizeof(*c));c->host=*h;c->firmware=(struct firmware){fw,bytes};c->pci.dev.owner=c;
    c->device=(struct drm_device){.sg=&c->sg,.dev=&c->pci.dev,.port=c};
    c->sg.virtual=h->dma_alloc(h->io.ctx,R128_CCE_DMA_BYTES,&c->physical);
    if(!c->sg.virtual || !c->physical || (c->physical&4095u) || c->physical>UINT32_MAX-R128_CCE_DMA_BYTES) {
        if(c->sg.virtual) h->dma_free(h->io.ctx,c->sg.virtual,R128_CCE_DMA_BYTES,c->physical);
        h->io.free(h->io.ctx,c);return NULL;
    }
    memset(c->sg.virtual,0,R128_CCE_DMA_BYTES);
    c->sg.pages=R128_CCE_DMA_BYTES/4096;c->sg.pagelist=c->pagelist;c->sg.busaddr=c->busaddr;
    for(unsigned i=0;i<c->sg.pages;i++) { c->pages[i].phys=c->physical+i*4096;c->pagelist[i]=&c->pages[i]; }
    c->maps[0]=(drm_local_map_t){.handle=&c->sarea,.size=sizeof(c->sarea)};
    c->maps[1]=(drm_local_map_t){.offset=(uintptr_t)c->sg.virtual,.handle=c->sg.virtual,.size=R128_CCE_RING_BYTES};
    c->maps[2]=(drm_local_map_t){.offset=(uintptr_t)c->sg.virtual+R128_CCE_RING_BYTES,.size=4096};
    c->maps[3]=(drm_local_map_t){.offset=(uintptr_t)c->sg.virtual+R128_CCE_VERTEX_OFFSET,
        .size=R128_CCE_BUFFERS*R128_CCE_BUFFER_BYTES};
    /* fx-legacydrm round 4: the buffers drm_legacy_addbufs_sg would list. */
    for(unsigned i=0;i<R128_CCE_BUFFERS;i++) {
        c->bufs[i]=(struct drm_buf){.idx=(int)i,.total=R128_CCE_BUFFER_BYTES,.offset=i*R128_CCE_BUFFER_BYTES,
            .bus_address=R128_CCE_VERTEX_GPU+i*R128_CCE_BUFFER_BYTES,.dev_private=&c->buf_priv[i]};
        c->buflist[i]=&c->bufs[i];
    }
    c->dma=(struct drm_device_dma){c->buflist,(int)R128_CCE_BUFFERS};
    c->device.dma=&c->dma;
    return c;
}
int r128_cce_begin(struct r128_cce *c) {
    if(!c || c->started || c->error || c->device.dev_private) return -EINVAL;
    int e=c->host.io.idle(c->host.io.ctx);if(e)return e;
    e=c->host.master(c->host.io.ctx,0);if(e)return e;
    /* ATI section 2.6.6: force private PCI GART even on AGP-capable chips.
     * Save shared aperture routing and restore it only after DMA is disabled. */
    c->saved_chunk=r128_cce_mmio_read(c,0x0a18);
    c->saved_aperture=r128_cce_mmio_read(c,0x0178);
    if(c->saved_chunk==UINT32_MAX || c->saved_aperture==UINT32_MAX)return -EFAULT;
    c->aperture_installed=1;
    r128_cce_mmio_write(c,0x0a18,c->saved_chunk|0x00e00000u);
    r128_cce_mmio_write(c,0x0178,R128_AGP_OFFSET);
    if(c->error)return c->error;
    /* The MMIO map is private metadata; original init resolves its token. */
    drm_r128_init_t i={.is_pci=1,.usec_timeout=20000,.cce_mode=R128_PM4_64BM_64VCBM_64INDBM,
        .ring_size=R128_CCE_RING_BYTES,.ring_offset=c->maps[1].offset,.ring_rptr_offset=c->maps[2].offset,
        .buffers_offset=c->maps[3].offset,.mmio_offset=c->maps[2].offset};
    e=r128_do_init_cce(&c->device,&i);
    if(e || c->error) return e?e:c->error;
    drm_r128_private_t *p=c->device.dev_private;
    /* Flush table/page stores before any bus-master command can run. */
    c->host.barrier(c->host.io.ctx);
    e=r128_do_wait_for_idle(p);if(e)return e;
    e=c->host.master(c->host.io.ctx,1);if(e)return e;
    r128_do_cce_start(p);if(c->error)return c->error;
    r128_do_cce_stop(p);if(c->error)return c->error;
    c->started=1;return 0;
}
int r128_cce_wait_private(struct r128_cce *c) {
    if(!c || c->error)return c?c->error:-EINVAL;
    if(c->suspended) return 0;   /* stopped and idle before the suspend */
    if(!c->started || !((drm_r128_private_t *)c->device.dev_private)->cce_running) return c->host.io.idle(c->host.io.ctx);
    int e=r128_hw_cce_idle(&c->device,NULL,NULL);
    return e?e:c->error;
}
int r128_cce_submit_private(struct r128_cce *c,const uint32_t *words,unsigned n,const void *vertices,unsigned bytes) {
    if(!c || !c->started || !words || !n || n>=R128_CCE_RING_BYTES/4 ||
       bytes>16384 || (bytes && !vertices))return -EINVAL;
    if(c->suspended) return -EAGAIN;   /* the DRI lock of the DDX's LeaveVT */
    /* Callers pass the verifier's completed private staging only. Nothing is
     * published until its entire request has passed preflight/emission. */
    int e=r128_cce_wait_private(c);if(e)return e;
    drm_r128_private_t *p=c->device.dev_private;
    if(bytes)memcpy((uint8_t *)c->sg.virtual+R128_CCE_VERTEX_OFFSET,vertices,bytes);
    for(unsigned j=0;j<n;j++) { p->ring.start[p->ring.tail]=words[j];p->ring.tail=(p->ring.tail+1)&p->ring.tail_mask; }
    /* Original ADVANCE_RING workaround: early silicon prefetches 32 dwords
     * beyond the ring end before wrapping. The reserved page holds the mirror. */
    memcpy(p->ring.end,p->ring.start,32u*sizeof(uint32_t));
    c->host.barrier(c->host.io.ctx);
    r128_do_cce_start(p);if(c->error)return c->error;
    r128_cce_mmio_write(c,R128_PM4_BUFFER_DL_WPTR,p->ring.tail);
    e=r128_cce_wait_private(c);if(e)return e;
    r128_do_cce_stop(p);return c->error;
}
/* fx-legacydrm round 4 (lead decision 1; mesa-drm-port.md L.7.4, L.8.2):
 * the asynchronous path. The CCE keeps running between requests (A1); the
 * request's buffer comes from the original r128_freelist_get (A3); the ring
 * is written with the module's own macros after the module's ring-space
 * wait (A6), whose timeout upstream's BEGIN_RING ignores (its FIXME): here
 * it refuses the request before a word is written (A7). */
int r128_cce_buffer(struct r128_cce *c,uint32_t *bus) {
    if(!c || !bus || !c->started || c->error) return c && c->error?c->error:-EINVAL;
    if(c->suspended) return -EAGAIN;
    if(!c->reserved) {
        struct drm_buf *b=r128_freelist_get(&c->device);
        if(c->error) return c->error;
        if(!b) return -EBUSY;   /* r128_cce_get_buffers: -EAGAIN to the client, who retries */
        c->reserved=b;
    }
    *bus=c->reserved->bus_address;return 0;
}
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
int r128_cce_queue(struct r128_cce *c,const uint32_t *words,unsigned n,const void *vertices,unsigned bytes,uint32_t age) {
    if(!c || !c->started || c->error || !words || !n || n>=R128_CCE_RING_BYTES/4-1 ||
       bytes>R128_CCE_BUFFER_BYTES || (bytes && (!vertices || !c->reserved))) return c && c->error?c->error:-EINVAL;
    if(c->suspended) return -EAGAIN;   /* the DRI lock of the DDX's LeaveVT */
    drm_r128_private_t *dev_priv=c->device.dev_private;
    if(!dev_priv->cce_running) {
        r128_do_cce_start(dev_priv);
        if(c->error) return c->error;
    }
    /* One dword more than the request: r128_wait_ring(n) accepts space == n
     * and BEGIN_RING then fills the ring exactly, leaving tail == head, an
     * empty ring to the CCE (every unconsumed command lost; upstream's small
     * requests rarely meet it, a stalled engine does). The tail never
     * reaches the head here. */
    if(dev_priv->ring.space<=(n+1)*sizeof(u32)) {
        COMMIT_RING();
        int e=r128_hw_wait_ring(dev_priv,(n+1)*sizeof(u32));
        if(c->error) return c->error;
        if(e) return e;
    }
    struct drm_buf *buf=bytes?c->reserved:NULL;
    if(buf) {
        /* VB_AGE_TEST_WITH_RETURN in the verifier idled the engine and
         * restarted last_dispatch at 0: the original r128_freelist_reset,
         * as the same module instance runs it there. */
        if(c->aged && age<c->last_age) r128_hw_freelist_reset(&c->device);
        memcpy((uint8_t *)c->sg.virtual+R128_CCE_VERTEX_OFFSET+buf->offset,vertices,bytes);
    }
    RING_LOCALS;
    BEGIN_RING(n);
    for(unsigned j=0;j<n;j++) OUT_RING(words[j]);
    ADVANCE_RING();
    if(buf) {
        drm_r128_buf_priv_t *buf_priv=buf->dev_private;
        buf->file_priv=&c->file;buf->pending=1;buf->used=0;buf_priv->age=age;
        c->reserved=NULL;c->last_age=age;c->aged=1;
    }
    /* Vertex and table stores visible before the CCE fetches (x86 WB). */
    c->host.barrier(c->host.io.ctx);
    COMMIT_RING();
    return c->error;
}
#pragma clang diagnostic pop
int r128_cce_release(struct r128_cce *c) {
    if(!c || !c->started || c->error) return c && c->error?c->error:-EINVAL;
    drm_r128_private_t *p=c->device.dev_private;
    if(c->suspended || !p->cce_running) return 0;
    /* r128_cce_stop's flush, idle and stop, without its engine reset: the
     * same end as every synchronous submission (start, write, idle, stop);
     * the ring pointers and ages continue at the next start. */
    r128_do_cce_flush(p);
    int e=c->error?c->error:r128_do_cce_idle(p);
    if(e) return e;
    r128_do_cce_stop(p);
    return c->error;
}
int r128_cce_ages(struct r128_cce *c,uint32_t *frame,uint32_t *dispatch) {
    if(!c || !frame || !dispatch || !c->started || c->error) return c && c->error?c->error:-EINVAL;
    *frame=r128_cce_mmio_read(c,R128_LAST_FRAME_REG);
    *dispatch=r128_cce_mmio_read(c,R128_LAST_DISPATCH_REG);
    return 0;
}
bool r128_cce_running(const struct r128_cce *c) {
    return c && c->started && c->device.dev_private && ((drm_r128_private_t *)c->device.dev_private)->cce_running;
}
/* fx-legacydrm round 3 (lead decision 6, "follow upstream"): the client
 * stays open across a suspend. Linux v6.1.100 r128_drv.c has no suspend or
 * resume hook: the X.Org DDX (xf86-video-r128 6.12.1) stops the CCE at
 * LeaveVT (r128_driver.c 2843-2856: DRILock, R128CCEStop = DRM_R128_CCE_STOP
 * with flush and idle, r128_accel.c 264-304) and at EnterVT writes back the
 * GEN_INT_CNTL it read after drmCtlInstHandler (2822-2827, r128_dri.c
 * 714-735) and starts the CCE. A power loss also clears what the module
 * programmed once at R128_INIT (microcode RAM, PCI GART page, ring base and
 * pointers, bus mastering): resume runs the hardware steps of the original
 * r128_do_init_cce in its own order (r128_cce.c 586-605: R128_PCI_GART_PAGE,
 * r128_cce_init_ring_buffer, r128_cce_load_microcode, r128_do_engine_reset,
 * and the LAST_FRAME/LAST_DISPATCH writes before them), the platform's
 * aperture routing of r128_cce_begin first. The synchronous transport starts
 * the CCE per submission, so the DDX's CCE_START is the next submission's. */
int r128_cce_suspend(struct r128_cce *c) {
    if(!c || !c->started || c->error || c->suspended) return -EINVAL;
    int e=r128_cce_wait_private(c);if(e) return e;
    drm_r128_private_t *p=c->device.dev_private;
    if(p->cce_running) {
        drm_r128_cce_stop_t stop={.flush=1,.idle=1};
        e=r128_hw_cce_stop(&c->device,&stop,NULL);if(e) return e;
    }
    c->gen_int_cntl=r128_cce_mmio_read(c,R128_GEN_INT_CNTL);
    if(c->error) return c->error;
    c->suspended=1;return 0;
}
int r128_cce_resume(struct r128_cce *c) {
    if(!c || !c->started || c->error || !c->suspended) return -EINVAL;
    drm_r128_private_t *dev_priv=c->device.dev_private;
    int e=c->host.master(c->host.io.ctx,0);if(e) return e;
    r128_cce_mmio_write(c,0x0a18,c->saved_chunk|0x00e00000u);
    r128_cce_mmio_write(c,0x0178,R128_AGP_OFFSET);
    R128_WRITE(R128_LAST_FRAME_REG,dev_priv->sarea_priv->last_frame);
    R128_WRITE(R128_LAST_DISPATCH_REG,dev_priv->sarea_priv->last_dispatch);
    R128_WRITE(R128_PCI_GART_PAGE,dev_priv->gart_info.bus_addr);
    r128_cce_init_ring_buffer(&c->device,dev_priv);
    e=r128_cce_load_microcode(dev_priv);
    if(!e) e=r128_do_engine_reset(&c->device);
    if(!e) e=c->error;
    if(e) return e;
    c->host.barrier(c->host.io.ctx);
    e=c->host.master(c->host.io.ctx,1);if(e) return e;
    /* R128EnterVT: "Need to make sure interrupts are enabled". */
    R128_WRITE(R128_GEN_INT_CNTL,c->gen_int_cntl);
    if(c->error) return c->error;
    c->suspended=0;return 0;
}
int r128_cce_destroy_private(struct r128_cce *c) {
    if(!c)return 0;
    int e=r128_cce_wait_private(c);if(e)return e;
    if(c->device.dev_private) {
        drm_r128_cce_stop_t stop={.flush=1,.idle=1};
        e=r128_hw_cce_stop(&c->device,&stop,NULL);if(e || c->error)return e?e:c->error;
        /* The owner disables PCI bus mastering before freeing any backing. */
        e=c->host.master(c->host.io.ctx,0);if(e)return e;
        r128_cce_mmio_write(c,R128_PCI_GART_PAGE,1);
        if(c->error)return c->error;
        r128_hw_do_cleanup_cce(&c->device);
    }
    if(c->aperture_installed) {
        r128_cce_mmio_write(c,0x0178,c->saved_aperture);
        r128_cce_mmio_write(c,0x0a18,c->saved_chunk);
        if(c->error)return c->error;
    }
    c->host.dma_free(c->host.io.ctx,c->sg.virtual,R128_CCE_DMA_BYTES,c->physical);
    c->host.io.free(c->host.io.ctx,c);return 0;
}
