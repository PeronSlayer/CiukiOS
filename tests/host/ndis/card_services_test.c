/* Authored packet/memory/socket model; no original code executes.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdarg.h>
#include "src/kernel/ndis/card_services.h"
#include "src/kernel/drivers/pcmcia/pccard_client.h"
struct pcc_dev { uint32_t generation;unsigned references;bool live; };
struct pcc_tuple { struct pcc_dev *device;uint32_t generation;unsigned position;uint8_t code; };
static struct pcc_dev device={.generation=9,.live=true};
static unsigned cursors,records,writes,io_requests,io_releases,configures,config_releases;
static bool cleanup_allowed=true,io_reserved,configuration_locked;
static uint8_t configured_values[4];
static struct pcc_state hardware={.socket=2,.func=1,.irq=5,.vcc=50};
static bool fail_allocation,fail_write;
static int fail_after=-1;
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
{ if(!pcc_owned(d,g))return -ENODEV;*s=hardware;return 0; }
int pcc_cleanup_snapshot(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{ if(g!=d->generation || !cleanup_allowed)return -ENODEV;*s=hardware;return 0; }
int pcc_request_io_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{
    assert(pcc_owned(d,g) && !io_reserved);io_reserved=true;io_requests++;
    if(!s->resource[0].start)s->resource[0].start=0x300;
    s->resource[0].end+=s->resource[0].start-1;hardware=*s;return 0;
}
int pcc_release_io(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{
    if(!cleanup_allowed || g!=d->generation)return -ENODEV;
    assert(io_reserved && !configuration_locked);io_reserved=false;io_releases++;*s=hardware;return 0;
}
int pcc_configure_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s,const uint8_t values[4])
{
    assert(pcc_owned(d,g) && !configuration_locked && io_reserved && s->config_base==0x400 && s->config_regs==15);
    assert((s->config_flags&0x11)==0x11);memcpy(configured_values,values,4);
    configuration_locked=true;configures++;hardware=*s;return 0;
}
int pcc_release_configuration(struct pcc_dev *d,uint32_t g,struct pcc_state *s)
{
    if(!cleanup_allowed || g!=d->generation)return -ENODEV;
    assert(configuration_locked);configuration_locked=false;config_releases++;*s=hardware;return 0;
}
static bool window_reserved[6],window_release_fault;
static unsigned window_maps,window_modifications;
int pcc_request_window_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s,unsigned r,unsigned speed)
{
    assert(pcc_owned(d,g) && r>=2 && r<6 && !window_reserved[r] && speed==250);
    window_reserved[r]=true;
    unsigned bytes=s->resource[r].end;
    s->resource[r].start=0xd0000+0x1000*r;s->resource[r].end=s->resource[r].start+(bytes?bytes:4096)-1;
    s->resource[r].flags=0x200|((r-1)<<2);hardware=*s;return 0;
}
int pcc_release_window_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s,unsigned r)
{
    if(!cleanup_allowed || g!=d->generation || window_release_fault)return -EIO;
    assert(window_reserved[r]);window_reserved[r]=false;hardware.resource[r]=(struct pcc_resource){.flags=0x200};*s=hardware;return 0;
}
int pcc_map_mem_page_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s,unsigned r,unsigned offset)
{
    assert(pcc_owned(d,g) && window_reserved[r] && offset==4096);window_maps++;*s=hardware;return 0;
}
int pcc_modify_window_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s,unsigned r,unsigned flags,unsigned speed)
{
    assert(pcc_owned(d,g) && window_reserved[r] && flags==0x22 && speed==100);
    window_modifications++;*s=hardware;return 0;
}
/* fx-ndis round 2: the card-side operations of pccard_client.h, recorded.
 * Each fails as the real one does without a configuration or insertion. */
