/* Existing netif owner -> complete Linux driver callbacks.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kpages.h>
#include <ciuki/ledger.h>
#include "internal.h"
#include "native.h"
static struct vfs *firmware_vfs;
/* The native power owner retains the seven-page arena across stop/probe.
 * Preserve receive-mode ownership in its reserved descriptor-page tail;
 * original Linux keeps the netdev record itself across this transition. */
struct filter_cache {u32 magic,count,flags,checksum;u8 addresses[32][6];};
_Static_assert(sizeof(struct filter_cache)<=NLC_FILTER_RESERVE,"filter cache extent");
#define FILTER_MAGIC 0x46434c4eu
static struct filter_cache *filter_cache(struct nlc_linux *c)
{
    unsigned index=c->netdev==c->netdevs[1];
    return (struct filter_cache *)(c->owner->dma+c->descriptor_pages*PAGE_SIZE-NLC_FILTER_RESERVE)+index;
}
_Static_assert(2*sizeof(struct filter_cache)<=NLC_FILTER_RESERVE,"two port filters");
static u32 filter_checksum(const struct filter_cache *p)
{
    u32 hash=p->count^p->flags^0x6d2b79f5u;
    const u8 *bytes=(const void *)p->addresses;
    for(unsigned i=0;i<sizeof(p->addresses);i++)hash=(hash^bytes[i])*16777619u;
    return hash;
}
static int filter_save(struct nlc_linux *c)
{
    struct net_device *n=c->netdev;struct filter_cache *p=filter_cache(c);
    if(n->multicast_count>ARRAY_SIZE(n->multicast)) {nlc_linux_warn(true);return -EIO;}
    memset(p,0,sizeof(*p));p->count=n->multicast_count;p->flags=n->flags&(IFF_PROMISC|IFF_ALLMULTI);
    for(unsigned i=0;i<p->count;i++)memcpy(p->addresses[i],n->multicast[i].addr,6);
    p->checksum=filter_checksum(p);nlc_dma_barrier();p->magic=FILTER_MAGIC;
    return 0;
}
static int filter_restore(struct nlc_linux *c)
{
    const struct filter_cache *p=filter_cache(c);struct net_device *n=c->netdev;
    if(!p->magic)return 0;
    if(p->magic!=FILTER_MAGIC || p->count>ARRAY_SIZE(n->multicast) ||
       (p->flags&~(IFF_PROMISC|IFF_ALLMULTI)) || p->checksum!=filter_checksum(p))return -EIO;
    for(unsigned i=0;i<p->count;i++)if(!(p->addresses[i][0]&1))return -EIO;
    n->flags=(n->flags&~(IFF_PROMISC|IFF_ALLMULTI))|p->flags;n->multicast_count=p->count;
    for(unsigned i=0;i<p->count;i++)memcpy(n->multicast[i].addr,p->addresses[i],6);
    return 0;
}
void nlc_native_firmware_bind(struct vfs *v) {firmware_vfs=v;}
static const struct nlc_port_ops *port_for(const struct netif *d)
{
    if(!d || !d->driver)return 0;
    if(!strncmp(d->driver->name,"forcedeth",10))return &nlc_forcedeth_port;
    if(!strncmp(d->driver->name,"sis900",7))return &nlc_sis900_port;
    if(!strncmp(d->driver->name,"r8169",6))return &nlc_r8169_port;
    if(d->driver==&nlc_net_8139cp)return &nlc_8139cp_port;
    if(d->driver==&nlc_net_natsemi)return &nlc_natsemi_port;
    if(d->driver==&nlc_net_epic100)return &nlc_epic100_port;
    if(d->driver==&nlc_net_velocity)return &nlc_velocity_port;
    if(d->driver==&nlc_net_b44)return &nlc_b44_port;
    if(d->driver==&nlc_net_skge)return &nlc_skge_port;
    if(d->driver==&nlc_net_sky2)return &nlc_sky2_port;
    if(d->driver==&nlc_net_3c515)return &nlc_3c515_port;
    if(d->driver==&nlc_net_3c509)return &nlc_3c509_port;
    if(d->driver==&nlc_net_ne_isa)return &nlc_ne_isa_port;
    /* fx-cardbus round 2: the 16-bit PC Card NICs (pccard.c) */
    if(d->driver==&nlc_net_pcnet_cs)return &nlc_pcnet_cs_port;
    if(d->driver==&nlc_net_3c589_cs)return &nlc_3c589_cs_port;
    return 0;
}
static int failed(struct nlc_linux *c)
{
    if(c) {c->core.fault=true;c->owner->fault_pending=true;}
    return -EIO;
}
static bool healthy(struct nlc_linux *c)
{return c && !c->core.fault && !c->owner->fault_pending;}
/* This reader has no implicit active context and is safe in the top half.
 * All register numbers are fixed by the admitted driver, within its claim. */
