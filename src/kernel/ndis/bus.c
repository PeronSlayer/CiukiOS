/* fx-ndis round 25: the bus-driver host's PnP manager model (bus.h).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "bus.h"
#include "ndis_services.h"
#include <ciuki/kernel.h>
#define NT_ERROR(status) ((int32_t)(status)<0)
_Static_assert(NDIS_BUS_TEXT==NDIS_NT_CHILD_TEXT,"child text bound");
enum { MN_START=0x00,MN_QUERY_REMOVE=0x01,MN_REMOVE=0x02,MN_CANCEL_REMOVE=0x03,MN_RELATIONS=0x07,MN_CAPABILITIES=0x09,
       MN_RESOURCES=0x0a,MN_REQUIREMENTS=0x0b,MN_TEXT=0x0c,MN_FILTER=0x0d,MN_QUERY_ID=0x13,MN_DEVICE_STATE=0x14,
       MN_BUS_INFORMATION=0x15,MN_SURPRISE_REMOVAL=0x17 };
static int halt(struct ndis_bus *b,const char *why,uint32_t routine)
{
    b->calling=b->irp_wait=false;b->reason=why;
    if(b->ops.live(b->ops.context)) b->ops.stop(b->ops.context,why,routine);
    return -EIO;
}
static bool rd(struct ndis_bus *b,uint32_t at,void *out,uint32_t bytes)
{ return b->services->runtime->ops.read(b->services->runtime->ops.context,at,out,bytes); }
static bool wr(struct ndis_bus *b,uint32_t at,const void *in,uint32_t bytes)
{ return b->services->runtime->ops.write(b->services->runtime->ops.context,at,in,bytes); }
/* A driver routine (DriverEntry, AddDevice) in the host: -EAGAIN, 1 with its status, -EIO. */
static int routine_step(struct ndis_bus *b,uint64_t now,uint32_t routine,unsigned argc,const uint32_t *args,
                        const char *hang,uint32_t *status)
{
    if(!b->calling) {
        if(!b->ops.call(b->ops.context,routine,argc,args,&b->token)) return halt(b,"bus-call-queue",routine);
        b->calling=true;b->routine=routine;b->due=now+NDIS_BUS_CALL_US;
    }
    if(b->ops.result(b->ops.context,b->token,status)) { b->calling=false;return 1; }
    return now<b->due?-EAGAIN:halt(b,hang,b->routine);
}
/* One IopSynchronousCall IRP_MJ_PNP to device's stack with the location's
 * four Parameters words: -EAGAIN, 1 with its status and Information, -EIO. */
static int irp_call(struct ndis_bus *b,uint64_t now,uint32_t device,uint8_t minor,const uint32_t parameters[4],
                    uint32_t *status,uint32_t *information)
{
    struct ndis_nt_services *s=b->services;
    if(!b->calling && !b->irp_wait) {
        uint32_t routine=0,args[2];
        if(!ndis_nt_pnp_begin(s,device,0x1b,minor,parameters,&routine,args)) return halt(b,"bus-irp",0);
        if(!routine) {
            int r=ndis_nt_pnp_end(s,0,status,information);
            return r==1?1:halt(b,"bus-irp",0);
        }
        if(!b->ops.call(b->ops.context,routine,2,args,&b->token)) return halt(b,"bus-call-queue",routine);
        b->calling=true;b->routine=routine;b->due=now+NDIS_BUS_CALL_US;
    }
    if(b->calling) {
        uint32_t returned;
        if(!b->ops.result(b->ops.context,b->token,&returned))
            return now<b->due?-EAGAIN:halt(b,"bus-dispatch-hang",b->routine);
        b->calling=false;
        int r=ndis_nt_pnp_end(s,returned,status,information);
        if(r==1) return 1;
        if(r<0) return halt(b,"bus-irp",b->routine);
        b->irp_wait=true;b->due=now+NDIS_BUS_CALL_US;                 /* STATUS_PENDING: the completion is owed */
    }
    int r=ndis_nt_pnp_end(s,NDIS_NT_PENDING,status,information);
    if(r==1) { b->irp_wait=false;return 1; }
    if(r<0) return halt(b,"bus-irp",b->routine);
    return now<b->due?-EAGAIN:halt(b,"bus-irp-completion-hang",b->routine);
}
static int irp_step(struct ndis_bus *b,uint64_t now,uint32_t device,uint8_t minor,uint32_t parameter,
                    uint32_t *status,uint32_t *information)
{
    if(b->ops.net_pnp && (minor==MN_QUERY_REMOVE || minor==MN_CANCEL_REMOVE) && !b->net_notified) {
        int r=b->ops.net_pnp(b->ops.context,device,minor==MN_CANCEL_REMOVE,status);
        if(r!=1) return r;
        if(minor==MN_QUERY_REMOVE && NT_ERROR(*status)) { *information=0;return 1; }
        b->net_notified=true;
    }
    uint32_t parameters[4]={parameter,0,0,0};
    if(minor==MN_START) { parameters[0]=b->resources_raw;parameters[1]=b->resources_translated; }
    int r=irp_call(b,now,device,minor,parameters,status,information);
    if(r!=-EAGAIN) b->net_notified=false;
    return r;
}
static int fail(struct ndis_bus *b,const char *why,uint32_t status)
{ b->phase=NDIS_BUS_FAILED;b->reason=why;b->failure=status;return -ENODEV; }
int ndis_bus_start(struct ndis_bus *b,struct ndis_nt_services *s,const struct ndis_bus_ops *ops,
                   uint32_t driver,uint32_t path,uint32_t pdo,uint32_t raw,uint32_t translated)
{
    if(!b || !s || !s->runtime || !ops || !ops->call || !ops->result || !ops->live || !ops->stop || !ops->alloc || !ops->free ||
       !driver || !path || !pdo) return 0;
    /* Round 30: a new start on the same record reuses its table (cleared),
     * so the children's records stay where they were. */
    struct ndis_bus_child *child=b->child;uint32_t *removal=b->removal;
    unsigned capacity=b->capacity,removal_capacity=b->removal_capacity;
    /* Round 32: the driver and order tables are kept the same way (the
     * drivers registered for an earlier start are not). */
    struct ndis_bus_driver *drivers=b->drivers;unsigned *order=b->order;
    unsigned driver_capacity=b->driver_capacity,order_capacity=b->order_capacity;
    /* Round 33: and the removal's device list. */
    struct ndis_bus_target *targets=b->targets;unsigned target_capacity=b->target_capacity;
    memset(b,0,sizeof(*b));
    if(child) memset(child,0,capacity*sizeof(*child));
    b->child=child;b->capacity=capacity;b->removal=removal;b->removal_capacity=removal_capacity;
    b->drivers=drivers;b->driver_capacity=driver_capacity;b->order=order;b->order_capacity=order_capacity;
    b->targets=targets;b->target_capacity=target_capacity;
    b->services=s;b->ops=*ops;b->driver=driver;b->registry_path=path;b->pdo=pdo;
    b->resources_raw=raw;b->resources_translated=translated;b->phase=NDIS_BUS_ENTRY;b->resume=NDIS_BUS_ENUMERATED;return 1;
}
void ndis_bus_release(struct ndis_bus *b)
{
    if(!b || !b->ops.free) return;
    if(b->child) b->ops.free(b->ops.context,b->child,b->capacity*(unsigned)sizeof(*b->child));
    if(b->removal) b->ops.free(b->ops.context,b->removal,b->removal_capacity*4u);
    if(b->drivers) b->ops.free(b->ops.context,b->drivers,b->driver_capacity*(unsigned)sizeof(*b->drivers));
    if(b->order) b->ops.free(b->ops.context,b->order,b->order_capacity*(unsigned)sizeof(*b->order));
    if(b->targets) b->ops.free(b->ops.context,b->targets,b->target_capacity*(unsigned)sizeof(*b->targets));
    b->child=0;b->capacity=0;b->children=0;b->removal=0;b->removal_capacity=0;b->removals=0;
    b->drivers=0;b->driver_capacity=0;b->driver_count=0;b->order=0;b->order_capacity=0;b->orders=0;
    b->targets=0;b->target_capacity=0;b->target_count=0;
}
/* Round 30 (lead decision 5): room for n children; the table grows by
 * doubling, so its size follows what the bus driver reports. An allocation
 * failure is the PnP manager's pool exhaustion: a contained bus fault. */
static int children_reserve(struct ndis_bus *b,unsigned n)
{
    if(n<=b->capacity) return 1;
    unsigned capacity=b->capacity?b->capacity:4u;
    while(capacity<n) capacity*=2u;
    struct ndis_bus_child *c=b->ops.alloc(b->ops.context,capacity*(unsigned)sizeof(*c));
    if(!c) return halt(b,"bus-children-memory",0),0;
    memset(c,0,capacity*sizeof(*c));
    if(b->child) {
        memcpy(c,b->child,b->children*sizeof(*c));
        b->ops.free(b->ops.context,b->child,b->capacity*(unsigned)sizeof(*c));
    }
    b->child=c;b->capacity=capacity;return 1;
}
/* A DEVICE_RELATIONS's objects in a list sized by its own count (ops.alloc,
 * the caller frees it with relations_free); NULL with count 0 for none. */
static int relations_take(struct ndis_bus *b,uint32_t information,uint32_t **out,unsigned *count)
{
    *out=0;*count=0;unsigned n=0;
    if(!ndis_nt_pnp_relations_count(b->services,information,&n)) return 0;
    if(!n) return ndis_nt_pnp_relations(b->services,information,0,0,count);
    uint32_t *list=b->ops.alloc(b->ops.context,n*4u);
    if(!list) return halt(b,"bus-relations-memory",0),0;
    if(!ndis_nt_pnp_relations(b->services,information,list,n,count)) { b->ops.free(b->ops.context,list,n*4u);return 0; }
    *out=list;return 1;
}
static void relations_free(struct ndis_bus *b,uint32_t *list,unsigned count)
{ if(list) b->ops.free(b->ops.context,list,count*4u); }
/* fx-ndis round 32: the removal order of the whole tree (bus.h
 * ndis_bus_remove): each devnode after its descendants, siblings in their
 * order, the function's bus device (NDIS_BUS_NO_CHILD) last. Round 33: or
 * of devnode root's subtree alone, root last (ndis_bus_devnode_remove).
 * The list is sized by the tree (ops.alloc); 0 when it cannot be had. */
