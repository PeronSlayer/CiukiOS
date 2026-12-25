/* SPDX-License-Identifier: MIT
 * Platform glue extending the qualified 2D display owner. The dispatcher owns
 * process/lease exclusion. Only this file allocates physical DMA backing. */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/fbdev.h>
#include <ciuki/folder_path.h>
#include "../../../fs/vfs.h"
#include "rage128.h"
#include "rage3d.h"
#include "mesa_cce.h"
#include "mesa_convert.h"
#include "../drm/drm.h"
#include "../drm/dri1_irq_kernel.h"
static struct {
    struct r128_mesa_owner owner;
    struct r1283d_device device;
    struct r128_engine *engine;
    struct render3d_service *service;
    struct r128_cce *cce;
    volatile uint8_t *linear;
    void *window;
    uint32_t capacity;
    int claim;
    gen_t claim_generation;
    struct { void *pointer;uint32_t physical,bytes;struct mm_pin pin; } dma[2];
    uint8_t firmware[2048];
    bool firmware_loaded,reserved,lost;
    /* fx-legacydrm: the module's interrupt (shared DRI1 core, kernel slot
     * DRI1_DISPLAY_SLOT); claimed while the line's registry claim is held. */
    struct dri1_device vbl;
    bool irq_claimed;
    /* fx-legacydrm round 3: between r128_mesa_owner_power(false) and (true). */
    bool suspended;
    uint32_t power_saved[19];
    /* fx-legacydrm round 4 (lead decision 1; mesa-drm-port.md L.7.4, L.8.2):
     * the retained claim. retained: the CCE runs the client's queued work
     * and the 2D owner's shared registers wait in retained_saved (A1);
     * parked: the client's fbdev claim is kept between its requests
     * (fbdev_render3d_park, the Savage model); queued_us: the last request,
     * for the display worker's hold. */
    bool retained,parked;
    uint32_t retained_saved[19];
    uint64_t queued_us;
    /* fx-legacydrm round 5 (L.10, L.11): the open client was laid out for
     * page flipping (initialize with c->flip), until the CCE's teardown. */
    bool flip_open;
    /* fx-legacydrm round 6 (R5-6; L.12.1): the plane the module's last
     * queued flip shows (card offset, 0: row 0), its frame age, and whether
     * the hardware's LAST_FRAME_REG has passed it (fbdev told both). */
    uint32_t shown_offset,shown_frame;
    bool shown_settled;
} platform={.claim=-1};
/* fx-legacydrm round 4: the hold of a drained parked claim before the display
 * worker releases it, Savage's SAVAGE3D_MESA_HOLD_US (fx-q3mesa3), and the
 * bound of a buffer or frame wait (A7; Mesa itself retries R128_TIMEOUT 2048
 * times, r128_ioctl.c 48, each a 20 ms freelist pass in the module). */
#define R128_MESA_HOLD_US 20000u
#define R128_MESA_WAIT_US 2000000u
/* drivers/fbdev.c; weak for the fixtures that model no mode change or no
 * presenter sleep. */
extern bool fbdev_change_pending(void) __attribute__((weak));
extern int fbdev_render3d_sleep(void) __attribute__((weak));
/* fx-legacydrm round 6 (R5-6): weak for the fixtures without the display's
 * page tracking. */
extern void fbdev_render3d_scanout(uint32_t,bool) __attribute__((weak));
extern bool fbdev_render3d_pointer_owed(void) __attribute__((weak));
#define R128_DRI1_OWNER "rage128-dri1"
/* fx-legacydrm: the line's claim goes after the original r128_do_cleanup_cce
 * uninstalled the interrupt (r128_cce_destroy_private), or a failed install. */
static void irq_release(void) {
    if(!platform.irq_claimed)return;
    (void)dri1_kernel_bind(DRI1_DISPLAY_SLOT,NULL);
    int e=dri1_kernel_release(DRI1_DISPLAY_SLOT);
    if(e)klog("[3d] rage128-mesa irq release result=%d",e);else platform.irq_claimed=false;
    platform.owner.irq=0;
}
/* fx-legacydrm: drmCtlInstHandler of the X.Org DDX after R128_INIT
 * (xf86-video-r128 6.12.1 r128_dri.c R128DRIIrqInit): the original
 * r128_driver_irq_preinstall/postinstall on the shared PCI line. Without a
 * firmware-proven level route, or on any failure, the module keeps its
 * no-IRQ path, as the DDX continues when drmCtlInstHandler fails. */
