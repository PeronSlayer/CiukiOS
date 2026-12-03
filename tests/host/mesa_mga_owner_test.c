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
/* fx-legacydrm round 6: WARP 32 KiB, the 64 KiB ring, 4 x 64 KiB buffers. */
static unsigned char dma_ram[360448];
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
    /* fx-legacydrm round 6: the primary DMA channel, lazy. head..end run
     * as time passes (now(), after hold steps), a SOFTRAP stops the channel
     * until PRIMEND is written again; ILOADs from system memory copy into
     * VRAM when they execute. parked: the client's claim between requests. */
    uint32_t head,end;
    unsigned hold,blocks,iloads,parks,resumes;
    bool stopped,parked,hung,heap_reserved;
    unsigned heap_reserves,heap_returns;
} gpu;
static int reserve_heap_fixture(void *ctx)
{
    assert(ctx==&gpu && !gpu.heap_reserved && !gpu.locks && !gpu.parked && !gpu.pages);
    gpu.heap_reserved=true;gpu.heap_reserves++;return 0;
}
static void return_heap_fixture(void *ctx)
{
    assert(ctx==&gpu && gpu.heap_reserved && !gpu.locks && !gpu.parked && !gpu.pages && !gpu.allocations);
    gpu.heap_reserved=false;gpu.heap_returns++;
}
static void *host_alloc(void *ctx,size_t bytes) {
    (void)ctx;if(++gpu.allocation_calls==gpu.fail_at) return NULL;
    void *p=calloc(1,bytes);if(p) gpu.allocations++;return p;
}
static void host_free(void *ctx,void *p) { (void)ctx;if(p) { assert(gpu.allocations);gpu.allocations--;free(p); } }
uint32_t pmm_alloc_contig(uint32_t pages) { assert(pages==88 && !gpu.pages);gpu.pages=pages;return 0x1000000; }
void pmm_free(uint32_t physical) { assert(physical>=0x1000000 && physical<0x1000000+sizeof(dma_ram) && gpu.pages);gpu.pages--; }
int mm_pin(struct mm_pin *p) { assert(!gpu.pins && p->pages==88);p->ticket=1;gpu.pins++;return 0; }
int mm_unpin(struct mm_pin *p,uint32_t generation) { assert(p->ticket && p->generation==generation && gpu.pins);p->ticket=0;gpu.pins--;return 0; }
bool mm_pin_valid(const struct mm_pin *p,uint32_t generation) { return p->ticket && gpu.pins && p->generation==generation; }
void kpreempt_point(void) {}
int matrox_dma_master(struct matrox_engine *engine,bool enable,uint16_t *command) {
    assert(engine && command);
    if(enable) { assert(!gpu.master);*command=3;gpu.master=true; }
    else { assert(gpu.master && *command==3);gpu.master=false; }
    return 0;
}
#define RING_BUS 0x1008000u
#define BUFFERS_BUS 0x1018000u
static void status_now(void) {
    gpu.reg[0x1e58/4]=gpu.head;
    uint32_t keep=gpu.reg[M_STATUS/4]&1u;   /* softrapen stays until ICLEAR */
    gpu.reg[M_STATUS/4]=keep|(gpu.hung?0u:(gpu.stopped || gpu.head==gpu.end)?0x20000u:0u);
}
static void dma_step(void) {
    if(gpu.hung) { status_now();return; }
    while(!gpu.stopped && gpu.head<gpu.end) {
        assert(gpu.head>=RING_BUS && gpu.end<=RING_BUS+65536 && !((gpu.end-gpu.head)%20));
        const uint32_t *packets=P2V(gpu.head);bool trap=false;
        for(unsigned slot=0;slot<4;slot++) {
            unsigned selector=(packets[0]>>(8*slot))&255;
            unsigned target=(selector&128?0x2c00:0x1c00)+(selector&127)*4;
            uint32_t v=packets[1+slot];
            if(target==0x2c48) trap=true;
            gpu.reg[target/4]=v;
            /* mga_dma_dispatch_iload: a BITBLT from system memory (SRCORG
             * bit 0) of YDSTLEN rows of 64 bytes into DSTORG. */
            if(target==0x1d88 && (gpu.reg[0x2cb4/4]&1u)) {
                uint32_t src=gpu.reg[0x2cb4/4]&~63u,dst=gpu.reg[0x2cb8/4],bytes=v*64u;
                assert(src>=BUFFERS_BUS && src+bytes<=BUFFERS_BUS+4u*65536u && dst+bytes<=0x1000000);
                memcpy(gpu.vram+dst,P2V(src),bytes);gpu.iloads++;
            }
        }
        gpu.head+=20;gpu.blocks++;
        if(trap) { gpu.stopped=true;gpu.reg[M_STATUS/4]|=1u;gpu.softraps++; }
    }
    status_now();
}
static uint32_t read32(void *ctx,unsigned reg) {
    assert(ctx==&gpu && reg<0x4000 && !(reg&3));
    if(reg==M_FIFOSTATUS) return M_FIFO_EMPTY|16;
    if(reg==M_STATUS || reg==0x1e58) status_now();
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
    /* PRIMADDRESS (mga_do_init_dma's start, mga_do_dma_wrap_end): the
     * channel's position; PRIMEND (mga_do_dma_flush, wrap_start, the
     * interrupt's restart): G400 spec 4.1.9.2 step 14, a SOFTRAP stopped the
     * channel until PRIMEND is written again. */
    if(getenv("MGA_TRACE") && (reg==0x1e58 || reg==0x1e5c)) fprintf(stderr,"W %04x=%08x head=%08x end=%08x\n",reg,value,gpu.head,gpu.end);
    /* The channel starts only at a PRIMEND write: a new PRIMADDRESS leaves it
     * idle there (mga_do_dma_wrap_end, then the next flush's PRIMEND). */
    if(reg==0x1e58) { assert(gpu.master && value>=RING_BUS && value<=RING_BUS+65536);gpu.head=gpu.end=value&~3u;gpu.stopped=false;status_now(); }
    if(reg==0x1e5c) {
        if(!(gpu.master && gpu.pins && !gpu.reg[0x1e50/4] && value>=gpu.head && value<=RING_BUS+65536))
            fprintf(stderr,"PRIMEND %08x head %08x master %d pins %u primptr %08x kicks %u\n",value,gpu.head,gpu.master,gpu.pins,gpu.reg[0x1e50/4],gpu.kicks);
        assert(gpu.master && gpu.pins && !gpu.reg[0x1e50/4] && value>=gpu.head && value<=RING_BUS+65536);
        gpu.kicks++;gpu.end=value&~3u;gpu.stopped=false;
        if(gpu.stuck) gpu.hung=true;   /* the engine stops answering at a kick */
        if(!gpu.hold) dma_step();else status_now();
    }
}
static uint8_t read8(void *ctx,unsigned reg) { (void)ctx;(void)reg;return 0; }
static void write8(void *ctx,unsigned reg,uint8_t value) { (void)ctx;(void)reg;(void)value; }
static uint64_t now(void *ctx) { assert(ctx==&gpu);if(gpu.hold) gpu.hold--;else dma_step();return ++gpu.time; }
static void drain(void *ctx) { assert(ctx==&gpu); }
static int enter_memory(void *ctx,uint32_t generation) { assert(ctx==&gpu && gpu.heap_reserved && generation==7 && !gpu.locks);if(gpu.parked) return -16;gpu.locks++;return 0; }
static void leave_memory(void *ctx) { assert(ctx==&gpu && gpu.locks==1 && !gpu.parked);gpu.locks--; }
/* fx-legacydrm round 6: fbdev_render3d_park/resume of the claim. */
static void park_memory(void *ctx) { assert(ctx==&gpu && gpu.locks==1 && !gpu.parked);gpu.locks--;gpu.parked=true;gpu.parks++; }
static int resume_memory(void *ctx,uint32_t generation) {
    assert(ctx==&gpu && generation==7 && !gpu.locks);
    if(!gpu.parked) return -5;
    gpu.parked=false;gpu.locks++;gpu.resumes++;return 0;
}
static uint32_t read_memory(void *ctx,uint32_t at,unsigned n) { assert(ctx==&gpu && at+n<=0x1000000);uint32_t v=0;memcpy(&v,gpu.vram+at,n);return v; }
static void write_memory(void *ctx,uint32_t at,uint32_t v,unsigned n) { assert(ctx==&gpu && gpu.locks && at+n<=0x1000000);memcpy(gpu.vram+at,&v,n); }
/* fx-xddxinteg round 3: the xf86-video-mga DDX is the 2D owner; its return
 * (matrox/ddx.c restore: MGAStormSync, MGAStormEngineInit) is the last step
 * of every write-back of the 2D register set (matrox3d.c restore_state).
 * Upstream order (xf86-video-mga 2.0.1 mga_dri.c 121-160 MGAGetQuiescence):
 * the DMA quiescent first (MGAWaitForIdleDMA, DRM_MGA_FLUSH with
 * DRM_LOCK_QUIESCENT|DRM_LOCK_FLUSH), then the 2D state, inside the lock. So
 * here: inside the claim (not parked), the primary channel drained and no
 * soft trap pending, the 2D owner's MACCESS/PITCH already back. */
