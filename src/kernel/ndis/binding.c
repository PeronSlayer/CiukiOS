/* NDIS protocol and intermediate-driver binding engine (fx-ndis round 29).
 * Sources: binding.h. No foreign function is called in the kernel.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "binding.h"
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <stddef.h>
_Static_assert(offsetof(struct ndis_proto_chars32,name_length)==48,"NDIS30 protocol characteristics");
_Static_assert(offsetof(struct ndis_proto_chars32,receive_packet)==56,"NDIS40 protocol characteristics");
_Static_assert(offsetof(struct ndis_proto_chars32,reserved)==76,"NDIS50 protocol characteristics");
_Static_assert(sizeof(struct ndis_proto_chars32)==108,"NDIS50 protocol characteristics size");
_Static_assert(offsetof(struct ndis_open32,send)==48,"NDIS_OPEN_BLOCK SendHandler");
_Static_assert(offsetof(struct ndis_open32,send_packets)==84,"NDIS_OPEN_BLOCK SendPacketsHandler");
_Static_assert(sizeof(struct ndis_open32)==108,"NDIS_OPEN_BLOCK public prefix");
_Static_assert(offsetof(struct ndis_request32,oid)==20 && sizeof(struct ndis_request32)==100,"NDIS_REQUEST");
#define PROTOCOL_TAG 0x50444e43u /* "CNDP" in the protocol block's first word */
#define IM_TAG 0x4d494e43u       /* "CNIM" */
#define FRAME_MAX 2050u          /* IrLAP's 2048-byte information field and address/control */
#define MEDIUM_802_3 0u
#define ETH_HEADER 14u
#define STRING_MAX 256u          /* the longest UNICODE_STRING the engine builds (a registry path) */
static void record(struct ndis_binding *e,const char *what) { if(e->ops.record) e->ops.record(e->ops.context,what); }
static int fail(struct ndis_binding *e,const char *why)
{
    if(e->live) { e->live=false;e->ops.fault(e->ops.context,why); }
    return 0;
}
static int rd(struct ndis_binding *e,uint32_t at,void *out,uint32_t bytes)
{
    if(!e->live || !bytes || at<0x10000 || at>=0xc0000000u || bytes>0xc0000000u-at ||
       !e->ops.read(e->ops.context,at,out,bytes)) return fail(e,"ndis-bind-read");
    return 1;
}
static int wr(struct ndis_binding *e,uint32_t at,const void *in,uint32_t bytes)
{
    if(!e->live || !bytes || at<0x10000 || at>=0xc0000000u || bytes>0xc0000000u-at ||
       !e->ops.write(e->ops.context,at,in,bytes)) return fail(e,"ndis-bind-write");
    return 1;
}
static int put(struct ndis_binding *e,uint32_t at,uint32_t value) { return !at || wr(e,at,&value,4); }
static uint64_t now(struct ndis_binding *e) { return e->ops.now(e->ops.context); }
static void release(struct ndis_binding *e,uint32_t *at) { if(*at) (void)e->ops.free(e->ops.context,*at);*at=0; }
static char upper(char c) { return c>='a' && c<='z'?(char)(c-32):c; }
static bool same_name(const char *a,const char *b)
{
    while(*a && upper(*a)==upper(*b)) { a++;b++; }
    return !*a && !*b;
}
/* A counted UTF-16 string of ASCII characters (device and service names,
 * which NetCfg writes as GUIDs and service names), at most cap-1 units. */
static int read_name(struct ndis_binding *e,uint32_t string,char *out,unsigned cap)
{
    struct { uint16_t length,maximum;uint32_t buffer; } s;uint16_t text[NDIS_BIND_NAME];
    if(!string || !rd(e,string,&s,8)) return 0;
    if((s.length&1) || !s.length || s.length>s.maximum || s.length/2>=cap || s.length/2>NDIS_BIND_NAME ||
       !rd(e,s.buffer,text,s.length)) return 0;
    for(unsigned i=0;i<s.length/2u;i++) {
        if(!text[i] || text[i]>=0x80) return 0;
        out[i]=(char)text[i];
    }
    out[s.length/2]=0;return 1;
}
/* Original VxD services consume ANSI_STRING.Buffer as NUL-terminated
 * (NDIS.VXD E0C7/E19C), independently of the descriptor's counts. */
static int read_ansi_name(struct ndis_binding *e,uint32_t string,char *out,unsigned cap)
{
    uint32_t buffer;
    if(string>UINT32_MAX-4 || !rd(e,string+4,&buffer,4)) return 0;
    for(unsigned i=0;i<cap;i++) {
        if(buffer>UINT32_MAX-i || !rd(e,buffer+i,out+i,1)) return 0;
        if(!out[i]) return i!=0;
    }
    return 0;
}
static uint32_t make_ansi_string(struct ndis_binding *e,const char *text)
{
    unsigned n=(unsigned)strlen(text);if(n>=STRING_MAX) return 0;
    uint32_t at=e->ops.alloc(e->ops.context,8+n+1);if(!at) return 0;
    uint16_t length=(uint16_t)n,maximum=(uint16_t)(n+1);uint32_t buffer=at+8;
    if(!wr(e,at,&length,2) || !wr(e,at+2,&maximum,2) || !wr(e,at+4,&buffer,4) ||
       !wr(e,buffer,text,n+1)) { release(e,&at);return 0; }
    return at;
}
/* A UNICODE_STRING and its buffer in one host allocation. */
static uint32_t make_string(struct ndis_binding *e,const char *text)
{
    unsigned n=(unsigned)strlen(text);
    if(n>=STRING_MAX) return 0;
    uint32_t at=e->ops.alloc(e->ops.context,8+2*n+2);if(!at) return 0;
    uint8_t data[8+STRING_MAX*2+2];
    uint16_t length=(uint16_t)(2*n),maximum=(uint16_t)(2*n+2);uint32_t buffer=at+8;
    memcpy(data,&length,2);memcpy(data+2,&maximum,2);memcpy(data+4,&buffer,4);
    for(unsigned i=0;i<=n;i++) { data[8+2*i]=(uint8_t)text[i];data[9+2*i]=0; }
    if(!wr(e,at,data,8+2*n+2)) { release(e,&at);return 0; }
    return at;
}
/* Host memory to host memory through a small bounce buffer (the kernel
 * frame stays small: both ends are driver-process VAs). */
static int copy_host(struct ndis_binding *e,uint32_t to,uint32_t from,uint32_t bytes)
{
    uint8_t chunk[256];
    for(uint32_t done=0;done<bytes;) {
        uint32_t n=bytes-done>sizeof(chunk)?(uint32_t)sizeof(chunk):bytes-done;
        if(!rd(e,from+done,chunk,n) || !wr(e,to+done,chunk,n)) return 0;
        done+=n;
    }
    return 1;
}
int ndis_bind_init(struct ndis_binding *e,const struct ndis_bind_ops *ops)
{
    if(!e || !ops || !ops->read || !ops->write || !ops->alloc || !ops->free || !ops->now || !ops->executable ||
       !ops->enqueue || !ops->result || !ops->fault || !ops->send || !ops->request || !ops->reset || !ops->returned ||
       !ops->instance_start || !ops->instance_halt || !ops->open_send || !ops->open_send_packets ||
       !ops->open_transfer || !ops->open_reset || !ops->open_request) return 0;
    memset(e,0,sizeof(*e));e->ops=*ops;e->live=true;e->im.protocol=-1;
    for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) e->protocol[i].im_driver=-1;
    for(unsigned i=0;i<NDIS_BIND_ADAPTERS;i++) e->adapter[i].instance=-1;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) e->instance[i].adapter=-1;
    return 1;
}
/* ---- queued calls into the drivers ---- */
static struct ndis_bind_call *start_call(struct ndis_binding *e,enum ndis_bind_call_kind kind,enum ndis_host_kind host,
                                         uint32_t function,unsigned argc,const uint32_t *args,unsigned index,uint32_t argument)
{
    if(!e->live || !function) return 0;
    for(unsigned i=0;i<NDIS_BIND_CALLS;i++) if(e->call[i].kind==NDIS_BC_NONE) {
        struct ndis_bind_call *c=&e->call[i];
        if(!e->ops.enqueue(e->ops.context,host,function,argc,args,&c->token) || !c->token) {
            fail(e,"ndis-bind-queue");return 0;
        }
        c->kind=kind;c->index=index;c->argument=argument;c->due=now(e)+NDIS_BIND_CALL_US;return c;
    }
    fail(e,"ndis-bind-calls");return 0;
}
static int open_of(const struct ndis_binding *e,uint32_t binding)
{
    if(!binding) return -1;
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->open[i].state!=NDIS_OPEN_FREE && e->open[i].block==binding) return (int)i;
    return -1;
}
int ndis_bind_open_index(const struct ndis_binding *e,uint32_t binding) { return e?open_of(e,binding):-1; }
static int protocol_of(const struct ndis_binding *e,uint32_t handle)
{
    if(!handle) return -1;
    for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) if(e->protocol[i].live && e->protocol[i].handle==handle) return (int)i;
    return -1;
}
static int adapter_named(const struct ndis_binding *e,const char *name)
{
    for(unsigned i=0;i<NDIS_BIND_ADAPTERS;i++) if(e->adapter[i].live && same_name(e->adapter[i].name,name)) return (int)i;
    return -1;
}
/* An open with nothing outstanding that is closing gets its
 * CloseAdapterComplete; then its block is freed. */
