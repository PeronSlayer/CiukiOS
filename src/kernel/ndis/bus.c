/* fx-ndis round 25: the bus-driver host's PnP manager model (bus.h).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "bus.h"
#include <ciuki/kernel.h>
#define NT_ERROR(status) ((int32_t)(status)<0)
enum { MN_START=0x00,MN_QUERY_REMOVE=0x01,MN_REMOVE=0x02,MN_CANCEL_REMOVE=0x03,MN_RELATIONS=0x07,MN_CAPABILITIES=0x09,MN_QUERY_ID=0x13 };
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
/* One IopSynchronousCall IRP_MJ_PNP to device's stack: -EAGAIN, 1 with its
 * status and Information, -EIO. */
static int irp_step(struct ndis_bus *b,uint64_t now,uint32_t device,uint8_t minor,uint32_t parameter,
                    uint32_t *status,uint32_t *information)
{
    struct ndis_nt_services *s=b->services;
    if(!b->calling && !b->irp_wait) {
        uint32_t routine=0,args[2],parameters[4]={parameter,0,0,0};
        if(minor==MN_START) { parameters[0]=b->resources_raw;parameters[1]=b->resources_translated; }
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
static int fail(struct ndis_bus *b,const char *why,uint32_t status)
{ b->phase=NDIS_BUS_FAILED;b->reason=why;b->failure=status;return -ENODEV; }
int ndis_bus_start(struct ndis_bus *b,struct ndis_nt_services *s,const struct ndis_bus_ops *ops,
                   uint32_t driver,uint32_t path,uint32_t pdo,uint32_t raw,uint32_t translated)
{
    if(!b || !s || !s->runtime || !ops || !ops->call || !ops->result || !ops->live || !ops->stop || !driver || !path || !pdo) return 0;
    memset(b,0,sizeof(*b));
    b->services=s;b->ops=*ops;b->driver=driver;b->registry_path=path;b->pdo=pdo;
    b->resources_raw=raw;b->resources_translated=translated;b->phase=NDIS_BUS_ENTRY;return 1;
}
int ndis_bus_remove(struct ndis_bus *b)
{
    if(!b || (b->phase!=NDIS_BUS_ENUMERATED && b->phase!=NDIS_BUS_FAILED && b->phase!=NDIS_BUS_VETOED) || b->calling || b->irp_wait) return 0;
    b->phase=NDIS_BUS_QUERY_REMOVE;b->at=0;b->step=0;b->queried=0;b->failure=0;b->reason=0;return 1;
}
/* The removal's device order: the children not removed, then the bus device (index children). */
static bool next_device(struct ndis_bus *b,unsigned limit)
{
    while(b->at<b->children && b->at<limit && (b->child[b->at].removed || !b->child[b->at].pdo)) b->at++;
    return b->at<limit && b->at<=b->children;
}
static uint32_t device_at(const struct ndis_bus *b) { return b->at<b->children?b->child[b->at].pdo:b->pdo; }
/* DEVICE_CAPABILITIES for IRP_MN_QUERY_CAPABILITIES as ReactOS
 * IopQueryDeviceCapabilities prepares it: Size 0x40, Version 1, Address and
 * UINumber -1. */
static bool capabilities_block(struct ndis_bus *b)
{
    if(!b->capabilities_block && !(b->capabilities_block=ndis_nt_pool(b->services->runtime,0,0x40,0x50614342u))) return false; /* 'BCaP' */
    uint8_t c[0x40]={0};c[0]=0x40;c[2]=1;memset(c+8,0xff,8);
    return wr(b,b->capabilities_block,c,sizeof(c));
}
static int child_step(struct ndis_bus *b,uint64_t now)
{
    static const uint8_t order[5]={NDIS_NT_PNP_DEVICE_ID,0xff,NDIS_NT_PNP_INSTANCE_ID,NDIS_NT_PNP_HARDWARE_IDS,NDIS_NT_PNP_COMPATIBLE_IDS};
    struct ndis_bus_child *c=&b->child[b->at];
    uint8_t what=order[b->step];uint32_t status=0,information=0;
    if(what==0xff && !b->calling && !b->irp_wait && !capabilities_block(b)) return halt(b,"bus-capabilities-pool",0);
    int r=what==0xff?irp_step(b,now,c->pdo,MN_CAPABILITIES,b->capabilities_block,&status,&information):
                     irp_step(b,now,c->pdo,MN_QUERY_ID,what,&status,&information);
    if(r!=1) return r;
    if(what==0xff) {
        if(!NT_ERROR(status)) { c->capabilities_ok=rd(b,b->capabilities_block+4,&c->capabilities,4);if(!c->capabilities_ok) return halt(b,"bus-capabilities",0); }
    } else if(!NT_ERROR(status) && information) {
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
    if(++b->step==5) { b->step=0;b->at++; }
    return 1;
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
            b->phase=NDIS_BUS_RELATIONS;break;
        case NDIS_BUS_RELATIONS: {
            if((r=irp_step(b,now,b->pdo,MN_RELATIONS,0,&status,&information))!=1) return r;  /* BusRelations */
            uint32_t pdos[NDIS_BUS_CHILDREN];unsigned count=0;
            if(!NT_ERROR(status) && !ndis_nt_pnp_relations(b->services,information,pdos,NDIS_BUS_CHILDREN,&count)) return -EIO;
            for(unsigned i=0;i<count;i++) { memset(&b->child[i],0,sizeof(b->child[i]));b->child[i].pdo=pdos[i]; }
            b->children=count;b->at=0;b->step=0;b->phase=NDIS_BUS_CHILD;break;
        }
        case NDIS_BUS_CHILD:
            if(b->at>=b->children) { b->phase=NDIS_BUS_ENUMERATED;break; }
            if((r=child_step(b,now))!=1) return r;
            break;
        case NDIS_BUS_QUERY_REMOVE:
            if(!next_device(b,b->children+1)) { b->phase=NDIS_BUS_REMOVE;b->at=0;break; }
            if((r=irp_step(b,now,device_at(b),MN_QUERY_REMOVE,0,&status,&information))!=1) return r;
            if(NT_ERROR(status)) {                                       /* vetoed: cancel on every device queried, this one too */
                b->failure=status;b->reason="query-remove-vetoed";b->queried=b->at+1;b->at=0;b->phase=NDIS_BUS_CANCEL_REMOVE;break;
            }
            b->at++;break;
        case NDIS_BUS_CANCEL_REMOVE:
            if(!next_device(b,b->queried)) { b->phase=NDIS_BUS_VETOED;break; }
            if((r=irp_step(b,now,device_at(b),MN_CANCEL_REMOVE,0,&status,&information))!=1) return r;
            b->at++;break;
        case NDIS_BUS_REMOVE: {
            if(!next_device(b,b->children+1)) { b->phase=NDIS_BUS_REMOVED;break; }
            const unsigned at=b->at;
            if((r=irp_step(b,now,device_at(b),MN_REMOVE,0,&status,&information))!=1) return r;
            if(at<b->children) {                                        /* the devnode's reference goes with it */
                b->child[at].removed=true;
                if(!ndis_nt_pnp_release(b->services,b->child[at].pdo)) return -EIO;
            }
            b->at++;break;
        }
        default: return -EIO;
        }
    }
}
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
