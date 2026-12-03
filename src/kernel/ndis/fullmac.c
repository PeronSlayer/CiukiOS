/* SPDX-License-Identifier: GPL-2.0-only */
#include "fullmac.h"
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif

struct ndis_fm_mac {
    struct ndis_fm_mac *next;
    uint32_t handle,context;
    struct ndis_mac_chars32 chars;
    bool live,closing;
};
struct ndis_fm_adapter {
    struct ndis_fm_adapter *next;
    struct ndis_fm_mac *mac;
    uint32_t handle,context,config,name,information,output;
    bool live,closing,resetting,registering;
};
enum binding_state { FM_OPENING,FM_OPEN,FM_CLOSING,FM_CLOSED };
struct ndis_fm_binding {
    struct ndis_fm_binding *next;
    struct ndis_fm_adapter *adapter;
    uint32_t handle,context;
    enum binding_state state;
    bool receiving,receive_batch,status_batch;
    uint32_t receive_context;
};
struct ndis_fm_job {
    struct ndis_fm_job *next;
    struct ndis_fm_mac *mac;
    struct ndis_fm_adapter *adapter;
    struct ndis_fm_binding *binding;
    enum ndis_fm_operation operation;
    uint32_t cookie,function,token,args[9],scratch,scratch_bytes,object,limit;
    unsigned argc;
    uint32_t status,extra,done;
    bool returned,completed;
};
struct service { uint16_t number;uint8_t argc;const char *name; };
static const struct service services[] = {
    {0x31,4,"CiukiVxdNdisInitializeWrapper"},{0x32,2,"CiukiVxdNdisTerminateWrapper"},
    {0x33,6,"CiukiVxdNdisRegisterMac"},{0x34,2,"CiukiVxdNdisDeregisterMac"},
    {0x35,6,"CiukiVxdNdisRegisterAdapter"},{0x36,1,"CiukiVxdNdisDeregisterAdapter"},
    {0x37,3,"CiukiVxdNdisCompleteOpenAdapter"},{0x38,2,"CiukiVxdNdisCompleteCloseAdapter"},
    {0x39,3,"CiukiVxdNdisCompleteSend"},{0x3a,4,"CiukiVxdNdisCompleteTransferData"},
    {0x3b,2,"CiukiVxdNdisCompleteReset"},{0x3c,3,"CiukiVxdNdisCompleteRequest"},
    {0x3d,8,"CiukiVxdNdisIndicateReceive"},{0x3e,1,"CiukiVxdNdisIndicateReceiveComplete"},
    {0x3f,4,"CiukiVxdNdisIndicateStatus"},{0x40,1,"CiukiVxdNdisIndicateStatusComplete"},
    {0x41,3,"CiukiVxdNdisCompleteQueryStatistics"}
};
static const struct service *service_of(uint16_t n)
{
    for(unsigned i=0;i<sizeof(services)/sizeof(services[0]);i++) if(services[i].number==n) return &services[i];
    return 0;
}
bool ndis_fullmac_service_supported(uint16_t n) { return service_of(n)!=0; }
const char *ndis_fullmac_service_export(uint16_t n) { const struct service *s=service_of(n);return s?s->name:0; }
unsigned ndis_fullmac_service_args(uint16_t n) { const struct service *s=service_of(n);return s?s->argc:0; }
uint32_t ndis_fullmac_platform_service(struct ndis_fullmac *f,uint16_t n,const uint32_t *a,unsigned count)
{ return f && f->live && f->ops.service?f->ops.service(f->ops.context,n,a,count):NDIS_FM_NOT_SUPPORTED; }
static uint16_t rd16(const uint8_t *p) { return p[0]|(uint16_t)p[1]<<8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p)|(uint32_t)rd16(p+2)<<16; }
static uint32_t fault(struct ndis_fullmac *f,const char *why)
{
    if(f && f->live) { f->live=false;f->ops.fault(f->ops.context,why); }
    return NDIS_FM_FAILURE;
}
static int rd(struct ndis_fullmac *f,uint32_t at,void *out,uint32_t bytes)
{
    if(!at || bytes>UINT32_MAX-at || !f->ops.read(f->ops.context,at,out,bytes)) {
        (void)fault(f,"ndis-fullmac-read");return 0;
    }
    return 1;
}
static int wr(struct ndis_fullmac *f,uint32_t at,const void *in,uint32_t bytes)
{
    if(!at || bytes>UINT32_MAX-at || !f->ops.write(f->ops.context,at,in,bytes)) {
        (void)fault(f,"ndis-fullmac-write");return 0;
    }
    return 1;
}
static int put(struct ndis_fullmac *f,uint32_t at,uint32_t v) { return wr(f,at,&v,4); }
static int readable(struct ndis_fullmac *f,uint32_t at,uint32_t bytes)
{
    uint8_t b[64];
    if(!bytes) return 1;
    if(!at || bytes>UINT32_MAX-at) { (void)fault(f,"ndis-fullmac-range");return 0; }
    while(bytes) { uint32_t n=bytes>sizeof(b)?sizeof(b):bytes;if(!rd(f,at,b,n)) return 0;at+=n;bytes-=n; }
    return 1;
}
static void *take(struct ndis_fullmac *f,uint32_t bytes)
{
    void *p=f->ops.store(f->ops.context,0,0,bytes);
    if(p) memset(p,0,bytes);
    return p;
}
static void give(struct ndis_fullmac *f,void *p,uint32_t bytes)
{ if(p) (void)f->ops.store(f->ops.context,p,bytes,0); }
static struct ndis_fm_mac *mac_of(const struct ndis_fullmac *f,uint32_t h)
{ for(struct ndis_fm_mac *m=f->macs;m;m=m->next) if(m->handle==h && m->live) return m;return 0; }
static struct ndis_fm_adapter *adapter_of(const struct ndis_fullmac *f,uint32_t h)
{ for(struct ndis_fm_adapter *a=f->adapters;a;a=a->next) if(a->handle==h && a->live) return a;return 0; }
static struct ndis_fm_binding *binding_of(const struct ndis_fullmac *f,uint32_t h)
{ for(struct ndis_fm_binding *b=f->bindings;b;b=b->next) if(b->handle==h && b->state!=FM_CLOSED) return b;return 0; }
static bool adapter_busy(const struct ndis_fullmac *f,const struct ndis_fm_adapter *a)
{
    for(struct ndis_fm_binding *b=f->bindings;b;b=b->next) if(b->adapter==a && b->state!=FM_CLOSED) return true;
    for(struct ndis_fm_job *j=f->jobs;j;j=j->next) if(j->adapter==a && j->operation!=NDIS_FM_REMOVE) return true;
    return false;
}
static bool mac_busy(const struct ndis_fullmac *f,const struct ndis_fm_mac *m)
{
    for(struct ndis_fm_adapter *a=f->adapters;a;a=a->next) if(a->mac==m && (a->live || a->registering)) return true;
    for(struct ndis_fm_job *j=f->jobs;j;j=j->next) if(j->mac==m && j->operation!=NDIS_FM_UNLOAD) return true;
    return false;
}
int ndis_fullmac_init(struct ndis_fullmac *f,const struct ndis_fullmac_ops *ops,uint32_t generation)
{
    if(!f || !ops || !generation || !ops->read || !ops->write || !ops->alloc || !ops->free || !ops->store ||
       !ops->executable || !ops->enqueue || !ops->result || !ops->fault || !ops->complete) return 0;
    *f=(struct ndis_fullmac){.ops=*ops,.generation=generation,.live=true};return 1;
}
void ndis_fullmac_stop(struct ndis_fullmac *f)
{
    if(!f || !f->generation) return;
    f->live=false;
    while(f->jobs) { struct ndis_fm_job *j=f->jobs;f->jobs=j->next;if(j->scratch) (void)f->ops.free(f->ops.context,j->scratch);give(f,j,sizeof(*j)); }
    while(f->bindings) { struct ndis_fm_binding *b=f->bindings;f->bindings=b->next;(void)f->ops.free(f->ops.context,b->handle);give(f,b,sizeof(*b)); }
    while(f->adapters) { struct ndis_fm_adapter *a=f->adapters;f->adapters=a->next;
        if((a->live || a->registering) && f->ops.resources) (void)f->ops.resources(f->ops.context,a->handle,a->context,a->information,false);
        (void)f->ops.free(f->ops.context,a->handle);give(f,a,sizeof(*a)); }
    while(f->macs) { struct ndis_fm_mac *m=f->macs;f->macs=m->next;(void)f->ops.free(f->ops.context,m->handle);give(f,m,sizeof(*m)); }
    if(f->wrapper) (void)f->ops.free(f->ops.context,f->wrapper);
    f->wrapper=0;f->wrapper_open=false;f->generation=0;
}
static struct ndis_fm_job *job(struct ndis_fullmac *f,enum ndis_fm_operation op,struct ndis_fm_mac *m,
                               struct ndis_fm_adapter *a,struct ndis_fm_binding *b,uint32_t cookie,uint32_t fn)
{
    if(!fn || !f->ops.executable(f->ops.context,fn)) return 0;
    struct ndis_fm_job *j=take(f,sizeof(*j));if(!j) return 0;
    j->operation=op;j->mac=m;j->adapter=a;j->binding=b;j->cookie=cookie;j->function=fn;
    struct ndis_fm_job **tail=&f->jobs;while(*tail) tail=&(*tail)->next;*tail=j;return j;
}
static void drop_job(struct ndis_fullmac *f,struct ndis_fm_job *j)
{
    struct ndis_fm_job **p=&f->jobs;while(*p && *p!=j) p=&(*p)->next;
    if(*p) *p=j->next;
    if(j->scratch && !f->ops.free(f->ops.context,j->scratch)) (void)fault(f,"ndis-fullmac-scratch-release");
    give(f,j,sizeof(*j));
}
static bool object_busy(struct ndis_fullmac *f,struct ndis_fm_binding *b,enum ndis_fm_operation op,uint32_t object)
{
    for(struct ndis_fm_job *j=f->jobs;j;j=j->next)
        if(j->binding==b && j->operation==op && (op==NDIS_FM_RESET || j->object==object)) return true;
    return false;
}
static uint32_t ready(struct ndis_fullmac *f,struct ndis_fm_binding *b)
{
    if(!f || !f->live || !b || !b->adapter->live) return NDIS_FM_ADAPTER_NOT_FOUND;
    if(b->state!=FM_OPEN || b->adapter->closing || b->adapter->mac->closing) return NDIS_FM_CLOSING;
    return b->adapter->resetting?NDIS_FM_RESET_IN_PROGRESS:NDIS_FM_SUCCESS;
}
uint32_t ndis_fullmac_add(struct ndis_fullmac *f,uint32_t h,uint32_t config,uint32_t name,uint32_t cookie)
{
    if(!f || !f->live) return NDIS_FM_FAILURE;
    struct ndis_fm_mac *m=mac_of(f,h);if(!m || m->closing) return NDIS_FM_CLOSING;
    if(!m->chars.add) return NDIS_FM_NOT_SUPPORTED;
    for(struct ndis_fm_adapter *a=f->adapters;a;a=a->next)
        if(a->live && a->mac==m && a->config==config) return NDIS_FM_NOT_ACCEPTED;
    struct ndis_fm_job *j=job(f,NDIS_FM_ADD,m,0,0,cookie,m->chars.add);if(!j) return NDIS_FM_RESOURCES;
    j->args[0]=m->context;j->args[1]=config;j->args[2]=name;j->argc=3;return NDIS_FM_PENDING;
}
uint32_t ndis_fullmac_remove(struct ndis_fullmac *f,uint32_t h,uint32_t cookie)
{
    if(!f || !f->live) return NDIS_FM_FAILURE;
    struct ndis_fm_adapter *a=adapter_of(f,h);if(!a) return NDIS_FM_ADAPTER_NOT_FOUND;
    if(a->closing || adapter_busy(f,a)) return NDIS_FM_CLOSING;
    if(!a->mac->chars.remove) return NDIS_FM_NOT_SUPPORTED;
    struct ndis_fm_job *j=job(f,NDIS_FM_REMOVE,a->mac,a,0,cookie,a->mac->chars.remove);if(!j) return NDIS_FM_RESOURCES;
    a->closing=true;j->args[0]=a->context;j->argc=1;return NDIS_FM_PENDING;
}
uint32_t ndis_fullmac_unload(struct ndis_fullmac *f,uint32_t h,uint32_t cookie)
{
    if(!f || !f->live) return NDIS_FM_FAILURE;
    struct ndis_fm_mac *m=mac_of(f,h);if(!m) return NDIS_FM_ADAPTER_NOT_FOUND;
    if(m->closing || mac_busy(f,m)) return NDIS_FM_CLOSING;
    if(!m->chars.unload) return NDIS_FM_NOT_SUPPORTED;
    struct ndis_fm_job *j=job(f,NDIS_FM_UNLOAD,m,0,0,cookie,m->chars.unload);if(!j) return NDIS_FM_RESOURCES;
    m->closing=true;j->args[0]=m->context;j->argc=1;return NDIS_FM_PENDING;
}
uint32_t ndis_fullmac_open(struct ndis_fullmac *f,uint32_t h,const uint32_t *media,unsigned count,
                          uint32_t options,uint32_t addressing,uint32_t cookie,uint32_t *out)
{
    if(out) *out=0;
    if(!f || !f->live || !out || !media || !count || count>(UINT32_MAX-12u)/4u) return NDIS_FM_FAILURE;
    struct ndis_fm_adapter *a=adapter_of(f,h);if(!a) return NDIS_FM_ADAPTER_NOT_FOUND;
    if(a->closing || a->mac->closing) return NDIS_FM_CLOSING;
    struct ndis_fm_binding *b=take(f,sizeof(*b));if(!b) return NDIS_FM_RESOURCES;
    b->handle=f->ops.alloc(f->ops.context,16);
    if(!b->handle) { give(f,b,sizeof(*b));return NDIS_FM_RESOURCES; }
    b->adapter=a;b->state=FM_OPENING;
    struct ndis_fm_job *j=job(f,NDIS_FM_OPEN,a->mac,a,b,cookie,a->mac->chars.open);
    if(!j) { (void)f->ops.free(f->ops.context,b->handle);give(f,b,sizeof(*b));return NDIS_FM_RESOURCES; }
    j->scratch_bytes=12u+count*4u;j->scratch=f->ops.alloc(f->ops.context,j->scratch_bytes);
    if(!j->scratch) { drop_job(f,j);(void)f->ops.free(f->ops.context,b->handle);give(f,b,sizeof(*b));return NDIS_FM_RESOURCES; }
    struct ndis_fm_binding **tail=&f->bindings;while(*tail) tail=&(*tail)->next;*tail=b;
    uint32_t outputs[3]={NDIS_FM_FAILURE,0,UINT32_MAX};
    if(!wr(f,j->scratch,outputs,sizeof(outputs)) || !wr(f,j->scratch+12u,media,count*4u)) return NDIS_FM_FAILURE;
    j->args[0]=j->scratch;j->args[1]=j->scratch+4u;j->args[2]=j->scratch+8u;j->args[3]=j->scratch+12u;
    j->args[4]=count;j->args[5]=b->handle;j->args[6]=a->context;j->args[7]=options;j->args[8]=addressing;
    j->argc=9;j->limit=count;*out=b->handle;return NDIS_FM_PENDING;
}
uint32_t ndis_fullmac_close(struct ndis_fullmac *f,uint32_t h,uint32_t cookie)
{
    if(!f || !f->live) return NDIS_FM_FAILURE;
    struct ndis_fm_binding *b=binding_of(f,h);
    if(!b || b->state!=FM_OPEN) return NDIS_FM_CLOSING;
    struct ndis_fm_job *j=job(f,NDIS_FM_CLOSE,b->adapter->mac,b->adapter,b,cookie,b->adapter->mac->chars.close);
    if(!j) return NDIS_FM_RESOURCES;
    b->state=FM_CLOSING;j->args[0]=b->context;j->argc=1;return NDIS_FM_PENDING;
}
static uint32_t simple(struct ndis_fullmac *f,uint32_t h,enum ndis_fm_operation op,uint32_t object,uint32_t cookie)
{
    if(!f || !f->live) return NDIS_FM_FAILURE;
    struct ndis_fm_binding *b=binding_of(f,h);uint32_t s=ready(f,b);if(s) return s;
    if(op!=NDIS_FM_RESET && !object) return NDIS_FM_FAILURE;
    if(object_busy(f,b,op,object)) return NDIS_FM_NOT_ACCEPTED;
    struct ndis_fm_mac *m=b->adapter->mac;
    uint32_t fn=op==NDIS_FM_SEND?m->chars.send:op==NDIS_FM_REQUEST?m->chars.request:m->chars.reset;
    if(!fn) return NDIS_FM_NOT_SUPPORTED;
    struct ndis_fm_job *j=job(f,op,m,b->adapter,b,cookie,fn);if(!j) return NDIS_FM_RESOURCES;
    j->object=object;j->args[0]=b->context;j->args[1]=object;j->argc=op==NDIS_FM_RESET?1:2;
    if(op==NDIS_FM_RESET) b->adapter->resetting=true;
    return NDIS_FM_PENDING;
}
uint32_t ndis_fullmac_send(struct ndis_fullmac *f,uint32_t b,uint32_t p,uint32_t cookie)
{ return simple(f,b,NDIS_FM_SEND,p,cookie); }
uint32_t ndis_fullmac_request(struct ndis_fullmac *f,uint32_t b,uint32_t r,uint32_t cookie)
{ return simple(f,b,NDIS_FM_REQUEST,r,cookie); }
uint32_t ndis_fullmac_reset(struct ndis_fullmac *f,uint32_t b,uint32_t cookie)
{ return simple(f,b,NDIS_FM_RESET,0,cookie); }
uint32_t ndis_fullmac_transfer(struct ndis_fullmac *f,uint32_t h,uint32_t context,uint32_t offset,uint32_t bytes,uint32_t packet,uint32_t cookie)
{
    if(!f || !f->live) return NDIS_FM_FAILURE;
    struct ndis_fm_binding *b=binding_of(f,h);uint32_t s=ready(f,b);if(s) return s;
    if(!packet || !b->receiving || b->receive_context!=context || bytes>UINT32_MAX-offset) return NDIS_FM_NOT_ACCEPTED;
    if(!b->adapter->mac->chars.transfer) return NDIS_FM_NOT_SUPPORTED;
    if(object_busy(f,b,NDIS_FM_TRANSFER,packet)) return NDIS_FM_NOT_ACCEPTED;
    struct ndis_fm_job *j=job(f,NDIS_FM_TRANSFER,b->adapter->mac,b->adapter,b,cookie,b->adapter->mac->chars.transfer);
    if(!j) return NDIS_FM_RESOURCES;
    j->scratch_bytes=4;j->scratch=f->ops.alloc(f->ops.context,4);if(!j->scratch) { drop_job(f,j);return NDIS_FM_RESOURCES; }
    j->object=packet;j->limit=bytes;j->args[0]=b->context;j->args[1]=context;j->args[2]=offset;j->args[3]=bytes;
    j->args[4]=packet;j->args[5]=j->scratch;j->argc=6;
    /* MacReceiveContext is valid on the receive indication stack. Reserve
     * the nested call now; queue exhaustion must not defer that call until
     * after the MAC has reclaimed the context. */
    if(!f->ops.enqueue(f->ops.context,NDIS_HOST_INLINE,j->function,j->argc,j->args,&j->token)) {
        drop_job(f,j);return NDIS_FM_RESOURCES;
    }
    if(!j->token) { (void)fault(f,"ndis-fullmac-call-token");return NDIS_FM_FAILURE; }
    return NDIS_FM_PENDING;
}
uint32_t ndis_fullmac_statistics(struct ndis_fullmac *f,uint32_t h,uint32_t request,uint32_t cookie)
{
    if(!f || !f->live || !request) return NDIS_FM_FAILURE;
    struct ndis_fm_adapter *a=adapter_of(f,h);if(!a) return NDIS_FM_ADAPTER_NOT_FOUND;
    if(a->closing || a->mac->closing) return NDIS_FM_CLOSING;
    if(!a->mac->chars.statistics) return NDIS_FM_NOT_SUPPORTED;
    for(struct ndis_fm_job *p=f->jobs;p;p=p->next) if(p->operation==NDIS_FM_STATISTICS && p->object==request) return NDIS_FM_NOT_ACCEPTED;
    struct ndis_fm_job *j=job(f,NDIS_FM_STATISTICS,a->mac,a,0,cookie,a->mac->chars.statistics);if(!j) return NDIS_FM_RESOURCES;
    j->args[0]=a->context;j->args[1]=request;j->argc=2;j->object=request;return NDIS_FM_PENDING;
}
static uint32_t register_mac(struct ndis_fullmac *f,const uint32_t *a)
{
    if(!f->wrapper_open || a[2]!=f->wrapper) return fault(f,"ndis-fullmac-wrapper");
    uint8_t p[NDIS_FM_CHARS_BYTES];
    if(!put(f,a[1],0)) return NDIS_FM_FAILURE;
    if(a[5]<sizeof(p)) { (void)put(f,a[0],NDIS_FM_BAD_CHARACTERISTICS);return 0; }
    if(!rd(f,a[4],p,sizeof(p))) return NDIS_FM_FAILURE;
    if(!p[0] || p[0]>5 || (p[0]==5 && p[1])) { (void)put(f,a[0],NDIS_FM_BAD_VERSION);return 0; }
    struct ndis_mac_chars32 c={.major=p[0],.minor=p[1],.reserved=rd32(p+2),
        .open=rd32(p+6),.close=rd32(p+10),.send=rd32(p+14),.transfer=rd32(p+18),
        .reset=rd32(p+22),.request=rd32(p+26),.statistics=rd32(p+30),.unload=rd32(p+34),
        .add=rd32(p+38),.remove=rd32(p+42),.name_length=rd16(p+46),.name_maximum=rd16(p+48),.name_buffer=rd32(p+50)};
    uint32_t handlers[]={c.open,c.close,c.send,c.transfer,c.reset,c.request,c.statistics,c.unload,c.add,c.remove};
    bool valid=c.open && c.close && c.send && c.reset && c.request && c.name_length<=c.name_maximum;
    for(unsigned i=0;i<10;i++) if(handlers[i] && !f->ops.executable(f->ops.context,handlers[i])) valid=false;
    if(!valid) { (void)put(f,a[0],NDIS_FM_BAD_CHARACTERISTICS);return 0; }
    if(!readable(f,c.name_buffer,c.name_length)) return NDIS_FM_FAILURE;
    struct ndis_fm_mac *m=take(f,sizeof(*m));if(!m) { (void)put(f,a[0],NDIS_FM_RESOURCES);return 0; }
    m->handle=f->ops.alloc(f->ops.context,16);
    if(!m->handle) { give(f,m,sizeof(*m));(void)put(f,a[0],NDIS_FM_RESOURCES);return 0; }
    m->chars=c;m->context=a[3];m->live=true;
    struct ndis_fm_mac **tail=&f->macs;while(*tail) tail=&(*tail)->next;*tail=m;
    if(!put(f,a[1],m->handle) || !put(f,a[0],NDIS_FM_SUCCESS)) return NDIS_FM_FAILURE;
    return 0;
}
static uint32_t register_adapter(struct ndis_fullmac *f,const uint32_t *a)
{
    if(!put(f,a[0],0)) return NDIS_FM_FAILURE;
    struct ndis_fm_mac *m=mac_of(f,a[1]);if(!m || m->closing) return NDIS_FM_CLOSING;
    uint8_t name[8];if(!rd(f,a[4],name,8) || rd16(name)>rd16(name+2) || !readable(f,rd32(name+4),rd16(name))) return NDIS_FM_FAILURE;
    if(a[5] && !f->ops.resources) return NDIS_FM_NOT_SUPPORTED;
    struct ndis_fm_adapter *d=take(f,sizeof(*d));if(!d) return NDIS_FM_RESOURCES;
    d->handle=f->ops.alloc(f->ops.context,16);if(!d->handle) { give(f,d,sizeof(*d));return NDIS_FM_RESOURCES; }
    d->mac=m;d->context=a[2];d->config=a[3];d->name=a[4];d->information=a[5];d->output=a[0];d->registering=true;
    struct ndis_fm_adapter **tail=&f->adapters;while(*tail) tail=&(*tail)->next;*tail=d;
    uint32_t status=f->ops.resources?f->ops.resources(f->ops.context,d->handle,d->context,d->information,true):NDIS_FM_SUCCESS;
    return status==NDIS_FM_PENDING?status:ndis_fullmac_register_complete(f,d->handle,status);
}
uint32_t ndis_fullmac_register_complete(struct ndis_fullmac *f,uint32_t h,uint32_t status)
{
    if(!f || !f->live) return NDIS_FM_FAILURE;
    struct ndis_fm_adapter *d=f->adapters;while(d && d->handle!=h) d=d->next;
    if(!d || !d->registering || status==NDIS_FM_PENDING) return fault(f,"ndis-fullmac-register-completion");
    d->registering=false;
    if(status) {
        if(f->ops.resources) (void)f->ops.resources(f->ops.context,d->handle,d->context,d->information,false);
        return status;
    }
    d->live=true;
    if(!put(f,d->output,d->handle)) return NDIS_FM_FAILURE;
    if(f->ops.adapter) f->ops.adapter(f->ops.context,d->handle,d->context,true);
    return NDIS_FM_SUCCESS;
}
static uint32_t complete(struct ndis_fullmac *f,enum ndis_fm_operation op,uint32_t binding,uint32_t object,
                          uint32_t status,uint32_t extra,uint32_t done)
{
    if(status==NDIS_FM_PENDING) return fault(f,"ndis-fullmac-pending-completion");
    struct ndis_fm_binding *b=op==NDIS_FM_STATISTICS?0:binding_of(f,binding);
    struct ndis_fm_adapter *a=op==NDIS_FM_STATISTICS?adapter_of(f,binding):0;
    if((op==NDIS_FM_STATISTICS && !a) || (op!=NDIS_FM_STATISTICS && !b)) return fault(f,"ndis-fullmac-completion-binding");
    for(struct ndis_fm_job *j=f->jobs;j;j=j->next) {
        if(j->operation!=op || j->binding!=b || (a && j->adapter!=a) || j->object!=object) continue;
        if(!j->token || j->completed) return fault(f,"ndis-fullmac-duplicate-completion");
        if(op==NDIS_FM_TRANSFER && done>j->limit) return fault(f,"ndis-fullmac-transfer-length");
        j->status=status;j->extra=extra;j->done=done;j->completed=true;return NDIS_FM_SUCCESS;
    }
    return fault(f,"ndis-fullmac-unowned-completion");
}
uint32_t ndis_fullmac_service(struct ndis_fullmac *f,uint16_t n,const uint32_t *a,unsigned count)
{
    const struct service *s=service_of(n);
    if(!f || !f->live) return NDIS_FM_FAILURE;
    if(!s || !a || count!=s->argc) return fault(f,"ndis-fullmac-service-arguments");
    switch(n) {
    case 0x31:
        if(f->wrapper_open) return fault(f,"ndis-fullmac-wrapper-duplicate");
        if(!f->wrapper) f->wrapper=f->ops.alloc(f->ops.context,16);
        f->wrapper_open=f->wrapper!=0;(void)put(f,a[0],f->wrapper);return 0;
    case 0x32:
        if(!f->wrapper_open || a[0]!=f->wrapper) return fault(f,"ndis-fullmac-wrapper");
        for(struct ndis_fm_mac *m=f->macs;m;m=m->next) if(m->live) return fault(f,"ndis-fullmac-wrapper-busy");
        f->wrapper_open=false;return 0;
    case 0x33: return register_mac(f,a);
    case 0x34: {
        struct ndis_fm_mac *m=mac_of(f,a[1]);uint32_t status=NDIS_FM_ADAPTER_NOT_FOUND;
        if(m) { status=mac_busy(f,m)?NDIS_FM_CLOSING:NDIS_FM_SUCCESS;if(!status) m->live=false; }
        (void)put(f,a[0],status);return 0;
    }
    case 0x35: return register_adapter(f,a);
    case 0x36: {
        struct ndis_fm_adapter *d=adapter_of(f,a[0]);if(!d) return NDIS_FM_ADAPTER_NOT_FOUND;
        if(adapter_busy(f,d)) return NDIS_FM_CLOSING;
        if(f->ops.resources) { uint32_t status=f->ops.resources(f->ops.context,d->handle,d->context,d->information,false);if(status) return status; }
        d->live=false;
        if(f->ops.adapter) f->ops.adapter(f->ops.context,d->handle,d->context,false);
        return NDIS_FM_SUCCESS;
    }
    case 0x37: return complete(f,NDIS_FM_OPEN,a[0],0,a[1],a[2],0);
    case 0x38: return complete(f,NDIS_FM_CLOSE,a[0],0,a[1],0,0);
    case 0x39: return complete(f,NDIS_FM_SEND,a[0],a[1],a[2],0,0);
    case 0x3a: return complete(f,NDIS_FM_TRANSFER,a[0],a[1],a[2],0,a[3]);
    case 0x3b: return complete(f,NDIS_FM_RESET,a[0],0,a[1],0,0);
    case 0x3c: return complete(f,NDIS_FM_REQUEST,a[0],a[1],a[2],0,0);
    case 0x41: return complete(f,NDIS_FM_STATISTICS,a[0],a[1],a[2],0,0);
    case 0x3d: {
        struct ndis_fm_binding *b=binding_of(f,a[1]);
        if(!b || b->state!=FM_OPEN || b->receiving) return fault(f,"ndis-fullmac-receive-binding");
        uint32_t visible=a[6]<a[7]?a[6]:a[7];
        if(!readable(f,a[3],a[4]) || !readable(f,a[5],visible)) return NDIS_FM_FAILURE;
        b->receiving=true;b->receive_batch=true;b->receive_context=a[2];
        uint32_t status=f->ops.receive?f->ops.receive(f->ops.context,b->handle,a[2],a[3],a[4],a[5],a[6],a[7]):NDIS_FM_NOT_ACCEPTED;
        if(!f->live) return NDIS_FM_FAILURE;
        b->receiving=false;
        (void)put(f,a[0],status);return 0;
    }
    case 0x3e: {
        struct ndis_fm_binding *b=binding_of(f,a[0]);if(!b || !b->receive_batch || b->receiving) return fault(f,"ndis-fullmac-receive-complete");
        b->receive_batch=false;
        if(f->ops.receive_complete) f->ops.receive_complete(f->ops.context,b->handle);return 0;
    }
    case 0x3f: {
        struct ndis_fm_binding *b=binding_of(f,a[0]);if(!b || b->state==FM_OPENING) return fault(f,"ndis-fullmac-status-binding");
        if(!readable(f,a[2],a[3])) return NDIS_FM_FAILURE;
        b->status_batch=true;if(f->ops.status) f->ops.status(f->ops.context,b->handle,a[1],a[2],a[3],false);return 0;
    }
    case 0x40: {
        struct ndis_fm_binding *b=binding_of(f,a[0]);if(!b || !b->status_batch) return fault(f,"ndis-fullmac-status-complete");
        b->status_batch=false;if(f->ops.status) f->ops.status(f->ops.context,b->handle,0,0,0,true);return 0;
    }
    default: return fault(f,"ndis-fullmac-unsupported-service");
    }
}
static bool close_ready(const struct ndis_fullmac *f,const struct ndis_fm_job *close)
{
    for(struct ndis_fm_job *j=f->jobs;j;j=j->next) if(j!=close && j->binding==close->binding) return false;
    return !close->binding->receiving;
}
static int finish(struct ndis_fullmac *f,struct ndis_fm_job *j)
{
    struct ndis_fm_binding *b=j->binding;
    if(j->operation==NDIS_FM_OPEN) {
        uint32_t result[3];if(!rd(f,j->scratch,result,sizeof(result))) return 0;
        if(!j->completed) j->extra=result[0];
        j->done=result[2];
        if(j->status==NDIS_FM_SUCCESS) {
            if(!result[1] || result[2]>=j->limit) { (void)fault(f,"ndis-fullmac-open-result");return 0; }
            b->context=result[1];b->state=FM_OPEN;
        } else b->state=FM_CLOSED;
    } else if(j->operation==NDIS_FM_CLOSE) {
        b->state=j->status==NDIS_FM_SUCCESS?FM_CLOSED:FM_OPEN;
    } else if(j->operation==NDIS_FM_RESET) j->adapter->resetting=false;
    else if(j->operation==NDIS_FM_TRANSFER && !j->completed) {
        if(!rd(f,j->scratch,&j->done,4)) return 0;
        if(j->done>j->limit) { (void)fault(f,"ndis-fullmac-transfer-length");return 0; }
    } else if(j->operation==NDIS_FM_REMOVE) {
        if(j->adapter->live) { (void)fault(f,"ndis-fullmac-remove-not-deregistered");return 0; }
        j->status=NDIS_FM_SUCCESS;
    } else if(j->operation==NDIS_FM_UNLOAD) {
        if(j->mac->live) { (void)fault(f,"ndis-fullmac-unload-not-deregistered");return 0; }
        j->status=NDIS_FM_SUCCESS;
    } else if(j->operation==NDIS_FM_ADD && j->status==NDIS_FM_SUCCESS) {
        bool registered=false;
        for(struct ndis_fm_adapter *a=f->adapters;a;a=a->next) if(a->live && a->mac==j->mac && a->config==j->args[1]) registered=true;
        if(!registered) { (void)fault(f,"ndis-fullmac-add-not-registered");return 0; }
    }
    enum ndis_fm_operation op=j->operation;uint32_t handle=b?b->handle:j->adapter?j->adapter->handle:j->mac->handle;
    uint32_t cookie=j->cookie,status=j->status,extra=j->extra,done=j->done;
    drop_job(f,j);if(!f->live) return 0;
    f->ops.complete(f->ops.context,op,handle,cookie,status,extra,done);return f->live;
}
void ndis_fullmac_poll(struct ndis_fullmac *f)
{
    if(!f || !f->live || f->polling) return;
    f->polling=true;
    struct ndis_fm_job *j=f->jobs;
    while(j && f->live) {
        if(!j->token) {
            if(j->operation==NDIS_FM_CLOSE && !close_ready(f,j)) { j=j->next;continue; }
            enum ndis_host_kind kind=j->operation==NDIS_FM_TRANSFER?NDIS_HOST_INLINE:
                j->operation<=NDIS_FM_CLOSE?NDIS_HOST_LIFECYCLE:NDIS_HOST_DPC;
            if(!f->ops.enqueue(f->ops.context,kind,j->function,j->argc,j->args,&j->token)) { j=j->next;continue; }
            if(!j->token) { (void)fault(f,"ndis-fullmac-call-token");break; }
        }
        if(!j->returned) {
            uint32_t status=0;int got=f->ops.result(f->ops.context,j->token,&status);
            if(got<0) { (void)fault(f,"ndis-fullmac-callback");break; }
            if(!got) { j=j->next;continue; }
            j->returned=true;
            if(j->operation==NDIS_FM_REMOVE || j->operation==NDIS_FM_UNLOAD) status=NDIS_FM_SUCCESS;
            if(status==NDIS_FM_PENDING) {
                if(j->operation<=NDIS_FM_UNLOAD) { (void)fault(f,"ndis-fullmac-uncompletable-pending");break; }
            } else {
                if(j->completed) { (void)fault(f,"ndis-fullmac-completion-without-pending");break; }
                j->status=status;
            }
            if(status==NDIS_FM_PENDING && !j->completed) { j=j->next;continue; }
        } else if(!j->completed) { j=j->next;continue; }
        if(!finish(f,j)) break;
        /* complete may enqueue more work; restart without dereferencing any
         * pre-callback list pointer. Every finished job has been removed. */
        j=f->jobs;
    }
    f->polling=false;
}
bool ndis_fullmac_idle(const struct ndis_fullmac *f) { return f && !f->jobs; }
uint32_t ndis_fullmac_mac(const struct ndis_fullmac *f,unsigned index)
{ if(f) for(struct ndis_fm_mac *m=f->macs;m;m=m->next) if(m->live && !index--) return m->handle;return 0; }
uint32_t ndis_fullmac_adapter(const struct ndis_fullmac *f,unsigned index)
{ if(f) for(struct ndis_fm_adapter *a=f->adapters;a;a=a->next) if(a->live && !index--) return a->handle;return 0; }
uint32_t ndis_fullmac_binding_context(const struct ndis_fullmac *f,uint32_t h)
{ struct ndis_fm_binding *b=f?binding_of(f,h):0;return b?b->context:0; }

bool ndis_fullmac_has_adapter(struct ndis_fullmac *f,uint32_t adapter)
{
    if(f && f->live) for(struct ndis_fm_adapter *a=f->adapters;a;a=a->next)
        if(a->handle==adapter && (a->live || a->registering)) return true;
    return false;
}
