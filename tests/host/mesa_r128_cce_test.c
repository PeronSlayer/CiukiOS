/* SPDX-License-Identifier: MIT
 * Original init/GART/firmware/ring lifecycle, independent PCI/MMIO model. */
#include "src/kernel/drivers/video/rage128/mesa_cce.h"
#include "src/kernel/drivers/video/drm/dri1_irq.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
struct model {
    uint32_t reg[0x4000/4];
    struct { void *p;uint32_t bus,bytes; } dma[2];
    unsigned allocations,barriers,delays,firmware,submits,masters,acks;
    int master,stuck,fail_alloc,fail_idle;
};
static void *allocate(void *ctx,size_t bytes) { struct model *m=ctx;void *p=calloc(1,bytes);if(p)m->allocations++;return p; }
static void release(void *ctx,void *p) { struct model *m=ctx;if(p){assert(m->allocations);m->allocations--;free(p);} }
static void *dma_allocate(void *ctx,uint32_t bytes,uint32_t *bus) {
    struct model *m=ctx;if(m->fail_alloc && !--m->fail_alloc)return NULL;
    unsigned s=0;while(s<2 && m->dma[s].p)s++;assert(s<2);
    void *p=aligned_alloc(4096,bytes);if(!p)return NULL;
    *bus=0x01000000u+s*0x00100000u;m->dma[s].p=p;m->dma[s].bus=*bus;m->dma[s].bytes=bytes;return p;
}
static void dma_release(void *ctx,void *p,uint32_t bytes,uint32_t bus) {
    struct model *m=ctx;assert(!m->master);
    for(unsigned i=0;i<2;i++)if(m->dma[i].p==p){assert(m->dma[i].bytes==bytes && m->dma[i].bus==bus);free(p);m->dma[i].p=NULL;return;}
    assert(!"unknown DMA free");
}
static uint32_t read_reg(void *ctx,unsigned reg) { struct model *m=ctx;return m->reg[reg/4]; }
static int write_reg(void *ctx,unsigned reg,uint32_t value) {
    struct model *m=ctx;
    /* fx-legacydrm: GEN_INT_STATUS acknowledges the bits written (_AK). */
    if(reg==0x44){m->reg[reg/4]&=~value;m->acks++;return 0;}
    m->reg[reg/4]=value;
    if(reg==0x704 && (value>>28))assert((value>>28)==8);
    if(reg==0x7dc || reg==0x7e0)m->firmware++;
    if(reg==0x714 && !(value&0x80000000u) && value) {
        assert(m->master && m->barriers && m->reg[0x700/4]==0x02000000u);
        assert(m->reg[0x17c/4]==m->dma[1].bus);
        uint32_t *table=m->dma[1].p;unsigned pages=R128_CCE_DMA_BYTES/4096;
        for(unsigned i=0;i<pages;i++)assert(table[i]==m->dma[0].bus+i*4096);
        for(unsigned i=pages;i<m->dma[1].bytes/4;i++)assert(!table[i]);
        m->submits++;if(!m->stuck)m->reg[0x710/4]=value;
    }
    if(reg==0x714 && (value&0x80000000u) && !m->stuck)m->reg[0x710/4]=value&~0x80000000u;
    return 0;
}
static int write_byte(void *ctx,unsigned reg,uint8_t value) {
    struct model *m=ctx;assert(reg==8);m->reg[reg/4]=(m->reg[reg/4]&~255u)|value;return 0;
}
static int idle(void *ctx) { return ((struct model *)ctx)->fail_idle?-16:0; }
static int master(void *ctx,int enabled) { struct model *m=ctx;m->master=enabled;m->masters++;return 0; }
static void barrier(void *ctx) { ((struct model *)ctx)->barriers++; }
static void delay(void *ctx,unsigned n) { assert(n==1);((struct model *)ctx)->delays++; }
/* fx-legacydrm: the original r128_irq.c of the CCE transport on the shared
 * DRI1 core, with a simulated CRTC latching its vblank status each refresh. */
