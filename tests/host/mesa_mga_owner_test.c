/* SPDX-License-Identifier: MIT; actual owner lifecycle and DMA transport.
 * The model decodes primary packets; CPU writes to secondary registers fail. */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/cpu.h>
#include "src/kernel/drivers/video/matrox/matrox3d.h"
#include "sdk/mesa/drivers/mga/mga_wire.h"
#include "mga_drm.h"
static unsigned char dma_ram[114688];
#undef P2V
#define P2V(p) ((void *)(dma_ram+((uint32_t)(p)-0x1000000u)))
#include "src/kernel/drivers/video/matrox/mesa_owner.c"
/* fx-legacydrm: the kernel platform of the shared DRI1 core (dri1_irq_kernel.c)
 * and the owner function, modelled: no proven route by default (irq-free). */
static struct pci_func owner_pci={.irq_pin=1};
static int claim_line=-19;
static unsigned claims,binds,releases;
static struct dri1_device *bound;
static bool member;
void klog(const char *fmt,...) { (void)fmt; }
const struct pci_func *display_driver_owner(void) { return &owner_pci; }
static int k_attach(void *c,unsigned s,unsigned irq) { (void)c;(void)s;assert(irq==(unsigned)claim_line);member=true;return 0; }
static int k_detach(void *c,unsigned s,unsigned irq) { (void)c;(void)s;(void)irq;member=false;return 0; }
static uint64_t k_now(void *c) { (void)c;return 0; }
static uint32_t k_lock(void *c) { (void)c;return 0; }
static void k_unlock(void *c,uint32_t f) { (void)c;(void)f; }
static int k_wait(void *c,unsigned s,unsigned q,const volatile uint32_t *w,uint32_t seen,uint32_t ms) { (void)c;(void)s;(void)q;(void)w;(void)seen;(void)ms;return 0; }
static void k_wake(void *c,unsigned s,unsigned q) { (void)c;(void)s;(void)q; }
const struct dri1_platform dri1_kernel_platform={NULL,k_attach,k_detach,k_now,k_lock,k_unlock,k_wait,k_wake};
int dri1_kernel_claim(unsigned slot,const struct pci_func *p,const char *owner) {
    assert(slot==DRI1_DISPLAY_SLOT && p==&owner_pci && !strcmp(owner,"matrox-dri1"));claims++;return claim_line;
}
int dri1_kernel_bind(unsigned slot,struct dri1_device *d) { assert(slot==DRI1_DISPLAY_SLOT);bound=d;binds++;return 0; }
int dri1_kernel_release(unsigned slot) { assert(slot==DRI1_DISPLAY_SLOT && !member);releases++;return 0; }
static struct {
    uint32_t reg[0x4000/4];
    unsigned char *vram;
    uint64_t time;
    unsigned allocations,allocation_calls,fail_at,pages,pins,kicks,cpu_writes,locks,present_source,presents,softraps;
    bool stuck,master;
} gpu;
static void *host_alloc(void *ctx,size_t bytes) {
    (void)ctx;if(++gpu.allocation_calls==gpu.fail_at) return NULL;
    void *p=calloc(1,bytes);if(p) gpu.allocations++;return p;
}
static void host_free(void *ctx,void *p) { (void)ctx;if(p) { assert(gpu.allocations);gpu.allocations--;free(p); } }
uint32_t pmm_alloc_contig(uint32_t pages) { assert(pages==28 && !gpu.pages);gpu.pages=pages;return 0x1000000; }
void pmm_free(uint32_t physical) { assert(physical>=0x1000000 && physical<0x1000000+sizeof(dma_ram) && gpu.pages);gpu.pages--; }
int mm_pin(struct mm_pin *p) { assert(!gpu.pins && p->pages==28);p->ticket=1;gpu.pins++;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { assert(p->ticket && p->generation==generation && gpu.pins);p->ticket=0;gpu.pins--;return 0; }
bool mm_pin_valid(const struct mm_pin *p,uint32_t generation) { return p->ticket && gpu.pins && p->generation==generation; }
void kpreempt_point(void) {}
int matrox_dma_master(struct matrox_engine *engine,bool enable,uint16_t *command) {
    assert(engine && command);
    if(enable) { assert(!gpu.master);*command=3;gpu.master=true; }
    else { assert(gpu.master && *command==3);gpu.master=false; }
    return 0;
}
static uint32_t read32(void *ctx,unsigned reg) {
    assert(ctx==&gpu && reg<0x4000 && !(reg&3));
    if(reg==M_FIFOSTATUS) return M_FIFO_EMPTY|16;
    if(reg==0x1e70) return gpu.reg[reg/4]&~8u;
    return gpu.reg[reg/4];
}
static void write32(void *ctx,unsigned reg,uint32_t value) {
    assert(ctx==&gpu && reg<0x4000 && !(reg&3));
    assert(reg!=0x2c40 && reg!=0x2c44); /* Forbidden direct host writes. */
    gpu.cpu_writes++;
    /* ICLEAR clears pending STATUS bits (softrapen, pickpen, vlinepen). */
    if(reg==M_ICLEAR) { gpu.reg[M_STATUS/4]&=~(value&0x25u);return; }
    gpu.reg[reg/4]=value;
    if(reg==(M_YDSTLEN|M_EXEC) && !gpu.reg[M_DSTORG/4]) {
        gpu.present_source=gpu.reg[M_SRCORG/4];gpu.presents++;
    }
    if(reg==0x1e5c) {
        assert(gpu.master && gpu.pins && !gpu.reg[0x1e50/4]);gpu.kicks++;
        uint32_t start=gpu.reg[0x1e58/4];
        assert(start>=0x1018000 && value>start && value<=0x1018000+16384);
        if(gpu.stuck) { gpu.reg[M_STATUS/4]=0;return; }
        const uint32_t *packets=P2V(start);unsigned words=(value-start)/4;assert(words%5==0);
        /* G400 spec 4.1.9.2 step 14: a SOFTRAP stops the primary channel
         * (softrapen and endprdmasts set) until PRIMEND is written again. */
        unsigned at=0;bool trap=false;
        for(;at<words && !trap;at+=5) for(unsigned slot=0;slot<4;slot++) {
            unsigned selector=(packets[at]>>(8*slot))&255;
            unsigned target=(selector&128?0x2c00:0x1c00)+(selector&127)*4;
            if(target==0x2c48) trap=true;
            gpu.reg[target/4]=packets[at+1+slot];
        }
        gpu.reg[0x1e58/4]=start+at*4;gpu.reg[M_STATUS/4]=0x20000u|(trap?1u:0u);
        if(trap) gpu.softraps++;
    }
}
static uint8_t read8(void *ctx,unsigned reg) { (void)ctx;(void)reg;return 0; }
static void write8(void *ctx,unsigned reg,uint8_t value) { (void)ctx;(void)reg;(void)value; }
static uint64_t now(void *ctx) { assert(ctx==&gpu);return ++gpu.time; }
static void drain(void *ctx) { assert(ctx==&gpu); }
static int enter_memory(void *ctx,uint32_t generation) { assert(ctx==&gpu && generation==7 && !gpu.locks);gpu.locks++;return 0; }
static void leave_memory(void *ctx) { assert(ctx==&gpu && gpu.locks==1);gpu.locks--; }
static uint32_t read_memory(void *ctx,uint32_t at,unsigned n) { assert(ctx==&gpu && at+n<=0x1000000);uint32_t v=0;memcpy(&v,gpu.vram+at,n);return v; }
static void write_memory(void *ctx,uint32_t at,uint32_t v,unsigned n) { assert(ctx==&gpu && gpu.locks && at+n<=0x1000000);memcpy(gpu.vram+at,&v,n); }
static unsigned ddx_returns;
static int ddx_return(struct matrox_engine *s)
{ assert(s->cpu_safe && !s->dma_pending && !s->quarantined && gpu.locks); ddx_returns++; return 0; }
int main(void) {
    setbuf(stdout,NULL);
    gpu.vram=calloc(1,0x1000000);assert(gpu.vram);
    struct matrox_engine engine={.active=true,.cpu_safe=true,.touched=true,.pitch=640,.maccess=2,.ddx_restore=ddx_return,
        .fb={.width=640,.height=480,.bpp=32},.io={&gpu,read32,write32,read8,write8,now,drain}};
    struct matrox3d_device device={.engine=&engine,.generation=7,.heap={0x200000,0xe00000},.g400=true,
        .qualified=true,.fullsize_qualified=true,.mode_width=640,.mode_height=480,
        .memory={&gpu,read_memory,write_memory,enter_memory,leave_memory}};
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    s->device=&device;s->backend=matrox3d_backend();s->host=(struct render3d_host){.alloc=host_alloc,.free=host_free};
    s->generation=7;s->heap_first=device.heap.first;s->heap_end=0x1000000;
    struct ciuki_w32_render3d_args request={.kind=CIUKI_DRM_QUERY,.width=640,.height=480,.format=32,.levels=24};
    struct ciuki_drm_info info;void *client=NULL;
    assert(!matrox_mesa_drm_driver.open(s,&request,&info,&client) && !client && info.driver==2);
    assert(!gpu.pages && !gpu.pins && !gpu.cpu_writes);
    request.kind=CIUKI_DRM_OPEN;
    for(unsigned fail=1;fail<=5;fail++) {
        gpu.fail_at=fail;gpu.allocation_calls=0;
        assert(matrox_mesa_drm_driver.open(s,&request,&info,&client)==-12);
        assert(!gpu.pages && !gpu.pins && !gpu.allocations && !s->ram_bytes);
    }
    gpu.fail_at=0;
    assert(!matrox_mesa_drm_driver.open(s,&request,&info,&client));
    assert(client && gpu.pages==28 && gpu.pins==1 && s->ram_bytes==sizeof(dma_ram));
    struct { struct cm_mga_wire header;drm_mga_clear_t clear;drm_mga_sarea_t state; } wire={0};
    wire.header=(struct cm_mga_wire){sizeof(wire.clear),sizeof(wire.state),0,0};wire.clear.flags=MGA_FRONT|MGA_BACK|MGA_DEPTH;
    wire.clear.color_mask=wire.clear.depth_mask=~0u;
    wire.state.context_state.dstorg=info.back;wire.state.context_state.maccess=26;
    wire.state.nbox=1;wire.state.boxes[0]=(struct drm_clip_rect){0,0,640,480};
    request=(struct ciuki_w32_render3d_args){.resource=DRM_MGA_CLEAR};
    assert(!matrox_mesa_drm_driver.control(client,&request,&wire,sizeof(wire)));
    assert(ddx_returns && gpu.kicks==1 && !gpu.master && !engine.dma_pending && engine.cpu_safe && !device.dirty);
    assert(gpu.reg[M_PITCH/4]==640 && gpu.reg[M_MACCESS/4]==2 && !gpu.reg[0x1e70/4]);
    /* fx-legacydrm: one device instance while a client is open; no proven
     * route, so the irq-free path: the original mga_set_fence's SOFTRAP is
     * serviced by the owner's poll (engine dma_service -> the original
     * mga_driver_irq_handler), the fence retires before control returns. */
    assert(mga_dev.device && mga_dev.clients==1 && claims==1 && !binds && !releases);
    assert(engine.dma_service && engine.dma_service_arg==mga_dev.device && !mga_mesa_irq(mga_dev.device));
    struct { struct cm_mga_wire header;uint32_t fence;drm_mga_sarea_t state; } fw={0};
    fw.header=(struct cm_mga_wire){4,sizeof(fw.state),0,0};
    struct ciuki_w32_render3d_args fence_request={.resource=DRM_MGA_SET_FENCE};
    assert(!matrox_mesa_drm_driver.control(client,&fence_request,&fw,sizeof(fw)) && fw.fence==0);
    uint32_t posted,retired;mga_mesa_fence_state(mga_dev.device,&posted,&retired,NULL);
    assert(gpu.kicks==2 && gpu.softraps==1 && posted==1 && retired==1 && !engine.dma_pending && !(gpu.reg[M_STATUS/4]&1u));
    fence_request.resource=DRM_MGA_WAIT_FENCE;
    assert(!matrox_mesa_drm_driver.control(client,&fence_request,&fw,sizeof(fw)) && fw.fence==1);
    struct ciuki_drm_wait_vblank vw={1,1,0,0};
    assert(matrox_mesa_drm_driver.wait_vblank(client,&vw)==-95);   /* no interrupt installed */
    struct mga_client *m=client;
    assert(!matrox3d_mesa_guards(&device,&m->config,false,false));
    struct fb_device fb={.width=640,.height=480,.bpp=32,.pitch=2560,.generation=7};
    struct mga_mesa_config original=m->config;
    assert(!matrox_mesa_drm_driver.present_plane(client,&fb,CIUKI_DRM_BACK));
    assert(gpu.presents==1 && gpu.present_source==info.back && !memcmp(&m->config,&original,sizeof(original)));
    assert(!matrox_mesa_drm_driver.present_plane(client,&fb,CIUKI_DRM_FRONT));
    assert(gpu.presents==2 && gpu.present_source==info.front && !memcmp(&m->config,&original,sizeof(original)));
    /* Pending DMA defeats the old 2D-only idle flag and retirement. */
    engine.dma_pending=true;
    assert(matrox_mesa_drm_driver.close(client)==-5 && gpu.pages==28 && gpu.pins==1);
    engine.dma_pending=false;
    assert(!matrox_mesa_drm_driver.close(client));
    assert(!gpu.pages && !gpu.pins && !gpu.allocations && !s->ram_bytes);
    assert(!mga_dev.device && !mga_dev.clients && !engine.dma_service);
    /* fx-legacydrm: a routed line (level PIRQ): the original preinstall and
     * postinstall (IEN = SOFTRAPEN), IRQ_NR in the original mga_getparam;
     * the soft trap retires through the interrupt, not the poll. */
    claim_line=11;gpu.reg[M_IEN/4]=0x25;
    assert(!matrox_mesa_drm_driver.open(s,&(struct ciuki_w32_render3d_args){.kind=CIUKI_DRM_OPEN,.width=640,.height=480,.format=32,.levels=24},&info,&client));
    assert(mga_dev.claimed && bound==&mga_dev.vbl && member && mga_mesa_irq(mga_dev.device)==11 && gpu.reg[M_IEN/4]==1u);
    struct { struct cm_mga_wire header;uint32_t words[2];drm_mga_sarea_t state; } pw={0};
    pw.header=(struct cm_mga_wire){8,sizeof(pw.state),0,0};pw.words[0]=MGA_PARAM_IRQ_NR;
    struct ciuki_w32_render3d_args param_request={.resource=DRM_MGA_GETPARAM};
    assert(!matrox_mesa_drm_driver.control(client,&param_request,&pw,sizeof(pw)) && pw.words[1]==11);
    assert(matrox_mesa_drm_driver.control_out(DRM_MGA_GETPARAM,&pw,sizeof(pw))==sizeof(pw));
    assert(!mga_mesa_irq_poll(mga_dev.device));   /* the interrupt owns soft traps now */
    gpu.reg[M_STATUS/4]=0x20001u;                  /* a pending trap: the interrupt line */
    assert(dri1_irq_dispatch(&mga_dev.vbl) && gpu.reg[M_STATUS/4]==0x20000u);
    mga_mesa_fence_state(mga_dev.device,&posted,&retired,NULL);assert(retired==1);
    assert(!matrox_mesa_drm_driver.close(client) && !member && !mga_dev.claimed && releases==1 && !gpu.reg[M_IEN/4]);
    claim_line=-19;
    assert(!matrox_mesa_drm_driver.open(s,&(struct ciuki_w32_render3d_args){.kind=CIUKI_DRM_OPEN,.width=640,.height=480,.format=32,.levels=24},&info,&client));
    gpu.stuck=true;
    assert(matrox_mesa_drm_driver.control(client,&request,&wire,sizeof(wire))==-110);
    assert(engine.dma_pending && !engine.cpu_safe && device.lost && gpu.master);
    assert(matrox_mesa_drm_driver.close(client)==-16 && gpu.pages==28 && gpu.pins==1);
    assert(matrox_engine_prove(&engine)==-110 && engine.dma_pending && !engine.cpu_safe);
    /* Explicit mock hardware reset, solely to release the fixture's retained
     * allocation after testing refusal. This is not an automatic recovery. */
    gpu.stuck=false;gpu.reg[M_STATUS/4]=0x20000;
    assert(!matrox_engine_dma_sync(&engine));
    m=client;assert(!matrox_dma_master(&engine,false,&m->command));m->master=false;
    engine.active=engine.cpu_safe=true;engine.quarantined=false;device.lost=false;device.dirty=0;
    assert(!matrox_mesa_drm_driver.close(client));
    assert(!gpu.pages && !gpu.pins && !gpu.allocations && !gpu.locks && !s->ram_bytes);
    free(s);free(gpu.vram);
    assert(!mga_dev.device && !mga_dev.clients);
    puts("MGA real owner: QUERY, partial allocation rollback, pinned primary DMA, 2D restoration, guards, timeout retention and retirement; "
         "fx-legacydrm device instance: polled soft-trap fence on the irq-free path, routed interrupt install/IRQ_NR/dispatch/uninstall PASS");
}