static void free_open(struct ndis_binding *e,unsigned i)
{
    release(e,&e->open[i].block);
    e->open[i]=(struct ndis_bind_open){0};
}
static void close_check(struct ndis_binding *e,unsigned i)
{
    struct ndis_bind_open *o=&e->open[i];
    if(o->sends || o->requests || o->calls) return;
    if(o->state==NDIS_OPEN_CLOSED) { free_open(e,i);return; }   /* torn down without NdisCloseAdapter (NDIS 3.0) */
    if(o->state!=NDIS_OPEN_CLOSING) return;
    if(o->lower && !o->lower_closing) {
        o->lower_closing=true;
        uint32_t status=e->lower.close(e->ops.context,o->block);
        if(status!=NDIS_BIND_PENDING) (void)ndis_bind_lower_close_complete(e,o->block,status);
        return;
    }
    if(o->lower) return;
    struct ndis_bind_protocol *p=&e->protocol[o->protocol];
    o->state=NDIS_OPEN_CLOSED;
    uint32_t a[2]={o->protocol_context,NDIS_BIND_SUCCESS};
    if(p->chars.close_complete) {
        if(start_call(e,NDIS_BC_CLOSE_COMPLETE,NDIS_HOST_PASSIVE,p->chars.close_complete,2,a,i,0)) o->calls++;
    } else free_open(e,i);
}
static bool open_usable(const struct ndis_binding *e,unsigned i)
{ return e->open[i].state==NDIS_OPEN_OPEN && e->adapter[e->open[i].adapter].running; }
/* ---- registration ---- */
int ndis_bind_adapter_add(struct ndis_binding *e,unsigned index,const char *name,uint32_t medium,uint32_t block,uint32_t context)
{
    if(!e || !e->live || index>=NDIS_BIND_ADAPTERS || e->adapter[index].live || !name || !name[0] ||
       strlen(name)>=NDIS_BIND_NAME || !block || adapter_named(e,name)>=0) return 0;
    struct ndis_bind_adapter *a=&e->adapter[index];
    *a=(struct ndis_bind_adapter){.live=true,.medium=medium,.block=block,.context=context,.instance=-1};
    memcpy(a->name,name,strlen(name)+1);
    a->name_string=make_string(e,name);
    return a->name_string?1:0;
}
static bool configured(const struct ndis_binding *e,unsigned p,unsigned a)
{
    const struct ndis_bind_protocol *q=&e->protocol[p];const struct ndis_bind_adapter *d=&e->adapter[a];
    if(q->bind_count) {
        for(unsigned i=0;i<q->bind_count;i++) if(same_name(q->bind_list[i],d->name)) return true;
        return false;
    }
    /* No Linkage\Bind: every adapter (ReactOS ndisBindMiniportsToProtocol),
     * except the virtual miniports of the protocol's own IM driver, which
     * NetCfg never binds below it (its LowerRange excludes them). */
    return !(d->virtual_adapter && q->im_driver>=0);
}
static bool bound(const struct ndis_binding *e,unsigned p,unsigned a)
{
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->open[i].state!=NDIS_OPEN_FREE && e->open[i].protocol==p &&
        e->open[i].adapter==a) return true;
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state!=NDIS_BW_FREE && !e->work[i].unbind &&
        e->work[i].protocol==p && e->work[i].adapter==a) return true;
    return false;
}
static int queue_work(struct ndis_binding *e,unsigned p,unsigned a,bool unbind,unsigned open)
{
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state==NDIS_BW_FREE) {
        e->work[i]=(struct ndis_bind_work){.state=NDIS_BW_QUEUED,.unbind=unbind,.protocol=p,.adapter=a,.open=open};
        e->protocol[p].binding_pass=true;return 1;
    }
    return fail(e,"ndis-bind-work");
}
static int bind_pass(struct ndis_binding *e,unsigned p)
{
    struct ndis_bind_protocol *q=&e->protocol[p];
    if(!q->live || q->deregistered || q->unloading || !q->chars.bind) return 1;
    /* The Linkage\Bind order, else the adapters' order. */
    if(q->bind_count) {
        for(unsigned i=0;i<q->bind_count;i++) {
            int a=adapter_named(e,q->bind_list[i]);
            if(a>=0 && e->adapter[a].running && !bound(e,p,(unsigned)a) && !queue_work(e,p,(unsigned)a,false,0)) return 0;
        }
    } else for(unsigned a=0;a<NDIS_BIND_ADAPTERS;a++)
        if(e->adapter[a].live && e->adapter[a].running && configured(e,p,a) && !bound(e,p,a) && !queue_work(e,p,a,false,0)) return 0;
    return 1;
}
int ndis_bind_protocol_linkage(struct ndis_binding *e,const char *name,const char *list,unsigned bytes)
{
    if(!e || !e->live || !name || !list) return 0;
    /* Recorded under the service name until the protocol registers. */
    int p=-1;
    for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) if(e->protocol[i].name[0] && same_name(e->protocol[i].name,name)) { p=(int)i;break; }
    if(p<0) for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) if(!e->protocol[i].live && !e->protocol[i].name[0]) { p=(int)i;break; }
    if(p<0 || strlen(name)>=NDIS_BIND_NAME) return 0;
    struct ndis_bind_protocol *q=&e->protocol[p];
    unsigned at=0,count=0;
    for(int pass=0;pass<2;pass++) {                /* validate, then store */
        at=0;count=0;
        while(at<bytes && list[at]) {
            unsigned n=0;while(at+n<bytes && list[at+n]) n++;
            if(at+n>=bytes || n>=NDIS_BIND_NAME || count==NDIS_BIND_ADAPTERS) return 0;
            if(pass) memcpy(q->bind_list[count],list+at,n+1);
            count++;at+=n+1;
        }
        if(at>=bytes) return 0;                   /* no terminating empty string */
    }
    unsigned n=(unsigned)strlen(name);
    for(unsigned i=0;i<=n;i++) q->name[i]=upper(name[i]);
    q->bind_count=count;
    if(q->live && !bind_pass(e,(unsigned)p)) return 0;
    return 1;
}
static uint32_t register_protocol(struct ndis_binding *e,uint32_t status_out,uint32_t handle_out,uint32_t chars,uint32_t bytes,bool vxd)
{
    if(!e || !e->live || !put(e,handle_out,0)) return 0;
    struct ndis_proto_chars32 c={0};
    if(bytes<2) return put(e,status_out,NDIS_BIND_BAD_CHARACTERISTICS),0;
    if(!rd(e,chars,&c,2)) return 0;
    unsigned minimum=c.major==3?56u:c.major==4?76u:c.major==5?108u:0;
    if(!minimum || (vxd && c.major==3 && c.minor<10)) return put(e,status_out,NDIS_BIND_BAD_VERSION),0;
    unsigned wire=vxd?(c.major==3?66u:c.major==4?74u:106u):minimum;
    if(bytes<wire) return put(e,status_out,NDIS_BIND_BAD_CHARACTERISTICS),0;
    if(vxd) {
        /* NDIS.VXD 4:E7D0 translates NT into this exact reordered table.
         * Normalize by offset; packed C pointer casts would still be wrong. */
        uint8_t raw[106]={0};if(!rd(e,chars,raw,wire)) return 0;
        memcpy(&c.flags,raw+2,4);
        memcpy(&c.open_complete,raw+6,40);
        memcpy(&c.bind,raw+46,4);memcpy(&c.unbind,raw+50,4);memcpy(&c.unload,raw+54,4);
        memcpy(&c.name_length,raw+58,2);memcpy(&c.name_maximum,raw+60,2);memcpy(&c.name_buffer,raw+62,4);
        if(c.major>=4) { memcpy(&c.receive_packet,raw+66,4);memcpy(&c.pnp,raw+70,4); }
        if(c.major>=5) { memcpy(c.reserved,raw+74,16);memcpy(&c.co_send_complete,raw+90,16); }
        /* 3.10 already has Bind/Unbind/Unload, before its Name. */
        if(c.major==3) minimum=76;
    } else if(!rd(e,chars,&c,minimum)) return 0;
    /* Every handler a characteristics table names lies in a loaded image. */
    const uint8_t *raw=(const uint8_t *)&c;
    for(unsigned off=8;off<minimum;off+=4) {
        if(off==48 || off==52 || (off>=76 && off<92)) continue; /* Name, Reserved */
        uint32_t fn;memcpy(&fn,raw+off,4);
        if(fn && !e->ops.executable(e->ops.context,fn)) return put(e,status_out,NDIS_BIND_BAD_CHARACTERISTICS),0;
    }
    char name[NDIS_BIND_NAME];
    if(chars>UINT32_MAX-(vxd?58u:48u) || !(vxd?read_ansi_name(e,chars+58,name,sizeof(name)):read_name(e,chars+48,name,sizeof(name)))) {
        if(!e->live) return 0;return put(e,status_out,NDIS_BIND_BAD_CHARACTERISTICS),0;
    }
    for(char *t=name;*t;t++) *t=upper(*t);
    /* A protocol of that name registered already: Windows refuses a second
     * registration of the same protocol. */
    for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) if(e->protocol[i].live && same_name(e->protocol[i].name,name))
        return put(e,status_out,NDIS_BIND_FAILURE),0;
    int p=-1;
    for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) if(!e->protocol[i].live && same_name(e->protocol[i].name,name)) { p=(int)i;break; }
    if(p<0) for(unsigned i=0;i<NDIS_BIND_PROTOCOLS;i++) if(!e->protocol[i].live && !e->protocol[i].name[0]) { p=(int)i;break; }
    if(p<0) return put(e,status_out,NDIS_BIND_RESOURCES),0;
    struct ndis_bind_protocol *q=&e->protocol[p];
    uint32_t handle=e->ops.alloc(e->ops.context,16);
    if(!handle) return put(e,status_out,NDIS_BIND_RESOURCES),0;
    uint32_t block[4]={PROTOCOL_TAG,(uint32_t)p,c.major,c.minor};
    if(!wr(e,handle,block,16)) return 0;
    q->live=true;q->deregistered=false;q->binds_complete_sent=false;q->handle=handle;q->chars=c;q->chars_bytes=minimum;q->vxd=vxd;
    memcpy(q->name,name,sizeof(name));q->im_driver=-1;
    /* NdisProtocolHandle is set before any ProtocolBindAdapter (ReactOS);
     * the binds run after DriverEntry's call returns, on the host's worker,
     * as Windows 2000 and later bind from a worker thread. */
    if(!put(e,handle_out,handle) || !put(e,status_out,NDIS_BIND_SUCCESS)) return 0;
    record(e,"protocol-registered");
    return bind_pass(e,(unsigned)p)?0:0;
}
uint32_t ndis_bind_register_protocol(struct ndis_binding *e,uint32_t status,uint32_t handle,uint32_t chars,uint32_t bytes)
{ return register_protocol(e,status,handle,chars,bytes,false); }
uint32_t ndis_bind_vxd_register_protocol(struct ndis_binding *e,uint32_t status,uint32_t handle,uint32_t chars,uint32_t bytes)
{ return register_protocol(e,status,handle,chars,bytes,true); }
bool ndis_bind_vxd_open(const struct ndis_binding *e,uint32_t binding)
{
    int i=e && e->live?open_of(e,binding):-1;
    return i>=0 && e->protocol[e->open[i].protocol].vxd;
}
uint32_t ndis_bind_deregister_protocol(struct ndis_binding *e,uint32_t status_out,uint32_t handle)
{
    if(!e || !e->live) return 0;
    int p=protocol_of(e,handle);
    if(p<0) return put(e,status_out,NDIS_BIND_FAILURE),0;
    /* Its bindings must be closed first (the unbind handlers close them). */
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if((e->open[i].state!=NDIS_OPEN_FREE && e->open[i].protocol==(unsigned)p) ||
        (e->work[i].state!=NDIS_BW_FREE && e->work[i].protocol==(unsigned)p)) return put(e,status_out,NDIS_BIND_FAILURE),0;
    for(unsigned i=0;i<NDIS_BIND_CALLS;i++) if(e->pnp[i].live && e->pnp[i].protocol==(unsigned)p)
        return put(e,status_out,NDIS_BIND_FAILURE),0;
    struct ndis_bind_protocol *q=&e->protocol[p];
    if(e->im.live && e->im.protocol==p) e->im.protocol=-1;
    release(e,&q->handle);
    char name[NDIS_BIND_NAME];memcpy(name,q->name,sizeof(name));
    char list[NDIS_BIND_ADAPTERS][NDIS_BIND_NAME];unsigned count=q->bind_count;memcpy(list,q->bind_list,sizeof(list));
    *q=(struct ndis_bind_protocol){.im_driver=-1};
    memcpy(q->name,name,sizeof(name));memcpy(q->bind_list,list,sizeof(list));q->bind_count=count;  /* the service's linkage stays */
    record(e,"protocol-deregistered");
    return put(e,status_out,NDIS_BIND_SUCCESS),0;
}
/* ---- binding work: ProtocolBindAdapter / ProtocolUnbindAdapter ---- */
static int pnp_start(struct ndis_binding *e,unsigned p,unsigned open,uint32_t context,uint32_t code)
{
    struct ndis_bind_protocol *q=&e->protocol[p];
    if(!q->chars.pnp || q->chars_bytes<76) return 1;
    unsigned i=0;
    while(i<NDIS_BIND_CALLS && e->pnp[i].live) i++;
    if(i==NDIS_BIND_CALLS) return fail(e,"ndis-bind-pnp-records");
    uint32_t event=e->ops.alloc(e->ops.context,NDIS_PNP_EVENT_BYTES);
    if(!event) return fail(e,"ndis-bind-pnp-pool");
    if(!put(e,event,code)) { release(e,&event);return 0; }
    uint32_t a[2]={context,event};
    e->pnp[i]=(struct ndis_bind_pnp){.live=true,.protocol=p,.open=open,.event=event,
        .binding=open<NDIS_BIND_OPENS?e->open[open].block:0};
    if(!start_call(e,NDIS_BC_PNP,NDIS_HOST_PASSIVE,q->chars.pnp,2,a,i,0)) {
        release(e,&e->pnp[i].event);e->pnp[i].live=false;return 0;
    }
    if(open<NDIS_BIND_OPENS) e->open[open].calls++;
    return 1;
}
static void send_pnp(struct ndis_binding *e,unsigned p,uint32_t context,uint32_t code)
{ (void)pnp_start(e,p,NDIS_BIND_OPENS,context,code); }
static void pnp_finish(struct ndis_binding *e,unsigned i)
{
    struct ndis_bind_pnp *v=&e->pnp[i];
    if(v->open<NDIS_BIND_OPENS) {
        unsigned o=v->open,a=e->open[o].adapter;
        if(e->pnp_pass[a].active && v->status!=NDIS_BIND_SUCCESS) e->pnp_pass[a].status=v->status;
        e->open[o].calls--;close_check(e,o);
    }
    release(e,&v->event);*v=(struct ndis_bind_pnp){0};
}
uint32_t ndis_bind_complete_pnp(struct ndis_binding *e,uint32_t status,uint32_t binding,uint32_t event)
{
    if(!e || !e->live) return 0;
    for(unsigned i=0;i<NDIS_BIND_CALLS;i++) {
        struct ndis_bind_pnp *v=&e->pnp[i];
        if(!v->live || v->event!=event) continue;
        if(v->binding!=binding || v->completed || status==NDIS_BIND_PENDING) return fail(e,"ndis-pnp-complete-context"),0;
        v->completed=true;v->status=status;
        if(v->returned) pnp_finish(e,i);
        return 0;
    }
    return fail(e,"ndis-pnp-complete-context"),0;
}
int ndis_bind_pnp_step(struct ndis_binding *e,unsigned a,uint32_t code,uint32_t *status)
{
    if(!e || !e->live || a>=NDIS_BIND_ADAPTERS || !e->adapter[a].live || !status) return -EIO;
    if(!e->pnp_pass[a].active) {
        e->pnp_pass[a].active=true;e->pnp_pass[a].next=0;e->pnp_pass[a].code=code;e->pnp_pass[a].status=NDIS_BIND_SUCCESS;
    } else if(e->pnp_pass[a].code!=code) return -EBUSY;
    for(unsigned i=0;i<NDIS_BIND_CALLS;i++) if(e->pnp[i].live && e->pnp[i].open<NDIS_BIND_OPENS &&
        e->open[e->pnp[i].open].adapter==a) return -EAGAIN;
    while(e->pnp_pass[a].next<NDIS_BIND_OPENS) {
        unsigned o=e->pnp_pass[a].next++;
        struct ndis_bind_open *v=&e->open[o];
        if(v->state!=NDIS_OPEN_OPEN || v->adapter!=a || !e->protocol[v->protocol].chars.pnp) continue;
        if(!pnp_start(e,v->protocol,o,v->protocol_context,code)) return -EIO;
        return -EAGAIN;
    }
    *status=e->pnp_pass[a].status;e->pnp_pass[a].active=false;return 1;
}
static void work_release(struct ndis_binding *e,struct ndis_bind_work *w)
{
    release(e,&w->status);release(e,&w->context);release(e,&w->device_name);release(e,&w->registry_path);
    unsigned p=w->protocol;*w=(struct ndis_bind_work){0};
    /* The first pass over: NetEventBindsComplete with a NULL binding
     * context (ReactOS NdisRegisterProtocol sends it after binding). */
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state!=NDIS_BW_FREE && e->work[i].protocol==p) return;
    struct ndis_bind_protocol *q=&e->protocol[p];
    if(q->live && q->binding_pass) {
        q->binding_pass=false;
        if(!q->binds_complete_sent) { q->binds_complete_sent=true;send_pnp(e,p,0,NDIS_NET_EVENT_BINDS_COMPLETE); }
    }
}
static int work_open(const struct ndis_binding *e,const struct ndis_bind_work *w)
{
    const struct ndis_bind_open *o=&e->open[w->open];
    return o->state!=NDIS_OPEN_FREE && o->block==w->open_block?(int)w->open:-1;
}
static void work_finish(struct ndis_binding *e,unsigned i,uint32_t status)
{
    struct ndis_bind_work *w=&e->work[i];
    if(w->unbind) {
        /* The handler closes the binding (NdisCloseAdapter inside it); a
         * close it pended completes first. A binding still open when the
         * unbind is over cannot be torn down under the driver: on Windows
         * the removal waits on it forever, here it is a contained hang. */
        int o=work_open(e,w);
        if(o>=0 && e->open[o].state==NDIS_OPEN_OPEN) { fail(e,"ndis-unbind-left-open");return; }
        if(o>=0) { w->state=NDIS_BW_PENDED;w->close_wait=true;w->due=now(e)+NDIS_BIND_PENDING_US;return; }
        (void)status;record(e,"protocol-unbound");
    } else record(e,status==NDIS_BIND_SUCCESS?"protocol-bound":"protocol-bind-failed");
    work_release(e,w);
}
static void work_start(struct ndis_binding *e,unsigned i)
{
    struct ndis_bind_work *w=&e->work[i];struct ndis_bind_protocol *q=&e->protocol[w->protocol];
    struct ndis_bind_adapter *d=&e->adapter[w->adapter];
    w->status=e->ops.alloc(e->ops.context,4);w->context=e->ops.alloc(e->ops.context,8);
    if(!w->status || !w->context) { fail(e,"ndis-bind-pool");return; }
    uint32_t pending=NDIS_BIND_PENDING,tag[2]={0x444e4243u,i};
    if(!wr(e,w->status,&pending,4) || !wr(e,w->context,tag,8)) return;
    if(w->unbind) {
        struct ndis_bind_open *o=&e->open[w->open];
        if(!q->chars.unbind) {                 /* NDIS 3.0: no PnP unbind; the binding goes with the adapter */
            if(o->lower) {
                o->silent_close=true;o->unbinding=true;o->state=NDIS_OPEN_CLOSING;w->open_block=o->block;
                w->state=NDIS_BW_PENDED;w->close_wait=true;w->due=now(e)+NDIS_BIND_PENDING_US;
                close_check(e,w->open);return;
            }
            if(o->sends || o->requests || o->calls) { o->state=NDIS_OPEN_CLOSED;w->open_block=o->block;
                w->state=NDIS_BW_PENDED;w->close_wait=true;w->due=now(e)+NDIS_BIND_PENDING_US;return; }
            free_open(e,w->open);work_release(e,w);return;
        }
        o->unbinding=true;w->open_block=o->block;
        uint32_t a[3]={w->status,o->protocol_context,w->context};
        if(start_call(e,NDIS_BC_UNBIND,NDIS_HOST_PASSIVE,q->chars.unbind,3,a,i,0)) { w->state=NDIS_BW_CALLED;w->due=now(e)+NDIS_BIND_CALL_US; }
        return;
    }
    /* SystemSpecific1, the ProtocolSection NdisOpenProtocolConfiguration
     * opens: round 30 (lead decision 1) the per-binding key as Windows 2000
     * and later lay it out, Services\<protocol>\Parameters\Adapters\
     * <adapter> with the adapter's name after "\Device\" (its instance
     * GUID; Tcpip\Parameters\Adapters\{GUID} on Windows XP). Round 29
     * followed ReactOS's NT 4 form, Services\<adapter>\Parameters\<protocol>. */
    char path[NDIS_BIND_NAME*2+64];const char *key=d->name;
    if(!strncmp(key,"\\Device\\",8) || !strncmp(key,"\\DEVICE\\",8)) key+=8;
    unsigned at=0;const char *parts[4]={"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\",q->name,"\\Parameters\\Adapters\\",key};
    for(unsigned k=0;k<4;k++) { unsigned n=(unsigned)strlen(parts[k]);if(at+n>=sizeof(path)) { fail(e,"ndis-bind-path");return; }
        memcpy(path+at,parts[k],n);at+=n; }
    path[at]=0;
    w->device_name=q->vxd?make_ansi_string(e,d->name):make_string(e,d->name);
    w->registry_path=q->vxd?make_ansi_string(e,path):make_string(e,path);
    if(!w->device_name || !w->registry_path) { if(e->live) fail(e,"ndis-bind-pool");return; }
    uint32_t a[5]={w->status,w->context,w->device_name,w->registry_path,0};
    if(start_call(e,NDIS_BC_BIND,NDIS_HOST_PASSIVE,q->chars.bind,5,a,i,0)) { w->state=NDIS_BW_CALLED;w->due=now(e)+NDIS_BIND_CALL_US; }
}
static int work_of(const struct ndis_binding *e,uint32_t context,bool unbind)
{
    if(!context) return -1;
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state>=NDIS_BW_CALLED && e->work[i].context==context &&
        e->work[i].unbind==unbind) return (int)i;
    return -1;
}
uint32_t ndis_bind_complete_bind(struct ndis_binding *e,uint32_t context,uint32_t status,uint32_t open_status)
{
    (void)open_status;
    if(!e || !e->live) return 0;
    int i=work_of(e,context,false);
    if(i<0) return fail(e,"ndis-complete-bind-context"),0;
    struct ndis_bind_work *w=&e->work[i];
    if(w->state==NDIS_BW_CALLED) {
        if(w->early) return fail(e,"ndis-complete-bind-twice"),0;
        w->early=true;w->early_status=status;return 0;
    }
    work_finish(e,(unsigned)i,status);return 0;
}
uint32_t ndis_bind_complete_unbind(struct ndis_binding *e,uint32_t context,uint32_t status)
{
    if(!e || !e->live) return 0;
    int i=work_of(e,context,true);
    if(i<0) return fail(e,"ndis-complete-unbind-context"),0;
    struct ndis_bind_work *w=&e->work[i];
    if(w->state==NDIS_BW_CALLED) {
        if(w->early) return fail(e,"ndis-complete-unbind-twice"),0;
        w->early=true;w->early_status=status;return 0;
    }
    work_finish(e,(unsigned)i,status);return 0;
}
uint32_t ndis_bind_reenumerate(struct ndis_binding *e,uint32_t handle)
{
    if(!e || !e->live) return 0;
    int p=protocol_of(e,handle);
    if(p<0) return fail(e,"ndis-reenumerate-handle"),0;
    (void)bind_pass(e,(unsigned)p);return 0;
}
int ndis_bind_adapter_running(struct ndis_binding *e,unsigned index,bool running)
{
    if(!e || !e->live || index>=NDIS_BIND_ADAPTERS || !e->adapter[index].live) return 0;
    struct ndis_bind_adapter *d=&e->adapter[index];
    if(d->running==running && running) return 1;
    d->running=running;
    if(running) {
        /* Round 32: a new adapter binds every registered protocol
         * configured for it (NDIS calls ProtocolBindAdapter on each adapter
         * arrival), except one whose driver is being unloaded. */
        for(unsigned p=0;p<NDIS_BIND_PROTOCOLS;p++) if(e->protocol[p].live && !e->protocol[p].unloading && configured(e,p,index) &&
            !bound(e,p,index) && e->protocol[p].chars.bind && !queue_work(e,p,index,false,0)) return 0;
        return 1;
    }
    /* Stopping: queued binds to it are dropped; every open gets an unbind. */
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state==NDIS_BW_QUEUED && !e->work[i].unbind && e->work[i].adapter==index)
        work_release(e,&e->work[i]);
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->open[i].state==NDIS_OPEN_OPEN && e->open[i].adapter==index && !e->open[i].unbinding) {
        bool queued=false;
        for(unsigned k=0;k<NDIS_BIND_OPENS;k++) if(e->work[k].state!=NDIS_BW_FREE && e->work[k].unbind && e->work[k].open==i) queued=true;
        if(!queued && !queue_work(e,e->open[i].protocol,index,true,i)) return 0;
    }
    return 1;
}
/* fx-ndis round 32 (teams): a stopped physical adapter leaves the engine
 * once nothing refers to it (its device was disabled or removed; NDIS
 * frees the adapter's binding list when the device's stack goes). */
