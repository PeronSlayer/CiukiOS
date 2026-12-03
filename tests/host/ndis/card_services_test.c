/* Authored packet/memory/socket model; no original code executes.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "src/kernel/ndis/card_services.h"
#include "src/kernel/drivers/pcmcia/pccard_client.h"
struct pcc_dev { uint32_t generation;unsigned references;bool live; };
struct pcc_tuple { struct pcc_dev *device;uint32_t generation;unsigned position; };
static struct pcc_dev device={.generation=9,.live=true};
static unsigned cursors,records,writes;
static bool fail_allocation,fail_write;
static unsigned char guest[1024];
static uint32_t value32(const unsigned char *p)
{ return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
uint32_t pcc_generation(struct pcc_dev *d) { return d->generation; }
unsigned pcc_socket_count(void) { return 3; }
bool pcc_owned(struct pcc_dev *d,uint32_t g) { return d->live && d->generation==g; }
bool pcc_retain(struct pcc_dev *d,uint32_t g)
{ if(!pcc_owned(d,g))return false;d->references++;return true; }
void pcc_release(struct pcc_dev *d) { assert(d->references);d->references--; }
int pcc_snapshot(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{ if(!pcc_owned(d,g))return -ENODEV;*s=(struct pcc_state){.socket=2,.func=1};return 0; }
int pcc_tuple_open(struct pcc_dev *d,uint32_t g,uint8_t code,unsigned attributes,struct pcc_tuple **out)
{
    *out=NULL;if(attributes>3 || code!=0x1b)return -EINVAL;
    if(!pcc_retain(d,g))return -ENODEV;
    struct pcc_tuple *t=calloc(1,sizeof(*t));assert(t);*t=(struct pcc_tuple){.device=d,.generation=g};
    *out=t;cursors++;return 0;
}
int pcc_tuple_clone(struct pcc_tuple *t,uint8_t code,unsigned attributes,struct pcc_tuple **out)
{
    int e=pcc_tuple_open(t->device,t->generation,code,attributes,out);if(!e)(*out)->position=t->position;return e;
}
int pcc_tuple_next(struct pcc_tuple *t,uint8_t *code,uint8_t *length)
{
    if(!pcc_owned(t->device,t->generation))return -ENODEV;
    if(t->position==2)return -ENOSPC;
    *code=0x1b;*length=(uint8_t)(2+t->position++);return 0;
}
int pcc_tuple_read(struct pcc_tuple *t,unsigned offset,void *out,size_t cap,size_t *copied,size_t *length)
{
    if(!pcc_owned(t->device,t->generation))return -ENODEV;
    *length=1+t->position;if(offset>*length)return -EINVAL;
    *copied=*length-offset;if(*copied>cap)*copied=cap;
    for(size_t i=0;i<*copied;i++)((uint8_t *)out)[i]=(uint8_t)(t->position*10+offset+i);
    return 0;
}
void pcc_tuple_close(struct pcc_tuple *t)
{ if(t) { pcc_release(t->device);assert(cursors);cursors--;free(t); } }
static bool access_memory(void *ctx,uint32_t at,uint32_t bytes,bool write)
{ assert(ctx==guest && write);return at>=0x10000 && at-0x10000<=sizeof(guest) && bytes<=sizeof(guest)-(at-0x10000); }
static bool read_memory(void *ctx,uint32_t at,void *out,uint32_t bytes)
{ if(!access_memory(ctx,at,bytes,true))return false;memcpy(out,guest+(at-0x10000),bytes);return true; }
static bool write_memory(void *ctx,uint32_t at,const void *in,uint32_t bytes)
{ if(fail_write || !access_memory(ctx,at,bytes,true))return false;writes++;memcpy(guest+(at-0x10000),in,bytes);return true; }
static void *allocate(void *ctx,size_t bytes)
{ assert(ctx==guest);if(fail_allocation)return NULL;void *p=calloc(1,bytes);if(p)records++;return p; }
static void release_memory(void *ctx,void *p,size_t bytes)
{ assert(ctx==guest && bytes && records);records--;free(p); }
int main(void)
{
    struct ndis_card_services engine={0};struct ndis_vxd_card_owner owner;
    struct ndis_card_memory memory={guest,access_memory,read_memory,write_memory,allocate,release_memory};
    struct ndis_vxd_backend backend={0};
    assert(ndis_card_services_owner(&engine,&device,&memory,&owner));
    assert(ndis_vxd_backend_open(&backend,7,NULL,&owner) && device.references==1);
    uint32_t version=0;assert(backend.provider.card_version(&backend,7,&version) && version==0x400);
    struct ndis_vxd_card_call call={.function=0xb,.bytes=14,.buffer=0x10000};
    assert(backend.provider.card_services(&backend,7,&call) && !call.status && guest[2]=='C' && guest[3]=='S');
    assert(guest[0]==14 && guest[4]==3 && guest[8]==0x10 && guest[9]==2 && !guest[12]);
    call.bytes=64;
    assert(backend.provider.card_services(&backend,7,&call) && !call.status && !strcmp((char *)guest+14,"CiukiOS Card Services"));
    memset(guest,0,sizeof(guest));call.function=7;call.bytes=18;
    guest[0]=2;guest[1]=1;guest[4]=0x1b;
    assert(backend.provider.card_services(&backend,7,&call) && !call.status && guest[16]==0x1b && guest[17]==2);
    uint8_t first[18];memcpy(first,guest,18);assert(value32(first+8) && value32(first+12)==7);
    /* A copied packet is an independent iterator over the same insertion. */
    call.function=10;
    assert(backend.provider.card_services(&backend,7,&call) && !call.status && guest[17]==3);
    uint8_t second[18];memcpy(second,guest,18);assert(value32(second+8)!=value32(first+8));
    memcpy(guest,first,18);
    assert(backend.provider.card_services(&backend,7,&call) && !call.status && guest[17]==3);
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x1f);
    memcpy(guest,first,18);guest[16]=255;guest[17]=0;call.function=13;call.bytes=22;
    assert(backend.provider.card_services(&backend,7,&call) && !call.status && guest[18]==2 && !guest[19] && guest[20]==10 && guest[21]==11);
    memcpy(guest,second,16);guest[16]=255;guest[17]=255;guest[5]=1;
    assert(backend.provider.card_services(&backend,7,&call) && !call.status && guest[18]==3 && guest[20]==21 && guest[21]==22);
    unsigned n=writes,allocated=records;
    memcpy(guest,first,18);call.function=7;call.bytes=17;
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x1b && writes==n && records==allocated);
    call.bytes=18;call.buffer=UINT32_MAX-1;
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x1c && writes==n);
    call.buffer=0x10000;guest[1]=2;
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x0b);guest[1]=1;
    fail_allocation=true;
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x20 && records==allocated);fail_allocation=false;
    fail_write=true;
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x1c && records==allocated);fail_write=false;
    call.function=10;guest[12]=8;
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x1c && records==allocated);
    call.function=0x10;
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x15); /* registration is not a success stub */
    device.live=false;struct ndis_vxd_card_call before=call;
    assert(!backend.provider.card_services(&backend,7,&call) && !memcmp(&call,&before,sizeof(call)));
    ndis_vxd_backend_revoke(&backend);engine.in_service=1;
    assert(!ndis_vxd_backend_close(&backend) && device.references && records);
    engine.in_service=0;assert(ndis_vxd_backend_close(&backend) && !device.references && !records && !cursors);
    device.generation++;device.live=true;
    assert(!owner.acquire(owner.context,owner.generation,8)); /* new insertion cannot revive the old owner */
    puts("PASS Card Services tuple packets: repeated/copyable cursors, bounded tuple data, stale tokens/generations, guest faults, OOM, revocation/drain and full release");
}
