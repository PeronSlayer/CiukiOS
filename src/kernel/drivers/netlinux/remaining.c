/* Additional platform services for the remaining original NIC units.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#include "native.h"
bool nlc_linux_wait_clear(const volatile void *p,u32 bits,unsigned width,unsigned limit)
{
    for(unsigned i=0;i<limit;i++) {
        u32 v=nlc_linux_read(p,width);
        if(v==(width==1 ? 0xffu : width==2 ? 0xffffu : UINT32_MAX))break;
        if(!(v&bits))return true;
        nlc_linux_delay(1);
    }
    nlc_linux_warn(true);return false;
}
const struct netif_driver *nlc_extra_match(const struct pci_func *p)
{
    const struct netif_driver *const drivers[]={&nlc_net_8139cp,&nlc_net_natsemi,&nlc_net_epic100,&nlc_net_velocity,&nlc_net_b44,&nlc_net_skge,&nlc_net_sky2};
    if(!p)return 0;
    for(unsigned i=0;i<ARRAY_SIZE(drivers);i++)if(drivers[i]->match(p))return drivers[i];
    return 0;
}
void nlc_linux_napi_weight(struct net_device *d,struct napi_struct *n,
                          int (*poll)(struct napi_struct *,int),int weight)
{
    if(weight<=0 || weight>64) {nlc_linux_warn(true);return;}
    nlc_linux_napi_add(d,n,poll);n->core.weight=(unsigned)weight;
}
void nlc_linux_skb_reserve(struct sk_buff *s,unsigned bytes)
{
    if(!s || !s->slot || nlc_skb_reserve(s->slot,bytes)) {nlc_linux_warn(true);return;}
    s->data=s->slot->data;
}
struct sk_buff *nlc_linux_aligned_skb(struct net_device *d,unsigned bytes)
{
    if(bytes>NLC_DATA_BYTES-2)return 0;
    struct sk_buff *s=nlc_linux_alloc_skb(d,bytes+2);
    if(s)nlc_linux_skb_reserve(s,2);
    return s;
}
u32 nlc_linux_crc_le(int bytes,const u8 *data)
{
    u32 crc=~0u;
    for(int i=0;i<bytes;i++)for(unsigned b=0;b<8;b++) {
        unsigned carry=(crc^(data[i]>>b))&1;crc>>=1;
        if(carry)crc^=0xedb88320u;
    }
    return crc;
}
unsigned nlc_linux_mii_media(struct mii_if_info *m,unsigned log,unsigned init)
{
    (void)log;
    if(!m || !m->dev || !m->mdio_read)return 0;
    bool old=m->full_duplex,link=nlc_linux_mii_link(m);
    struct net_device *d=m->dev;
    if(!link) {netif_carrier_off(d);d->context->owner->speed=0;d->context->owner->duplex=0;return 0;}
    int control=m->mdio_read(d,m->phy_id,MII_BMCR);
    unsigned speed=control&BMCR_SPEED100 ? 100 : 10;
    if(control&BMCR_ANENABLE) {
        int adv=m->mdio_read(d,m->phy_id,MII_ADVERTISE);
        int peer=m->mdio_read(d,m->phy_id,MII_LPA);
        if(adv<0 || peer<0 || adv==0xffff || peer==0xffff) {nlc_linux_warn(true);return 0;}
        unsigned negotiated=mii_nway_result((unsigned)(adv&peer));
        speed=negotiated&(LPA_100FULL|LPA_100HALF|LPA_100BASE4) ? 100 : 10;
        m->full_duplex=!!(negotiated&(LPA_100FULL|LPA_10FULL));
    } else m->full_duplex=!!(control&BMCR_FULLDPLX);
    netif_carrier_on(d);d->context->owner->speed=speed;
    d->context->owner->duplex=m->full_duplex ? 2 : 1;
    return init || old!=m->full_duplex;
}
int nlc_linux_mii_ioctl(struct mii_if_info *m,struct mii_ioctl_data *data,int cmd,unsigned *changed)
{
    if(!m || !m->dev || !data || !m->mdio_read || !m->mdio_write)return -EINVAL;
    if(changed)*changed=0;
    if(cmd==SIOCGMIIPHY)data->phy_id=(u16)m->phy_id;
    if(cmd==SIOCGMIIPHY || cmd==SIOCGMIIREG) {
        int value=m->mdio_read(m->dev,data->phy_id&m->phy_id_mask,data->reg_num&m->reg_num_mask);
        if(value<0)return value;
        data->val_out=(u16)value;return 0;
    }
    /* Native interface configuration owns PHY writes. */
    return -EOPNOTSUPP;
}
int nlc_linux_mwi(struct pci_dev *p,bool enabled)
{
    if(!p || p->dev.context!=nlc_linux_active)return -EINVAL;
    u16 cmd,check;u8 line;
    if(pci_read_config_word(p,PCI_COMMAND,&cmd) ||
       pci_read_config_byte(p,PCI_CACHE_LINE_SIZE,&line))return -EIO;
    /* MWI is optional; a valid firmware cache-line size is necessary. */
    if(enabled && !line)return 0;
    u16 next=enabled ? cmd|0x10u : cmd&~0x10u;
    if(pci_write_config_word(p,PCI_COMMAND,next) ||
       pci_read_config_word(p,PCI_COMMAND,&check) || check!=next)return -EIO;
    return 0;
}

void *nlc_linux_skb_pull(struct sk_buff *s,unsigned bytes)
{
    if(!s || !s->slot || nlc_skb_pull(s->slot,bytes)) {nlc_linux_warn(true);return 0;}
    s->data=s->slot->data;s->len=s->slot->length;return s->data;
}

int nlc_linux_netdev_limit(unsigned count)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || !count || count>ARRAY_SIZE(c->netdevs) || c->netdev || c->registered)return -EINVAL;
    c->netdev_limit=count;return 0;
}
static void tasklet_run(struct nlc_callback *cb)
{struct tasklet_struct *t=container_of(cb,struct tasklet_struct,cb);t->function(t);}
void nlc_linux_tasklet_setup(struct tasklet_struct *t,void (*fn)(struct tasklet_struct *))
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || !t || !fn || nlc_callback_init(&c->core,&t->cb,tasklet_run)) {nlc_linux_warn(true);return;}
    t->function=fn;
}
void nlc_linux_tasklet_schedule(struct tasklet_struct *t)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || !t || t->cb.owner!=&c->core) {nlc_linux_warn(true);return;}
    if(t->cb.pending || c->core.stopping || c->core.fault)return;
    t->cb.disabled=false;
    if(nlc_callback_schedule(&t->cb,nlc_linux_now()))nlc_linux_warn(true);
}
void nlc_linux_tasklet_kill(struct tasklet_struct *t)
{
    struct nlc_linux *c=nlc_linux_active;
    if(!c || !t || t->cb.owner!=&c->core || nlc_callback_cancel(&t->cb))nlc_linux_warn(true);
}
