/* Complete Linux b44 unit and PCI/native ownership adapter.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "ssb.h"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_netport2/broadcom/b44.c>
#include "native.h"
static bool nlc_b44_match(const struct pci_func *p)
{return p->vendor==0x14e4 && (p->device==0x4401 || p->device==0x4402 || p->device==0x170c) && p->class_code==2 && !p->subclass;}
const struct netif_driver nlc_net_b44=NLC_NATIVE_DRIVER("b44",nlc_b44_match,8192,0);
static int bridge_probe(struct pci_dev *p,const struct pci_device_id *id)
{
    (void)id;struct ssb_bus *b=nlc_ssb_probe(p);if(!b)return -ENODEV;
    dma_desc_sync_size=64;
    int e=b44_init_one(b->ethernet,&b44_ssb_tbl[0]);
    if(!e && p->dev.context->core.fault)e=-EIO;
    /* A failed donor probe may still own DMA. The native owner retains its
     * allocations until its existing quarantine path can prove safety. */
    return e;
}
static void bridge_remove(struct pci_dev *p)
{
    struct ssb_bus *b=p->dev.context->bus_private;
    if(!b) {nlc_linux_warn(true);return;}
    b44_remove_one(b->ethernet);
    if(!p->dev.context->core.fault && !nlc_ssb_restore(b)) {
        p->dev.context->bus_private=0;nlc_linux_free(b);
    }
}
static const struct pci_device_id ids[]={
    {PCI_DEVICE(0x14e4,0x4401)}, {PCI_DEVICE(0x14e4,0x4402)}, {PCI_DEVICE(0x14e4,0x170c)}, {0}};
static const struct pci_driver bridge={.name="b44",.id_table=ids,.probe=bridge_probe,.remove=bridge_remove};
static const struct pci_driver *nlc_b44_driver(void) {return &bridge;}
static u32 window_read(struct netif *d)
{
    d->io.write(d->io.cookie,0xcf8,0x80000080u|(u32)d->pci.bus<<16|(u32)d->pci.dev<<11|(u32)d->pci.fn<<8,4);
    return d->io.read(d->io.cookie,0xcfc,4);
}
static bool window_write(struct netif *d,u32 value)
{
    for(unsigned i=0;i<51;i++) {
        d->io.write(d->io.cookie,0xcf8,0x80000080u|(u32)d->pci.bus<<16|(u32)d->pci.dev<<11|(u32)d->pci.fn<<8,4);
        d->io.write(d->io.cookie,0xcfc,value,4);
        if(window_read(d)==value)return true;
        if(d->io.delay(d->io.cookie,10))return false;
    }
    return false;
}
static bool nlc_b44_idle(struct netif *d)
{
    struct nlc_linux *c=d->driver_context;u32 saved=0,flags=0;
    bool valid=true;
    if(!c) {
        /* Claims already exist. Inspect the Ethernet core without resetting
         * it, then restore the firmware window even on a failed proof.
         * No IRQ callback can observe the temporary selection. */
        flags=irq_save();saved=window_read(d);
        valid=saved!=UINT32_MAX && window_write(d,0x18000000);
        if(valid) {
            u32 id=net_read(d,0xffc,4);
            valid=id!=UINT32_MAX && (id>>16)==0x4243 && ((id&0x8ff0)>>4)==0x806;
        }
    }
    u32 tx=UINT32_MAX,rx=UINT32_MAX,ts=UINT32_MAX,rs=UINT32_MAX;
    if(valid) {
        tx=c ? nlc_linux_read_raw(c,B44_DMATX_CTRL,4) : net_read(d,B44_DMATX_CTRL,4);
        rx=c ? nlc_linux_read_raw(c,B44_DMARX_CTRL,4) : net_read(d,B44_DMARX_CTRL,4);
        ts=c ? nlc_linux_read_raw(c,B44_DMATX_STAT,4) : net_read(d,B44_DMATX_STAT,4);
        rs=c ? nlc_linux_read_raw(c,B44_DMARX_STAT,4) : net_read(d,B44_DMARX_STAT,4);
    }
    if(!c) {
        if(saved==UINT32_MAX || !window_write(d,saved))valid=false;
        irq_restore(flags);
    }
    return valid && tx!=UINT32_MAX && rx!=UINT32_MAX && ts!=UINT32_MAX && rs!=UINT32_MAX &&
        !(tx&1) && !(rx&1) && !(ts&DMATX_STAT_SMASK) && !(rs&DMARX_STAT_SMASK);
}