static uint16_t card_state=0x00c0;
static int status_error,vpp_error,steering_error,reset_next;
static unsigned vpp_calls,steering_calls,resets,reset_calls,applied_vpp;
static bool steering=true;
static uint8_t registers[256];
int pcc_status_owned(struct pcc_dev *d,uint32_t g,uint16_t *card,uint16_t *socket)
{ if(!pcc_owned(d,g))return -ENODEV;if(status_error)return status_error;*card=card_state;*socket=0;return 0; }
int pcc_vpp_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s,unsigned vpp)
{
    assert(s);if(!pcc_owned(d,g))return -ENODEV;if(!configuration_locked)return -EACCES;
    vpp_calls++;if(vpp_error)return vpp_error;applied_vpp=vpp;hardware.vpp=vpp;*s=hardware;return 0;
}
int pcc_irq_steering_owned(struct pcc_dev *d,uint32_t g,struct pcc_state *s,bool enable)
{
    assert(s);if(!pcc_owned(d,g))return -ENODEV;if(!configuration_locked)return -EACCES;
    steering_calls++;if(steering_error)return steering_error;steering=enable;*s=hardware;return 0;
}
int pcc_config_register_owned(struct pcc_dev *d,uint32_t g,bool write,unsigned offset,uint8_t *value)
{
    if(!pcc_owned(d,g))return -ENODEV;if(!configuration_locked)return -EACCES;
    assert(offset<256);if(write)registers[offset]=*value;else *value=registers[offset];return 0;
}
int pcc_reset_owned(struct pcc_dev *d,uint32_t g)
{
    if(!pcc_owned(d,g))return -ENODEV;
    reset_calls++;int e=reset_next;reset_next=0;if(!e)resets++;return e;
}
int pcc_tuple_open(struct pcc_dev *d,uint32_t g,uint8_t code,unsigned attributes,struct pcc_tuple **out)
{
    /* 1Bh: the packet tests' two-tuple chain; 01h/21h: one CISTPL_DEVICE
     * and one CISTPL_FUNCID for GetConfigurationInfo (round 2). */
    *out=NULL;if(attributes>3 || (code!=0x1b && code!=0x01 && code!=0x21))return -EINVAL;
    if(!pcc_retain(d,g))return -ENODEV;
    struct pcc_tuple *t=calloc(1,sizeof(*t));assert(t);*t=(struct pcc_tuple){.device=d,.generation=g,.code=code};
    *out=t;cursors++;return 0;
}
int pcc_tuple_clone(struct pcc_tuple *t,uint8_t code,unsigned attributes,struct pcc_tuple **out)
{
    int e=pcc_tuple_open(t->device,t->generation,code,attributes,out);if(!e)(*out)->position=t->position;return e;
}
int pcc_tuple_next(struct pcc_tuple *t,uint8_t *code,uint8_t *length)
{
    if(!pcc_owned(t->device,t->generation))return -ENODEV;
    if(t->code!=0x1b) { if(t->position)return -ENOSPC;t->position=1;*code=t->code;*length=2;return 0; }
    if(t->position==2)return -ENOSPC;
    *code=0x1b;*length=(uint8_t)(2+t->position++);return 0;
}
int pcc_tuple_read(struct pcc_tuple *t,unsigned offset,void *out,size_t cap,size_t *copied,size_t *length)
{
    if(!pcc_owned(t->device,t->generation))return -ENODEV;
    if(t->code!=0x1b) {
        static const uint8_t device_tuple[2]={0xd3,0x00},funcid[2]={0x06,0x01};
        *length=2;if(offset>2)return -EINVAL;*copied=2-offset;if(*copied>cap)*copied=cap;
        memcpy(out,(t->code==0x01?device_tuple:funcid)+offset,*copied);return 0;
    }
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
{ assert(ctx==guest);if(fail_allocation || fail_after==0)return NULL;if(fail_after>0)fail_after--;void *p=calloc(1,bytes);if(p)records++;return p; }
static void release_memory(void *ctx,void *p,size_t bytes)
{ assert(ctx==guest && bytes && records);records--;free(p); }
/* A token model with the same queued/active/completed distinction as the
 * isolated host. No callback executes on the model's kernel stack. */
static struct { unsigned state;uint32_t status;struct ndis_card_event event; } delivery[256];
static struct ndis_card_event evlog[256];
static unsigned evcount;
static unsigned issued;
static bool queue_busy;
static bool callable(void *ctx,uint32_t at) { return ctx==guest && at==0x12000; }
static bool enqueue(void *ctx,uint32_t fn,const struct ndis_card_event *e,uint32_t *token)
{
    assert(ctx==guest && fn==0x12000);
    if(queue_busy)return false;
    assert(issued+1<256 && evcount<256);*token=++issued;delivery[*token].event=*e;delivery[*token].state=1;
    delivery[*token].status=0;evlog[evcount++]=*e;return true;
}
static bool complete(void *ctx,uint32_t token,uint32_t *status)
{
    assert(ctx==guest && token && token<=issued);
    if(delivery[token].state!=3)return false;
    delivery[token].state=0;*status=delivery[token].status;return true;
}
static bool cancel(void *ctx,uint32_t token)
{
    assert(ctx==guest && token && token<=issued);
    if(delivery[token].state==2)return false;
    delivery[token].state=0;return true;
}
static bool idle(void *ctx,uint32_t token)
{ assert(ctx==guest && token && token<=issued);return !delivery[token].state; }
static struct ndis_vxd_card_call request(unsigned fn,unsigned handle,unsigned bytes)
{ return (struct ndis_vxd_card_call){.function=fn,.client=handle,.bytes=bytes,.buffer=0x10000,.callback=0x12000}; }
static unsigned register_client(struct ndis_vxd_backend *b,unsigned mask)
{
    memset(guest,0,14);guest[0]=0xc;guest[2]=(uint8_t)mask;guest[3]=(uint8_t)(mask>>8);
    guest[4]=0x34;guest[5]=0x12;guest[8]=0xef;guest[9]=0xcd;guest[10]=0xab;guest[11]=0x89;
    guest[12]=0x10;guest[13]=2;
    struct ndis_vxd_card_call r=request(0x10,0,14);
    assert(b->provider.card_services(b,7,&r) && !r.status && r.client);return r.client;
}
/* The engine logs each function code that answers UNSUPPORTED_FUNCTION once. */
static char klog_last[160];static unsigned klog_lines;
void klog(const char *format,...) { va_list a;va_start(a,format);vsnprintf(klog_last,sizeof(klog_last),format,a);va_end(a);klog_lines++; }
static void service(struct ndis_vxd_backend *b,unsigned fn,unsigned handle,unsigned bytes,unsigned status)
{
    struct ndis_vxd_card_call r=request(fn,handle,bytes);
    bool done=b->provider.card_services(b,7,&r);
    if(!done || r.status!=status) fprintf(stderr,"service %02x handle %u bytes %u: status %x, expected %x\n",fn,handle,bytes,r.status,status);
    assert(done && r.status==status);
}
static struct ndis_card_services *waiting_engine;
static unsigned pauses;
static bool pause_worker(void *ctx)
{
    assert(ctx==guest && waiting_engine->in_service==1);
    pauses++;waiting_engine->in_service=0;return true;
}
static void clients_test(struct ndis_card_services *s,struct ndis_vxd_backend *b)
{
    s->transport=(struct ndis_card_transport){guest,callable,enqueue,complete,cancel,idle};
    s->in_service=1;service(b,0xb,0,14,0x18);s->in_service=0;
    waiting_engine=s;s->memory.pause=pause_worker;s->in_service=1;
    service(b,0xb,0,14,0);assert(pauses==1 && !s->in_service);s->memory.pause=NULL;
    unsigned base=records;
    /* Every allocation of registration, including the artificial insertion,
     * fails atomically: no handle, callback or resident record is published. */
    for(int k=0;k<3;k++) {
        memset(guest,0,14);guest[0]=0xc;guest[2]=0x80;
        struct ndis_vxd_card_call r=request(0x10,0,14);fail_after=k;
        assert(b->provider.card_services(b,7,&r) && r.status==0x20 && !s->clients && records==base && !issued);
    }
    fail_after=-1;
    unsigned first=register_client(b,0x80),second=register_client(b,0);
    assert(first!=second && !issued);
    queue_busy=true;b->provider.poll(b,7);assert(!issued);queue_busy=false;
    b->provider.poll(b,7);assert(issued==2);
    assert(delivery[1].event.function==0x82 && !delivery[1].event.socket &&
           delivery[1].event.client_word==0x1234 && delivery[1].event.client_data==0x89abcdef);
    delivery[1].state=delivery[2].state=3;
    b->provider.poll(b,7);assert(issued==3 && delivery[3].event.function==0x40 && delivery[3].event.socket==0x102);
    delivery[3].state=3;b->provider.poll(b,7);
    /* Global and socket masks are independent, with two notifications when
     * both subscriptions select the same physical event. */
    memset(guest,0,6);guest[2]=0xff;guest[3]=0xff;
    service(b,0x2e,first,6,0);assert(guest[2]==0x80 && !guest[3]);
    guest[0]=2;guest[1]=1;guest[2]=0x80;guest[3]=0;service(b,0x22,first,4,0);
    service(b,0x22,first,4,0x1e);
    guest[0]=1;guest[1]=0;guest[4]=2;guest[5]=1;service(b,0x2e,first,6,0);assert(guest[2]==0x80);
    guest[4]=3;service(b,0x31,first,6,0xb);guest[4]=2;
    assert(ndis_card_services_event(s,5,0x4567));b->provider.poll(b,7);
    assert(issued==4 && delivery[4].event.function==5 && delivery[4].event.info==0x4567);
    delivery[4].state=3;b->provider.poll(b,7);assert(issued==5 && delivery[5].event.function==5);
    delivery[5].state=3;b->provider.poll(b,7);
    unsigned before=records;fail_after=1;
    assert(!ndis_card_services_event(s,5,0) && records==before);fail_after=-1;b->provider.poll(b,7);assert(issued==5);
    /* Deregister while its callback runs: handle dies now, record and the
     * backend leases live until that exact token returns. */
    assert(ndis_card_services_event(s,5,0));b->provider.poll(b,7);delivery[6].state=2;
    service(b,2,first,0,0);service(b,2,first,0,0x21);b->provider.poll(b,7);
    assert(records>base);delivery[6].state=3;b->provider.poll(b,7);
    /* Handle values are not reused inside this host generation. */
    unsigned third=register_client(b,0);assert(third>second);
    service(b,2,second,0,0);b->provider.poll(b,7); /* completed/no token */
    b->provider.poll(b,7);delivery[7].state=2;
    device.live=false;assert(ndis_card_services_event(s,5,0));device.live=true;
    ndis_vxd_backend_revoke(b);
    assert(!ndis_vxd_backend_close(b) && s->pinned && s->clients);
    delivery[7].state=0;assert(ndis_vxd_backend_close(b) && !records && !device.references);
    /* Return to the tuple fixture with a fresh owner; no old client handle
     * is reintroduced into it. */
    struct ndis_vxd_card_owner owner;
    assert(ndis_card_services_owner(s,&device,&s->memory,&owner));
    assert(ndis_vxd_backend_open(b,7,NULL,&owner));
}
static void windows_test(struct ndis_card_services *s,struct ndis_vxd_backend *b,unsigned handle)
{
    memset(guest,0,13);guest[0]=2;guest[1]=1;guest[2]=0xe;guest[3]=1;guest[12]=1;guest[9]=16;
    struct ndis_vxd_card_call r=request(0x21,handle,13);
    assert(b->provider.card_services(b,7,&r) && !r.status && r.client!=handle);
    unsigned window=r.client;assert(value32(guest+8)==4096 && value32(guest+4)==0xd2000);
    service(b,2,handle,0,0x1e);
    memset(guest,0,5);guest[0]=1;guest[4]=1;service(b,0x14,window,5,8); /* BAD_PAGE 08h (pcmcia-cs cs.h) */
    guest[4]=0;service(b,0x14,window,5,0);assert(window_maps==1);
    guest[0]=0xa;guest[1]=0;guest[2]=4;service(b,0x17,window,3,0);assert(window_modifications==1);
    window_release_fault=true;service(b,0x1d,window,0,0x19);assert(s->windows);
    window_release_fault=false;service(b,0x1d,window,0,0);assert(!s->windows);
    service(b,0x1d,window,0,0x21);
    /* Output copy failure returns the actual reservation when the hardware
     * accepts disable. A refused disable retains a hidden owner for cleanup. */
    memset(guest,0,13);guest[0]=2;guest[1]=1;guest[2]=6;guest[12]=1;
    fail_write=true;service(b,0x21,handle,13,0x1c);assert(!s->windows);
    window_release_fault=true;service(b,0x21,handle,13,0x1c);assert(s->windows);
    fail_write=false;window_release_fault=false;
    ndis_vxd_backend_revoke(b);assert(!ndis_vxd_backend_close(b));
    cleanup_allowed=false;assert(!ndis_card_services_cleanup(s) && s->windows);
    cleanup_allowed=true;assert(ndis_card_services_cleanup(s) && !s->windows);
}
static void resources_test(struct ndis_card_services *s,struct ndis_vxd_backend *b)
{
    unsigned handle=register_client(b,0);uint8_t io[11],irq[8];
    /* Enabling a previously masked initial insertion publishes its pending
     * notification after registration completion, with atomic OOM retry. */
    memset(guest,0,6);guest[2]=0x80;fail_after=0;service(b,0x31,handle,6,0x20);
    fail_after=-1;service(b,0x31,handle,6,0);
    unsigned next=issued+1;b->provider.poll(b,7);assert(issued==next && delivery[next].event.function==0x82);
    delivery[next].state=3;b->provider.poll(b,7);assert(issued==next+1 && delivery[next+1].event.function==0x40);
    delivery[next+1].state=3;b->provider.poll(b,7);
    memset(guest,0,17);guest[0]=2;guest[1]=1;guest[4]=32;guest[5]=8;guest[10]=10;
    fail_write=true;service(b,0x1f,handle,11,0x1c);fail_write=false;
    assert(!io_reserved && io_requests==1 && io_releases==1);
    service(b,0x1f,handle,11,0);assert(io_reserved && guest[2]==0 && guest[3]==3);memcpy(io,guest,11);
    service(b,2,handle,0,0x1e);
    service(b,0x1f,handle,11,0x1e);
    guest[4]=31;service(b,0x1b,handle,11,0x1c);memcpy(guest,io,11);
    memset(guest,0,8);guest[0]=2;guest[1]=1;guest[2]=2;guest[5]=0x10;guest[6]=0x20;
    service(b,0x20,handle,8,0);assert(guest[4]==5);memcpy(irq,guest,8);
    guest[4]=6;service(b,0x1c,handle,8,6);
    memset(guest,0,17);guest[0]=2;guest[1]=1;guest[2]=2;guest[4]=50;guest[7]=2;
    guest[9]=4;guest[12]=0x12;guest[13]=0x34;guest[14]=0x56;guest[15]=0x41;guest[16]=15;
    guest[4]=33;service(b,0x30,handle,17,0xe);guest[4]=50;
    service(b,0x30,handle,17,0);assert(configures==1 && !memcmp(configured_values,(uint8_t[]){0x41,0x12,0x34,0x56},4));
    memcpy(guest,io,11);service(b,0x1b,handle,11,0x1d);
    memcpy(guest,irq,8);service(b,0x1c,handle,8,0x1d);
    guest[0]=2;guest[1]=1;service(b,0x1e,handle,2,0);assert(config_releases==1);
    memcpy(guest,irq,8);service(b,0x1c,handle,8,0);
    memcpy(guest,io,11);service(b,0x1b,handle,11,0);assert(!io_reserved);
    /* Shared clients refer to one real socket allocation; releasing one
     * interest cannot return another client's ports or IRQ. */
    unsigned peer=register_client(b,0);io[5]|=1;memcpy(guest,io,11);service(b,0x1f,handle,11,0);
    unsigned allocated_io=io_requests,released_io=io_releases;
    memcpy(guest,io,11);service(b,0x1f,peer,11,0);assert(io_requests==allocated_io);
    memcpy(guest,io,11);service(b,0x1b,handle,11,0);assert(io_releases==released_io && io_reserved);
    memcpy(guest,io,11);service(b,0x1b,peer,11,0);assert(io_releases==released_io+1 && !io_reserved);
    memcpy(guest,irq,8);service(b,0x20,handle,8,0);memcpy(guest,irq,8);service(b,0x20,peer,8,0);
    memcpy(guest,irq,8);service(b,0x1c,handle,8,0);assert(s->irq_client);
    memcpy(guest,irq,8);service(b,0x1c,peer,8,0);assert(!s->irq_client);
    /* A surprise removal preserves release access only while the original
     * remove callback owns the old resources. Later cleanup may not touch
     * another insertion and must keep both backend leases. */
    memcpy(guest,io,11);service(b,0x1f,handle,11,0);
    device.live=false;memcpy(guest,io,11);service(b,0x1b,handle,11,0);
    device.live=true;memcpy(guest,io,11);service(b,0x1f,handle,11,0);
    windows_test(s,b,handle);assert(!io_reserved);
    assert(ndis_vxd_backend_close(b) && !records && !device.references);
    struct ndis_vxd_card_owner owner;
    assert(ndis_card_services_owner(s,&device,&s->memory,&owner));assert(ndis_vxd_backend_open(b,7,NULL,&owner));
    puts("PASS Card Services clients, masks, asynchronous register transport, resources, output rollback and removal cleanup fencing");
}
static void removal_test(struct ndis_card_services *s,struct ndis_vxd_backend *b)
{
    unsigned handle=register_client(b,0x80),before=issued;
    s->in_service=1;assert(ndis_card_services_remove(s,9)==-EAGAIN && !s->removing);s->in_service=0;
    /* A failed publication seals admission but is retried atomically. */
    unsigned allocated=records;fail_after=0;
    assert(ndis_card_services_remove(s,9)==-ENOMEM && s->removing && !s->removal_queued && records==allocated);
    service(b,0x10,0,14,0x14);service(b,0x1f,handle,11,0x14);
    fail_after=-1;queue_busy=true;
    assert(ndis_card_services_remove(s,9)==-EAGAIN && s->removal_queued && issued==before);
    allocated=records;assert(ndis_card_services_remove(s,9)==-EAGAIN && records==allocated);
    /* Physical loss leaves only release access to this insertion. The
     * exact callback must return before protocol unbind/Halt can begin. */
    device.live=false;queue_busy=false;
    assert(ndis_card_services_remove(s,9)==-EAGAIN && issued==before+1 && delivery[issued].event.function==0x82);
    delivery[issued].state=3;
    assert(ndis_card_services_remove(s,9)==-EAGAIN && issued==before+2 && delivery[issued].event.function==0x40);
    delivery[issued].state=3;
    assert(ndis_card_services_remove(s,9)==-EAGAIN && issued==before+3 && delivery[issued].event.function==5 && delivery[issued].event.info==9);
    delivery[issued].state=2;assert(ndis_card_services_remove(s,9)==-EAGAIN && issued==before+3);
    delivery[issued].state=3;assert(!ndis_card_services_remove(s,9) && issued==before+3);
    assert(!ndis_card_services_remove(s,9) && issued==before+3); /* idempotent */
    assert(b->provider.cleanup(b,7)==-EINVAL); /* not revoked/fenced */
    ndis_vxd_backend_revoke(b);
    assert(ndis_card_services_remove(s,9)==-ENODEV);
    assert(!b->provider.cleanup(b,7) && b->provider.release(b,7));
    assert(!records && !device.references);
    device.live=true;
    struct ndis_vxd_card_owner owner;
    assert(ndis_card_services_owner(s,&device,&s->memory,&owner) && ndis_vxd_backend_open(b,7,NULL,&owner));
    assert(!s->removing && !s->removal_queued);
    puts("PASS removal delivery: admission sealed on OOM, queue backpressure, exact token return, surprise loss, one notification and fresh owner");
}
/* fx-ndis round 2: GetStatus, GetConfigurationInfo, AccessConfigurationRegister,
 * ModifyConfiguration, ResetCard, Request/ReleaseExclusive and PM events. */
static uint8_t refuse_function;
static uint32_t refuse_data,refuse_status;
static void settle(struct ndis_card_services *s,struct ndis_vxd_backend *b)
{
    for(unsigned k=0;k<400;k++) {
        b->provider.poll(b,7);
        for(unsigned t=1;t<=issued;t++) if(delivery[t].state==1) {
            const struct ndis_card_event *e=&delivery[t].event;
            if(refuse_function && e->function==refuse_function && e->client_data==refuse_data) delivery[t].status=refuse_status;
            delivery[t].state=3;
        }
        if(!ndis_card_services_busy(s) && !s->reset_phase && !s->exclusive_phase) return;
    }
    assert(!"Card Services events did not settle");
}
static int find(unsigned from,uint32_t data,uint8_t function,unsigned nth)
{
    for(unsigned i=from;i<evcount;i++) if(evlog[i].client_data==data && evlog[i].function==function && !nth--) return (int)i;
    return -1;
}
static unsigned count(unsigned from,uint32_t data,uint8_t function)
{ unsigned n=0;for(unsigned i=from;i<evcount;i++) n+=evlog[i].client_data==data && evlog[i].function==function;return n; }
static unsigned register_as(struct ndis_vxd_backend *b,unsigned attributes,unsigned mask,uint32_t data)
{
    memset(guest,0,14);guest[0]=(uint8_t)attributes;guest[2]=(uint8_t)mask;guest[3]=(uint8_t)(mask>>8);
    guest[4]=0x34;guest[5]=0x12;
    guest[8]=(uint8_t)data;guest[9]=(uint8_t)(data>>8);guest[10]=(uint8_t)(data>>16);guest[11]=(uint8_t)(data>>24);
    guest[12]=0x10;guest[13]=2;
    struct ndis_vxd_card_call r=request(0x10,0,14);
    assert(b->provider.card_services(b,7,&r) && !r.status && r.client);return r.client;
}
static void socket_packet(unsigned bytes) { memset(guest,0,bytes);guest[0]=2;guest[1]=1; }
static void status_test(struct ndis_card_services *s,struct ndis_vxd_backend *b)
{
    const uint32_t A=0xa0a0a0a0u,B=0xb0b0b0b0u,C=0xc0c0c0c0u;
    /* A: card detect, power management and reset classes; B: card detect
     * and reset; both accept CARD_INSERTION for a shared card, B also for
     * a card another client holds exclusively (RegisterClient bits 3/4). */
    unsigned a=register_as(b,0x0c,0x0380,A),bb=register_as(b,0x1c,0x0280,B);
    settle(s,b);
    unsigned mark=evcount;int i;
    /* GetStatus: 6 bytes, no client handle (SCO GetStatus/Status). */
    socket_packet(6);service(b,0x0c,0,5,0x1b);
    card_state=0x10c1;service(b,0x0c,0,6,0);
    assert(guest[2]==0xc1 && guest[3]==0x10 && !guest[4] && !guest[5]);
    guest[1]=2;service(b,0x0c,0,6,0x0b);guest[1]=1;
    status_error=-EIO;service(b,0x0c,0,6,0x19);status_error=0;
    device.live=false;service(b,0x0c,0,6,0x14);device.live=true;
    /* GetConfigurationInfo of an unconfigured card: the socket's Vcc, the
     * CIS device type and function ID, no client. */
    socket_packet(37);
    struct ndis_vxd_card_call r=request(0x04,0,37);r.client=99;
    assert(b->provider.card_services(b,7,&r) && !r.status && !r.client);
    assert(!guest[2] && !guest[3] && guest[4]==50 && guest[7]==1 && value32(guest+8)==hardware.config_base);
    assert(guest[16]==(hardware.config_regs&15) && guest[17]==0x0d && guest[18]==6 && guest[19]==1 && !guest[24] && !guest[25]);
    service(b,0x04,0,36,0x1b);
    /* Register access and ModifyConfiguration need the locked configuration. */
    socket_packet(7);guest[2]=4;service(b,0x27,a,7,0x1d);
    socket_packet(5);service(b,0x36,0,5,0x1d);
    uint8_t io[11],irq[8];
    socket_packet(17);guest[4]=32;guest[5]=8;guest[10]=10;service(b,0x1f,a,11,0);memcpy(io,guest,11);
    socket_packet(8);guest[2]=2;guest[5]=0x10;guest[6]=0x20;service(b,0x20,a,8,0);memcpy(irq,guest,8);
    socket_packet(17);guest[2]=2;guest[4]=50;guest[5]=guest[6]=50;guest[7]=2;
    guest[9]=4;guest[12]=0x12;guest[13]=0x34;guest[14]=0x56;guest[15]=0x41;guest[16]=15;
    service(b,0x30,a,17,0);
    socket_packet(37);r=request(0x04,0,37);
    assert(b->provider.card_services(b,7,&r) && !r.status && r.client==a);
    assert(guest[2]==2 && guest[3]==1 && guest[4]==50 && guest[5]==50 && guest[6]==50 && guest[7]==2 && value32(guest+8)==0x400);
    assert(guest[12]==0x12 && guest[13]==0x34 && guest[14]==0x56 && guest[15]==0x41 && guest[16]==15 && guest[24]==15);
    assert(guest[25]==5 && guest[26]==irq[2] && guest[27]==irq[3] && !memcmp(guest+28,io+2,9));
    /* AccessConfigurationRegister: PC Card 2.1 5-byte packet and the
     * longer 32-bit-value forms; offsets from the configuration base. */
    socket_packet(9);guest[2]=1;guest[3]=2;guest[4]=0x40;service(b,0x36,0,5,0);assert(registers[2]==0x40);
    guest[2]=0;guest[4]=0;service(b,0x36,0,5,0);assert(guest[4]==0x40);
    guest[2]=2;service(b,0x36,0,5,0x1c);
    service(b,0x36,0,6,0x1b);
    socket_packet(9);guest[3]=2;service(b,0x36,0,8,0);assert(value32(guest+4)==0x40);
    guest[2]=1;guest[4]=0x41;guest[5]=1;service(b,0x36,0,8,0x1c);
    guest[5]=0;service(b,0x36,0,9,0);assert(registers[2]==0x41);
    guest[8]=1;service(b,0x36,0,9,0x1c);
    /* ModifyConfiguration (SCO): only the configuring client; reserved
     * bits refused; Vcc and VSOVERRIDE bits ignored; DMA cannot be enabled. */
    socket_packet(7);guest[2]=4;service(b,0x27,bb,7,0x21);
    guest[2]=1;service(b,0x27,a,7,2);
    guest[2]=0;guest[3]=1;service(b,0x27,a,7,2);
    guest[3]=2;guest[2]=8;service(b,0x27,a,7,0);assert(!vpp_calls && !steering_calls);
    guest[3]=0;guest[2]=0xc0;service(b,0x27,a,7,2);
    guest[2]=0x80;service(b,0x27,a,7,0);
    guest[2]=0x30;guest[5]=50;guest[6]=120;service(b,0x27,a,7,0x0f);
    guest[5]=guest[6]=77;service(b,0x27,a,7,0x0f);
    guest[2]=0x10;guest[5]=120;service(b,0x27,a,7,0x0f); /* Vpp2 stays 5 V: one supply */
    guest[5]=50;service(b,0x27,a,7,0);assert(!vpp_calls);
    guest[2]=0x30;guest[5]=guest[6]=120;service(b,0x27,a,7,0);assert(vpp_calls==1 && applied_vpp==120);
    vpp_error=-EIO;guest[5]=guest[6]=0;service(b,0x27,a,7,0x0f);vpp_error=0;assert(vpp_calls==2 && applied_vpp==120);
    guest[2]=4;service(b,0x27,a,7,0);assert(steering_calls==1 && !steering);
    socket_packet(37);service(b,0x04,0,37,0);assert(!guest[2] && guest[3]==1 && guest[5]==120 && guest[6]==120);
    socket_packet(7);guest[2]=6;service(b,0x27,a,7,0);assert(steering_calls==2 && steering);
    /* All or nothing: a refused steering change puts the Vpp back. */
    steering_error=-EIO;guest[2]=0x36;guest[5]=guest[6]=50;service(b,0x27,a,7,2);steering_error=0;
    assert(vpp_calls==4 && applied_vpp==120 && steering);
    socket_packet(37);service(b,0x04,0,37,0);assert(guest[2]==2 && guest[5]==120);
    /* PM_SUSPEND/PM_RESUME (event mask bit 8) reach only A, in order. */
    mark=evcount;
    s->in_service=1;assert(ndis_card_services_power(s,true)==-EAGAIN);s->in_service=0;
    assert(!ndis_card_services_power(s,true) && ndis_card_services_busy(s));settle(s,b);
    assert(!ndis_card_services_power(s,false));settle(s,b);
    assert(count(mark,A,0x0c)==1 && count(mark,A,0x0b)==1 && !count(mark,B,0x0c) && !count(mark,B,0x0b));
    assert(find(mark,A,0x0c,0)<find(mark,A,0x0b,0));
    device.live=false;assert(ndis_card_services_power(s,true)==-ENODEV);device.live=true;
    /* ResetCard: RESET_REQUEST to the reset class, RESET_PHYSICAL, the
     * socket reset (retried while pccardd holds the socket), CARD_RESET and
     * RESET_COMPLETE to the requester. B cannot reset A's configuration. */
    mark=evcount;socket_packet(4);
    service(b,0x11,bb,4,0x1e);
    guest[2]=1;service(b,0x11,a,4,2);guest[2]=0;
    service(b,0x11,a,3,0x1b);
    reset_next=-EAGAIN;service(b,0x11,a,4,0);
    service(b,0x11,a,4,0x18);service(b,0x2c,bb,4,0x18);
    settle(s,b);
    assert(reset_calls==2 && resets==1);
    for(unsigned k=0;k<2;k++) {
        const uint32_t who=k?B:A;
        assert(count(mark,who,0x10)==1 && count(mark,who,0x0f)==1 && count(mark,who,0x11)==1);
        assert(find(mark,who,0x10,0)<find(mark,who,0x0f,0) && find(mark,who,0x0f,0)<find(mark,who,0x11,0));
    }
    i=find(mark,A,0x80,0);assert(i>find(mark,A,0x11,0) && !evlog[i].info && !count(mark,B,0x80));
    /* A client refuses RESET_REQUEST: no reset, the refusal code returns. */
    mark=evcount;refuse_function=0x10;refuse_data=B;refuse_status=0x1e;
    service(b,0x11,a,4,0);settle(s,b);refuse_function=0;
    i=find(mark,A,0x80,0);assert(i>=0 && evlog[i].info==0x1e && !count(mark,A,0x0f) && !count(mark,B,0x0f) && resets==1);
    /* A failed socket reset reports its status in RESET_COMPLETE. */
    mark=evcount;reset_next=-EIO;service(b,0x11,a,4,0);settle(s,b);
    i=find(mark,A,0x80,0);assert(i>=0 && evlog[i].info==0x19 && resets==1 && reset_calls==3);
    /* RequestExclusive: EXCLUSIVE_REQUEST to the others, then CARD_REMOVAL
     * to them and CARD_INSERTION + EXCLUSIVE_COMPLETE to the requester. */
    mark=evcount;socket_packet(4);
    service(b,0x2d,a,4,0x1c);
    service(b,0x2c,a,4,0);service(b,0x2c,a,4,0x18);service(b,0x2d,a,4,0x18);
    settle(s,b);
    assert(count(mark,B,0x0e)==1 && !count(mark,A,0x0e) && count(mark,B,0x05)==1 && find(mark,B,0x0e,0)<find(mark,B,0x05,0));
    i=find(mark,A,0x0d,0);assert(i>find(mark,A,0x40,0) && find(mark,A,0x40,0)>=0 && !evlog[i].info);
    service(b,0x11,bb,4,0x1e);service(b,0x2c,bb,4,0x1e);service(b,0x2c,a,4,0x1e);service(b,0x2d,bb,4,0x1e);
    /* While A holds the card, a client without attribute bit 4 gets no
     * CARD_INSERTION; ReleaseExclusive gives it one, A a removal first. */
    mark=evcount;unsigned c=register_as(b,0x0c,0x80,C);settle(s,b);
    assert(count(mark,C,0x82)==1 && !count(mark,C,0x40));
    socket_packet(4);service(b,0x2d,a,4,0);settle(s,b);
    assert(count(mark,A,0x05)==1 && count(mark,A,0x40)==1 && find(mark,A,0x05,0)<find(mark,A,0x40,0));
    assert(count(mark,B,0x40)==1 && count(mark,C,0x40)==1);
    memset(guest,0,6);guest[2]=0x80;service(b,0x31,c,6,0);settle(s,b);assert(count(mark,C,0x40)==1); /* not repeated */
    /* A refusal of EXCLUSIVE_REQUEST returns to the requester. */
    mark=evcount;refuse_function=0x0e;refuse_data=A;refuse_status=0x1e;
    socket_packet(4);service(b,0x2c,bb,4,0);settle(s,b);refuse_function=0;
    i=find(mark,B,0x0d,0);assert(i>=0 && evlog[i].info==0x1e && !count(mark,A,0x05) && !count(mark,B,0x40));
    service(b,0x2d,bb,4,0x1c);
    /* The owner cannot deregister before ReleaseExclusive. */
    service(b,0x2c,c,4,0);settle(s,b);service(b,2,c,0,0x1e);
    service(b,0x2d,c,4,0);settle(s,b);service(b,2,c,0,0);settle(s,b);
    /* Removal during a reset: CARD_REMOVAL replaces the sequence. */
    mark=evcount;socket_packet(4);service(b,0x11,a,4,0);
    device.live=false;
    int e=-EAGAIN;
    for(unsigned k=0;k<64 && e==-EAGAIN;k++) {
        e=ndis_card_services_remove(s,9);
        for(unsigned t=1;t<=issued;t++) if(delivery[t].state==1) delivery[t].state=3;
    }
    assert(!e && !s->reset_phase && count(mark,A,0x05)==1 && !count(mark,A,0x0f) && !count(mark,A,0x80) && resets==1);
    service(b,0x0c,0,6,0x14);
    ndis_vxd_backend_revoke(b);
    assert(!b->provider.cleanup(b,7) && b->provider.release(b,7));
    assert(!records && !device.references && !configuration_locked && !io_reserved);
    device.live=true;
    struct ndis_vxd_card_owner owner;
    assert(ndis_card_services_owner(s,&device,&s->memory,&owner) && ndis_vxd_backend_open(b,7,NULL,&owner));
    puts("PASS Card Services status, configuration info, register access, ModifyConfiguration, reset and exclusive sequences, PM events and removal during a reset");
}
int main(void)
{
    struct ndis_card_services engine={0};struct ndis_vxd_card_owner owner;
    struct ndis_card_memory memory={guest,access_memory,read_memory,write_memory,allocate,release_memory,NULL};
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
    memset(guest,0,14);guest[0]=4;call.bytes=14;call.function=0x10;
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x15); /* registration is not a success stub */
    assert(klog_lines==1 && strstr(klog_last,"function 10 answers UNSUPPORTED_FUNCTION"));
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x15 && klog_lines==1);
    clients_test(&engine,&backend);
    resources_test(&engine,&backend);
    removal_test(&engine,&backend);
    status_test(&engine,&backend);
    device.live=false;call.function=7;call.bytes=18;
    guest[0]=2;guest[1]=1;guest[4]=0x1b;
    assert(backend.provider.card_services(&backend,7,&call) && call.status==0x14);
    ndis_vxd_backend_revoke(&backend);engine.in_service=1;
    assert(!ndis_vxd_backend_close(&backend) && device.references);
    engine.in_service=0;assert(ndis_vxd_backend_close(&backend) && !device.references && !records && !cursors);
    device.generation++;device.live=true;
    assert(!owner.acquire(owner.context,owner.generation,8)); /* new insertion cannot revive the old owner */
    puts("PASS Card Services tuple packets: repeated/copyable cursors, bounded tuple data, stale tokens/generations, guest faults, OOM, revocation/drain and full release");
}
