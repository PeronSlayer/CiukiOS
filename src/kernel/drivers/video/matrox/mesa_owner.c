/* SPDX-License-Identifier: MIT; static Mesa attached to the qualified owner. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include "matrox3d.h"
#include "mesa_drm.h"
#include "../drm/drm.h"
#include "../drm/dri1_irq_kernel.h"
#define DMA_BYTES (32768u+65536u+16384u)
#define DMA_PAGES (DMA_BYTES/4096u)
struct mga_client {
    struct render3d_service *service;
    struct matrox3d_device *device;
    struct mga_mesa_config config;
    struct mga_mesa_drm *module;
    struct mm_pin pin;
    uint32_t physical;
    uint16_t command;
    bool master,attached;
};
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
    const struct mga_mesa_host h={s->host.ctx,s->host.alloc,s->host.free,NULL};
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
    memcpy(P2V(m->physical),warp,code_bytes);
    if(bytes) memcpy(P2V(m->physical+32768),vertices,bytes);
    memset(P2V(m->physical+32768+65536),0,16384);
    memcpy(P2V(m->physical+32768+65536),words,count*4u);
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
        .aperture_pitch=8192};
    *out=NULL;if(a->kind==CIUKI_DRM_QUERY) return 0;
    struct mga_client *m=s->host.alloc(s->host.ctx,sizeof(*m));if(!m) return -ENOMEM;
    memset(m,0,sizeof(*m));m->service=s;m->device=d;m->config=c;
    if(s->ram_bytes>R3D_RAM_LIMIT-DMA_BYTES) { s->host.free(s->host.ctx,m);return -ENOMEM; }
    m->physical=pmm_alloc_contig(DMA_PAGES);
    if(!m->physical) { s->host.free(s->host.ctx,m);return -ENOMEM; }
    mm_claim(m->physical,DMA_PAGES,MM_DMA);s->ram_bytes+=DMA_BYTES;
    m->pin=(struct mm_pin){.generation=s->generation,.first_pfn=m->physical/4096,.pages=DMA_PAGES,
        .address_mask=UINT32_MAX,.alignment=256,.direction=MM_PIN_TO_DEVICE};
    int e=mm_pin?mm_pin(&m->pin):0;
    m->config.warp_bus=m->physical;m->config.vertex_bus=m->physical+32768;m->config.primary_bus=m->physical+32768+65536;
    if(!e) {
        struct mga_mesa_host h={m,allocate,release,submit};m->module=mga_mesa_create(&h,&m->config);
        if(!m->module) e=-ENOMEM;
    }
    if(!e) e=device_get(s,d,c.chipset);
    if(!e) { m->attached=true;mga_mesa_attach(m->module,mga_dev.device); }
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
    if(e) { if(m->attached) device_put();mga_mesa_destroy(m->module);free_dma(m);s->host.free(s->host.ctx,m);return e; }
    *out=m;return 0;
}
static int close_device(void *p) {
    if(!p) return 0;struct mga_client *m=p;
    if(m->service->busy || m->service->queued || m->master) return -EBUSY;
    int e=m->service->backend->idle(m->device);
    if(!e) e=matrox3d_mesa_guards(m->device,&m->config,false,true);
    if(e) return e;
    mga_mesa_destroy(m->module);
    if(m->attached) device_put();
    free_dma(m);m->service->host.free(m->service->host.ctx,m);return 0;
}
static int control(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct mga_client *m=p;if(a->format || a->sequence_lo || a->sequence_hi || m->master) return -EINVAL;
    return mga_mesa_control(m->module,a->resource,data,bytes);
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    struct mga_client *m=p;if(m->master) return -EBUSY;
    return matrox3d_mesa_transfer(m->device,&m->config,region,at,data,bytes,write);
}
static int present(void *p,const struct fb_device *fb) {
    struct mga_client *m=p;if(m->master) return -EBUSY;
    int e=matrox3d_mesa_guards(m->device,&m->config,false,false);
    return e?e:matrox3d_mesa_present(m->device,&m->config,fb);
}
static int present_plane(void *p,const struct fb_device *fb,uint32_t plane) {
    struct mga_client *m=p;if(m->master) return -EBUSY;
    int e=matrox3d_mesa_guards(m->device,&m->config,false,false);
    struct mga_mesa_config source=m->config;
    if(plane==CIUKI_DRM_BACK) { source.front=m->config.back;source.back=m->config.front; }
    return e?e:matrox3d_mesa_present(m->device,&source,fb);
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
    .control_out=mga_mesa_reply_bytes,.wait_vblank=wait_vblank};
