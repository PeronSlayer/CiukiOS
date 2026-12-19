/* fx-ndis round 32 (agent G): system DMA (src/kernel/ndis/sysdma.c) against
 * a model of the two Intel 8237A controllers and the PC AT page registers:
 * the programming order (mask, clear byte pointer, mode, address low/high,
 * page, count-1 low/high, unmask), 8-bit and 16-bit channels (A16-A1 and
 * the even page), HalReadDmaCounter's count, the refusals, the map buffer
 * below 16 MiB, claims and their release or quarantine.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../src/kernel/ndis/sysdma.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct {
    bool masked[8];uint8_t mode[8],page[8];uint16_t address[8],count[8],current[8];
    bool flip[2];                      /* the byte pointer of each controller */
    uint16_t log[64];unsigned logs;    /* the ports written, in order (bounded) */
} m;
static int channel_of(uint16_t port,bool *count)
{
    if(port<8) { *count=port&1u;return port/2; }
    if(port>=0xc0 && port<0xd0 && !(port&1u)) { unsigned k=(port-0xc0u)/2u;*count=k&1u;return 4+(int)(k/2u); }
    return -1;
}
static void out(void *c,uint16_t port,uint8_t v)
{
    (void)c;if(m.logs<64) m.log[m.logs++]=port;
    static const uint16_t pages[8]={0x87,0x83,0x81,0x82,0x8f,0x8b,0x89,0x8a};
    for(unsigned i=0;i<8;i++) if(port==pages[i]) { m.page[i]=v;return; }
    if(port==0x0a || port==0xd4) { m.masked[(port==0xd4?4:0)+(v&3u)]=(v&4u)!=0;return; }
    if(port==0x0b || port==0xd6) { m.mode[(port==0xd6?4:0)+(v&3u)]=v;return; }
    if(port==0x0c || port==0xd8) { m.flip[port==0xd8]=false;return; }
    bool count;int ch=channel_of(port,&count);assert(ch>=0);
    bool *flip=&m.flip[ch>=4];uint16_t *r=count?&m.count[ch]:&m.address[ch];
    *r=*flip?(uint16_t)((*r&0x00ffu)|v<<8):(uint16_t)((*r&0xff00u)|v);*flip=!*flip;
    if(count) m.current[ch]=*r;
}
static uint8_t in(void *c,uint16_t port)
{
    (void)c;bool count;int ch=channel_of(port,&count);assert(ch>=0 && count);
    bool *flip=&m.flip[ch>=4];uint8_t v=*flip?(uint8_t)(m.current[ch]>>8):(uint8_t)m.current[ch];*flip=!*flip;return v;
}
static unsigned excluded;
static uint32_t exclude(void *c) { (void)c;excluded++;return 0x200; }
static void restore(void *c,uint32_t f) { (void)c;assert(f==0x200 && excluded);excluded--; }
static bool taken_by_other[8],claimed[8];static unsigned released,quarantined;
static int claim(void *c,unsigned ch,int *h,uint32_t *g)
{ (void)c;if(taken_by_other[ch] || claimed[ch]) return -16;claimed[ch]=true;*h=(int)(100+ch);*g=7;return 0; }
static void release(void *c,unsigned ch,int h,uint32_t g,bool q)
{ (void)c;assert(claimed[ch] && h==(int)(100+ch) && g==7 && m.masked[ch]);claimed[ch]=false;if(q) quarantined++;else released++; }
static uint32_t next_physical=0x00200000u;static unsigned buffers,kept;
static void *buffer(void *c,uint32_t bytes,uint32_t *physical)
{
    (void)c;void *p=aligned_alloc(4096,bytes);assert(p);
    uint32_t at=(next_physical+bytes-1u)&~(bytes-1u);*physical=at;next_physical=at+bytes;buffers++;return p;
}
static void buffer_free(void *c,void *p,uint32_t bytes,uint32_t physical,bool q)
{ (void)c;(void)bytes;(void)physical;assert(buffers);buffers--;if(q) kept++;free(p); }
static struct ndis_sysdma d;
static void reset(void)
{
    memset(&m,0,sizeof(m));for(unsigned i=0;i<8;i++) m.masked[i]=true;
    memset(&d,0,sizeof(d));d.ops=(struct ndis_sysdma_ops){0,out,in,exclude,restore,claim,release,buffer,buffer_free};
}
int main(void)
{
    reset();
    /* 8-bit channel 1, single mode, a 1600-byte NIC: a one-page map buffer, masked once registered. */
    struct ndis_sysdma_description q={.channel=1};unsigned i=9;
    assert(ndis_sysdma_register(&d,&q,1600,0x5000,&i)==NDIS_SYSDMA_SUCCESS && !i && claimed[1] && d.channel[0].bytes==4096);
    assert(!(d.channel[0].physical&4095u) && d.channel[0].physical<0x1000000u && m.masked[1] && !excluded);
    assert(ndis_sysdma_find(&d,0x5000)==0 && ndis_sysdma_find(&d,0x5001)==-1);
    /* Outbound 1500 bytes: mask, clear the byte pointer, mode 0x49 (single,
     * memory read, channel 1), address, page 0x83, count 1499, unmask. */
    const uint32_t ph=d.channel[0].physical;m.logs=0;
    assert(ndis_sysdma_setup(&d,0,0x7000,10,1500,true)==NDIS_SYSDMA_SUCCESS && d.channel[0].busy);
    static const uint16_t order[]={0x0a,0x0c,0x0b,0x02,0x02,0x83,0x03,0x03,0x0a};
    assert(m.logs==sizeof(order)/2 && !memcmp(m.log,order,sizeof(order)));
    assert(m.mode[1]==0x49 && m.address[1]==(ph&0xffffu) && m.page[1]==(uint8_t)(ph>>16) && m.count[1]==1499 && !m.masked[1]);
    /* A second setup while busy, a zero or oversized length: NDIS_STATUS_RESOURCES. */
    assert(ndis_sysdma_setup(&d,0,0x7000,10,1500,true)==NDIS_SYSDMA_RESOURCES);
    /* HalReadDmaCounter: count+1 bytes remaining; 0 after terminal count (0xffff). */
    m.current[1]=255;assert(ndis_sysdma_counter(&d,0)==256);
    m.current[1]=0xffff;assert(ndis_sysdma_counter(&d,0)==0 && !excluded);
    /* Complete: the channel masked; a mismatch is RESOURCES (released, incoherent). */
    uint32_t copy=7;
    assert(ndis_sysdma_complete(&d,0,0x7000,10,1500,true,&copy)==NDIS_SYSDMA_SUCCESS && !copy && m.masked[1] && !d.channel[0].busy);
    assert(ndis_sysdma_complete(&d,0,0x7000,10,1500,true,&copy)==NDIS_SYSDMA_RESOURCES);           /* none in progress */
    assert(ndis_sysdma_setup(&d,0,0x7000,0,0,false)==NDIS_SYSDMA_RESOURCES && ndis_sysdma_setup(&d,0,0x7000,0,4097,false)==NDIS_SYSDMA_RESOURCES);
    /* Inbound, demand mode with auto-initialize: mode 0x15 (demand, auto-init, memory write, channel 1). */
    d.channel[0].mode=0x10;
    assert(ndis_sysdma_setup(&d,0,0x7100,0,2048,false)==NDIS_SYSDMA_SUCCESS && m.mode[1]==0x15 && m.count[1]==2047);
    assert(ndis_sysdma_complete(&d,0,0x7100,4,2048,false,&copy)==NDIS_SYSDMA_RESOURCES && !copy && m.masked[1]);  /* other offset */
    d.channel[0].mode=0x40;
    assert(ndis_sysdma_setup(&d,0,0x7100,0,2048,false)==NDIS_SYSDMA_SUCCESS && m.mode[1]==0x45);
    assert(ndis_sysdma_complete(&d,0,0x7100,0,2048,false,&copy)==NDIS_SYSDMA_SUCCESS && copy==2048);
    /* 16-bit channel 5, unlimited length: the 128 KiB block, A16-A1 and the even page. */
    struct ndis_sysdma_description w={.width=1,.channel=5,.demand=1};
    assert(ndis_sysdma_register(&d,&w,0xffffffffu,0x5100,&i)==NDIS_SYSDMA_SUCCESS && i==1 && d.channel[1].bytes==131072);
    const uint32_t wp=d.channel[1].physical;
    assert(!(wp&0x1ffffu) && wp<0x1000000u);
    assert(ndis_sysdma_setup(&d,1,0x7200,0,1001,true)==NDIS_SYSDMA_RESOURCES);                       /* odd bytes on a word channel */
    m.logs=0;assert(ndis_sysdma_setup(&d,1,0x7200,0,1000,true)==NDIS_SYSDMA_SUCCESS);
    static const uint16_t order16[]={0xd4,0xd8,0xd6,0xc4,0xc4,0x8b,0xc6,0xc6,0xd4};
    assert(m.logs==sizeof(order16)/2 && !memcmp(m.log,order16,sizeof(order16)));
    assert(m.mode[5]==0x09 && m.address[5]==((wp>>1)&0xffffu) && m.page[5]==(uint8_t)((wp>>16)&0xfeu) && m.count[5]==499);
    m.current[5]=99;assert(ndis_sysdma_counter(&d,1)==200);                                            /* words */
    /* Refusals: no adapter for the description, a claim held elsewhere, a
     * channel already the host's, no record left, a buffer out of reach. */
    struct ndis_sysdma_description bad[]={{.channel=4},{.channel=8},{.channel=5},{.width=1,.channel=1},{.width=2,.channel=6},
                                          {.channel=2,.port=1}};
    for(unsigned k=0;k<sizeof(bad)/sizeof(bad[0]);k++) assert(ndis_sysdma_register(&d,&bad[k],4096,0x5200,&i)==NDIS_SYSDMA_RESOURCES);
    struct ndis_sysdma_description three={.channel=3};
    assert(ndis_sysdma_register(&d,&three,4096,0x5200,&i)==NDIS_SYSDMA_RESOURCES && !claimed[3]);       /* both records taken */
    ndis_sysdma_deregister(&d,1);assert(!claimed[5] && released==1 && m.masked[5] && buffers==1 && !d.channel[1].live);
    taken_by_other[3]=true;
    assert(ndis_sysdma_register(&d,&three,4096,0x5200,&i)==NDIS_SYSDMA_RESOURCE_CONFLICT && buffers==1);
    assert(ndis_sysdma_register(&d,&q,4096,0x5200,&i)==NDIS_SYSDMA_RESOURCE_CONFLICT);                  /* channel 1 is already ours */
    taken_by_other[3]=false;next_physical=0x00ff8000u;
    assert(ndis_sysdma_register(&d,&three,131072,0x5200,&i)==NDIS_SYSDMA_RESOURCES);                    /* at 16 MiB: out of reach */
    assert(!claimed[3] && released==2 && buffers==1);
    next_physical=0x00300000u;
    assert(ndis_sysdma_register(&d,&three,4096,0x5200,&i)==NDIS_SYSDMA_SUCCESS && i==1);
    /* Host stop: masked (the fence), then quarantined claims and kept buffers. */
    assert(ndis_sysdma_setup(&d,1,0x7300,0,100,true)==NDIS_SYSDMA_SUCCESS && !m.masked[3]);
    assert(ndis_sysdma_fence(&d)==2 && m.masked[1] && m.masked[3] && !d.channel[1].busy);
    ndis_sysdma_stop(&d,true);
    assert(quarantined==2 && kept==2 && !buffers && !claimed[1] && !claimed[3] && !d.channel[0].live && !d.channel[1].live);
    assert(!ndis_sysdma_fence(&d) && !excluded);
    /* Full-MAC bus-master cascade has a claim and mask, with no transfer
     * buffer. Fencing/quarantine must still visit it; slave operations do
     * not read or reprogram its count registers. */
    reset();m.logs=0;i=9;
    assert(ndis_sysdma_register_master(&d,4,0x6000,&i)==NDIS_SYSDMA_RESOURCES);
    assert(ndis_sysdma_register_master(&d,3,0x6000,&i)==NDIS_SYSDMA_SUCCESS && i==0 && !buffers);
    assert(d.channel[0].cascade && !d.channel[0].buffer && claimed[3] && m.mode[3]==0xc3 && !m.masked[3]);
    static const uint16_t cascade_order[]={0x0a,0x0b,0x0a};
    assert(m.logs==3 && !memcmp(m.log,cascade_order,sizeof(cascade_order)));
    assert(ndis_sysdma_register_master(&d,3,0x6100,&i)==NDIS_SYSDMA_RESOURCE_CONFLICT);
    assert(ndis_sysdma_setup(&d,0,1,0,1,true)==NDIS_SYSDMA_RESOURCES && !ndis_sysdma_counter(&d,0));
    copy=9;assert(ndis_sysdma_complete(&d,0,1,0,1,true,&copy)==NDIS_SYSDMA_RESOURCES && !copy);
    assert(ndis_sysdma_fence(&d)==1 && m.masked[3]);
    ndis_sysdma_stop(&d,true);assert(!d.channel[0].live && !claimed[3] && quarantined==3 && !buffers);
    assert(ndis_sysdma_register_master(&d,5,0x6200,&i)==NDIS_SYSDMA_SUCCESS && m.mode[5]==0xc1);
    ndis_sysdma_deregister(&d,i);assert(m.masked[5] && !claimed[5] && !buffers);
    puts("PASS round 32 system DMA: 8237A programming (8-bit, 16-bit), counter, refusals, claims, map buffers below 16 MiB, fence");
    return 0;
}
