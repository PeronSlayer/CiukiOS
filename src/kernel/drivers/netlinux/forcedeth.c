/* SPDX-License-Identifier: GPL-2.0-only */
#define CONFIG_PM_SLEEP 1
#include "internal.h"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_forcedeth/forcedeth.c>
const struct pci_driver *nlc_forcedeth_driver(void) {/* Native stop has no wake receiver; power it down after original drain. */
phy_power_down=1;msi=0;msix=0;dma_64bit=0;return &forcedeth_pci_driver;}
static int forcedeth_guard(struct nlc_linux *c)
{
    nlc_dma_barrier();
    struct fe_priv *p=netdev_priv(c->netdev);
    bool ex=nv_optimized(p);
    unsigned stride=ex ? sizeof(struct ring_desc_ex) : sizeof(struct ring_desc);
    if(p->rx_ring_size!=8 || p->tx_ring_size!=4 ||
       !nlc_linux_coherent(c,p->rx_ring.orig,p->ring_addr,12*stride))return -EIO;
    u8 *base=get_hwbase(c->netdev);
    if(readl(base+NvRegRxRingPhysAddr)!=p->ring_addr ||
       readl(base+NvRegTxRingPhysAddr)!=p->ring_addr+8*stride ||
       (ex && (readl(base+NvRegRxRingPhysAddrHigh) || readl(base+NvRegTxRingPhysAddrHigh))))return -EIO;
    for(unsigned tx=0;tx<2;tx++)for(unsigned i=0;i<(tx?4u:8u);i++) {
        struct nv_skb_map *m=(tx ? p->tx_skb : p->rx_skb)+i;
        union ring_type ring=tx ? p->tx_ring : p->rx_ring;
        u64 bus=ex ? (u64)le32_to_cpu(ring.ex[i].bufhigh)<<32|le32_to_cpu(ring.ex[i].buflow) :
            le32_to_cpu(ring.orig[i].buf);
        u32 flags=ex ? le32_to_cpu(ring.ex[i].flaglen) : le32_to_cpu(ring.orig[i].flaglen);
        if(ex && ring.ex[i].txvlan)return -EIO;
        if(!m->skb) {if(flags&NV_TX_VALID)return -EIO;continue;}
        if(bus!=m->dma || !m->dma_len || !nlc_linux_mapping(c,bus,m->dma_len,
            tx ? NLC_TO_DEVICE : NLC_FROM_DEVICE,m->skb->data))return -EIO;
        if(tx) {
            if((flags&(p->desc_ver==DESC_VER_1 ? LEN_MASK_V1 : LEN_MASK_V2))+1!=m->dma_len)return -EIO;
            if(!(flags&NV_TX_VALID) && (flags&NV_TX_ERROR))nlc_linux_dma_error(c,(u32)bus,NLC_TO_DEVICE);
        } else if(!(flags&NV_RX_AVAIL)) {
            unsigned length=flags&(p->desc_ver==DESC_VER_1 ? LEN_MASK_V1 : LEN_MASK_V2);
            if(length>m->dma_len || (length<ETH_HLEN && !(flags&NV_RX_ERROR)))return -EIO;
            u32 mask=p->desc_ver==DESC_VER_1 ? NV_RX_ERROR_MASK : NV_RX2_ERROR_MASK;
            u32 soft=p->desc_ver==DESC_VER_1 ? NV_RX_ERROR4 : NV_RX2_ERROR4;
            u32 framing=p->desc_ver==DESC_VER_1 ? NV_RX_FRAMINGERR : NV_RX2_FRAMINGERR;
            if((flags&NV_RX_ERROR) && (flags&mask)!=soft && (flags&mask)!=framing)
                nlc_linux_dma_error(c,(u32)bus,NLC_FROM_DEVICE);
        }
    }
    return 0;
}
static int forcedeth_quiesce(struct nlc_linux *c)
{
    struct net_device *n=c->netdev;struct fe_priv *p=netdev_priv(n);
    nv_disable_hw_interrupts(n,p->irqmask);
    nv_update_pause(n,0);nv_stop_rxtx(n);nv_txrx_reset(n);
    u8 *base=get_hwbase(n);
    u32 tx=readl(base+NvRegTransmitterControl),rx=readl(base+NvRegReceiverControl);
    u32 ts=readl(base+NvRegTransmitterStatus),rs=readl(base+NvRegReceiverStatus);
    u32 reset=readl(base+NvRegTxRxControl);
    return c->core.fault || tx==UINT32_MAX || rx==UINT32_MAX || ts==UINT32_MAX ||
        rs==UINT32_MAX || reset==UINT32_MAX || ((tx|rx|ts|rs)&1) ||
        (reset&NVREG_TXRXCTL_RESET) ? -EIO : 0;
}
static void forcedeth_link(struct nlc_linux *c)
{
    nv_linkchange(c->netdev);struct fe_priv *p=netdev_priv(c->netdev);
    unsigned encoded=p->linkspeed&NVREG_LINKSPEED_MASK;
    c->owner->speed=!c->netdev->carrier ? 0 : encoded==NVREG_LINKSPEED_1000 ? 1000 :
        encoded==NVREG_LINKSPEED_100 ? 100 : 10;
    c->owner->duplex=!c->netdev->carrier ? 0 : p->duplex ? 2 : 1;
}
const struct nlc_port_ops nlc_forcedeth_port={
    .driver=nlc_forcedeth_driver,.guard=forcedeth_guard,.quiesce=forcedeth_quiesce,
    .link=forcedeth_link,.status_reg=NvRegIrqStatus,.mask_reg=NvRegIrqMask,.irq_width=4,
    .events=NVREG_IRQSTAT_MASK,.service_events=NVREG_IRQ_RX|NVREG_IRQ_TX_OK,
    .fatal_events=NVREG_IRQ_RECOVER_ERROR
};