static void irq_install(void) {
    platform.owner.irq=0;
    const struct pci_func *pci=display_driver_owner();
    if(!pci || !platform.cce)return;
    int line=dri1_kernel_claim(DRI1_DISPLAY_SLOT,pci,R128_DRI1_OWNER),e=line<0?line:0;
    if(!e) {
        platform.irq_claimed=true;
        e=r128_cce_irq_init(platform.cce,&platform.vbl,&dri1_kernel_platform,DRI1_DISPLAY_SLOT);
        if(!e)e=dri1_kernel_bind(DRI1_DISPLAY_SLOT,&platform.vbl);
        if(!e)e=r128_cce_irq_install(platform.cce,(unsigned)line);
    }
    klog("[3d] rage128-mesa irq pin=%u line=%d result=%d",pci->irq_pin,line,e);
    if(!e){platform.owner.irq=(uint32_t)line;return;}
    if(line>0 && platform.vbl.irq==(unsigned)line)return;   /* free_irq refused: member, claim and CCE kept */
    irq_release();
}
static int wait_vblank(void *ctx,struct dri1_wait_vblank *w) {
    (void)ctx;return platform.cce?r128_cce_wait_vblank(platform.cce,w):-EOPNOTSUPP;
}
static bool valid(void) {
    return platform.engine && platform.engine->io.valid(platform.engine->io.ctx) &&
        platform.engine->fb.generation==platform.owner.generation;
}
static uint32_t read_register(void *ctx,unsigned reg) {
    (void)ctx;if(!valid() || reg>=R128_MMIO_BYTES || (reg&3u))return UINT32_MAX;
    return platform.engine->io.read(platform.engine->io.ctx,reg);
}
static int write_register(void *ctx,unsigned reg,uint32_t value) {
    (void)ctx;if(!valid() || reg>=R128_MMIO_BYTES || (reg&3u))return -ENODEV;
    platform.engine->io.write(platform.engine->io.ctx,reg,value);return 0;
}
static int engine_idle(void *ctx) {
    (void)ctx;if(!valid())return -ENODEV;
    return r128_engine_idle_2d(platform.engine);
}
static void *allocate(void *ctx,size_t bytes) {
    (void)ctx;if(!bytes || bytes>512u*1024u-16)return NULL;
    uint32_t *p=desktop_buffer_alloc((uint32_t)bytes+16,MM_IO_REQUEST);
    if(p){*p=(uint32_t)bytes+16;return p+4;}return NULL;
}
static void deallocate(void *ctx,void *pointer) {
    (void)ctx;if(pointer){uint32_t *p=(uint32_t *)pointer-4;desktop_buffer_free(p,*p,MM_IO_REQUEST);}
}
static void *dma_allocate(void *ctx,uint32_t bytes,uint32_t *physical) {
    (void)ctx;if(!bytes || (bytes&4095u) || bytes>R128_CCE_DMA_BYTES)return NULL;
    unsigned slot=0;while(slot<2 && platform.dma[slot].pointer)slot++;
    if(slot==2 || !mm_pin || !mm_unpin)return NULL;
    uint32_t p=pmm_alloc_contig(bytes/PAGE_SIZE);if(!p)return NULL;
    if((uint64_t)p+bytes>0x40000000ull || !vmm_cache_alias_ok(p,bytes,0))goto fail;
    for(unsigned i=0;i<bytes/PAGE_SIZE;i++) {
        uint32_t phys=p+i*PAGE_SIZE,pte=vmm_kernel_pte((uint32_t)(uintptr_t)P2V(phys));
        if((pte&~4095u)!=phys || (pte&(PTE_P|PTE_W|PTE_U))!=(PTE_P|PTE_W))goto fail;
    }
    mm_claim(p,bytes/PAGE_SIZE,MM_DMA);
    struct mm_pin pin={.generation=platform.owner.generation,.first_pfn=p/PAGE_SIZE,.pages=bytes/PAGE_SIZE,
        .address_mask=UINT32_MAX,.alignment=PAGE_SIZE,.direction=MM_PIN_BIDIRECTIONAL};
    if(mm_pin(&pin)){mm_release(p,bytes/PAGE_SIZE,MM_DMA);goto fail;}
    platform.dma[slot].pointer=P2V(p);platform.dma[slot].physical=p;platform.dma[slot].bytes=bytes;platform.dma[slot].pin=pin;
    *physical=p;return P2V(p);
fail:
    for(unsigned i=0;i<bytes/PAGE_SIZE;i++)pmm_free(p+i*PAGE_SIZE);
    return NULL;
}
static void dma_release(void *ctx,void *pointer,uint32_t bytes,uint32_t physical) {
    (void)ctx;
    for(unsigned slot=0;slot<2;slot++) if(platform.dma[slot].pointer==pointer &&
        platform.dma[slot].physical==physical && platform.dma[slot].bytes==bytes) {
        if(mm_unpin(&platform.dma[slot].pin,platform.owner.generation)){platform.lost=true;return;}
        for(unsigned i=0;i<bytes/PAGE_SIZE;i++)mm_free(physical+i*PAGE_SIZE,MM_DMA);
        memset(&platform.dma[slot],0,sizeof(platform.dma[slot]));return;
    }
    platform.lost=true;
}
static void barrier(void *ctx) {
    (void)ctx;/* x86 PCI is coherent; serialize WB table/page stores before MMIO. */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}