static struct dri1_device irq_core;
static struct model *irq_model;
static uint64_t irq_now;
static int irq_attached,irq_detach_error;
static unsigned irq_line;
static int ip_attach(void *c,unsigned slot,unsigned irq) { (void)c;(void)slot;irq_attached=1;irq_line=irq;return 0; }
static int ip_detach(void *c,unsigned slot,unsigned irq) { (void)c;(void)slot;assert(irq==irq_line);if(irq_detach_error)return irq_detach_error;irq_attached=0;return 0; }
static uint64_t ip_now(void *c) { (void)c;return irq_now; }
static uint32_t ip_lock(void *c) { (void)c;return 0; }
static void ip_unlock(void *c,uint32_t f) { (void)c;(void)f; }
static void ip_wake(void *c,unsigned slot,unsigned q) { (void)c;(void)slot;(void)q; }
static void refresh(void) {
    irq_now+=11765;   /* 85 Hz */
    irq_model->reg[0x44/4]|=1u;   /* R128_CRTC_VBLANK_INT */
    if(irq_attached && (irq_model->reg[0x44/4]&irq_model->reg[0x40/4]&1u)) assert(dri1_irq_dispatch(&irq_core));
}
static int ip_wait(void *c,unsigned slot,unsigned q,const volatile uint32_t *word,uint32_t seen,uint32_t ms) {
    (void)c;(void)slot;(void)q;uint64_t end=irq_now+(uint64_t)ms*1000u;
    while(*word==seen && irq_now<end) refresh();
    return 0;
}
static const struct dri1_platform irq_platform={NULL,ip_attach,ip_detach,ip_now,ip_lock,ip_unlock,ip_wait,ip_wake};
static void irq_path(const struct r128_cce_host *h,const unsigned char *firmware) {
    struct model *m=h->io.ctx;irq_model=m;irq_now=1000000;
    struct r128_cce *c=r128_cce_create(h,firmware,2048);assert(c);
    assert(r128_cce_irq_init(c,&irq_core,&irq_platform,0)==-22);       /* before the CCE started */
    assert(!r128_cce_begin(c) && !r128_cce_irq_init(c,&irq_core,&irq_platform,0));
    assert(irq_core.num_crtcs==1 && !irq_core.max_vblank_count);         /* r128_driver_load: one CRTC */
    m->reg[0x40/4]=0xffu;m->reg[0x44/4]=1u;                                /* stale enable and status */
    assert(!r128_cce_irq_install(c,9) && irq_attached && irq_line==9 && r128_cce_irq(c)==9);
    /* r128_driver_irq_preinstall: all interrupts off, the stale vblank bit acknowledged. */
    assert(!m->reg[0x40/4] && !(m->reg[0x44/4]&1u));
    assert(!dri1_irq_dispatch(&irq_core) && irq_core.stats.unclaimed==1);   /* IRQ_NONE: not ours */
    /* drm_wait_vblank_ioctl relative 3: r128_enable_vblank sets
     * R128_CRTC_VBLANK_INT_EN; the handler acknowledges each vblank, counts
     * vbl_received and runs drm_handle_vblank (one per interrupt). */
    struct dri1_wait_vblank w={DRI1_VBLANK_RELATIVE,3,0,0};
    assert(!r128_cce_wait_vblank(c,&w) && m->reg[0x40/4]==1u && w.sequence==3 && irq_core.stats.vblanks[0]==3);
    w=(struct dri1_wait_vblank){DRI1_VBLANK_RELATIVE|DRI1_VBLANK_SECONDARY,1,0,0};
    assert(r128_cce_wait_vblank(c,&w)==-22);                             /* one CRTC */
    /* Upstream r128_disable_vblank leaves the interrupt on (its FIXME): after
     * the 5 s off-delay the core disables and saves; later interrupts are
     * still acknowledged by the handler but no longer counted. */
    uint64_t handled=irq_core.stats.handled,vblanks=irq_core.stats.vblanks[0];
    for(unsigned i=0;i<500;i++) refresh();
    assert(!irq_core.vblank[0].enabled && irq_core.stats.offs==1 && m->reg[0x40/4]==1u);
    assert(irq_core.stats.handled==handled+500 && irq_core.stats.vblanks[0]<vblanks+500);
    /* An owner whose register hooks read all ones: IRQ_NONE, no acknowledge
     * written (c->error stays clear), vbl_received unchanged. */
    uint32_t saved=m->reg[0x44/4];handled=irq_core.stats.handled;
    m->reg[0x44/4]=0xffffffffu;
    assert(!dri1_irq_dispatch(&irq_core) && irq_core.stats.handled==handled && m->reg[0x44/4]==0xffffffffu);
    m->reg[0x44/4]=saved;
    /* Teardown: the original r128_do_cleanup_cce uninstalls (all off, line freed). */
    assert(!r128_cce_destroy_private(c) && !irq_attached && !m->reg[0x40/4] && !irq_core.irq_enabled);
    assert(!m->allocations && !m->dma[0].p && !m->dma[1].p);
    /* A free_irq refused inside r128_do_cleanup_cce, which kfrees dev_private
     * right after whatever drm_legacy_irq_uninstall returned (upstream): the
     * core no longer enters the module (ASan: freed state never read); the
     * member stays bound until the platform's retry. */
    c=r128_cce_create(h,firmware,2048);assert(c);
    assert(!r128_cce_begin(c) && !r128_cce_irq_init(c,&irq_core,&irq_platform,0) && !r128_cce_irq_install(c,9));
    irq_detach_error=-22;
    assert(!r128_cce_destroy_private(c) && !m->allocations && !m->dma[0].p && !m->dma[1].p);
    assert(irq_attached && irq_core.irq==9 && irq_core.sources_masked && !m->reg[0x40/4]);
    m->reg[0x44/4]|=1u;
    assert(!dri1_irq_dispatch(&irq_core));
    assert(dri1_irq_detach(&irq_core)==-16);
    irq_detach_error=0;
    assert(!dri1_irq_detach(&irq_core) && !irq_attached && !irq_core.irq);
    m->reg[0x44/4]=0;
    puts("r128 interrupt (fx-legacydrm): original r128_driver_irq_preinstall/postinstall/handler/uninstall, "
         "enable_vblank and the vbl_received counter on the shared DRI1 core; stale status acknowledged, shared-line "
         "IRQ_NONE, all-ones status IRQ_NONE, vblank waits, one CRTC, uninstall in the original r128_do_cleanup_cce, "
         "refused free_irq (gated member, dev_private freed, retry) PASS");
}
int main(void) {
    setbuf(stdout,NULL);
    struct model m={0};m.reg[0x1740/4]=64;m.reg[0x7b8/4]=128;
    unsigned char firmware[2048];FILE *f=fopen("third_party/linux-firmware/r128/r128_cce.bin","rb");assert(f);
    assert(fread(firmware,1,sizeof(firmware),f)==sizeof(firmware));fclose(f);
    struct r128_cce_host h={.io={.ctx=&m,.alloc=allocate,.free=release,.read=read_reg,.write=write_reg,.idle=idle},
        .dma_alloc=dma_allocate,.dma_free=dma_release,.write_byte=write_byte,.master=master,.barrier=barrier,.delay_us=delay};
    assert(!r128_cce_create(&h,firmware,2047));
    m.fail_alloc=1;assert(!r128_cce_create(&h,firmware,sizeof(firmware)) && !m.allocations);
    m.fail_alloc=0;
    struct r128_cce *c=r128_cce_create(&h,firmware,sizeof(firmware));assert(c);
    m.fail_idle=1;assert(r128_cce_begin(c)==-16 && !m.firmware);m.fail_idle=0;
    assert(!r128_cce_begin(c) && m.firmware==512 && m.master && m.reg[0x704/4]==0x08000000u);
    unsigned char vertices[16384];memset(vertices,0x71,sizeof(vertices));
    uint32_t stream[9]={0x80000000u,0x80000000u,0x80000000u,0x80000000u,0x80000000u,
        0x80000000u,0x80000000u,0x80000000u,0x80000000u};
    for(unsigned i=0;i<7300;i++)assert(!r128_cce_submit_private(c,stream,9,vertices,sizeof(vertices)));
    assert(!memcmp((unsigned char *)m.dma[0].p+R128_CCE_VERTEX_OFFSET,vertices,sizeof(vertices)));
    assert(!memcmp(m.dma[0].p,stream,9*4));
    assert(!memcmp(m.dma[0].p,(unsigned char *)m.dma[0].p+R128_CCE_RING_BYTES,128)); /* ring wrapped */
    assert(m.reg[0x704/4]==0x08000000u);
    /* fx-legacydrm round 3 (lead decision 6): suspend keeps the transport;
     * a modelled power loss (microcode RAM, PCI GART page, ring base and
     * pointers, aperture routing, bus mastering, GEN_INT_CNTL) is repaired
     * by r128_cce_resume through the original R128_INIT steps and the DDX's
     * GEN_INT_CNTL write-back; submissions work again afterwards. */
    {
        m.reg[0x40/4]=1u;   /* the vblank interrupt a client enabled */
        assert(r128_cce_resume(c)==-22);
        assert(!r128_cce_suspend(c) && r128_cce_suspend(c)==-22 && !m.reg[0x7fc/4]);   /* PM4_MICRO_CNTL off */
        unsigned before=m.submits;
        assert(r128_cce_submit_private(c,stream,9,NULL,0)==-11 && m.submits==before && !r128_cce_wait_private(c));
        unsigned fw=m.firmware,masters=m.masters;
        m.reg[0x700/4]=m.reg[0x17c/4]=m.reg[0x710/4]=m.reg[0x714/4]=m.reg[0x40/4]=0;
        m.reg[0xa18/4]=0;m.reg[0x178/4]=0;m.master=0;m.reg[0x30/4]=0x40u;   /* BUS_MASTER_DIS */
        assert(!r128_cce_resume(c));
        assert(m.firmware==fw+512 && m.reg[0x700/4]==0x02000000u && m.reg[0x17c/4]==m.dma[1].bus);
        assert(m.reg[0xa18/4]==0x00e00000u && m.reg[0x178/4] && !(m.reg[0x30/4]&0x40u));
        assert(m.master && m.masters==masters+2 && m.reg[0x40/4]==1u && !m.reg[0x710/4] && !m.reg[0x714/4]);
        for(unsigned i=0;i<100;i++)assert(!r128_cce_submit_private(c,stream,9,vertices,sizeof(vertices)));
        assert(m.submits==before+100);
        m.reg[0x40/4]=0;
    }
    /* fx-legacydrm round 4 (L.8.2): the asynchronous queue on a CCE that
     * stops consuming. Buffers are reserved by the original freelist (the
     * same one until consumed); each queue leaves the CCE running (FREERUN)
     * without waiting. When the ring is full the module's r128_wait_ring
     * times out and the request is refused before a word is written (the
     * tail, WPTR and ring contents unchanged; upstream's BEGIN_RING would
     * have written over unconsumed commands). Release flushes, idles and
     * stops the CCE once it consumed everything. */
    {
        uint32_t bus=0,again=0,frame=0,dispatch=0;
        assert(!r128_cce_buffer(c,&bus) && bus==R128_CCE_VERTEX_GPU && !r128_cce_buffer(c,&again) && again==bus);
        assert(r128_cce_queue(c,stream,9,vertices,R128_CCE_BUFFER_BYTES+4,1)==-22);   /* larger than a DMA buffer: refused before any read */
        assert(!r128_cce_queue(c,stream,9,vertices,R128_CCE_BUFFER_BYTES,1) && r128_cce_running(c));
        assert(m.reg[0x7fc/4]&(1u<<30));
        assert(!memcmp((unsigned char *)m.dma[0].p+R128_CCE_VERTEX_OFFSET,vertices,R128_CCE_BUFFER_BYTES));
        assert(!r128_cce_buffer(c,&bus) && bus==R128_CCE_VERTEX_GPU+R128_CCE_BUFFER_BYTES);   /* buffer 0 pending */
        m.reg[0x15e0/4]=7;m.reg[0x15e4/4]=1;
        assert(!r128_cce_ages(c,&frame,&dispatch) && frame==7 && dispatch==1);
        m.stuck=1;unsigned queued=0;int e=0;
        uint32_t block[1024];for(unsigned i=0;i<1024;i++)block[i]=0x80000000u;
        while(!(e=r128_cce_queue(c,block,1024,NULL,0,0)))queued++;
        assert(e==-16 && queued>=60 && queued<64);
        uint32_t wptr=m.reg[0x714/4];unsigned char *ring=m.dma[0].p;
        unsigned char *copy=malloc(R128_CCE_RING_BYTES);assert(copy);memcpy(copy,ring,R128_CCE_RING_BYTES);
        assert(r128_cce_queue(c,block,1024,NULL,0,0)==-16 && m.reg[0x714/4]==wptr && !memcmp(copy,ring,R128_CCE_RING_BYTES));
        free(copy);
        assert(r128_cce_release(c)==-16 && r128_cce_running(c));   /* not idle: still running, nothing stopped */
        m.stuck=0;m.reg[0x710/4]=m.reg[0x714/4]&0x7fffffffu;
        assert(!r128_cce_release(c) && !r128_cce_running(c) && !m.reg[0x7fc/4]);
        assert(!r128_cce_release(c));   /* not running: nothing to do */
    }
    unsigned submits=m.submits;
    assert(r128_cce_submit_private(c,stream,R128_CCE_RING_BYTES/4,NULL,0)==-22 && m.submits==submits);
    m.stuck=1;assert(r128_cce_submit_private(c,stream,9,NULL,0)==-16 && m.delays>=20000);
    assert(r128_cce_destroy_private(c)==-16 && m.dma[0].p && m.dma[1].p && m.allocations && m.master);
    m.stuck=0;m.reg[0x710/4]=m.reg[0x714/4]&0x7fffffffu;
    assert(!r128_cce_destroy_private(c) && !m.allocations && !m.dma[0].p && !m.dma[1].p && !m.master && m.reg[0x17c/4]==1 && !m.reg[0xa18/4] && !m.reg[0x178/4]);
    /* Table allocation failure: pinned command pages remain recoverable. */
    m.fail_alloc=2;c=r128_cce_create(&h,firmware,sizeof(firmware));assert(c);
    assert(r128_cce_begin(c)==-12 && !m.master);assert(!r128_cce_destroy_private(c) && !m.allocations);
    puts("r128 PCI CCE: real upstream GART/firmware/init/start/stop/reset, private addresses, wrap, suspend/resume "
         "(DDX LeaveVT/EnterVT with the original R128_INIT steps after a power loss, fx-legacydrm round 3), bounded "
         "timeout, pinned retention and release; asynchronous queue (fx-legacydrm round 4): freelist reservation, "
         "CCE kept running, ring-full refusal writing nothing, release after idle PASS");
    /* fx-legacydrm: the original r128_irq.c on the shared DRI1 core. */
    irq_path(&h,firmware);
}
