/* SPDX-License-Identifier: MIT
 * Original init/GART/firmware/ring lifecycle, independent PCI/MMIO model. */
#include "src/kernel/drivers/video/rage128/mesa_cce.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
struct model {
    uint32_t reg[0x4000/4];
    struct { void *p;uint32_t bus,bytes; } dma[2];
    unsigned allocations,barriers,delays,firmware,submits,masters;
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
    struct model *m=ctx;m->reg[reg/4]=value;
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
    unsigned submits=m.submits;
    assert(r128_cce_submit_private(c,stream,R128_CCE_RING_BYTES/4,NULL,0)==-22 && m.submits==submits);
    m.stuck=1;assert(r128_cce_submit_private(c,stream,9,NULL,0)==-16 && m.delays>=20000);
    assert(r128_cce_destroy_private(c)==-16 && m.dma[0].p && m.dma[1].p && m.allocations && m.master);
    m.stuck=0;m.reg[0x710/4]=m.reg[0x714/4]&0x7fffffffu;
    assert(!r128_cce_destroy_private(c) && !m.allocations && !m.dma[0].p && !m.dma[1].p && !m.master && m.reg[0x17c/4]==1 && !m.reg[0xa18/4] && !m.reg[0x178/4]);
    /* Table allocation failure: pinned command pages remain recoverable. */
    m.fail_alloc=2;c=r128_cce_create(&h,firmware,sizeof(firmware));assert(c);
    assert(r128_cce_begin(c)==-12 && !m.master);assert(!r128_cce_destroy_private(c) && !m.allocations);
    puts("r128 PCI CCE: real upstream GART/firmware/init/start/stop/reset, private addresses, wrap, bounded timeout, pinned retention and release PASS");
}