static void delay_us(void *ctx,unsigned us) {
    (void)ctx;uint64_t start=platform.engine->io.now(platform.engine->io.ctx);
    /* Both a time bound and iteration bound: a stopped host clock cannot hang. */
    for(unsigned i=0;i<4096 && platform.engine->io.now(platform.engine->io.ctx)-start<us;i++)
        __asm__ volatile("pause" ::: "memory");
}
static int write_byte(void *ctx,unsigned reg,uint8_t value) { (void)ctx;return valid()?r128_mesa_display_write_byte(reg,value):-ENODEV; }
static int master(void *ctx,int enabled) { (void)ctx;return r128_mesa_display_master(enabled); }
static int wait_private(void *ctx) {
    (void)ctx;return platform.cce?r128_cce_wait_private(platform.cce):engine_idle(NULL);
}
static void lost(void) {
    platform.lost=true;platform.owner.ready=0;
    if(platform.engine){platform.engine->cpu_safe=false;r128_quarantine(platform.engine,"mesa_cce_failure");}
    if(platform.service){platform.service->quarantined=true;platform.service->admission=false;}
}
void r128_mesa_owner_lost(void *ctx) { (void)ctx;lost(); }
static int memory(void *ctx,uint32_t at,void *data,uint32_t bytes,int write) {
    (void)ctx;struct render3d_extent h=platform.device.heap;
    if(!valid() || !platform.linear || at<h.first || bytes>h.bytes || at-h.first>h.bytes-bytes)return -EINVAL;
    int e=wait_private(NULL);if(e){lost();return e;}
    volatile uint8_t *p=platform.linear+at-h.first;uint8_t *d=data;
    if(write)for(unsigned i=0;i<bytes;i++)p[i]=d[i];else for(unsigned i=0;i<bytes;i++)d[i]=p[i];
    platform.engine->io.drain(platform.engine->io.ctx);return 0;
}
/* CCE's 2D blits share these registers with the existing rectangle engine. */
static const unsigned shared_registers[]={0x1a00,0x146c,0x16cc,0x16c0,0x1640,0x1644,0x1648,0x164c,
    0x16e0,0x16e4,0x16e8,0x16ec,0x16f0,0x1660,0x16c4,0x1428,0x142c,0x1430,0x1434};
static uint64_t now_us(void) { return platform.engine->io.now(platform.engine->io.ctx); }
/* One step of a bounded wait inside a 3D section: the presenter is released
 * for a scheduler tick (fbdev_render3d_sleep), the claim kept. */
static void wait_step(void) {
    if(fbdev_render3d_sleep)(void)fbdev_render3d_sleep();
    else delay_us(NULL,1000);
}
/* fx-legacydrm round 4 (L.8.2): the transport's asynchronous operations
 * (mesa_drm.h buffer/queue/ages), inside the client's 3D section. The first
 * request after a release saves the shared 2D registers and the CCE starts;
 * it then keeps running between requests (A1) until release(). */
static int queue(void *ctx,const uint32_t *words,unsigned n,const void *vertices,unsigned bytes,uint32_t age) {
    (void)ctx;if(!platform.cce || !valid() || platform.lost)return -EACCES;
    if(platform.suspended)return -EAGAIN;   /* never reached: the power pass refuses 3D sections */
    if(!platform.retained) {
        for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)platform.retained_saved[i]=read_register(NULL,shared_registers[i]);
        platform.engine->cpu_safe=false;platform.retained=true;
    }
    int e=r128_cce_queue(platform.cce,words,n,vertices,bytes,age);
    if(e){lost();return e;}
    platform.queued_us=now_us();return 0;
}
/* r128_freelist_get passes of the module's usec_timeout, a presenter sleep
 * between them, as Mesa's r128GetBufferLocked retries drmDMA. A buffer the
 * hardware never frees within the bound is a hung engine: the owner's loss. */
static int buffer(void *ctx,uint32_t *bus) {
    (void)ctx;if(!platform.cce || !valid() || platform.lost)return -EACCES;
    uint64_t start=now_us();int e;
    while((e=r128_cce_buffer(platform.cce,bus))==-EBUSY && valid() && now_us()-start<R128_MESA_WAIT_US)wait_step();
    if(e && e!=-EAGAIN)lost();
    return e;
}
/* The hardware's ages; with outstanding < UINT32_MAX, first the bounded
 * wait Mesa's r128WaitForFrameCompletion makes on LAST_FRAME_REG. */
static int ages(void *ctx,uint32_t frame,uint32_t outstanding,uint32_t *hw_frame,uint32_t *hw_dispatch) {
    (void)ctx;if(!platform.cce || !valid() || platform.lost)return -EACCES;
    uint64_t start=now_us();
    for(;;) {
        int e=r128_cce_ages(platform.cce,hw_frame,hw_dispatch);
        if(e){lost();return e;}
        if(frame-*hw_frame<=outstanding)return 0;
        if(!valid() || now_us()-start>=R128_MESA_WAIT_US){lost();return -EBUSY;}
        wait_step();
    }
}
/* fx-legacydrm round 6 (R5-6; L.12.1): the shown plane is settled once the
 * hardware's LAST_FRAME_REG reached its flip's frame. */