static int build_order(struct ndis_bus *b,unsigned root)
{
    const unsigned n=b->children+1u;
    if(n>b->order_capacity) {
        unsigned capacity=b->order_capacity?b->order_capacity:8u;
        while(capacity<n) capacity*=2u;
        unsigned *list=b->ops.alloc(b->ops.context,capacity*(unsigned)sizeof(*list));
        if(!list) return 0;
        if(b->order) b->ops.free(b->ops.context,b->order,b->order_capacity*(unsigned)sizeof(*b->order));
        b->order=list;b->order_capacity=capacity;
    }
    b->orders=0;
    unsigned k=root;
    for(unsigned guard=0;guard<=n;guard++) {
        for(unsigned f;(f=ndis_bus_first_child(b,k))!=NDIS_BUS_NO_CHILD;) k=f;        /* the deepest first descendant */
        for(;;) {
            if(b->orders>=n) return 1;
            b->order[b->orders++]=k;
            if(k==root) return 1;
            unsigned s=ndis_bus_next_sibling(b,k);
            if(s!=NDIS_BUS_NO_CHILD) { k=s;break; }
            k=ndis_bus_parent(b,k);
        }
    }
    return 1;
}
bool ndis_bus_in_subtree(const struct ndis_bus *b,unsigned k,unsigned root)
{
    if(!b || k>=b->children) return false;
    for(unsigned guard=0;guard<=b->children;guard++) { if(k==root) return true;if(k==NDIS_BUS_NO_CHILD) return false;k=ndis_bus_parent(b,k); }
    return false;
}
int ndis_bus_reenumerate(struct ndis_bus *b,unsigned keep)
{
    if(!b || b->phase!=NDIS_BUS_ENUMERATED || b->calling || b->irp_wait) return 0;
    b->keep=keep;b->first_new=b->children;b->at=0;b->step=0;b->renum=0;b->phase=NDIS_BUS_REENUMERATE;return 1;
}
int ndis_bus_remove(struct ndis_bus *b)
{
    if(!b || (b->phase!=NDIS_BUS_ENUMERATED && b->phase!=NDIS_BUS_FAILED && b->phase!=NDIS_BUS_VETOED) || b->calling || b->irp_wait ||
       !build_order(b,NDIS_BUS_NO_CHILD)) return 0;
    b->phase=NDIS_BUS_QUERY_REMOVE;b->at=0;b->step=0;b->queried=0;b->failure=0;b->reason=0;
    b->target_count=0;b->target_at=0;b->subtree=0;b->subtree_result=0;b->escalate=false;
    b->net_child=0;b->net_halt_wanted=b->net_halted=b->net_removed=false;return 1;
}
int ndis_bus_devnode_remove(struct ndis_bus *b,unsigned k)
{
    if(!b || b->phase!=NDIS_BUS_ENUMERATED || b->calling || b->irp_wait || b->walking || k>=b->children) return 0;
    const struct ndis_bus_child *c=&b->child[k];
    if(c->removed || c->gone || c->stack_removed || !c->pdo || !build_order(b,k)) return 0;
    b->phase=NDIS_BUS_QUERY_REMOVE;b->at=0;b->step=0;b->queried=0;b->failure=0;b->reason=0;
    b->target_count=0;b->target_at=0;b->subtree=k+1u;b->subtree_result=0;b->escalate=false;
    b->net_halt_wanted=b->net_halted=b->net_removed=false;return 1;
}
int ndis_bus_net_halted(struct ndis_bus *b)
{
    if(!b || !b->net_child || !b->net_halt_wanted || b->net_halted) return 0;
    b->net_halted=true;return 1;
}
int ndis_bus_add_driver(struct ndis_bus *b,const char *matching_id,uint32_t image_start,uint32_t image_size,uint32_t entry,
                        const char *service,const char *name)
{
    if(!b || !b->ops.alloc || !b->ops.free || !matching_id || !matching_id[0] || strlen(matching_id)>=NDIS_BUS_ID_BYTES ||
       !service || !service[0] || strlen(service)>63 || !entry || !image_size || entry-image_start>=image_size) return -1;
    if(b->driver_count==b->driver_capacity) {
        unsigned capacity=b->driver_capacity?b->driver_capacity*2u:2u;
        struct ndis_bus_driver *list=b->ops.alloc(b->ops.context,capacity*(unsigned)sizeof(*list));
        if(!list) return -1;
        memset(list,0,capacity*sizeof(*list));
        if(b->drivers) {
            memcpy(list,b->drivers,b->driver_count*sizeof(*list));
            b->ops.free(b->ops.context,b->drivers,b->driver_capacity*(unsigned)sizeof(*list));
        }
        b->drivers=list;b->driver_capacity=capacity;
    }
    struct ndis_bus_driver *d=&b->drivers[b->driver_count];
    memset(d,0,sizeof(*d));
    memcpy(d->matching_id,matching_id,strlen(matching_id)+1);memcpy(d->service,service,strlen(service)+1);
    if(name) { size_t n=strlen(name);if(n>=sizeof(d->name)) n=sizeof(d->name)-1u;memcpy(d->name,name,n);d->name[n]=0; }
    d->image_start=image_start;d->image_size=image_size;d->entry=entry;d->state=NDIS_BUS_DRIVER_LOADED;
    return (int)b->driver_count++;
}
/* The removal's device order (b->order, build_order): the devnodes not
 * removed, then the bus device (NDIS_BUS_NO_CHILD). */
static unsigned order_at(const struct ndis_bus *b,unsigned position)
{ return position<b->orders?b->order[position]:NDIS_BUS_NO_CHILD; }
static bool next_device_skip(struct ndis_bus *b,unsigned limit,bool skip_gone)
{
    /* Round 28: a child whose stack a queued removal removed gets no IRP
     * again; a gone child gets no QUERY_REMOVE or CANCEL_REMOVE (forced). */
    for(;b->at<b->orders && b->at<limit;b->at++) {
        const unsigned k=b->order[b->at];
        if(k==NDIS_BUS_NO_CHILD) break;
        const struct ndis_bus_child *c=&b->child[k];
        if(!c->removed && !c->stack_removed && c->pdo && !(skip_gone && c->gone)) break;
    }
    return b->at<limit && b->at<b->orders;
}
static bool next_device(struct ndis_bus *b,unsigned limit) { return next_device_skip(b,limit,false); }
static uint32_t device_at(const struct ndis_bus *b)
{ const unsigned k=order_at(b,b->at);return k==NDIS_BUS_NO_CHILD?b->pdo:b->child[k].pdo; }
/* A devnode's removed stack: its function driver, when a child bus's, has
 * one device less (the driver unloads with the bus: bus.h). */
static void stack_gone(struct ndis_bus *b,struct ndis_bus_child *c)
{
    if(c->driver && c->added && c->driver<=b->driver_count && b->drivers[c->driver-1u].devices) b->drivers[c->driver-1u].devices--;
    c->added=false;
}
/* DEVICE_CAPABILITIES for IRP_MN_QUERY_CAPABILITIES as ReactOS
 * IopQueryDeviceCapabilities prepares it: Size 0x40, Version 1, Address and
 * UINumber -1. */
static bool capabilities_block(struct ndis_bus *b)
{
    if(!b->capabilities_block && !(b->capabilities_block=ndis_nt_pool(b->services->runtime,0,0x40,0x50614342u))) return false; /* 'BCaP' */
    uint8_t c[0x40]={0};c[0]=0x40;c[2]=1;memset(c+8,0xff,8);
    return wr(b,b->capabilities_block,c,sizeof(c));
}
/* A block the driver returned (driver pool): copied into out (at most
 * capacity bytes; a larger one is dropped) and freed. 1, or -EIO. */
static int take(struct ndis_bus *b,uint32_t information,void *out,uint32_t capacity,uint32_t *bytes)
{
    *bytes=0;
    int r=ndis_nt_pnp_take(b->services,information,out,capacity,bytes);
    if(!r || !b->ops.live(b->ops.context)) return -EIO;
    if(r==2) *bytes=0;
    return 1;
}
/* PiInitializeDevNode's order for one child (round 25: the IDs; round 26:
 * the device texts, bus information, boot configuration, requirements). */
enum { Q_DEVICE_ID,Q_CAPABILITIES,Q_INSTANCE_ID,Q_HARDWARE_IDS,Q_COMPATIBLE_IDS,Q_DESCRIPTION,Q_LOCATION,
       Q_BUS_INFORMATION,Q_RESOURCES,Q_REQUIREMENTS,Q_STEPS };
static int child_step(struct ndis_bus *b,uint64_t now)
{
    static const uint8_t ids[5]={NDIS_NT_PNP_DEVICE_ID,0,NDIS_NT_PNP_INSTANCE_ID,NDIS_NT_PNP_HARDWARE_IDS,NDIS_NT_PNP_COMPATIBLE_IDS};
    struct ndis_bus_child *c=&b->child[b->at];
    const unsigned step=b->step;uint32_t status=0,information=0;int r;
    if(step==Q_CAPABILITIES) {
        if(!b->calling && !b->irp_wait && !capabilities_block(b)) return halt(b,"bus-capabilities-pool",0);
        if((r=irp_step(b,now,c->pdo,MN_CAPABILITIES,b->capabilities_block,&status,&information))!=1) return r;
        if(!NT_ERROR(status)) {
            c->capabilities_ok=rd(b,b->capabilities_block+4,&c->capabilities,4) && rd(b,b->capabilities_block+8,&c->address,4);
            if(!c->capabilities_ok) return halt(b,"bus-capabilities",0);
            c->address_ok=c->address!=0xffffffffu;
        }
    } else if(step<=Q_COMPATIBLE_IDS) {
        const uint8_t what=ids[step];
        if((r=irp_step(b,now,c->pdo,MN_QUERY_ID,what,&status,&information))!=1) return r;
        if(!NT_ERROR(status) && information) {
            char *out=what==NDIS_NT_PNP_DEVICE_ID?c->device_id:what==NDIS_NT_PNP_INSTANCE_ID?c->instance_id:
                      what==NDIS_NT_PNP_HARDWARE_IDS?c->hardware_ids:c->compatible_ids;
            int ok=ndis_nt_pnp_id(b->services,information,what,out,NDIS_BUS_ID_BYTES);
            if(!b->ops.live(b->ops.context)) return -EIO;
            if(!ok) out[0]=out[1]=0;
            if(what==NDIS_NT_PNP_DEVICE_ID) c->device_ok=ok;
            else if(what==NDIS_NT_PNP_INSTANCE_ID) c->instance_ok=ok;
            else if(what==NDIS_NT_PNP_HARDWARE_IDS) c->hardware_ok=ok;
            else c->compatible_ok=ok;
        }
    } else if(step==Q_DESCRIPTION || step==Q_LOCATION) {
        /* IRP_MN_QUERY_DEVICE_TEXT: DeviceTextType, LocaleId. */
        const uint32_t parameters[4]={step==Q_DESCRIPTION?0u:1u,b->locale?b->locale:NDIS_BUS_LOCALE,0,0};
        if((r=irp_call(b,now,c->pdo,MN_TEXT,parameters,&status,&information))!=1) return r;
        uint16_t *out=step==Q_DESCRIPTION?c->description:c->location;
        out[0]=0;
        if(!NT_ERROR(status) && information) {
            uint16_t text[256];uint32_t bytes;
            if(take(b,information,text,sizeof(text),&bytes)<0) return -EIO;
            unsigned n=0;
            while(n+1<NDIS_BUS_TEXT && 2u*(n+1u)<=bytes && text[n]) { out[n]=text[n];n++; }
            out[n]=0;
        }
    } else if(step==Q_BUS_INFORMATION) {
        if((r=irp_step(b,now,c->pdo,MN_BUS_INFORMATION,0,&status,&information))!=1) return r;
        if(!NT_ERROR(status) && information) {
            uint8_t info[64];uint32_t bytes;                            /* PNP_BUS_INFORMATION: GUID, LegacyBusType, BusNumber */
            if(take(b,information,info,sizeof(info),&bytes)<0) return -EIO;
            if(bytes>=24) { c->bus_info_ok=true;memcpy(c->bus_guid,info,16);memcpy(&c->legacy_bus,info+16,4);memcpy(&c->bus_number,info+20,4); }
        }
    } else {
        const bool boot=step==Q_RESOURCES;
        if((r=irp_step(b,now,c->pdo,boot?MN_RESOURCES:MN_REQUIREMENTS,0,&status,&information))!=1) return r;
        uint8_t *out=boot?c->boot:c->requirements;uint32_t *bytes=boot?&c->boot_bytes:&c->requirements_bytes;
        *bytes=0;
        if(!NT_ERROR(status) && information) {
            if(take(b,information,out,NDIS_PNP_LIST_BYTES,bytes)<0) return -EIO;
            /* A malformed list is the driver's error: no boot configuration
             * (ReactOS checks the conflict, not the shape); requirements are
             * validated at assignment, where a malformed list is a conflict. */
            uint32_t size=0;                                            /* the list's own size, not the block's */
            if(boot) *bytes=*bytes && ndis_pnp_cm_valid(out,*bytes,&size)?size:0;
            else if(*bytes>=4) { memcpy(&size,out,4);if(size>=4 && size<=*bytes) *bytes=size; }
        }
    }
    if(++b->step==Q_STEPS) { b->step=0;b->at++; }
    return 1;
}
/* The child's assignment lists into host pool (NULL when none). */
static int child_lists(struct ndis_bus *b,struct ndis_bus_child *c,const uint8_t *raw,const uint8_t *translated,uint32_t bytes)
{
    c->raw=c->translated=0;c->resource_bytes=bytes;
    if(!bytes) return 1;
    c->raw=ndis_nt_pool(b->services->runtime,0,bytes,0x73657250u);                   /* 'Pres' */
    c->translated=c->raw?ndis_nt_pool(b->services->runtime,0,bytes,0x73657250u):0;
    if(!c->raw || !c->translated) return halt(b,"bus-resource-pool",0);
    return wr(b,c->raw,raw,bytes) && wr(b,c->translated,translated,bytes)?1:halt(b,"bus-resource-pool",0);
}
static void child_free(struct ndis_bus *b,struct ndis_bus_child *c)
{
    if(c->raw) (void)ndis_nt_free(b->services->runtime,c->raw);
    if(c->translated) (void)ndis_nt_free(b->services->runtime,c->translated);
    c->raw=c->translated=0;
}
int ndis_bus_child_start(struct ndis_bus *b,unsigned index,const struct ndis_pnp_function *f)
{
    if(!b || !f || b->phase!=NDIS_BUS_ENUMERATED || index>=b->children || b->calling || b->irp_wait) return 0;
    struct ndis_bus_child *c=&b->child[index];
    if(!c->pdo || c->removed || c->stack_removed || c->started || c->raw) return 0;
    b->function=*f;b->starting=index;b->filter_list=0;c->problem=0;c->problem_reason=0;
    b->resume=NDIS_BUS_ENUMERATED;b->phase=NDIS_BUS_CHILD_FILTER;return 1;
}
/* IopFilterResourceRequirements then IopAssignDeviceResources. 1 when the
 * child goes on to START, 0 with a problem recorded, -EAGAIN, -EIO. */