int ndis_bind_adapter_remove(struct ndis_binding *e,unsigned index)
{
    if(!e || !e->live || index>=NDIS_BIND_ADAPTERS || !e->adapter[index].live || e->adapter[index].running ||
       e->adapter[index].virtual_adapter || !ndis_bind_adapter_quiet(e,index)) return 0;
    struct ndis_bind_adapter *d=&e->adapter[index];
    release(e,&d->name_string);*d=(struct ndis_bind_adapter){.instance=-1};
    record(e,"adapter-removed");return 1;
}
/* ---- NdisOpenAdapter / NdisCloseAdapter ---- */
uint32_t ndis_bind_open_adapter(struct ndis_binding *e,const uint32_t a[11])
{
    /* Status, OpenErrorStatus, NdisBindingHandle, SelectedMediumIndex,
     * MediumArray, MediumArraySize, NdisProtocolHandle,
     * ProtocolBindingContext, AdapterName, OpenOptions, AddressingInformation. */
    if(!e || !e->live || !put(e,a[1],NDIS_BIND_SUCCESS)) return 0;
    int p=protocol_of(e,a[6]);
    if(p<0) { put(e,a[1],NDIS_BIND_FAILURE);return put(e,a[0],NDIS_BIND_FAILURE),0; }
    char name[NDIS_BIND_NAME];
    bool vxd=e->protocol[p].vxd;
    if(!(vxd?read_ansi_name(e,a[8],name,sizeof(name)):read_name(e,a[8],name,sizeof(name))))
        return e->live?(put(e,a[0],NDIS_BIND_ADAPTER_NOT_FOUND),0):0;
    int d=adapter_named(e,name);
    if(d<0 || !e->adapter[d].running) return put(e,a[0],NDIS_BIND_ADAPTER_NOT_FOUND),0;
    uint32_t media[64],count=a[5];
    if(!count || count>64 || !rd(e,a[4],media,count*4)) return e->live?(put(e,a[0],NDIS_BIND_UNSUPPORTED_MEDIA),0):0;
    unsigned selected=count;
    for(unsigned i=0;i<count;i++) if(media[i]==e->adapter[d].medium) { selected=i;break; }
    if(selected==count) return put(e,a[0],NDIS_BIND_UNSUPPORTED_MEDIA),0;
    unsigned slot=NDIS_BIND_OPENS;
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->open[i].state==NDIS_OPEN_FREE) { slot=i;break; }
    if(slot==NDIS_BIND_OPENS) return put(e,a[0],NDIS_BIND_RESOURCES),0;
    uint32_t block=e->ops.alloc(e->ops.context,vxd?125u:sizeof(struct ndis_open32));
    if(!block) return put(e,a[0],NDIS_BIND_RESOURCES),0;
    const struct ndis_proto_chars32 *c=&e->protocol[p].chars;const struct ndis_bind_adapter *ad=&e->adapter[d];
    struct ndis_open32 o={.mac_handle=block,.binding_handle=block,.miniport_handle=ad->block,.protocol_handle=a[6],
        .protocol_context=a[7],.adapter_context=ad->context,.bind_device_name=ad->name_string,.root_device_name=ad->name_string,
        .send=e->ops.open_send,.transfer=e->ops.open_transfer,.send_complete=c->send_complete,
        .transfer_complete=c->transfer_complete,.receive=c->receive,.receive_complete=c->receive_complete,
        .request_complete=c->request_complete,.receive_packet=e->protocol[p].chars_bytes>=76?c->receive_packet:0,
        .send_packets=e->ops.open_send_packets,.reset=e->ops.open_reset,.request=e->ops.open_request,
        .reset_complete=c->reset_complete,.status=c->status,.status_complete=c->status_complete};
    if(vxd) {
        /* Original E1C6/E1F4–E28E. Private fields remain zero; every
         * executable pointer is a mediated veneer or validated callback. */
        uint32_t raw[32]={0};raw[0]=0x4e504f4eu;raw[4]=block;raw[7]=a[6];raw[9]=a[7];
        raw[15]=o.send;raw[16]=o.transfer;raw[17]=o.send_complete;raw[18]=o.transfer_complete;
        raw[19]=o.receive;raw[20]=o.receive_complete;raw[22]=o.receive_packet;
        raw[23]=o.request;raw[24]=o.reset;raw[25]=o.request;raw[26]=o.status;raw[27]=o.status_complete;
        raw[28]=o.reset_complete;raw[29]=o.request_complete;
        if(!wr(e,block,raw,125)) return 0;
    } else if(!wr(e,block,&o,sizeof(o))) return 0;
    e->open[slot]=(struct ndis_bind_open){.state=NDIS_OPEN_OPEN,.protocol=(unsigned)p,.adapter=(unsigned)d,
        .block=block,.protocol_context=a[7]};
    if(!put(e,a[2],block) || !put(e,a[3],selected)) return 0;
    if(e->lower.open && (!e->lower.applies || e->lower.applies(e->ops.context,(unsigned)d))) {
        e->open[slot].lower=true;
        e->open[slot].state=NDIS_OPEN_OPENING;e->open[slot].error_out=a[1];e->open[slot].selected_out=a[3];
        uint32_t status=e->lower.open(e->ops.context,block,(unsigned)d,media,count,a[9],a[10]);
        if(status!=NDIS_BIND_PENDING) {
            e->open[slot].state=NDIS_OPEN_OPEN;
            if(status) { free_open(e,slot);put(e,a[2],0); }
        }
        return put(e,a[0],status),0;
    }
    record(e,"adapter-opened");
    return put(e,a[0],NDIS_BIND_SUCCESS),0;
}
uint32_t ndis_bind_close_adapter(struct ndis_binding *e,uint32_t status_out,uint32_t binding)
{
    if(!e || !e->live) return 0;
    int i=open_of(e,binding);
    if(i<0 || e->open[i].state!=NDIS_OPEN_OPEN) return put(e,status_out,NDIS_BIND_FAILURE),0;
    struct ndis_bind_open *o=&e->open[i];
    o->state=NDIS_OPEN_CLOSING;
    if(o->lower || o->sends || o->requests || o->calls) {
        close_check(e,(unsigned)i);
        record(e,"adapter-close-pended");
        return put(e,status_out,NDIS_BIND_PENDING),0;
    }
    free_open(e,(unsigned)i);record(e,"adapter-closed");
    /* A pended unbind waiting for this close completes on the next poll. */
    return put(e,status_out,NDIS_BIND_SUCCESS),0;
}
int ndis_bind_lower_open_complete(struct ndis_binding *e,uint32_t binding,uint32_t status,uint32_t error,uint32_t selected)
{
    int i=e && e->live?open_of(e,binding):-1;
    if(i<0 || e->open[i].state!=NDIS_OPEN_OPENING || status==NDIS_BIND_PENDING) return 0;
    struct ndis_bind_open *o=&e->open[i];
    if(!put(e,o->error_out,error) || !put(e,o->selected_out,selected)) return 0;
    o->error_out=o->selected_out=0;o->state=status?NDIS_OPEN_CLOSED:NDIS_OPEN_OPEN;
    uint32_t a[3]={o->protocol_context,status,error};
    if(start_call(e,NDIS_BC_OPEN_COMPLETE,NDIS_HOST_PASSIVE,e->protocol[o->protocol].chars.open_complete,3,a,(unsigned)i,status)) o->calls++;
    else if(status) free_open(e,(unsigned)i);
    return e->live;
}
int ndis_bind_lower_close_complete(struct ndis_binding *e,uint32_t binding,uint32_t status)
{
    int i=e && e->live?open_of(e,binding):-1;
    if(i<0 || e->open[i].state!=NDIS_OPEN_CLOSING || !e->open[i].lower_closing || status==NDIS_BIND_PENDING) return 0;
    struct ndis_bind_open *o=&e->open[i];o->lower_closing=false;
    o->state=status?NDIS_OPEN_OPEN:NDIS_OPEN_CLOSED;
    if(o->silent_close) { if(status) return fail(e,"ndis-fullmac-forced-close");free_open(e,(unsigned)i);return 1; }
    uint32_t a[2]={o->protocol_context,status};
    if(start_call(e,NDIS_BC_CLOSE_COMPLETE,NDIS_HOST_PASSIVE,e->protocol[o->protocol].chars.close_complete,2,a,(unsigned)i,status)) o->calls++;
    else if(!status) free_open(e,(unsigned)i);
    return e->live;
}
/* ---- requests ---- */
static void request_submit(struct ndis_binding *e,unsigned adapter);
static void request_done(struct ndis_binding *e,unsigned r,uint32_t status,uint32_t done,uint32_t needed,bool report)
{
    struct ndis_bind_request *q=&e->request[r];struct ndis_bind_open *o=&e->open[q->open];
    uint32_t counts[2]={done,needed};
    if(done>q->length || !wr(e,q->request+32,counts,8)) { if(e->live) fail(e,"ndis-request-counts");return; }
    if(report) {
        uint32_t a[3]={o->protocol_context,q->request,status};
        if(start_call(e,NDIS_BC_REQUEST_COMPLETE,NDIS_HOST_DPC,e->protocol[o->protocol].chars.request_complete,3,a,q->open,0)) o->calls++;
    }
    unsigned open=q->open,adapter=o->adapter;
    o->requests--;*q=(struct ndis_bind_request){0};
    close_check(e,open);
    request_submit(e,adapter);
}
static void request_submit(struct ndis_binding *e,unsigned adapter)
{
    for(unsigned i=0;i<NDIS_BIND_REQUESTS;i++) if(e->request[i].live && e->request[i].submitted && e->open[e->request[i].open].adapter==adapter) return;
    for(unsigned i=0;i<NDIS_BIND_REQUESTS && e->live;i++) {
        struct ndis_bind_request *q=&e->request[i];
        if(!q->live || q->submitted || e->open[q->open].adapter!=adapter) continue;
        q->submitted=true;uint32_t done=0,needed=0;
        uint32_t status=e->open[q->open].lower?e->lower.request(e->ops.context,e->open[q->open].block,q->request):e->ops.request(e->ops.context,adapter,q->set,q->oid,q->buffer,q->length,&done,&needed);
        if(status==NDIS_BIND_PENDING) return;
        request_done(e,i,status,done,needed,true);return;
    }
}
uint32_t ndis_bind_request_service(struct ndis_binding *e,uint32_t status_out,uint32_t binding,uint32_t request)
{
    if(!e || !e->live) return NDIS_BIND_FAILURE;
    int i=open_of(e,binding);
    if(i<0) return fail(e,"ndis-request-binding"),NDIS_BIND_FAILURE;
    if(!open_usable(e,(unsigned)i)) return put(e,status_out,e->open[i].state==NDIS_OPEN_OPEN?NDIS_BIND_ADAPTER_NOT_READY:NDIS_BIND_CLOSING),e->open[i].state==NDIS_OPEN_OPEN?NDIS_BIND_ADAPTER_NOT_READY:NDIS_BIND_CLOSING;
    struct ndis_request32 r;
    memset(&r,0,sizeof(r));if(!rd(e,request,&r,40)) return NDIS_BIND_FAILURE;
    if(r.type!=0 && r.type!=1 && r.type!=2) return put(e,status_out,NDIS_BIND_NOT_SUPPORTED),NDIS_BIND_NOT_SUPPORTED;
    for(unsigned k=0;k<NDIS_BIND_REQUESTS;k++) if(e->request[k].live && e->request[k].request==request)
        return fail(e,"ndis-request-twice"),NDIS_BIND_FAILURE;
    unsigned slot=NDIS_BIND_REQUESTS;
    for(unsigned k=0;k<NDIS_BIND_REQUESTS;k++) if(!e->request[k].live) { slot=k;break; }
    if(slot==NDIS_BIND_REQUESTS) return put(e,status_out,NDIS_BIND_RESOURCES),NDIS_BIND_RESOURCES;
    e->request[slot]=(struct ndis_bind_request){.live=true,.open=(unsigned)i,.request=request,.set=r.type==1,
        .oid=r.oid,.buffer=r.buffer,.length=r.length};
    e->open[i].requests++;
    /* Requests to one adapter run one at a time in arrival order. A
     * request the adapter answers at once returns its status here, without
     * ProtocolRequestComplete; otherwise PENDING. */
    bool busy=false;
    for(unsigned k=0;k<NDIS_BIND_REQUESTS;k++) if(e->request[k].live && e->request[k].submitted &&
        e->open[e->request[k].open].adapter==e->open[i].adapter) busy=true;
    if(!busy) {
        e->request[slot].submitted=true;uint32_t done=0,needed=0;
        uint32_t status=e->open[i].lower?e->lower.request(e->ops.context,binding,request):e->ops.request(e->ops.context,e->open[i].adapter,r.type==1,r.oid,r.buffer,r.length,&done,&needed);
        if(status!=NDIS_BIND_PENDING) {
            request_done(e,slot,status,done,needed,false);
            return put(e,status_out,status),status;
        }
    }
    return put(e,status_out,NDIS_BIND_PENDING),NDIS_BIND_PENDING;
}
int ndis_bind_request_complete(struct ndis_binding *e,unsigned adapter,uint32_t status,uint32_t done,uint32_t needed)
{
    if(!e || !e->live || status==NDIS_BIND_PENDING) return 0;
    for(unsigned i=0;i<NDIS_BIND_REQUESTS;i++) if(e->request[i].live && e->request[i].submitted && e->open[e->request[i].open].adapter==adapter) {
        request_done(e,i,status,done,needed,true);return e->live;
    }
    return 0;
}
uint32_t ndis_bind_reset_service(struct ndis_binding *e,uint32_t status_out,uint32_t binding)
{
    if(!e || !e->live) return NDIS_BIND_FAILURE;
    int i=open_of(e,binding);
    if(i<0) return fail(e,"ndis-reset-binding"),NDIS_BIND_FAILURE;
    if(!open_usable(e,(unsigned)i)) return put(e,status_out,NDIS_BIND_CLOSING),NDIS_BIND_CLOSING;
    unsigned d=e->open[i].adapter;
    if(e->reset_live[d]) return put(e,status_out,NDIS_BIND_RESET_IN_PROGRESS),NDIS_BIND_RESET_IN_PROGRESS;
    uint32_t status=e->open[i].lower?e->lower.reset(e->ops.context,binding):e->ops.reset(e->ops.context,d);
    if(status==NDIS_BIND_PENDING) { e->reset_live[d]=true;e->open[i].reset=true;e->open[i].requests++; }
    return put(e,status_out,status),status;
}
int ndis_bind_reset_complete(struct ndis_binding *e,unsigned adapter,uint32_t status)
{
    if(!e || !e->live || adapter>=NDIS_BIND_ADAPTERS || !e->reset_live[adapter] || status==NDIS_BIND_PENDING) return 0;
    e->reset_live[adapter]=false;
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->open[i].state!=NDIS_OPEN_FREE && e->open[i].reset && e->open[i].adapter==adapter) {
        struct ndis_bind_open *o=&e->open[i];o->reset=false;o->requests--;
        uint32_t a[2]={o->protocol_context,status};
        uint32_t fn=e->protocol[o->protocol].chars.reset_complete;
        if(fn && start_call(e,NDIS_BC_RESET_COMPLETE,NDIS_HOST_DPC,fn,2,a,i,0)) o->calls++;
        close_check(e,i);
    }
    return e->live;
}
/* ---- sends ---- */
/* A packet crossing the NT/Win9x boundary gets its own descriptor AND data.
 * Private reservations are zeroed, never aliases of another ABI's fields.
 * The existing miniport frame/chain limits apply on both sides. */
