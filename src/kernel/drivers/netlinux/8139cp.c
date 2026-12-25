/* SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_netport2/realtek/8139cp.c>
#include "native.h"
static bool nlc_cp_match(const struct pci_func *p)
{return p->vendor==0x10ec && p->device==0x8139 && p->revision>=0x20 && p->class_code==2 && !p->subclass;}
const struct netif_driver nlc_net_8139cp=NLC_NATIVE_DRIVER("8139cp",nlc_cp_match,256,1);
/* Firmware activity is an enabled engine: RxOn/TxOn in Cmd or CpRxOn/CpTxOn in CpCmd. CmdReset
 * is not: QEMU's RTL8139C+ model powers on with Cmd = CmdReset|RxBufEmpty and keeps the bit until
 * the first Cmd write (QEMU v11.1.4 hw/net/rtl8139.c, rtl8139_reset and rtl8139_ChipCmd_write),
 * with both engines off; a chip stuck in reset fails cp_reset_hw in cp_open instead. */
static bool nlc_cp_idle(struct netif *d)
{
    struct nlc_linux *c=d->driver_context;
    u32 cmd=c ? nlc_linux_read_raw(c,Cmd,1) : NLC_MMIO_NARROW_READ(d->mmio,Cmd,1);
    u32 plus=c ? nlc_linux_read_raw(c,CpCmd,2) : NLC_MMIO_NARROW_READ(d->mmio,CpCmd,2);
    return cmd!=0xff && plus!=0xffff && !(cmd&(RxOn|TxOn)) && !(plus&(CpRxOn|CpTxOn));
}
static const struct pci_driver *nlc_cp_driver(void) {return &cp_driver;}
static int nlc_cp_guard(struct nlc_linux *c)
{
    struct cp_private *p=netdev_priv(c->netdev);nlc_dma_barrier();
    if(!nlc_linux_coherent(c,p->rx_ring,p->ring_dma,CP_RING_BYTES) ||
       p->tx_ring!=p->rx_ring+8 || p->rx_tail>=8 || p->tx_head>=4 || p->tx_tail>=4 ||
       nlc_linux_read_raw(c,RxRingAddr,4)!=p->ring_dma || nlc_linux_read_raw(c,RxRingAddr+4,4) ||
       nlc_linux_read_raw(c,TxRingAddr,4)!=p->ring_dma+8*sizeof(struct cp_desc) ||
       nlc_linux_read_raw(c,TxRingAddr+4,4))return -EIO;
    for(unsigned tx=0;tx<2;tx++)for(unsigned i=0;i<(tx ? 4u : 8u);i++) {
        struct cp_desc *r=(tx ? p->tx_ring : p->rx_ring)+i;
        struct sk_buff *s=(tx ? p->tx_skb : p->rx_skb)[i];
        u32 flags=le32_to_cpu(r->opts1);unsigned bytes=flags&0x1fff;
        if(!s) {if(!tx || (flags&DescOwn))return -EIO;continue;}
        if(!!(flags&RingEnd)!=(i==(tx ? 3u : 7u)) ||
           !nlc_linux_mapping(c,le64_to_cpu(r->addr),tx ? s->len : p->rx_buf_sz,
                tx ? NLC_TO_DEVICE : NLC_FROM_DEVICE,s->data))return -EIO;
        if(tx && bytes!=s->len)return -EIO;
        if(!tx && !(flags&DescOwn) && (bytes>p->rx_buf_sz ||
           (bytes<ETH_HLEN+ETH_FCS_LEN && !(flags&RxError))))return -EIO;
    }
    return 0;
}
static int nlc_cp_quiesce(struct nlc_linux *c)
{
    cp_stop_hw(netdev_priv(c->netdev));
    for(unsigned i=0;i<1000;i++) {
        if(nlc_cp_idle(c->owner))return 0;
        nlc_linux_delay(1);
    }
    return -EIO;
}
static void nlc_cp_link(struct nlc_linux *c)
{struct cp_private *p=netdev_priv(c->netdev);mii_check_media(&p->mii_if,0,0);}
const struct nlc_port_ops nlc_8139cp_port={.idle=nlc_cp_idle,.driver=nlc_cp_driver,
    .guard=nlc_cp_guard,.quiesce=nlc_cp_quiesce,.link=nlc_cp_link,
    .status_reg=IntrStatus,.mask_reg=IntrMask,.irq_width=2,.events=cp_intr_mask,
    .service_events=RxOK|TxOK,.fatal_events=PciErr};