static int child_filter(struct ndis_bus *b,uint64_t now)
{
    struct ndis_bus_child *c=&b->child[b->starting];
    if(!b->calling && !b->irp_wait && c->requirements_bytes && !b->filter_list) {
        b->filter_list=ndis_nt_pool(b->services->runtime,0,c->requirements_bytes,0x71655250u);   /* 'PReq' */
        if(!b->filter_list || !wr(b,b->filter_list,c->requirements,c->requirements_bytes)) return halt(b,"bus-filter-pool",0);
    }
    uint32_t status=0,information=0,parameters[4]={b->filter_list,0,0,0};
    int r=irp_call(b,now,c->pdo,MN_FILTER,parameters,&status,&information);
    if(r!=1) return r;
    /* Round 27: a list the driver allocated after freeing the one it was
     * given may reuse its address; the pool block's tag tells them apart
     * (ours is 'PReq', a driver's block carries the driver's tag). */
    const struct ndis_nt_allocation *given=information && information==b->filter_list?
        ndis_nt_allocation_at(b->services->runtime,information):0;
    const bool replaced=information && (information!=b->filter_list || !given || given->tag!=0x71655250u);
    if(!NT_ERROR(status) && replaced) {
        /* A new list; the driver freed the one it was given (Microsoft
         * IRP_MN_FILTER_RESOURCE_REQUIREMENTS, "Operation"). */
        b->filter_list=0;
        if(take(b,information,c->requirements,NDIS_PNP_LIST_BYTES,&c->requirements_bytes)<0) return -EIO;
        uint32_t size=0;
        if(c->requirements_bytes>=4) { memcpy(&size,c->requirements,4);if(size>=4 && size<=c->requirements_bytes) c->requirements_bytes=size; }
    } else if(NT_ERROR(status) && status!=0xc00000bbu) {
        c->problem=NDIS_PNP_PROBLEM_NORMAL_CONFLICT;c->problem_reason="filter-failed";
    } else if(!NT_ERROR(status) && information==b->filter_list && b->filter_list &&
              !rd(b,b->filter_list,c->requirements,c->requirements_bytes)) return halt(b,"bus-filter-read",0); /* modified in place */
    if(b->filter_list && !ndis_nt_free(b->services->runtime,b->filter_list)) return halt(b,"bus-filter-free",0);
    b->filter_list=0;
    if(c->problem) return 0;
    static uint8_t raw[NDIS_PNP_LIST_BYTES],translated[NDIS_PNP_LIST_BYTES];   /* the PnP worker assigns one device at a time */
    uint32_t bytes=0;const char *why=0;
    if(!ndis_pnp_assign(&b->function,c->boot_bytes?c->boot:0,c->boot_bytes,c->requirements_bytes?c->requirements:0,
                        c->requirements_bytes,raw,translated,sizeof(raw),&bytes,&c->problem,&why)) {
        c->problem_reason=why;return 0;
    }
    return child_lists(b,c,raw,translated,bytes)==1?1:-EIO;
}
/* fx-ndis round 27: PiStartDeviceFinal (ReactOS 0.4.15 ntoskrnl/io/pnpmgr/
 * devaction.c) after a successful START: IRP_MN_QUERY_CAPABILITIES
 * (IopQueryDeviceCapabilities; a failure is only logged), then
 * PiUpdateDeviceState's IRP_MN_QUERY_PNP_DEVICE_STATE (a failure leaves
 * the state unchanged), then, the devnode being marked DNF_REENUMERATE,
 * the started device's BusRelations (PiDevNodeStateMachine,
 * DeviceNodeStarted). The bus device takes its BusRelations in
 * NDIS_BUS_RELATIONS; a child's grandchildren are counted and released.
 * Steps: 0 capabilities, 1 device state, 2 relations (children only).
 * 1 when the pass ended, -EAGAIN, -EIO. */
static int post_step(struct ndis_bus *b,uint64_t now,uint32_t device,struct ndis_bus_child *c)
{
    uint32_t status=0,information=0;int r;
    if(b->step==0) {
        if(!b->calling && !b->irp_wait && !capabilities_block(b)) return halt(b,"bus-capabilities-pool",0);
        if((r=irp_step(b,now,device,MN_CAPABILITIES,b->capabilities_block,&status,&information))!=1) return r;
        if(!NT_ERROR(status)) {
            uint32_t flags=0,address=0;
            if(!rd(b,b->capabilities_block+4,&flags,4) || !rd(b,b->capabilities_block+8,&address,4)) return halt(b,"bus-capabilities",0);
            if(c) { c->capabilities=flags;c->capabilities_ok=true;c->address=address;c->address_ok=address!=0xffffffffu; }
            else { b->capabilities=flags;b->capabilities_ok=true; }
        }
        b->step=1;return -EAGAIN;
    }
    if(b->step==1) {
        if((r=irp_step(b,now,device,MN_DEVICE_STATE,0,&status,&information))!=1) return r;
        if(!NT_ERROR(status)) {
            if(c) { c->device_state=information;c->state_ok=true; } else { b->device_state=information;b->state_ok=true; }
        }
        /* Round 32: a child bus's BusRelations make devnodes in the walk
         * (DeviceNodeStarted, DNF_REENUMERATE), not here. */
        b->step=c && !c->driver?2:3;return b->step==2?-EAGAIN:1;
    }
    if(b->step==2) {
        if((r=irp_step(b,now,device,MN_RELATIONS,0,&status,&information))!=1) return r;
        uint32_t *pdos=0;unsigned count=0;
        if(!NT_ERROR(status) && !relations_take(b,information,&pdos,&count)) return -EIO;
        for(unsigned i=0;i<count;i++) if(!ndis_nt_pnp_release(b->services,pdos[i])) { relations_free(b,pdos,count);return -EIO; }
        relations_free(b,pdos,count);
        c->grandchildren=count;b->step=3;return 1;
    }
    return 1;
}
/* The problem a device state gives a started device (PiUpdateDeviceState):
 * DISABLED CM_PROB_HARDWARE_DISABLED, REMOVED CM_PROB_DEVICE_NOT_THERE,
 * FAILED (without RESOURCE_REQUIREMENTS_CHANGED) CM_PROB_FAILED_POST_START. */
static uint32_t state_problem(uint32_t state)
{
    if(state&(NDIS_PNP_DEVICE_REMOVED|NDIS_PNP_DEVICE_DISABLED))
        return state&NDIS_PNP_DEVICE_DISABLED?NDIS_PNP_PROBLEM_HARDWARE_DISABLED:NDIS_PNP_PROBLEM_DEVICE_NOT_THERE;
    if(state&NDIS_PNP_DEVICE_RESOURCE_REQUIREMENTS_CHANGED) return 0;
    return state&NDIS_PNP_DEVICE_FAILED?NDIS_PNP_PROBLEM_FAILED_POST_START:0;
}
/* Round 28 (lead decision 3): the queued removal of the started child
 * b->starting after a post-start problem (bus.h). Steps: 0 QUERY_REMOVE to
 * the child, 1 its RemovalRelations, 2 QUERY_REMOVE to each relation, 3
 * CANCEL_REMOVE to the relations queried, 4 CANCEL_REMOVE to the child,
 * 5 REMOVE to each relation, 6 REMOVE to the child. 1 when it ended (the
 * child's stack removed, or kept with removal_vetoed), -EAGAIN, -EIO. */
enum { RQ_QUERY,RQ_RELATIONS,RQ_QUERY_RELATION,RQ_CANCEL_RELATIONS,RQ_CANCEL,RQ_REMOVE_RELATIONS,RQ_REMOVE };
static int release_relations(struct ndis_bus *b)
{
    for(unsigned i=0;i<b->removals;i++) if(b->removal[i] && !ndis_nt_pnp_release(b->services,b->removal[i])) return 0;
    b->removals=0;return 1;
}
static int queued_removal(struct ndis_bus *b,uint64_t now)
{
    struct ndis_bus_child *c=&b->child[b->starting];
    uint32_t status=0,information=0;int r;
    for(;;) switch(b->step) {
    case RQ_QUERY:
        /* IopPrepareDeviceForRemoval: "Removal not allowed" for a device
         * that is not disableable; no IRP, the stack stays. */
        if(c->state_ok && (c->device_state&NDIS_PNP_DEVICE_NOT_DISABLEABLE)) { c->removal_vetoed=true;return 1; }
        if((r=irp_step(b,now,c->pdo,MN_QUERY_REMOVE,0,&status,&information))!=1) return r;
        b->step=NT_ERROR(status)?RQ_CANCEL:RQ_RELATIONS;break;
    case RQ_RELATIONS: {
        if((r=irp_step(b,now,c->pdo,MN_RELATIONS,3,&status,&information))!=1) return r;   /* RemovalRelations */
        unsigned count=0,n=0;
        if(!NT_ERROR(status)) {
            if(!ndis_nt_pnp_relations_count(b->services,information,&n)) return -EIO;
            if(n>b->removal_capacity) {                                   /* round 30: sized by the report */
                uint32_t *list=b->ops.alloc(b->ops.context,n*4u);
                if(!list) return halt(b,"bus-relations-memory",0);
                if(b->removal) b->ops.free(b->ops.context,b->removal,b->removal_capacity*4u);
                b->removal=list;b->removal_capacity=n;
            }
            if(!ndis_nt_pnp_relations(b->services,information,b->removal,b->removal_capacity,&count)) return -EIO;
        }
        b->removals=NT_ERROR(status)?0:count;c->removal_relations=b->removals;b->removal_at=0;
        b->step=RQ_QUERY_RELATION;break;
    }
    case RQ_QUERY_RELATION:
        if(b->removal_at>=b->removals) { b->removal_at=0;b->step=RQ_REMOVE_RELATIONS;break; }
        if((r=irp_step(b,now,b->removal[b->removal_at],MN_QUERY_REMOVE,0,&status,&information))!=1) return r;
        if(NT_ERROR(status)) { b->removal_queried=b->removal_at+1;b->removal_at=0;b->step=RQ_CANCEL_RELATIONS;break; }
        b->removal_at++;break;
    case RQ_CANCEL_RELATIONS:
        if(b->removal_at>=b->removal_queried) {
            if(!release_relations(b)) return -EIO;
            b->step=RQ_CANCEL;break;
        }
        if((r=irp_step(b,now,b->removal[b->removal_at],MN_CANCEL_REMOVE,0,&status,&information))!=1) return r;
        b->removal_at++;break;
    case RQ_CANCEL:
        if((r=irp_step(b,now,c->pdo,MN_CANCEL_REMOVE,0,&status,&information))!=1) return r;
        c->removal_vetoed=true;return 1;
    case RQ_REMOVE_RELATIONS:
        if(b->removal_at>=b->removals) { b->removals=0;b->step=RQ_REMOVE;break; }
        if((r=irp_step(b,now,b->removal[b->removal_at],MN_REMOVE,0,&status,&information))!=1) return r;
        if(!ndis_nt_pnp_release(b->services,b->removal[b->removal_at])) return -EIO;   /* IopSendRemoveDevice's dereference */
        b->removal[b->removal_at++]=0;break;
    case RQ_REMOVE: {
        if((r=irp_step(b,now,c->pdo,MN_REMOVE,0,&status,&information))!=1) return r;
        /* NDIS left the stack on REMOVE (its FDO detached); the devnode is
         * DeviceNodeRemoved and its reference goes. */
        struct ndis_nt_runtime *rt=b->services->runtime;
        if(rt->device_child==c->pdo) {
            memset(&b->services->child,0,sizeof(b->services->child));
            if(!ndis_nt_pnp_child_bind(b->services,0)) return -EIO;
        }
        c->stack_removed=true;c->started=false;child_free(b,c);stack_gone(b,c);
        /* Round 33 (agent B): a child bus's devnode keeps its PDO reference
         * for a later driver (bus.h pdo_held); the network child's goes. */
        if(c->driver) { c->pdo_held=true;return 1; }
        if(!ndis_nt_pnp_release(b->services,c->pdo)) return -EIO;
        return 1;
    }
    default: return -EIO;
    }
}
/* ---- fx-ndis round 32: the devnode tree ----------------------------------
 * ReactOS 0.4.15 ntoskrnl/io/pnpmgr/devaction.c (build/codex/r25/reactos/):
 * PiEnumerateDevice makes a devnode for each PDO of a bus's BusRelations
 * that has none (PipAllocateDeviceNode, PiInsertDevNode: the bus's last
 * child) and only marks a PDO that has one; PiDevNodeStateMachine walks the
 * tree depth first, each devnode as far as it goes (PiInitializeDevNode,
 * PiCallDriverAddDevice, IopAssignDeviceResources, PiIrpStartDevice,
 * PiStartDeviceFinal, BusRelations, PiEnumerateDevice) before its first
 * child, then its siblings. Microsoft "Device Tree": a bus device is
 * configured before any of its child devices. */