static u32 read_device(struct netif *d,unsigned reg,unsigned width)
{
    struct nlc_linux *c=d->driver_context;
    if(c)return nlc_linux_read_raw(c,reg,width);
    if(d->mmio && width!=4)return NLC_MMIO_NARROW_READ(d->mmio,reg,width);
    return net_read(d,reg,width);
}
bool nlc_native_idle(struct netif *d)
{
    const struct nlc_port_ops *port=port_for(d);if(!port)return false;
    if(port->idle)return port->idle(d);
    if(port==&nlc_forcedeth_port) {
        u32 tx=read_device(d,0x84,4),rx=read_device(d,0x94,4);
        u32 ts=read_device(d,0x88,4),rs=read_device(d,0x98,4);
        u32 reset=read_device(d,0x144,4);
        return tx!=UINT32_MAX && rx!=UINT32_MAX && ts!=UINT32_MAX &&
            rs!=UINT32_MAX && reset!=UINT32_MAX && !((tx|rx|ts|rs)&1) && !(reset&0x10);
    }
    u32 command=read_device(d,port==&nlc_sis900_port ? 0 : 0x37,
                            port==&nlc_sis900_port ? 4 : 1);
    return port==&nlc_sis900_port ? command!=UINT32_MAX && !(command&0x135) :
        command!=0xff && !(command&0x1c);
}
static const struct pci_device_id *match_id(const struct pci_driver *driver,const struct pci_dev *p)
{
    for(const struct pci_device_id *id=driver->id_table;id && id->vendor;id++)
        if((id->vendor==PCI_ANY_ID || id->vendor==p->vendor) &&
           (id->device==PCI_ANY_ID || id->device==p->device) &&
           (id->subvendor==PCI_ANY_ID || id->subvendor==p->subsystem_vendor) &&
           (id->subdevice==PCI_ANY_ID || id->subdevice==p->subsystem_device))return id;
    return 0;
}
int nlc_native_init(struct netif *d)
{
    if(!d || d->driver_context || !port_for(d))return -EINVAL;
    struct nlc_linux *c=kpages_alloc_owner(sizeof(*c),MM_NET);if(!c)return -ENOMEM;
    int e=nlc_linux_init(c,d);
    if(e) {kpages_free_owner(c,sizeof(*c),MM_NET);return e;}
    d->driver_context=c;c->port=port_for(d);c->native=true;c->record_owned=true;
    e=nlc_linux_enter(c);if(e)return e;
    const struct pci_driver *driver=c->port->driver ? c->port->driver() : 0;
    const struct pci_device_id *id=driver ? match_id(driver,&c->pci) : 0;
    e=nlc_linux_firmware_bind(c,firmware_vfs);
    if(!e)e=c->port->isa_probe ? c->port->isa_probe(c) : id ? driver->probe(&c->pci,id) : -ENODEV;
    c->probed=!e;
    if(!e && (!healthy(c) || !c->netdev || !c->registered))e=failed(c);
    if(!e)for(unsigned i=0;i<ARRAY_SIZE(c->netdevs);i++)if(c->netdevs[i]) {
        c->netdev=c->netdevs[i];if(filter_restore(c))e=failed(c);
    }
    c->netdev=c->netdevs[0];
    if(!e)memcpy(d->address,c->netdev->dev_addr,6);
    nlc_linux_leave(c);
    /* A failed original probe may have touched hardware. The native owner
     * quarantines the arena and retains this record, even on an error. */
    return e;
}
int nlc_native_start(struct netif *d)
{
    struct nlc_linux *c=d ? d->driver_context : 0;
    if(!healthy(c) || !c->probed || c->opened)return -EIO;
    int e=nlc_linux_enter(c);if(e)return e;
    for(unsigned i=0;i<ARRAY_SIZE(c->netdevs) && !e;i++)if(c->netdevs[i]) {
        struct net_device *n=c->netdevs[i];n->running=true;
        e=n->netdev_ops->ndo_open(n);
        if(!e && c->port->activate_queue)netif_start_queue(n);
        if(!e)c->opened=true;
    }
    if(!e && (!healthy(c) || c->port->guard(c)))e=failed(c);
    nlc_linux_leave(c);return e;
}
void nlc_native_skb_retired(struct nlc_linux *c,struct sk_buff *s)
{
    if(!c || !c->native)return;
    for(unsigned i=0;i<4;i++)if(c->native_tx[i]==s) {
        if(!c->closing)c->tx_bytes_retired+=s->len;
        c->native_tx[i]=0;
        if(c->native_tx_owner[i])c->native_tx_owner[i]->tx_used[i]=false;
        c->native_tx_owner[i]=0;return;
    }
}
static void sample_stats(struct nlc_linux *c,struct rtnl_link_stats64 *s)
{
    memset(s,0,sizeof(*s));struct net_device *n=c->netdev;
    if(c->port && c->port->stats)c->port->stats(c,s);
    else if(n->netdev_ops->ndo_get_stats64)n->netdev_ops->ndo_get_stats64(n,s);
    else if(n->netdev_ops->ndo_get_stats)nlc_linux_stats_copy(s,n->netdev_ops->ndo_get_stats(n));
    else nlc_linux_stats_copy(s,&n->stats);
    if(c->port==&nlc_3c515_port && s->tx_bytes<c->tx_bytes_retired)s->tx_bytes=c->tx_bytes_retired;
    unsigned port=n==c->netdevs[1];
    if(s->tx_errors<c->software_tx_errors[port])s->tx_errors=c->software_tx_errors[port];
    if(s->rx_errors<c->software_rx_errors[port])s->rx_errors=c->software_rx_errors[port];
}
static void merge_stats(struct nlc_linux *c)
{
    struct rtnl_link_stats64 s;sample_stats(c,&s);
    if(!healthy(c))return;
    if(c->port->pio) {
        if(s.tx_packets>c->pio_completed) {
            c->pio_completed=s.tx_packets;
            c->tx_deadline=c->pio_completed<c->pio_issued ? c->owner->io.now(c->owner->io.cookie)+NET_TX_TIMEOUT_MS : 0;
        }
    }
    struct rtnl_link_stats64 *reported=&c->reported[c->netdev==c->netdevs[1]];
    struct netif *d=nlc_native_endpoint(c);
    /* Donor counters can wrap or be reset on recovery. Publication is
     * monotonic; never subtract an unsigned counter that went backwards. */
#define MERGE(src,dst) do {if(s.src>reported->src) {d->stats.dst+=s.src-reported->src; reported->src=s.src;}} while(0)
    MERGE(tx_packets,tx_completed);MERGE(tx_bytes,tx_bytes);
    MERGE(tx_errors,tx_errors);MERGE(rx_errors,rx_errors);
    MERGE(tx_dropped,tx_dropped);MERGE(rx_dropped,rx_dropped);
#undef MERGE
}
static int recover(struct nlc_linux *c)
{
    struct netif *d=c->owner;struct net_device *n=c->netdev;
    /* A shared device cannot restart one port while its sibling still owns
     * descriptors. Quarantine both on timeout; stop/reprobe remains explicit. */
    if(c->port==&nlc_sky2_port || c->netdevs[1] || c->recovery_used || !healthy(c))return failed(c);
    c->recovery_used=true;c->closing=true;
    c->operation_deadline=d->io.now(d->io.cookie)+2000;
    nlc_native_irq_enable(d,false);
    int e=c->port->guard(c);
    if(!e) {merge_stats(c);if(!healthy(c))e=-EIO;}
    if(!e)e=c->port->quiesce(c);
    unsigned aborted=0;
    for(unsigned i=0;i<4;i++)aborted+=c->native_tx[i]!=0;
    if(!e && healthy(c)) {
        e=n->netdev_ops->ndo_stop(n);
    }
    if(!healthy(c))e=-EIO;
    if(!e) {
        n->running=false;c->opened=false;
        /* Retire copied frames before any RX buffer can be reused. */
        u8 discard[NET_FRAME_MAX];
        while(c->core.rx_count && !e)if(nlc_rx_copy(&c->core,discard,sizeof(discard))<0)e=-EIO;
        d->queue_count=0;d->bridge_epoch++;d->pending=0;c->replay=0;
        d->stats.tx_errors+=aborted;
    }
    if(!e) {
        memset(&c->tally,0,sizeof(c->tally));
        n->running=true;e=n->netdev_ops->ndo_open(n);
        if(!e)c->opened=true;
        if(!healthy(c) || net_expired(d,c->operation_deadline))e=-EIO;
        if(!e)e=c->port->guard(c);
        if(!e) {
            sample_stats(c,&c->reported[0]);
            c->closing=false;
        }
    }
    c->operation_deadline=0;
    return e || !healthy(c) ? failed(c) : 0;
}
int nlc_native_transmit(struct netif *d,const u8 *data,unsigned length)
{
    struct nlc_linux *c=d ? d->driver_context : 0;
    if(!healthy(c) || !c->opened || c->closing)return -EIO;
    d=nlc_native_endpoint(c);
    if(!d || d->administratively_down)return -EIO;
    if(!data || length<ETH_HLEN || length>NET_FRAME_MAX)return -EINVAL;
    int e=nlc_linux_enter(c);if(e)return e;
    struct net_device *n=c->netdev;
    if(c->port->guard(c))e=failed(c);
    else if(n->queue_stopped || n->detached)e=-EBUSY;
    unsigned slot=0;while(slot<4 && c->native_tx[slot])slot++;
    if(!e && slot==4)e=-EBUSY;
    struct sk_buff *s=0;
    if(!e) {
        s=nlc_linux_alloc_skb(n,length<ETH_ZLEN ? ETH_ZLEN : length);
        if(!s)e=-EBUSY;
    }
    if(!e) {
        unsigned bytes=length<ETH_ZLEN ? ETH_ZLEN : length;
        void *p=nlc_linux_skb_put(s,bytes);memcpy(p,data,length);
        if(bytes>length)memset((u8 *)p+length,0,bytes-length);
        /* Publish before original xmit: an immediate drop can free the skb. */
        c->native_tx[slot]=s;c->native_tx_owner[slot]=d;
        c->native_tx_deadline[slot]=d->io.now(d->io.cookie)+NET_TX_TIMEOUT_MS;
        d->tx_deadline[slot]=c->native_tx_deadline[slot];
        d->tx_used[slot]=true;d->tx_length[slot]=(u16)bytes;
        if(n->netdev_ops->ndo_start_xmit(s,n)==NETDEV_TX_BUSY) {
            c->native_tx[slot]=0;c->native_tx_owner[slot]=0;d->tx_used[slot]=false;
            nlc_linux_free_skb(s);e=-EBUSY;
        }
        if(!e && c->port->pio) {
            c->pio_issued++;
            if(!c->tx_deadline)c->tx_deadline=d->io.now(d->io.cookie)+NET_TX_TIMEOUT_MS;
        }
        if(!healthy(c))e=-EIO;
    }
    nlc_linux_leave(c);return e;
}
bool nlc_native_interrupt(struct netif *d)
{
    struct nlc_linux *c=d ? d->driver_context : 0;
    /* The registry lease outlives ndo_stop and the Linux allocations. Raw
     * status/mask I/O needs neither a live netdev nor packet service. */
    if(!c || ((!c->opened || c->closing) && !d->irq_attached))return false;
    const struct nlc_port_ops *p=c->port;
    if(p->irq_top)return p->irq_top(d);
    u32 status=nlc_linux_read_raw(c,p->status_reg,p->irq_width);
    u32 missing=p->irq_width==2 ? 0xffff : UINT32_MAX;
    if(status==missing) {
        nlc_linux_write_raw(c,p->mask_reg,0,p->irq_width);failed(c);return true;
    }
    status&=p->events&c->desired_mask;
    if(!status)return false;
    nlc_linux_write_raw(c,p->mask_reg,0,p->irq_width);
    d->pending|=status;
    if(!p->read_clear)nlc_linux_write_raw(c,p->status_reg,status,p->irq_width);
    /* Flush posted MMIO writes without consuming another read-clear cause. */
    if(nlc_linux_read_raw(c,p->mask_reg,p->irq_width)==missing)failed(c);
    if(status&p->fatal_events)failed(c);
    return true;
}
void nlc_native_irq_enable(struct netif *d,bool enable)
{
    struct nlc_linux *c=d ? d->driver_context : 0;
    if(!c)return;
    const struct nlc_port_ops *p=c->port;
    if(p->irq_mask) {p->irq_mask(c,enable && healthy(c) && c->opened && !c->closing && !d->pending);return;}
    u32 flags=irq_save();
    bool pending=d->pending || c->replay;
    for(unsigned i=0;i<NLC_CALLBACKS;i++)
        if(c->core.napi[i] && c->core.napi[i]->scheduled)pending=true;
    nlc_linux_write_raw(c,p->mask_reg,enable && healthy(c) && c->opened &&
        !c->closing && !pending ? c->desired_mask : 0,p->irq_width);
    if(nlc_linux_read_raw(c,p->mask_reg,p->irq_width)==(p->irq_width==2 ? 0xffffu : UINT32_MAX))failed(c);
    irq_restore(flags);
}
int nlc_native_poll(struct netif *d,u8 *out)
{
    struct nlc_linux *c=d ? d->driver_context : 0;
    if(!healthy(c) || !c->opened || c->closing || !out)return -EIO;
    int e=nlc_linux_enter(c);if(e)return e;
    if(c->port->guard(c))e=failed(c);
    else {
        c->replay=net_take_pending(d)|c->port->service_events;
        if(c->interrupt)c->interrupt(c->pci.irq,c->irq_cookie);
        nlc_dispatch(&c->core,d->io.now(d->io.cookie),NLC_WORK_BUDGET);
        for(unsigned i=0;i<NLC_CALLBACKS && healthy(c);i++)if(c->core.napi[i])
            if(nlc_napi_poll(c->core.napi[i],8)<0)e=failed(c);
        if(!healthy(c))e=-EIO;
        if(!e && c->port->guard(c))e=failed(c);
        if(!e)merge_stats(c);
        if(!healthy(c))e=-EIO;
        for(unsigned i=0;i<4 && !e;i++)if(c->native_tx[i] &&
            net_expired(d,c->native_tx_deadline[i])) {e=recover(c);break;}
        if(!e && c->port->pio && c->tx_deadline && net_expired(d,c->tx_deadline))e=failed(c);
        if(!e)e=nlc_native_rx_copy(c,c->netdev,out);
    }
    nlc_linux_leave(c);return e;
}
enum net_link nlc_native_link(struct netif *d)
{
    struct nlc_linux *c=d ? d->driver_context : 0;
    if(!healthy(c) || !c->opened)return NET_LINK_UNKNOWN;
    if(nlc_linux_enter(c))return NET_LINK_UNKNOWN;
    if(c->port->link)c->port->link(c);
    enum net_link link=healthy(c) ? c->netdev->carrier ? NET_LINK_UP : NET_LINK_DOWN : NET_LINK_UNKNOWN;
    if(c->port==&nlc_ne_isa_port || c->link_unknown)link=NET_LINK_UNKNOWN;
    nlc_linux_leave(c);
    if(c->port->irq_mask)nlc_native_irq_enable(d,d->irq_attached && !d->irq_pending && !d->budget_poll);
    return link;
}
void nlc_native_mac(struct netif *d,u8 address[6])
{memcpy(address,d->address,6);}
int nlc_native_promiscuous(struct netif *d,bool enable)
{
    struct nlc_linux *c=d ? d->driver_context : 0;
    if(!healthy(c) || !c->opened || !c->netdev->netdev_ops->ndo_set_rx_mode)return -EIO;
    int e=nlc_linux_enter(c);if(e)return e;
    if(c->port->guard(c))e=failed(c);
    else {
        unsigned old=c->netdev->flags;
        c->netdev->flags=(old&~IFF_PROMISC)|(enable ? IFF_PROMISC : 0);
        c->netdev->netdev_ops->ndo_set_rx_mode(c->netdev);
        if(!healthy(c))e=-EIO;
        else e=filter_save(c);
    }
    nlc_linux_leave(c);return e;
}
int nlc_native_multicast(struct netif *d,const u8 (*addresses)[6],unsigned count,bool all)
{
    struct nlc_linux *c=d ? d->driver_context : 0;
    if(!healthy(c) || !c->opened || !c->netdev->netdev_ops->ndo_set_rx_mode)return -EIO;
    if(count>ARRAY_SIZE(c->netdev->multicast) || (count && !addresses))return -EINVAL;
    for(unsigned i=0;i<count;i++)if(!(addresses[i][0]&1))return -EINVAL;
    int e=nlc_linux_enter(c);if(e)return e;
    if(c->port->guard(c))e=failed(c);
    else {
        struct net_device *n=c->netdev;
        n->flags=(n->flags&~IFF_ALLMULTI)|(all ? IFF_ALLMULTI : 0);
        for(unsigned i=0;i<count;i++)memcpy(n->multicast[i].addr,addresses[i],6);
        n->multicast_count=count;n->netdev_ops->ndo_set_rx_mode(n);
        if(!healthy(c))e=-EIO;
        else e=filter_save(c);
    }
    nlc_linux_leave(c);return e;
}
int nlc_native_stop(struct netif *d)
{
    struct nlc_linux *c=d ? d->driver_context : 0;
    if(!c)return 0;
    if(!healthy(c))return -EIO;
    int e=nlc_linux_enter(c);if(e)return e;
    c->closing=true;nlc_native_irq_enable(d,false);
    if(c->opened) {
        unsigned aborted[2]={0,0};
        for(unsigned i=0;i<4;i++)if(c->native_tx[i])aborted[c->native_tx_owner[i]==d->sibling]++;
        e=c->port->guard(c);
        for(unsigned i=0;i<ARRAY_SIZE(c->netdevs) && !e;i++)if(c->netdevs[i]) {
            if(i && !d->sibling)continue;
            c->netdev=c->netdevs[i];merge_stats(c);if(!healthy(c))e=-EIO;
        }
        c->netdev=c->netdevs[0];
        if(!e)e=c->port->quiesce(c);
        for(unsigned i=0;i<ARRAY_SIZE(c->netdevs) && !e && healthy(c);i++)if(c->netdevs[i]) {
            struct net_device *n=c->netdevs[i];
            e=n->netdev_ops->ndo_stop(n);if(!e)n->running=false;
        }
        if(!healthy(c))e=-EIO;
        if(!e) {
            d->stats.tx_errors+=aborted[0];
            if(d->sibling)d->sibling->stats.tx_errors+=aborted[1];
            c->netdev->running=false;c->opened=false;
        }
    }
    if(!e && c->probed) {
        if(c->port->isa_remove)c->port->isa_remove(c);
        else c->port->driver()->remove(&c->pci);
        c->probed=false;
    }
    if(!healthy(c))e=-EIO;
    if(!e) {
        for(unsigned i=0;i<4;i++)c->native_tx[i]=0;
        nlc_linux_release(c);
        if(!healthy(c))e=-EIO;
    }
    if(e)failed(c);
    nlc_linux_leave(c);
    if(!e) {
        d->driver_context=0;d->pending=0;
        if(c->record_owned)kpages_free_owner(c,sizeof(*c),MM_NET);
    }
    return e;
}