static uint32_t packet_copy_abi(struct ndis_binding *e,uint32_t packet,bool from_vxd,uint32_t status,uint32_t *mdl_out)
{
    if(mdl_out) *mdl_out=0;
    uint32_t prefix[8],seen[32],data[32],length[32],count=0,total=0,next;
    if(!rd(e,packet,prefix,32)) return 0;
    next=prefix[2];
    while(next) {
        if(count==32) return fail(e,"ndis-packet-abi-chain"),0;
        for(unsigned j=0;j<count;j++) if(seen[j]==next) return fail(e,"ndis-packet-abi-cycle"),0;
        uint32_t b[7]={0};if(!rd(e,next,b,from_vxd?16u:28u)) return 0;
        uint32_t bytes=b[from_vxd?3:5],address=b[from_vxd?1:3];
        if(bytes>FRAME_MAX-total || bytes>UINT32_MAX-address) return fail(e,"ndis-packet-abi-size"),0;
        seen[count]=next;data[count]=address;length[count]=bytes;count++;total+=bytes;next=b[0];
    }
    if(!total || !count || seen[count-1]!=prefix[3]) return fail(e,"ndis-packet-abi-tail"),0;
    /* Existing host packets reserve 192 bytes; buffer and data follow. */
    uint32_t at=e->ops.alloc(e->ops.context,224u+total),mdl=0;if(!at) return 0;
    if(from_vxd) {
        if(!e->buffers.create || !e->buffers.destroy) { release(e,&at);return 0; }
        mdl=e->buffers.create(e->buffers.context,at+224,total);
        if(!mdl) { release(e,&at);return 0; }
    }
    uint32_t p[48]={0};p[0]=1;p[1]=total;p[2]=p[3]=at+192;p[5]=1;p[6]=prefix[6];p[7]=1u|(prefix[7]&0xff00u)|(96u<<16);
    p[(96u+28u)/4u]=status;
    if(from_vxd) { p[2]=p[3]=mdl;p[7]|=0xc000u; }
    uint32_t b[4]={0,at+224,0,total};
    if(!wr(e,at,p,sizeof(p)) || (!from_vxd && !wr(e,at+192,b,16))) goto failed;
    uint32_t done=0;
    for(unsigned i=0;i<count;i++) {
        if(length[i] && !copy_host(e,at+224+done,data[i],length[i])) goto failed;
        done+=length[i];
    }
    if(mdl_out) *mdl_out=mdl;return at;
failed:
    /* A provider that cannot release a still-DMA-owned MDL also retains
     * its backing. Fencing owns the cleanup after this real fault. */
    if(mdl && !e->buffers.destroy(e->buffers.context,mdl)) return fail(e,"ndis-packet-abi-mdl-owned"),0;
    release(e,&at);return 0;
}
static int sent_add(struct ndis_binding *e,unsigned open,uint32_t packet,bool always)
{
    for(unsigned i=0;i<NDIS_BIND_PACKETS;i++) if(e->sent[i].live && e->sent[i].packet==packet) return fail(e,"ndis-send-twice"),-1;
    for(unsigned i=0;i<NDIS_BIND_PACKETS;i++) if(!e->sent[i].live) {
        uint32_t copy=0,mdl=0;
        if(e->protocol[e->open[open].protocol].vxd && !e->open[open].lower) {
            copy=packet_copy_abi(e,packet,true,NDIS_BIND_SUCCESS,&mdl);if(!copy) return e->live?-2:-1;
        }
        e->sent[i]=(struct ndis_bind_sent){.live=true,.open=open,.packet=packet,.lower_packet=copy?copy:packet,.copy=copy,.mdl=mdl,.complete_always=always};
        e->open[open].sends++;return (int)i;
    }
    return -2;
}
static void sent_done(struct ndis_binding *e,unsigned i,uint32_t status,bool report)
{
    struct ndis_bind_sent *t=&e->sent[i];unsigned open=t->open;struct ndis_bind_open *o=&e->open[open];
    if(t->mdl && !e->buffers.destroy(e->buffers.context,t->mdl)) { fail(e,"ndis-packet-abi-mdl-owned");return; }
    uint32_t packet=t->packet;release(e,&t->copy);*t=(struct ndis_bind_sent){0};o->sends--;
    if(report) {
        uint32_t a[3]={o->protocol_context,packet,status};
        if(start_call(e,NDIS_BC_SEND_COMPLETE,NDIS_HOST_DPC,e->protocol[o->protocol].chars.send_complete,3,a,open,0)) o->calls++;
    }
    close_check(e,open);
}
uint32_t ndis_bind_send(struct ndis_binding *e,uint32_t binding,uint32_t packet)
{
    if(!e || !e->live) return NDIS_BIND_FAILURE;
    int i=open_of(e,binding);
    if(i<0 || !packet) return fail(e,"ndis-send-binding"),NDIS_BIND_FAILURE;
    if(!open_usable(e,(unsigned)i)) return e->open[i].state==NDIS_OPEN_OPEN?NDIS_BIND_ADAPTER_NOT_READY:NDIS_BIND_CLOSING;
    int s=sent_add(e,(unsigned)i,packet,false);
    if(s==-2) return NDIS_BIND_RESOURCES;
    if(s<0) return NDIS_BIND_FAILURE;
    uint32_t lower=e->sent[s].lower_packet;
    uint32_t status=e->open[i].lower?e->lower.send(e->ops.context,binding,lower):e->ops.send(e->ops.context,e->open[i].adapter,lower);
    /* A status other than PENDING is the send's result: no SendComplete. */
    if(status!=NDIS_BIND_PENDING && e->live) sent_done(e,(unsigned)s,status,false);
    return status;
}
uint32_t ndis_bind_send_packets(struct ndis_binding *e,uint32_t binding,uint32_t array,uint32_t count)
{
    if(!e || !e->live) return 0;
    int i=open_of(e,binding);uint32_t packets[64];
    if(i<0 || !count || count>64 || !rd(e,array,packets,count*4)) return fail(e,"ndis-send-packets"),0;
    struct ndis_bind_open *o=&e->open[i];
    /* NdisSendPackets: every packet completes through ProtocolSendComplete,
     * whatever the adapter answered (NDIS 5 SendPacketsHandler is VOID). */
    for(unsigned k=0;k<count && e->live;k++) {
        uint32_t status;int s;
        if(!packets[k]) return fail(e,"ndis-send-packets"),0;
        if(!open_usable(e,(unsigned)i)) status=o->state==NDIS_OPEN_OPEN?NDIS_BIND_ADAPTER_NOT_READY:NDIS_BIND_CLOSING;
        else if((s=sent_add(e,(unsigned)i,packets[k],true))==-1) return 0;
        else if(s==-2) status=NDIS_BIND_RESOURCES;
        else {
            uint32_t lower=e->sent[s].lower_packet;
            status=o->lower?e->lower.send(e->ops.context,binding,lower):e->ops.send(e->ops.context,o->adapter,lower);
            if(status==NDIS_BIND_PENDING || !e->live) continue;
            sent_done(e,(unsigned)s,status,true);continue;
        }
        uint32_t a[3]={o->protocol_context,packets[k],status};
        if(start_call(e,NDIS_BC_SEND_COMPLETE,NDIS_HOST_DPC,e->protocol[o->protocol].chars.send_complete,3,a,(unsigned)i,0)) o->calls++;
    }
    return 0;
}
int ndis_bind_send_complete(struct ndis_binding *e,unsigned adapter,uint32_t packet,uint32_t status)
{
    if(!e || !e->live || status==NDIS_BIND_PENDING) return 0;
    for(unsigned i=0;i<NDIS_BIND_PACKETS;i++) if(e->sent[i].live && e->sent[i].lower_packet==packet && e->open[e->sent[i].open].adapter==adapter) {
        sent_done(e,i,status,true);return e->live;
    }
    return 0;
}
/* ---- receive indications ---- */
/* A packet descriptor's buffer chain, checked as miniport.c's packet_chain
 * checks it (at most 32 buffers, FRAME_MAX bytes, no loop, Tail the last);
 * copy: the frame is copied to that host allocation (length bytes). */