static void shown_settle(void) {
    if(!platform.shown_offset || platform.shown_settled)return;
    platform.shown_settled=true;
    if(fbdev_render3d_scanout)fbdev_render3d_scanout(platform.shown_offset,true);
}
static bool shown_passed(void) {
    uint32_t frame=0,dispatch=0;
    return platform.cce && !r128_cce_ages(platform.cce,&frame,&dispatch) &&
        (int32_t)(frame-platform.shown_frame)>=0;
}
/* The owner's op (mesa_owner.c shown), inside the client's section after a
 * flipping client's request, and with offset 0 after its flip cleanup. */
static void shown_op(void *ctx,uint32_t offset,uint32_t frame) {
    (void)ctx;
    if(offset==platform.shown_offset && frame==platform.shown_frame)return;
    platform.shown_offset=offset;platform.shown_frame=frame;platform.shown_settled=!offset;
    if(offset && (!platform.retained || shown_passed()))platform.shown_settled=true;   /* synchronous, or already run */
    if(fbdev_render3d_scanout)fbdev_render3d_scanout(offset,platform.shown_settled);
}
/* Before a parked claim: the lease's software pointer waits for the queued
 * flip (fbdev_render3d_pointer_owed), so the wait for its frame (bounded,
 * the owner's loss beyond R128_MESA_WAIT_US, as ages) is paid only while a
 * software pointer is shown over a flipping client. */
static void shown_wait(void) {
    if(!platform.shown_offset || platform.shown_settled || !fbdev_render3d_pointer_owed ||
       !fbdev_render3d_pointer_owed())return;
    uint64_t start=now_us();
    while(!shown_passed()) {
        if(!valid() || platform.lost || now_us()-start>=R128_MESA_WAIT_US){lost();return;}
        wait_step();
    }
    shown_settle();
}
/* A2: the module's flush, idle and stop, the 2D owner's registers back, its
 * engine idle. Presenter held (the client's section). fx-xddxinteg round 2:
 * with the CCE stopped and the register set restored, the DDX owner's
 * reclaim (docs/design/r128-ddx-port.md), as after a synchronous submit. */
static int release(void) {
    if(!platform.retained)return 0;
    if(!platform.cce || !valid() || platform.lost)return -EACCES;
    int e=r128_cce_release(platform.cce);
    for(unsigned i=0;!e && i<ARRAY_SIZE(shared_registers);i++)e=write_register(NULL,shared_registers[i],platform.retained_saved[i]);
    if(!e && platform.engine->ddx_reclaim)e=platform.engine->ddx_reclaim(platform.engine);
    if(!e)e=engine_idle(NULL);
    if(e){lost();return e;}
    platform.retained=false;
    shown_settle();   /* fx-legacydrm round 6: the CCE idle ran every flip */
    return 0;
}
/* The synchronous submission of a verifier without the asynchronous ops
 * (the pre-round-4 path: start, the words and the vertices in buffer 0,
 * idle, stop, the 2D registers back). Never while the CCE is retained. */
