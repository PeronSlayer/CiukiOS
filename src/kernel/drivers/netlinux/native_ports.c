/* Copied-frame endpoints sharing one physical netlinux owner.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#include "native.h"
/* Unit-only users do not link the production enumeration framework. */
extern struct netif *netif_publish_sibling(struct netif *,const struct netif_driver *,
    const u8[6],void (*)(struct netif *,const char *)) __attribute__((weak));
struct netif *nlc_native_endpoint(struct nlc_linux *c)
{return c->netdev==c->netdevs[1] ? c->owner->sibling : c->owner;}
int nlc_native_rx_copy(struct nlc_linux *c,struct net_device *n,u8 *out)
{
    struct nlc_owner *o=&c->core;
    /* Preserve FIFO order per port. Selection/removal happens under the sole
     * physical mutex; no live DMA buffer is copied to an endpoint. */
    for(unsigned i=0;i<o->rx_count;i++) {
        unsigned at=(o->rx_head+i)%NLC_RX_QUEUE;
        struct nlc_skb *slot=o->rx[at];
        uintptr_t index=((uintptr_t)slot-(uintptr_t)o->skb)/sizeof(*slot);
        if(!slot || index>=NLC_SKBS || slot!=o->skb+index) {nlc_linux_warn(true);return -EIO;}
        if(c->skb[index].dev!=n)continue;
        for(unsigned j=i;j>0;j--)o->rx[(o->rx_head+j)%NLC_RX_QUEUE]=o->rx[(o->rx_head+j-1)%NLC_RX_QUEUE];
        o->rx[o->rx_head]=slot;
        return nlc_rx_copy(o,out,NET_FRAME_MAX);
    }
    return 0;
}
static struct nlc_linux *sibling_begin(struct netif *d)
{
    struct netif *parent=d->driver_context;if(!parent)return 0;
    kmutex_lock(&parent->mutex);
    struct nlc_linux *c=parent->driver_context;
    if(!parent->running || parent->stopping || parent->suspended || parent->quarantined ||
       parent->fault_pending || !c || !c->opened || c->closing || c->core.fault ||
       !c->netdevs[1] || d->generation!=parent->generation) {
        if(parent->quarantined || parent->fault_pending)d->fault_pending=true;
        kmutex_unlock(&parent->mutex);return 0;
    }
    c->netdev=c->netdevs[1];return c;
}
static void sibling_end(struct nlc_linux *c)
{
    c->netdev=c->netdevs[0];
    if(c->core.fault || c->owner->fault_pending)c->owner->sibling->fault_pending=true;
    kmutex_unlock(&c->owner->mutex);
}
static int sibling_tx(struct netif *d,const u8 *data,unsigned bytes)
{
    struct nlc_linux *c=sibling_begin(d);if(!c)return -EIO;
    int e=nlc_native_transmit(c->owner,data,bytes);sibling_end(c);return e;
}
static int sibling_rx(struct netif *d,u8 *out)
{
    struct nlc_linux *c=sibling_begin(d);if(!c)return 0;
    int e=nlc_native_poll(c->owner,out);sibling_end(c);return e;
}
static enum net_link sibling_link(struct netif *d)
{
    struct nlc_linux *c=sibling_begin(d);if(!c)return NET_LINK_DOWN;
    enum net_link e=nlc_native_link(c->owner);sibling_end(c);return e;
}
static int sibling_promiscuous(struct netif *d,bool on)
{
    struct nlc_linux *c=sibling_begin(d);if(!c)return -EIO;
    int e=nlc_native_promiscuous(c->owner,on);sibling_end(c);return e;
}
static int sibling_stop(struct netif *d)
{
    struct netif *parent=d->driver_context;if(!parent)return 0;
    kmutex_lock(&parent->mutex);
    /* The parent stops both engines. A logical stop only revokes copied
     * traffic, leaving both descriptor tables under the shared owner. */
    d->administratively_down=true;d->queue_count=0;
    kmutex_unlock(&parent->mutex);return 0;
}
static void sibling_irq_enable(struct netif *d,bool on) {(void)d;(void)on;}
static bool sibling_power_ready(struct netif *d)
{
    struct netif *parent=d->driver_context;
    return parent && parent->ready && !parent->quarantined && !parent->fault_pending;
}
static int sibling_suspend(struct netif *d) {(void)d;return 0;}
static int sibling_resume(struct netif *d)
{
    struct netif *parent=d->driver_context;if(!parent)return -EIO;
    kmutex_lock(&parent->mutex);
    struct nlc_linux *c=parent->driver_context;
    int e=!c || !c->opened || c->core.fault || parent->fault_pending ? -EIO : 0;
    if(!e) {d->generation=parent->generation;d->queue_count=0;}
    kmutex_unlock(&parent->mutex);return e;
}
static void sibling_fault(struct netif *d,const char *reason)
{
    (void)reason;struct netif *parent=d->driver_context;if(!parent)return;
    kmutex_lock(&parent->mutex);parent->fault_pending=true;
    kmutex_unlock(&parent->mutex);
}
#define SIBLING_DRIVER(label) {.name=(label),.stop=sibling_stop, \
    .transmit=sibling_tx,.receive_poll=sibling_rx,.link_state=sibling_link, \
    .mac=nlc_native_mac,.irq_enable=sibling_irq_enable,.promiscuous=sibling_promiscuous}
static const struct netif_driver skge_sibling_driver=SIBLING_DRIVER("skge");
static const struct netif_driver sky2_sibling_driver=SIBLING_DRIVER("sky2");
void nlc_native_publish_ports(struct netif *parent)
{
    if(!parent || !parent->running || parent->external_owner || !parent->driver_context ||
       (parent->driver!=&nlc_net_skge && parent->driver!=&nlc_net_sky2) || !netif_publish_sibling)return;
    struct nlc_linux *c=parent->driver_context;
    if(!c->native || !c->netdevs[1])return;
    const struct netif_driver *driver=parent->driver==&nlc_net_skge ? &skge_sibling_driver : &sky2_sibling_driver;
    struct netif *d=netif_publish_sibling(parent,driver,c->netdevs[1]->dev_addr,sibling_fault);
    if(d) {d->power_ready=sibling_power_ready;d->power_suspend=sibling_suspend;d->power_resume=sibling_resume;}
}