/* The devnode whose (not removed) PDO this is, or -1. */
static int devnode_of(const struct ndis_bus *b,uint32_t pdo)
{
    for(unsigned k=0;k<b->children;k++) if(!b->child[k].removed && b->child[k].pdo==pdo) return (int)k;
    return -1;
}
/* An object attached above a devnode's PDO (or the function's PDO): an FDO
 * or filter. A bus reporting one is a driver error Windows stops on
 * (PNP_DETECTED_FATAL_ERROR 0xCA, 2: "Invalid PDO", ReactOS pnpmgr.c
 * IopIsValidPhysicalDeviceObject); here it is a contained fault. */
static bool stacked(struct ndis_bus *b,uint32_t object)
{
    for(unsigned k=0;k<=b->children;k++) {
        uint32_t at=k<b->children?(b->child[k].removed || b->child[k].stack_removed?0:b->child[k].pdo):b->pdo;
        for(unsigned level=0;at && level<8u;level++) {
            uint32_t above=0;
            if(!rd(b,at+0x10,&above,4)) return false;
            if(above && above==object) return true;
            at=above;
        }
    }
    return false;
}
/* Whether devnode k lies below devnode up. */
static bool below(const struct ndis_bus *b,unsigned k,unsigned up)
{
    for(unsigned guard=0;k!=NDIS_BUS_NO_CHILD && guard<=b->children;guard++) { k=ndis_bus_parent(b,k);if(k==up) return true; }
    return false;
}
/* PiEnumerateDevice's half for the bus device owner (NDIS_BUS_NO_CHILD: the
 * function's): a PDO with a devnode below owner is reported again; one
 * with a devnode elsewhere (the reporting device itself, an ancestor,
 * another branch) gets no second devnode (b->foreign counts them: ReactOS
 * "Mark it as enumerated"); its extra reference goes in both cases. A new
 * PDO becomes owner's last child (the table grows by what the bus
 * reports, round 30). 1, or -EIO. */
static int adopt(struct ndis_bus *b,unsigned owner,const uint32_t *pdos,unsigned count)
{
    for(unsigned i=0;i<count;i++) {
        const int k=devnode_of(b,pdos[i]);
        if(k>=0) {
            if(ndis_bus_parent(b,(unsigned)k)==owner) b->child[k].reported=true;
            else b->foreign++;
            if(!ndis_nt_pnp_release(b->services,pdos[i])) return -EIO;
            continue;
        }
        if(pdos[i]==b->pdo || stacked(b,pdos[i])) return halt(b,"bus-relations-not-pdo",0);
        if(!children_reserve(b,b->children+1u)) return -EIO;
        struct ndis_bus_child *c=&b->child[b->children++];
        memset(c,0,sizeof(*c));c->pdo=pdos[i];c->reported=true;
        c->parent=owner==NDIS_BUS_NO_CHILD?0u:owner+1u;c->depth=owner==NDIS_BUS_NO_CHILD?1u:b->child[owner].depth+1u;
    }
    return 1;
}
/* A devnode the bus no longer reports, and every devnode below it: gone
 * (DNF_DEVICE_GONE). A stack a queued removal already took away gets no
 * IRP; its devnode goes at once. */
static void mark_gone(struct ndis_bus *b,unsigned top)
{
    for(unsigned k=top;k<b->children;k++) {
        struct ndis_bus_child *c=&b->child[k];
        if((k!=top && !below(b,k,top)) || c->removed || c->gone) continue;
        c->gone=true;
        if(c->stack_removed) {
            c->removed=true;c->problem=NDIS_PNP_PROBLEM_DEVICE_NOT_THERE;
            if(c->pdo_held) { c->pdo_held=false;(void)ndis_nt_pnp_release(b->services,c->pdo); }   /* round 33 */
        }
    }
}
/* The child bus driver for devnode c: the registered bus package Windows'
 * driver selection picks (round 33, ndis_bus_better: the best identifier
 * score, then the newest DriverVer date, then the highest version, the
 * first registered on a full tie); 0 when none matches. A retiring or
 * retired driver matches nothing (bus.h ndis_bus_host_driver_remove). */
static unsigned driver_for(const struct ndis_bus *b,const struct ndis_bus_child *c,uint32_t *best)
{
    unsigned found=0;*best=NDIS_BUS_NO_MATCH;
    for(unsigned d=0;d<b->driver_count;d++) {
        const struct ndis_bus_driver *v=&b->drivers[d];
        if(v->retiring || v->state==NDIS_BUS_DRIVER_RETIRED || v->state==NDIS_BUS_DRIVER_UNLOADED) continue;
        const char *model[1]={v->matching_id};
        const uint32_t score=ndis_bus_id_score(c->hardware_ok?c->hardware_ids:0,c->compatible_ok?c->compatible_ids:0,model,1);
        if(score==NDIS_BUS_NO_MATCH) continue;
        if(!found || ndis_bus_better(score,v->date,v->version,*best,b->drivers[found-1u].date,b->drivers[found-1u].version)>0) {
            *best=score;found=d+1u;
        }
    }
    return found;
}
/* The walk's steps on one devnode. */
enum { W_MATCH,W_ENTRY,W_ADD,W_START,W_STARTED,W_RELATIONS,W_NEXT };
static int walk_problem(struct ndis_bus *b,struct ndis_bus_child *c,uint32_t problem,const char *why,uint32_t status)
{ c->problem=problem;c->problem_reason=why;c->failure_status=status;b->walk_step=W_NEXT;return 1; }
/* PiDevNodeStateMachine over the devnodes a bus package drives (round 32):
 * 1 to go on (the phase may have changed: a child start or queued removal
 * returns here through b->resume, an enumeration through NDIS_BUS_CHILD),
 * -EAGAIN while a routine or IRP is outstanding, -EIO. The walk ends in
 * NDIS_BUS_ENUMERATED. */
static int subtree_step(struct ndis_bus *b,uint64_t now)
{
    if(!b->walking) { b->walking=true;b->walk=ndis_bus_preorder_next(b,NDIS_BUS_NO_CHILD);b->walk_step=W_MATCH; }
    for(;;) {
        if(b->walk==NDIS_BUS_NO_CHILD || b->walk>=b->children) {
            b->walking=false;b->resume=NDIS_BUS_ENUMERATED;b->phase=NDIS_BUS_ENUMERATED;return 1;
        }
        struct ndis_bus_child *c=&b->child[b->walk];
        uint32_t status=0,information=0;int r;
        switch(b->walk_step) {
        case W_MATCH: {
            /* Devices with problems are skipped (PiDevNodeStateMachine); a
             * devnode already driven, or no bus package matching it, too. */
            if(c->removed || c->gone || c->stack_removed || c->problem || c->added || c->started || c->driver || !c->pdo) {
                b->walk_step=W_NEXT;break;
            }
            uint32_t score;const unsigned d=driver_for(b,c,&score);
            if(!d) { b->walk_step=W_NEXT;break; }
            if(b->exclude && b->exclude[0]) {
                /* Round 33 (decision 3b): the network package and the bus
                 * package compete as Windows' driver selection ranks them
                 * (bus.h ndis_bus_better); INF enumeration order breaks a full
                 * tie. Never code 28 for both. */
                const char *model[1]={b->exclude};
                const uint32_t net=ndis_bus_id_score(c->hardware_ok?c->hardware_ids:0,c->compatible_ok?c->compatible_ids:0,model,1);
                const struct ndis_bus_driver *v=&b->drivers[d-1u];
                const int better=ndis_bus_better(net,b->exclude_date,b->exclude_version,score,v->date,v->version);
                if(net!=NDIS_BUS_NO_MATCH && (better>0 || (!better && v->net_precedes))) {
                    b->walk_step=W_NEXT;break;                                 /* the network package's device */
                }
            }
            c->driver=d;b->walk_step=W_ENTRY;break;
        }
        case W_ENTRY: {
            /* PiCallDriverAddDevice loads the driver once (IopInitialize
             * DriverModule: DriverEntry(DriverObject, RegistryPath)); a
             * failure is the devnode's CM_PROB_FAILED_DRIVER_ENTRY (the
             * image is not entered again in this host: bus.h). */
            struct ndis_bus_driver *d=&b->drivers[c->driver-1u];
            if(d->state==NDIS_BUS_DRIVER_ENTERED) { b->walk_step=W_ADD;break; }
            if(d->state!=NDIS_BUS_DRIVER_LOADED)
                return walk_problem(b,c,NDIS_PNP_PROBLEM_FAILED_DRIVER_ENTRY,"driver-entry-failed",d->failure);
            if(!b->calling && !d->object) {
                static const char prefix[]="\\Registry\\Machine\\System\\CurrentControlSet\\Services\\";
                const uint32_t units=(uint32_t)(sizeof(prefix)-1u+strlen(d->service));
                d->object=ndis_nt_driver_create(b->services,d->image_start,d->image_size,d->entry,d->service);
                d->path=d->object?ndis_nt_pool(b->services->runtime,0,8+(units+1u)*2u,0x7375424eu):0;   /* 'NBus' */
                if(!b->ops.live(b->ops.context)) return -EIO;
                if(!d->object || !d->path) { d->state=NDIS_BUS_DRIVER_FAILED;
                    return walk_problem(b,c,NDIS_PNP_PROBLEM_OUT_OF_MEMORY,"driver-load-failed",0xc000009au); }
                uint16_t text[128];
                for(uint32_t i=0;i<units;i++) text[i]=(uint8_t)(i<sizeof(prefix)-1u?prefix[i]:d->service[i-(sizeof(prefix)-1u)]);
                text[units]=0;
                struct ndis_nt_string string={(uint16_t)(units*2u),(uint16_t)((units+1u)*2u),d->path+8};
                if(!wr(b,d->path,&string,8) || !wr(b,d->path+8,text,(units+1u)*2u)) return halt(b,"bus-driver-path",0);
            }
            uint32_t init=0;const uint32_t args[2]={d->object,d->path};
            if(!b->calling && (!rd(b,d->object+0x2c,&init,4) || !init)) return halt(b,"bus-driver-init",0);
            if((r=routine_step(b,now,init,2,args,"bus-driver-entry-hang",&status))!=1) return r;
            if(NT_ERROR(status)) { d->state=NDIS_BUS_DRIVER_FAILED;d->failure=status;
                                   return walk_problem(b,c,NDIS_PNP_PROBLEM_FAILED_DRIVER_ENTRY,"driver-entry-failed",status); }
            d->state=NDIS_BUS_DRIVER_ENTERED;b->walk_step=W_ADD;break;
        }
        case W_ADD: {
            struct ndis_bus_driver *d=&b->drivers[c->driver-1u];
            uint32_t extension=0,add=0;const uint32_t args[2]={d->object,c->pdo};
            if(!b->calling) {
                if(!rd(b,d->object+0x18,&extension,4) || !extension || !rd(b,extension+4,&add,4)) return halt(b,"bus-driver-extension",0);
                if(!add) return walk_problem(b,c,NDIS_PNP_PROBLEM_FAILED_ADD,"no-add-device",0xc0000001u);
            } else add=b->routine;
            if((r=routine_step(b,now,add,2,args,"bus-add-device-hang",&status))!=1) return r;
            if(NT_ERROR(status)) {
                /* CM_PROB_FAILED_ADD, DeviceNodeAwaitingQueuedRemoval: the
                 * stack (the PDO, and anything attached) is removed. */
                c->problem=NDIS_PNP_PROBLEM_FAILED_ADD;c->problem_reason="add-device-failed";c->failure_status=status;
                b->starting=b->walk;b->step=0;b->removals=b->removal_at=b->removal_queried=0;
                b->resume=NDIS_BUS_SUBTREE;b->walk_step=W_NEXT;b->phase=NDIS_BUS_CHILD_REMOVAL;return 1;
            }
            c->added=true;d->devices++;b->walk_step=W_START;break;
        }
        case W_START:
            /* IopAssignDeviceResources and PiIrpStartDevice (the same
             * sequence as the network child's: ndis_bus_child_start), then
             * PiStartDeviceFinal; back in W_STARTED. */
            b->starting=b->walk;b->filter_list=0;c->problem=0;c->problem_reason=0;
            b->resume=NDIS_BUS_SUBTREE;b->walk_step=W_STARTED;b->phase=NDIS_BUS_CHILD_FILTER;return 1;
        case W_STARTED:
            b->resume=NDIS_BUS_ENUMERATED;
            b->walk_step=c->started && !c->problem && !c->stack_removed?W_RELATIONS:W_NEXT;break;
        case W_RELATIONS: {
            /* DeviceNodeStarted with DNF_REENUMERATE: BusRelations, then
             * PiEnumerateDevice; the new devnodes are initialized
             * (NDIS_BUS_CHILD) before the walk goes on to the first of them. */
            if((r=irp_step(b,now,c->pdo,MN_RELATIONS,0,&status,&information))!=1) return r;
            uint32_t *pdos=0;unsigned count=0;const unsigned first=b->children,owner=b->walk;
            if(!NT_ERROR(status) && !relations_take(b,information,&pdos,&count)) return -EIO;
            r=adopt(b,owner,pdos,count);relations_free(b,pdos,count);
            if(r!=1) return r;
            c=&b->child[owner];c->enumerated=true;c->grandchildren=b->children-first;
            b->walk_step=W_NEXT;
            if(b->children>first) { b->at=first;b->step=0;b->phase=NDIS_BUS_CHILD;return 1; }
            break;
        }
        default:
            b->walk=ndis_bus_preorder_next(b,b->walk);b->walk_step=W_MATCH;break;
        }
    }
}
/* Round 32 (agent H): whether a re-enumeration queries this bus device
 * (its PDO): 1 when every bus is queried, when the PDO was named, or when a
 * named device is stacked on it (a driver naming its FDO: AttachedDevice
 * chain, at most 8 deep); 0 otherwise; -1 after a contained fault. */
