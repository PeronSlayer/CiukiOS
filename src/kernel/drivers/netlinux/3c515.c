/* Complete Linux v6.12 ISA 3c515 unit, private native glue.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "isa.h"
bool registry_valid(int,gen_t) __attribute__((weak));
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wpointer-sign"
static void nlc_cs_write(u32,unsigned long);
static u32 nlc_cs_read32(unsigned long);
#undef outw
#define outw(v,p) nlc_cs_write(v,p)
#undef inb
#undef outb
#define inb(p) nlc_isa_read(p,1)
#define outb(v,p) nlc_isa_write(p,v,1)
#undef inl
#define inl nlc_cs_read32
#define tc515_probe nlc_tc515_probe
#include <ciuki_netport2/3com/3c515.c>

#include "native.h"
static void nlc_cs_write(u32 value,unsigned long port)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c && port==c->owner->base+EL3_CMD && (value&0xf800)==SetIntrEnb) {
        if(value&0x7ff)c->desired_mask=value&0x7ff;
        value=SetIntrEnb;
    }
    if(c && port==c->owner->base+EL3_CMD) {
        unsigned wait;
        for(wait=0;wait<1000;wait++) {
            u32 status=nlc_isa_read(port,2);
            if(status==65535) {nlc_linux_warn(true);return;}
            if(!(status&CmdInProgress))break;
            nlc_linux_delay(1);
        }
        if(wait==1000) {nlc_linux_warn(true);return;}
    }
    nlc_isa_write(port,value,2);
}
static bool nlc_cs_idle(struct netif *d)
{
    u32 status=net_read(d,EL3_STATUS,2);
    if(status==65535 || (status&(CmdInProgress|DMAInProgress)))return false;
    u32 f=irq_save();net_write(d,EL3_CMD,SelectWindow|4,2);u32 diag=net_read(d,Wn4_NetDiag,2);
    net_write(d,EL3_CMD,SelectWindow|((status>>13)&7),2);irq_restore(f);
    return diag!=65535 && !(diag&0x0e00);
}
static int nlc_cs_probe(struct nlc_linux *c)
{
    if(!check_device(c->owner->base))return -ENODEV;
    struct net_device *n=alloc_etherdev(sizeof(struct corkscrew_private));if(!n)return -ENOMEM;
    struct pnp_dev p={.dev={.context=c},.port=c->owner->base,.irq=c->pci.irq};
    n->mem_start=c->owner->media_control;
    int e=corkscrew_setup(n,c->owner->base,&p,0);
    if(e)return e;
    struct corkscrew_private *vp=netdev_priv(n);
    if((vp->capabilities&~0x20)!=0x11c7 || n->dma!=c->owner->isa_dma || !n->dma || n->irq!=c->pci.irq ||
       vp->default_media>=ARRAY_SIZE(media_tbl) || (vp->autoselect && !(vp->available_media&0x7e)))return -ENODEV;
    if(c->owner->dma_phys>0x1000000u-7*PAGE_SIZE) {
        vp->bus_master=vp->full_bus_master_rx=vp->full_bus_master_tx=0;
    }
    dma_addr_t bus;
    vp->rx_ring=dma_alloc_coherent(&c->pci.dev,(RX_RING_SIZE+TX_RING_SIZE)*sizeof(*vp->rx_ring),&bus,GFP_KERNEL);
    if(!vp->rx_ring)return -ENOMEM;
    vp->tx_ring=(void *)(vp->rx_ring+RX_RING_SIZE);
    /* ISA variants use the same leased cascade channel even when donor
     * capability bits select its Boomerang-style descriptor interface. */
    enable_dma(n->dma);set_dma_mode(n->dma,DMA_MODE_CASCADE);
    vp->dev=NULL; /* PnP lease belongs to the common owner, no stack pointer. */
    return 0;
}
static dma_addr_t nlc_cs_ring_bus(struct nlc_linux *c)
{
    struct corkscrew_private *p=netdev_priv(c->netdev);
    for(unsigned i=0;i<NLC_COHERENT;i++)if(c->coherent[i].pointer==p->rx_ring)return c->coherent[i].bus;
    nlc_linux_warn(true);return UINT32_MAX;
}
static bool nlc_cs_tx_owned(struct nlc_linux *c,struct sk_buff *s)
{for(unsigned i=0;i<4;i++)if(s && c->native_tx[i]==s)return true;return false;}
static u32 nlc_cs_read32(unsigned long port)
{
    u32 value=nlc_isa_read(port,4);struct nlc_linux *c=nlc_linux_active;
    if(c && c->opened && port==c->owner->base+DownListPtr) {
        struct corkscrew_private *p=netdev_priv(c->netdev);
        if(p->full_bus_master_tx && value) {
            dma_addr_t tb=nlc_cs_ring_bus(c)+RX_RING_SIZE*sizeof(*p->rx_ring);bool valid=false;
            if(p->cur_tx-p->dirty_tx<=TX_RING_SIZE)for(unsigned at=p->dirty_tx;at!=p->cur_tx;at++)
                if(value==tb+(at%TX_RING_SIZE)*sizeof(*p->tx_ring))valid=true;
            if(!valid)nlc_linux_warn(true);
        }
    }
    return value;
}
static void nlc_cs_remove(struct nlc_linux *c)
{
    struct net_device *n=c->netdev;unregister_netdev(n);
    struct corkscrew_private *p=netdev_priv(n);
    if(p->bus_master && nlc_cs_tx_owned(c,p->tx_skb)) {dev_kfree_skb(p->tx_skb);p->tx_skb=NULL;}
    dma_addr_t bus=nlc_cs_ring_bus(c);
    dma_free_coherent(&c->pci.dev,(RX_RING_SIZE+TX_RING_SIZE)*sizeof(*p->rx_ring),p->rx_ring,bus);
    free_dma(n->dma);release_region(n->base_addr,CORKSCREW_TOTAL_SIZE);free_netdev(n);
}
static int nlc_cs_guard(struct nlc_linux *c)
{
    struct netif *d=c->owner;struct corkscrew_private *p=netdev_priv(c->netdev);
    if(!registry_valid)return -EIO;
    for(unsigned i=0;i<3;i++)if(d->isa_claims[i]<0 || !registry_valid(d->isa_claims[i],d->isa_generations[i]))return -EIO;
    u32 s=nlc_linux_read_raw(c,EL3_STATUS,2);
    if(s==65535 || (s&(AdapterFailure|CmdInProgress)))return -EIO;
    if((p->bus_master || p->full_bus_master_rx || p->full_bus_master_tx) &&
       d->dma_phys>0x1000000u-7*PAGE_SIZE)return -EIO;
    dma_addr_t rb=nlc_cs_ring_bus(c),tb=rb+RX_RING_SIZE*sizeof(*p->rx_ring);
    if(!nlc_linux_coherent(c,p->rx_ring,rb,(RX_RING_SIZE+TX_RING_SIZE)*sizeof(*p->rx_ring)) ||
       p->tx_ring!=(void *)(p->rx_ring+RX_RING_SIZE) || p->cur_tx-p->dirty_tx>TX_RING_SIZE)return -EIO;
    if(p->cur_rx-p->dirty_rx>RX_RING_SIZE)return -EIO;
    if(p->full_bus_master_rx) {
        u32 hw=nlc_isa_read(d->base+UpListPtr,4);
        if(hw<rb || hw-rb>=RX_RING_SIZE*sizeof(*p->rx_ring) || (hw-rb)%sizeof(*p->rx_ring))return -EIO;
        for(unsigned i=0;i<RX_RING_SIZE;i++) {
            struct boom_rx_desc *r=&p->rx_ring[i];struct sk_buff *skb=p->rx_skbuff[i];
            if(!skb) {
                bool pending=false;
                for(unsigned at=p->dirty_rx;at!=p->cur_rx;at++)if(at%RX_RING_SIZE==i)pending=true;
                if(!pending || !(r->status&RxDComplete))return -EIO;
                continue;
            }
            if(r->next!=rb+((i+1)%RX_RING_SIZE)*sizeof(*r) ||
               r->addr!=nlc_isa_bus(skb->data) || (u32)r->length!=(PKT_BUF_SZ|0x80000000u) ||
               ((r->status&RxDComplete) && !(r->status&RxDError) &&
                ((r->status&0x1fff)<ETH_HLEN || (r->status&0x1fff)>NET_FRAME_MAX)))return -EIO;
        }
    }
    if(p->full_bus_master_rx && p->cur_rx!=p->dirty_rx) {
        spin_lock(&p->lock);boomerang_rx(c->netdev);spin_unlock(&p->lock);
        if(c->core.fault)return -EIO;
    }
    if(p->bus_master && nlc_cs_tx_owned(c,p->tx_skb)) {
        struct sk_buff *skb=p->tx_skb;
        if(nlc_isa_read(d->base+Wn7_MasterAddr,4)!=nlc_isa_bus(skb->data) ||
           nlc_isa_read(d->base+Wn7_MasterLen,2)!=((skb->len+3)&~3u))return -EIO;
    }
    if(p->full_bus_master_tx) {
        u32 hw=nlc_isa_read(d->base+DownListPtr,4);bool found=!hw;
        for(unsigned at=p->dirty_tx;at!=p->cur_tx;at++) {
            unsigned i=at%TX_RING_SIZE;struct boom_tx_desc *r=&p->tx_ring[i];struct sk_buff *skb=p->tx_skbuff[i];
            u32 next=at+1==p->cur_tx ? 0 : tb+((i+1)%TX_RING_SIZE)*sizeof(*r);
            if(!skb || r->next!=next || r->addr!=nlc_isa_bus(skb->data) ||
               (u32)r->length!=(skb->len|0x80000000u))return -EIO;
            if(hw==tb+i*sizeof(*r))found=true;
        }
        if(!found)return -EIO;
    }
    return 0;
}
static int nlc_cs_quiesce(struct nlc_linux *c)
{
    nlc_cs_write(RxDisable,c->owner->base+EL3_CMD);nlc_cs_write(TxDisable,c->owner->base+EL3_CMD);
    struct corkscrew_private *p=netdev_priv(c->netdev);
    if(p->full_bus_master_rx || p->bus_master)nlc_cs_write(UpStall,c->owner->base+EL3_CMD);
    if(p->full_bus_master_tx || p->bus_master)nlc_cs_write(DownStall,c->owner->base+EL3_CMD);
    disable_dma(c->owner->isa_dma);
    for(unsigned i=0;i<1000;i++) {
        if(nlc_cs_idle(c->owner))return 0;
        nlc_linux_delay(1);
    }
    return -EIO;
}
static void nlc_cs_link(struct nlc_linux *c)
{
    u32 s=nlc_linux_read_raw(c,EL3_STATUS,2);nlc_cs_write(SelectWindow|4,c->owner->base+EL3_CMD);
    u32 media=nlc_isa_read(c->owner->base+Wn4_Media,2);
    nlc_cs_write(SelectWindow|((s>>13)&7),c->owner->base+EL3_CMD);
    if(s==65535 || media==65535) {nlc_linux_warn(true);return;}
    if(media&Media_LnkBeat)netif_carrier_on(c->netdev);else netif_carrier_off(c->netdev);
    c->owner->speed=c->netdev->if_port==4 || c->netdev->if_port==5 ? 100 : 10;
    c->owner->duplex=1;
}
static void nlc_cs_mask(struct nlc_linux *c,bool enable)
{
    u32 f=irq_save();nlc_linux_write_raw(c,EL3_CMD,SetIntrEnb|(enable ? c->desired_mask : 0),2);irq_restore(f);
}
static bool nlc_cs_irq(struct netif *d)
{
    struct nlc_linux *c=d->driver_context;u32 s=nlc_linux_read_raw(c,EL3_STATUS,2);
    if(s!=65535 && !(s&IntLatch))return false;
    nlc_cs_mask(c,false);d->pending|=1;
    if(s==65535 || (s&AdapterFailure))d->fault_pending=c->core.fault=true;
    return true;
}
const struct netif_driver nlc_net_3c515=NLC_NATIVE_DRIVER("3c515",NULL,32,0);
const struct nlc_port_ops nlc_3c515_port={.pio=true,.idle=nlc_cs_idle,.isa_probe=nlc_cs_probe,
    .isa_remove=nlc_cs_remove,.guard=nlc_cs_guard,.quiesce=nlc_cs_quiesce,
    .link=nlc_cs_link,.irq_top=nlc_cs_irq,.irq_mask=nlc_cs_mask};