static int submit(void *ctx,const uint32_t *words,unsigned n,const void *vertices,unsigned bytes) {
    (void)ctx;if(!platform.cce || !valid() || platform.lost)return -EACCES;
    if(platform.suspended)return -EAGAIN;
    if(platform.retained)return -EBUSY;
    uint32_t saved[ARRAY_SIZE(shared_registers)];
    for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)saved[i]=read_register(NULL,shared_registers[i]);
    platform.engine->cpu_safe=false;
    int e=r128_cce_submit_private(platform.cce,words,n,vertices,bytes);
    if(e){lost();return e;}
    for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)if((e=write_register(NULL,shared_registers[i],saved[i])))break;
    if(!e && platform.engine->ddx_reclaim)e=platform.engine->ddx_reclaim(platform.engine);
    if(!e)e=engine_idle(NULL);
    if(e)lost();return e;
}
static void extents(const struct r128_mesa_config *c,uint32_t at[5],uint32_t bytes[5]) {
    unsigned rows=(c->height+15u)&~15u;
    at[0]=c->front;at[1]=c->back;at[2]=c->depth;at[3]=c->dma_first;at[4]=c->texture;
    bytes[0]=bytes[1]=PAGE_ALIGN_UP(c->color_pitch*rows);bytes[2]=PAGE_ALIGN_UP(c->depth_pitch*rows);
    bytes[3]=16384;bytes[4]=c->texture_bytes;
}
static int guards(void *ctx,const struct r128_mesa_config *c) {
    (void)ctx;int e=wait_private(NULL);if(e)return e;
    if(!valid() || !platform.linear)return -ENODEV;
    uint32_t at[5],bytes[5];extents(c,at,bytes);
    for(unsigned i=0;i<5;i++)for(unsigned j=0;j<4096;j++)
        if(platform.linear[at[i]-c->heap_first-4096+j]!=0x5a || platform.linear[at[i]-c->heap_first+bytes[i]+j]!=0x5a)return -EIO;
    return 0;
}
static int initialize(void *ctx,const struct r128_mesa_config *c) {
    (void)ctx;if(!platform.reserved || !platform.linear || platform.cce)return -EBUSY;
    int e=engine_idle(NULL);if(e)return e;
    for(uint32_t j=0;j<c->heap_bytes;j++) {
        platform.linear[j]=0;
        if((j&65535u)==65535u) {
            fbdev_render3d_yield();
            if(!valid() || fbdev_render3d_interrupted())return -EINTR;
        }
    }
    uint32_t at[5],bytes[5];extents(c,at,bytes);
    for(unsigned i=0;i<5;i++)for(unsigned j=0;j<4096;j++) {
        platform.linear[at[i]-c->heap_first-4096+j]=0x5a;
        platform.linear[at[i]-c->heap_first+bytes[i]+j]=0x5a;
    }
    platform.engine->io.drain(platform.engine->io.ctx);
    struct r128_cce_host h={.io={.alloc=allocate,.free=deallocate,.read=read_register,.write=write_register,.idle=engine_idle},
        .dma_alloc=dma_allocate,.dma_free=dma_release,.write_byte=write_byte,.master=master,.barrier=barrier,.delay_us=delay_us};
    platform.cce=r128_cce_create(&h,platform.firmware,sizeof(platform.firmware));if(!platform.cce)return -ENOMEM;
    platform.engine->dma_idle=wait_private;
    uint32_t saved[ARRAY_SIZE(shared_registers)];
    for(unsigned j=0;j<ARRAY_SIZE(shared_registers);j++)saved[j]=read_register(NULL,shared_registers[j]);
    e=r128_cce_begin(platform.cce);
    if(!e)for(unsigned j=0;j<ARRAY_SIZE(shared_registers);j++) {
        e=write_register(NULL,shared_registers[j],saved[j]);if(e)break;
    }
    if(!e && platform.engine->ddx_reclaim)e=platform.engine->ddx_reclaim(platform.engine);
    if(e){lost();return e;}
    irq_install();
    platform.flip_open=c->flip!=0;
    e=guards(NULL,c);if(e)lost();return e;
}
static int transfer(void *ctx,const struct r128_mesa_config *c,uint32_t plane,uint32_t at,void *data,uint32_t bytes,int write) {
    (void)ctx;(void)c;(void)plane;(void)at;(void)data;(void)bytes;(void)write;
    /* Client verifier's transfer handles packed color and original tiled depth. */
    return -EOPNOTSUPP;
}
/* fx-legacydrm round 3: PRESENT's destination for the original
 * r128_cce_dispatch_swap (r128_mesa_present, replacing the hand-built
 * BITBLT_MULTI packet this file used to emit). The visible framebuffer is
 * addressed only here, after the shared dispatcher's lease check: the
 * scanout at card offset 0 (the heap starts after fb.size, prepare). */
static int scanout(void *ctx,const struct r128_mesa_config *c,const struct fb_device *fb,uint32_t *at,uint32_t *pitch) {
    /* fx-gpuhist round 26: a 5:5:5 desktop is leased too (the copy converts it, mesa_owner.c convert_rects). */
    (void)ctx;if(!fb || fb->generation!=platform.owner.generation || (fb->bpp!=c->color_bits && !r128_mesa_convert_mode(c,fb)) ||
        fb->width<c->width || fb->height<c->height || !valid())return -EACCES;
    *at=0;*pitch=fb->pitch;return 0;
}
/* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10): the module's
 * page flip shows the client's front and back planes with the CRTC of the
 * leased mode, so they must be what this mode's CRTC scans: the same size,
 * pixel format and pitch (CRTC_PITCH, which the 2D owner qualified equal to
 * fb.pitch, r128_engine_init), at offsets past the visible frame inside the
 * card's 32 MiB CRTC_OFFSET range, 8-byte aligned (xf86-video-r128 6.12.1
 * R128AdjustFrame: "Base &= ~7"). The dispatcher asks only for a present
 * lease's OPEN of the mode's size and format (drm.c flip_lease). */
static int flip_layout(void *ctx,const struct r128_mesa_config *c) {
    (void)ctx;if(!valid())return -EACCES;
    const struct fb_device *fb=&platform.engine->fb;
    uint64_t plane=(uint64_t)c->color_pitch*((c->height+15u)&~15u);
    if(fb->windowed || fb->bpp!=c->color_bits || fb->width!=c->width || fb->height!=c->height ||
       fb->pitch!=c->color_pitch || ((c->front|c->back)&7u) || c->front<fb->size || c->back<fb->size ||
       (uint64_t)c->front+plane>32u*1024u*1024u || (uint64_t)c->back+plane>32u*1024u*1024u)return -EINVAL;
    return 0;
}
/* mesalock (docs/validation/mesalock.md): the CCE ring, its microcode
 * engine and the 2D registers saved and restored around each submission
 * (shared_registers) are also used by the desktop's 2D requests and cursor,
 * by stop/LeaveVT and by the DOS mode provider, all under the fbdev
 * presenter. A Mesa DRM operation runs under the render3d service
 * reservation (the display worker's poll, or since fx-q3cpu round 4 a
 * CONTROL in the calling thread) without it (display_present_drm_control
 * releases lease_lock before dispatching), so
 * the dispatcher client (mesa_owner.c) runs each operation that reaches the
 * engine inside one presenter 3D section (fbdev_render3d_enter: presenter
 * mutex, drawing claim, 2D engine synchronised), as the Savage owner
 * brackets its BCI (savage3d.c enter) and the tdfx platform its FIFO lend.
 * initialize's fbdev_render3d_yield needs that section held. A refused
 * section (mode change, generation, busy presenter) touched nothing. */
