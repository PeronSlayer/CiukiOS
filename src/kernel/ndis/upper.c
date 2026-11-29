/* fx-ndis round 30: the miniports' upper edges in one host (upper.h).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "upper.h"
#include <ciuki/kernel.h>
#define MEDIUM_802_3 0u
int ndis_upper_init(struct ndis_upper *u,struct ndis_binding *e,struct ndis_services *s,struct ndis_miniport *physical,
                    const struct ndis_mp_ops *mp_ops,const struct ndis_upper_ops *ops,const char *name)
{
    if(!u || !e || !e->live || !s || !physical || !mp_ops || !ops || !ops->alloc || !ops->free || !name ||
       !name[0] || strlen(name)>=NDIS_BIND_NAME) return 0;
    *u=(struct ndis_upper){.live=true,.engine=e,.services=s,.physical=physical,.mp_ops=*mp_ops,.ops=*ops,.netif_owner=-1};
    memcpy(u->name,name,strlen(name)+1);
    physical->engine=e;physical->engine_adapter=-1;
    s->upper=u;
    return 1;
}
void ndis_upper_device_name(char out[NDIS_BIND_NAME],const uint8_t digest[16])
{
    static const char hex[]="0123456789ABCDEF";
    uint8_t b[16];memcpy(b,digest,16);
    b[6]=(uint8_t)((b[6]&0x0f)|0x80);   /* version 8 */
    b[8]=(uint8_t)((b[8]&0x3f)|0x80);   /* variant 10 */
    char *p=out;const char *prefix="\\Device\\{";
    while(*prefix) *p++=*prefix++;
    for(unsigned i=0;i<16;i++) {
        if(i==4 || i==6 || i==8 || i==10) *p++='-';
        *p++=hex[b[i]>>4];*p++=hex[b[i]&15];
    }
    *p++='}';*p=0;
}
static struct ndis_miniport *by_adapter(struct ndis_upper *u,unsigned adapter)
{
    if(!u || !u->live) return 0;
    if(u->published && u->physical->engine_adapter==(int)adapter) return u->physical;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) {
        struct ndis_miniport *v=u->instance[i];
        if(v && v->engine_adapter>=0 && (unsigned)v->engine_adapter==adapter) return v;
    }
    return 0;
}
uint32_t ndis_upper_send(struct ndis_upper *u,unsigned adapter,uint32_t packet)
{
    struct ndis_miniport *m=by_adapter(u,adapter);
    return m?ndis_mp_protocol_send(m,packet):NDIS_BIND_ADAPTER_NOT_READY;
}
uint32_t ndis_upper_request(struct ndis_upper *u,unsigned adapter,bool set,uint32_t oid,uint32_t buffer,uint32_t bytes,
                            uint32_t *done,uint32_t *needed)
{
    *done=*needed=0;
    struct ndis_miniport *m=by_adapter(u,adapter);
    return m?ndis_mp_protocol_request(m,set,oid,buffer,bytes):NDIS_BIND_ADAPTER_NOT_READY;
}
uint32_t ndis_upper_reset(struct ndis_upper *u,unsigned adapter)
{
    struct ndis_miniport *m=by_adapter(u,adapter);
    return m?ndis_mp_protocol_reset(m):NDIS_BIND_ADAPTER_NOT_READY;
}
void ndis_upper_returned(struct ndis_upper *u,unsigned adapter,uint32_t packet)
{
    struct ndis_miniport *m=by_adapter(u,adapter);
    if(m) ndis_mp_protocol_returned(m,packet);
}
/* The virtual miniport's host allocations (ndis_mp_init and the protocol
 * send arrays) go back to the host pool when its model is released. */
static void model_free(struct ndis_upper *u,unsigned i)
{
    struct ndis_miniport *v=u->instance[i];
    if(!v) return;
    struct ndis_nt_runtime *r=v->nt;
    const uint32_t blocks[]={v->adapter,v->scratch,v->control_buffer,v->wrapper,v->config};
    if(r && ndis_host_live(r->host)) {
        for(unsigned k=0;k<sizeof(blocks)/sizeof(blocks[0]);k++) if(blocks[k]) (void)ndis_nt_free(r,blocks[k]);
        for(unsigned k=0;k<NDIS_MP_PROTOCOL_SENDS;k++) if(v->ptx[k].array) (void)ndis_nt_free(r,v->ptx[k].array);
    }
    u->ops.free(u->ops.context,v,sizeof(*v));
    u->instance[i]=0;u->reported[i]=false;u->halt_wanted[i]=false;
}
int ndis_upper_instance_start(struct ndis_upper *u,unsigned i,uint32_t chars,uint32_t bytes,uint32_t device_context)
{
    (void)device_context;   /* NdisIMGetDeviceContext answers it from the engine */
    if(!u || !u->live || i>=NDIS_BIND_INSTANCES || !u->published) return 0;
    if(u->instance[i]) {
        if(u->instance[i]->state!=NDIS_MP_STOPPED || u->netif_owner==(int)i) return 0;
        model_free(u,i);
    }
    struct ndis_miniport *v=u->ops.alloc(u->ops.context,sizeof(*v));
    if(!v) return 0;
    struct ndis_miniport *p=u->physical;
    if(!ndis_mp_init(v,p->nt,p->channel,&u->mp_ops)) { u->ops.free(u->ops.context,v,sizeof(*v));return 0; }
    v->netif=false;v->engine=u->engine;v->engine_adapter=-1;
    u->instance[i]=v;u->reported[i]=false;u->halt_wanted[i]=false;
    if(!ndis_services_attach(u->services,v) || !ndis_bind_instance_block(u->engine,i,v->adapter) ||
       !ndis_mp_layered(v,chars,bytes)) { model_free(u,i);return 0; }
    return 1;
}
int ndis_upper_instance_halt(struct ndis_upper *u,unsigned i)
{
    if(!u || !u->live || i>=NDIS_BIND_INSTANCES || !u->instance[i]) return 0;
    u->halt_wanted[i]=true;
    return 1;
}
static struct ndis_miniport *owner(struct ndis_upper *u)
{ return u->netif_owner<0?u->physical:u->instance[u->netif_owner]; }
/* The netif's miniport: the first virtual miniport that runs and is not
 * being halted, else the physical one. */
