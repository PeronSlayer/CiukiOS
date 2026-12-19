/* fx-ndis round 26 (lead decision 2): the PnP manager's resource assignment
 * (src/kernel/ndis/pnp_resources.c) against ReactOS 0.4.15 pnpres.c
 * semantics with the isolated host's arbiter.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "src/kernel/ndis/pnp_resources.h"
static void le16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static void le32(uint8_t *p,uint32_t v) { le16(p,(uint16_t)v);le16(p+2,(uint16_t)(v>>16)); }
static uint32_t g32(const uint8_t *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
/* An IO_RESOURCE_REQUIREMENTS_LIST under construction. */
static uint8_t req[NDIS_PNP_LIST_BYTES];static uint32_t req_at,req_list;
static void req_begin(void) { memset(req,0,sizeof(req));le32(req+4,5);req_at=0x20; }
static void req_new_list(void) { req_list=req_at;le16(req+req_at,1);le16(req+req_at+2,1);req_at+=8;le32(req+0x1c,g32(req+0x1c)+1); }
static void req_add(uint8_t option,uint8_t type,uint32_t a,uint32_t b,uint32_t min,uint32_t max)
{
    uint8_t *d=req+req_at;memset(d,0,32);d[0]=option;d[1]=type;d[2]=1;
    if(type==NDIS_PNP_PORT || type==NDIS_PNP_MEMORY) { le32(d+8,a);le32(d+12,b);le32(d+16,min);le32(d+24,max); }
    else if(type==NDIS_PNP_INTERRUPT || type==NDIS_PNP_DMA) { le32(d+8,min);le32(d+12,max); }
    else { le32(d+8,a);le32(d+12,b);le32(d+16,min); }
    req_at+=32;le32(req+req_list+4,g32(req+req_list+4)+1);le32(req,req_at);
}
static uint8_t raw[NDIS_PNP_LIST_BYTES],translated[NDIS_PNP_LIST_BYTES];
static uint32_t bytes,problem;static const char *why;
static int assign(const struct ndis_pnp_function *f,const uint8_t *boot,uint32_t boot_bytes,int with_req)
{ return ndis_pnp_assign(f,boot,boot_bytes,with_req?req:0,with_req?g32(req):0,raw,translated,sizeof(raw),&bytes,&problem,&why); }
int main(void)
{
    /* The function: memory 0xfebf0000+0x1000, port 0xd000+0x100, line 10 (a partial list as the host builds it). */
    uint8_t partial[8+3*16]={0};le16(partial,1);le16(partial+2,1);le32(partial+4,3);
    partial[8]=3;le32(partial+12,0xfebf0000u);le32(partial+20,0x1000);
    partial[24]=1;le16(partial+26,1);le32(partial+28,0xd000);le32(partial+36,0x100);
    partial[40]=2;partial[41]=3;le32(partial+44,10);le32(partial+48,10);le32(partial+52,1);
    struct ndis_pnp_function f;
    assert(ndis_pnp_function_from_partial(&f,partial,sizeof(partial),2) && f.count==2 && f.irq==10 && f.bus_number==2);
    uint8_t twice[sizeof(partial)];memcpy(twice,partial,sizeof(partial));twice[8]=2;le32(twice+16,10);
    assert(!ndis_pnp_function_from_partial(&f,twice,sizeof(twice),0));                      /* two interrupts */
    memcpy(twice,partial,sizeof(partial));le32(twice+20,0);assert(!ndis_pnp_function_from_partial(&f,twice,sizeof(twice),0));
    assert(!ndis_pnp_function_from_partial(&f,partial,sizeof(partial)-1,0));
    assert(ndis_pnp_function_from_partial(&f,partial,sizeof(partial),2));
    /* The function's own pair: one full descriptor, PCIBus, its bus number; line 10 -> IRQL 17, vector 0x3a. */
    assert(ndis_pnp_function_lists(partial,sizeof(partial),2,raw,translated,sizeof(raw),&bytes) && bytes==12+sizeof(partial));
    assert(g32(raw)==1 && g32(raw+4)==5 && g32(raw+8)==2 && !memcmp(raw+12,partial,sizeof(partial)));
    assert(g32(translated+12+44-8+8)==17 && g32(translated+12+48-8+8)==0x3a && g32(translated+12+12)==0xfebf0000u);
    assert(!ndis_pnp_function_lists(partial,sizeof(partial),2,raw,translated,20,&bytes));
    uint32_t offset,size;assert(ndis_pnp_partial_of(raw,bytes,&offset,&size) && offset==12 && size==sizeof(partial));
    /* Nothing asked: no resources. */
    assert(assign(&f,0,0,0) && !bytes);
    /* Memory: Start steps from MinimumAddress by Alignment (ReactOS IopFindMemoryResource), the first free one. */
    req_begin();req_new_list();req_add(0,NDIS_PNP_MEMORY,0x100,0x100,0xfebf0080u,0xfebfffffu);
    assert(assign(&f,0,0,1) && bytes==36 && raw[20]==3 && g32(raw+24)==0xfebf0080u && g32(raw+32)==0x100 && g32(raw+16)==1);
    req_begin();req_new_list();req_add(0,NDIS_PNP_MEMORY,0x1000,0x1000,0xfe000000u,0xffffffffu);
    assert(assign(&f,0,0,1) && g32(raw+24)==0xfebf0000u);
    req_begin();req_new_list();req_add(0,NDIS_PNP_MEMORY,0x80,0x300,0xfebf0010u,0xfebf0fffu);  /* 0x10, 0x310, ... */
    assert(assign(&f,0,0,1) && g32(raw+24)==0xfebf0010u);
    req_begin();req_new_list();req_add(0,NDIS_PNP_MEMORY,0x2000,1,0,0xffffffffu);             /* larger than the BAR */
    assert(!assign(&f,0,0,1) && problem==NDIS_PNP_PROBLEM_NORMAL_CONFLICT && !strcmp(why,"resource-conflict"));
    req_begin();req_new_list();req_add(0,NDIS_PNP_MEMORY,0x10,0,0xfebf0ff8u,0xfebf1007u);     /* straddles the end */
    assert(!assign(&f,0,0,1));
    req_begin();req_new_list();req_add(0,NDIS_PNP_PORT,0x10,0x10,0xfebf0000u,0xfebf0fffu);    /* memory range asked as port */
    assert(!assign(&f,0,0,1));
    req_begin();req_new_list();req_add(0,NDIS_PNP_PORT,0x10,0,0xd0f0,0xd0ef);                 /* Max below Min */
    assert(!assign(&f,0,0,1));
    req_begin();req_new_list();req_add(0,NDIS_PNP_PORT,0,0,0xd000,0xd0ff);                    /* zero length */
    assert(!assign(&f,0,0,1));
    /* Preferred, then its alternatives; a later required descriptor still applies. */
    req_begin();req_new_list();
    req_add(NDIS_PNP_PREFERRED,NDIS_PNP_INTERRUPT,0,0,3,3);req_add(NDIS_PNP_ALTERNATIVE,NDIS_PNP_INTERRUPT,0,0,4,5);
    req_add(NDIS_PNP_ALTERNATIVE,NDIS_PNP_INTERRUPT,0,0,9,11);req_add(0,NDIS_PNP_PORT,0x20,0x20,0xd000,0xd0ff);
    assert(assign(&f,0,0,1) && g32(raw+16)==2 && raw[20]==2 && g32(raw+24)==10 && g32(raw+28)==10 && g32(raw+32)==0xffffffffu);
    assert(raw[36]==1 && g32(raw+40)==0xd000 && g32(raw+48)==0x20);
    assert(g32(translated+24)==17 && g32(translated+28)==0x3a && g32(translated+40)==0xd000);
    /* A preferred descriptor found: its alternatives are skipped. */
    req_begin();req_new_list();req_add(NDIS_PNP_PREFERRED,NDIS_PNP_INTERRUPT,0,0,10,10);req_add(NDIS_PNP_ALTERNATIVE,NDIS_PNP_INTERRUPT,0,0,0,15);
    assert(assign(&f,0,0,1) && g32(raw+16)==1);
    /* No alternative fits: this list fails; the second alternative list is used. */
    req_begin();req_new_list();req_add(NDIS_PNP_PREFERRED,NDIS_PNP_INTERRUPT,0,0,3,3);req_add(NDIS_PNP_ALTERNATIVE,NDIS_PNP_INTERRUPT,0,0,4,5);
    req_new_list();req_add(0,NDIS_PNP_PORT,0x10,0x10,0xd080,0xd0ff);
    assert(assign(&f,0,0,1) && g32(raw+16)==1 && raw[20]==1 && g32(raw+24)==0xd080);
    /* A required DMA channel or bus number: never free in the host. */
    req_begin();req_new_list();req_add(0,NDIS_PNP_DMA,0,0,0,7);assert(!assign(&f,0,0,1));
    req_begin();req_new_list();req_add(0,NDIS_PNP_DMA,0,0,0,7);req_new_list();req_add(0,NDIS_PNP_INTERRUPT,0,0,10,10);
    assert(assign(&f,0,0,1) && raw[20]==2);
    /* ConfigData is the list's priority, not a resource; device-private data is passed through. */
    req_begin();req_new_list();req_add(0,NDIS_PNP_CONFIG_DATA,0x2000,0,0,0);req_add(0,NDIS_PNP_DEVICE_PRIVATE,0x11,0x22,0x33,0);
    assert(assign(&f,0,0,1) && g32(raw+16)==1 && raw[20]==NDIS_PNP_DEVICE_PRIVATE && g32(raw+24)==0x11 && g32(raw+28)==0x22 && g32(raw+32)==0x33);
    /* Malformed requirements: a device problem, never a fault. */
    req_begin();req_new_list();req_add(0,NDIS_PNP_PORT,0x10,0x10,0xd000,0xd0ff);
    le32(req,g32(req)+4);assert(!ndis_pnp_assign(&f,0,0,req,g32(req)-4,raw,translated,sizeof(raw),&bytes,&problem,&why) &&
                                problem==NDIS_PNP_PROBLEM_NORMAL_CONFLICT && !strcmp(why,"requirements-malformed"));
    req_begin();le32(req,0x20);assert(!ndis_pnp_io_valid(req,0x20));                                      /* no list */
    req_begin();req_new_list();le32(req,0x28);assert(!ndis_pnp_io_valid(req,0x28));                        /* Count 0 */
    req_begin();req_new_list();req_add(0,NDIS_PNP_PORT,0x10,0x10,0xd000,0xd0ff);le32(req+0x24,1000);
    assert(!ndis_pnp_io_valid(req,g32(req)));
    /* A boot configuration inside the function is kept; the requirements add what it lacks; its
     * device-specific tail stays last. */
    uint8_t boot[4+16+16+16+4]={0};le32(boot,1);le32(boot+4,5);le16(boot+12,1);le16(boot+14,1);le32(boot+16,2);
    boot[20]=1;le32(boot+24,0xd000);le32(boot+32,0x10);
    boot[36]=NDIS_PNP_DEVICE_SPECIFIC;le32(boot+40,4);le32(boot+52,0xa5a5a5a5u);
    uint32_t boot_size;assert(ndis_pnp_cm_valid(boot,sizeof(boot),&boot_size) && boot_size==sizeof(boot));
    req_begin();req_new_list();req_add(0,NDIS_PNP_PORT,0x10,0x10,0xd000,0xd0ff);req_add(0,NDIS_PNP_INTERRUPT,0,0,10,10);
    assert(assign(&f,boot,sizeof(boot),1) && bytes==sizeof(boot)+16 && g32(raw+16)==3 && raw[20]==1 && g32(raw+24)==0xd000 &&
           raw[36]==2 && g32(raw+44)==10 && raw[52]==NDIS_PNP_DEVICE_SPECIFIC && g32(raw+56)==4 && g32(raw+68)==0xa5a5a5a5u);
    /* A conflicting boot configuration is dropped and made from the requirements. */
    le32(boot+24,0xe000);
    assert(assign(&f,boot,sizeof(boot),1) && g32(raw+16)==2 && g32(raw+24)==0xd000 && raw[36]==2);
    assert(assign(&f,boot,sizeof(boot),0) && !bytes);                 /* without requirements: no resources (ReactOS) */
    /* Two full descriptors: not used as a boot configuration here. */
    uint8_t two[4+32+16]={0};le32(two,2);le32(two+16,1);two[20]=1;le32(two+24,0xd000);le32(two+32,1);   /* second: Count 0 */
    assert(ndis_pnp_cm_valid(two,sizeof(two),&boot_size) && boot_size==sizeof(two));
    req_begin();req_new_list();req_add(0,NDIS_PNP_PORT,0x10,0x10,0xd000,0xd0ff);
    assert(assign(&f,two,sizeof(two),1) && g32(raw+16)==1);
    /* CM list validation: a device-specific descriptor not last, a DataSize past the end, too many lists. */
    uint8_t ds[4+16+16+16]={0};le32(ds,1);le32(ds+16,2);ds[20]=NDIS_PNP_DEVICE_SPECIFIC;ds[36]=1;
    assert(!ndis_pnp_cm_valid(ds,sizeof(ds),0));
    ds[20]=1;ds[36]=NDIS_PNP_DEVICE_SPECIFIC;le32(ds+40,1);assert(!ndis_pnp_cm_valid(ds,sizeof(ds),0));   /* data past the end */
    le32(ds+40,0);assert(ndis_pnp_cm_valid(ds,sizeof(ds),0));
    le32(ds,9);assert(!ndis_pnp_cm_valid(ds,sizeof(ds),0));
    assert(!ndis_pnp_cm_valid(ds,3,0));
    /* A boot interrupt line above 15 cannot be translated by the x86 HAL here. */
    struct ndis_pnp_function wide=f;wide.irq=20;
    uint8_t line[4+16+16]={0};le32(line,1);le32(line+16,1);line[20]=2;le32(line+24,20);le32(line+28,20);
    assert(!assign(&wide,line,sizeof(line),0) && problem==NDIS_PNP_PROBLEM_TRANSLATION_FAILED);
    /* The output must fit the caller's capacity. */
    req_begin();req_new_list();req_add(0,NDIS_PNP_PORT,0x10,0x10,0xd000,0xd0ff);
    assert(!ndis_pnp_assign(&f,0,0,req,g32(req),raw,translated,30,&bytes,&problem,&why) && !strcmp(why,"resource-list-size"));
    printf("PASS round 26 PnP resource assignment: function lists and translation, memory/port alignment from MinimumAddress, "
           "preferred and alternative descriptors, alternative lists, DMA/bus numbers refused, ConfigData skipped, device-private "
           "passed through, boot configuration kept or dropped, device-specific tail last, malformed lists, capacity\n");
    return 0;
}