static int requery_wanted(struct ndis_bus *b,uint32_t pdo)
{
    if(b->requery_all) return 1;
    uint32_t device=pdo;
    for(unsigned depth=0;device && depth<8;depth++) {
        for(unsigned i=0;i<b->requeries && i<NDIS_NT_INVALIDATED;i++) if(b->requery[i]==device) return 1;
        if(!rd(b,device+0x10,&device,4)) return halt(b,"bus-requery-object",0),-1;
    }
    return 0;
}
/* ---- fx-ndis round 33 (decision 3a): the orderly removal (bus.h
 * ndis_bus_remove, ndis_bus_devnode_remove). Sources: Microsoft "Handling
 * an IRP_MN_QUERY_REMOVE_DEVICE Request", "Handling an
 * IRP_MN_CANCEL_REMOVE_DEVICE Request", "Handling an IRP_MN_REMOVE_DEVICE
 * Request", "IRP_MN_CANCEL_REMOVE_DEVICE", "IRP_MN_QUERY_DEVICE_RELATIONS"
 * (RemovalRelations); ReactOS 0.4.15 ntoskrnl/io/pnpmgr/devaction.c
 * IopPrepareDeviceForRemoval, IopQueryRemoveDeviceRelations,
 * IopCancelPrepareDeviceForRemoval, IopSendRemoveDeviceRelations. ---- */
static int target_add(struct ndis_bus *b,uint32_t object,unsigned owner,bool relation)
{
    if(b->target_count==b->target_capacity) {
        const unsigned capacity=b->target_capacity?b->target_capacity*2u:8u;
        struct ndis_bus_target *list=b->ops.alloc(b->ops.context,capacity*(unsigned)sizeof(*list));
        if(!list) return 0;
        memset(list,0,capacity*sizeof(*list));
        if(b->targets) {
            memcpy(list,b->targets,b->target_count*sizeof(*list));
            b->ops.free(b->ops.context,b->targets,b->target_capacity*(unsigned)sizeof(*list));
        }
        b->targets=list;b->target_capacity=capacity;
    }
    b->targets[b->target_count++]=(struct ndis_bus_target){object,owner,relation,false,false};
    return 1;
}
/* A device this removal holds already: one of its devices so far, or a
 * device of the removal order (a devnode, or the function's bus device). */
static bool in_removal(const struct ndis_bus *b,uint32_t object)
{
    for(unsigned i=0;i<b->target_count;i++) if(b->targets[i].object==object) return true;
    for(unsigned p=0;p<b->orders;p++) {
        const unsigned k=b->order[p];
        if(k==NDIS_BUS_NO_CHILD?object==b->pdo:(k<b->children && !b->child[k].removed && b->child[k].pdo==object)) return true;
    }
    return false;
}
/* The removal relations still held (not removed): their references go. */
static int targets_release(struct ndis_bus *b)
{
    for(unsigned i=0;i<b->target_count;i++) if(b->targets[i].relation && !b->targets[i].removed) {
        b->targets[i].removed=true;
        if(!ndis_nt_pnp_release(b->services,b->targets[i].object)) return 0;
    }
    b->target_count=0;b->target_at=0;return 1;
}
static int veto(struct ndis_bus *b,uint32_t status,const char *why)
{ b->failure=status;b->reason=why;b->target_at=b->target_count;b->step=0;b->phase=NDIS_BUS_CANCEL_REMOVE;return 1; }
enum { RM_DEVICE,RM_QUERY,RM_RELATIONS,RM_QUERY_RELATIONS };
static int removal_query(struct ndis_bus *b,uint64_t now)
{
    uint32_t status=0,information=0;int r;
    for(;;) switch(b->step) {
    case RM_DEVICE: {
        /* Round 28: a gone devnode is removed by force (no QUERY_REMOVE). */
        if(!next_device_skip(b,b->orders,true)) { b->phase=NDIS_BUS_REMOVE;b->at=0;b->step=0;b->target_at=0;return 1; }
        const unsigned k=order_at(b,b->at);
        /* An in-place removal of a device that is not disableable:
         * "Removal not allowed", no IRP (IopPrepareDeviceForRemoval). */
        if(b->subtree && k<b->children && b->child[k].state_ok && (b->child[k].device_state&NDIS_PNP_DEVICE_NOT_DISABLEABLE))
            return veto(b,0xc0000001u,"removal-not-allowed");
        if(!target_add(b,device_at(b),b->at,false)) return halt(b,"bus-removal-memory",0);
        b->step=RM_QUERY;break;
    }
    case RM_QUERY:
        if((r=irp_step(b,now,device_at(b),MN_QUERY_REMOVE,0,&status,&information))!=1) return r;
        b->targets[b->target_count-1u].queried=true;b->queried++;
        if(NT_ERROR(status)) return veto(b,status,"query-remove-vetoed");
        b->step=RM_RELATIONS;break;
    case RM_RELATIONS: {
        if((r=irp_step(b,now,device_at(b),MN_RELATIONS,3,&status,&information))!=1) return r;   /* RemovalRelations */
        uint32_t *list=0;unsigned count=0;
        if(!NT_ERROR(status) && !relations_take(b,information,&list,&count)) return -EIO;
        b->target_at=b->target_count;r=1;
        for(unsigned i=0;i<count;i++) {
            const uint32_t object=list[i];
            /* A device of the removal already keeps its one entry; a devnode
             * (or the function's device) outside an in-place removal's
             * subtree needs a wider removal than this one. */
            const bool outside=b->subtree && (object==b->pdo || devnode_of(b,object)>=0) && !in_removal(b,object);
            if(outside) b->escalate=true;
            if(r!=1 || outside || b->escalate || in_removal(b,object)) {
                if(!ndis_nt_pnp_release(b->services,object)) r=-EIO;
                continue;
            }
            if(!target_add(b,object,b->at,true)) { r=halt(b,"bus-removal-memory",0);(void)ndis_nt_pnp_release(b->services,object); }
        }
        relations_free(b,list,count);
        if(r!=1) return r;
        if(b->escalate) return veto(b,0xc0000001u,"removal-relation-outside-subtree");
        b->step=RM_QUERY_RELATIONS;break;
    }
    case RM_QUERY_RELATIONS:
        if(b->target_at<b->target_count) {
            if((r=irp_step(b,now,b->targets[b->target_at].object,MN_QUERY_REMOVE,0,&status,&information))!=1) return r;
            b->targets[b->target_at++].queried=true;
            if(NT_ERROR(status)) return veto(b,status,"query-remove-vetoed");
            break;
        }
        b->at++;b->step=RM_DEVICE;break;
    default: return -EIO;
    }
}
/* Every device queried, the vetoing one included, in the reverse of the
 * query order; then the relations' references go. */
static int removal_cancel(struct ndis_bus *b,uint64_t now)
{
    uint32_t status=0,information=0;int r;
    while(b->target_at) {
        const struct ndis_bus_target *t=&b->targets[b->target_at-1u];
        if(t->queried && (r=irp_step(b,now,t->object,MN_CANCEL_REMOVE,0,&status,&information))!=1) return r;
        b->target_at--;
    }
    if(!targets_release(b)) return -EIO;
    if(b->subtree) { b->subtree_result=b->escalate?-EXDEV:-EBUSY;b->subtree=0;b->phase=NDIS_BUS_ENUMERATED; }
    else b->phase=NDIS_BUS_VETOED;
    return 1;
}
/* An in-place removal's root devnode keeps its devnode (its parent's PDO)
 * without a stack: no driver, resources, problem or children, ready for a
 * new driver (bus.h ndis_bus_devnode_remove). */
