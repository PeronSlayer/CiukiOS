/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/ndis/firmware_resources.h"
static const uint8_t current[]={
    0x47,1,0xf8,2,0xf8,2,8,8, /* SIR */
    0x23,8,0,1,               /* IRQNoFlags must not replace this IRQ */
    0x47,1,0x30,1,0x30,1,8,8,/* FIR */
    0x2a,2,1,                 /* DMA 8/16 */
    0x72,0xaa,0xbb,            /* vendor descriptor */
    0x79,0};
static const uint8_t possible[]={
    0x47,1,0xf8,2,0xf8,3,8,8, /* independent SIR */
    0x31,0,                   /* preferred dependent set */
    0x23,0x20,0,1,
    0x47,1,0x30,1,0x30,1,8,8,
    0x2a,2,1,
    0x31,2,                   /* suboptimal dependent set */
    0x23,0x80,0,1,
    0x47,1,0x78,1,0x78,1,8,8,
    0x2a,8,0,
    0x38,0x79,0};
static int occupied_first(void *ctx,unsigned type,uint32_t start,uint32_t length,bool shared)
{
    (void)ctx;(void)length;(void)shared;
    return type==NDIS_CM_MEM && start<0xc01000;
}
int main(void)
{
    struct ndis_cm_requirements q;struct ndis_cm_assignment a,b;uint32_t bytes;
    assert(ndis_fw_requirements(possible,sizeof(possible),&q,&bytes) && bytes==sizeof(possible));
    assert(q.configs==2 && q.config[0].count==4 && q.config[1].count==4);
    uint32_t problem;const char *why;
    assert(ndis_cm_allocate(&q,NULL,NULL,NULL,&a,&problem,&why));
    assert(a.count==4 && a.item[0].start==0x2f8 && a.item[1].start==5 && a.item[2].start==0x130 && a.item[3].start==1);
    uint8_t out[sizeof(current)];memset(out,0xa5,sizeof(out));
    assert(ndis_fw_encode(current,sizeof(current),&a,out,sizeof(out)));
    assert(!memcmp(out+22,current+22,5)); /* opaque vendor and EndTag */
    assert(ndis_fw_current(out,sizeof(out),&b,&bytes) && ndis_fw_same(&a,&b));
    assert(out[8]==0x23 && out[9]==0x20 && out[10]==0 && out[11]==1);
    assert(ndis_fw_encode(out,sizeof(out),&a,out,sizeof(out)));
    /* No short reads and no partial writes on refusal. */
    for(unsigned n=0;n<sizeof(current);n++) {
        assert(!ndis_fw_current(current,n,&b,NULL));
        assert(!ndis_fw_requirements(current,n,&q,NULL));
        memset(out,0xa5,sizeof(out));assert(!ndis_fw_encode(current,n,&a,out,sizeof(out)));
        for(unsigned j=0;j<sizeof(out);j++) assert(out[j]==0xa5);
    }
    a.item[0].start=0xffff;assert(!ndis_fw_encode(current,sizeof(current),&a,out,sizeof(out)));
    /* Two independent dependent groups expand to the Cartesian product. */
    const uint8_t groups[]={0x30,0x22,0x20,0,0x30,0x22,0x80,0,0x38,
                           0x30,0x2a,2,0,0x30,0x2a,8,0,0x38,0x79,0};
    assert(ndis_fw_requirements(groups,sizeof(groups),&q,NULL) && q.configs==4);
    for(unsigned i=0;i<4;i++) {
        assert(q.config[i].count==2);
        assert(q.entry[q.config[i].first].mask==(i%2?128:32));
        assert(q.entry[q.config[i].first+1].mask==(i/2?8:2));
    }
    /* A disabled IRQ retains a usable template; reactivation supplies it. */
    uint8_t disabled[]={0x22,0,0,0x79,0};
    a=(struct ndis_cm_assignment){.count=1,.item={{NDIS_CM_IRQ,0,0,9,1}}};
    assert(ndis_fw_encode(disabled,sizeof(disabled),&a,disabled,sizeof(disabled)));
    assert(disabled[1]==0 && disabled[2]==2 && ndis_fw_current(disabled,sizeof(disabled),&b,NULL) && ndis_fw_same(&a,&b));
    /* A supplied checksum is verified and regenerated, including aliasing. */
    disabled[4]=1;assert(!ndis_fw_current(disabled,sizeof(disabled),&b,NULL));
    uint8_t sum=0;disabled[4]=0;for(unsigned i=0;i<sizeof(disabled);i++) sum+=disabled[i];disabled[4]=(uint8_t)-sum;
    a.item[0].start=10;assert(ndis_fw_encode(disabled,sizeof(disabled),&a,disabled,sizeof(disabled)));
    assert(ndis_fw_current(disabled,sizeof(disabled),&b,NULL) && ndis_fw_same(&a,&b));
    const uint8_t mem[]={0x81,9,0,1,0,0xc0,0,0xc0,1,0,0x10,0,0x86,9,0,1,0,0,0,0xd0,0,0x10,0,0,0x79,0};
    assert(ndis_fw_current(mem,sizeof(mem),&a,NULL) && a.count==2 && a.item[0].start==0xc00000 && a.item[0].length==0x1000);
    assert(!a.item[0].flags && a.item[1].flags==NDIS_CM_MEM_32BIT);
    uint8_t memory[sizeof(mem)];a.item[0].start=0xd00000;a.item[1].start=0xc0000000;
    assert(ndis_fw_encode(mem,sizeof(mem),&a,memory,sizeof(memory)));
    assert(ndis_fw_current(memory,sizeof(memory),&b,NULL) && ndis_fw_same(&a,&b));
    a.item[0].start=0xfff000;a.item[0].length=0x2000;
    memset(memory,0xa5,sizeof(memory));
    assert(!ndis_fw_encode(mem,sizeof(mem),&a,memory,sizeof(memory)));
    for(unsigned i=0;i<sizeof(memory);i++) assert(memory[i]==0xa5);
    const uint8_t attributes[]={0x4b,0,3,8,0x86,9,0,0,0,0,0,0xd0,0,0x10,0,0,0x79,0};
    assert(ndis_fw_current(attributes,sizeof(attributes),&a,NULL) && a.count==2);
    assert(a.item[0].flags==NDIS_CM_DECODE_10 && a.item[1].flags==(NDIS_CM_MEM_32BIT|NDIS_CM_MEM_READONLY));
    /* ACPI Table 6.40: alignment is bytes, and zero means 64 KiB.
     * The first decode is occupied, so CM must choose the next legal one. */
    uint8_t aligned[]={0x81,9,0,1,0,0xc0,0,0xc2,0,0x10,0x10,0,0x79,0};
    const struct ndis_cm_claims claims={occupied_first,NULL};
    assert(ndis_fw_requirements(aligned,sizeof(aligned),&q,NULL));
    assert(ndis_cm_allocate(&q,NULL,NULL,&claims,&a,&problem,&why) && a.item[0].start==0xc01000);
    aligned[8]=aligned[9]=0;
    assert(ndis_fw_requirements(aligned,sizeof(aligned),&q,NULL));
    assert(ndis_cm_allocate(&q,NULL,NULL,&claims,&a,&problem,&why) && a.item[0].start==0xc10000);
    /* Attribute changes that this exact template cannot encode fail before
     * any output write, rather than after _SRS has touched hardware. */
    assert(ndis_fw_current(current,sizeof(current),&a,NULL));
    const struct ndis_cm_assignment saved=a;
    for(unsigned item=0;item<a.count;item++) {
        a=saved;
        a.item[item].flags^=a.item[item].type==NDIS_CM_IRQ?0x80u:
                           a.item[item].type==NDIS_CM_DMA?NDIS_CM_DMA_16:NDIS_CM_IO_MEMORY;
        memset(out,0xa5,sizeof(out));
        assert(!ndis_fw_encode(current,sizeof(current),&a,out,sizeof(out)));
        for(unsigned j=0;j<sizeof(out);j++) assert(out[j]==0xa5);
    }
    puts("PASS firmware resource streams: dependent configurations, exact _SRS templates, readback, checksums and atomic refusal");
}