struct mdl32 { uint32_t next;uint16_t size,flags;uint32_t process,mapped,start,bytes,offset; };
static int packet_frame(struct ndis_binding *e,uint32_t packet,uint32_t copy,unsigned *length,uint32_t *status)
{
    struct { uint32_t physical,total,head,tail,pool,count,flags;uint8_t valid,packet_flags;uint16_t oob; } p;
    if(!rd(e,packet,&p,32) || p.oob<56 || p.oob>512 || !rd(e,packet+p.oob+28,status,4)) return 0;
    uint32_t next=p.head,seen[32];unsigned count=0,total=0;
    while(next) {
        if(count==32) return 0;
        for(unsigned j=0;j<count;j++) if(seen[j]==next) return 0;
        seen[count++]=next;struct mdl32 b;
        if(!rd(e,next,&b,sizeof(b)) || !b.bytes || b.bytes>FRAME_MAX-total) return 0;
        if(copy && !copy_host(e,copy+total,b.mapped,b.bytes)) return 0;
        total+=b.bytes;next=b.next;
    }
    if(!count || seen[count-1]!=p.tail) return 0;
    *length=total;return 1;
}
static void packet_check(struct ndis_binding *e,unsigned i)
{
    struct ndis_bind_packet *k=&e->packet[i];
    if(!k->live || k->calls || k->references) return;
    unsigned adapter=k->adapter;uint32_t packet=k->packet;bool returned=k->returned;
    release(e,&k->data);release(e,&k->vxd_packet);*k=(struct ndis_bind_packet){0};
    if(!returned) e->ops.returned(e->ops.context,adapter,packet);
}
int ndis_bind_indicate_packets(struct ndis_binding *e,unsigned adapter,const uint32_t *packets,unsigned count)
{ return ndis_bind_indicate_packets_ex(e,adapter,packets,count,0); }
int ndis_bind_adapter_opens(const struct ndis_binding *e,unsigned adapter)
{
    if(!e || !e->live || adapter>=NDIS_BIND_ADAPTERS || !e->adapter[adapter].running) return 0;
    int n=0;
    for(unsigned o=0;o<NDIS_BIND_OPENS;o++) if(open_usable(e,o) && e->open[o].adapter==adapter) n++;
    return n;
}
bool ndis_bind_adapter_quiet(const struct ndis_binding *e,unsigned adapter)
{
    if(!e || !e->live || adapter>=NDIS_BIND_ADAPTERS) return true;
    if(e->reset_live[adapter]) return false;
    for(unsigned o=0;o<NDIS_BIND_OPENS;o++) if(e->open[o].state!=NDIS_OPEN_FREE && e->open[o].adapter==adapter) return false;
    for(unsigned w=0;w<NDIS_BIND_OPENS;w++) if(e->work[w].state!=NDIS_BW_FREE && e->work[w].adapter==adapter) return false;
    for(unsigned k=0;k<NDIS_BIND_PACKETS;k++) if(e->packet[k].live && e->packet[k].adapter==adapter) return false;
    return true;
}
/* Round 30: copy_mask bit n set: packets[n] is the miniport's again when
 * the indication returns (a serialized miniport without MiniportReturnPacket,
 * or a frame the host copied from a lookahead indication), so the protocols
 * get it as an NDIS_STATUS_RESOURCES indication. */
