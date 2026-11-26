/* SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#undef SIMPLE_DEV_PM_OPS
#define SIMPLE_DEV_PM_OPS(n,s,r) const struct dev_pm_ops n={0}
#define resource nlc_linux_resource
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_netport2/via/via-velocity.c>

#undef resource
#include "native.h"
static bool nlc_velocity_match(const struct pci_func *p)
{return p->vendor==0x1106 && p->device==0x3119 && p->class_code==2 && !p->subclass;}
const struct netif_driver nlc_net_velocity=NLC_NATIVE_DRIVER("via-velocity",nlc_velocity_match,256,1);
static const struct pci_driver *nlc_velocity_driver(void) {return &velocity_pci_driver;}
static bool nlc_velocity_idle(struct netif *d)
{
    struct nlc_linux *c=d->driver_context;
    u32 cmd=c ? nlc_linux_read_raw(c,8,4) : d->io.read_mmio(d->io.cookie,d->mmio,8);
    u32 tx=c ? nlc_linux_read_raw(c,0x30,2) : NLC_MMIO_NARROW_READ(d->mmio,0x30,2);
    u32 rx=c ? nlc_linux_read_raw(c,0x32,1) : NLC_MMIO_NARROW_READ(d->mmio,0x32,1);
    return cmd!=UINT32_MAX && tx!=0xffff && rx!=0xff && !(cmd&(CR0_RXON|CR0_TXON|CR0_SFRST)) && !(tx&0x1111) && !(rx&1);
}
static int nlc_velocity_quiesce(struct nlc_linux *c)
{
    velocity_shutdown(netdev_priv(c->netdev));
    for(unsigned i=0;i<1000;i++) {if(nlc_velocity_idle(c->owner))return 0;nlc_linux_delay(1);}
    return -EIO;
}
static int nlc_velocity_guard(struct nlc_linux *c)
{
    struct velocity_info *p=netdev_priv(c->netdev);nlc_dma_barrier();
    if(p->options.numrx!=8 || p->options.numtx!=4 || p->tx.numq<1 || p->tx.numq>4)return -EIO;
    unsigned size=8*sizeof(struct rx_desc)+p->tx.numq*4*sizeof(struct tx_desc);
    if(!nlc_linux_coherent(c,p->rx.ring,p->rx.pool_dma,size) ||
       nlc_linux_read_raw(c,MAC_REG_RDBASE_LO,4)!=p->rx.pool_dma ||
       nlc_linux_read_raw(c,MAC_REG_DEC_BASE_HI,4) || nlc_linux_read_raw(c,MAC_REG_DBF_BASE_HI,2))return -EIO;
    for(unsigned i=0;i<8;i++) {
        struct rx_desc *r=p->rx.ring+i;struct velocity_rd_info *info=p->rx.info+i;
        if(!info->skb) {if(r->rdesc0.len&OWNED_BY_NIC)return -EIO;continue;}
        if(r->pa_high || !nlc_linux_mapping(c,r->pa_low,p->rx.buf_sz,NLC_FROM_DEVICE,info->skb->data) ||
           (r->size&0x7fff)!=(unsigned)p->rx.buf_sz)return -EIO;
        unsigned bytes=r->rdesc0.len&0x3fff;
        if(!(r->rdesc0.len&OWNED_BY_NIC) && (bytes>(unsigned)p->rx.buf_sz ||
           (bytes<ETH_HLEN+ETH_FCS_LEN && (r->rdesc0.RSR&RSR_RXOK))))return -EIO;
    }
    for(int q=0;q<p->tx.numq;q++) {
        unsigned offset=8*sizeof(struct rx_desc)+q*4*sizeof(struct tx_desc);
        if((u8 *)p->tx.rings[q]!=(u8 *)p->rx.ring+offset ||
           p->tx.pool_dma[q]!=p->rx.pool_dma+offset)return -EIO;
        if(p->tx.used[q]<0 || p->tx.used[q]>4 || p->tx.curr[q]<0 || p->tx.curr[q]>=4 ||
           p->tx.tail[q]<0 || p->tx.tail[q]>=4 ||
           nlc_linux_read_raw(c,MAC_REG_TDBASE_LO+q*4,4)!=p->tx.pool_dma[q])return -EIO;
        for(unsigned i=0;i<4;i++) {
            struct tx_desc *r=p->tx.rings[q]+i;struct velocity_td_info *info=p->tx.infos[q]+i;
            if(!info->skb) {if(r->tdesc0.len&OWNED_BY_NIC)return -EIO;continue;}
            if(info->nskb_dma!=1 || r->td_buf[0].pa_high || (r->tdesc0.len&0x3fff)!=info->skb->len ||
               !nlc_linux_mapping(c,r->td_buf[0].pa_low,info->skb->len,NLC_TO_DEVICE,info->skb->data))return -EIO;
        }
    }
    return 0;
}
static void nlc_velocity_link(struct nlc_linux *c)
{
    struct velocity_info *p=netdev_priv(c->netdev);u16 control=0,status=0;
    if(velocity_mii_read(p->mac_regs,MII_BMCR,&control) || velocity_mii_read(p->mac_regs,MII_BMSR,&status) ||
       control==0xffff || status==0xffff) {nlc_linux_warn(true);return;}
    u32 media=check_connection_type(p->mac_regs);
    bool up=velocity_get_link(c->netdev) && (status&BMSR_LSTATUS) &&
        !(control&(BMCR_RESET|BMCR_PDOWN|BMCR_ANRESTART)) && (!(control&BMCR_ANENABLE) || (status&BMSR_ANEGCOMPLETE));
    c->netdev->carrier=up;c->owner->speed=!up ? 0 : media&VELOCITY_SPEED_1000 ? 1000 : media&VELOCITY_SPEED_100 ? 100 : 10;
    c->owner->duplex=!up ? 0 : media&VELOCITY_DUPLEX_FULL ? 2 : 1;
}
const struct nlc_port_ops nlc_velocity_port={.idle=nlc_velocity_idle,.driver=nlc_velocity_driver,
    .guard=nlc_velocity_guard,.quiesce=nlc_velocity_quiesce,.link=nlc_velocity_link,
    .status_reg=MAC_REG_ISR,.mask_reg=MAC_REG_IMR,.irq_width=4,.events=INT_MASK_DEF,
    .service_events=ISR_PRXI|ISR_PTXI,.fatal_events=ISR_TXSTLI|ISR_RXSTLI};
