/* SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
struct rtl8169_private;
static int nlc_r8169_admit(struct rtl8169_private *);
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_r8169/r8169_main.c>
static int nlc_r8169_admit(struct rtl8169_private *p)
{
    struct nlc_linux *c=p->dev->context;
    if(p->mac_version>RTL_GIGA_MAC_VER_06 && p->mac_version!=RTL_GIGA_MAC_VER_11)return -ENODEV;
    if((c->pci.device==0x8168)!=(p->mac_version==RTL_GIGA_MAC_VER_11))return -ENODEV;
    c->legacy_copper=p->mac_version==RTL_GIGA_MAC_VER_01;
    u8 media=RTL_R8(p,PHYstatus);
    if(media==0xff || ((media&TBI_Enable) && !c->legacy_copper))return -ENODEV;
    c->legacy_tbi=(media&TBI_Enable)!=0;
    if(p->mac_version==RTL_GIGA_MAC_VER_11)return nlc_linux_pcie_prepare(p->pci_dev);
    return 0;
}
unsigned nlc_r8169_identify(u32 txconfig)
{
    enum mac_version version=rtl8169_get_mac_version((txconfig>>20)&0xfcf,true);
    return version<=RTL_GIGA_MAC_VER_06 || version==RTL_GIGA_MAC_VER_11 ? (unsigned)version+1 : 0;
}
const struct pci_driver *nlc_r8169_driver(void) {return &rtl8169_pci_driver;}
static int realtek_guard(struct nlc_linux *c)
{
    nlc_dma_barrier();
    struct rtl8169_private *p=netdev_priv(c->netdev);
    if(!nlc_linux_coherent(c,p->TxDescArray,p->TxPhyAddr,R8169_TX_RING_BYTES) ||
       !nlc_linux_coherent(c,p->RxDescArray,p->RxPhyAddr,R8169_RX_RING_BYTES) ||
       p->cur_tx-p->dirty_tx>NUM_TX_DESC)return -EIO;
    if(RTL_R32(p,TxDescStartAddrLow)!=p->TxPhyAddr || RTL_R32(p,TxDescStartAddrHigh) ||
       RTL_R32(p,RxDescAddrLow)!=p->RxPhyAddr || RTL_R32(p,RxDescAddrHigh))return -EIO;
    for(unsigned i=0;i<NUM_RX_DESC;i++) {
        struct RxDesc *r=p->RxDescArray+i;u32 status=le32_to_cpu(r->opts1);
        u32 metadata=le32_to_cpu(r->opts2);
        bool sc_vlan=p->mac_version==RTL_GIGA_MAC_VER_05 &&
            (metadata&RxVlanTag) && !(metadata&~(RxVlanTag|0xffffu));
        if((metadata && !sc_vlan) || (status&RingEnd)!=(i+1==NUM_RX_DESC ? RingEnd : 0) ||
           !p->Rx_databuff[i] || !nlc_linux_mapping(c,le64_to_cpu(r->addr),R8169_RX_BUF_SIZE,
                NLC_FROM_DEVICE,page_address(p->Rx_databuff[i])))return -EIO;
        unsigned length=status&0x3fff;
        if(!(status&DescOwn) && !(status&RxRES) &&
           (length<ETH_FCS_LEN || length>R8169_RX_BUF_SIZE))return -EIO;
    }
    for(unsigned i=0;i<NUM_TX_DESC;i++) {
        struct TxDesc *r=p->TxDescArray+i;struct ring_info *m=p->tx_skb+i;
        u32 status=le32_to_cpu(r->opts1);
        if(r->opts2)return -EIO;
        if(!m->skb) {if(status&DescOwn)return -EIO;continue;}
        if((status&RingEnd)!=(i+1==NUM_TX_DESC ? RingEnd : 0) ||
           (status&0x3fff)!=m->len || !nlc_linux_mapping(c,le64_to_cpu(r->addr),m->len,
            NLC_TO_DEVICE,m->skb->data))return -EIO;
    }
    return 0;
}
static int realtek_quiesce(struct nlc_linux *c)
{
    struct rtl8169_private *p=netdev_priv(c->netdev);
    rtl8169_irq_mask_and_ack(p);rtl_hw_reset(p);
    u8 command=RTL_R8(p,ChipCmd);
    return c->core.fault || command==0xff || (command&(CmdReset|CmdRxEnb|CmdTxEnb)) ? -EIO : 0;
}
static void realtek_link(struct nlc_linux *c)
{
    struct rtl8169_private *p=netdev_priv(c->netdev);phy_mac_interrupt(p->phydev);
    c->owner->speed=p->phydev->link ? (unsigned)p->phydev->speed : 0;
    c->owner->duplex=p->phydev->link ? p->phydev->duplex==DUPLEX_FULL ? 2 : 1 : 0;
}
static void realtek_stats(struct nlc_linux *c,struct rtnl_link_stats64 *s)
{
    struct rtl8169_private *p=netdev_priv(c->netdev);
    rtl8169_get_stats64(c->netdev,s);
    if(c->core.fault || c->owner->fault_pending)return;
    nlc_dma_barrier();
    if(!c->tally.valid) {
        c->tally.tx_last=le64_to_cpu(p->tc_offset.tx_errors);
        c->tally.collisions_last=le32_to_cpu(p->tc_offset.tx_multi_collision);
        c->tally.aborted_last=le16_to_cpu(p->tc_offset.tx_aborted);
        c->tally.missed_last=le16_to_cpu(p->tc_offset.rx_missed);
        c->tally.valid=true;
    }
    u64 tx=le64_to_cpu(p->counters->tx_errors);
    u32 collisions=le32_to_cpu(p->counters->tx_multi_collision);
    u16 aborted=le16_to_cpu(p->counters->tx_aborted),missed=le16_to_cpu(p->counters->rx_missed);
    c->tally.tx_errors+=tx-c->tally.tx_last;c->tally.tx_last=tx;
    c->tally.collisions+=(u32)(collisions-c->tally.collisions_last);c->tally.collisions_last=collisions;
    c->tally.aborted+=(u16)(aborted-c->tally.aborted_last);c->tally.aborted_last=aborted;
    c->tally.missed+=(u16)(missed-c->tally.missed_last);c->tally.missed_last=missed;
    s->tx_errors=c->tally.tx_errors;s->collisions=c->tally.collisions;
    s->tx_aborted_errors=c->tally.aborted;s->rx_missed_errors=c->tally.missed;
    s->rx_dropped+=c->tally.missed;
}
const struct nlc_port_ops nlc_r8169_port={
    .driver=nlc_r8169_driver,.guard=realtek_guard,.quiesce=realtek_quiesce,
    .link=realtek_link,.stats=realtek_stats,.status_reg=IntrStatus,.mask_reg=IntrMask,.irq_width=2,
    .events=SYSErr|LinkChg|RxOverflow|RxFIFOOver|TxErr|TxOK|RxErr|RxOK,
    .service_events=TxOK|RxOK,.fatal_events=SYSErr
};
