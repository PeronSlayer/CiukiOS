/* Complete Linux sky2 unit. SPDX-License-Identifier: GPL-2.0-only */
#include "marvell.h"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#include <ciuki_netport2/marvell/sky2.c>
#include "native.h"
static bool nlc_sky2_match(const struct pci_func *p)
{
    if(!p || p->class_code!=2 || p->subclass)return false;
    for(const struct pci_device_id *id=sky2_id_table;id->vendor;id++)
        if(id->vendor==p->vendor && id->device==p->device)return true;
    return false;
}
const struct netif_driver nlc_net_sky2=NLC_NATIVE_DRIVER("sky2",nlc_sky2_match,0x4000,0);
static int nlc_sky2_probe(struct pci_dev *p,const struct pci_device_id *id)
{
    int e=nlc_linux_netdev_limit(2);if(e)return e;
    unsigned cap=(unsigned)nlc_linux_find_capability(p,0x10);
    if(cap) {e=nlc_linux_pcie_prepare(p);if(e)return e;p->pcie_cap=cap;}
    disable_msi=1;
    return sky2_probe(p,id);
}
static const struct pci_driver nlc_sky2_bridge={.name="sky2",.id_table=sky2_id_table,
    .probe=nlc_sky2_probe,.remove=sky2_remove};
