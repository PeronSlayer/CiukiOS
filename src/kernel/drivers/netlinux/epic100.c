/* SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_netport2/smsc/epic100.c>
#include "native.h"
static bool nlc_epic_match(const struct pci_func *p)
{return p->vendor==0x10b8 && (p->device==0x0005 || p->device==0x0006) && p->class_code==2 && !p->subclass;}
const struct netif_driver nlc_net_epic100=NLC_NATIVE_DRIVER("epic100",nlc_epic_match,256,0);
static bool nlc_epic_idle(struct netif *d)
{
    struct nlc_linux *c=d->driver_context;
    u32 v=c ? nlc_linux_read_raw(c,INTSTAT,4) : net_read(d,INTSTAT,4);
    return v!=UINT32_MAX && (v&(RxIdle|TxIdle))==(RxIdle|TxIdle);
}
static const struct pci_driver *nlc_epic_driver(void) {return &epic_driver;}
static int nlc_epic_guard(struct nlc_linux *c)
{
    struct epic_private *p=netdev_priv(c->netdev);nlc_dma_barrier();
    if(!nlc_linux_coherent(c,p->rx_ring,p->rx_ring_dma,RX_TOTAL_SIZE) ||
       !nlc_linux_coherent(c,p->tx_ring,p->tx_ring_dma,TX_TOTAL_SIZE) || p->cur_tx-p->dirty_tx>4)return -EIO;
    for(unsigned tx=0;tx<2;tx++)for(unsigned i=0;i<(tx ? 4u : 8u);i++) {
        struct epic_rx_desc *r=tx ? (void *)(p->tx_ring+i) : p->rx_ring+i;
        struct sk_buff *s=(tx ? p->tx_skbuff : p->rx_skbuff)[i];
        unsigned count=tx ? 4 : 8;u32 base=tx ? p->tx_ring_dma : p->rx_ring_dma;
        if(r->next!=base+((i+1)%count)*sizeof(*r))return -EIO;
        if(!s) {if(r->rxstatus&DescOwn)return -EIO;continue;}
        if(!nlc_linux_mapping(c,r->bufaddr,tx ? s->len : p->rx_buf_sz,
            tx ? NLC_TO_DEVICE : NLC_FROM_DEVICE,s->data))return -EIO;
        unsigned bytes=r->rxstatus>>16;
        if(tx && bytes!=s->len)return -EIO;
        if(!tx && !(r->rxstatus&DescOwn) && (bytes>p->rx_buf_sz ||
           (bytes<ETH_HLEN+ETH_FCS_LEN && !(r->rxstatus&0x2006))))return -EIO;
    }
    for(unsigned tx=0;tx<2;tx++) {
        u32 base=tx ? p->tx_ring_dma : p->rx_ring_dma;
        u32 reg=nlc_linux_read_raw(c,tx ? PTxCDAR : PRxCDAR,4);
        if(reg<base || reg-base>=(tx ? 4u : 8u)*sizeof(struct epic_rx_desc) ||
           (reg-base)%sizeof(struct epic_rx_desc))return -EIO;
    }
    return 0;
}
static int nlc_epic_quiesce(struct nlc_linux *c)
{
    struct epic_private *p=netdev_priv(c->netdev);
    writel(0,p->ioaddr+INTMASK);writew(StopRx|StopTxDMA|StopRxDMA,p->ioaddr+COMMAND);
    for(unsigned i=0;i<1000;i++) {if(nlc_epic_idle(c->owner))return 0;nlc_linux_delay(1);}
    return -EIO;
}
static void nlc_epic_link(struct nlc_linux *c)
{
    struct epic_private *p=netdev_priv(c->netdev);check_media(c->netdev);
    c->link_unknown=!p->mii_phy_cnt && (p->chip_flags&NO_MII);
    if(c->link_unknown)return;
    mii_check_media(&p->mii,0,0);
}
const struct nlc_port_ops nlc_epic100_port={.idle=nlc_epic_idle,.driver=nlc_epic_driver,
    .guard=nlc_epic_guard,.quiesce=nlc_epic_quiesce,.link=nlc_epic_link,
    .status_reg=INTSTAT,.mask_reg=INTMASK,.irq_width=4,.events=0xffff,
    .service_events=IntrSummary|EpicNapiEvent,.fatal_events=PCIBusErr170};
