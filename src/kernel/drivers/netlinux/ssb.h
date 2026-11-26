/* BCM4401 PCI-hosted SSB vocabulary, private to netlinux.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_SSB_H
#define CIUKI_NETLINUX_SSB_H
#include "internal.h"
typedef unsigned gfp_t;
#define NETIF_MSG_TIMER 0x10
#define NETIF_MSG_IFDOWN 0x20
#define NETIF_MSG_IFUP 0x40
#define netif_msg_init(value,def) ((value)<0 || (value)>=32 ? (def) : (1u<<(value))-1)
#define min_t(t,a,b) ((t)(a)<(t)(b) ? (t)(a) : (t)(b))
#define device_set_wakeup_capable(d,v) ((d)->wakeup_capable=(v))
void *nlc_linux_skb_pull(struct sk_buff *,unsigned);
#define skb_pull nlc_linux_skb_pull
#define SSB_BUSTYPE_SSB 0
#define SSB_BUSTYPE_PCI 1
#define SSB_BUSTYPE_PCMCIA 2
#define SSB_BUSTYPE_SDIO 3
#define SSB_VENDOR_BROADCOM 0x4243
#define SSB_DEV_ETHERNET 0x806
#define SSB_ANY_REV 0xff
#define SSB_DEVICE(v,c,r) {.vendor=v,.coreid=c,.revision=r}
struct ssb_device_id {u16 vendor,coreid;u8 revision;};
struct ssb_bus;
struct ssb_device {
    struct ssb_device_id id;
    struct ssb_bus *bus;
    struct device *dev,*dma_dev;
    unsigned core_index,irq;
    void *data;
};
struct ssb_pcicore {struct ssb_device *dev;bool setup_done;};
struct ssb_sprom {u8 et0mac[6],et1mac[6],et0phyaddr,et1phyaddr;u16 boardflags_lo;};
struct ssb_bus {
    struct pci_dev *host_pci;
    unsigned bustype,mapped;
    u32 original_window;
    struct ssb_pcicore pcicore;
    struct ssb_sprom sprom;
    struct ssb_device cores[3],*ethernet;
    struct mii_bus *mii;
};
typedef unsigned pm_message_t;
struct ssb_driver {
    const char *name;const struct ssb_device_id *id_table;
    int (*probe)(struct ssb_device *,const struct ssb_device_id *);
    void (*remove)(struct ssb_device *);
    int (*suspend)(struct ssb_device *,pm_message_t);
    int (*resume)(struct ssb_device *);
};
struct ssb_bus *nlc_ssb_probe(struct pci_dev *);
int nlc_ssb_restore(struct ssb_bus *);
u32 nlc_ssb_read(const struct ssb_device *,unsigned);
void nlc_ssb_write(struct ssb_device *,unsigned,u32);
bool nlc_ssb_enabled(struct ssb_device *);
void nlc_ssb_enable(struct ssb_device *,u32);
void nlc_ssb_disable(struct ssb_device *,u32);
int nlc_ssb_irq(struct ssb_pcicore *,struct ssb_device *);
int nlc_ssb_powerup(struct ssb_bus *,bool);
#define ssb_read32 nlc_ssb_read
#define ssb_write32 nlc_ssb_write
#define ssb_device_is_enabled nlc_ssb_enabled
#define ssb_device_enable nlc_ssb_enable
#define ssb_device_disable nlc_ssb_disable
#define ssb_pcicore_dev_irqvecs_enable nlc_ssb_irq
#define ssb_bus_powerup nlc_ssb_powerup
/* No chipcommon core exists on this three-core PCI chip. Linux likewise
 * leaves its oscillator running on bus_may_powerdown without chipcommon. */
static inline int ssb_bus_may_powerdown(struct ssb_bus *b) {(void)b;return 0;}
static inline u32 ssb_dma_translation(struct ssb_device *d) {(void)d;return 0x40000000;}
static inline u32 ssb_clockspeed(struct ssb_bus *b) {(void)b;return 0;}
#define ssb_get_drvdata(d) ((d)->data)
#define ssb_set_drvdata(d,p) ((d)->data=(p))
static inline int ssb_pcihost_set_power_state(struct ssb_device *d,unsigned s)
{(void)d;(void)s;return -EOPNOTSUPP;}
static inline int ssb_driver_register(struct ssb_driver *d) {(void)d;return -EOPNOTSUPP;}
static inline void ssb_driver_unregister(struct ssb_driver *d) {(void)d;}
#define dma_get_cache_alignment() 64
/* The donor's enum tag is used only for direction parameters. */
enum dma_data_direction {NLC_DMA_UNUSED=3};
#define alloc_skb(n,f) nlc_linux_alloc_skb(nlc_linux_active->netdev,n)
#define dev_consume_skb_any nlc_linux_free_skb
#define skb_copy_from_linear_data_offset(s,o,p,n) memcpy(p,(s)->data+(o),n)
#define net_ratelimit() true
#define __ETHTOOL_DECLARE_LINK_MODE_MASK(n) unsigned long n[1]
#define ETHTOOL_LINK_MODE_100baseT_Half_BIT 2
#define ETHTOOL_LINK_MODE_100baseT_Full_BIT 3
#define ETHTOOL_LINK_MODE_Autoneg_BIT 6
#define ETHTOOL_LINK_MODE_MII_BIT 9
#define linkmode_set_bit(b,p) (*(p)|=BIT(b))
#define linkmode_and(d,a,b) (*(d)=*(a)&*(b))
#define linkmode_copy(d,s) (*(d)=*(s))
#define MII_BUS_ID_SIZE 32
#define PHY_ID_FMT "%s:%02x"
struct mii_bus *nlc_ssb_mdio_alloc(void);
int nlc_ssb_mdio_register(struct mii_bus *);
void nlc_ssb_mdio_unregister(struct mii_bus *);
struct phy_device *nlc_ssb_phy_connect(struct net_device *,const char *,void (*)(struct net_device *),int);
#define mdiobus_alloc nlc_ssb_mdio_alloc
#define mdiobus_register nlc_ssb_mdio_register
#define mdiobus_unregister nlc_ssb_mdio_unregister
#define mdiobus_free nlc_linux_free
#define mdiobus_is_registered_device(b,a) ((b)->phy.drv && (b)->phy.mdio.addr==(a))
#define phy_connect nlc_ssb_phy_connect
#define phy_ethtool_ksettings_get(p,c) nlc_phy_get_settings((p)->attached_dev,c)
#define phy_ethtool_ksettings_set(p,c) nlc_phy_set_settings((p)->attached_dev,c)
#define phy_mii_ioctl(p,r,c) nlc_phy_ioctl((p)->attached_dev,r,c)
#endif
