/* Linux netdevice services backed by the existing native NIC owner.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/mm.h>
#include <ciuki/task.h>
#include "internal.h"
#include <ciuki/kpages.h>
#include <ciuki/ledger.h>
#undef kfree

static struct {struct task *task;struct nlc_linux *context;} active_contexts[NETIF_MAX];
struct nlc_linux *nlc_linux_current(void)
{
    struct nlc_linux *c=0;u32 flags=irq_save();
    for(unsigned i=0;i<ARRAY_SIZE(active_contexts);i++)
        if(active_contexts[i].context && active_contexts[i].task==g_current)c=active_contexts[i].context;
    irq_restore(flags);return c;
}
static void fault(struct nlc_linux *c)
{ if(c) {c->core.fault=true;if(c->owner)c->owner->fault_pending=true;} }
int nlc_linux_enter(struct nlc_linux *c)
{
    if(!c || !c->owner)return -EINVAL;
    u32 flags=irq_save();unsigned free_slot=NETIF_MAX;
    for(unsigned i=0;i<ARRAY_SIZE(active_contexts);i++) {
        if(!active_contexts[i].context)free_slot=i;
        else if(active_contexts[i].task==g_current || active_contexts[i].context==c) {
            irq_restore(flags);return -EBUSY;
        }
    }
    if(free_slot==NETIF_MAX) {irq_restore(flags);return -EBUSY;}
    active_contexts[free_slot].task=g_current;active_contexts[free_slot].context=c;
    irq_restore(flags);
    if(c->opened && c->port && c->port->irq_mask)c->port->irq_mask(c,false);
    return 0;
}
void nlc_linux_leave(struct nlc_linux *c)
{
    if(nlc_linux_active!=c || (c && (c->lock_depth || c->rtnl_owned)))fault(c);
    u32 flags=irq_save();
    for(unsigned i=0;i<ARRAY_SIZE(active_contexts);i++)
        if(active_contexts[i].context==c && active_contexts[i].task==g_current)
            memset(&active_contexts[i],0,sizeof(active_contexts[i]));
    irq_restore(flags);
}
int nlc_linux_init(struct nlc_linux *c,struct netif *d)
{
    if(!c || !d || !d->driver || !d->dma || !d->dma_phys ||
       (d->dma_phys&(PAGE_SIZE-1)) || d->dma_phys>UINT32_MAX-7*PAGE_SIZE ||
       d->driver->dma_pages!=7)return -EINVAL;
    memset(c,0,sizeof(*c));c->owner=d;
    c->pci=(struct pci_dev){.dev={.context=c},.vendor=d->pci.vendor,.device=d->pci.device,
        .subsystem_vendor=d->pci.sub_vendor,.subsystem_device=d->pci.sub_device,
        .location=d->pci,.revision=d->pci.revision,.irq=d->pci.irq_line,.cfg_size=256,
        .devfn=(u8)((d->pci.dev<<3)|d->pci.fn),.bus=&c->bus};
    c->bus.number=d->pci.bus;c->netdev_limit=1;
    /* Ordinary units: one descriptor page and twelve 2 KiB buffers. b44
     * retains two aligned 4 KiB rings plus the filter reserve, leaving
     * eight buffers. Both layouts stay in the same seven-page claim. */
    c->descriptor_pages=!strncmp(d->driver->name,"b44",4) ? 3 : 1;
    unsigned bytes=c->descriptor_pages*PAGE_SIZE;
    return nlc_owner_init(&c->core,d->dma+bytes,d->dma_phys+bytes,7*PAGE_SIZE-bytes);
}
static size_t allocation_charge(size_t size)
{
    if(!size)return 0;
    if(size>KHEAP_MAX_REQUEST)return (size+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    size_t charge=KHEAP_CLASS_MIN;
    while(charge<size+KHEAP_HEADER_BYTES)charge<<=1;
    return charge;
}
void *nlc_linux_alloc(size_t size,bool zero)
{
    struct nlc_linux *c=nlc_linux_active;
    /* Original Linux private records exceed the small heap class. Keep
     * them in the existing NORMAL/MM_NET page owner, not low boot BSS. */
    if(!c || !size || size>16384 || c->core.stopping || c->core.fault)return 0;
    size_t total=allocation_charge(size);
    for(unsigned i=0;i<NLC_ALLOCATIONS;i++)total+=allocation_charge(c->allocation_sizes[i]);
    if(total>65536)return 0;
    for(unsigned i=0;i<NLC_ALLOCATIONS;i++)if(!c->allocations[i]) {
        void *p=size>KHEAP_MAX_REQUEST ? kpages_alloc_owner(size,MM_NET) : (kmalloc)(size);if(!p)return 0;
        if(zero)memset(p,0,size);c->allocations[i]=p;c->allocation_sizes[i]=size;return p;
    }
    return 0;
}
void nlc_linux_free(void *p)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!p)return;
    if(!c)return;
    if(c->native && (c->core.fault || c->owner->fault_pending))return;
    for(unsigned i=0;i<NLC_ALLOCATIONS;i++)if(c->allocations[i]==p) {
        /* Linux timer/NAPI records are embedded in the device's private
         * allocation. Revoke registrations before freeing their containing
         * storage, including disabled timers left by del_timer(). */
        uintptr_t first=(uintptr_t)p;size_t bytes=c->allocation_sizes[i];
        for(unsigned j=0;j<NLC_CALLBACKS;j++) {
            struct nlc_callback *cb=c->core.callbacks[j];
            struct nlc_napi *n=c->core.napi[j];
            if(cb && (uintptr_t)cb>=first && (uintptr_t)cb-first<bytes && cb->running) {fault(c);return;}
            if(n && (uintptr_t)n>=first && (uintptr_t)n-first<bytes && n->running) {fault(c);return;}
        }
        for(unsigned j=0;j<NLC_CALLBACKS;j++) {
            struct nlc_callback *cb=c->core.callbacks[j];
            struct nlc_napi *n=c->core.napi[j];
            if(cb && (uintptr_t)cb>=first && (uintptr_t)cb-first<bytes && nlc_callback_remove(cb)) {fault(c);return;}
            if(n && (uintptr_t)n>=first && (uintptr_t)n-first<bytes && nlc_napi_remove(n)) {fault(c);return;}
        }
        void (*release)(void *)=c->allocation_release[i];
        c->allocation_release[i]=0;
        if(release)release(p);
        c->allocations[i]=0;c->allocation_sizes[i]=0;
        if(bytes>KHEAP_MAX_REQUEST)kpages_free_owner(p,bytes,MM_NET);else (kfree)(p);
        return;
    }
    fault(c);
}
int nlc_linux_allocation_release(void *pointer,void (*release)(void *))
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || !pointer || !release)return -EINVAL;
    for(unsigned i=0;i<NLC_ALLOCATIONS;i++)if(c->allocations[i]==pointer) {
        if(c->allocation_release[i])return -EBUSY;
        c->allocation_release[i]=release;return 0;
    }
    return -EINVAL;
}
void nlc_linux_release(struct nlc_linux *c)
{
    /* Caller must prove hardware idle before entering release. Outstanding
     * mappings or callbacks make release fail closed and retain everything. */
    if(!c || nlc_linux_active!=c)return;
    if(nlc_owner_stop(&c->core)) {fault(c);return;}
    for(unsigned i=0;i<NLC_DMA_MAPS;i++)if(c->core.maps[i].active) {fault(c);return;}
    for(unsigned i=0;i<NLC_ALLOCATIONS;i++)if(c->allocations[i]) {
        nlc_linux_free(c->allocations[i]);
    }
    c->netdev=0;memset(c->netdevs,0,sizeof(c->netdevs));c->registered=false;
}
void nlc_linux_lock(spinlock_t *l)
{
    (void)l;struct nlc_linux *c=nlc_linux_active;
    if(!c)return;
    if(c->native) {c->lock_depth++;return;}
    uint32_t flags=irq_save();if(!c->lock_depth++)c->lock_flags=flags;
}
void nlc_linux_unlock(spinlock_t *l)
{
    (void)l;struct nlc_linux *c=nlc_linux_active;
    if(!c || !c->lock_depth) {fault(c);return;}
    if(c->native) {c->lock_depth--;return;}
    if(!--c->lock_depth)irq_restore(c->lock_flags);
}
unsigned long nlc_linux_spin_save(spinlock_t *l)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c && c->native) {nlc_linux_lock(l);return 0;}
    return irq_save();
}
void nlc_linux_spin_restore(spinlock_t *l,unsigned long flags)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c && c->native)nlc_linux_unlock(l);else irq_restore((u32)flags);
}
unsigned long nlc_linux_now(void)
{
    struct nlc_linux *c=nlc_linux_active;
    return c ? (unsigned long)c->owner->io.now(c->owner->io.cookie) : 0;
}
void nlc_linux_delay(unsigned us)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c && c->native && c->operation_deadline && net_expired(c->owner,c->operation_deadline)) {fault(c);return;}
    if(c && c->owner->io.delay(c->owner->io.cookie,us))fault(c);
}
void nlc_linux_sleep(unsigned ms)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c)return;
    if(c->native && c->operation_deadline && net_expired(c->owner,c->operation_deadline)) {fault(c);return;}
    uint32_t flags=irq_save();irq_restore(flags);
    if(c->lock_depth || !(flags&0x200)) {fault(c);return;}
    c->owner->io.sleep(c->owner->io.cookie,ms);
}
bool nlc_linux_warn(bool bad) {if(bad)fault(nlc_linux_active);return bad;}
struct net_device *nlc_linux_alloc_netdev(size_t size)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || !c->netdev_limit || c->netdev_limit>ARRAY_SIZE(c->netdevs) ||
       size>SIZE_MAX-sizeof(struct net_device)-63)return 0;
    unsigned slot=0;while(slot<c->netdev_limit && c->netdevs[slot])slot++;
    if(slot==c->netdev_limit)return 0;
    struct net_device *n=nlc_linux_alloc(sizeof(*n)+size+63,true);
    if(!n)return 0;
    n->private=(void *)(((uintptr_t)(n+1)+63)&~(uintptr_t)63);n->context=c;n->ethtool=&n->ethtool_storage;n->tstats=&n->stats;n->mtu=ETH_DATA_LEN;n->max_mtu=ETH_DATA_LEN;
    n->flags=IFF_ALLMULTI|IFF_MULTICAST;n->queue_stopped=true;
    if(slot)ksnprintf(n->name,sizeof(n->name),"%s.%u",c->owner->owner,slot);
    else ksnprintf(n->name,sizeof(n->name),"%s",c->owner->owner);
    c->netdevs[slot]=n;if(!c->netdev)c->netdev=n;return n;
}
void nlc_linux_free_netdev(struct net_device *n)
{
    if(!n)return;
    struct nlc_linux *c=n->context;
    if(n->registered || n->running) {fault(c);return;}
    unsigned slot=0;while(slot<ARRAY_SIZE(c->netdevs) && c->netdevs[slot]!=n)slot++;
    if(slot==ARRAY_SIZE(c->netdevs)) {fault(c);return;}
    c->netdevs[slot]=0;
    if(c->netdev==n)c->netdev=c->netdevs[0] ? c->netdevs[0] : c->netdevs[1];
    nlc_linux_free(n);
}
bool nlc_linux_valid_mac(const u8 *a)
{
    unsigned bits=0;for(unsigned i=0;i<ETH_ALEN;i++)bits|=a[i];
    return bits && !(a[0]&1);
}
void nlc_linux_random_mac(struct net_device *n)
{
    /* The owner's MAC policy refuses missing permanent station addresses. */
    memset(n->dev_addr,0,ETH_ALEN);fault(n->context);
}
int nlc_linux_eth_validate(struct net_device *n)
{ return n && nlc_linux_valid_mac(n->dev_addr) ? 0 : -EADDRNOTAVAIL; }
int nlc_linux_eth_mac(struct net_device *n,void *p)
{ (void)n;(void)p;return -EOPNOTSUPP; }
int nlc_linux_register_netdev(struct net_device *n)
{
    if(!n || !n->context || n->registered || !n->netdev_ops)return -EINVAL;
    int e=nlc_linux_eth_validate(n);if(e)return e;
    if(n->context->core.fault)return -EIO;
    /* The copied-frame owner produces linear frames without offload or
     * jumbo metadata. Configure the original driver before publication. */
    if(n->netdev_ops->ndo_set_features) {
        e=n->netdev_ops->ndo_set_features(n,0);if(e)return e;
    }
    n->features=n->hw_features=n->vlan_features=0;n->max_mtu=ETH_DATA_LEN;
    /* register_netdevice copies a permanent device address before publish;
     * original remove/shutdown callbacks restore exactly that address. */
    if(!n->addr_assign_type)memcpy(n->perm_addr,n->dev_addr,ETH_ALEN);
    n->registered=n->context->registered=true;return 0;
}
void nlc_linux_unregister_netdev(struct net_device *n)
{
    if(!n || !n->registered)return;
    if(n->running && n->netdev_ops->ndo_stop(n)) {fault(n->context);return;}
    n->running=false;n->registered=false;n->context->registered=false;
    for(unsigned i=0;i<ARRAY_SIZE(n->context->netdevs);i++)
        if(n->context->netdevs[i] && n->context->netdevs[i]->registered)n->context->registered=true;
}
struct sk_buff *nlc_linux_alloc_skb(struct net_device *n,unsigned size)
{
    if(!n || !n->context)return 0;
    struct nlc_linux *c=n->context;
    struct nlc_skb *slot=nlc_skb_alloc(&c->core,size);
    if(!slot)return 0;
    unsigned i=(unsigned)(slot-c->core.skb);
    struct sk_buff *s=&c->skb[i];
    *s=(struct sk_buff){.slot=slot,.dev=n,.head=slot->head,.data=slot->data};return s;
}
void *nlc_linux_skb_put(struct sk_buff *s,unsigned len)
{
    if(!s || !s->slot)return 0;
    if(nlc_isa_skb_cpu(s))return NULL;
    void *p=nlc_skb_put(s->slot,len);
    s->data=s->slot->data;s->len=s->slot->length;return p;
}
void nlc_linux_free_skb(struct sk_buff *s)
{
    if(!s || !s->slot)return;
    struct nlc_linux *c=s->dev ? s->dev->context : 0;
    if(c && c->native && (c->core.fault || c->owner->fault_pending))return;
    if(nlc_isa_skb_cpu(s))return;
    if(!nlc_skb_free(s->slot)) {
        nlc_native_skb_retired(c,s);memset(s,0,sizeof(*s));
    }
}
u16 nlc_linux_eth_type(struct sk_buff *s,struct net_device *n)
{
    if(!s) {if(n)fault(n->context);return 0;}
    if(s->len<ETH_HLEN)return 0;
    /* Retain the Ethernet header: the native copied-frame consumer needs it.
     * Linux's protocol classification is private metadata at this seam. */
    return (u16)(s->data[12]|((u16)s->data[13]<<8));
}
int nlc_linux_rx(struct sk_buff *s)
{
    if(!s || !s->dev)return -EINVAL;
    struct nlc_linux *c=s->dev->context;
    if(c->native && s->dev==c->netdevs[1] &&
       (!c->owner->sibling || c->owner->sibling->administratively_down)) {
        s->dev->stats.rx_dropped++;nlc_linux_free_skb(s);return 0;
    }
    if(c->native && (s->len<ETH_HLEN || s->len>NET_FRAME_MAX)) {
        s->dev->stats.rx_errors++;s->dev->stats.rx_dropped++;nlc_linux_free_skb(s);return 0;
    }
    /* SCd must leave hardware VLAN stripping enabled as an interrupt
     * erratum workaround. A stripped tagged frame is never untagged LAN. */
    if(c->native && s->vlan_present) {
        s->dev->stats.rx_dropped++;nlc_linux_free_skb(s);return 0;
    }
    int e=nlc_rx_submit(&c->core,s->slot);
    if(e)nlc_linux_free_skb(s);
    return e;
}
void nlc_linux_tx_update(struct net_device *n)
{
    if(n && n->context)n->context->tx_deadline=
        n->context->owner->io.now(n->context->owner->io.cookie)+NET_TX_TIMEOUT_MS;
}
size_t nlc_linux_strscpy(char *to,const char *from,size_t size)
{
    size_t n=0;if(!size)return (size_t)-1;
    while(n+1<size && from[n]) {to[n]=from[n];n++;}to[n]=0;
    return from[n] ? (size_t)-1 : n;
}
u32 nlc_linux_crc(int length,const u8 *data)
{
    u32 crc=~0u;
    for(int i=0;i<length;i++)for(unsigned bit=0;bit<8;bit++) {
        unsigned carry=((crc>>31)^(data[i]>>bit))&1;
        crc<<=1;if(carry)crc^=0x04c11db7;
    }
    return crc;
}
static void timer_run(struct nlc_callback *cb)
{ struct timer_list *t=container_of(cb,struct timer_list,cb);t->function(t); }
static int napi_poll(struct nlc_napi *core,int budget)
{
    struct napi_struct *n=container_of(core,struct napi_struct,core);
    return n->poll(n,budget);
}
void nlc_linux_napi_add(struct net_device *d,struct napi_struct *n,int (*poll)(struct napi_struct *,int))
{
    if(!d || !n || !poll) {fault(nlc_linux_active);return;}
    n->dev=d;n->poll=poll;
    if(nlc_napi_add(&d->context->core,&n->core,napi_poll,64))fault(d->context);
}
void nlc_linux_napi_enable(struct napi_struct *n)
{if(nlc_napi_enable(&n->core))fault(n->dev->context);}
void nlc_linux_napi_disable(struct napi_struct *n)
{if(nlc_napi_disable(&n->core))fault(n->dev->context);}
void nlc_linux_napi_del(struct napi_struct *n)
{if(nlc_napi_remove(&n->core))fault(n->dev->context);}
bool nlc_linux_napi_schedule(struct napi_struct *n)
{return nlc_napi_schedule(&n->core);}
void nlc_linux_timer_setup(struct timer_list *t,void (*fn)(struct timer_list *),unsigned flags)
{
    (void)flags;struct nlc_linux *c=nlc_linux_active;
    if(!c)return;
    for(unsigned i=0;i<NLC_CALLBACKS;i++)if(c->core.callbacks[i]==&t->cb) {
        if(t->cb.pending || t->cb.running || nlc_callback_remove(&t->cb)) {fault(c);return;}
        break;
    }
    t->function=fn;t->shutdown=false;if(nlc_callback_init(&c->core,&t->cb,timer_run))fault(c);
}
void nlc_linux_timer_add(struct timer_list *t)
{
    if(!t || t->shutdown)return;
    if(t->cb.owner && !t->cb.owner->stopping)t->cb.disabled=false;
    struct nlc_linux *c=nlc_linux_active;if(!c)return;
    u64 now=c->owner->io.now(c->owner->io.cookie);
    s32 delta=(s32)((u32)t->expires-(u32)now);
    /* Linux i686 jiffies wrap at 32 bits; the native timer owner uses 64.
     * An expired timer is due now, not at the previous 49-day epoch. */
    if(nlc_callback_schedule(&t->cb,delta>0 ? now+(u32)delta : now))fault(c);
}
int nlc_linux_timer_del(struct timer_list *t)
{
    if(!t || !t->cb.owner)return 0;
    bool pending=t->cb.pending;
    if(nlc_callback_cancel(&t->cb))fault(nlc_linux_active);
    return pending;
}
static bool io_offset(struct nlc_linux *c,const volatile void *pointer,unsigned width,unsigned *offset)
{
    if(!c || (width!=1 && width!=2 && width!=4))return false;
    struct netif *d=c->owner;
    uintptr_t base=d->mmio ? (uintptr_t)d->mmio : (uintptr_t)d->base;
    uintptr_t address=(uintptr_t)pointer;
    if(address<base || d->driver->aperture<width ||
       address-base>d->driver->aperture-width || (address&(width-1))) {fault(c);return false;}
    *offset=(unsigned)(address-base);return true;
}
u32 nlc_linux_read_raw(struct nlc_linux *c,unsigned offset,unsigned width)
{
    if(c->registers.read)return c->registers.read(c->registers.cookie,offset,width);
    if(c->owner->mmio && width!=4) {
        return NLC_MMIO_NARROW_READ(c->owner->mmio,offset,width);
    }
    return net_read(c->owner,offset,width);
}
void nlc_linux_write_raw(struct nlc_linux *c,unsigned offset,u32 v,unsigned width)
{
    if(c->registers.write) {c->registers.write(c->registers.cookie,offset,v,width);return;}
    if(c->owner->mmio && width!=4) {
        NLC_MMIO_NARROW_WRITE(c->owner->mmio,offset,v,width);
        return;
    }
    net_write(c->owner,offset,v,width);
}
u32 nlc_linux_read(const volatile void *p,unsigned width)
{
    struct nlc_linux *c=nlc_linux_active;unsigned offset;
    if(!io_offset(c,p,width,&offset))return UINT32_MAX;
    u32 value=nlc_linux_read_raw(c,offset,width);
    /* Linux handlers such as 8139cp check the mask before reading causes.
     * The worker sees its requested mask while the native top half keeps
     * the physical source masked until the serialized pass completes. */
    if(c->native && c->port && offset==c->port->mask_reg && width==c->port->irq_width &&
       value!=(width==2 ? 0xffffu : UINT32_MAX))return c->desired_mask;
    if(c->native && c->port && offset==c->port->status_reg && width==c->port->irq_width) {
        value|=c->replay;c->replay=0;
    }
    return value;
}
void nlc_linux_write(u32 v,volatile void *p,unsigned width)
{
    struct nlc_linux *c=nlc_linux_active;unsigned offset;
    if(!io_offset(c,p,width,&offset))return;
    if(c->native && (c->core.fault || c->owner->fault_pending))return;
    /* Original handlers/polls can rearm their own mask. The native worker
     * owns that rearm, after its complete bounded pass and fault checks. */
    if(c->native && c->port && offset==c->port->mask_reg && width==c->port->irq_width) {
        if(v)c->desired_mask=v;
        v=0;
    }
    nlc_linux_write_raw(c,offset,v,width);
}
bool nlc_linux_mapping(struct nlc_linux *c,u64 bus,unsigned bytes,
                       enum nlc_dma_direction direction,const void *pointer)
{
    if(!c || !bytes || bus>UINT32_MAX)return false;
    for(unsigned i=0;i<NLC_DMA_MAPS;i++) {
        const struct nlc_dma_map *m=&c->core.maps[i];
        if(m->active && m->bus==bus && m->length==bytes && m->direction==direction &&
           m->skb && m->skb->allocated && m->skb->mappings==1 &&
           (!pointer || m->skb->head+m->offset==pointer))return true;
    }
    return false;
}
bool nlc_linux_coherent(struct nlc_linux *c,const void *pointer,dma_addr_t bus,unsigned bytes)
{
    if(!c || !bytes)return false;
    for(unsigned i=0;i<NLC_COHERENT;i++)if(c->coherent[i].pointer) {
        uintptr_t first=(uintptr_t)c->coherent[i].pointer,address=(uintptr_t)pointer;
        if(address>=first && address-first<=c->coherent[i].size &&
           bytes<=c->coherent[i].size-(address-first) &&
           bus==c->coherent[i].bus+(address-first))return true;
    }
    return false;
}
void nlc_linux_dma_error(struct nlc_linux *c,dma_addr_t bus,enum nlc_dma_direction direction)
{
    for(unsigned i=0;i<NLC_DMA_MAPS;i++) {
        struct nlc_dma_map *m=&c->core.maps[i];
        if(m->active && m->bus==bus && m->direction==direction) {
            if(!m->error_counted) {
                unsigned port=0;
                if(m->skb) {
                    unsigned slot=(unsigned)(m->skb-c->core.skb);
                    if(slot<NLC_SKBS && c->netdevs[1] && c->skb[slot].dev==c->netdevs[1])port=1;
                }
                if(direction==NLC_TO_DEVICE)c->software_tx_errors[port]++;
                else c->software_rx_errors[port]++;
                m->error_counted=true;
            }
            return;
        }
    }
    fault(c);
}
u8 nlc_linux_inb(unsigned long port)
{
    struct nlc_linux *c=nlc_linux_active;
    /* SiS APC CMOS access needs the native fs_cmos_read accessor and an
     * explicit guarded bridge transaction, not an unrestricted port API. */
    if(c && port>=c->owner->base && port-c->owner->base<c->owner->driver->aperture)
        return (u8)c->owner->io.read(c->owner->io.cookie,(u16)port,1);
    fault(c);return 0xff;
}
void nlc_linux_outb(u8 value,unsigned long port)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c && port>=c->owner->base && port-c->owner->base<c->owner->driver->aperture)
        c->owner->io.write(c->owner->io.cookie,(u16)port,value,1);
    else fault(c);
}
static u32 config_read(struct pci_dev *p,unsigned off)
{
    struct netif *d=p->dev.context->owner;const struct pci_func *location=&p->location;
    uint32_t flags=irq_save();
    d->io.write(d->io.cookie,0xcf8,0x80000000u|(u32)location->bus<<16|
        (u32)location->dev<<11|(u32)location->fn<<8|(off&~3u),4);
    u32 value=d->io.read(d->io.cookie,0xcfc,4);irq_restore(flags);return value;
}
int nlc_linux_config_read(struct pci_dev *p,unsigned off,unsigned width,void *out)
{
    if(!p || !p->dev.context || !out || off>256-width ||
       (width!=1 && width!=2 && width!=4) || (off&(width-1)))return -EINVAL;
    u32 value=config_read(p,off)>>(8*(off&3));
    if(width==1)*(u8 *)out=(u8)value;
    else if(width==2)*(u16 *)out=(u16)value;
    else *(u32 *)out=value;
    return 0;
}
int nlc_linux_config_write(struct pci_dev *p,unsigned off,unsigned width,u32 value)
{
    if(!p || !p->dev.context || off>256-width ||
       (width!=1 && width!=2 && width!=4) || (off&(width-1)))return -EINVAL;
    struct netif *d=p->dev.context->owner;const struct pci_func *location=&p->location;
    uint32_t flags=irq_save();
    d->io.write(d->io.cookie,0xcf8,0x80000000u|(u32)location->bus<<16|
        (u32)location->dev<<11|(u32)location->fn<<8|(off&~3u),4);
    d->io.write(d->io.cookie,(u16)(0xcfc+(off&3)),value,width);
    irq_restore(flags);return 0;
}
int nlc_linux_pci_enable(struct pci_dev *p)
{
    if(!p || !p->dev.context)return -EINVAL;
    struct netif *d=p->dev.context->owner;
    unsigned decode=d->mmio ? 2 : 1;u16 command=0;
    int e=nlc_linux_config_read(p,4,2,&command);
    return e ? e : (command&decode) ? 0 : -EIO;
}
void nlc_linux_pci_master(struct pci_dev *p)
{
    if(!p || p->dev.context!=nlc_linux_active) {fault(nlc_linux_active);return;}
    struct nlc_linux *c=p->dev.context;
    if(c->core.fault || c->core.stopping) {fault(c);return;}
    /* Defer probe's early request. r8169 up/resume calls this again after
     * coherent rings and all streaming RX buffers have been published. */
    bool rx=false;
    for(unsigned i=0;i<NLC_DMA_MAPS;i++)if(c->core.maps[i].active &&
        c->core.maps[i].direction==NLC_FROM_DEVICE)rx=true;
    if(!rx)return;
    u16 command=0,check=0;
    if(nlc_linux_config_read(p,4,2,&command) || nlc_linux_config_write(p,4,2,command|4u) ||
       nlc_linux_config_read(p,4,2,&check) || check!=(u16)(command|4u))fault(c);
}
int nlc_linux_regions(struct pci_dev *p,const char *name)
{(void)name;return p && p->dev.context && p->dev.context->owner->claims[0]>=0 ? 0 : -ENODEV;}
void *nlc_linux_iomap(struct pci_dev *p,unsigned bar,unsigned long size)
{
    if(!p || !p->dev.context)return 0;
    struct netif *d=p->dev.context->owner;
    if(bar!=nlc_netif_bar(d) || bar>=6 || (size && size>d->driver->aperture))return 0;
    return d->mmio ? (void *)d->mmio : (void *)(uintptr_t)d->base;
}
void nlc_linux_iounmap(struct pci_dev *p,void *mapping)
{
    if(!p || !p->dev.context)return;
    if(mapping!=nlc_linux_iomap(p,nlc_netif_bar(p->dev.context->owner),0))fault(p->dev.context);
    /* Actual revoke belongs to the netif stop proof and registry lifecycle. */
}
const char *nlc_linux_pci_name(struct pci_dev *p)
{return p && p->dev.context ? p->dev.context->owner->owner : "netlinux";}
struct pci_dev *nlc_linux_pci_get(u16 vendor,u16 device,struct pci_dev *previous)
{
    struct nlc_linux *c=nlc_linux_active;if(!c || previous)return 0;
    /* Enumerate the existing registry inventory, never scan PCI hardware. */
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *f=pci_get(i);
        if(!f || f->vendor!=vendor || f->device!=device)continue;
        for(unsigned j=0;j<ARRAY_SIZE(c->auxiliary);j++)if(!c->auxiliary_used[j]) {
            struct pci_dev *p=&c->auxiliary[j];
            *p=(struct pci_dev){.dev={.context=c},.location=*f,.vendor=f->vendor,.device=f->device,
                .revision=f->revision,.devfn=(u8)((f->dev<<3)|f->fn),.cfg_size=256};
            c->auxiliary_used[j]=true;return p;
        }
        return 0;
    }
    return 0;
}
void nlc_linux_pci_put(struct pci_dev *p)
{
    if(!p)return;
    struct nlc_linux *c=nlc_linux_active;if(!c)return;
    for(unsigned j=0;j<ARRAY_SIZE(c->auxiliary);j++)if(p==&c->auxiliary[j] && c->auxiliary_used[j]) {
        c->auxiliary_used[j]=false;memset(p,0,sizeof(*p));return;
    }
    fault(c);
}
void *nlc_linux_drvdata(struct device *d)
{return d && d->context ? d->context->pci.driver_data : 0;}
int nlc_linux_pci_register(struct pci_driver *p) {(void)p;return -EOPNOTSUPP;}
void nlc_linux_pci_unregister(struct pci_driver *p) {(void)p;}
void *nlc_linux_request_region(unsigned long start,unsigned long size,const char *name)
{
    (void)name;struct nlc_linux *c=nlc_linux_active;
    if(c && c->port && c->port->isa_probe && start==c->owner->base &&
       size==c->owner->driver->aperture)return c->owner;
    return 0;
}
int nlc_linux_dma_mask(struct device *dev,u64 mask)
{
    if(!dev || !dev->context || !mask || mask>UINT32_MAX)return -EIO;
    struct netif *d=dev->context->owner;
    return d->dma_phys && (u64)d->dma_phys+7*PAGE_SIZE-1<=mask ? 0 : -EIO;
}
void *nlc_linux_dma_alloc(struct device *dev,size_t size,dma_addr_t *bus,unsigned flags)
{
    (void)flags;
    if(!dev || !dev->context || !bus || !size)return 0;
    struct nlc_linux *c=dev->context;
    unsigned limit=c->descriptor_pages*PAGE_SIZE-(c->native ? NLC_FILTER_RESERVE : 0);
    if(size>limit || c->core.stopping || c->core.fault)return 0;
    /* First fit over borrowed descriptor pages. b44 tables retain 4 KiB
     * alignment; ordinary units use 256-byte alignment. Reopen reuses
     * retired coherent extents without consuming frame storage. */
    for(unsigned offset=0;offset<=limit-size;offset+=(c->descriptor_pages>1 ? PAGE_SIZE : 256)) {
        bool overlap=false;
        for(unsigned i=0;i<NLC_COHERENT;i++)if(c->coherent[i].pointer) {
            unsigned start=c->coherent[i].bus-c->owner->dma_phys;
            if(offset<start+c->coherent[i].size && start<offset+size)overlap=true;
        }
        if(overlap)continue;
        for(unsigned i=0;i<NLC_COHERENT;i++)if(!c->coherent[i].pointer) {
            void *p=c->owner->dma+offset;*bus=c->owner->dma_phys+offset;
            c->coherent[i].pointer=p;c->coherent[i].size=size;c->coherent[i].bus=*bus;
            memset(p,0,size);return p;
        }
        return 0;
    }
    return 0;
}
void nlc_linux_dma_free(struct device *dev,size_t size,void *pointer,dma_addr_t bus)
{
    if(!dev || !dev->context)return;
    struct nlc_linux *c=dev->context;
    if(c->native && (c->core.fault || c->owner->fault_pending))return;
    for(unsigned i=0;i<NLC_COHERENT;i++)if(c->coherent[i].pointer==pointer) {
        if(c->coherent[i].size!=size || c->coherent[i].bus!=bus) {fault(c);return;}
        memset(&c->coherent[i],0,sizeof(c->coherent[i]));return;
    }
    fault(c);
}
static enum nlc_dma_direction map_direction(int direction)
{return direction==DMA_TO_DEVICE ? NLC_TO_DEVICE : direction==DMA_FROM_DEVICE ? NLC_FROM_DEVICE : NLC_BIDIRECTIONAL;}
dma_addr_t nlc_linux_dma_map(struct device *dev,void *pointer,size_t size,int direction)
{
    if(!dev || !dev->context)return 0;
    struct nlc_linux *c=dev->context;
    if(size>UINT32_MAX || direction<DMA_BIDIRECTIONAL || direction>DMA_FROM_DEVICE) {fault(c);return 0;}
    for(unsigned i=0;i<NLC_SKBS;i++) {
        struct nlc_skb *s=&c->core.skb[i];
        uintptr_t p=(uintptr_t)pointer,head=(uintptr_t)s->head;
        if(s->allocated && p>=head && p-head<s->capacity) {
            uint32_t bus=0;
            if(nlc_dma_map(&c->core,s,(unsigned)(p-head),(unsigned)size,map_direction(direction),&bus))return 0;
            return bus;
        }
    }
    fault(c);return 0;
}
void nlc_linux_dma_unmap(struct device *dev,dma_addr_t bus,size_t size,int direction)
{
    if(!dev || !dev->context)return;
    struct nlc_linux *c=dev->context;
    if(c->native && (c->core.fault || c->owner->fault_pending))return;
    if(size>UINT32_MAX || direction<DMA_BIDIRECTIONAL || direction>DMA_FROM_DEVICE ||
       nlc_dma_unmap(&c->core,bus,(unsigned)size,map_direction(direction)))fault(c);
}
int nlc_linux_request_irq(unsigned irq,irqreturn_t (*fn)(int,void *),unsigned flags,const char *name,void *cookie)
{
    (void)flags;(void)name;struct nlc_linux *c=nlc_linux_active;
    if(!c || !fn || irq!=c->pci.irq || c->interrupt)return -EINVAL;
    c->interrupt=fn;c->irq_cookie=cookie;c->irq_enabled=true;return 0;
}
void nlc_linux_free_irq(unsigned irq,void *cookie)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || irq!=c->pci.irq || cookie!=c->irq_cookie) {fault(c);return;}
    c->irq_enabled=false;c->interrupt=0;c->irq_cookie=0;
}
void nlc_linux_irq_enable(unsigned irq,bool enable)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || irq!=c->pci.irq) {fault(c);return;}
    c->irq_enabled=enable;
}
int nlc_linux_mii_link(struct mii_if_info *m)
{
    if(!m || !m->dev || !m->mdio_read)return 0;
    int first=m->mdio_read(m->dev,m->phy_id,MII_BMSR);
    int status=m->mdio_read(m->dev,m->phy_id,MII_BMSR);
    int control=m->mdio_read(m->dev,m->phy_id,MII_BMCR);
    if(first<0 || status<0 || control<0 || status==0xffff || control==0xffff) {fault(m->dev->context);return 0;}
    return (status&BMSR_LSTATUS) && (!(control&BMCR_ANENABLE) ||
        (!(control&BMCR_ANRESTART) && (status&BMSR_ANEGCOMPLETE)));
}
int nlc_linux_mii_restart(struct mii_if_info *m)
{
    if(!m || !m->dev || !m->mdio_read || !m->mdio_write)return -EINVAL;
    int control=m->mdio_read(m->dev,m->phy_id,MII_BMCR);
    if(control<0 || control==0xffff)return -EIO;
    if(!(control&BMCR_ANENABLE))return -EINVAL;
    m->mdio_write(m->dev,m->phy_id,MII_BMCR,control|BMCR_ANRESTART);return 0;
}
void nlc_linux_mii_get(struct mii_if_info *m,struct ethtool_link_ksettings *k)
{
    memset(k,0,sizeof(*k));
    if(!m || !m->dev)return;
    /* The native owner reports negotiated media, not an invented PHY mode. */
    k->base.speed=m->dev->context->owner->speed;
    k->base.duplex=m->full_duplex ? DUPLEX_FULL : DUPLEX_HALF;
    k->base.autoneg=!m->force_media;
}
int nlc_linux_mii_set(struct mii_if_info *m,const struct ethtool_link_ksettings *k)
{(void)m;(void)k;return -EOPNOTSUPP;}
