/* SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_netport2/natsemi/natsemi.c>
#include "native.h"
static bool nlc_ns_match(const struct pci_func *p)
{return p->vendor==0x100b && p->device==0x0020 && p->class_code==2 && !p->subclass;}
const struct netif_driver nlc_net_natsemi=NLC_NATIVE_DRIVER("natsemi",nlc_ns_match,256,1);
static bool nlc_ns_idle(struct netif *d)
{
    struct nlc_linux *c=d->driver_context;
    u32 v=c ? nlc_linux_read_raw(c,ChipCmd,4) : d->io.read_mmio(d->io.cookie,d->mmio,ChipCmd);
    return v!=UINT32_MAX && !(v&(TxOn|RxOn|ChipReset|TxReset|RxReset));
}
static const struct pci_driver *nlc_ns_driver(void) {return &natsemi_driver;}
static int nlc_ns_guard(struct nlc_linux *c)
{
    struct netdev_private *p=netdev_priv(c->netdev);nlc_dma_barrier();
    if(!nlc_linux_coherent(c,p->rx_ring,p->ring_dma,12*sizeof(struct netdev_desc)) ||
       p->tx_ring!=p->rx_ring+8 || p->cur_tx-p->dirty_tx>4)return -EIO;
    for(unsigned tx=0;tx<2;tx++)for(unsigned i=0;i<(tx ? 4u : 8u);i++) {
        struct netdev_desc *r=(tx ? p->tx_ring : p->rx_ring)+i;
        struct sk_buff *s=(tx ? p->tx_skbuff : p->rx_skbuff)[i];
        unsigned count=tx ? 4 : 8;u32 base=p->ring_dma+(tx ? 8*sizeof(*r) : 0);
        if(r->next_desc!=base+((i+1)%count)*sizeof(*r))return -EIO;
        if(!s) {if((tx && (r->cmd_status&DescOwn)) || (!tx && !p->oom))return -EIO;continue;}
        unsigned length=r->cmd_status&DescSizeMask;
        if(!nlc_linux_mapping(c,r->addr,tx ? s->len : p->rx_buf_sz+NATSEMI_PADDING,
            tx ? NLC_TO_DEVICE : NLC_FROM_DEVICE,s->data))return -EIO;
        if(tx && length!=s->len)return -EIO;
        if(!tx && (r->cmd_status&DescOwn) && (length>p->rx_buf_sz ||
           (length<ETH_HLEN+ETH_FCS_LEN && (r->cmd_status&DescPktOK))))return -EIO;
    }
    for(unsigned tx=0;tx<2;tx++) {
        u32 base=p->ring_dma+(tx ? 8*sizeof(struct netdev_desc) : 0);
        u32 reg=nlc_linux_read_raw(c,tx ? TxRingPtr : RxRingPtr,4);
        if(reg<base || reg-base>=(tx ? 4u : 8u)*sizeof(struct netdev_desc) ||
           (reg-base)%sizeof(struct netdev_desc))return -EIO;
    }
    return 0;
}
static int nlc_ns_quiesce(struct nlc_linux *c)
{
    natsemi_irq_disable(c->netdev);writel(0,ns_ioaddr(c->netdev)+WOLCmd);
    natsemi_stop_rxtx(c->netdev);return nlc_ns_idle(c->owner) ? 0 : -EIO;
}
static void nlc_ns_link(struct nlc_linux *c)
{
    struct netdev_private *p=netdev_priv(c->netdev);check_link(c->netdev);
    c->link_unknown=p->ignore_phy;
    if(p->ignore_phy) {c->owner->speed=p->speed;c->owner->duplex=p->duplex==DUPLEX_FULL ? 2 : 1;return;}
    int control=mdio_read(c->netdev,MII_BMCR),status=mdio_read(c->netdev,MII_BMSR);
    if(control<0 || status<0 || control==0xffff || status==0xffff) {nlc_linux_warn(true);return;}
    if(!(status&BMSR_LSTATUS) || (control&(BMCR_RESET|BMCR_PDOWN|BMCR_ANRESTART)) ||
       ((control&BMCR_ANENABLE) && !(status&BMSR_ANEGCOMPLETE)))netif_carrier_off(c->netdev);
    c->owner->speed=c->netdev->carrier ? p->speed : 0;
    c->owner->duplex=c->netdev->carrier ? p->duplex==DUPLEX_FULL ? 2 : 1 : 0;
}
const struct nlc_port_ops nlc_natsemi_port={.idle=nlc_ns_idle,.driver=nlc_ns_driver,
    .guard=nlc_ns_guard,.quiesce=nlc_ns_quiesce,.link=nlc_ns_link,
    .status_reg=IntrStatus,.mask_reg=IntrMask,.irq_width=4,.events=DEFAULT_INTR,
    .service_events=IntrRxDone|IntrTxDone,.fatal_events=IntrPCIErr,.read_clear=true};
