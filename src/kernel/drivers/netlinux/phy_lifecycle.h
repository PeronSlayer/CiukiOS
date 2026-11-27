/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_PHY_LIFECYCLE_H
#define CIUKI_NETLINUX_PHY_LIFECYCLE_H
struct mii_bus {
    const char *name;
    void *priv;
    struct device *parent;
    char id[32];
    int irq[32];
    u32 phy_mask;
    int (*read)(struct mii_bus *,int,int);
    int (*write)(struct mii_bus *,int,int,u16);
    struct phy_device phy;
};
struct mii_bus *nlc_linux_mdio_alloc(struct device *);
int nlc_linux_mdio_register(struct device *,struct mii_bus *);
struct phy_device *nlc_linux_mdio_phy(struct mii_bus *,int);
#define devm_mdiobus_alloc nlc_linux_mdio_alloc
#define devm_mdiobus_register nlc_linux_mdio_register
#define mdiobus_get_phy nlc_linux_mdio_phy
int nlc_phy_connect(struct net_device *,struct phy_device *,void (*)(struct net_device *),int);
void nlc_phy_disconnect(struct phy_device *);
int nlc_phy_reset(struct phy_device *);
int nlc_phy_suspend(struct phy_device *);
int nlc_phy_resume(struct phy_device *);
int nlc_phy_aneg(struct phy_device *);
int nlc_phy_init(struct phy_device *);
void nlc_phy_start(struct phy_device *);
void nlc_phy_stop(struct phy_device *);
void nlc_phy_link(struct phy_device *);
void nlc_phy_pause(struct phy_device *,bool,bool);
void nlc_phy_pause_get(struct phy_device *,bool *,bool *);
int nlc_phy_get_settings(struct net_device *,struct ethtool_link_ksettings *);
int nlc_phy_set_settings(struct net_device *,const struct ethtool_link_ksettings *);
int nlc_phy_nway(struct net_device *);
int nlc_phy_ioctl(struct net_device *,struct ifreq *,int);
void nlc_phy_max_speed(struct phy_device *,unsigned);
#define phy_connect_direct nlc_phy_connect
#define phy_disconnect nlc_phy_disconnect
#define genphy_soft_reset nlc_phy_reset
#define phy_suspend nlc_phy_suspend
#define phy_resume nlc_phy_resume
#define phy_start_aneg nlc_phy_aneg
#define phy_init_hw nlc_phy_init
#define phy_start nlc_phy_start
#define phy_stop nlc_phy_stop
#define phy_mac_interrupt nlc_phy_link
#define phy_set_asym_pause nlc_phy_pause
#define phy_get_pause nlc_phy_pause_get
#define phy_set_max_speed nlc_phy_max_speed
#define phy_support_asym_pause(p) nlc_phy_pause(p,true,true)
#define phy_support_eee(p) ((p)->eee_supported=false)
#define phy_attached_info(p) ((void)(p))
#define phy_print_status(p) ((void)(p))
#define phy_speed_up(p) (-EOPNOTSUPP)
#define phy_speed_down(p,s) (-EOPNOTSUPP)
#define phy_ethtool_get_link_ksettings nlc_phy_get_settings
#define phy_ethtool_set_link_ksettings nlc_phy_set_settings
#define phy_ethtool_nway_reset nlc_phy_nway
#define phy_do_ioctl_running nlc_phy_ioctl
#define phy_ethtool_get_eee(p,d) (-EOPNOTSUPP)
#define phy_ethtool_set_eee(p,d) (-EOPNOTSUPP)
#define phy_read_poll_timeout(p,r,v,cond,delay,timeout,...) ({ \
    int _e=-ETIME;unsigned _tries=(timeout)/(delay)+1; \
    do {(v)=phy_read(p,r);if((v)<0) {_e=(v);break;} \
        if(cond) {_e=0;break;}nlc_linux_delay(delay); \
    }while(--_tries);_e;})
#endif