static void devnode_reset(struct ndis_bus *b,struct ndis_bus_child *c)
{
    child_free(b,c);stack_gone(b,c);
    c->started=false;c->driver=0;c->enumerated=false;c->grandchildren=0;c->problem=0;c->problem_reason=0;c->failure_status=0;
    c->state_ok=false;c->device_state=0;c->removal_vetoed=false;
}
static int removal_remove(struct ndis_bus *b,uint64_t now)
{
    uint32_t status=0,information=0;int r;
    for(;;) {
        if(!next_device(b,b->orders)) {
            if(!targets_release(b)) return -EIO;
            /* Round 33: the devnodes of the removal whose stack a queued
             * removal took drop the PDO reference they kept (pdo_held). */
            for(unsigned p=0;p<b->orders;p++) {
                const unsigned k=b->order[p];
                if(k>=b->children || (b->subtree && k==b->subtree-1u)) continue;
                struct ndis_bus_child *c=&b->child[k];
                if(c->removed || !c->stack_removed || !c->pdo_held) continue;
                c->pdo_held=false;c->removed=true;
                if(!ndis_nt_pnp_release(b->services,c->pdo)) return -EIO;
            }
            if(b->subtree) { b->subtree_result=1;b->subtree=0;b->phase=NDIS_BUS_ENUMERATED; }
            else b->phase=NDIS_BUS_REMOVED;
            return 1;
        }
        const unsigned at=order_at(b,b->at);
        /* Round 33: the device's removal relations just before it. */
        if(!b->step) {
            unsigned i=0;
            while(i<b->target_count && !(b->targets[i].relation && !b->targets[i].removed && b->targets[i].owner==b->at)) i++;
            if(i<b->target_count) {
                if((r=irp_step(b,now,b->targets[i].object,MN_REMOVE,0,&status,&information))!=1) return r;
                b->targets[i].removed=true;                                /* IopSendRemoveDevice's dereference */
                if(!ndis_nt_pnp_release(b->services,b->targets[i].object)) return -EIO;
                continue;
            }
        }
        /* Round 33 (lead, decision 3c): the network child below a devnode
         * removed in place: NDIS halts the miniport on REMOVE (the host does
         * it: bus.h ndis_bus_net_halted), then leaves the child's stack. */
        if(!b->step && b->net_child && at==b->net_child-1u && !b->net_removed && !b->calling && !b->irp_wait) {
            if(!b->net_halted) { b->net_halt_wanted=true;return -EAGAIN; }
            memset(&b->services->child,0,sizeof(b->services->child));
            if(!ndis_nt_pnp_child_bind(b->services,0)) return halt(b,"bus-child-unbind",0);
            b->net_removed=true;b->net_halt_wanted=false;
        }
        /* Round 28: a gone child gets IRP_MN_SURPRISE_REMOVAL first. */
        const bool surprise=at<b->children && b->child[at].gone && !b->step;
        if((r=irp_step(b,now,device_at(b),surprise?MN_SURPRISE_REMOVAL:MN_REMOVE,0,&status,&information))!=1) return r;
        if(surprise) { b->step=1;continue; }
        b->step=0;
        if(at<b->children) {
            struct ndis_bus_child *c=&b->child[at];
            if(b->subtree && at==b->subtree-1u) devnode_reset(b,c);      /* the devnode stays, without a stack */
            else {                                                       /* the devnode's reference goes with it */
                c->removed=true;c->started=false;child_free(b,c);stack_gone(b,c);
                if(!ndis_nt_pnp_release(b->services,c->pdo)) return -EIO;
            }
        }
        b->at++;
    }
}
int ndis_bus_poll(struct ndis_bus *b,uint64_t now)
{
    if(!b || !b->services) return -EIO;
    for(;;) {
        if(b->phase==NDIS_BUS_ENUMERATED || b->phase==NDIS_BUS_REMOVED || b->phase==NDIS_BUS_VETOED) return 0;
        if(b->phase==NDIS_BUS_FAILED && !b->calling) return b->ops.live(b->ops.context)?-ENODEV:-EIO;
        if(!b->ops.live(b->ops.context)) { b->calling=b->irp_wait=false;return -EIO; }
        uint32_t status=0,information=0;int r;
        switch(b->phase) {
        case NDIS_BUS_ENTRY: {
            uint32_t init=0,args[2]={b->driver,b->registry_path};
            if(!b->calling && (!rd(b,b->driver+0x2c,&init,4) || !init)) return halt(b,"bus-driver-init",0);
            if((r=routine_step(b,now,init,2,args,"bus-driver-entry-hang",&status))!=1) return r;
            if(NT_ERROR(status)) return fail(b,"driver-entry-failed",status);
            b->phase=NDIS_BUS_ADD;break;
        }
        case NDIS_BUS_ADD: {
            uint32_t extension=0,add=0,args[2]={b->driver,b->pdo};
            if(!b->calling) {
                if(!rd(b,b->driver+0x18,&extension,4) || !extension || !rd(b,extension+4,&add,4)) return halt(b,"bus-driver-extension",0);
                if(!add) return fail(b,"no-add-device",0xc0000001u);    /* a legacy driver: no PnP device */
            }
            if((r=routine_step(b,now,add,2,args,"bus-add-device-hang",&status))!=1) return r;
            if(NT_ERROR(status)) return fail(b,"add-device-failed",status);
            b->phase=NDIS_BUS_START;break;
        }
        case NDIS_BUS_START:
            if((r=irp_step(b,now,b->pdo,MN_START,0,&status,&information))!=1) return r;
            if(NT_ERROR(status)) return fail(b,"start-failed",status);
            b->phase=NDIS_BUS_POST;b->step=0;break;
        case NDIS_BUS_POST:                                             /* round 27: PiStartDeviceFinal */
            if((r=post_step(b,now,b->pdo,0))==-EAGAIN) { if(b->calling || b->irp_wait) return r;break; }
            if(r!=1) return r;
            b->step=0;
            if((b->problem=b->state_ok?state_problem(b->device_state):0)) return fail(b,"post-start-device-state",0);
            b->phase=NDIS_BUS_RELATIONS;break;
        case NDIS_BUS_RELATIONS: {
            if((r=irp_step(b,now,b->pdo,MN_RELATIONS,0,&status,&information))!=1) return r;  /* BusRelations */
            uint32_t *pdos=0;unsigned count=0;
            if(!NT_ERROR(status) && !relations_take(b,information,&pdos,&count)) return -EIO;
            /* Round 32: the function's bus device's children (adopt). */
            b->children=0;r=count?adopt(b,NDIS_BUS_NO_CHILD,pdos,count):1;relations_free(b,pdos,count);
            if(r!=1) return r;
            b->at=0;b->step=0;b->phase=NDIS_BUS_CHILD;break;
        }
        case NDIS_BUS_CHILD:
            /* Round 32: the devnodes initialized, the tree walk starts (or
             * goes on after a child bus's enumeration) when a bus package
             * drives devnodes below the function. */
            if(b->at>=b->children) { b->phase=b->walking || b->driver_count?NDIS_BUS_SUBTREE:NDIS_BUS_ENUMERATED;break; }
            if((r=child_step(b,now))!=1) return r;
            break;
        case NDIS_BUS_SUBTREE:                                          /* round 32 */
            if((r=subtree_step(b,now))!=1) return r;
            break;
        case NDIS_BUS_CHILD_FILTER:
            if((r=child_filter(b,now))<0) return r;
            b->phase=r?NDIS_BUS_CHILD_START:b->resume;break;
        case NDIS_BUS_CHILD_START: {
            struct ndis_bus_child *c=&b->child[b->starting];
            const uint32_t parameters[4]={c->raw,c->translated,0,0};
            if((r=irp_call(b,now,c->pdo,MN_START,parameters,&status,&information))!=1) return r;
            if(NT_ERROR(status)) {
                c->problem=NDIS_PNP_PROBLEM_FAILED_START;c->problem_reason="start-failed";c->failure_status=status;
                /* Round 32: a child bus's stack is removed after a failed
                 * START (Microsoft "Understanding When Remove IRPs Are
                 * Issued", 8; DeviceNodeAwaitingQueuedRemoval); the network
                 * child's is left to its host (NDIS detaches). */
                if(c->driver && c->added) { b->step=0;b->removals=b->removal_at=b->removal_queried=0;b->phase=NDIS_BUS_CHILD_REMOVAL;break; }
                b->phase=b->resume;break;
            }
            c->started=true;b->phase=NDIS_BUS_CHILD_POST;b->step=0;break;
        }
        case NDIS_BUS_CHILD_POST: {                                     /* round 27: PiStartDeviceFinal */
            struct ndis_bus_child *c=&b->child[b->starting];
            if((r=post_step(b,now,c->pdo,c))==-EAGAIN) { if(b->calling || b->irp_wait) return r;break; }
            if(r!=1) return r;
            b->step=0;
            if(c->state_ok && (c->problem=state_problem(c->device_state))) {
                /* Round 28 (lead decision 3): DeviceNodeAwaitingQueuedRemoval. */
                c->problem_reason="post-start-device-state";b->removals=b->removal_at=b->removal_queried=0;
                b->phase=NDIS_BUS_CHILD_REMOVAL;break;
            }
            b->phase=b->resume;break;
        }
        case NDIS_BUS_CHILD_REMOVAL:
            if((r=queued_removal(b,now))!=1) return r;
            b->step=0;b->phase=b->resume;break;
        case NDIS_BUS_REENUMERATE: {                                    /* round 28: PiEnumerateDevice */
            /* Round 32: every started bus device of the tree, the
             * function's first, then each child bus in the walk's order (the
             * PnP manager may query a device's BusRelations at any time while
             * it is active: Microsoft "IRP_MN_QUERY_DEVICE_RELATIONS"). */
            const unsigned owner=b->renum?b->renum-1u:NDIS_BUS_NO_CHILD;
            const uint32_t device=owner==NDIS_BUS_NO_CHILD?b->pdo:b->child[owner].pdo;
            /* Round 32 (agent H, C's item 5): only the buses named. */
            const int wanted=requery_wanted(b,device);
            if(wanted<0) return -EIO;
            if(wanted && (r=irp_step(b,now,device,MN_RELATIONS,0,&status,&information))!=1) return r;
            if(wanted && !NT_ERROR(status)) {                           /* no change on a failed query */
                uint32_t *pdos=0;unsigned count=0;
                if(!relations_take(b,information,&pdos,&count)) return -EIO;
                for(unsigned k=0;k<b->children;k++) if(ndis_bus_parent(b,k)==owner) b->child[k].reported=false;
                /* Round 30: every new PDO becomes a devnode (no fixed number). */
                r=adopt(b,owner,pdos,count);relations_free(b,pdos,count);
                if(r!=1) return r;
                for(unsigned k=0;k<b->first_new;k++) {
                    const struct ndis_bus_child *c=&b->child[k];
                    if(ndis_bus_parent(b,k)!=owner || c->removed || c->reported || c->gone) continue;
                    mark_gone(b,k);
                }
            }
            unsigned next=owner;
            do next=ndis_bus_preorder_next(b,next);
            while(next!=NDIS_BUS_NO_CHILD && (next>=b->first_new || !b->child[next].enumerated || !b->child[next].started ||
                  b->child[next].removed || b->child[next].gone || b->child[next].stack_removed));
            if(next!=NDIS_BUS_NO_CHILD) { b->renum=next+1u;break; }
            if(!build_order(b,NDIS_BUS_NO_CHILD)) return halt(b,"bus-order-memory",0);
            b->at=0;b->step=0;b->phase=NDIS_BUS_GONE;break;
        }
        case NDIS_BUS_GONE: {                                           /* round 28: IopRemoveDevice, DNF_DEVICE_GONE */
            /* Round 32: in the removal order (a gone bus's devnodes before
             * it); the bound child, and a bus above it, stay until the bus
             * removal (NDIS leaves first). */
            for(;b->at<b->orders;b->at++) {
                const unsigned k=b->order[b->at];
                if(k==NDIS_BUS_NO_CHILD || k>=b->first_new || !b->child[k].gone || b->child[k].removed || k==b->keep) continue;
                if(b->keep<b->children && below(b,b->keep,k)) continue;
                break;
            }
            if(b->at>=b->orders) { b->at=b->first_new;b->step=0;b->phase=NDIS_BUS_CHILD;break; }
            struct ndis_bus_child *c=&b->child[b->order[b->at]];
            if((r=irp_step(b,now,c->pdo,b->step?MN_REMOVE:MN_SURPRISE_REMOVAL,0,&status,&information))!=1) return r;
            if(!b->step) { b->step=1;break; }
            c->removed=true;c->started=false;child_free(b,c);c->problem=NDIS_PNP_PROBLEM_DEVICE_NOT_THERE;stack_gone(b,c);
            if(!ndis_nt_pnp_release(b->services,c->pdo)) return -EIO;
            b->step=0;b->at++;break;
        }
        /* Round 33 (decision 3a): bus.h ndis_bus_remove's order. */
        case NDIS_BUS_QUERY_REMOVE:
            if((r=removal_query(b,now))!=1) return r;
            break;
        case NDIS_BUS_CANCEL_REMOVE:
            if((r=removal_cancel(b,now))!=1) return r;
            break;
        case NDIS_BUS_REMOVE:
            if((r=removal_remove(b,now))!=1) return r;
            break;
        default: return -EIO;
        }
    }
}
/* ---- fx-ndis round 33 (decision 3b): Windows' driver selection among
 * equally ranked packages (bus.h ndis_bus_better). Sources: Microsoft
 * "Overview of the Driver Package Selection Process" ("How Windows Selects
 * Driver Packages"), "How Windows Ranks Driver Packages", "INF DriverVer
 * Directive"; ReactOS 0.4.15 dll/win32/setupapi/driver.c
 * AddKnownDriverToList and SetupDiSelectBestCompatDrv. ---- */