/* fx-legacydrm round 4 (L.8.2): a parked claim resumes instead of entering
 * (fbdev_render3d_resume: the presenter back, the claim never left); a
 * claim no longer parked (released meanwhile) enters afresh. Leaving with
 * the CCE retained parks the claim: the presenter is free, 2D requests and
 * batches stay refused, the desktop's CPU presents go through it, since
 * nothing the client queued writes the scanout (its requests write its
 * private planes; PRESENT waits for its swap, mesa_owner.c). A pending
 * mode change, a lost owner or a released CCE leave it. All under the
 * render3d service reservation (the display worker's poll included). */
static int section_enter(void *ctx) {
    (void)ctx;int e=-EIO;
    if(platform.parked) {
        e=fbdev_render3d_resume(platform.owner.generation);
        platform.parked=false;
    }
    if(e)e=fbdev_render3d_enter(platform.owner.generation);
    if(e)return e;
    if(!valid()){fbdev_render3d_leave();return -EACCES;}
    return 0;
}
static void section_leave(void *ctx) {
    (void)ctx;
    /* A quarantined client (owner.ready cleared by mesa_owner.c) or a lost
     * owner never parks: its claim is left as before round 4. */
    bool keep=platform.retained && !platform.lost && platform.owner.ready;
    if(keep && fbdev_change_pending && fbdev_change_pending()) keep=!release() && platform.retained;
    if(keep) {
        shown_wait();   /* fx-legacydrm round 6 (R5-6) */
        keep=!platform.lost;
    }
    if(keep) {
        fbdev_render3d_park_screen(true);
        platform.parked=true;fbdev_render3d_park();return;
    }
    fbdev_render3d_leave();
}
/* fx-legacydrm round 4: the display worker's maintenance (drm_driver.poll,
 * drm_reap, under the service reservation): a parked claim with no request
 * for R128_MESA_HOLD_US, or with a mode change waiting, is released (A2)
 * and left. A refused claim is retried at the next poll. */
static int poll(void *ctx) {
    (void)ctx;
    bool change=fbdev_change_pending && fbdev_change_pending();
    if(!platform.parked || (!change && now_us()-platform.queued_us<R128_MESA_HOLD_US))return 0;
    int e=section_enter(NULL);if(e)return e==-EBUSY?0:e;
    e=release();
    section_leave(NULL);
    return e;
}
/* PRESENT, close and power: the client's work given back now. */
static int release_op(void *ctx) { (void)ctx;return release(); }
static void unreserve(bool);
static bool release_proof(int handle,gen_t generation) {
    if(handle!=platform.claim || generation!=platform.claim_generation || platform.cce)return false;
    if(platform.linear){vmm_revoke_mmio((void *)platform.linear,platform.device.heap.bytes);platform.linear=NULL;}
    return true;
}
_Static_assert(ARRAY_SIZE(shared_registers)==ARRAY_SIZE(platform.power_saved),"power snapshot of the shared 2D registers");
/* fx-legacydrm round 3 (lead decision 6; docs/design/mesa-drm-port.md
 * L.7.3): the display owner's power pass with the DRM client kept open, as
 * the X.Org DDX keeps DRI1 clients across LeaveVT/EnterVT. Thread context,
 * the presenter held by the display's power transaction (no 3D section can
 * run). Without a CCE (no client) the module keeps nothing (0). suspend:
 * the shared 2D registers remembered, r128_cce_suspend (the DDX's CCE_STOP,
 * GEN_INT_CNTL kept). resume: r128_cce_resume (the module's R128_INIT
 * hardware steps, bus mastering, the DDX's GEN_INT_CNTL write-back), then
 * the shared 2D registers back and the 2D engine idle, as after every
 * submission. Any failure is the owner's loss (quarantine, nothing freed). */
