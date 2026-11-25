/* SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
static bool nlc_sis_link_ready(struct net_device *,u16);
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_sis900/sis900.c>
static bool nlc_sis_link_ready(struct net_device *n,u16 status)
{
    struct sis900_private *p=netdev_priv(n);
    int control=mdio_read(n,p->cur_phy,MII_CONTROL);
    if(status==0xffff || control==0xffff || control<0) {nlc_linux_warn(true);return false;}
    if(control&(BMCR_RESET|BMCR_ANRESTART|BMCR_PDOWN))return false;
    return !(status&MII_STAT_LINK) || p->mii->phy_types==HOME ||
        !(control&BMCR_ANENABLE) || (status&MII_STAT_AUTO_DONE);
}

/* Upstream resume overwrites retained skb references while rebuilding rings.
 * Retire those references with the original close after a stop proof, then
 * use original open on resume. No new hardware initialization recipe. */
static bool sis_idle_proved(struct sis900_private *p)
{
    for(unsigned i=0;i<1000;i++) {
        u32 v=nlc_linux_read(p->ioaddr+cr,4);
        if(v==UINT32_MAX)break;
        if(!(v&(RxENA|TxENA|RESET|RxRESET|TxRESET)))return true;
        nlc_linux_delay(1);
    }
    nlc_linux_warn(true);return false;
}
static int sis_suspend_owned(struct device *d)
{
    struct nlc_linux *c=d ? d->context : 0;
    if(!c || c!=nlc_linux_active || !c->netdev)return -EINVAL;
    if(c->suspended || !c->netdev->running)return 0;
    struct sis900_private *p=netdev_priv(c->netdev);
    nlc_linux_write(0,p->ioaddr+imr,4);nlc_linux_write(0,p->ioaddr+ier,4);
    int e=sis900_suspend(d);if(e)return e;
    if(!sis_idle_proved(p))return -EIO;
    e=sis900_close(c->netdev);if(!e)c->suspended=true;return e;
}
static int sis_resume_owned(struct device *d)
{
    struct nlc_linux *c=d ? d->context : 0;
    if(!c || c!=nlc_linux_active || !c->netdev)return -EINVAL;
    if(!c->suspended)return 0;
    if(c->core.fault || c->owner->fault_pending)return -EIO;
    int e=sis900_open(c->netdev);
    if(!e) {netif_device_attach(c->netdev);c->suspended=false;}
    return e;
}
const struct pci_driver *nlc_sis900_driver(void)
{
    static const struct dev_pm_ops pm={.suspend=sis_suspend_owned,.resume=sis_resume_owned};
    static struct pci_driver adapted;
    adapted=sis900_pci_driver;adapted.driver.pm=&pm;return &adapted;
}
static int sis_guard(struct nlc_linux *c)
{
    nlc_dma_barrier();
    struct sis900_private *p=netdev_priv(c->netdev);
    if(!nlc_linux_coherent(c,p->rx_ring,p->rx_ring_dma,RX_TOTAL_SIZE) ||
       !nlc_linux_coherent(c,p->tx_ring,p->tx_ring_dma,TX_TOTAL_SIZE) ||
       p->cur_tx-p->dirty_tx>NUM_TX_DESC)return -EIO;
    u32 tx_pointer=nlc_linux_read(p->ioaddr+txdp,4),rx_pointer=nlc_linux_read(p->ioaddr+rxdp,4);
    if(tx_pointer<p->tx_ring_dma || tx_pointer-p->tx_ring_dma>=TX_TOTAL_SIZE ||
       (tx_pointer-p->tx_ring_dma)%sizeof(BufferDesc) || rx_pointer<p->rx_ring_dma ||
       rx_pointer-p->rx_ring_dma>=RX_TOTAL_SIZE || (rx_pointer-p->rx_ring_dma)%sizeof(BufferDesc))return -EIO;
    for(unsigned tx=0;tx<2;tx++)for(unsigned i=0;i<(tx?NUM_TX_DESC:NUM_RX_DESC);i++) {
        BufferDesc *r=(tx ? p->tx_ring : p->rx_ring)+i;
        struct sk_buff *s=(tx ? p->tx_skbuff : p->rx_skbuff)[i];
        u32 base=tx ? p->tx_ring_dma : p->rx_ring_dma;
        unsigned count=tx ? NUM_TX_DESC : NUM_RX_DESC;
        if(r->link!=base+((i+1)%count)*sizeof(*r))return -EIO;
        if(!s) {if(!tx || (r->cmdsts&OWN))return -EIO;continue;}
        if(!nlc_linux_mapping(c,r->bufptr,tx ? s->len : RX_BUF_SIZE,
            tx ? NLC_TO_DEVICE : NLC_FROM_DEVICE,s->data))return -EIO;
        unsigned length=r->cmdsts&DSIZE;
        if(tx && length!=s->len)return -EIO;
        if(!tx && (r->cmdsts&OWN) && (length>RX_BUF_SIZE ||
           (length<CRC_SIZE && !(r->cmdsts&(ABORT|OVERRUN|TOOLONG|RUNT|RXISERR|CRCERR|FAERR)))))return -EIO;
    }
    return 0;
}
static int sis_quiesce(struct nlc_linux *c)
{
    struct sis900_private *p=netdev_priv(c->netdev);
    nlc_linux_write(0,p->ioaddr+imr,4);nlc_linux_write(0,p->ioaddr+ier,4);
    nlc_linux_write(nlc_linux_read(p->ioaddr+cr,4)|RxDIS|TxDIS,p->ioaddr+cr,4);
    return sis_idle_proved(p) ? 0 : -EIO;
}
static void sis_link(struct nlc_linux *c)
{
    struct sis900_private *p=netdev_priv(c->netdev);
    sis900_timer(&p->timer);
    int speed=0,duplex=0;
    if(c->netdev->carrier)sis900_read_mode(c->netdev,&speed,&duplex);
    c->owner->speed=(unsigned)speed;c->owner->duplex=(unsigned)duplex;
}
const struct nlc_port_ops nlc_sis900_port={
    .driver=nlc_sis900_driver,.guard=sis_guard,.quiesce=sis_quiesce,.link=sis_link,
    .status_reg=isr,.mask_reg=imr,.irq_width=4,
    .events=HIBERR|TxURN|TxERR|TxDESC|RxORN|RxERR|RxOK,
    .service_events=TxDESC|RxOK,.fatal_events=HIBERR,.read_clear=true
};