int ndis_bus_driver_dated(struct ndis_bus *b,unsigned index,const char *driver_ver)
{
    if(!b || index>=b->driver_count) return 0;
    (void)ndis_bus_driver_ver(driver_ver,&b->drivers[index].date,&b->drivers[index].version);
    return 1;
}
void ndis_bus_net_dated(struct ndis_bus *b,const char *driver_ver)
{ if(b) (void)ndis_bus_driver_ver(driver_ver,&b->exclude_date,&b->exclude_version); }
static int id_equal(const char *a,const char *b)
{
    for(;;a++,b++) {
        char x=*a>='a' && *a<='z'?(char)(*a-32):*a,y=*b>='a' && *b<='z'?(char)(*b-32):*b;
        if(x!=y) return 0;
        if(!x) return 1;
    }
}
/* Position of id in a multi-sz list, or -1. */
static int position(const char *list,const char *id)
{
    if(!list || !id || !id[0]) return -1;
    for(int i=0;*list && i<0x1000;i++) {
        if(id_equal(list,id)) return i;
        while(*list) list++;
        list++;
    }
    return -1;
}
uint32_t ndis_bus_id_score(const char *hardware,const char *compatible,const char *const *model,unsigned count)
{
    if(!model || !count || !model[0]) return NDIS_BUS_NO_MATCH;
    uint32_t best=NDIS_BUS_NO_MATCH;int p;
    if((p=position(hardware,model[0]))>=0) best=(uint32_t)p;
    for(unsigned k=1;k<count && best>0x1000u;k++)
        if((p=position(hardware,model[k]))>=0 && 0x1000u+(uint32_t)p<best) best=0x1000u+(uint32_t)p;
    if(best==NDIS_BUS_NO_MATCH && (p=position(compatible,model[0]))>=0) best=0x2000u+(uint32_t)p;
    if(best==NDIS_BUS_NO_MATCH)
        for(unsigned k=1;k<count && k<=0x10;k++) if((p=position(compatible,model[k]))>=0 && p<0x100) {
            uint32_t score=0x3000u+(uint32_t)p+(uint32_t)(k-1u)*0x100u;  /* j + k*0x100, k counted in the entry's compatible IDs */
            if(score<best) best=score;
        }
    return best;
}

/* ---- fx-ndis round 26 (lead decision 3): the bus package's host (bus.h). */
static int host_fault(struct ndis_bus_host *h,const char *why)
{ h->state=NDIS_BUS_HOST_FAILED;h->reason=why;return halt(&h->bus,why,0); }
static int host_problem(struct ndis_bus_host *h,const char *why,uint32_t problem)
{ h->state=NDIS_BUS_HOST_PROBLEM;h->reason=why;h->problem=problem;return -ENODEV; }
/* Round 27 (lead decision 3): the child's problem; NDIS leaves its stack
 * (as its REMOVE handler detaches its FDO), the bus keeps running. */
static int child_problem(struct ndis_bus_host *h,const char *why,uint32_t problem)
{
    memset(&h->bus.services->child,0,sizeof(h->bus.services->child));
    if(!ndis_nt_pnp_child_bind(h->bus.services,0)) return h->bus.ops.live(h->bus.ops.context)?host_fault(h,"bus-child-unbind"):-EIO;
    h->state=NDIS_BUS_HOST_CHILD_PROBLEM;h->child_reason=why;h->child_problem=problem;return -ENODEV;
}
int ndis_bus_host_begin(struct ndis_bus_host *h,struct ndis_nt_services *s,struct ndis_services *ndis,const struct ndis_bus_ops *ops,
                        uint32_t image_start,uint32_t image_size,uint32_t entry,const char *service,
                        const uint8_t *partial,uint32_t partial_bytes,uint32_t bus_number)
{
    if(!h || !s || !s->runtime || !ndis || !ops || !service || !service[0] || strlen(service)>63) return 0;
    struct ndis_bus kept=h->bus;                                   /* round 30: the table is reused */
    memset(h,0,sizeof(*h));h->ndis=ndis;
    h->bus.child=kept.child;h->bus.capacity=kept.capacity;h->bus.removal=kept.removal;h->bus.removal_capacity=kept.removal_capacity;
    h->bus.drivers=kept.drivers;h->bus.driver_capacity=kept.driver_capacity;h->bus.order=kept.order;h->bus.order_capacity=kept.order_capacity;
    h->bus.targets=kept.targets;h->bus.target_capacity=kept.target_capacity;
    struct ndis_nt_runtime *r=s->runtime;
    struct ndis_pnp_function f;
    static uint8_t raw[NDIS_PNP_LIST_BYTES],translated[NDIS_PNP_LIST_BYTES];   /* the PnP worker: one at a time */
    uint32_t bytes=0;
    if(!ndis_pnp_function_from_partial(&f,partial,partial_bytes,bus_number) ||
       !ndis_pnp_function_lists(partial,partial_bytes,bus_number,raw,translated,sizeof(raw),&bytes)) return 0;
    /* RegistryPath: the bus driver's service key, as the I/O manager passes it. */
    static const char prefix[]="\\Registry\\Machine\\System\\CurrentControlSet\\Services\\";
    const uint32_t units=(uint32_t)(sizeof(prefix)-1u+strlen(service));
    uint16_t text[128];
    for(uint32_t i=0;i<units;i++) text[i]=(uint8_t)(i<sizeof(prefix)-1u?prefix[i]:service[i-(sizeof(prefix)-1u)]);
    text[units]=0;
    h->pdo=ndis_nt_pci_pdo(s);
    h->driver=h->pdo?ndis_nt_driver_create(s,image_start,image_size,entry,service):0;
    h->path=h->driver?ndis_nt_pool(r,0,8+(units+1u)*2u,0x7375424eu):0;                         /* 'NBus' */
    h->raw=h->path?ndis_nt_pool(r,0,bytes,0x7375424eu):0;
    h->translated=h->raw?ndis_nt_pool(r,0,bytes,0x7375424eu):0;
    if(!h->translated) return 0;
    struct ndis_nt_string string={(uint16_t)(units*2u),(uint16_t)((units+1u)*2u),h->path+8};
    if(!r->ops.write(r->ops.context,h->path,&string,8) || !r->ops.write(r->ops.context,h->path+8,text,(units+1u)*2u) ||
       !r->ops.write(r->ops.context,h->raw,raw,bytes) || !r->ops.write(r->ops.context,h->translated,translated,bytes)) return 0;
    if(!ndis_bus_start(&h->bus,s,ops,h->driver,h->path,h->pdo,h->raw,h->translated)) return 0;
    h->bus.function=f;h->state=NDIS_BUS_HOST_ENUMERATING;h->child=NDIS_BUS_NO_CHILD;return 1;
}
int ndis_bus_host_poll(struct ndis_bus_host *h,uint64_t now,const char *matching_id)
{
    if(!h) return -EIO;
    struct ndis_bus *b=&h->bus;
    for(;;) switch(h->state) {
    case NDIS_BUS_HOST_READY:case NDIS_BUS_HOST_ENUMERATED:case NDIS_BUS_HOST_ATTACHED: return 0;
    case NDIS_BUS_HOST_PROBLEM:case NDIS_BUS_HOST_CHILD_PROBLEM: return -ENODEV;
    case NDIS_BUS_HOST_ENUMERATING: {
        b->exclude=matching_id;                                        /* round 32: the network package's devnode */
        int r=ndis_bus_poll(b,now);
        if(r==-ENODEV) return host_problem(h,b->reason?b->reason:"bus-start-failed",b->problem?b->problem:NDIS_PNP_PROBLEM_FAILED_START);
        if(r) { if(r==-EIO) h->state=NDIS_BUS_HOST_FAILED;return r; }
        /* The child the installed package names: its matching ID among the
         * child's hardware/compatible IDs, the best score winning. No child
         * package: every child is a device without a driver, as Windows
         * shows it until one is installed (CM_PROB_FAILED_INSTALL). */
        /* Round 32: any devnode of the tree (a device below a child bus
         * too), in the PnP manager's order (the first wins a tie), except
         * the devnodes a bus package drives and those with a problem. */
        const char *model[1]={matching_id};uint32_t best=NDIS_BUS_NO_MATCH;unsigned at=b->children;
        for(unsigned i=ndis_bus_preorder_next(b,NDIS_BUS_NO_CHILD);matching_id && matching_id[0] && i<b->children;
            i=ndis_bus_preorder_next(b,i)) {
            const struct ndis_bus_child *c=&b->child[i];
            if(c->driver || c->problem || c->removed) continue;
            uint32_t score=ndis_bus_id_score(c->hardware_ok?c->hardware_ids:0,c->compatible_ok?c->compatible_ids:0,model,1);
            if(score<best) { best=score;at=i; }
        }
        h->child=at<b->children?at:NDIS_BUS_NO_CHILD;
        h->child_reason=at<b->children?0:matching_id && matching_id[0]?"no-matching-child":"no-driver-installed";
        h->child_problem=at<b->children?0:NDIS_PNP_PROBLEM_FAILED_INSTALL;
        h->state=NDIS_BUS_HOST_ENUMERATED;return 0;
    }
    case NDIS_BUS_HOST_STARTING: {
        int r=ndis_bus_poll(b,now);
        if(r) { if(r==-EIO) h->state=NDIS_BUS_HOST_FAILED;return r==-ENODEV?-EIO:r; }
        const struct ndis_bus_child *c=&b->child[h->child];
        if(c->problem || !c->started) return child_problem(h,c->problem_reason?c->problem_reason:"child-not-started",
                                                           c->problem?c->problem:NDIS_PNP_PROBLEM_FAILED_START);
        if(!ndis_services_child_resources(h->ndis,c->raw,c->translated,c->resource_bytes)) return host_fault(h,"bus-child-resources");
        h->state=NDIS_BUS_HOST_READY;return 0;
    }
    default: return -EIO;
    }
}
/* IoGetDeviceProperty on the child answers from its devnode's records.
 * Round 32: also after the child table grew (a re-enumeration adding
 * devnodes may move it), so the pointers follow the record; installed.c's
 * name, class_name and class_guid are kept. */
