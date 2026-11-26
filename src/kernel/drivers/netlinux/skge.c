/* Complete Linux skge unit. SPDX-License-Identifier: GPL-2.0-only */
#include "marvell.h"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_netport2/marvell/skge.c>
#include "native.h"
static bool nlc_skge_match(const struct pci_func *p)
{
    if(!p || p->class_code!=2 || p->subclass)return false;
    for(const struct pci_device_id *id=skge_id_table;id->vendor;id++)
        if(id->vendor==p->vendor && id->device==p->device &&
           (id->subvendor==PCI_ANY_ID || id->subvendor==p->sub_vendor) &&
           (id->subdevice==PCI_ANY_ID || id->subdevice==p->sub_device))return true;
    return false;
}
const struct netif_driver nlc_net_skge=NLC_NATIVE_DRIVER("skge",nlc_skge_match,0x4000,0);
static int nlc_skge_probe(struct pci_dev *p,const struct pci_device_id *id)
{
    int e=nlc_linux_netdev_limit(2);if(e)return e;
    only_32bit_dma=1;
    return skge_probe(p,id);
}
static const struct pci_driver nlc_skge_bridge={.name="skge",.id_table=skge_id_table,
    .probe=nlc_skge_probe,.remove=skge_remove};
static const struct pci_driver *nlc_skge_driver(void) {return &nlc_skge_bridge;}
static bool nlc_skge_idle(struct netif *d)
{
    if(!d || !d->mmio)return false;
    struct nlc_linux *c=d->driver_context;
    u32 cfg=c ? nlc_linux_read_raw(c,B2_MAC_CFG,1) : NLC_MMIO_NARROW_READ(d->mmio,B2_MAC_CFG,1);
    if(cfg==0xff)return false;
    unsigned ports=cfg&CFG_SNG_MAC ? 1 : 2;
    for(unsigned port=0;port<ports;port++)for(unsigned tx=0;tx<2;tx++) {
        unsigned q=tx ? txqaddr[port] : rxqaddr[port];
        u32 status=c ? nlc_linux_read_raw(c,Q_ADDR(q,Q_CSR),4) : net_read(d,Q_ADDR(q,Q_CSR),4);
        if(status==UINT32_MAX || !(status&CSR_SV_IDLE))return false;
    }
    return true;
}
static bool nlc_skge_element(const struct skge_ring *r,const struct skge_element *e)
{
    uintptr_t start=(uintptr_t)r->start,p=(uintptr_t)e;
    return start && p>=start && p-start<r->count*sizeof(*e) && !((p-start)%sizeof(*e));
}
static int nlc_skge_guard(struct nlc_linux *c)
{
    struct skge_hw *hw=pci_get_drvdata(&c->pci);
    if(!hw || !hw->ports || hw->ports>2 || hw->regs!=c->owner->mmio)return -EIO;
    nlc_dma_barrier();
    for(unsigned port=0;port<hw->ports;port++) {
        struct net_device *n=hw->dev[port];
        if(!n || n!=c->netdevs[port] || !n->running)return -EIO;
        struct skge_port *p=netdev_priv(n);
        if(p->port!=(int)port || p->hw!=hw || p->rx_buf_size!=RX_BUF_SIZE ||
           p->rx_ring.count!=DEFAULT_RX_RING_SIZE || p->tx_ring.count!=DEFAULT_TX_RING_SIZE ||
           p->mem_size!=(DEFAULT_RX_RING_SIZE+DEFAULT_TX_RING_SIZE)*32 ||
           !nlc_linux_coherent(c,p->mem,p->dma,p->mem_size) || (p->dma&7))return -EIO;
        for(unsigned tx=0;tx<2;tx++) {
            const struct skge_ring *r=tx ? &p->tx_ring : &p->rx_ring;
            unsigned offset=tx ? DEFAULT_RX_RING_SIZE*32 : 0;
            if(!nlc_skge_element(r,r->to_clean) || !nlc_skge_element(r,r->to_use))return -EIO;
            unsigned q=tx ? txqaddr[port] : rxqaddr[port];
            u32 current=nlc_linux_read_raw(c,Q_ADDR(q,Q_DA_L),4);
            if(nlc_linux_read_raw(c,Q_ADDR(q,Q_DA_H),4) || current<p->dma+offset ||
               current>=p->dma+offset+r->count*32 || ((current-p->dma-offset)&31))return -EIO;
            for(unsigned i=0;i<r->count;i++) {
                struct skge_element *e=r->start+i;
                struct skge_tx_desc *d=p->mem+offset+i*32;
                if(e->next!=r->start+(i+1)%r->count || e->desc!=d ||
                   d->next_offset!=p->dma+offset+((i+1)%r->count)*32 || d->dma_hi)return -EIO;
            }
            const struct skge_element *e=r->to_clean;
            unsigned count=tx ? (r->to_use-r->to_clean+r->count)%r->count : r->count;
            for(unsigned i=0;i<count;i++,e=e->next) {
                const struct skge_tx_desc *d=e->desc;
                unsigned bytes=tx && e->skb ? e->skb->len : p->rx_buf_size;
                if(!e->skb || e->skb->dev!=n || e->maplen!=bytes || d->dma_lo!=e->mapaddr ||
                   !nlc_linux_mapping(c,e->mapaddr,bytes,tx ? NLC_TO_DEVICE : NLC_FROM_DEVICE,e->skb->data))return -EIO;
                unsigned len=d->control&BMU_BBC;
                if((d->control&BMU_OWN) && len!=bytes)return -EIO;
                if(tx && len!=bytes)return -EIO;
            }
        }
    }
    return 0;
}
static int nlc_skge_quiesce(struct nlc_linux *c)
{
    struct skge_hw *hw=pci_get_drvdata(&c->pci);
    if(!hw || !hw->ports || hw->ports>2)return -EIO;
    for(unsigned port=0;port<hw->ports;port++) {
        struct skge_port *p=netdev_priv(hw->dev[port]);
        yukon_stop(p);
        skge_write8(hw,Q_ADDR(txqaddr[port],Q_CSR),CSR_STOP);
        skge_write8(hw,Q_ADDR(rxqaddr[port],Q_CSR),CSR_STOP);
    }
    for(unsigned i=0;i<1000;i++) {
        if(c->core.fault)return -EIO;
        if(nlc_skge_idle(c->owner))return 0;
        nlc_linux_delay(1);
    }
    return -EIO;
}
static void nlc_skge_link(struct nlc_linux *c)
{
    struct skge_port *p=netdev_priv(c->netdev);
    struct netif *d=nlc_native_endpoint(c);
    yukon_phy_intr(p);
    d->speed=c->netdev->carrier ? p->speed : 0;
    d->duplex=c->netdev->carrier ? p->duplex==DUPLEX_FULL ? 2 : 1 : 0;
}
const struct nlc_port_ops nlc_skge_port={.idle=nlc_skge_idle,.driver=nlc_skge_driver,
    .guard=nlc_skge_guard,.quiesce=nlc_skge_quiesce,.link=nlc_skge_link,
    .status_reg=B0_SP_ISRC,.mask_reg=B0_IMSK,.irq_width=4,
    .events=IS_HW_ERR|IS_EXT_REG|IS_PORT_1|IS_PORT_2,
    .service_events=IS_R1_F|IS_XA1_F|IS_R2_F|IS_XA2_F,.fatal_events=IS_HW_ERR,.read_clear=true};
