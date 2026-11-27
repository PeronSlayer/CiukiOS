/* Bounded port I/O under the native resource owner.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "isa.h"
int nlc_isa_prepare_515(struct netif *,unsigned);
int nlc_isa_release_515(struct netif *);
static bool isa_port(struct nlc_linux *c,unsigned long port,unsigned width)
{
    if(!c || !c->owner || !width)return false;
    struct netif *d=c->owner;
    if(width<=d->driver->aperture && port>=d->base && port-d->base<=d->driver->aperture-width)return true;
    if(!d->isa || strncmp(d->driver->name,"3c515",7))return false;
    for(unsigned i=0;i<2;i++)if(d->isa_claims[i]>=0 &&
       port>=d->base+(i ? 0x2000u : 0x400u) &&
       port-d->base-(i ? 0x2000u : 0x400u)<=32-width)return true;
    return false;
}
u32 nlc_isa_read(unsigned long port,unsigned width)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || (width!=1 && width!=2 && width!=4) || !isa_port(c,port,width)) {
        nlc_linux_warn(true);return UINT32_MAX;
    }
    return c->owner->io.read(c->owner->io.cookie,(u16)port,width);
}
void nlc_isa_write(unsigned long port,u32 value,unsigned width)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || (width!=1 && width!=2 && width!=4) || !isa_port(c,port,width)) {
        nlc_linux_warn(true);return;
    }
    if(c->native && (c->core.fault || c->owner->fault_pending))return;
    nlc_dma_barrier();
    c->owner->io.write(c->owner->io.cookie,(u16)port,value,width);
}
void nlc_isa_ins(unsigned long port,void *buffer,unsigned count,unsigned width)
{
    if(!buffer || (width!=1 && width!=2 && width!=4) || count>(NET_FRAME_MAX+8)/width) {
        nlc_linux_warn(true);return;
    }
    for(unsigned i=0;i<count;i++) {u32 v=nlc_isa_read(port,width);memcpy((u8 *)buffer+i*width,&v,width);}
}
void nlc_isa_outs(unsigned long port,const void *buffer,unsigned count,unsigned width)
{
    if(!buffer || (width!=1 && width!=2 && width!=4) || count>(NET_FRAME_MAX+8)/width) {
        nlc_linux_warn(true);return;
    }
    for(unsigned i=0;i<count;i++) {u32 v=0;memcpy(&v,(const u8 *)buffer+i*width,width);nlc_isa_write(port,v,width);}
}
void nlc_isa_release_region(unsigned long base,unsigned long size)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || base!=c->owner->base || size!=c->owner->driver->aperture)nlc_linux_warn(true);
    /* Borrowed claim; the native owner releases it after donor removal. */
}

#include <ciuki/ac97.h>
#include <ciuki/isapnp_inventory.h>
#include "native.h"
int audiomore_pnp_inventory_scan(const struct ac97_io *) __attribute__((weak));
int audiomore_pnp_inventory_select(unsigned,unsigned,struct ciuki_isapnp_device *) __attribute__((weak));
int audiomore_pnp_inventory_activate(const struct ciuki_isapnp_device *,int,gen_t,int,gen_t,int,gen_t) __attribute__((weak));
int audiomore_pnp_inventory_restore(unsigned) __attribute__((weak));
static struct {struct netif *owner;struct ciuki_isapnp_device assignment;} isa_bindings[NETIF_MAX];
static unsigned isa_cursor;
int netif_attach_isa(struct netif *,const struct netif_driver *,unsigned,unsigned,
                     const struct net_io *,void *,int (*)(void *),int (*)(void *)) __attribute__((weak));