static const struct pci_driver *nlc_sky2_driver(void) {return &nlc_sky2_bridge;}
static u32 nlc_sky2_raw(struct netif *d,unsigned reg,unsigned width)
{
    if(!d || !d->mmio)return UINT32_MAX;
    struct nlc_linux *c=d->driver_context;
    if(c)return nlc_linux_read_raw(c,reg,width);
    return width==4 ? net_read(d,reg,width) : NLC_MMIO_NARROW_READ(d->mmio,reg,width);
}
static unsigned nlc_sky2_ports(struct netif *d)
{
    u32 resources=nlc_sky2_raw(d,B2_Y2_HW_RES,1),clock=nlc_sky2_raw(d,B2_Y2_CLK_GATE,1);
    if(resources==0xff || clock==0xff)return 0;
    return (resources&CFG_DUAL_MAC_MSK)==CFG_DUAL_MAC_MSK && !(clock&Y2_STATUS_LNK2_INAC) ? 2 : 1;
}
static bool nlc_sky2_idle(struct netif *d)
{
    unsigned ports=nlc_sky2_ports(d);if(!ports)return false;
    u32 status=nlc_sky2_raw(d,STAT_CTRL,4);
    if(status==UINT32_MAX || (status&SC_STAT_OP_ON))return false;
    for(unsigned port=0;port<ports;port++)for(unsigned tx=0;tx<2;tx++) {
        unsigned q=tx ? txqaddr[port] : rxqaddr[port];
        u32 bmu=nlc_sky2_raw(d,Q_ADDR(q,Q_CSR),4);
        u32 pref=nlc_sky2_raw(d,Y2_QADDR(q,PREF_UNIT_CTRL),4);
        if(bmu==UINT32_MAX || !(bmu&BMU_IDLE) || pref==UINT32_MAX || (pref&PREF_UNIT_OP_ON))return false;
    }
    return true;
}
static int nlc_sky2_guard(struct nlc_linux *c)
{
    struct sky2_hw *hw=pci_get_drvdata(&c->pci);
    if(!hw || !hw->ports || hw->ports>2 || hw->regs!=c->owner->mmio ||
       hw->st_size!=hw->ports*64 || hw->st_idx>=hw->st_size ||
       !nlc_linux_coherent(c,hw->st_le,hw->st_dma,hw->st_size*8) ||
       nlc_linux_read_raw(c,STAT_LIST_ADDR_LO,4)!=hw->st_dma ||
       nlc_linux_read_raw(c,STAT_LIST_ADDR_HI,4) ||
       nlc_linux_read_raw(c,STAT_LAST_IDX,2)!=hw->st_size-1 ||
       nlc_linux_read_raw(c,STAT_PUT_IDX,2)>=hw->st_size)return -EIO;
    nlc_dma_barrier();
    for(unsigned port=0;port<hw->ports;port++) {
        struct net_device *n=hw->dev[port];if(!n || n!=c->netdevs[port] || !n->running)return -EIO;
        struct sky2_port *p=netdev_priv(n);
        if(p->hw!=hw || p->port!=port || p->rx_pending!=4 || p->rx_nfrags || p->rx_data_size!=1520 ||
           p->rx_next>=p->rx_pending || p->rx_put>=64 || p->tx_ring_size!=16 ||
           p->tx_prod>=16 || p->tx_cons>=16 ||
           !nlc_linux_coherent(c,p->rx_le,p->rx_le_map,64*8) ||
           !nlc_linux_coherent(c,p->tx_le,p->tx_le_map,16*8))return -EIO;
        for(unsigned i=0;i<p->rx_pending;i++) {
            struct rx_ring_info *r=p->rx_ring+i;
            if(!r->skb || r->skb->dev!=n || r->data_size!=p->rx_data_size ||
               !nlc_linux_mapping(c,r->data_addr,r->data_size,NLC_FROM_DEVICE,r->skb->data))return -EIO;
        }
        for(unsigned tx=0;tx<2;tx++) {
            unsigned q=tx ? txqaddr[port] : rxqaddr[port],count=tx ? 16 : 64;
            dma_addr_t bus=tx ? p->tx_le_map : p->rx_le_map;
            u32 get=nlc_linux_read_raw(c,Y2_QADDR(q,PREF_UNIT_GET_IDX),2);
            u32 put=nlc_linux_read_raw(c,Y2_QADDR(q,PREF_UNIT_PUT_IDX),2);
            bool initial=tx && !p->tx_cons && p->tx_prod==1 && !put &&
                (p->tx_le[0].opcode&~HW_OWNER)==OP_ADDR64;
            if(get>=count || put>=count || (put!=(tx ? p->tx_prod : p->rx_put) && !initial) ||
               nlc_linux_read_raw(c,Y2_QADDR(q,PREF_UNIT_ADDR_LO),4)!=bus ||
               nlc_linux_read_raw(c,Y2_QADDR(q,PREF_UNIT_ADDR_HI),4) ||
               nlc_linux_read_raw(c,Y2_QADDR(q,PREF_UNIT_LAST_IDX),2)!=count-1)return -EIO;
            for(unsigned i=tx ? p->tx_cons : get;i!=(tx ? p->tx_prod : put);i=(i+1)&(count-1)) {
                const struct sky2_tx_le *le=tx ? p->tx_le+i : (const void *)(p->rx_le+i);
                unsigned opcode=le->opcode&~HW_OWNER;
                if(opcode==OP_ADDR64) {if(le->addr)return -EIO;continue;}
                if(!tx && opcode==OP_TCPSTART)continue;
                if(opcode!=OP_PACKET || !nlc_linux_mapping(c,le32_to_cpu(le->addr),le16_to_cpu(le->length),
                    tx ? NLC_TO_DEVICE : NLC_FROM_DEVICE,0))return -EIO;
                if(tx) {
                    struct tx_ring_info *r=p->tx_ring+i;
                    if(r->flags!=TX_MAP_SINGLE || !r->skb || r->skb->dev!=n || r->mapaddr!=le->addr ||
                       r->maplen!=le16_to_cpu(le->length) || !(le->ctrl&EOP))return -EIO;
                }
            }
        }
    }
    return 0;
}
static int nlc_sky2_quiesce(struct nlc_linux *c)
{
    struct sky2_hw *hw=pci_get_drvdata(&c->pci);if(!hw || !hw->ports || hw->ports>2)return -EIO;
    for(unsigned port=0;port<hw->ports;port++) {
        u16 ctrl=gma_read16(hw,port,GM_GP_CTRL);
        gma_write16(hw,port,GM_GP_CTRL,ctrl&~(GM_GPCR_RX_ENA|GM_GPCR_TX_ENA));
        for(unsigned tx=0;tx<2;tx++) {
            unsigned q=tx ? txqaddr[port] : rxqaddr[port];
            sky2_write32(hw,Q_ADDR(q,Q_CSR),BMU_STOP);
            sky2_write32(hw,Y2_QADDR(q,PREF_UNIT_CTRL),PREF_UNIT_OP_OFF);
        }
    }
    sky2_write32(hw,STAT_CTRL,SC_STAT_OP_OFF);
    for(unsigned i=0;i<1000;i++) {
        if(c->core.fault)return -EIO;
        if(nlc_sky2_idle(c->owner))return 0;
        nlc_linux_delay(1);
    }
    return -EIO;
}
static void nlc_sky2_link(struct nlc_linux *c)
{
    struct sky2_port *p=netdev_priv(c->netdev);struct netif *d=nlc_native_endpoint(c);
    sky2_phy_intr(p->hw,p->port);
    d->speed=c->netdev->carrier ? p->speed : 0;
    d->duplex=c->netdev->carrier ? p->duplex==DUPLEX_FULL ? 2 : 1 : 0;
}
const struct nlc_port_ops nlc_sky2_port={.idle=nlc_sky2_idle,.driver=nlc_sky2_driver,
    .guard=nlc_sky2_guard,.quiesce=nlc_sky2_quiesce,.link=nlc_sky2_link,
    .status_reg=B0_Y2_SP_ISRC2,.mask_reg=B0_IMSK,.irq_width=4,
    .events=Y2_IS_BASE|Y2_IS_PORT_1|Y2_IS_PORT_2|Y2_IS_PHY_QLNK,
    .service_events=Y2_IS_STAT_BMU,.fatal_events=Y2_IS_ERROR,.read_clear=true,
    /* Linux network-core activation starts queues after ndo_open. */
    .activate_queue=true};