static int netif_target(struct ndis_upper *u)
{
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) {
        struct ndis_miniport *v=u->instance[i];
        if(v && u->reported[i] && !u->halt_wanted[i] && v->state==NDIS_MP_RUNNING &&
           u->engine->instance[i].state==NDIS_IM_RUNNING) return (int)i;
    }
    return -1;
}
void ndis_upper_poll(struct ndis_upper *u)
{
    if(!u || !u->live || !u->engine->live) return;
    struct ndis_miniport *p=u->physical;
    /* The physical adapter is offered to protocols once it runs, and taken
     * away (its protocols unbound) when it stops or fails. */
    if(!u->published && p->state==NDIS_MP_RUNNING) {
        if(!ndis_bind_adapter_add(u->engine,0,u->name,MEDIUM_802_3,p->adapter,p->context)) {
            ndis_mp_fault(p,"ndis-upper-publish");return;
        }
        p->engine_adapter=0;u->published=true;
        if(!ndis_bind_adapter_running(u->engine,0,true)) return;
    } else if(u->published && (p->state==NDIS_MP_STOPPED || p->state==NDIS_MP_FAILED)) {
        (void)ndis_bind_adapter_running(u->engine,0,false);
    }
    for(unsigned i=0;i<NDIS_BIND_INSTANCES && u->engine->live;i++) {
        struct ndis_miniport *v=u->instance[i];
        if(!v) continue;
        ndis_mp_poll(v);
        if(!ndis_host_live(p->nt->host)) return;
        if(!u->reported[i]) {
            if(v->state==NDIS_MP_RUNNING) {
                u->reported[i]=true;
                if(!ndis_bind_instance_initialized(u->engine,i,v->adapter,NDIS_BIND_SUCCESS)) {
                    if(u->engine->live) ndis_mp_fault(p,"ndis-upper-instance");
                    return;
                }
                v->engine_adapter=u->engine->instance[i].adapter;
            } else if(v->state==NDIS_MP_STOPPED && v->init_failed) {
                u->reported[i]=true;
                (void)ndis_bind_instance_initialized(u->engine,i,v->adapter,NDIS_BIND_FAILURE);
            }
            continue;
        }
        if(u->halt_wanted[i]) {
            /* The netif leaves it first; then MiniportHalt (ndis_mp_halt waits
             * for its sends and requests); then the engine forgets it. */
            if(u->netif_owner==(int)i) continue;
            if(v->state==NDIS_MP_RUNNING) { (void)ndis_mp_halt(v);continue; }
            if(v->state==NDIS_MP_STOPPED && u->engine->instance[i].state==NDIS_IM_HALTING) {
                if(!ndis_bind_instance_halted(u->engine,i)) return;
                v->engine_adapter=-1;u->halt_wanted[i]=false;
            }
        }
    }
    if(!u->engine->live || !ndis_host_live(p->nt->host)) return;
    int target=netif_target(u);
    if(target!=u->netif_owner) {
        struct ndis_miniport *to=target<0?p:u->instance[target];
        if(ndis_mp_netif_handover(owner(u),to)) u->netif_owner=target;
    }
}
struct ndis_miniport *ndis_upper_miniport(struct ndis_upper *u,uint32_t handle,bool config)
{
    if(!u || !u->live || !handle) return 0;
    if(handle==(config?u->physical->config:u->physical->adapter)) return u->physical;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) {
        struct ndis_miniport *v=u->instance[i];
        if(v && handle==(config?v->config:v->adapter)) return v;
    }
    return 0;
}
struct ndis_miniport *ndis_upper_netif(struct ndis_upper *u)
{ return u && u->live?owner(u):0; }
bool ndis_upper_idle(const struct ndis_upper *u)
{
    if(!u || !u->live) return true;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) {
        const struct ndis_miniport *v=u->instance[i];
        if(v && v->state!=NDIS_MP_STOPPED && v->state!=NDIS_MP_NEW) return false;
    }
    return u->netif_owner<0;
}
void ndis_upper_release(struct ndis_upper *u)
{
    if(!u || !u->live) return;
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(u->instance[i]) {
        struct ndis_miniport *v=u->instance[i];
        u->ops.free(u->ops.context,v,sizeof(*v));u->instance[i]=0;
    }
    if(u->services) u->services->upper=0;
    u->live=false;
}
