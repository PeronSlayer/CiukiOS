/* Private services used by the complete r8169 MAC.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
static void work_run(struct nlc_callback *c)
{struct work_struct *w=container_of(c,struct work_struct,cb);w->function(w);}
void nlc_linux_work_init(struct work_struct *w,void (*fn)(struct work_struct *))
{
    if(!w || !fn || !nlc_linux_active) {nlc_linux_warn(true);return;}
    w->function=fn;if(nlc_callback_init(&nlc_linux_active->core,&w->cb,work_run))nlc_linux_warn(true);
}
bool nlc_linux_work_schedule(struct work_struct *w)
{
    if(!w || w->cb.pending)return false;
    if(w->cb.owner && !w->cb.owner->stopping)w->cb.disabled=false;
    return !nlc_callback_schedule(&w->cb,nlc_linux_now());
}
bool nlc_linux_work_cancel(struct work_struct *w)
{
    if(!w)return false;
    bool pending=w->cb.pending;
    if(nlc_callback_cancel(&w->cb))nlc_linux_warn(true);
    return pending;
}
void nlc_linux_rtnl_lock(void)
{if(!nlc_linux_active || nlc_linux_active->rtnl_owned)nlc_linux_warn(true);else nlc_linux_active->rtnl_owned=true;}
void nlc_linux_rtnl_unlock(void)
{if(!nlc_linux_active || !nlc_linux_active->rtnl_owned)nlc_linux_warn(true);else nlc_linux_active->rtnl_owned=false;}
void nlc_linux_mutex_lock(struct mutex *m)
{if(!m || m->held || !nlc_linux_active)nlc_linux_warn(true);else m->held=true;}
void nlc_linux_mutex_unlock(struct mutex *m)
{if(!m || !m->held || !nlc_linux_active)nlc_linux_warn(true);else m->held=false;}
struct page *nlc_linux_rx_page(int node,unsigned flags,unsigned order)
{
    (void)node;(void)flags;
    struct nlc_linux *c=nlc_linux_active;
    /* The sole donor call is explicitly patched to request a 2 KiB
     * receive buffer, not a Linux physical-page allocation. */
    if(!c || order!=0)return 0;
    struct nlc_skb *s=nlc_skb_alloc(&c->core,NLC_DATA_BYTES);if(!s)return 0;
    struct page *p=&c->pages[s-c->core.skb];p->slot=s;return p;
}
void nlc_linux_rx_page_free(struct page *p,unsigned order)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c && c->native && (c->core.fault || c->owner->fault_pending))return;
    if(!p || order || !p->slot || nlc_skb_free(p->slot)) {nlc_linux_warn(true);return;}
    p->slot=0;
}
dma_addr_t nlc_linux_page_map(struct device *d,struct page *p,size_t off,size_t bytes,int direction)
{
    if(!p || !p->slot || off>NLC_DATA_BYTES || bytes>NLC_DATA_BYTES-off)return 0;
    return nlc_linux_dma_map(d,p->slot->head+off,bytes,direction);
}
void nlc_linux_dma_sync(struct device *d,dma_addr_t bus,size_t bytes,int direction)
{
    if(!d || !d->context || !bytes || direction!=DMA_FROM_DEVICE) {nlc_linux_warn(true);return;}
    struct nlc_linux *c=d->context;
    for(unsigned i=0;i<NLC_DMA_MAPS;i++) {
        struct nlc_dma_map *m=&c->core.maps[i];
        if(m->active && m->direction==NLC_FROM_DEVICE && bus>=m->bus &&
           bus-m->bus<=m->length && bytes<=m->length-(bus-m->bus)) {nlc_dma_barrier();return;}
    }
    nlc_linux_warn(true);
}
int nlc_linux_skb_pad(struct sk_buff *s,unsigned bytes,bool free_on_error)
{
    if(!s || !s->slot)return -EINVAL;
    if(bytes<=s->len)return 0;
    void *p=nlc_linux_skb_put(s,bytes-s->len);
    if(!p) {if(free_on_error)nlc_linux_free_skb(s);return -ENOMEM;}
    memset(p,0,bytes-(unsigned)((u8 *)p-s->data));return 0;
}
void *nlc_linux_skb_header(struct sk_buff *s,int offset,int length,void *buffer)
{
    (void)buffer;
    if(!s || offset<0 || length<0 || (unsigned)offset>s->len ||
       (unsigned)length>s->len-(unsigned)offset)return 0;
    return s->data+offset;
}
void nlc_linux_skb_copy(struct sk_buff *s,const void *data,unsigned bytes)
{
    if(!s || !data || !s->slot || bytes>s->slot->capacity) {nlc_linux_warn(true);return;}
    /* The donor updates tail/len after this copy. Put publishes the same
     * initialized extent to the native slot before the RX ownership handoff. */
    void *p=nlc_linux_skb_put(s,bytes);if(p)memcpy(p,data,bytes);
}
bool nlc_linux_subqueue_stop(struct net_device *n,unsigned q,unsigned available,unsigned stop,unsigned start)
{
    (void)start;if(q) {nlc_linux_warn(true);return false;}
    if(available<stop)netif_stop_queue(n);
    return !netif_queue_stopped(n);
}
void nlc_linux_subqueue_wake(struct net_device *n,unsigned q,unsigned packets,unsigned bytes,unsigned available,unsigned start)
{
    if(q) {nlc_linux_warn(true);return;}
    nlc_linux_queue_done(n,packets,bytes);
    if(packets && available>=start && netif_carrier_ok(n))netif_wake_queue(n);
}
void nlc_linux_stats_rx(struct net_device *n,unsigned bytes)
{n->stats.rx_packets++;n->stats.rx_bytes+=bytes;}
void nlc_linux_stats_tx(struct net_device *n,unsigned packets,unsigned bytes)
{n->stats.tx_packets+=packets;n->stats.tx_bytes+=bytes;}
void nlc_linux_stats_copy(struct rtnl_link_stats64 *out,const struct net_device_stats *s)
{
#define COPY(f) out->f=s->f
    COPY(rx_packets);COPY(tx_packets);COPY(rx_bytes);COPY(tx_bytes);COPY(rx_errors);COPY(tx_errors);
    COPY(rx_dropped);COPY(tx_dropped);COPY(multicast);COPY(collisions);
    COPY(rx_length_errors);COPY(rx_over_errors);COPY(rx_crc_errors);COPY(rx_frame_errors);COPY(rx_fifo_errors);COPY(rx_missed_errors);
    COPY(tx_aborted_errors);COPY(tx_carrier_errors);COPY(tx_fifo_errors);COPY(tx_heartbeat_errors);COPY(tx_window_errors);
#undef COPY
}
void nlc_linux_random_addr(u8 *a)
{memset(a,0,ETH_ALEN);nlc_linux_warn(true);}
int nlc_linux_select_bars(struct pci_dev *p,unsigned flags)
{
    if(!p || !p->dev.context)return 0;
    unsigned b=nlc_netif_bar(p->dev.context->owner);if(b>=6)return 0;
    return (nlc_linux_resource(p,b,2)&flags) ? (int)BIT(b) : 0;
}
int nlc_linux_iomap_regions(struct pci_dev *p,unsigned mask,const char *name)
{
    if(!p || !p->dev.context)return -EINVAL;
    struct nlc_linux *c=p->dev.context;unsigned bar=nlc_netif_bar(c->owner);
    if(bar>=6 || mask!=BIT(bar))return -EINVAL;
    int e=nlc_linux_regions(p,name);if(e)return e;
    c->iomaps[bar]=nlc_linux_iomap(p,bar,0);return c->iomaps[bar] ? 0 : -ENODEV;
}
void **nlc_linux_iomap_table(struct pci_dev *p)
{return p && p->dev.context ? p->dev.context->iomaps : 0;}
int nlc_linux_irq_vectors(struct pci_dev *p,unsigned min,unsigned max,unsigned flags)
{return p && p->dev.context && min==1 && max>=1 && (flags&PCI_IRQ_INTX) ? 1 : -EOPNOTSUPP;}
void nlc_linux_clear_master(struct pci_dev *p)
{
    if(!p || !p->dev.context) {nlc_linux_warn(true);return;}
    u16 command=0;
    if(nlc_linux_config_read(p,4,2,&command) || nlc_linux_config_write(p,4,2,command&~4u))nlc_linux_warn(true);
}
int nlc_linux_pci_status(struct pci_dev *p)
{
    u16 status=0;int e=nlc_linux_config_read(p,6,2,&status);if(e)return e;
    u16 errors=status&0xf900;
    if(errors && nlc_linux_config_write(p,6,2,errors))return -EIO;
    return errors;
}
/* Bounded endpoint capability walk. The bus owner remains responsible for
 * bridges; no upstream-link, global ASPM or resource reassignment here. */