int ndis_bind_indicate_packets_ex(struct ndis_binding *e,unsigned adapter,const uint32_t *packets,unsigned count,uint64_t copy_mask)
{
    if(!e || !e->live || adapter>=NDIS_BIND_ADAPTERS || !e->adapter[adapter].running || !packets || !count || count>64) return 0;
    bool opened[NDIS_BIND_OPENS]={false};unsigned opens=0;
    for(unsigned o=0;o<NDIS_BIND_OPENS;o++) if(open_usable(e,o) && e->open[o].adapter==adapter) { opened[o]=true;opens++; }
    for(unsigned n=0;n<count;n++) {
        unsigned slot=NDIS_BIND_PACKETS;
        for(unsigned i=0;i<NDIS_BIND_PACKETS;i++) if(e->packet[i].live && e->packet[i].packet==packets[n]) return fail(e,"ndis-indicate-twice");
        for(unsigned i=0;i<NDIS_BIND_PACKETS;i++) if(!e->packet[i].live) { slot=i;break; }
        unsigned length=0;uint32_t status=0;
        if(!packet_frame(e,packets[n],0,&length,&status)) return e->live?fail(e,"ndis-indicate-packet"):0;
        if((copy_mask>>n)&1u) status=NDIS_BIND_RESOURCES;
        /* No room to hold it, or nobody to give it to: the miniport gets it
         * back at once (status RESOURCES descriptors always do). */
        if(slot==NDIS_BIND_PACKETS || !opens) { e->ops.returned(e->ops.context,adapter,packets[n]);continue; }
        struct ndis_bind_packet *k=&e->packet[slot];
        *k=(struct ndis_bind_packet){.live=true,.adapter=adapter,.packet=packets[n],.bytes=length,
            .header=e->adapter[adapter].medium==10u?0u:ETH_HEADER};
        /* A RESOURCES descriptor is the miniport's again when its
         * indication returns: the protocols see the copy only, through
         * ReceiveHandler, and NdisGetReceivedPacket gives them no packet. */
        if(status==NDIS_BIND_RESOURCES) { k->returned=true;e->ops.returned(e->ops.context,adapter,packets[n]); }
        for(unsigned o=0;o<NDIS_BIND_OPENS && e->live;o++) if(opened[o]) {
            struct ndis_bind_open *b=&e->open[o];const struct ndis_bind_protocol *q=&e->protocol[b->protocol];
            uint32_t receive_packet=q->chars_bytes>=76?q->chars.receive_packet:0;
            if(q->vxd && status!=NDIS_BIND_RESOURCES && !k->vxd_packet) {
                k->vxd_packet=packet_copy_abi(e,packets[n],false,status,0);
                if(!k->vxd_packet) { if(!e->live) return 0;continue; }
            }
            if(receive_packet && status!=NDIS_BIND_RESOURCES) {
                uint32_t a[2]={b->protocol_context,q->vxd?k->vxd_packet:packets[n]};
                if(start_call(e,NDIS_BC_RECEIVE_PACKET,NDIS_HOST_DPC,receive_packet,2,a,o,slot)) { k->calls++;b->calls++; }
                continue;
            }
            if(!q->chars.receive) continue;
            /* ReceiveHandler: the header and the whole rest as lookahead
             * (MiniIndicateReceivePacket), in one host copy that lives until
             * the handlers return; MacReceiveContext is the packet. */
            uint32_t header=e->adapter[adapter].medium==10u?0u:ETH_HEADER;
            if(length<header || (e->adapter[adapter].medium!=MEDIUM_802_3 && e->adapter[adapter].medium!=10u)) continue;
            if(!k->data) {
                unsigned copied=0;uint32_t again=0;
                k->data=e->ops.alloc(e->ops.context,length);
                if(!k->data) continue;                       /* the protocol misses it: dropped as on pool exhaustion */
                if(!packet_frame(e,packets[n],k->data,&copied,&again) || copied!=length) return e->live?fail(e,"ndis-indicate-packet"):0;
            }
            uint32_t a[7]={b->protocol_context,packets[n],k->data,header,k->data+header,length-header,length-header};
            if(start_call(e,NDIS_BC_RECEIVE,NDIS_HOST_DPC,q->chars.receive,7,a,o,slot)) { k->calls++;b->calls++; }
        }
        if(!e->live) return 0;
        packet_check(e,slot);
    }
    /* ReceiveComplete once per binding after the batch. */
    for(unsigned o=0;o<NDIS_BIND_OPENS && e->live;o++) if(opened[o]) {
        uint32_t fn=e->protocol[e->open[o].protocol].chars.receive_complete;uint32_t a[1]={e->open[o].protocol_context};
        if(fn && start_call(e,NDIS_BC_RECEIVE_COMPLETE,NDIS_HOST_DPC,fn,1,a,o,0)) e->open[o].calls++;
    }
    return e->live;
}
/* A MAC's indication is private to the MAC binding on which it arrived.
 * Retain a copy for ProtocolReceive and its synchronous TransferData calls.
 * A full MAC supplies no NDIS4 receive-packet descriptor. */
int ndis_bind_receive_frame(struct ndis_binding *e,uint32_t binding,uint32_t frame,uint32_t bytes,uint32_t header)
{
    int o=e && e->live?open_of(e,binding):-1;
    if(o<0 || !open_usable(e,(unsigned)o) || !bytes || bytes>UINT32_MAX-frame) return 0;
    struct ndis_bind_open *b=&e->open[o];
    const struct ndis_bind_protocol *q=&e->protocol[b->protocol];
    if(bytes<header || !q->chars.receive) return 0;
    unsigned slot=0;while(slot<NDIS_BIND_PACKETS && e->packet[slot].live) slot++;
    if(slot==NDIS_BIND_PACKETS) return 0;
    uint32_t data=e->ops.alloc(e->ops.context,bytes);if(!data) return 0;
    if(!copy_host(e,data,frame,bytes)) { release(e,&data);return 0; }
    struct ndis_bind_packet *k=&e->packet[slot];
    *k=(struct ndis_bind_packet){.live=true,.returned=true,.adapter=b->adapter,.packet=data,.data=data,.bytes=bytes,.header=header};
    uint32_t a[7]={b->protocol_context,data,data,header,data+header,bytes-header,bytes-header};
    if(start_call(e,NDIS_BC_RECEIVE,NDIS_HOST_DPC,q->chars.receive,7,a,(unsigned)o,slot)) { k->calls++;b->calls++; }
    packet_check(e,slot);return e->live;
}
int ndis_bind_receive_complete(struct ndis_binding *e,uint32_t binding)
{
    int o=e && e->live?open_of(e,binding):-1;if(o<0 || !open_usable(e,(unsigned)o)) return 0;
    struct ndis_bind_open *b=&e->open[o];uint32_t fn=e->protocol[b->protocol].chars.receive_complete,a[1]={b->protocol_context};
    if(fn && start_call(e,NDIS_BC_RECEIVE_COMPLETE,NDIS_HOST_DPC,fn,1,a,(unsigned)o,0)) b->calls++;
    return e->live;
}
uint32_t ndis_bind_return_packets(struct ndis_binding *e,uint32_t array,uint32_t count)
{
    uint32_t packets[64];
    if(!e || !e->live) return 0;
    if(!count || count>64 || !rd(e,array,packets,count*4)) return fail(e,"ndis-return-packets"),0;
    for(unsigned n=0;n<count;n++) {
        unsigned i=0;while(i<NDIS_BIND_PACKETS && !(e->packet[i].live &&
            (e->packet[i].packet==packets[n] || e->packet[i].vxd_packet==packets[n]))) i++;
        if(i==NDIS_BIND_PACKETS || !e->packet[i].references) return fail(e,"ndis-return-unheld"),0;
        e->packet[i].references--;packet_check(e,i);
    }
    return 0;
}
uint32_t ndis_bind_get_received_packet(struct ndis_binding *e,uint32_t binding,uint32_t context)
{
    if(!e || !e->live) return 0;
    int o=open_of(e,binding);
    if(o<0) return 0;
    for(unsigned i=0;i<NDIS_BIND_CALLS;i++) if(e->call[i].kind==NDIS_BC_RECEIVE && e->call[i].index==(unsigned)o &&
        e->packet[e->call[i].argument].live && !e->packet[e->call[i].argument].returned &&
        e->packet[e->call[i].argument].packet==context)
        return e->protocol[e->open[o].protocol].vxd?e->packet[e->call[i].argument].vxd_packet:context;
    return 0;
}
uint32_t ndis_bind_transfer(struct ndis_binding *e,const uint32_t a[6])
{
    /* BindingHandle, MacReceiveContext, ByteOffset, BytesToTransfer,
     * Packet, BytesTransferred. */
    if(!e || !e->live) return NDIS_BIND_FAILURE;
    int o=open_of(e,a[0]);
    if(o<0) return fail(e,"ndis-transfer-binding"),NDIS_BIND_FAILURE;
    if(!put(e,a[5],0)) return NDIS_BIND_FAILURE;
    unsigned i=0;while(i<NDIS_BIND_PACKETS && !(e->packet[i].live && e->packet[i].packet==a[1] && e->packet[i].data)) i++;
    if(i==NDIS_BIND_PACKETS) return NDIS_BIND_FAILURE;
    bool receiving=false;
    for(unsigned c=0;c<NDIS_BIND_CALLS;c++) if(e->call[c].kind==NDIS_BC_RECEIVE && e->call[c].index==(unsigned)o && e->call[c].argument==i) receiving=true;
    if(!receiving) return NDIS_BIND_FAILURE;
    /* ByteOffset counts from the end of the header (TransferData copies
     * what follows the lookahead's start). */
    struct ndis_bind_packet *k=&e->packet[i];
    if(k->header>k->bytes || a[2]>k->bytes-k->header) return NDIS_BIND_FAILURE;
    uint32_t from=k->header+a[2];
    uint32_t want=a[3]<k->bytes-from?a[3]:k->bytes-from,done=0;
    struct { uint32_t physical,total,head,tail; } p;
    if(!rd(e,a[4],&p,16)) return NDIS_BIND_FAILURE;
    uint32_t next=p.head;unsigned guard=0;
    while(next && done<want && guard++<32) {
        struct mdl32 b={0};
        if(e->protocol[e->open[o].protocol].vxd) {
            uint32_t raw[4];if(!rd(e,next,raw,16)) return NDIS_BIND_FAILURE;
            b.next=raw[0];b.mapped=raw[1];b.bytes=raw[3];
        } else if(!rd(e,next,&b,sizeof(b))) return NDIS_BIND_FAILURE;
        uint32_t n=want-done<b.bytes?want-done:b.bytes;
        if(n && !copy_host(e,b.mapped,k->data+from+done,n)) return NDIS_BIND_FAILURE;
        done+=n;next=b.next;
    }
    return put(e,a[5],done)?NDIS_BIND_SUCCESS:NDIS_BIND_FAILURE;
}
int ndis_bind_status(struct ndis_binding *e,unsigned adapter,uint32_t status,uint32_t buffer,uint32_t bytes,bool complete)
{
    if(!e || !e->live || adapter>=NDIS_BIND_ADAPTERS || bytes>1024) return 0;
    for(unsigned o=0;o<NDIS_BIND_OPENS && e->live;o++) if(e->open[o].state==NDIS_OPEN_OPEN && e->open[o].adapter==adapter) {
        const struct ndis_proto_chars32 *c=&e->protocol[e->open[o].protocol].chars;
        if(complete) {
            uint32_t a[1]={e->open[o].protocol_context};
            if(c->status_complete && start_call(e,NDIS_BC_STATUS_COMPLETE,NDIS_HOST_DPC,c->status_complete,1,a,o,0)) e->open[o].calls++;
            continue;
        }
        if(!c->status) continue;
        uint32_t copy=0;
        if(bytes) { copy=e->ops.alloc(e->ops.context,bytes);if(!copy) continue;if(!copy_host(e,copy,buffer,bytes)) return 0; }
        uint32_t a[4]={e->open[o].protocol_context,status,copy,bytes};
        if(start_call(e,NDIS_BC_STATUS,NDIS_HOST_DPC,c->status,4,a,o,copy)) e->open[o].calls++;
        else release(e,&copy);
    }
    return e->live;
}
int ndis_bind_status_binding(struct ndis_binding *e,uint32_t binding,uint32_t status,uint32_t buffer,uint32_t bytes,bool complete)
{
    int o=e && e->live?open_of(e,binding):-1;if(o<0 || !open_usable(e,(unsigned)o)) return 0;
    struct ndis_bind_open *b=&e->open[o];const struct ndis_proto_chars32 *c=&e->protocol[b->protocol].chars;
    if(complete) {
        uint32_t a[1]={b->protocol_context};
        if(c->status_complete && start_call(e,NDIS_BC_STATUS_COMPLETE,NDIS_HOST_DPC,c->status_complete,1,a,(unsigned)o,0)) b->calls++;
    } else if(c->status) {
        uint32_t copy=0;if(bytes) { copy=e->ops.alloc(e->ops.context,bytes);if(!copy) return 0;if(!copy_host(e,copy,buffer,bytes)) { release(e,&copy);return 0; } }
        uint32_t a[4]={b->protocol_context,status,copy,bytes};
        if(start_call(e,NDIS_BC_STATUS,NDIS_HOST_DPC,c->status,4,a,(unsigned)o,copy)) b->calls++;else release(e,&copy);
    }
    return e->live;
}
/* ---- intermediate drivers ---- */
uint32_t ndis_bind_im_register(struct ndis_binding *e,uint32_t wrapper,uint32_t chars,uint32_t bytes,uint32_t handle_out)
{
    if(!e || !e->live || !put(e,handle_out,0)) return NDIS_BIND_FAILURE;
    if(e->im.live) return NDIS_BIND_FAILURE;                   /* one layered miniport per driver */
    uint8_t head[2];
    if(!rd(e,chars,head,2)) return NDIS_BIND_FAILURE;
    /* NDIS_MINIPORT_CHARACTERISTICS 4.0 (72 bytes), 5.0 (96), 5.1 (124);
     * an intermediate driver is NDIS 4.0 or later. */
    unsigned need=head[0]==4 && !head[1]?72u:head[0]==5 && !head[1]?96u:head[0]==5 && head[1]==1?124u:0;
    if(!need) return NDIS_BIND_BAD_VERSION;
    if(bytes<need) return NDIS_BIND_BAD_CHARACTERISTICS;
    uint32_t c[31]={0};
    if(!rd(e,chars,c,need)) return NDIS_BIND_FAILURE;
    /* initialize (offset 28), halt (20), query (36), set (52), reset (44)
     * and a send path (48 or 64) are mandatory, as for NdisMRegisterMiniport. */
    if(!c[7] || !c[5] || !c[9] || !c[13] || !c[11] || (!c[12] && !c[16])) return NDIS_BIND_BAD_CHARACTERISTICS;
    for(unsigned w=2;w<need/4;w++) if(c[w] && !e->ops.executable(e->ops.context,c[w])) return NDIS_BIND_BAD_CHARACTERISTICS;
    uint32_t copy=e->ops.alloc(e->ops.context,need),handle=e->ops.alloc(e->ops.context,16);
    if(!copy || !handle) { release(e,&copy);release(e,&handle);return NDIS_BIND_RESOURCES; }
    uint32_t block[4]={IM_TAG,wrapper,head[0],head[1]};
    if(!wr(e,copy,c,need) || !wr(e,handle,block,16)) return NDIS_BIND_FAILURE;
    e->im.live=true;e->im.handle=handle;e->im.wrapper=wrapper;e->im.chars=copy;e->im.bytes=need;e->im.protocol=-1;e->im.owner=0;
    record(e,"im-registered");
    return put(e,handle_out,handle)?NDIS_BIND_SUCCESS:NDIS_BIND_FAILURE;
}
uint32_t ndis_bind_im_deregister(struct ndis_binding *e,uint32_t handle)
{
    if(!e || !e->live || !e->im.live || handle!=e->im.handle) return 0;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(e->instance[i].state>=NDIS_IM_STARTING && e->instance[i].state<=NDIS_IM_HALTING)
        return fail(e,"ndis-im-deregister-running"),0;
    if(e->im.protocol>=0) e->protocol[e->im.protocol].im_driver=-1;
    release(e,&e->im.chars);release(e,&e->im.handle);
    e->im.live=false;e->im.protocol=-1;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(e->instance[i].state==NDIS_IM_REQUESTED) e->instance[i].state=NDIS_IM_CONFIGURED;
    return 0;
}
uint32_t ndis_bind_im_associate(struct ndis_binding *e,uint32_t driver,uint32_t protocol)
{
    if(!e || !e->live) return 0;
    int p=protocol_of(e,protocol);
    if(!e->im.live || driver!=e->im.handle || p<0) return fail(e,"ndis-im-associate"),0;
    e->im.protocol=p;e->protocol[p].im_driver=0;
    record(e,"im-associated");return 0;
}
int ndis_bind_instance_add(struct ndis_binding *e,const char *name,uint32_t medium)
{
    if(!e || !e->live || !name || !name[0] || strlen(name)>=NDIS_BIND_NAME) return 0;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(e->instance[i].state!=NDIS_IM_FREE && same_name(e->instance[i].name,name)) return 0;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(e->instance[i].state==NDIS_IM_FREE) {
        e->instance[i]=(struct ndis_bind_instance){.state=NDIS_IM_CONFIGURED,.medium=medium,.adapter=-1};
        memcpy(e->instance[i].name,name,strlen(name)+1);return 1;
    }
    return 0;
}
static int instance_named(const struct ndis_binding *e,const char *name)
{
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(e->instance[i].state!=NDIS_IM_FREE && same_name(e->instance[i].name,name)) return (int)i;
    return -1;
}
/* MiniportInitialize runs when both the driver asked for the instance and
 * PnP started its device (Microsoft: "if NDIS receives an
 * IRP_MN_START_DEVICE ... If NDIS does not receive such an IRP, NDIS will
 * not call MiniportInitializeEx"). */
