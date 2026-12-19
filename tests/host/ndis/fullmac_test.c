/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "src/kernel/ndis/fullmac.h"
#include "src/kernel/ndis/vxd.h"

#define BASE 0x10000u
#define ARENA (1024u*1024u)
#define FN(n) (0x00200000u+(n)*0x100u)
struct call { uint32_t token,fn,args[9],status;unsigned argc;enum ndis_host_kind kind;bool ready,live; };
struct event { enum ndis_fm_operation op;uint32_t binding,cookie,status,extra,done; };
struct model {
    struct ndis_fullmac fm;
    uint8_t memory[ARENA];uint32_t next,serial;
    unsigned allocs,stores,faults,events,registered,unregistered,claims,releases,receives,rx_complete,statuses;
    unsigned fail_alloc,fail_store;
    const char *why;
    struct call calls[128];unsigned call_count;
    struct event event[256];
    uint32_t wrapper,mac,adapter,name,chars,outputs,binding,binding2,packet,request;
    bool transfer_in_receive;
};
static struct model m;
static int read_guest(void *ctx,uint32_t at,void *out,uint32_t n)
{ struct model *t=ctx;if(at<BASE || at-BASE>ARENA || n>ARENA-(at-BASE)) return 0;memcpy(out,t->memory+at-BASE,n);return 1; }
static int write_guest(void *ctx,uint32_t at,const void *in,uint32_t n)
{ struct model *t=ctx;if(at<BASE || at-BASE>ARENA || n>ARENA-(at-BASE)) return 0;memcpy(t->memory+at-BASE,in,n);return 1; }
static uint32_t alloc_guest(void *ctx,uint32_t bytes)
{
    struct model *t=ctx;if(t->fail_alloc && !--t->fail_alloc) return 0;
    bytes=(bytes+15u)&~15u;if(bytes>ARENA-t->next) return 0;
    uint32_t result=BASE+t->next;t->next+=bytes;t->allocs++;return result;
}
static int free_guest(void *ctx,uint32_t at)
{ struct model *t=ctx;assert(at>=BASE && at<BASE+t->next && t->allocs);t->allocs--;return 1; }
static void *store(void *ctx,void *old,uint32_t old_bytes,uint32_t bytes)
{
    struct model *t=ctx;
    if(!bytes) { assert(old && old_bytes && t->stores);free(old);t->stores--;return 0; }
    assert(!old && !old_bytes);if(t->fail_store && !--t->fail_store) return 0;
    void *p=calloc(1,bytes);if(p) t->stores++;return p;
}
static bool executable(void *ctx,uint32_t fn) { (void)ctx;return fn>=FN(1) && fn<=FN(10); }
static int enqueue(void *ctx,enum ndis_host_kind kind,uint32_t fn,unsigned argc,const uint32_t *args,uint32_t *token)
{
    struct model *t=ctx;assert(argc<=9 && t->call_count<128);
    struct call *c=&t->calls[t->call_count++];*c=(struct call){.token=++t->serial,.fn=fn,.argc=argc,.kind=kind,.live=true};
    memcpy(c->args,args,argc*4u);*token=c->token;return 1;
}
static int result(void *ctx,uint32_t token,uint32_t *out)
{
    struct model *t=ctx;
    for(unsigned i=0;i<t->call_count;i++) if(t->calls[i].token==token) {
        struct call *c=&t->calls[i];assert(c->live);if(!c->ready) return 0;*out=c->status;c->live=false;return 1;
    }
    assert(0);return -1;
}
static void fault(void *ctx,const char *why) { struct model *t=ctx;t->faults++;t->why=why; }
static void complete(void *ctx,enum ndis_fm_operation op,uint32_t b,uint32_t cookie,uint32_t status,uint32_t extra,uint32_t done)
{ struct model *t=ctx;assert(t->events<256);t->event[t->events++]=(struct event){op,b,cookie,status,extra,done}; }
static uint32_t resources(void *ctx,uint32_t adapter,uint32_t context,uint32_t information,bool acquire)
{ struct model *t=ctx;assert(adapter && context==0x12345678u && !information);if(acquire) t->claims++;else t->releases++;return 0; }
static void adapter(void *ctx,uint32_t a,uint32_t context,bool registered)
{ struct model *t=ctx;assert(context==0x12345678u);if(registered) { t->registered++;t->adapter=a; }else t->unregistered++; }
static uint32_t receive(void *ctx,uint32_t b,uint32_t context,uint32_t header,uint32_t hb,uint32_t look,uint32_t lb,uint32_t total)
{
    struct model *t=ctx;assert(b==t->binding && context==0xabcd && header && look && hb==14 && lb==16 && total==128);t->receives++;
    if(t->transfer_in_receive) assert(ndis_fullmac_transfer(&t->fm,b,context,16,112,t->packet,91)==NDIS_FM_PENDING);
    return 0;
}
static void receive_complete(void *ctx,uint32_t b) { struct model *t=ctx;assert(b==t->binding);t->rx_complete++; }
static void status(void *ctx,uint32_t b,uint32_t s,uint32_t buffer,uint32_t bytes,bool done)
{ struct model *t=ctx;assert(b==t->binding && !buffer && !bytes && (done || s==0x4001000b));t->statuses++; }
static uint32_t get(uint32_t at) { uint32_t v;assert(read_guest(&m,at,&v,4));return v; }
static void put(uint32_t at,uint32_t value) { assert(write_guest(&m,at,&value,4)); }
static void p16(uint8_t *p,uint16_t v) { p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8); }
static void p32(uint8_t *p,uint32_t v) { p16(p,(uint16_t)v);p16(p+2,(uint16_t)(v>>16)); }
static uint32_t svc(uint16_t n,const uint32_t *args,unsigned count) { return ndis_fullmac_service(&m.fm,n,args,count); }
static void setup(void)
{
    memset(&m,0,sizeof(m));
    struct ndis_fullmac_ops ops={.context=&m,.read=read_guest,.write=write_guest,.alloc=alloc_guest,.free=free_guest,
        .store=store,.executable=executable,.enqueue=enqueue,.result=result,.fault=fault,.complete=complete,
        .resources=resources,.adapter=adapter,.receive=receive,.receive_complete=receive_complete,.status=status};
    assert(ndis_fullmac_init(&m.fm,&ops,1));
    m.outputs=alloc_guest(&m,64);m.name=alloc_guest(&m,32);uint32_t text=m.name+8;
    uint8_t name[8]={5,0,6,0};p32(name+4,text);assert(write_guest(&m,m.name,name,8));assert(write_guest(&m,text,"MODEL",6));
    uint32_t init[4]={m.outputs,0,0,0};assert(!svc(0x31,init,4));m.wrapper=get(m.outputs);assert(m.wrapper);
    m.chars=alloc_guest(&m,NDIS_FM_CHARS_BYTES);uint8_t chars[NDIS_FM_CHARS_BYTES]={3,0};
    for(unsigned i=0;i<10;i++) p32(chars+6+i*4u,FN(i+1));
    p16(chars+46,5);p16(chars+48,6);p32(chars+50,text);assert(write_guest(&m,m.chars,chars,sizeof(chars)));
    uint32_t reg[6]={m.outputs,m.outputs+4,m.wrapper,0xc0ffee,m.chars,sizeof(chars)};
    assert(!svc(0x33,reg,6) && !get(m.outputs));m.mac=get(m.outputs+4);assert(m.mac && ndis_fullmac_mac(&m.fm,0)==m.mac);
    m.packet=alloc_guest(&m,256);m.request=alloc_guest(&m,100);
}
static struct call *queued(uint32_t fn)
{ ndis_fullmac_poll(&m.fm);assert(m.call_count && m.calls[m.call_count-1].fn==fn);return &m.calls[m.call_count-1]; }
static void returned(struct call *c,uint32_t s) { c->status=s;c->ready=true;ndis_fullmac_poll(&m.fm);assert(!c->live); }
static void event_is(unsigned n,enum ndis_fm_operation op,uint32_t binding,uint32_t cookie,uint32_t s)
{ assert(n<m.events && m.event[n].op==op && m.event[n].binding==binding && m.event[n].cookie==cookie && m.event[n].status==s); }
static void add_adapter(void)
{
    assert(ndis_fullmac_add(&m.fm,m.mac,0xface,m.name,1)==NDIS_FM_PENDING);
    struct call *c=queued(FN(9));assert(c->argc==3 && c->args[0]==0xc0ffee && c->args[1]==0xface && c->args[2]==m.name);
    uint32_t reg[6]={m.outputs,m.mac,0x12345678,0xface,m.name,0};assert(!svc(0x35,reg,6));assert(get(m.outputs)==m.adapter);
    returned(c,0);event_is(m.events-1,NDIS_FM_ADD,m.mac,1,0);
    assert(m.registered==1 && m.claims==1 && ndis_fullmac_adapter(&m.fm,0)==m.adapter && !ndis_fullmac_adapter(&m.fm,1));
    assert(ndis_fullmac_add(&m.fm,m.mac,0xface,m.name,1)==NDIS_FM_NOT_ACCEPTED);
}
static uint32_t open_binding(uint32_t context,uint32_t cookie,bool pending,bool early)
{
    uint32_t b,media[]={1,0};assert(ndis_fullmac_open(&m.fm,m.adapter,media,2,7,0,cookie,&b)==NDIS_FM_PENDING);
    struct call *c=queued(FN(1));assert(c->argc==9 && c->args[4]==2 && c->args[5]==b && c->args[6]==0x12345678 && c->args[7]==7);
    assert(get(c->args[3])==1 && get(c->args[3]+4)==0);
    put(c->args[0],0);put(c->args[1],context);put(c->args[2],1);
    uint32_t done[]={b,0,0xaaa};
    if(early) assert(!svc(0x37,done,3));
    unsigned before=m.events;returned(c,pending?NDIS_FM_PENDING:0);
    if(pending && !early) { assert(m.events==before);assert(!svc(0x37,done,3));ndis_fullmac_poll(&m.fm); }
    event_is(before,NDIS_FM_OPEN,b,cookie,0);assert(m.event[before].done==1 && m.event[before].extra==(pending?0xaaa:0));
    assert(ndis_fullmac_binding_context(&m.fm,b)==context);return b;
}
static void cleanup(void)
{
    ndis_fullmac_stop(&m.fm);assert(!m.stores);
    /* Fixtures' own buffers are not owned by the engine. */
    assert(m.allocs==5);assert(!m.fm.generation && !m.fm.live);
}
static void lifecycle(void)
{
    setup();add_adapter();m.binding=open_binding(0x11111111,10,false,false);m.binding2=open_binding(0x22222222,11,true,true);
    unsigned before=m.events;
    assert(ndis_fullmac_send(&m.fm,m.binding,m.packet,20)==NDIS_FM_PENDING);
    struct call *c=queued(FN(3));assert(c->argc==2 && c->args[0]==0x11111111 && c->args[1]==m.packet);
    returned(c,NDIS_FM_FAILURE);event_is(before,NDIS_FM_SEND,m.binding,20,NDIS_FM_FAILURE);
    assert(ndis_fullmac_send(&m.fm,m.binding,m.packet,21)==NDIS_FM_PENDING);c=queued(FN(3));returned(c,NDIS_FM_PENDING);
    assert(ndis_fullmac_send(&m.fm,m.binding,m.packet,22)==NDIS_FM_NOT_ACCEPTED);
    uint32_t sent[]={m.binding,m.packet,0};assert(!svc(0x39,sent,3));ndis_fullmac_poll(&m.fm);event_is(m.events-1,NDIS_FM_SEND,m.binding,21,0);
    assert(ndis_fullmac_request(&m.fm,m.binding,m.request,30)==NDIS_FM_PENDING);c=queued(FN(6));returned(c,NDIS_FM_PENDING);
    uint32_t requested[]={m.binding,m.request,NDIS_FM_NOT_SUPPORTED};assert(!svc(0x3c,requested,3));ndis_fullmac_poll(&m.fm);
    event_is(m.events-1,NDIS_FM_REQUEST,m.binding,30,NDIS_FM_NOT_SUPPORTED);
    assert(ndis_fullmac_reset(&m.fm,m.binding,40)==NDIS_FM_PENDING);c=queued(FN(5));assert(c->argc==1);returned(c,NDIS_FM_PENDING);
    assert(ndis_fullmac_send(&m.fm,m.binding2,m.packet,41)==NDIS_FM_RESET_IN_PROGRESS);
    uint32_t reset[]={m.binding,0};assert(!svc(0x3b,reset,2));ndis_fullmac_poll(&m.fm);event_is(m.events-1,NDIS_FM_RESET,m.binding,40,0);
    assert(ndis_fullmac_statistics(&m.fm,m.adapter,m.request,50)==NDIS_FM_PENDING);c=queued(FN(7));assert(c->args[0]==0x12345678);
    returned(c,NDIS_FM_PENDING);uint32_t stat[]={m.adapter,m.request,0};assert(!svc(0x41,stat,3));ndis_fullmac_poll(&m.fm);
    event_is(m.events-1,NDIS_FM_STATISTICS,m.adapter,50,0);
    uint32_t rx[]={m.outputs,m.binding,0xabcd,m.packet,14,m.packet+14,16,128};m.transfer_in_receive=true;
    assert(!svc(0x3d,rx,8) && !get(m.outputs) && m.receives==1);
    assert(ndis_fullmac_transfer(&m.fm,m.binding,0xabcd,0,1,m.packet,99)==NDIS_FM_NOT_ACCEPTED);
    c=queued(FN(4));assert(c->kind==NDIS_HOST_INLINE && c->argc==6 && c->args[0]==0x11111111 && c->args[2]==16 && c->args[3]==112);
    returned(c,NDIS_FM_PENDING);uint32_t transferred[]={m.binding,m.packet,0,112};assert(!svc(0x3a,transferred,4));ndis_fullmac_poll(&m.fm);
    event_is(m.events-1,NDIS_FM_TRANSFER,m.binding,91,0);assert(m.event[m.events-1].done==112);
    assert(!svc(0x3e,&m.binding,1) && m.rx_complete==1);
    uint32_t st[]={m.binding,0x4001000b,0,0};assert(!svc(0x3f,st,4) && !svc(0x40,&m.binding,1) && m.statuses==2);
    /* Close waits for accepted sends, then executes the MAC's CloseAdapter. */
    assert(ndis_fullmac_send(&m.fm,m.binding,m.packet,60)==NDIS_FM_PENDING);c=queued(FN(3));returned(c,NDIS_FM_PENDING);
    unsigned calls=m.call_count;assert(ndis_fullmac_close(&m.fm,m.binding,61)==NDIS_FM_PENDING);ndis_fullmac_poll(&m.fm);assert(m.call_count==calls);
    assert(ndis_fullmac_send(&m.fm,m.binding,m.packet,62)==NDIS_FM_CLOSING);
    assert(!svc(0x39,sent,3));c=queued(FN(2));assert(c->args[0]==0x11111111);returned(c,NDIS_FM_PENDING);
    uint32_t closed[]={m.binding,0};assert(!svc(0x38,closed,2));ndis_fullmac_poll(&m.fm);event_is(m.events-1,NDIS_FM_CLOSE,m.binding,61,0);
    assert(!ndis_fullmac_binding_context(&m.fm,m.binding));
    assert(ndis_fullmac_remove(&m.fm,m.adapter,70)==NDIS_FM_CLOSING);
    assert(ndis_fullmac_close(&m.fm,m.binding2,63)==NDIS_FM_PENDING);c=queued(FN(2));returned(c,NDIS_FM_FAILURE);
    assert(ndis_fullmac_binding_context(&m.fm,m.binding2)==0x22222222);
    assert(ndis_fullmac_close(&m.fm,m.binding2,64)==NDIS_FM_PENDING);c=queued(FN(2));returned(c,0);
    assert(ndis_fullmac_remove(&m.fm,m.adapter,70)==NDIS_FM_PENDING);c=queued(FN(10));assert(c->args[0]==0x12345678);
    assert(!svc(0x36,&m.adapter,1));returned(c,0xdeadbeef);assert(m.unregistered==1 && m.releases==1 && !ndis_fullmac_adapter(&m.fm,0));
    assert(ndis_fullmac_unload(&m.fm,m.mac,80)==NDIS_FM_PENDING);c=queued(FN(8));assert(c->args[0]==0xc0ffee);
    uint32_t unreg[]={m.outputs,m.mac};assert(!svc(0x34,unreg,2) && !get(m.outputs));returned(c,0xdeadbeef);
    uint32_t terminate[]={m.wrapper,0};assert(!svc(0x32,terminate,2) && ndis_fullmac_idle(&m.fm));assert(!m.faults);cleanup();
    puts("PASS full-MAC registration, Add/Open/Send/Request/Reset/TransferData/Close/Remove/Unload, asynchronous ownership");
}
static void failures(void)
{
    setup();add_adapter();m.binding=open_binding(0x1111,1,true,false);
    assert(ndis_fullmac_send(&m.fm,m.binding,m.packet,2)==NDIS_FM_PENDING);struct call *c=queued(FN(3));returned(c,NDIS_FM_PENDING);
    uint32_t bad[]={m.binding+16,m.packet,0};assert(svc(0x39,bad,3)==NDIS_FM_FAILURE && m.faults==1 && !m.fm.live);
    assert(!strcmp(m.why,"ndis-fullmac-completion-binding"));cleanup();
    setup();add_adapter();m.binding=open_binding(0x1111,1,false,false);
    assert(ndis_fullmac_send(&m.fm,m.binding,m.packet,2)==NDIS_FM_PENDING);c=queued(FN(3));returned(c,NDIS_FM_PENDING);
    uint32_t sent[]={m.binding,m.packet,0};assert(!svc(0x39,sent,3));assert(svc(0x39,sent,3)==NDIS_FM_FAILURE && m.faults==1);
    assert(!strcmp(m.why,"ndis-fullmac-duplicate-completion"));cleanup();
    setup();add_adapter();m.binding=open_binding(0x1111,1,false,false);
    assert(ndis_fullmac_send(&m.fm,m.binding,m.packet,2)==NDIS_FM_PENDING);c=queued(FN(3));assert(!svc(0x39,(uint32_t[]){m.binding,m.packet,0},3));
    returned(c,0);assert(!m.fm.live && !strcmp(m.why,"ndis-fullmac-completion-without-pending"));cleanup();
    setup();add_adapter();uint32_t b,media=0;
    assert(ndis_fullmac_open(&m.fm,m.adapter,&media,1,0,0,1,&b)==NDIS_FM_PENDING);c=queued(FN(1));put(c->args[1],123);put(c->args[2],1);returned(c,0);
    assert(m.faults==1 && !strcmp(m.why,"ndis-fullmac-open-result"));cleanup();
    setup();add_adapter();unsigned stores=m.stores,allocs=m.allocs;m.fail_store=1;
    assert(ndis_fullmac_open(&m.fm,m.adapter,&media,1,0,0,1,&b)==NDIS_FM_RESOURCES && !b && stores==m.stores && allocs==m.allocs);
    m.fail_alloc=2;assert(ndis_fullmac_open(&m.fm,m.adapter,&media,1,0,0,1,&b)==NDIS_FM_RESOURCES && !b && stores==m.stores && allocs==m.allocs);
    assert(!m.faults);cleanup();
    puts("PASS full-MAC invalid/stale/duplicate completion containment, output validation and allocation failure rollback");
}
static void capacity(void)
{
    setup();add_adapter();uint32_t handles[70],media=0;
    for(unsigned i=0;i<70;i++) {
        assert(ndis_fullmac_open(&m.fm,m.adapter,&media,1,0,0,i,&handles[i])==NDIS_FM_PENDING);
        struct call *c=queued(FN(1));put(c->args[1],0x1000+i);put(c->args[2],0);returned(c,0);
    }
    assert(m.events==71 && !m.faults);
    /* Stop is fenced quarantine cleanup: no callbacks run and every owned
     * handle/scratch/bookkeeping allocation is released, even with opens. */
    unsigned calls=m.call_count;cleanup();assert(calls==m.call_count && m.releases==1);
    puts("PASS full-MAC memory-bounded binding growth and fenced cleanup");
}
int main(void)
{
    for(uint16_t n=0x31;n<=0x41;n++) {
        assert(ndis_fullmac_service_supported(n) && ndis_fullmac_service_args(n));
        assert(!strcmp(ndis_fullmac_service_export(n),vxd_ndis_host_export(n)));
    }
    assert(!ndis_fullmac_service_supported(0x30));lifecycle();failures();capacity();return 0;
}