static int endpoint_capabilities(struct pci_dev *p,unsigned *express,unsigned *msi)
{
    if(!p || p->dev.context!=nlc_linux_active)return -EINVAL;
    *express=*msi=0;u16 status=0;u8 pos=0;u64 seen=0;
    if(nlc_linux_config_read(p,6,2,&status) || status==0xffff)return -EIO;
    if(!(status&0x10))return -ENODEV;
    if(nlc_linux_config_read(p,0x34,1,&pos))return -EIO;
    for(unsigned count=0;pos && count<48;count++) {
        if(pos<0x40 || pos>0xfc || (pos&3) || (seen&(1ull<<(pos/4))))return -ENODEV;
        seen|=1ull<<(pos/4);u16 cap=0;
        if(nlc_linux_config_read(p,pos,2,&cap) || cap==0xffff)return -EIO;
        if((cap&0xff)==0x10) {
            if(*express || pos>0xe8)return -ENODEV;
            u16 flags=0;if(nlc_linux_config_read(p,pos+2,2,&flags))return -EIO;
            if(!(flags&15) || (flags&15)>2 || (flags&0xf0))return -ENODEV;
            *express=pos;
        }
        if((cap&0xff)==5) {if(*msi || pos>0xf8)return -ENODEV;*msi=pos;}
        pos=(u8)(cap>>8);
    }
    return pos || !*express ? -ENODEV : 0;
}
static int config_word(struct pci_dev *p,unsigned reg,u16 clear,u16 set)
{
    u16 value=0,check=0;int e=nlc_linux_config_read(p,reg,2,&value);
    if(e || value==0xffff)return -EIO;
    value=(value&~clear)|set;
    if(nlc_linux_config_write(p,reg,2,value) || nlc_linux_config_read(p,reg,2,&check) || check!=value) {
        nlc_linux_warn(true);return -EIO;
    }
    return 0;
}
int nlc_linux_pcie_word(struct pci_dev *p,unsigned reg,u16 clear,u16 set)
{
    unsigned express,msi;int e=endpoint_capabilities(p,&express,&msi);if(e)return e;
    if(reg!=8 && reg!=16)return -EOPNOTSUPP;
    return config_word(p,express+reg,clear,set);
}
int nlc_linux_pcie_link(struct pci_dev *p,unsigned state)
{
    if(state&~(PCIE_LINK_STATE_L0S|PCIE_LINK_STATE_L1))return -EOPNOTSUPP;
    return nlc_linux_pcie_word(p,16,(u16)state,0);
}
int nlc_linux_pcie_readrq(struct pci_dev *p,unsigned bytes)
{
    unsigned encoding=0;
    if(bytes<128 || bytes>4096 || (bytes&(bytes-1)))return -EINVAL;
    for(unsigned n=bytes; n>128; n>>=1)encoding++;
    return nlc_linux_pcie_word(p,8,0x7000,(u16)(encoding<<12));
}
int nlc_linux_pcie_prepare(struct pci_dev *p)
{
    unsigned express,msi;int e=endpoint_capabilities(p,&express,&msi);if(e)return e;
    if(msi) {e=config_word(p,msi+2,1,0);if(e)return e;}
    e=config_word(p,express+16,2,0);if(e)return e;
    p->pcie=true;return 0;
}
int nlc_linux_pm_get(struct device *d)
{
    if(!d || d->context!=nlc_linux_active || d->pm_refs==UINT_MAX)return -EINVAL;
    d->pm_refs++;return 0;
}
int nlc_linux_pm_put(struct device *d)
{
    if(!d || d->context!=nlc_linux_active || !d->pm_refs)return -EINVAL;
    d->pm_refs--;return 0;
}
void nlc_linux_fromio(void *out,const volatile void *in,size_t bytes)
{
    u8 *p=out;for(size_t i=0;i<bytes;i++)p[i]=(u8)nlc_linux_read((const volatile u8 *)in+i,1);
}