static int isa_activate(void *cookie)
{
    struct netif *d=cookie;
    for(unsigned i=0;i<ARRAY_SIZE(isa_bindings);i++)if(isa_bindings[i].owner==d) {
        if(isa_bindings[i].assignment.active && !d->driver->idle(d))return -EBUSY;
        if(d->driver==&nlc_net_3c515) {int e=nlc_isa_prepare_515(d,isa_bindings[i].assignment.dma);if(e)return e;}
        return audiomore_pnp_inventory_activate(&isa_bindings[i].assignment,d->claims[0],d->claim_generation[0],
                                     d->claims[1],d->claim_generation[1],d->isa_dma ? d->isa_claims[2] : -1,
                                     d->isa_dma ? d->isa_generations[2] : 0);
    }
    return -ENODEV;
}
static int isa_restore(void *cookie)
{
    struct netif *d=cookie;
    for(unsigned i=0;i<ARRAY_SIZE(isa_bindings);i++)if(isa_bindings[i].owner==d) {
        int e=audiomore_pnp_inventory_restore(isa_bindings[i].assignment.index);
        if(!e && d->driver==&nlc_net_3c515)e=nlc_isa_release_515(d);
        if(!e)isa_bindings[i].owner=NULL;
        return e;
    }
    return 0;
}
bool nlc_3c509_id(const char *);
static bool ne_id(const char *id)
{return !strncmp(id,"AXE2011",8) || !strncmp(id,"EDI0216",8) || !strncmp(id,"PNP80d6",8) || !strncmp(id,"PNP80D6",8);}
int nlc_isa_attach(struct netif *d,const struct net_io *io)
{
    if(!netif_attach_isa || !audiomore_pnp_inventory_scan || !audiomore_pnp_inventory_select || !audiomore_pnp_inventory_activate || !audiomore_pnp_inventory_restore)return -ENODEV;
    struct ac97_io bus={io->cookie,io->read,io->write,io->now,io->sleep};
    int e=audiomore_pnp_inventory_scan(&bus);if(e)return e;
    for(;isa_cursor<64;) {
        struct ciuki_isapnp_device a={0};unsigned index=isa_cursor++;
        e=audiomore_pnp_inventory_select(index,16,&a);if(e==-ENODEV)return e;
        const struct netif_driver *driver=NULL;
        for(unsigned j=0;j<a.id_count && j<ARRAY_SIZE(a.ids);j++) {
            if(nlc_3c509_id(a.ids[j]))driver=&nlc_net_3c509;
            if(ne_id(a.ids[j]))driver=&nlc_net_ne_isa;
            if(!strncmp(a.ids[j],"TCM5051",8))driver=&nlc_net_3c515;
        }
        if(!driver)continue;
        if(driver==&nlc_net_ne_isa || driver==&nlc_net_3c515)e=audiomore_pnp_inventory_select(index,32,&a);
        if(driver!=&nlc_net_3c515 && a.dma)e=-EOPNOTSUPP;
        if(e)continue;
        for(unsigned i=0;i<ARRAY_SIZE(isa_bindings);i++)if(!isa_bindings[i].owner) {
            isa_bindings[i].owner=d;isa_bindings[i].assignment=a;
            e=netif_attach_isa(d,driver,a.base,a.irq,io,d,isa_activate,isa_restore);
            if(e && !d->driver)isa_bindings[i].owner=NULL;
            return e;
        }
        return -EBUSY;
    }
    return -ENODEV;
}

/* ISA 3c515 owns a cascade-channel lease. Bus-master descriptors and SKBs
 * use checked mappings of the existing constrained seven-page arena. */