int r128_mesa_owner_power(bool resume) {
    if(!platform.cce)return 0;
    if(platform.lost || !valid() || platform.suspended==!resume)return platform.lost?-EIO:-EINVAL;
    /* fx-legacydrm round 5 (L.11): a page-flipping client is not kept
     * across a power cycle (its scanout is the module's; the firmware's
     * restore and r128_engine_init's scanout proof expect CRTC_OFFSET 0):
     * refused, nothing touched; the display's stop path decides. */
    if(!resume && platform.flip_open){klog("[3d] rage128-mesa power suspend result=%d reason=page-flip",-EBUSY);return -EBUSY;}
    int e=0;
    if(!resume) {
        /* fx-legacydrm round 4: a retained CCE is stopped by the suspend
         * (the DDX's CCE_STOP with flush and idle); the 2D owner's registers
         * are the ones it saved, and the next request starts it again. */
        for(unsigned i=0;i<ARRAY_SIZE(shared_registers);i++)
            platform.power_saved[i]=platform.retained?platform.retained_saved[i]:read_register(NULL,shared_registers[i]);
        e=r128_cce_suspend(platform.cce);
        if(!e){platform.suspended=true;platform.retained=false;}
    } else {
        e=r128_cce_resume(platform.cce);
        if(!e) {
            platform.suspended=false;
            for(unsigned i=0;i<ARRAY_SIZE(shared_registers) && !e;i++)e=write_register(NULL,shared_registers[i],platform.power_saved[i]);
            /* fx-xddxinteg round 2: the DDX owner's reclaim, as after release */
            if(!e && platform.engine->ddx_reclaim)e=platform.engine->ddx_reclaim(platform.engine);
            if(!e)e=engine_idle(NULL);
        }
    }
    klog("[3d] rage128-mesa power %s result=%d",resume?"resume":"suspend",e);
    if(e)lost();
    return e;
}
int r128_mesa_owner_reserve(void *ctx) {
    (void)ctx;
    /* A teardown deferred by a refused section completes first. */
    if(platform.reserved && platform.cce && !platform.lost && !(platform.service && platform.service->drm))unreserve(false);
    if(platform.reserved || platform.lost || !valid())return -EBUSY;
    struct render3d_extent h=platform.device.heap;uint32_t physical=platform.engine->fb.phys+h.first;
    if(physical<platform.engine->fb.phys || h.bytes>UINT32_MAX-physical)return -EINVAL;
    /* Mesa owns a separate heap: prepare retires any idle 2D resident lease
     * before this exact cached plan is claimed and mapped. */
    int e=fbdev_render3d_prepare(platform.owner.generation);if(e)return e;
    platform.claim=registry_claim(RES_MMIO,physical,physical+h.bytes,"rage128-mesa-heap",false);
    if(platform.claim<0){e=platform.claim;platform.claim=-1;fbdev_render3d_prepared();return e;}
    platform.claim_generation=registry_get((unsigned)platform.claim)->generation;
    e=registry_activate(platform.claim,platform.claim_generation);if(e)goto fail;
    if(!platform.window) {
        /* Reserve VA once for every admitted mode; repeated mode switches
         * replace this window instead of leaking successively larger windows. */
        platform.capacity=32u*1024u*1024u;
        platform.window=vmm_reserve_mmio(platform.capacity);
    }
    platform.linear=platform.window?vmm_replace_mmio(platform.window,platform.capacity,physical,h.bytes):NULL;
    if(!platform.linear){e=-ENOMEM;goto fail;}
    platform.reserved=true;fbdev_render3d_prepared();return 0;
fail:
    (void)registry_quiesce(platform.claim,platform.claim_generation,release_proof);
    if(!registry_release(platform.claim,platform.claim_generation))platform.claim=-1;
    fbdev_render3d_prepared();
    return e;
}
/* Original r128_do_cleanup_cce with the 2D registers given back; the caller
 * holds the presenter (a 3D section, or the 2D owner's stop). */
