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
    for(unsigned k=0;k<u->member_count;k++) {                          /* round 32: team members */
        struct ndis_miniport *m=u->member[k].miniport;
        if(m && u->member[k].published && m->engine_adapter==(int)adapter) return m;
    }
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
static void model_release(struct ndis_upper *u,struct ndis_miniport *v)
{
    struct ndis_nt_runtime *r=v->nt;
    const uint32_t blocks[]={v->adapter,v->scratch,v->control_buffer,v->wrapper,v->config};
    if(r && ndis_host_live(r->host)) {
        for(unsigned k=0;k<sizeof(blocks)/sizeof(blocks[0]);k++) if(blocks[k]) (void)ndis_nt_free(r,blocks[k]);
        for(unsigned k=0;k<NDIS_MP_PROTOCOL_SENDS;k++) if(v->ptx[k].array) (void)ndis_nt_free(r,v->ptx[k].array);
    }
    u->ops.free(u->ops.context,v,sizeof(*v));
}
static void model_free(struct ndis_upper *u,unsigned i)
{
    struct ndis_miniport *v=u->instance[i];
    if(!v) return;
    model_release(u,v);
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
{
    if(u->netif_owner<=NDIS_UPPER_NETIF_MEMBER(0)) return u->member[-2-u->netif_owner].miniport;
    return u->netif_owner<0?u->physical:u->instance[u->netif_owner];
}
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
/* fx-ndis round 32 (teams): member k's turn. Its MiniportInitialize runs
 * once the first adapter runs and no earlier member is still initializing
 * (the PnP manager starts one device at a time); it is published to the
 * engine when it runs and leaves it, once quiet, when it stopped. */
static bool member_initializing(const struct ndis_miniport *m)
{ return m && (m->state==NDIS_MP_REGISTERED || m->state==NDIS_MP_INITIALIZING || m->state==NDIS_MP_CONFIGURING); }
/* fx-ndis round 33 (decision 4a): another driver's DriverEntry is queued or
 * running (its result not taken yet); no member starts meanwhile, as the
 * PnP manager processes one devnode at a time. */
static bool driver_entering(const struct ndis_miniport *r)
{ return r && r->lifecycle && (r->state==NDIS_MP_ENTRY || r->state==NDIS_MP_REGISTERED); }   /* registered before it returns */
static bool driver_ready(const struct ndis_miniport *r) { return r && r->state==NDIS_MP_REGISTERED && r->entry_done && !r->lifecycle; }
static bool drivers_entering(const struct ndis_upper *u)
{
    for(unsigned d=0;d<u->driver_count;d++) if(driver_entering(u->driver[d].registration)) return true;
    return false;
}
/* Member k's driver registration: the host's first adapter's, or the
 * member's other driver once its DriverEntry succeeded. NULL while that
 * DriverEntry is still owed or running (started here once), or when it
 * failed (driver_failed: the problem of each of that driver's members). */
static const struct ndis_miniport *member_driver(struct ndis_upper *u,struct ndis_upper_member *e)
{
    struct ndis_miniport *p=u->physical;
    if(e->driver<0) return p;
    if(e->driver_failed || (unsigned)e->driver>=u->driver_count) return 0;
    struct ndis_upper_driver *d=&u->driver[e->driver];
    if(!d->registration) {
        struct ndis_miniport *r=u->ops.alloc(u->ops.context,sizeof(*r));
        if(!r) return 0;
        if(!ndis_mp_init(r,p->nt,p->channel,&d->ops)) { u->ops.free(u->ops.context,r,sizeof(*r));e->driver_failed=true;return 0; }
        r->netif=false;r->engine_adapter=-1;d->registration=r;
        if(!ndis_mp_driver_start(r,d->entry,d->driver_object,d->registry_path)) {
            if(ndis_host_live(p->nt->host)) for(unsigned k=0;k<u->member_count;k++) if(u->member[k].driver==e->driver) u->member[k].driver_failed=true;
            return 0;
        }
        return 0;
    }
    if(driver_ready(d->registration)) return d->registration;
    if(!driver_entering(d->registration))                              /* DriverEntry failed or did not register */
        for(unsigned k=0;k<u->member_count;k++) if(u->member[k].driver==e->driver) u->member[k].driver_failed=true;
    return 0;
}
static void member_poll(struct ndis_upper *u,unsigned k)
{
    struct ndis_upper_member *e=&u->member[k];struct ndis_miniport *p=u->physical,*m=e->miniport;
    if(m) {
        ndis_mp_poll(m);
        if(!ndis_host_live(p->nt->host)) return;
    }
    if(m && e->published && m->state!=NDIS_MP_RUNNING && m->state!=NDIS_MP_RESETTING) {
        (void)ndis_bind_adapter_running(u->engine,(unsigned)m->engine_adapter,false);
        if(ndis_bind_adapter_quiet(u->engine,(unsigned)m->engine_adapter) && ndis_mp_protocol_idle(m) &&
           ndis_bind_adapter_remove(u->engine,(unsigned)m->engine_adapter)) { e->published=false;m->engine_adapter=-1; }
        return;
    }
    if(e->disabled) {
        if(m && m->state==NDIS_MP_RUNNING && u->netif_owner!=NDIS_UPPER_NETIF_MEMBER(k)) (void)ndis_mp_halt(m);
        return;
    }
    if(m && m->state==NDIS_MP_RUNNING && !e->published) {
        unsigned slot=1;while(slot<NDIS_BIND_ADAPTERS && u->engine->adapter[slot].live) slot++;
        if(slot==NDIS_BIND_ADAPTERS || !ndis_bind_adapter_add(u->engine,slot,e->name,MEDIUM_802_3,m->adapter,m->context)) {
            ndis_mp_fault(m,"ndis-upper-member-publish");return;
        }
        m->engine_adapter=(int)slot;e->published=true;
        (void)ndis_bind_adapter_running(u->engine,slot,true);return;
    }
    if(m && (m->state!=NDIS_MP_STOPPED || !m->halted)) return;        /* running, halting, or a problem kept */
    /* Not started yet, or halted by a Disable and enabled again. Round 32
     * (agent H): also while the first adapter is halted alone (the driver's
     * registration stays). */
    if(p->state!=NDIS_MP_RUNNING && !(p->state==NDIS_MP_STOPPED && p->admin_halted)) return;
    for(unsigned j=0;j<u->member_count;j++) if(j!=k && member_initializing(u->member[j].miniport)) return;
    if(drivers_entering(u)) return;                                    /* round 33: one devnode at a time */
    const struct ndis_miniport *driver=member_driver(u,e);             /* round 33: its own driver's registration */
    if(!driver || !ndis_host_live(p->nt->host)) return;
    if(m) { model_release(u,m);e->miniport=0; }
    m=u->ops.alloc(u->ops.context,sizeof(*m));
    if(!m) return;
    if(!ndis_mp_init(m,p->nt,p->channel,&e->ops)) { u->ops.free(u->ops.context,m,sizeof(*m));return; }
    m->netif=false;m->engine=u->engine;m->engine_adapter=-1;m->raw_irq=e->raw_irq;e->miniport=m;
    m->instance_name=e->instance_string;                               /* round 33: its own package's name */
    if(!ndis_services_attach(u->services,m) || !ndis_mp_adapter(m,driver)) {
        e->miniport=0;model_release(u,m);
        if(ndis_host_live(p->nt->host)) ndis_mp_fault(p,"ndis-upper-member-start");
    }
}
int ndis_upper_member_add(struct ndis_upper *u,const struct ndis_mp_ops *ops,const char *name,unsigned raw_irq)
{
    if(!u || !u->live || !ops || !name || !name[0] || strlen(name)>=NDIS_BIND_NAME || u->member_count>=NDIS_UPPER_MEMBERS ||
       !strncmp(name,u->name,NDIS_BIND_NAME)) return -1;
    for(unsigned k=0;k<u->member_count;k++) if(!strncmp(u->member[k].name,name,NDIS_BIND_NAME)) return -1;
    struct ndis_upper_member *e=&u->member[u->member_count];
    *e=(struct ndis_upper_member){.ops=*ops,.raw_irq=raw_irq,.live=true,.driver=-1};
    memcpy(e->name,name,strlen(name)+1);
    return (int)u->member_count++;
}
struct ndis_miniport *ndis_upper_member(struct ndis_upper *u,unsigned k)
{ return u && u->live && k<u->member_count?u->member[k].miniport:0; }
int ndis_upper_member_disable(struct ndis_upper *u,unsigned k,bool disabled)
{
    if(!u || !u->live || k>=u->member_count) return 0;
    u->member[k].disabled=disabled;
    struct ndis_miniport *m=u->member[k].miniport;
    /* A member that failed MiniportInitialize is started again by Enable,
     * as Windows retries a problem device the user enables. */
    if(!disabled && m && m->state==NDIS_MP_STOPPED && m->init_failed) m->halted=true;
    return 1;
}
int ndis_upper_first_disable(struct ndis_upper *u,bool disabled)
{
    if(!u || !u->live || !u->member_count) return 0;
    struct ndis_miniport *p=u->physical;
    if(disabled) {
        if(p->state!=NDIS_MP_RUNNING && !(p->state==NDIS_MP_STOPPED && p->admin_halted)) return 0;
        p->admin_halted=true;u->first_halt_wanted=p->state==NDIS_MP_RUNNING;
        if(u->first_halt_wanted) (void)ndis_mp_halt(p);
        return 1;
    }
    u->first_halt_wanted=false;
    if(p->state==NDIS_MP_RUNNING) { p->admin_halted=false;return 1; }  /* the halt had not started */
    if(p->state!=NDIS_MP_STOPPED || !p->admin_halted || u->published) return 0;   /* still halting or leaving the engine */
    for(unsigned k=0;k<u->member_count;k++) if(member_initializing(u->member[k].miniport)) return 0;
    if(!ndis_mp_readapt(p)) return 0;
    return 1;
}
bool ndis_upper_members_initializing(const struct ndis_upper *u)
{
    if(!u || !u->live) return false;
    for(unsigned k=0;k<u->member_count;k++) {
        const struct ndis_upper_member *e=&u->member[k];
        if(!e->disabled && !e->driver_failed && (!e->miniport || member_initializing(e->miniport))) return true;
    }
    return false;
}
bool ndis_upper_members_halt(struct ndis_upper *u)
{
    if(!u || !u->live) return true;
    bool done=true;
    for(unsigned k=0;k<u->member_count;k++) {
        struct ndis_upper_member *e=&u->member[k];struct ndis_miniport *m=e->miniport;
        e->disabled=true;                                              /* no new start while the host stops */
        if(!m || m->state==NDIS_MP_STOPPED || m->state==NDIS_MP_NEW || m->state==NDIS_MP_FAILED) continue;
        done=false;
        if(m->state==NDIS_MP_RUNNING && u->netif_owner!=NDIS_UPPER_NETIF_MEMBER(k)) (void)ndis_mp_halt(m);
    }
    return done;
}
struct ndis_miniport *ndis_upper_member_by_adapter(struct ndis_upper *u,uint32_t adapter)
{
    if(!u || !u->live || !adapter) return 0;
    for(unsigned k=0;k<u->member_count;k++) if(u->member[k].miniport && u->member[k].miniport->adapter==adapter) return u->member[k].miniport;
    return 0;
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
        /* Round 32 (agent H): halted alone by a Disable, it leaves the
         * engine once quiet; Enable publishes it again with its new context. */
        if(p->state==NDIS_MP_STOPPED && p->admin_halted && ndis_bind_adapter_quiet(u->engine,0) && ndis_mp_protocol_idle(p) &&
           ndis_bind_adapter_remove(u->engine,0)) { u->published=false;p->engine_adapter=-1; }
    }
    /* Round 32 (agent H): the first adapter's Disable: MiniportHalt once
     * its protocols are unbound (ndis_mp_halt retries until quiet). */
    if(u->first_halt_wanted && p->state==NDIS_MP_RUNNING) (void)ndis_mp_halt(p);
    /* A failed restart is the first adapter's own problem (Windows' code
     * 10); the driver's registration still serves the members. */
    if(u->member_count && p->state==NDIS_MP_STOPPED && p->init_failed && p->entry_done && !p->admin_halted) {
        p->admin_halted=true;p->halted=true;
    }
    for(unsigned d=0;d<u->driver_count && u->engine->live;d++) {   /* round 33: the other drivers' DriverEntry */
        if(u->driver[d].registration) ndis_mp_poll(u->driver[d].registration);
        if(!ndis_host_live(p->nt->host)) return;
    }
    for(unsigned k=0;k<u->member_count && u->engine->live;k++) {   /* round 32: team members */
        member_poll(u,k);
        if(!ndis_host_live(p->nt->host)) return;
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
    for(unsigned k=0;k<u->member_count;k++) {
        struct ndis_miniport *m=u->member[k].miniport;
        if(m && handle==(config?m->config:m->adapter)) return m;
    }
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
    for(unsigned k=0;k<u->member_count;k++) {
        const struct ndis_miniport *m=u->member[k].miniport;
        if(m && (m->state!=NDIS_MP_STOPPED && m->state!=NDIS_MP_NEW)) return false;
        if(u->member[k].published) return false;
    }
    return u->netif_owner==-1;
}
int ndis_upper_driver_add(struct ndis_upper *u,const struct ndis_mp_ops *ops,uint32_t entry,uint32_t driver_object,uint32_t registry_path)
{
    if(!u || !u->live || !ops || !entry || !driver_object || !registry_path) return -1;
    for(unsigned d=0;d<u->driver_count;d++) if(u->driver[d].entry==entry)
        return u->driver[d].driver_object==driver_object && u->driver[d].registry_path==registry_path?(int)d:-1;
    if(u->driver_count>=NDIS_UPPER_MEMBERS) return -1;
    u->driver[u->driver_count]=(struct ndis_upper_driver){.ops=*ops,.entry=entry,.driver_object=driver_object,
                                                         .registry_path=registry_path,.live=true};
    return (int)u->driver_count++;
}
int ndis_upper_member_driver(struct ndis_upper *u,unsigned k,unsigned d)
{
    if(!u || !u->live || k>=u->member_count || d>=u->driver_count || u->member[k].miniport) return 0;
    u->member[k].driver=(int)d;u->member[k].driver_failed=false;return 1;
}
struct ndis_miniport *ndis_upper_driver_entry(struct ndis_upper *u,uint32_t driver_object)
{
    if(!u || !u->live || !driver_object) return 0;
    for(unsigned d=0;d<u->driver_count;d++) {
        struct ndis_miniport *r=u->driver[d].registration;
        if(r && r->state==NDIS_MP_ENTRY && r->driver_object==driver_object) return r;
    }
    return 0;
}
struct ndis_miniport *ndis_upper_driver_wrapper(struct ndis_upper *u,uint32_t wrapper)
{
    if(!u || !u->live || !wrapper) return 0;
    for(unsigned d=0;d<u->driver_count;d++) {
        struct ndis_miniport *r=u->driver[d].registration;
        if(r && r->wrapper==wrapper) return r;
    }
    return 0;
}
void ndis_upper_release(struct ndis_upper *u)
{
    if(!u || !u->live) return;
    for(unsigned d=0;d<u->driver_count;d++) if(u->driver[d].registration) {   /* round 33 */
        struct ndis_miniport *r=u->driver[d].registration;
        u->ops.free(u->ops.context,r,sizeof(*r));u->driver[d].registration=0;
    }
    for(unsigned i=0;i<NDIS_BIND_INSTANCES;i++) if(u->instance[i]) {
        struct ndis_miniport *v=u->instance[i];
        u->ops.free(u->ops.context,v,sizeof(*v));u->instance[i]=0;
    }
    for(unsigned k=0;k<u->member_count;k++) if(u->member[k].miniport) {
        struct ndis_miniport *m=u->member[k].miniport;
        u->ops.free(u->ops.context,m,sizeof(*m));u->member[k].miniport=0;
    }
    if(u->services) u->services->upper=0;
    u->live=false;
}