static void child_view(struct ndis_bus_host *h)
{
    const struct ndis_bus_child *c=&h->bus.child[h->child];
    __typeof__(h->bus.services->child) *v=&h->bus.services->child;
    v->pdo=c->pdo;v->device_id=c->device_ok?c->device_id:0;v->hardware=c->hardware_ok?c->hardware_ids:0;
    v->compatible=c->compatible_ok?c->compatible_ids:0;v->description=c->description;v->location=c->location;
    v->boot=c->boot;v->boot_bytes=c->boot_bytes;v->bus_info=c->bus_info_ok;v->bus_guid=c->bus_guid;
    v->legacy_bus=c->legacy_bus;v->bus_number=c->bus_number;v->address=c->address;v->address_ok=c->address_ok;
    v->capabilities=c->capabilities;
}
int ndis_bus_host_attach(struct ndis_bus_host *h)
{
    if(!h || h->state!=NDIS_BUS_HOST_ENUMERATED || h->child>=h->bus.children) return 0;
    const struct ndis_bus_child *c=&h->bus.child[h->child];
    if(!ndis_nt_pnp_child_attach(h->bus.services,c->pdo)) return 0;
    memset(&h->bus.services->child,0,sizeof(h->bus.services->child));
    child_view(h);
    h->state=NDIS_BUS_HOST_ATTACHED;return 1;
}
int ndis_bus_host_child_start(struct ndis_bus_host *h)
{
    if(!h || h->state!=NDIS_BUS_HOST_ATTACHED || !ndis_bus_child_start(&h->bus,h->child,&h->bus.function)) return 0;
    h->state=NDIS_BUS_HOST_STARTING;return 1;
}
int ndis_bus_host_child_failed(struct ndis_bus_host *h,uint32_t problem,const char *why)
{
    if(!h || (h->state!=NDIS_BUS_HOST_READY && h->state!=NDIS_BUS_HOST_ENUMERATED && h->state!=NDIS_BUS_HOST_ATTACHED)) return 0;
    return child_problem(h,why,problem)==-ENODEV;
}
int ndis_bus_walk(struct ndis_bus *b)
{
    if(!b || b->phase!=NDIS_BUS_ENUMERATED || b->calling || b->irp_wait || b->walking || !b->driver_count) return 0;
    b->phase=NDIS_BUS_SUBTREE;return 1;
}
int ndis_bus_host_walk(struct ndis_bus_host *h)
{
    if(!h || h->reenumerating || h->replacing) return 0;
    const bool running=h->state==NDIS_BUS_HOST_READY || h->state==NDIS_BUS_HOST_CHILD_PROBLEM ||
                       (h->state==NDIS_BUS_HOST_ENUMERATED && h->child==NDIS_BUS_NO_CHILD);
    if(!running || !ndis_bus_walk(&h->bus)) return 0;
    h->reenumerating=true;return 1;
}
int ndis_bus_host_remove(struct ndis_bus_host *h)
{
    if(!h || (h->state!=NDIS_BUS_HOST_READY && h->state!=NDIS_BUS_HOST_PROBLEM && h->state!=NDIS_BUS_HOST_ENUMERATED &&
              h->state!=NDIS_BUS_HOST_ATTACHED && h->state!=NDIS_BUS_HOST_CHILD_PROBLEM)) return 0;
    if(h->state!=NDIS_BUS_HOST_PROBLEM && !ndis_nt_pnp_child_bind(h->bus.services,0)) return 0;   /* NDIS leaves the child's stack */
    memset(&h->bus.services->child,0,sizeof(h->bus.services->child));
    if(!ndis_bus_remove(&h->bus)) return 0;
    h->unload_at=h->bus.driver_count;                              /* round 32: child buses' drivers first */
    h->state=NDIS_BUS_HOST_REMOVING;return 1;
}
/* ---- fx-ndis round 33 (decision 3c): a child-bus driver leaves its
 * devnodes in place (bus.h ndis_bus_host_driver_remove). ---- */
static bool host_running(const struct ndis_bus_host *h)
{
    return h->state==NDIS_BUS_HOST_READY || h->state==NDIS_BUS_HOST_CHILD_PROBLEM ||
           (h->state==NDIS_BUS_HOST_ENUMERATED && h->child==NDIS_BUS_NO_CHILD);
}
static int replace_end(struct ndis_bus_host *h,int result)
{
    struct ndis_bus *b=&h->bus;
    if(h->replacing && h->replacing<=b->driver_count) b->drivers[h->replacing-1u].retiring=false;
    /* Round 33 (lead): the network child went with a devnode: the host has
     * no child until the new driver's devnodes are there (rebind). */
    if(b->net_removed) {
        h->child=NDIS_BUS_NO_CHILD;h->state=NDIS_BUS_HOST_ENUMERATED;h->child_problem=0;h->child_reason="child-restarting";h->rebind=true;
    }
    b->net_child=0;b->net_halt_wanted=b->net_halted=b->net_removed=false;
    h->replacing=0;h->replace_done=true;h->replace_result=result;return 0;
}
int ndis_bus_host_rebind(struct ndis_bus_host *h)
{
    if(!h || !h->rebind || h->replacing || h->reenumerating || h->state!=NDIS_BUS_HOST_ENUMERATED || h->child!=NDIS_BUS_NO_CHILD ||
       h->bus.phase!=NDIS_BUS_ENUMERATED || h->bus.walking || h->bus.calling || h->bus.irp_wait) return 0;
    h->rebind=false;h->child_reason=0;h->state=NDIS_BUS_HOST_ENUMERATING;return 1;   /* ndis_bus_host_poll selects it again */
}
int ndis_bus_host_driver_remove(struct ndis_bus_host *h,unsigned d)
{
    if(!h || h->reenumerating || h->replacing || !host_running(h) || d>=h->bus.driver_count || h->bus.phase!=NDIS_BUS_ENUMERATED ||
       h->bus.walking || h->bus.calling || h->bus.irp_wait) return 0;
    struct ndis_bus *b=&h->bus;struct ndis_bus_driver *v=&b->drivers[d];
    if(v->state==NDIS_BUS_DRIVER_RETIRED || v->state==NDIS_BUS_DRIVER_UNLOADED) return 0;
    h->replacing=d+1u;h->replace_done=false;h->replace_result=0;v->retiring=true;
    /* Round 33 (lead): the running network child below one of its
     * devnodes is halted and removed with it (bus.h ndis_bus_net_halted). */
    b->net_child=0;b->net_halt_wanted=b->net_halted=b->net_removed=false;h->rebind=false;
    if(h->state==NDIS_BUS_HOST_READY && h->child<b->children)
        for(unsigned k=0;k<b->children;k++) {
            const struct ndis_bus_child *c=&b->child[k];
            if(c->driver==d+1u && !c->removed && ndis_bus_in_subtree(b,h->child,k)) b->net_child=h->child+1u;
        }
    return 1;
}
static int replace_poll(struct ndis_bus_host *h,uint64_t now)
{
    struct ndis_bus *b=&h->bus;
    const unsigned d=h->replacing-1u;
    for(;;) {
        if(b->phase!=NDIS_BUS_ENUMERATED) {                             /* a subtree's removal in progress */
            int r=ndis_bus_poll(b,now);
            if(r==-EAGAIN) return r;
            if(r) { h->replacing=0;h->state=NDIS_BUS_HOST_FAILED;return -EIO; }
            if(b->subtree_result==1) continue;
            /* Vetoed: the driver keeps the devnodes still on it, each
             * needing the restart Windows asks for (code 14). */
            const int result=b->subtree_result;
            if(result==-EBUSY)
                for(unsigned k=0;k<b->children;k++) {
                    struct ndis_bus_child *c=&b->child[k];
                    if(c->driver==d+1u && c->added && !c->removed && !c->problem) {
                        c->problem=NDIS_PNP_PROBLEM_NEED_RESTART;c->problem_reason="restart-needed";
                    }
                }
            return replace_end(h,result);
        }
        /* The next devnode whose stack the driver joined; a devnode whose
         * DriverEntry failed (no stack) is free for a new driver at once. */
        unsigned k=0;
        for(;k<b->children;k++) {
            struct ndis_bus_child *c=&b->child[k];
            if(c->driver!=d+1u || c->removed || c->gone) continue;
            if(c->added) break;
            /* Round 33 (agent B): a devnode whose stack a queued removal took
             * (failed AddDevice or START) kept its PDO reference: the new
             * driver is tried on it, as Windows tries it. */
            if(c->stack_removed && c->pdo_held) { c->stack_removed=false;c->pdo_held=false;c->removal_vetoed=false;c->started=false; }
            if(!c->stack_removed) { c->driver=0;c->problem=0;c->problem_reason=0;c->failure_status=0; }
        }
        if(k<b->children) {
            if(!ndis_bus_devnode_remove(b,k)) return replace_end(h,-EBUSY);
            continue;
        }
        b->drivers[d].state=NDIS_BUS_DRIVER_RETIRED;                     /* its unload: the caller's held release */
        return replace_end(h,1);
    }
}
int ndis_bus_host_service(struct ndis_bus_host *h,uint64_t now)
{
    if(!h) return -EIO;
    struct ndis_bus *b=&h->bus;
    if(h->replacing) return replace_poll(h,now);                         /* round 33 */
    if(!h->reenumerating) {
        const bool running=h->state==NDIS_BUS_HOST_READY || h->state==NDIS_BUS_HOST_CHILD_PROBLEM ||
                           (h->state==NDIS_BUS_HOST_ENUMERATED && h->child==NDIS_BUS_NO_CHILD);
        if(!running || !b->services || !(b->services->relations&1u)) return 0;
        b->services->relations&=~1u;                                   /* BusRelations: one query for the requests so far */
        /* Round 32 (agent H): the buses named since the last query. */
        struct ndis_nt_services *s=b->services;
        b->requery_all=s->relations_all || !s->relations_devices;b->requeries=s->relations_devices;
        memcpy(b->requery,s->relations_device,sizeof(b->requery));
        s->relations_all=false;s->relations_devices=0;
        if(!ndis_bus_reenumerate(b,h->state==NDIS_BUS_HOST_READY?h->child:NDIS_BUS_NO_CHILD)) return 0;
        h->reenumerating=true;
    }
    int r=ndis_bus_poll(b,now);
    /* Round 32: the bound child's record may have moved with the table. */
    if(h->state==NDIS_BUS_HOST_READY && h->child<b->children && b->services->child.pdo) child_view(h);
    if(r==-EAGAIN) return r;
    h->reenumerating=false;
    if(r) { h->state=NDIS_BUS_HOST_FAILED;return -EIO; }
    if(h->state==NDIS_BUS_HOST_READY && h->child<b->children && b->child[h->child].gone) h->child_gone=true;
    return 0;
}
int ndis_bus_host_remove_poll(struct ndis_bus_host *h,uint64_t now)
{
    if(!h) return -EIO;
    struct ndis_bus *b=&h->bus;
    for(;;) switch(h->state) {
    case NDIS_BUS_HOST_REMOVED: return 0;
    case NDIS_BUS_HOST_REMOVING: {
        int r=ndis_bus_poll(b,now);
        if(r) { if(r==-EIO) h->state=NDIS_BUS_HOST_FAILED;return r==-ENODEV?-EIO:r; }
        if(b->phase==NDIS_BUS_VETOED) { h->state=NDIS_BUS_HOST_PROBLEM;h->reason="query-remove-vetoed";return -EBUSY; }
        h->state=NDIS_BUS_HOST_UNLOADING;break;
    }
    case NDIS_BUS_HOST_UNLOADING: {
        uint32_t unload=0,status=0;
        /* Round 32: each child bus's driver (registration order reversed:
         * the deeper bus's driver first when packages were registered
         * outward in), once all its devices are gone (Microsoft "PnP
         * Driver's Unload Routine": at any time after all the driver's
         * devices have been removed), then the function's bus driver. */
        while(!h->unloading && h->unload_at) {
            struct ndis_bus_driver *d=&b->drivers[h->unload_at-1u];
            if(d->state==NDIS_BUS_DRIVER_ENTERED && !d->devices) {
                if(!rd(b,d->object+0x34,&unload,4)) return host_fault(h,"bus-driver-object");
                if(unload) {
                    if(!b->ops.call(b->ops.context,unload,1,&d->object,&h->unload_token)) return host_fault(h,"bus-call-queue");
                    h->unloading=true;h->unload_child=true;h->unload_due=now+NDIS_BUS_CALL_US;break;
                }
                d->state=NDIS_BUS_DRIVER_UNLOADED;                     /* no DriverUnload: it stays loaded */
            }
            h->unload_at--;
        }
        if(h->unloading && h->unload_child) {
            if(!b->ops.result(b->ops.context,h->unload_token,&status)) {
                if(!b->ops.live(b->ops.context)) { h->state=NDIS_BUS_HOST_FAILED;return -EIO; }
                return now<h->unload_due?-EAGAIN:host_fault(h,"bus-driver-unload-hang");
            }
            b->drivers[h->unload_at-1u].state=NDIS_BUS_DRIVER_UNLOADED;h->unload_at--;
            h->unloading=h->unload_child=false;break;
        }
        if(!h->unloading) {
            if(!rd(b,h->driver+0x34,&unload,4)) return host_fault(h,"bus-driver-object");
            if(!unload) { h->state=NDIS_BUS_HOST_REMOVED;break; }       /* no DriverUnload: it stays loaded */
            if(!b->ops.call(b->ops.context,unload,1,&h->driver,&h->unload_token)) return host_fault(h,"bus-call-queue");
            h->unloading=true;h->unload_due=now+NDIS_BUS_CALL_US;
        }
        if(!b->ops.result(b->ops.context,h->unload_token,&status)) {
            if(!b->ops.live(b->ops.context)) { h->state=NDIS_BUS_HOST_FAILED;return -EIO; }
            return now<h->unload_due?-EAGAIN:host_fault(h,"bus-driver-unload-hang");
        }
        h->unloading=false;h->state=NDIS_BUS_HOST_REMOVED;break;
    }
    default: return -EIO;
    }
}