static void instance_try(struct ndis_binding *e,unsigned i)
{
    struct ndis_bind_instance *v=&e->instance[i];
    if(v->state!=NDIS_IM_REQUESTED || !v->started || !e->im.live) return;
    v->state=NDIS_IM_STARTING;
    if(!e->ops.instance_start(e->ops.context,i,e->im.chars,e->im.bytes,v->device_context)) {
        v->state=NDIS_IM_FAILED;record(e,"im-instance-start-refused");return;
    }
    record(e,"im-instance-initializing");
}
int ndis_bind_instance_started(struct ndis_binding *e,const char *name,bool started)
{
    if(!e || !e->live || !name) return 0;
    int i=instance_named(e,name);
    if(i<0) return 0;
    e->instance[i].started=started;
    if(started) instance_try(e,(unsigned)i);
    return e->live;
}
uint32_t ndis_bind_im_initialize(struct ndis_binding *e,uint32_t driver,uint32_t name,uint32_t device_context)
{
    if(!e || !e->live) return NDIS_BIND_FAILURE;
    if(!e->im.live || driver!=e->im.handle) return fail(e,"ndis-im-initialize-driver"),NDIS_BIND_FAILURE;
    char text[NDIS_BIND_NAME];
    if(!read_name(e,name,text,sizeof(text))) return e->live?NDIS_BIND_FAILURE:NDIS_BIND_FAILURE;
    int i=instance_named(e,text);
    /* An instance the configuration never created: no device will start
     * for it, as on Windows, where the request then simply never leads to
     * MiniportInitialize; it is kept so a Cancel finds it. */
    if(i<0) {
        if(!ndis_bind_instance_add(e,text,0)) return NDIS_BIND_RESOURCES;
        i=instance_named(e,text);
    }
    struct ndis_bind_instance *v=&e->instance[i];
    if(v->state!=NDIS_IM_CONFIGURED && v->state!=NDIS_IM_FAILED) return NDIS_BIND_NOT_ACCEPTED;
    v->state=NDIS_IM_REQUESTED;v->device_context=device_context;
    record(e,"im-instance-requested");
    instance_try(e,(unsigned)i);
    return NDIS_BIND_SUCCESS;
}
uint32_t ndis_bind_im_cancel(struct ndis_binding *e,uint32_t driver,uint32_t name)
{
    if(!e || !e->live) return NDIS_BIND_FAILURE;
    if(!e->im.live || driver!=e->im.handle) return fail(e,"ndis-im-cancel-driver"),NDIS_BIND_FAILURE;
    char text[NDIS_BIND_NAME];
    if(!read_name(e,name,text,sizeof(text))) return NDIS_BIND_FAILURE;
    int i=instance_named(e,text);
    if(i<0 || e->instance[i].state!=NDIS_IM_REQUESTED) return NDIS_BIND_FAILURE;  /* MiniportInitialize ran or runs */
    e->instance[i].state=NDIS_IM_CONFIGURED;e->instance[i].device_context=0;
    record(e,"im-instance-cancelled");return NDIS_BIND_SUCCESS;
}
static void halt_try(struct ndis_binding *e,unsigned i)
{
    struct ndis_bind_instance *v=&e->instance[i];
    if(v->state!=NDIS_IM_HALTING || v->halt_queued || v->adapter<0) return;
    for(unsigned o=0;o<NDIS_BIND_OPENS;o++) if(e->open[o].state!=NDIS_OPEN_FREE && e->open[o].adapter==(unsigned)v->adapter) return;
    v->halt_queued=true;
    if(!e->ops.instance_halt(e->ops.context,i)) fail(e,"ndis-im-halt-queue");
}
static int instance_of_block(const struct ndis_binding *e,uint32_t block)
{
    if(!block) return -1;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(e->instance[i].adapter>=0 && e->adapter[e->instance[i].adapter].block==block) return (int)i;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(e->instance[i].state>=NDIS_IM_STARTING && e->instance[i].state<=NDIS_IM_HALTING &&
        e->instance[i].block==block) return (int)i;
    return -1;
}
uint32_t ndis_bind_im_deinitialize(struct ndis_binding *e,uint32_t block)
{
    if(!e || !e->live) return NDIS_BIND_FAILURE;
    int i=instance_of_block(e,block);
    if(i<0 || e->instance[i].state!=NDIS_IM_RUNNING) return NDIS_BIND_FAILURE;
    struct ndis_bind_instance *v=&e->instance[i];
    /* Bindings above it go first (the host's netif detaches when the
     * adapter stops), then MiniportHalt. */
    if(!ndis_bind_adapter_running(e,(unsigned)v->adapter,false)) return NDIS_BIND_FAILURE;
    v->state=NDIS_IM_HALTING;v->halt_queued=false;
    record(e,"im-instance-halting");
    halt_try(e,(unsigned)i);
    return e->live?NDIS_BIND_SUCCESS:NDIS_BIND_FAILURE;
}
uint32_t ndis_bind_im_device_context(struct ndis_binding *e,uint32_t block)
{
    if(!e || !e->live) return 0;
    int i=instance_of_block(e,block);
    return i<0?0:e->instance[i].device_context;
}
uint32_t ndis_bind_im_binding_context(struct ndis_binding *e,uint32_t binding)
{
    /* The device context of the virtual miniport the binding opened
     * (NdisIMGetBindingContext); 0 for a physical adapter. */
    if(!e || !e->live) return 0;
    int o=open_of(e,binding);
    if(o<0) return 0;
    int i=e->adapter[e->open[o].adapter].instance;
    return i<0?0:e->instance[i].device_context;
}
uint32_t ndis_bind_im_notify_pnp(struct ndis_binding *e,uint32_t block,uint32_t event)
{
    /* The event goes to the protocols bound above the virtual miniport. In
     * a CiukiOS host the binding above it is the native netif, which takes
     * NetEventSetPower/QueryPower/Reconfigure/BindList/BindsComplete/
     * PnPCapabilities and does not veto. */
    if(!e || !e->live) return NDIS_BIND_FAILURE;
    int i=instance_of_block(e,block);uint32_t code;
    if(i<0 || e->instance[i].state!=NDIS_IM_RUNNING) return NDIS_BIND_FAILURE;
    if(!rd(e,event,&code,4)) return NDIS_BIND_FAILURE;
    return code<=NDIS_NET_EVENT_PNP_CAPABILITIES?NDIS_BIND_SUCCESS:NDIS_BIND_NOT_SUPPORTED;
}
int ndis_bind_instance_initialized(struct ndis_binding *e,unsigned i,uint32_t block,uint32_t status)
{
    if(!e || !e->live || i>=NDIS_BIND_INSTANCES || e->instance[i].state!=NDIS_IM_STARTING) return 0;
    struct ndis_bind_instance *v=&e->instance[i];
    if(status!=NDIS_BIND_SUCCESS) { v->state=NDIS_IM_FAILED;record(e,"im-instance-failed");return 1; }
    unsigned slot=NDIS_BIND_ADAPTERS;
    for(unsigned a=0;a<NDIS_BIND_ADAPTERS;a++) if(!e->adapter[a].live) { slot=a;break; }
    if(slot==NDIS_BIND_ADAPTERS || !ndis_bind_adapter_add(e,slot,v->name,v->medium,block,0)) return fail(e,"ndis-im-adapter");
    e->adapter[slot].virtual_adapter=true;e->adapter[slot].instance=(int)i;v->adapter=(int)slot;v->state=NDIS_IM_RUNNING;
    record(e,"im-instance-running");
    return ndis_bind_adapter_running(e,slot,true);
}
int ndis_bind_instance_block(struct ndis_binding *e,unsigned i,uint32_t block)
{
    if(!e || !e->live || i>=NDIS_BIND_INSTANCES || e->instance[i].state!=NDIS_IM_STARTING || !block) return 0;
    e->instance[i].block=block;return 1;
}
int ndis_bind_instance_halted(struct ndis_binding *e,unsigned i)
{
    if(!e || !e->live || i>=NDIS_BIND_INSTANCES || e->instance[i].state!=NDIS_IM_HALTING || !e->instance[i].halt_queued) return 0;
    struct ndis_bind_instance *v=&e->instance[i];
    if(v->adapter>=0) {
        struct ndis_bind_adapter *d=&e->adapter[v->adapter];
        for(unsigned o=0;o<NDIS_BIND_OPENS;o++) if(e->open[o].state!=NDIS_OPEN_FREE && e->open[o].adapter==(unsigned)v->adapter)
            return fail(e,"ndis-im-halt-open");
        release(e,&d->name_string);*d=(struct ndis_bind_adapter){.instance=-1};
    }
    v->adapter=-1;v->state=NDIS_IM_CONFIGURED;v->device_context=0;v->halt_queued=false;v->block=0;
    record(e,"im-instance-halted");return 1;
}
/* ---- polling ---- */
static void call_done(struct ndis_binding *e,struct ndis_bind_call *c,uint32_t value)
{
    enum ndis_bind_call_kind kind=c->kind;unsigned index=c->index;uint32_t argument=c->argument;
    *c=(struct ndis_bind_call){0};
    switch(kind) {
    case NDIS_BC_BIND:case NDIS_BC_UNBIND: {
        struct ndis_bind_work *w=&e->work[index];uint32_t status;
        if(!rd(e,w->status,&status,4)) return;
        if(status==NDIS_BIND_PENDING) {
            if(w->early) { work_finish(e,index,w->early_status);return; }
            w->state=NDIS_BW_PENDED;w->due=now(e)+NDIS_BIND_PENDING_US;return;
        }
        if(w->early) { fail(e,kind==NDIS_BC_BIND?"ndis-complete-bind-unpended":"ndis-complete-unbind-unpended");return; }
        work_finish(e,index,status);return;
    }
    case NDIS_BC_PNP: {
        struct ndis_bind_pnp *v=&e->pnp[index];v->returned=true;
        if(value==NDIS_BIND_PENDING) { if(v->completed) pnp_finish(e,index);return; }
        if(v->completed) { fail(e,"ndis-pnp-complete-unpended");return; }
        v->status=value;pnp_finish(e,index);return;
    }
    case NDIS_BC_OPEN_COMPLETE:case NDIS_BC_CLOSE_COMPLETE:
        e->open[index].calls--;
        if(e->open[index].state==NDIS_OPEN_CLOSED) free_open(e,index);
        else close_check(e,index);
        return;   /* CLOSED with this call its last */
    case NDIS_BC_RECEIVE_PACKET: {
        struct ndis_bind_packet *k=&e->packet[argument];
        /* ProtocolReceivePacket's INT: how many times it will call
         * NdisReturnPackets for the packet (MiniIndicateReceivePacket). */
        if((int32_t)value<0 || value>NDIS_BIND_OPENS) { fail(e,"ndis-receive-packet-count");return; }
        k->references+=value;k->calls--;e->open[index].calls--;
        packet_check(e,argument);close_check(e,index);return;
    }
    case NDIS_BC_RECEIVE:
        e->packet[argument].calls--;e->open[index].calls--;packet_check(e,argument);close_check(e,index);return;
    case NDIS_BC_STATUS:release(e,&argument);e->open[index].calls--;close_check(e,index);return;
    case NDIS_BC_REQUEST_COMPLETE:case NDIS_BC_SEND_COMPLETE:case NDIS_BC_RECEIVE_COMPLETE:
    case NDIS_BC_STATUS_COMPLETE:case NDIS_BC_RESET_COMPLETE:
        e->open[index].calls--;close_check(e,index);return;
    case NDIS_BC_NONE:return;
    }
}
int ndis_bind_poll(struct ndis_binding *e)
{
    if(!e) return -EIO;
    if(!e->live) return -EIO;
    uint64_t t=now(e);bool busy=false;
    for(unsigned i=0;i<NDIS_BIND_CALLS && e->live;i++) {
        struct ndis_bind_call *c=&e->call[i];uint32_t value;
        if(c->kind==NDIS_BC_NONE) continue;
        if(e->ops.result(e->ops.context,c->token,&value)) { call_done(e,c,value);continue; }
        if(t>=c->due) { fail(e,"ndis-bind-handler-hang");break; }
        busy=true;
    }
    /* One bind or unbind per protocol at a time, in queue order. */
    for(unsigned p=0;p<NDIS_BIND_PROTOCOLS && e->live;p++) {
        bool running=false;
        for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state>=NDIS_BW_CALLED && e->work[i].protocol==p) {
            running=true;
            if(e->work[i].state==NDIS_BW_PENDED && t>=e->work[i].due) { fail(e,"ndis-bind-pended-hang");break; }
            if(e->work[i].state==NDIS_BW_PENDED && e->work[i].close_wait && work_open(e,&e->work[i])<0) {
                work_finish(e,i,NDIS_BIND_SUCCESS);running=false;
            }
        }
        if(running || !e->live) { busy=true;continue; }
        for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state==NDIS_BW_QUEUED && e->work[i].protocol==p) {
            work_start(e,i);busy=true;break;
        }
    }
    for(unsigned i=0;i<NDIS_BIND_OPENS && e->live;i++) close_check(e,i);
    for(unsigned i=0;i<NDIS_BIND_INSTANCES && e->live;i++) {
        halt_try(e,i);
        if(e->instance[i].state==NDIS_IM_STARTING || e->instance[i].state==NDIS_IM_HALTING) busy=true;
    }
    if(!e->live) return -EIO;
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state!=NDIS_BW_FREE) busy=true;
    return busy?-EAGAIN:0;
}
bool ndis_bind_idle(const struct ndis_binding *e)
{
    if(!e) return true;
    for(unsigned i=0;i<NDIS_BIND_CALLS;i++) if(e->call[i].kind!=NDIS_BC_NONE) return false;
    for(unsigned i=0;i<NDIS_BIND_CALLS;i++) if(e->pnp[i].live) return false;
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state!=NDIS_BW_FREE) return false;
    for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->open[i].state==NDIS_OPEN_OPENING || e->open[i].state==NDIS_OPEN_CLOSING) return false;
    for(unsigned i=0;i<NDIS_BIND_REQUESTS;i++) if(e->request[i].live) return false;
    for(unsigned i=0;i<NDIS_BIND_PACKETS;i++) if(e->packet[i].live || e->sent[i].live) return false;
    return true;
}
/* ---- fx-ndis round 32: one driver's protocols leave (binding.h) ---- */
int ndis_bind_protocol_owner(struct ndis_binding *e,uint32_t handle,unsigned owner)
{
    if(!e || owner>NDIS_BIND_PROTOCOLS) return 0;
    int p=protocol_of(e,handle);
    if(p<0) return 0;
    e->protocol[p].owner=(uint8_t)owner;return 1;
}
int ndis_bind_im_owner(struct ndis_binding *e,uint32_t handle,unsigned owner)
{
    if(!e || owner>NDIS_BIND_PROTOCOLS || !e->im.live || !handle || handle!=e->im.handle) return 0;
    e->im.owner=(uint8_t)owner;return 1;
}
static bool owned_protocol(const struct ndis_binding *e,unsigned p,unsigned owner)
{ return e->protocol[p].live && e->protocol[p].owner==owner; }
static bool owned_im(const struct ndis_binding *e,unsigned owner) { return e->im.live && e->im.owner==owner; }
int ndis_bind_owner_release(struct ndis_binding *e,unsigned owner)
{
    if(!e || !e->live || owner>NDIS_BIND_PROTOCOLS) return 0;
    for(unsigned p=0;p<NDIS_BIND_PROTOCOLS;p++) {
        if(!owned_protocol(e,p,owner)) continue;
        e->protocol[p].unloading=true;
        /* Queued binds never start; every open gets its unbind (once). */
        for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->work[i].state==NDIS_BW_QUEUED && !e->work[i].unbind && e->work[i].protocol==p)
            work_release(e,&e->work[i]);
        for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if(e->open[i].state==NDIS_OPEN_OPEN && e->open[i].protocol==p && !e->open[i].unbinding) {
            bool queued=false;
            for(unsigned k=0;k<NDIS_BIND_OPENS;k++) if(e->work[k].state!=NDIS_BW_FREE && e->work[k].unbind && e->work[k].open==i) queued=true;
            if(!queued && !queue_work(e,p,e->open[i].adapter,true,i)) return 0;
        }
    }
    /* Its virtual miniports go as NdisIMDeInitializeDeviceInstance takes
     * them down (the virtual adapter's devnode is removed with the driver). */
    if(owned_im(e,owner)) for(unsigned i=0;i<NDIS_BIND_INSTANCES && e->live;i++) {
        struct ndis_bind_instance *v=&e->instance[i];
        if(v->state!=NDIS_IM_RUNNING || v->adapter<0) continue;
        if(!ndis_bind_adapter_running(e,(unsigned)v->adapter,false)) return 0;
        v->state=NDIS_IM_HALTING;v->halt_queued=false;record(e,"im-instance-halting");
        halt_try(e,i);
    }
    record(e,"protocol-driver-releasing");
    return e->live;
}
bool ndis_bind_owner_quiet(const struct ndis_binding *e,unsigned owner)
{
    if(!e || owner>NDIS_BIND_PROTOCOLS) return false;
    for(unsigned p=0;p<NDIS_BIND_PROTOCOLS;p++) {
        if(!owned_protocol(e,p,owner)) continue;
        for(unsigned i=0;i<NDIS_BIND_OPENS;i++) if((e->open[i].state!=NDIS_OPEN_FREE && e->open[i].protocol==p) ||
            (e->work[i].state!=NDIS_BW_FREE && e->work[i].protocol==p)) return false;
        for(unsigned i=0;i<NDIS_BIND_CALLS;i++) if(e->pnp[i].live && e->pnp[i].protocol==p) return false;
    }
    if(owned_im(e,owner)) for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++)
        if(e->instance[i].state>=NDIS_IM_STARTING && e->instance[i].state<=NDIS_IM_HALTING) return false;
    return true;
}
unsigned ndis_bind_owner_unloads(const struct ndis_binding *e,unsigned owner,uint32_t out[NDIS_BIND_PROTOCOLS])
{
    unsigned n=0;
    if(!e || !out || owner>NDIS_BIND_PROTOCOLS) return 0;
    for(unsigned p=0;p<NDIS_BIND_PROTOCOLS;p++)
        if(owned_protocol(e,p,owner) && !e->protocol[p].deregistered && e->protocol[p].chars_bytes>=76u && e->protocol[p].chars.unload)
            out[n++]=e->protocol[p].chars.unload;
    return n;
}
unsigned ndis_bind_owner_drop(struct ndis_binding *e,unsigned owner)
{
    unsigned n=0;
    if(!e || owner>NDIS_BIND_PROTOCOLS) return 0;
    for(unsigned p=0;p<NDIS_BIND_PROTOCOLS;p++) {
        if(!owned_protocol(e,p,owner)) continue;
        /* NdisDeregisterProtocol's effect for a driver that left without
         * it: the bindings are gone already (quiet), the block is freed;
         * the service's linkage stays for its next load. */
        struct ndis_bind_protocol *q=&e->protocol[p];
        if(e->im.live && e->im.protocol==(int)p) e->im.protocol=-1;
        release(e,&q->handle);
        char name[NDIS_BIND_NAME];memcpy(name,q->name,sizeof(name));
        char list[NDIS_BIND_ADAPTERS][NDIS_BIND_NAME];unsigned count=q->bind_count;memcpy(list,q->bind_list,sizeof(list));
        *q=(struct ndis_bind_protocol){.im_driver=-1};
        memcpy(q->name,name,sizeof(name));memcpy(q->bind_list,list,sizeof(list));q->bind_count=count;
        n++;record(e,"protocol-dropped-at-unload");
    }
    if(owned_im(e,owner)) {
        if(e->im.protocol>=0) e->protocol[e->im.protocol].im_driver=-1;
        release(e,&e->im.chars);release(e,&e->im.handle);
        e->im.live=false;e->im.protocol=-1;e->im.owner=0;
        for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(e->instance[i].state==NDIS_IM_REQUESTED || e->instance[i].state==NDIS_IM_FAILED) {
            e->instance[i].state=NDIS_IM_CONFIGURED;e->instance[i].device_context=0;
        }
        n++;record(e,"im-dropped-at-unload");
    }
    return n;
}