static unsigned ddx_returns;
static int ddx_return(struct matrox_engine *s)
{
    assert(s->cpu_safe && !s->dma_pending && !s->quarantined && gpu.locks==1 && !gpu.parked);
    assert(gpu.head==gpu.end && !gpu.hung && !(gpu.reg[M_STATUS/4]&1u));
    assert(gpu.reg[M_MACCESS/4]==s->maccess && gpu.reg[M_PITCH/4]==s->pitch);
    ddx_returns++; return 0;
}
int main(void) {
    setbuf(stdout,NULL);
    gpu.vram=calloc(1,0x1000000);assert(gpu.vram);
    struct matrox_engine engine={.active=true,.cpu_safe=true,.touched=true,.pitch=640,.maccess=2,.ddx_restore=ddx_return,
        .fb={.width=640,.height=480,.bpp=32},.io={&gpu,read32,write32,read8,write8,now,drain}};
    struct matrox3d_device device={.engine=&engine,.generation=7,.heap={0x200000,0xe00000},.g400=true,
        .qualified=true,.fullsize_qualified=true,.mode_width=640,.mode_height=480,
        .memory={&gpu,read_memory,write_memory,enter_memory,leave_memory,park_memory,resume_memory},
        .reserve=reserve_heap_fixture,.unreserve=return_heap_fixture};
    struct render3d_service *s=calloc(1,sizeof(*s));assert(s);
    s->device=&device;s->backend=matrox3d_backend();s->host=(struct render3d_host){.alloc=host_alloc,.free=host_free};
    s->generation=7;s->heap_first=device.heap.first;s->heap_end=0x1000000;
    struct ciuki_w32_render3d_args request={.kind=CIUKI_DRM_QUERY,.width=640,.height=480,.format=32,.levels=24};
    struct ciuki_drm_info info;void *client=NULL;
    assert(!matrox_mesa_drm_driver.open(s,&request,&info,&client) && !client && info.driver==2);
    assert(!gpu.pages && !gpu.pins && !gpu.cpu_writes && !gpu.heap_reserves && !gpu.heap_reserved);
    request.kind=CIUKI_DRM_OPEN;
    for(unsigned fail=1;fail<=5;fail++) {
        gpu.fail_at=fail;gpu.allocation_calls=0;
        assert(matrox_mesa_drm_driver.open(s,&request,&info,&client)==-12);
        assert(!gpu.pages && !gpu.pins && !gpu.allocations && !s->ram_bytes && !gpu.heap_reserved);
        assert(gpu.heap_reserves==fail && gpu.heap_returns==fail);
    }
    gpu.fail_at=0;
    assert(!matrox_mesa_drm_driver.open(s,&request,&info,&client));
    assert(client && gpu.pages==88 && gpu.pins==1 && s->ram_bytes==sizeof(dma_ram));
    assert(gpu.heap_reserved && gpu.heap_reserves==6 && gpu.heap_returns==5);
    struct mga_client *m=client;
    assert(m->ring && !mga_ring_started(m->ring) && !gpu.master && !gpu.locks);
    struct { struct cm_mga_wire header;drm_mga_clear_t clear;drm_mga_sarea_t state; } wire={0};
    wire.header=(struct cm_mga_wire){sizeof(wire.clear),sizeof(wire.state),0,0};wire.clear.flags=MGA_FRONT|MGA_BACK|MGA_DEPTH;
    wire.clear.color_mask=wire.clear.depth_mask=~0u;
    wire.state.context_state.dstorg=info.back;wire.state.context_state.maccess=26;
    wire.state.nbox=1;wire.state.boxes[0]=(struct drm_clip_rect){0,0,640,480};
    request=(struct ciuki_w32_render3d_args){.resource=DRM_MGA_CLEAR};
    /* fx-legacydrm round 6 (mesa-drm-port.md L.12.2): the first request
     * starts the retained primary DMA (bus mastering, the 2D owner's
     * baseline, WARP, PRIMADDRESS at the ring), kicks the checked words with
     * the original FLUSH_DMA and parks the claim: no idle wait, no 2D
     * restoration, the engine still behind. */
    gpu.hold=1000000;
    assert(!matrox_mesa_drm_driver.control(client,&request,&wire,sizeof(wire)));
    assert(mga_dev.retained==m && mga_ring_started(m->ring) && gpu.master && gpu.parked && !gpu.locks);
    assert(engine.dma_pending && !engine.cpu_safe && device.dirty && gpu.kicks==1 && gpu.head==RING_BUS && gpu.end>RING_BUS);
    assert(gpu.reg[M_PITCH/4]==640 && gpu.reg[M_MACCESS/4]==26u);   /* the baseline's pitch, the 3D MACCESS */
    /* fx-xddxinteg round 3: no return to the DDX while the client's DMA is
     * queued: the X server's 2D waits for quiescence (CHECK_DMA_QUIESCENT,
     * mga_macros.h 67-75), and fbdev refuses 2D under the parked claim. */
    assert(!ddx_returns);
    /* The next request resumes the parked claim and appends after the tail. */
    uint32_t first_end=gpu.end;
    assert(!matrox_mesa_drm_driver.control(client,&request,&wire,sizeof(wire)));
    assert(gpu.resumes==1 && gpu.parks==2 && gpu.kicks==2 && gpu.end>first_end && gpu.head==RING_BUS && !ddx_returns);
    gpu.hold=0;
    /* fx-legacydrm: one device instance while a client is open; no proven
     * route: the irq-free path. SET_FENCE queues the original SOFTRAP; the
     * channel stops there; WAIT_FENCE's bounded wait services it with the
     * polled original mga_driver_irq_handler (ICLEAR, PRIMEND restart,
     * last_fence_retired), then the original mga_wait_fence answers. */
    assert(mga_dev.device && mga_dev.clients==1 && claims==1 && !binds && !releases);
    assert(engine.dma_service && engine.dma_service_arg==mga_dev.device && !mga_mesa_irq(mga_dev.device));
    struct { struct cm_mga_wire header;uint32_t fence;drm_mga_sarea_t state; } fw={0};
    fw.header=(struct cm_mga_wire){4,sizeof(fw.state),0,0};
    struct ciuki_w32_render3d_args fence_request={.resource=DRM_MGA_SET_FENCE};
    assert(!matrox_mesa_drm_driver.control(client,&fence_request,&fw,sizeof(fw)) && fw.fence==0);
    uint32_t posted,retired;mga_mesa_fence_state(mga_dev.device,&posted,&retired,NULL);
    assert(posted==1 && retired==0 && gpu.softraps==1 && gpu.stopped && (gpu.reg[M_STATUS/4]&1u));
    fence_request.resource=DRM_MGA_WAIT_FENCE;
    assert(!matrox_mesa_drm_driver.control(client,&fence_request,&fw,sizeof(fw)) && fw.fence==1);
    mga_mesa_fence_state(mga_dev.device,&posted,&retired,NULL);
    assert(retired==1 && !(gpu.reg[M_STATUS/4]&1u) && gpu.parked && mga_dev.retained==m && !ddx_returns);
    struct ciuki_drm_wait_vblank vw={1,1,0,0};
    assert(matrox_mesa_drm_driver.wait_vblank(client,&vw)==-95);   /* no interrupt installed */
    /* The display worker's poll: nothing within the hold; after it, the ring
     * drained, the primary DMA's idle proof, the 2D owner's state restored,
     * bus mastering off, the claim left. */
    assert(!matrox_mesa_drm_driver.poll(client) && gpu.parked && mga_dev.retained==m && !ddx_returns);
    gpu.time+=MGA_MESA_HOLD_US+1000;
    assert(!matrox_mesa_drm_driver.poll(client));
    assert(!mga_dev.retained && !gpu.parked && !gpu.locks && !gpu.master && !engine.dma_pending && engine.cpu_safe && !device.dirty);
    assert(ddx_returns==1);   /* fx-xddxinteg round 3: the release hands the engine back to the DDX once */
    assert(gpu.reg[M_PITCH/4]==640 && gpu.reg[M_MACCESS/4]==2 && !gpu.reg[0x1e70/4] && gpu.head==gpu.end);
    /* DMA buffers aged by the primary head (original freelist): six ILOADs
     * of distinct texels against an engine slower than the module's own
     * wait before each flush (mga_do_dma_flush: usec_timeout polls, then the
     * kick anyway). A later ILOAD waits for the oldest buffer's age; every
     * texel arrives intact (no buffer reused before the engine read it). */
    gpu.hold=200000;
    struct { struct cm_mga_wire header;drm_mga_iload_t load;drm_mga_sarea_t state;uint8_t texels[4096]; } lw;
    for(unsigned i=0;i<6;i++) {
        memset(&lw,0,sizeof(lw));
        lw.header=(struct cm_mga_wire){sizeof(lw.load),sizeof(lw.state),sizeof(lw.texels),0};
        lw.load=(drm_mga_iload_t){.idx=0,.dstorg=info.texture+i*4096u,.length=sizeof(lw.texels)};
        for(unsigned j=0;j<sizeof(lw.texels);j++) lw.texels[j]=(uint8_t)(i*37u+j*11u+1u);
        struct ciuki_w32_render3d_args load_request={.resource=DRM_MGA_ILOAD};
        assert(!matrox_mesa_drm_driver.control(client,&load_request,&lw,sizeof(lw)));
    }
    struct mga_ring_stats rs;mga_ring_get_stats(m->ring,&rs);
    assert(rs.buffers==6 && rs.buffer_waits>=1 && gpu.parked && ddx_returns==1);
    assert(matrox3d_mesa_guards(&device,&m->config,false,false)==-5);   /* the ring owns the DMA: refused */
    struct fb_device fb={.width=640,.height=480,.bpp=32,.pitch=2560,.generation=7};
    struct mga_mesa_config original=m->config;
    /* PRESENT gives the ring back first (L.8.1: nothing queued writes the
     * scanout after it), then the 2D blit of the original present path. */
    assert(!matrox_mesa_drm_driver.present_plane(client,&fb,CIUKI_DRM_BACK));
    assert(!mga_dev.retained && !gpu.master && gpu.iloads==6 && gpu.presents==1 && gpu.present_source==info.back);
    assert(ddx_returns==3);   /* the ring's release, then the present blit's own write-back */
    for(unsigned i=0;i<6;i++) for(unsigned j=0;j<4096;j++) assert(gpu.vram[info.texture+i*4096u+j]==(uint8_t)(i*37u+j*11u+1u));
    assert(!memcmp(&m->config,&original,sizeof(original)));
    assert(!matrox3d_mesa_guards(&device,&m->config,false,false));
    assert(!matrox_mesa_drm_driver.present_plane(client,&fb,CIUKI_DRM_FRONT));
    assert(gpu.presents==2 && gpu.present_source==info.front && !memcmp(&m->config,&original,sizeof(original)));
    unsigned returns=ddx_returns;
    /* The ring wraps: 400 clears (about 220 bytes of checked words each)
     * around the 64 KiB ring, the engine slower than the module's flush wait
     * at every request; the original FLUSH_DMA wraps (wrap_start) below
     * high_mark, a request finding the ring wrapped waits until the engine
     * finished the end and the original wrap_end ran (nothing appended while
     * wrapped), every block executed in order. */
    unsigned blocks=gpu.blocks,kicks=gpu.kicks;
    for(unsigned i=0;i<400;i++) { gpu.hold=40000;assert(!matrox_mesa_drm_driver.control(client,&request,&wire,sizeof(wire))); }
    mga_ring_get_stats(m->ring,&rs);
    assert(rs.wraps>=1 && rs.wrap_ends>=1 && rs.space_waits>=1 && gpu.kicks>=kicks+400 && ddx_returns==returns);
    /* close: the ring given back, then the original checks. */
    gpu.hold=0;
    /* Pending DMA defeats the old 2D-only idle flag and retirement. */
    assert(!ring_drop(m) && !mga_dev.retained && gpu.head==gpu.end && gpu.blocks>blocks && ddx_returns==returns+1);
    engine.dma_pending=true;
    assert(matrox_mesa_drm_driver.close(client)==-5 && gpu.pages==88 && gpu.pins==1 && gpu.heap_reserved && gpu.heap_returns==5);
    engine.dma_pending=false;
    assert(!matrox_mesa_drm_driver.close(client));
    assert(!gpu.pages && !gpu.pins && !gpu.allocations && !s->ram_bytes && !gpu.locks && !gpu.parked);
    assert(!gpu.heap_reserved && gpu.heap_reserves==6 && gpu.heap_returns==6);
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
    /* fx-legacydrm round 6: a stuck engine. The request is queued (no wait);
     * the release (here the close) finds no idle proof within the bound: the
     * owner's loss, everything pinned, the ring still retained. */
    gpu.stuck=true;unsigned before_stuck=ddx_returns;
    assert(!matrox_mesa_drm_driver.control(client,&request,&wire,sizeof(wire)) && gpu.parked);
    assert(matrox_mesa_drm_driver.close(client)==-110 && gpu.heap_reserved && gpu.heap_returns==7);
    assert(ddx_returns==before_stuck);   /* no DDX return without the DMA's idle proof */
    assert(engine.dma_pending && !engine.cpu_safe && device.lost && gpu.master && gpu.pages==88 && gpu.pins==1);
    assert(mga_dev.retained==client && !gpu.locks && !gpu.parked);
    assert(matrox_engine_prove(&engine)==-110 && engine.dma_pending && !engine.cpu_safe);
    /* Explicit mock hardware reset, solely to release the fixture's retained
     * allocation after testing refusal. This is not an automatic recovery. */
    gpu.stuck=gpu.hung=false;gpu.head=gpu.end;gpu.reg[M_STATUS/4]=0x20000;
    engine.active=engine.cpu_safe=true;engine.quarantined=false;device.lost=false;device.dirty=0;device.qualified=true;
    assert(!matrox_mesa_drm_driver.close(client));
    assert(!gpu.pages && !gpu.pins && !gpu.allocations && !gpu.locks && !s->ram_bytes);
    assert(!gpu.heap_reserved && gpu.heap_reserves==8 && gpu.heap_returns==8);
    free(s);free(gpu.vram);
    assert(!mga_dev.device && !mga_dev.clients);
    puts("MGA real owner: QUERY, partial allocation rollback, pinned primary DMA, 2D restoration, guards, timeout retention and retirement; "
         "fx-legacydrm device instance: polled soft-trap fence on the irq-free path, routed interrupt install/IRQ_NR/dispatch/uninstall PASS");
    puts("MGA retained primary DMA (fx-legacydrm round 6): the original FLUSH_DMA kicks without waiting, the claim parked and "
         "resumed, SOFTRAP fences retired by the bounded WAIT_FENCE service, the display worker's release after the hold, "
         "six ILOADs through the original freelist aged by the primary head against a late engine (texels intact), PRESENT "
         "releasing first, the original wrap_start/wrap_end around the ring, a stuck engine's release kept pinned PASS");
    printf("MGA DDX as the 2D owner beside the retained DMA (fx-xddxinteg round 3): no DDX return while the ring is "
           "parked, one after each release in upstream's MGAGetQuiescence order (DMA idle, 2D state, DDX), none "
           "after a failed idle proof; %u returns PASS\n",ddx_returns);
}