static int teardown_cce(void) {
    uint32_t saved[ARRAY_SIZE(shared_registers)];
    for(unsigned j=0;j<ARRAY_SIZE(shared_registers);j++)
        saved[j]=platform.retained?platform.retained_saved[j]:read_register(NULL,shared_registers[j]);
    int e=r128_cce_destroy_private(platform.cce);if(e){lost();return e;}platform.cce=NULL;
    platform.retained=false;platform.flip_open=false;
    /* fx-legacydrm round 6: never leave fbdev following a plane whose heap
     * may be reused (the close's cleanup normally said 0 already). */
    if(platform.shown_offset && fbdev_render3d_scanout)fbdev_render3d_scanout(0,true);
    platform.shown_offset=platform.shown_frame=0;platform.shown_settled=false;
    irq_release();
    platform.engine->dma_idle=NULL;
    for(unsigned j=0;j<ARRAY_SIZE(shared_registers);j++) {
        e=write_register(NULL,shared_registers[j],saved[j]);if(e){lost();return e;}
    }
    e=engine_idle(NULL);if(e){lost();return e;}
    return 0;
}
static void unreserve(bool presenter) {
    if(platform.cce) {
        /* The dispatcher's unreserve (after CLOSE, or a failed OPEN) runs on
         * the display worker: the CCE is ended inside a 3D section. A refused
         * section keeps the CCE, its DMA pages and the heap reserved, all
         * untouched; the next reserve or the 2D owner's stop ends them. */
        int e=presenter?0:section_enter(NULL);
        if(e) {
            klog("[3d] rage128-mesa unreserve deferred error=%d",e);
            return;
        }
        e=teardown_cce();
        if(!presenter)section_leave(NULL);
        if(e)return;
    }
    if(platform.lost && (platform.dma[0].pointer || platform.dma[1].pointer))return;
    if(platform.claim>=0) {
        const struct resource *r=registry_get((unsigned)platform.claim);
        int e=r && r->state==RS_ACTIVE?registry_quiesce(platform.claim,platform.claim_generation,release_proof):0;
        if(!e)e=registry_release(platform.claim,platform.claim_generation);
        if(e){lost();return;}platform.claim=-1;
    }
    platform.reserved=false;
}
void r128_mesa_owner_unreserve(void *ctx) { (void)ctx;unreserve(false); }
/* The 2D owner's stop runs under the presenter (accel_ops.stop). */
int r128_mesa_owner_stop(void) {
    if(platform.service && platform.service->drm)return -EBUSY;
    unreserve(true);if(platform.cce || platform.reserved)return -EBUSY;
    platform.owner.ready=0;
    if(platform.service)render3d_device_lost(platform.service);
    platform.service=NULL;platform.engine=NULL;return 0;
}
int r128_mesa_owner_prepare(uint32_t generation) {
    struct vfs *vfs=NULL;uint32_t memory_bytes=0;
    struct r128_engine *engine=r128_mesa_display(generation,&vfs,&memory_bytes);
    if(!engine || platform.lost)return -ENODEV;
    if(platform.engine && platform.owner.generation!=generation)return -EBUSY;
    if(!platform.firmware_loaded) {
        if(!vfs)return -ENODEV;
        /* fx-folderids: the CCE microcode is in the FIRMWARE folder (ID 62). */
        char path[64];if(!folder_path(path,sizeof(path),"C:",FOLDER_ID_FIRMWARE,"r128_cce.bin"))return -ENAMETOOLONG;
        struct vfs_table *table=allocate(NULL,sizeof(*table));if(!table)return -ENOMEM;
        int e=vfs_table_init(vfs,table,2),fd=-1;size_t done=0;bool initialized=!e;
        if(!e){fd=vfs_open(table,path,VFS_READ,VFS_DENY_WRITE,0);if(fd<0)e=fd;}
        if(!e)e=vfs_read(table,fd,platform.firmware,sizeof(platform.firmware),&done);
        if(!e && done!=sizeof(platform.firmware))e=-EIO;
        if(fd>=0){int closed=vfs_close(table,fd);if(!e)e=closed;}
        if(initialized)vfs_table_destroy(table);deallocate(NULL,table);if(e)return e;
        platform.firmware_loaded=true;
    }
    uint32_t first=PAGE_ALIGN_UP(engine->fb.size),end=memory_bytes&~4095u;
    if(end<=first || end-first<2u*1024u*1024u)return -ENOMEM;
    platform.engine=engine;
    platform.owner=(struct r128_mesa_owner){.transport={.submit=submit,.idle=wait_private,.dma_address=R128_CCE_VERTEX_GPU,.memory=memory,
            .buffer=buffer,.queue=queue,.ages=ages,
            /* fx-legacydrm round 5: a flip client's CRTC_OFFSET/CNTL only
             * (mesa_owner.c crtc_access filters every other register). */
            .read=read_register,.write=write_register},
        .chipset=display_driver_owner()->device,.generation=generation,.ready=1,
        .initialize=initialize,.guards=guards,.transfer=transfer,.scanout=scanout,
        .enter=section_enter,.leave=section_leave,.wait_vblank=wait_vblank,.poll=poll,.release=release_op,
        .flip_layout=flip_layout,.shown=shown_op};
    platform.device=(struct r1283d_device){.heap={first,end-first},.width=engine->fb.width,.height=engine->fb.height,
        .texture_bytes=R1283D_TEXTURE_MIN,.mesa_owner=&platform.owner};
    return 0;
}
int r128_mesa_owner_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation) {
    int e=r128_mesa_owner_prepare(generation);if(e)return e;
    if(platform.service)return -EBUSY;
    render3d_init(s,host,generation,r1283d_backend(),&platform.device,platform.device.heap);platform.service=s;return 0;
}

int r128_mesa_display_master(int enabled)
{
    const struct pci_func *p=display_driver_owner();
    if(!p || !valid())return -ENODEV;
    uint32_t f=irq_save();
    outl(0xcf8,0x80000004u|(uint32_t)p->bus<<16|(uint32_t)p->dev<<11|(uint32_t)p->fn<<8);
    uint16_t old=cpu_inw(0xcfc),next=enabled?(old|4u):(old&~4u);
    int e=old==0xffffu || !(old&2u)?-EIO:0;
    if(!e) { cpu_outw(0xcfc,next);if(cpu_inw(0xcfc)!=next)e=-EIO; }
    irq_restore(f);return e;
}

void r128_mesa_owner_detach(struct render3d_service *s,void *ctx) {
    (void)ctx;if(platform.service==s && !platform.reserved && !platform.cce)platform.service=NULL;
}
/* fx-kmod K2 (KM10.5): RAGE128.CKM's exit returns the Mesa platform's aperture window once the heap is released. */
void rage128_mesa_module_release(void)
{
    if (platform.linear || platform.claim>=0) return;
    if (platform.window) vmm_release_mmio(platform.window,platform.capacity);
    platform.window=NULL; platform.capacity=0;
}