static int nlc_b44_guard(struct nlc_linux *c)
{
    struct b44 *p=netdev_priv(c->netdev);struct ssb_bus *b=c->bus_private;
    nlc_dma_barrier();
    if(!b || b->mapped!=b->ethernet->core_index ||
       !nlc_linux_coherent(c,p->rx_ring,p->rx_ring_dma,DMA_TABLE_BYTES) ||
       !nlc_linux_coherent(c,p->tx_ring,p->tx_ring_dma,DMA_TABLE_BYTES) ||
       (p->rx_ring_dma&4095) || (p->tx_ring_dma&4095) || p->dma_offset!=0x40000000 ||
       p->rx_cons>=512 || p->rx_prod>=512 || p->tx_cons>=512 || p->tx_prod>=512 ||
       ((p->rx_prod-p->rx_cons)&511)!=4 || ((p->tx_prod-p->tx_cons)&511)>3 ||
       nlc_linux_read_raw(c,B44_DMARX_ADDR,4)!=p->rx_ring_dma+p->dma_offset ||
       nlc_linux_read_raw(c,B44_DMATX_ADDR,4)!=p->tx_ring_dma+p->dma_offset)return -EIO;
    u32 rs=nlc_linux_read_raw(c,B44_DMARX_STAT,4),ts=nlc_linux_read_raw(c,B44_DMATX_STAT,4);
    if(rs==UINT32_MAX || ts==UINT32_MAX || ((rs|ts)&7) ||
       (((rs&4095)/8-p->rx_cons)&511)>4 ||
       (((ts&4095)/8-p->tx_cons)&511)>((p->tx_prod-p->tx_cons)&511))return -EIO;
    for(unsigned tx=0;tx<2;tx++) {
        unsigned first=tx ? p->tx_cons : p->rx_cons,last=tx ? p->tx_prod : p->rx_prod;
        for(unsigned i=first;i!=last;i=(i+1)&511) {
            struct ring_info *r=(tx ? p->tx_buffers : p->rx_buffers)+i;
            struct dma_desc *desc=(tx ? p->tx_ring : p->rx_ring)+i;
            struct sk_buff *s=r->skb;
            unsigned bytes=tx && s ? s->len : RX_PKT_BUF_SZ;
            if(!s || le32_to_cpu(desc->addr)!=r->mapping+p->dma_offset ||
               (le32_to_cpu(desc->ctrl)&DESC_CTRL_LEN)!=bytes ||
               !!(le32_to_cpu(desc->ctrl)&DESC_CTRL_EOT)!=(i==511) ||
               !nlc_linux_mapping(c,r->mapping,bytes,tx ? NLC_TO_DEVICE : NLC_FROM_DEVICE,s->data))return -EIO;
        }
    }
    return 0;
}
static int nlc_b44_quiesce(struct nlc_linux *c)
{
    b44_halt(netdev_priv(c->netdev));
    for(unsigned i=0;i<1000;i++) {
        if(c->core.fault)return -EIO;
        if(nlc_b44_idle(c->owner))return 0;
        nlc_linux_delay(1);
    }
    return -EIO;
}
static void nlc_b44_link(struct nlc_linux *c)
{
    struct b44 *p=netdev_priv(c->netdev);
    if(c->netdev->phydev)nlc_phy_link(c->netdev->phydev);else b44_check_phy(p);
    c->owner->speed=c->netdev->carrier ? (p->flags&B44_FLAG_100_BASE_T ? 100 : 10) : 0;
    c->owner->duplex=c->netdev->carrier ? (p->flags&B44_FLAG_FULL_DUPLEX ? 2 : 1) : 0;
}
static void nlc_b44_stats(struct nlc_linux *c,struct rtnl_link_stats64 *stats)
{
    b44_stats_update(netdev_priv(c->netdev));b44_get_stats64(c->netdev,stats);
}
const struct nlc_port_ops nlc_b44_port={.idle=nlc_b44_idle,.driver=nlc_b44_driver,.guard=nlc_b44_guard,
    .quiesce=nlc_b44_quiesce,.link=nlc_b44_link,.stats=nlc_b44_stats,.status_reg=B44_ISTAT,.mask_reg=B44_IMASK,.irq_width=4,
    .events=IMASK_DEF,.service_events=ISTAT_RX|ISTAT_TX,.fatal_events=ISTAT_DSCE|ISTAT_DATAE|ISTAT_DPE};
