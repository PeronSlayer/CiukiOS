/* Shared services for complete original NIC units.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
void nlc_linux_assert_owner(void)
{if(!nlc_linux_active)nlc_linux_warn(true);}
void *nlc_linux_calloc(size_t n,size_t size)
{return size && n<=SIZE_MAX/size ? nlc_linux_alloc(n*size,true) : 0;}
void nlc_linux_queue_sent(struct net_device *n,unsigned bytes)
{
    if(!n || bytes>UINT32_MAX-n->queue_bytes || n->queue_packets==UINT32_MAX) {
        nlc_linux_warn(true);return;
    }
    n->queue_bytes+=bytes;n->queue_packets++;
}
void nlc_linux_queue_done(struct net_device *n,unsigned packets,unsigned bytes)
{
    if(!n || packets>n->queue_packets || bytes>n->queue_bytes) {nlc_linux_warn(true);return;}
    n->queue_bytes-=bytes;n->queue_packets-=packets;
}
/* These bytes seed only the donor's collision backoff, never an identity or
 * security primitive. Private state avoids coupling two devices' sequences. */
void nlc_linux_random(void *out,size_t size)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || !out)return;
    if(!c->backoff_seed)c->backoff_seed=(u32)nlc_linux_now()^c->owner->dma_phys^0x6d2b79f5;
    u8 *p=out;
    for(size_t i=0;i<size;i++) {
        c->backoff_seed=c->backoff_seed*1664525u+1013904223u;p[i]=(u8)(c->backoff_seed>>24);
    }
}
int nlc_linux_mod_timer(struct timer_list *t,unsigned long expires)
{
    if(!t)return 0;
    int was=t->cb.pending;t->expires=expires;nlc_linux_timer_add(t);return was;
}
u64 nlc_linux_resource(struct pci_dev *p,unsigned bar,unsigned which)
{
    if(!p || !p->dev.context)return 0;
    struct netif *d=p->dev.context->owner;
    if(bar>=6)return 0;
    if(bar!=nlc_netif_bar(d)) {
        /* Metadata alone grants no I/O or mapping rights. */
        u32 value=p->location.bar[bar];
        if(!value)return 0;
        if(which==0)return value&(value&1 ? ~3u : ~15u);
        if(which==2)return value&1 ? IORESOURCE_IO : IORESOURCE_MEM;
        return 0;
    }
    if(which==0)return d->mmio ? d->mmio_phys : d->base;
    if(which==1)return d->driver->aperture;
    return which==2 ? (d->mmio ? IORESOURCE_MEM : IORESOURCE_IO) : 0;
}
void *nlc_linux_ioremap(unsigned long address,size_t size)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || !c->owner->mmio || address!=c->owner->mmio_phys ||
       !size || size>c->owner->driver->aperture)return 0;
    return (void *)c->owner->mmio;
}
void nlc_linux_unmap(void *pointer)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c)nlc_linux_iounmap(&c->pci,pointer);
}
int nlc_linux_msi(struct pci_dev *p) {(void)p;return -EOPNOTSUPP;}
void nlc_linux_msi_disable(struct pci_dev *p)
{if(!p || p->dev.context!=nlc_linux_active)nlc_linux_warn(true);}
void nlc_linux_pci_disable(struct pci_dev *p)
{
    if(!p || p->dev.context!=nlc_linux_active) {nlc_linux_warn(true);return;}
    /* Decode/claims stay under the existing owner until the stop proof. */
}
void nlc_linux_regions_release(struct pci_dev *p)
{if(!p || p->dev.context!=nlc_linux_active)nlc_linux_warn(true);}
int nlc_linux_wakeup(struct device *d,bool enable)
{if(!d || !d->context)return -EINVAL;return enable ? -EOPNOTSUPP : 0;}
void nlc_linux_sync_irq(unsigned irq)
{
    struct nlc_linux *c=nlc_linux_active;
    /* Original handlers execute on the serialized worker. The owner joins
     * the bounded top half before entering stop/remove. */
    if(!c || c->pci.irq!=irq)nlc_linux_warn(true);
}
dma_addr_t nlc_linux_frag_map(struct device *d,const skb_frag_t *f,size_t off,size_t size,int direction)
{
    (void)d;(void)f;(void)off;(void)size;(void)direction;
    /* Only linear copied frames are admitted by the native seam. */
    nlc_linux_warn(true);return 0;
}