int registry_claim(enum res_type,u32,u32,const char *,bool) __attribute__((weak));
const struct resource *registry_get(unsigned) __attribute__((weak));
bool registry_valid(int,gen_t) __attribute__((weak));
int registry_activate(int,gen_t) __attribute__((weak));
int registry_quiesce(int,gen_t,registry_idle_proof_fn) __attribute__((weak));
int registry_release(int,gen_t) __attribute__((weak));
static struct netif *isa_release_owner;
static bool isa_extra_idle(int h,gen_t g)
{
    struct netif *d=isa_release_owner;
    if(!d || d->running || d->servicing || d->driver_context || !d->isa_stopped)return false;
    for(unsigned i=0;i<3;i++)if(d->isa_claims[i]==h && d->isa_generations[i]==g)return true;
    return false;
}
int nlc_isa_prepare_515(struct netif *d,unsigned channel)
{
    if(!d || channel<5 || channel>7 || !registry_claim || !registry_get || !registry_activate)return -EINVAL;
    if(d->isa_dma)return d->isa_dma==channel ? 0 : -EBUSY;
    const unsigned starts[3]={d->base+0x400u,d->base+0x2000u,channel};
    int e=0;
    for(unsigned i=0;i<3 && !e;i++) {
        d->isa_claims[i]=registry_claim(i==2 ? RES_DMA : RES_PORT,starts[i],starts[i]+(i==2 ? 1 : 32),d->owner,false);
        if(d->isa_claims[i]<0) {e=d->isa_claims[i];d->isa_claims[i]=-1;}
        else {d->isa_generations[i]=registry_get(d->isa_claims[i])->generation;e=registry_activate(d->isa_claims[i],d->isa_generations[i]);}
    }
    if(e)return e; /* caller retains any acquired leases on failed activation */
    d->isa_dma=channel;
    /* 8237 mask/mode registers are write-only (Intel 8237A figure 6).
     * Mask this leased channel before any mode programming; do not read
     * controller status, which also clears other channels' TC evidence. */
    u32 flags=irq_save();d->io.write(d->io.cookie,0xd4,(channel&3)|4,1);irq_restore(flags);
    return 0;
}
int nlc_isa_release_515(struct netif *d)
{
    if(!d || !registry_quiesce || !registry_release)return -EINVAL;
    isa_release_owner=d;
    for(unsigned i=0;i<3;i++)if(d->isa_claims[i]>=0) {
        int e=registry_quiesce(d->isa_claims[i],d->isa_generations[i],isa_extra_idle);
        if(!e)e=registry_release(d->isa_claims[i],d->isa_generations[i]);
        if(e) {isa_release_owner=NULL;return e;}
        d->isa_claims[i]=-1;
    }
    isa_release_owner=NULL;d->isa_dma=0;return 0;
}
static bool isa_dma_valid(struct nlc_linux *c,unsigned channel)
{
    if(!c || !registry_valid || !registry_get || !c->owner->isa || c->owner->isa_dma!=channel || channel<5 || channel>7)return false;
    struct netif *d=c->owner;int h=d->isa_claims[2];
    if(h<0 || !registry_valid(h,d->isa_generations[2]))return false;
    const struct resource *r=registry_get(h);
    return r && r->type==RES_DMA && r->start==channel && r->end==channel+1 && !r->shareable;
}
int nlc_isa_request_dma(unsigned channel,const char *name)
{(void)name;return isa_dma_valid(nlc_linux_active,channel) ? 0 : -EBUSY;}
void nlc_isa_disable_dma(unsigned channel)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!isa_dma_valid(c,channel)) {nlc_linux_warn(true);return;}
    c->isa_dma_wanted=false;
    u32 f=irq_save();c->owner->io.write(c->owner->io.cookie,0xd4,(channel&3)|4,1);irq_restore(f);
}
void nlc_isa_enable_dma(unsigned channel)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!isa_dma_valid(c,channel)) {nlc_linux_warn(true);return;}
    /* Donor requests enable immediately before set_dma_mode. Hold it
     * masked until mode programming finishes in the following service. */
    c->isa_dma_wanted=true;
}
void nlc_isa_set_dma_mode(unsigned channel,unsigned mode)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!isa_dma_valid(c,channel) || mode!=DMA_MODE_CASCADE) {nlc_linux_warn(true);return;}
    u32 f=irq_save();
    c->owner->io.write(c->owner->io.cookie,0xd4,(channel&3)|4,1);
    c->owner->io.write(c->owner->io.cookie,0xd6,(channel&3)|mode,1);
    if(c->isa_dma_wanted)c->owner->io.write(c->owner->io.cookie,0xd4,channel&3,1);
    irq_restore(f);
}
void nlc_isa_free_dma(unsigned channel) {nlc_isa_disable_dma(channel);}
dma_addr_t nlc_isa_bus(const void *pointer)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || c->core.fault || !pointer || c->owner->dma_phys>0x1000000u-7*PAGE_SIZE)goto bad;
    for(unsigned i=0;i<NLC_COHERENT;i++)if(c->coherent[i].pointer) {
        uintptr_t at=(uintptr_t)pointer,base=(uintptr_t)c->coherent[i].pointer;
        if(at>=base && at-base<c->coherent[i].size)return c->coherent[i].bus+(at-base);
    }
    for(unsigned i=0;i<NLC_SKBS;i++) {
        struct nlc_skb *s=&c->core.skb[i];uintptr_t at=(uintptr_t)pointer,base=(uintptr_t)s->head;
        if(!s->allocated || at<base || at-base>=s->capacity)continue;
        unsigned offset=at-base;u32 bus;
        for(unsigned j=0;j<NLC_DMA_MAPS;j++) {
            struct nlc_dma_map *m=&c->core.maps[j];
            if(m->active && m->skb==s && m->offset==offset && m->direction==NLC_BIDIRECTIONAL)return m->bus;
        }
        if(!nlc_dma_map(&c->core,s,offset,s->capacity-offset,NLC_BIDIRECTIONAL,&bus))return bus;
        break;
    }
bad:
    nlc_linux_warn(true);return UINT32_MAX;
}
void *nlc_isa_bus_pointer(dma_addr_t bus)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c && !c->core.fault && bus<0x1000000u)for(unsigned j=0;j<NLC_DMA_MAPS;j++) {
        struct nlc_dma_map *m=&c->core.maps[j];
        if(m->active && m->direction==NLC_BIDIRECTIONAL && bus==m->bus)
            return m->skb->head+m->offset+(bus-m->bus);
    }
    if(c && !c->core.fault && bus<0x1000000u)for(unsigned i=0;i<NLC_SKBS;i++) {
        struct nlc_skb *s=&c->core.skb[i];
        if(s->allocated && !s->mappings && s->length &&
           bus==c->core.bus+(unsigned)(s->data-c->core.storage))return s->data;
    }
    nlc_linux_warn(true);return NULL;
}
int nlc_isa_skb_cpu(struct sk_buff *s)
{
    struct nlc_linux *c=s && s->dev ? s->dev->context : NULL;
    if(!c || !c->owner->isa || strncmp(c->owner->driver->name,"3c515",7))return 0;
    if(c->core.fault || c->owner->fault_pending)return -EIO;
    for(unsigned i=0;i<NLC_DMA_MAPS;i++) {
        struct nlc_dma_map *m=&c->core.maps[i];
        if(m->active && m->skb==s->slot && m->direction==NLC_BIDIRECTIONAL)
            if(nlc_dma_unmap(&c->core,m->bus,m->length,NLC_BIDIRECTIONAL)) {nlc_linux_warn(true);return -EIO;}
    }
    return 0;
}

void nlc_isa_mask_fault(struct netif *d)
{
    if(!d || !d->isa_dma || !registry_valid || d->isa_claims[2]<0 ||
       !registry_valid(d->isa_claims[2],d->isa_generations[2]))return;
    u32 f=irq_save();d->io.write(d->io.cookie,0xd4,(d->isa_dma&3)|4,1);irq_restore(f);
}
