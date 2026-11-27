/* C22 lifecycle glue: Linux v6.12 phy_device.c and early realtek.c ops.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "internal.h"
static int bus_read(void *cookie,unsigned reg)
{struct mii_bus *b=cookie;return b->read(b,(int)b->phy.mdio.addr,(int)reg);}
static int bus_write(void *cookie,unsigned reg,u16 value)
{struct mii_bus *b=cookie;return b->write(b,(int)b->phy.mdio.addr,(int)reg,value);}
struct mii_bus *nlc_linux_mdio_alloc(struct device *d)
{return d && d->context==nlc_linux_active ? nlc_linux_alloc(sizeof(struct mii_bus),true) : 0;}
static const u32 dedicated_ids[]={0x00008201,0x001cc910,0x001cc912,0x001cc913,0x001cc800};
static const u32 legacy_phy;
static void *tbi_register(struct phy_device *p)
{
    struct netif *d=p->dev.context->owner;
    return (u8 *)(d->mmio ? (void *)d->mmio : (void *)(uintptr_t)d->base)+0x64;
}
static int tbi_read(struct phy_device *p,u32 *value)
{
    *value=nlc_linux_read(tbi_register(p),4);
    if(*value!=UINT32_MAX)return 0;
    p->error=-EIO;nlc_linux_warn(true);return -EIO;
}
int nlc_linux_mdio_register(struct device *d,struct mii_bus *b)
{
    if(!d || d->context!=nlc_linux_active || !b || b->parent!=d || !b->read || !b->write)return -EINVAL;
    struct phy_device *p=&b->phy;
    if(b->phy_mask) {
        unsigned address=0;while(address<32 && (b->phy_mask&BIT(address)))address++;
        if(address==32 || (b->phy_mask|BIT(address))!=UINT32_MAX)return -EOPNOTSUPP;
        p->mdio.addr=address;
    }
    p->dev=*d;p->cookie=b;p->read=bus_read;p->write=bus_write;
    if(d->context->legacy_tbi) {
        /* Historical RTL8169 fiber has no copper MDIO PHY. Represent its
         * real TBICSR operations explicitly, never invent MII registers. */
        p->tbi=true;p->drv=&legacy_phy;p->max_speed=SPEED_1000;
        p->autoneg=AUTONEG_ENABLE;p->speed=SPEED_UNKNOWN;p->duplex=DUPLEX_UNKNOWN;
        p->advertising[0]=ADVERTISED_Autoneg|ADVERTISED_1000baseT_Full;return 0;
    }
    int hi=nlc_phy_read(p,MII_PHYSID1),lo=nlc_phy_read(p,MII_PHYSID2);
    if(hi<0 || lo<0)return -EIO;
    p->phy_id=(u32)hi<<16|(u16)lo;
    if(!p->phy_id || p->phy_id==UINT32_MAX)return -ENODEV;
    for(unsigned i=0;i<ARRAY_SIZE(dedicated_ids);i++)if(p->phy_id==dedicated_ids[i])p->drv=&dedicated_ids[i];
    if(!p->drv && d->context->legacy_copper)p->drv=&legacy_phy;
    if(!p->drv)return -EUNATCH;
    if(p->phy_id==0x001cc800) {
        int ability=nlc_phy_read_paged(p,0xa61,0x13);
        if(ability<0)return ability;
        if(ability&0x2000)return -EUNATCH;
    }
    int status=nlc_phy_read(p,MII_BMSR);
    if(status<0 || status==0xffff || !(status&BMSR_ANEGCAPABLE))return -EIO;
    p->max_speed=SPEED_100;
    p->autoneg=AUTONEG_ENABLE;p->speed=SPEED_UNKNOWN;p->duplex=DUPLEX_UNKNOWN;
    p->advertising[0]=ADVERTISED_Autoneg;
    if(status&BMSR_10HALF)p->advertising[0]|=ADVERTISED_10baseT_Half;
    if(status&BMSR_10FULL)p->advertising[0]|=ADVERTISED_10baseT_Full;
    if(status&BMSR_100HALF)p->advertising[0]|=ADVERTISED_100baseT_Half;
    if(status&BMSR_100FULL)p->advertising[0]|=ADVERTISED_100baseT_Full;
    if((status&BMSR_ESTATEN) && p->phy_id!=0x00008201) {
        int extended=nlc_phy_read(p,MII_ESTATUS);if(extended<0)return extended;
        if(extended&ESTATUS_1000_TFULL) {
            p->advertising[0]|=ADVERTISED_1000baseT_Full;p->max_speed=SPEED_1000;
        }
        if(extended&ESTATUS_1000_THALF) {
            p->advertising[0]|=ADVERTISED_1000baseT_Half;p->max_speed=SPEED_1000;
        }
    }
    p->supported[0]=p->advertising[0];
    return 0;
}
struct phy_device *nlc_linux_mdio_phy(struct mii_bus *b,int address)
{return b && address>=0 && (unsigned)address==b->phy.mdio.addr && b->phy.drv ? &b->phy : 0;}
int nlc_phy_connect(struct net_device *d,struct phy_device *p,void (*adjust)(struct net_device *),int mode)
{
    if(!d || !p || !adjust || p->attached_dev || !p->drv || d->context!=p->dev.context ||
       (mode!=PHY_INTERFACE_MODE_MII && mode!=PHY_INTERFACE_MODE_GMII))return -EINVAL;
    p->attached_dev=d;p->adjust_link=adjust;d->phydev=p;return 0;
}
void nlc_phy_disconnect(struct phy_device *p)
{if(!p || p->started) {nlc_linux_warn(true);return;}if(p->attached_dev)p->attached_dev->phydev=0;p->attached_dev=0;p->adjust_link=0;}
int nlc_phy_reset(struct phy_device *p)
{
    if(p && p->tbi) {
        u32 value;int e=tbi_read(p,&value);if(e)return e;
        nlc_linux_write(value|0x80000000u,tbi_register(p),4);
        for(unsigned i=0;i<100;i++) {
            nlc_linux_sleep(1);e=tbi_read(p,&value);if(e)return e;
            if(!(value&0x80000000u))return 0;
        }
        p->error=-ETIME;nlc_linux_warn(true);return -ETIME;
    }
    u16 reset=BMCR_RESET|(p && p->autoneg==AUTONEG_ENABLE ? BMCR_ANRESTART : 0);
    int e=nlc_phy_modify(p,MII_BMCR,BMCR_ISOLATE,reset);if(e)return e;
    p->suspended=false;
    for(unsigned i=0;i<12;i++) {
        nlc_linux_sleep(50);
        int v=nlc_phy_read(p,MII_BMCR);if(v<0)return v;
        if(!(v&BMCR_RESET)) {nlc_linux_sleep(1);return 0;}
    }
    if(!p->error)p->error=-ETIME;nlc_linux_warn(true);return -ETIME;
}
int nlc_phy_suspend(struct phy_device *p)
{
    if(!p)return -EINVAL;
    if(p->tbi) {p->suspended=true;return 0;}
    /* rtl8211b_suspend's MMD_DATA write precedes generic BMCR powerdown. */
    int e=0;if(p->phy_id==0x001cc912)e=nlc_phy_write(p,MII_MMD_DATA,BIT(9));
    if(!e)e=nlc_phy_modify(p,MII_BMCR,0,BMCR_PDOWN);
    if(!e)p->suspended=true;return e;
}
int nlc_phy_resume(struct phy_device *p)
{
    if(!p)return -EINVAL;
    if(p->tbi) {p->suspended=false;return 0;}
    int e=0;if(p->phy_id==0x001cc912)e=nlc_phy_write(p,MII_MMD_DATA,0);
    if(!e)e=nlc_phy_modify(p,MII_BMCR,BMCR_PDOWN,0);
    if(p->phy_id==0x001cc800)nlc_linux_sleep(20);
    if(!e)p->suspended=false;return e;
}
int nlc_phy_init(struct phy_device *p)
{
    if(!p || !p->drv)return -ENODEV;
    int e=0;
    if(p->phy_id==0x001cc913)e=nlc_phy_modify(p,MII_CTRL1000,0,CTL1000_ENABLE_MASTER|CTL1000_AS_MASTER);
    return e;
}
int nlc_phy_aneg(struct phy_device *p)
{
    if(!p || !p->drv || p->autoneg!=AUTONEG_ENABLE)return -EOPNOTSUPP;
    if(p->tbi) {
        u32 value;int e=tbi_read(p,&value);if(e)return e;
        nlc_linux_write(value|0x30000000u,tbi_register(p),4);return 0;
    }
    unsigned long a=p->advertising[0];
    u16 adv=ADVERTISE_CSMA;
    if(a&ADVERTISED_10baseT_Half)adv|=ADVERTISE_10HALF;
    if(a&ADVERTISED_10baseT_Full)adv|=ADVERTISE_10FULL;
    if(a&ADVERTISED_100baseT_Half)adv|=ADVERTISE_100HALF;
    if(a&ADVERTISED_100baseT_Full)adv|=ADVERTISE_100FULL;
    if(a&ADVERTISED_Pause)adv|=ADVERTISE_PAUSE_CAP;
    if(a&ADVERTISED_Asym_Pause)adv|=ADVERTISE_PAUSE_ASYM;
    int e=nlc_phy_modify(p,MII_ADVERTISE,ADVERTISE_ALL|ADVERTISE_PAUSE_CAP|ADVERTISE_PAUSE_ASYM,adv);
    if(!e && p->max_speed>=SPEED_1000)e=nlc_phy_modify(p,MII_CTRL1000,ADVERTISE_1000HALF|ADVERTISE_1000FULL,
        a&ADVERTISED_1000baseT_Full ? ADVERTISE_1000FULL : 0);
    if(!e)e=nlc_phy_modify(p,MII_BMCR,BMCR_ISOLATE,BMCR_ANENABLE|BMCR_ANRESTART);
    /* rtl8211_config_aneg's default autoneg recipe. Forced mode is refused. */
    if(!e && p->phy_id==0x001cc910)e=nlc_phy_write(p,0x17,0x2108);
    if(!e && p->phy_id==0x001cc910)e=nlc_phy_write(p,0x0e,0);
    return e;
}
void nlc_phy_pause(struct phy_device *p,bool rx,bool tx)
{
    if(!p)return;
    p->advertising[0]&=~(ADVERTISED_Pause|ADVERTISED_Asym_Pause);
    if(rx)p->advertising[0]|=ADVERTISED_Pause|ADVERTISED_Asym_Pause;
    if(tx)p->advertising[0]^=ADVERTISED_Asym_Pause;
}
void nlc_phy_pause_get(struct phy_device *p,bool *tx,bool *rx)
{*tx=p && p->link && p->pause_tx;*rx=p && p->link && p->pause_rx;}
void nlc_phy_max_speed(struct phy_device *p,unsigned speed)
{
    if(!p)return;p->max_speed=speed;
    if(speed<SPEED_1000)p->advertising[0]&=~(ADVERTISED_1000baseT_Full|ADVERTISED_1000baseT_Half);
}
void nlc_phy_link(struct phy_device *p)
{
    if(!p || !p->started || !p->attached_dev)return;
    bool old=p->link;int oldspeed=p->speed,oldduplex=p->duplex;
    p->link=false;p->pause_rx=p->pause_tx=false;p->speed=SPEED_UNKNOWN;p->duplex=DUPLEX_UNKNOWN;
    if(p->tbi) {
        u32 value;if(!tbi_read(p,&value) && !(value&0x80000000u) && (value&0x02000000)) {
            p->link=true;p->speed=SPEED_1000;p->duplex=DUPLEX_FULL;
        }
        goto done;
    }
    int first=nlc_phy_read(p,MII_BMSR),status=nlc_phy_read(p,MII_BMSR),control=nlc_phy_read(p,MII_BMCR);
    if(first<0 || status<0 || control<0)goto done;
    if(status==0xffff || control==0xffff) {p->error=-EIO;nlc_linux_warn(true);goto done;}
    if(!(status&BMSR_LSTATUS) || (control&(BMCR_RESET|BMCR_ANRESTART|BMCR_PDOWN)))goto done;
    if((control&BMCR_ANENABLE) && !(status&BMSR_ANEGCOMPLETE))goto done;
    if(!(control&BMCR_ANENABLE)) {
        p->speed=control&BMCR_SPEED1000 ? SPEED_1000 : control&BMCR_SPEED100 ? SPEED_100 : SPEED_10;
        p->duplex=control&BMCR_FULLDPLX ? DUPLEX_FULL : DUPLEX_HALF;p->link=true;goto done;
    }
    int local=nlc_phy_read(p,MII_ADVERTISE),peer=nlc_phy_read(p,MII_LPA);
    if(local<0 || peer<0)goto done;
    unsigned common=(unsigned)(local&peer);p->speed=SPEED_10;p->duplex=DUPLEX_HALF;
    if(common&ADVERTISE_10FULL)p->duplex=DUPLEX_FULL;
    if(common&ADVERTISE_100HALF) {p->speed=SPEED_100;p->duplex=DUPLEX_HALF;}
    if(common&ADVERTISE_100FULL) {p->speed=SPEED_100;p->duplex=DUPLEX_FULL;}
    if(p->max_speed>=SPEED_1000) {
        int g=nlc_phy_read(p,MII_CTRL1000),s=nlc_phy_read(p,MII_STAT1000);
        if(g<0 || s<0)goto done;
        if(s&LPA_1000MSFAIL)goto done;
        unsigned matched=(unsigned)(g&(s>>2));
        if(matched&ADVERTISE_1000HALF) {p->speed=SPEED_1000;p->duplex=DUPLEX_HALF;}
        if(matched&ADVERTISE_1000FULL) {p->speed=SPEED_1000;p->duplex=DUPLEX_FULL;}
    }
    if(!(common&(ADVERTISE_10HALF|ADVERTISE_10FULL|ADVERTISE_100HALF|ADVERTISE_100FULL)) && p->speed!=SPEED_1000) {
        p->speed=SPEED_UNKNOWN;p->duplex=DUPLEX_UNKNOWN;goto done;
    }
    p->link=true;
    if(p->phy_id==0x001cc800) {
        int actual=nlc_phy_read_paged(p,0xa43,0x12);
        if(actual<0)goto done;
        switch(actual&0x0630) {
        case 0: p->speed=SPEED_10;break;
        case 0x10: p->speed=SPEED_100;break;
        case 0x20: p->speed=SPEED_1000;break;
        default: p->error=-EOPNOTSUPP;nlc_linux_warn(true);break;
        }
    }
    if(p->duplex==DUPLEX_FULL) {
        if(local&peer&ADVERTISE_PAUSE_CAP)p->pause_rx=p->pause_tx=true;
        else if(local&peer&ADVERTISE_PAUSE_ASYM) {
            p->pause_rx=(local&ADVERTISE_PAUSE_CAP)!=0;p->pause_tx=(peer&ADVERTISE_PAUSE_CAP)!=0;
        }
    }
done:
    if(p->error)p->link=false;
    p->attached_dev->carrier=p->link;
    if(old!=p->link || oldspeed!=p->speed || oldduplex!=p->duplex)p->adjust_link(p->attached_dev);
}
void nlc_phy_start(struct phy_device *p)
{if(!p || !p->attached_dev) {nlc_linux_warn(true);return;}p->started=true;if(nlc_phy_aneg(p))nlc_linux_warn(true);nlc_phy_link(p);}
void nlc_phy_stop(struct phy_device *p)
{if(p)p->started=false;}
int nlc_phy_get_settings(struct net_device *n,struct ethtool_link_ksettings *k)
{
    if(!n || !n->phydev || !k)return -EINVAL;
    struct phy_device *p=n->phydev;memset(k,0,sizeof(*k));k->base.speed=(u32)p->speed;
    k->base.duplex=(u8)p->duplex;k->base.autoneg=(u8)p->autoneg;k->link_modes.advertising=p->advertising[0];return 0;
}
int nlc_phy_set_settings(struct net_device *n,const struct ethtool_link_ksettings *k)
{(void)n;(void)k;return -EOPNOTSUPP;}
int nlc_phy_nway(struct net_device *n)
{return n && n->phydev ? nlc_phy_aneg(n->phydev) : -ENODEV;}
int nlc_phy_ioctl(struct net_device *n,struct ifreq *r,int command)
{(void)n;(void)r;(void)command;return -EOPNOTSUPP;}
