/* Private Linux v6.12 netdevice vocabulary. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_LINUX_H
#define CIUKI_NETLINUX_LINUX_H
#include "core.h"
#include <ciuki/net.h>
#include <ciuki/cpu.h>
#ifndef NLC_MMIO_NARROW_READ
#define NLC_MMIO_NARROW_READ(base,off,width) ((width)==1 ? \
    *(const volatile uint8_t *)((const volatile uint8_t *)(base)+(off)) : \
    *(const volatile uint16_t *)((const volatile uint8_t *)(base)+(off)))
#define NLC_MMIO_NARROW_WRITE(base,off,value,width) do { \
    volatile uint8_t *_p=(volatile uint8_t *)(base)+(off); \
    if((width)==1)*_p=(uint8_t)(value);else *(volatile uint16_t *)_p=(uint16_t)(value); \
} while(0)
#endif

#define __iomem
#define __user
#define __init
#define __exit
#define __packed __attribute__((packed))
#define __maybe_unused __attribute__((unused))
#define __always_unused __attribute__((unused))
#define __aligned(n) __attribute__((aligned(n)))
#define likely(x) (!!(x))
#define unlikely(x) (!!(x))
#define IS_ENABLED(x) 0
#define WRITE_ONCE(p,v) (*(volatile __typeof__(p) *)&(p)=(v))
#define READ_ONCE(p) (*(volatile __typeof__(p) *)&(p))
#define fallthrough __attribute__((fallthrough))
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define sizeof_field(t,m) sizeof(((t *)0)->m)
#define BIT(n) (1UL<<(n))
#define GENMASK(h,l) ((~0UL<<(l))&(~0UL>>(sizeof(unsigned long)*8-1-(h))))
#define GFP_KERNEL 0
#define GFP_ATOMIC 1
#define GFP_DMA 2
#define HZ 1000
#define KERN_INFO ""
#define KERN_ERR ""
#define KERN_WARNING ""
#define KERN_DEBUG ""
#define ENODEV 19
#define EIO 5
#define EBUSY 16
#define EOPNOTSUPP 95
#define ENOENT 2
#define EADDRNOTAVAIL 99
#define EAGAIN 11
#define ETIME 62
#define ENXIO 6
#define EPERM 1
#define ETH_ALEN 6
#define ETH_HLEN 14
#define ETH_ZLEN 60
#define ETH_DATA_LEN 1500
#define ETH_FCS_LEN 4
#define VLAN_HLEN 4
#define IFF_PROMISC 0x100
#define IFF_ALLMULTI 0x200
#define IFF_UP 1
#define NETIF_F_HW_VLAN_CTAG_TX (1ull<<8)
#define NETIF_F_HW_VLAN_CTAG_RX (1ull<<9)
#define NETIF_F_HIGHDMA (1ull<<10)
#define NETIF_MSG_DRV 1
#define NETIF_MSG_LINK 4
#define NETIF_MSG_RX_ERR 8
#define NETIF_MSG_TX_ERR 16
#define NETDEV_TX_OK 0
#define NETDEV_TX_BUSY 1
#define IRQ_NONE 0
#define IRQ_HANDLED 1
#define IRQ_RETVAL(x) (!!(x))
#define IRQF_SHARED 1
#define PCI_ANY_ID 0xffffffffu
#define PCI_VENDOR_ID_SI 0x1039
#define PCI_DEVICE_ID_SI_900 0x0900
#define PCI_DEVICE_ID_SI_7016 0x7016
#define PCI_DEVICE_ID_SI_630 0x0630
#define PCI_DEVICE_ID_SI_503 0x0008
#define PCI_REVISION_ID 8
#define DMA_BIT_MASK(n) (UINT64_MAX>>(64-(n)))
#define IORESOURCE_MEM 0x200
#define IORESOURCE_IO 0x100
#define SIOCGMIIPHY 0x8947
#define SIOCGMIIREG 0x8948
#define SIOCSMIIREG 0x8949
#define SPEED_10 10
#define SPEED_100 100
#define SPEED_1000 1000
#define DUPLEX_HALF 0
#define DUPLEX_FULL 1
#define AUTONEG_ENABLE 1
#define WAKE_MAGIC 0x20
#define WAKE_PHY 1
#define WAKE_UCAST 2
#define WAKE_MCAST 4
#define WAKE_BCAST 8
#define WAKE_ARP 0x10
#define WAKE_MAGICSECURE 0x40
#define IF_PORT_UNKNOWN 0
#define IF_PORT_10BASE2 1
#define IF_PORT_10BASET 2
#define IF_PORT_AUI 3
#define IF_PORT_100BASET 4
#define IF_PORT_100BASETX 5
#define IF_PORT_100BASEFX 6
#define IFF_LOOPBACK 8

#define MODULE_AUTHOR(...)
#define MODULE_DESCRIPTION(...)
#define MODULE_LICENSE(...)
#define MODULE_PARM_DESC(...)
#define MODULE_DEVICE_TABLE(...)
#define MODULE_FIRMWARE(...)
#define module_param(...)
#define module_param_array(...)
#define module_init(...)
#define module_exit(...)
#define module_pci_driver(...)
#define dev_dbg(...) ((void)0)
#define dev_info(...) ((void)0)
#define dev_warn(...) ((void)0)
#define dev_err(...) ((void)0)
#define netdev_dbg(...) ((void)0)
#define netdev_info(...) ((void)0)
#define netdev_warn(...) ((void)0)
#define netdev_err(...) ((void)0)
#define printk(...) ((void)0)
#define netif_msg_probe(p) ((p)->msg_enable&1)
#define netif_msg_link(p) ((p)->msg_enable&4)
#define netif_msg_hw(p) ((p)->msg_enable&2)
#define netif_msg_intr(p) ((p)->msg_enable&0x200)
#define netif_msg_rx_err(p) ((p)->msg_enable&8)
#define netif_msg_tx_err(p) ((p)->msg_enable&16)
#define netif_msg_rx_status(p) ((p)->msg_enable&0x800)
#define netif_msg_tx_queued(p) ((p)->msg_enable&0x80)
#define netif_msg_wol(p) ((p)->msg_enable&0x4000)

typedef uint8_t u8,u_char,__u8;
typedef uint16_t u16,__le16,__be16,__u16;
typedef uint32_t u32,__le32,__be32,__u32;
typedef uint64_t u64,__le64,__u64;
typedef int32_t s32;
typedef int irqreturn_t,netdev_tx_t;
typedef uint64_t netdev_features_t;
typedef uint32_t dma_addr_t;
typedef struct { unsigned unused; } spinlock_t;
#define spin_lock_init(p) ((p)->unused=0)
/* Native original callbacks share the device mutex and never execute in a
 * top half. Their inherited spinlocks need no long host-IRQ exclusion.
 * Explicit PCI/IRQ-publication transactions still use irq_save directly. */
unsigned long nlc_linux_spin_save(spinlock_t *);
void nlc_linux_spin_restore(spinlock_t *,unsigned long);
#define spin_lock_irqsave(p,f) do {(f)=nlc_linux_spin_save(p);} while(0)
#define spin_unlock_irqrestore(p,f) nlc_linux_spin_restore(p,f)
void nlc_linux_lock(spinlock_t *);
void nlc_linux_unlock(spinlock_t *);
#define spin_lock_irq nlc_linux_lock
#define spin_unlock_irq nlc_linux_unlock
#define spin_lock nlc_linux_lock
#define spin_unlock nlc_linux_unlock
#define cpu_to_le32(x) ((u32)(x))
#define le32_to_cpu(x) ((u32)(x))
#define cpu_to_le16(x) ((u16)(x))
#define le16_to_cpu(x) ((u16)(x))

struct nlc_linux;
struct device { struct nlc_linux *context;unsigned pm_refs;void *of_node;bool wakeup_capable; };
struct pci_bus {unsigned number;};
struct pci_dev {
    struct device dev;
    struct pci_func location;
    u16 vendor,device,subsystem_vendor,subsystem_device;
    u8 revision;
    unsigned irq;
    u8 devfn;bool pcie,multifunction;unsigned cfg_size,pcie_cap,d3hot_delay;struct pci_bus *bus;
    void *driver_data;
};
struct pci_device_id {u32 vendor,device,subvendor,subdevice,class,class_mask;unsigned long driver_data;};
struct dev_pm_ops {int (*suspend)(struct device *);int (*resume)(struct device *);
    int (*runtime_suspend)(struct device *);int (*runtime_resume)(struct device *);int (*runtime_idle)(struct device *);};
struct pci_driver {
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *,const struct pci_device_id *);
    void (*remove)(struct pci_dev *);
    void (*shutdown)(struct pci_dev *);
    struct {const struct dev_pm_ops *pm;} driver;
};
#define SIMPLE_DEV_PM_OPS(n,s,r) const struct dev_pm_ops n={.suspend=s,.resume=r}
typedef struct {void *data;unsigned size;} skb_frag_t;
struct skb_shared_info {unsigned nr_frags,gso_size,gso_type;skb_frag_t frags[1];};
struct net_device;
struct sk_buff {
    struct nlc_skb *slot;
    struct net_device *dev;
    u8 *head,*data;
    unsigned len;
    u16 protocol;
    unsigned ip_summed,tail,pkt_type;
    unsigned csum_start,csum_offset,csum;
    unsigned data_len,truesize,hash;
    bool vlan_present;
    u16 vlan_tci,vlan_proto;
    struct skb_shared_info shinfo;
};
struct net_device_stats {
    unsigned long rx_packets,tx_packets,rx_bytes,tx_bytes,rx_errors,tx_errors;
    unsigned long rx_dropped,tx_dropped,multicast,collisions;
    unsigned long rx_length_errors,rx_over_errors,rx_crc_errors,rx_frame_errors,rx_fifo_errors,rx_missed_errors;
    unsigned long tx_aborted_errors,tx_carrier_errors,tx_fifo_errors,tx_heartbeat_errors,tx_window_errors;
};
struct rtnl_link_stats64 {
    u64 rx_packets,tx_packets,rx_bytes,tx_bytes,rx_errors,tx_errors;
    u64 rx_dropped,tx_dropped,multicast,collisions;
    u64 rx_length_errors,rx_over_errors,rx_crc_errors,rx_frame_errors,rx_fifo_errors,rx_missed_errors;
    u64 tx_aborted_errors,tx_carrier_errors,tx_fifo_errors,tx_heartbeat_errors,tx_window_errors;
};
struct ifmap {unsigned long mem_start,mem_end;u16 base_addr;u8 irq,dma,port;};
#include "../../../../third_party/linux-net-6.12/include/uapi/linux/mii.h"
struct ifreq {struct mii_ioctl_data mii;};
#define if_mii(rq) (&(rq)->mii)
struct netdev_hw_addr {u8 addr[ETH_ALEN] __aligned(4);};
struct ethtool_link_ksettings {
    struct {u32 speed;u8 duplex,autoneg,port,phy_address,eth_tp_mdix,eth_tp_mdix_ctrl;} base;
    struct {unsigned long supported,advertising,lp_advertising;} link_modes;
};
struct ethtool_drvinfo {char driver[32],version[32],fw_version[32],bus_info[32];};
struct ethtool_wolinfo {u32 supported,wolopts;u8 sopass[6];};
struct ethtool_eeprom {u32 cmd,magic,offset,len;};
struct ethtool_coalesce;
struct kernel_ethtool_coalesce;
struct ethtool_keee;
struct ethtool_regs;
struct ethtool_ringparam;
struct kernel_ethtool_ringparam;
struct netlink_ext_ack;
struct ethtool_pauseparam;
struct ethtool_stats;
struct ethtool_test;
struct kernel_ethtool_ts_info;
enum ethtool_phys_id_state {ETHTOOL_ID_INACTIVE,ETHTOOL_ID_ACTIVE,ETHTOOL_ID_ON,ETHTOOL_ID_OFF};
struct ethtool_ops {
    int (*set_phys_id)(struct net_device *,enum ethtool_phys_id_state);
    int (*begin)(struct net_device *);
    void (*complete)(struct net_device *);
    unsigned supported_coalesce_params;
    int (*get_coalesce)(struct net_device *,struct ethtool_coalesce *,struct kernel_ethtool_coalesce *,struct netlink_ext_ack *);
    int (*set_coalesce)(struct net_device *,struct ethtool_coalesce *,struct kernel_ethtool_coalesce *,struct netlink_ext_ack *);
    int (*get_eee)(struct net_device *,struct ethtool_keee *);
    int (*set_eee)(struct net_device *,struct ethtool_keee *);
    int (*get_regs_len)(struct net_device *);
    void (*get_regs)(struct net_device *,struct ethtool_regs *,void *);
    void (*get_ringparam)(struct net_device *,struct ethtool_ringparam *,struct kernel_ethtool_ringparam *,struct netlink_ext_ack *);
    int (*set_ringparam)(struct net_device *,struct ethtool_ringparam *,struct kernel_ethtool_ringparam *,struct netlink_ext_ack *);
    void (*get_pauseparam)(struct net_device *,struct ethtool_pauseparam *);
    int (*set_pauseparam)(struct net_device *,struct ethtool_pauseparam *);
    void (*get_strings)(struct net_device *,u32,u8 *);
    void (*get_ethtool_stats)(struct net_device *,struct ethtool_stats *,u64 *);
    int (*get_sset_count)(struct net_device *,int);
    void (*self_test)(struct net_device *,struct ethtool_test *,u64 *);
    int (*get_ts_info)(struct net_device *,struct kernel_ethtool_ts_info *);
    void (*get_drvinfo)(struct net_device *,struct ethtool_drvinfo *);
    u32 (*get_msglevel)(struct net_device *);
    void (*set_msglevel)(struct net_device *,u32);
    u32 (*get_link)(struct net_device *);
    int (*nway_reset)(struct net_device *);
    void (*get_wol)(struct net_device *,struct ethtool_wolinfo *);
    int (*set_wol)(struct net_device *,struct ethtool_wolinfo *);
    int (*get_link_ksettings)(struct net_device *,struct ethtool_link_ksettings *);
    int (*set_link_ksettings)(struct net_device *,const struct ethtool_link_ksettings *);
    int (*get_eeprom_len)(struct net_device *);
    int (*get_eeprom)(struct net_device *,struct ethtool_eeprom *,u8 *);
    int (*set_eeprom)(struct net_device *,struct ethtool_eeprom *,u8 *);
};
struct net_device_ops {
    netdev_features_t (*ndo_features_check)(struct sk_buff *,struct net_device *,netdev_features_t);
    int (*ndo_open)(struct net_device *);
    int (*ndo_stop)(struct net_device *);
    netdev_tx_t (*ndo_start_xmit)(struct sk_buff *,struct net_device *);
    int (*ndo_set_config)(struct net_device *,struct ifmap *);
    void (*ndo_set_rx_mode)(struct net_device *);
    int (*ndo_validate_addr)(struct net_device *);
    int (*ndo_set_mac_address)(struct net_device *,void *);
    int (*ndo_eth_ioctl)(struct net_device *,struct ifreq *,int);
    void (*ndo_tx_timeout)(struct net_device *,unsigned);
    void (*ndo_get_stats64)(struct net_device *,struct rtnl_link_stats64 *);
    struct net_device_stats *(*ndo_get_stats)(struct net_device *);
    int (*ndo_change_mtu)(struct net_device *,int);
    netdev_features_t (*ndo_fix_features)(struct net_device *,netdev_features_t);
    int (*ndo_set_features)(struct net_device *,netdev_features_t);
    int (*ndo_vlan_rx_add_vid)(struct net_device *,__be16,u16);
    int (*ndo_vlan_rx_kill_vid)(struct net_device *,__be16,u16);
};
struct net_device {
    struct device dev;
    unsigned long mem_start,mem_end,base_addr;
    struct device *parent;
    struct nlc_linux *context;
    char name[16];
    u8 dev_addr[6],perm_addr[6];
    unsigned flags,mtu,min_mtu,max_mtu,watchdog_timeo,if_port,irq,dma;
    netdev_features_t features,hw_features,vlan_features;
    const struct net_device_ops *netdev_ops;
    const struct ethtool_ops *ethtool_ops;
    struct net_device_stats stats;
    struct netdev_hw_addr multicast[32];
    unsigned multicast_count;
    spinlock_t tx_lock,addr_lock;
    unsigned queue_bytes,queue_packets;
    unsigned addr_assign_type,priv_flags,pcpu_stat_type,tso_max_size,tso_max_segs;
    bool irq_coalesce;
    struct {bool wol_enabled;} ethtool_storage,*ethtool;
    struct net_device_stats *tstats;
    struct phy_device *phydev;
    bool carrier,queue_stopped,running,registered,detached;
    void *private;
};
struct mii_if_info {
    struct net_device *dev;
    int phy_id,phy_id_mask,reg_num_mask;
    unsigned advertising;
    bool full_duplex,force_media,supports_gmii;
    int (*mdio_read)(struct net_device *,int,int);
    void (*mdio_write)(struct net_device *,int,int,int);
};
struct timer_list {struct nlc_callback cb;void (*function)(struct timer_list *);unsigned long expires;bool shutdown;};
#define from_timer(v,t,m) container_of(t,__typeof__(*v),m)
#define netdev_priv(d) ((d)->private)
#define SET_NETDEV_DEV(d,p) ((d)->parent=(p))
#define netdev_mc_count(d) ((d)->multicast_count)
#define netdev_for_each_mc_addr(a,d) for((a)=(d)->multicast;(a)<(d)->multicast+(d)->multicast_count;(a)++)
#define netif_carrier_on(d) ((d)->carrier=true)
#define netif_carrier_off(d) ((d)->carrier=false)
#define netif_carrier_ok(d) ((d)->carrier)
#define netif_start_queue(d) ((d)->queue_stopped=false)
#define netif_stop_queue(d) ((d)->queue_stopped=true)
#define netif_wake_queue(d) ((d)->queue_stopped=false)
#define netif_queue_stopped(d) ((d)->queue_stopped)
#define netif_running(d) ((d)->running)
#define netif_device_attach(d) ((d)->detached=false)
#define netif_device_detach(d) ((d)->detached=true)
#define netif_trans_update(d) nlc_linux_tx_update(d)
#define time_after_eq(a,b) ((s32)((u32)(a)-(u32)(b))>=0)
#define time_before(a,b) ((s32)((u32)(a)-(u32)(b))<0)
#define jiffies ((u32)nlc_linux_now())
#define WARN_ON(x) nlc_linux_warn(!!(x))

/* Function names are remapped, so no Linux ABI symbol can collide with the
 * sound adapters or other imported libraries. */
void *nlc_linux_alloc(size_t,bool);
void nlc_linux_free(void *);
#undef kmalloc
#undef kzalloc
#define kmalloc(n,f) nlc_linux_alloc(n,false)
#define kzalloc(n,f) nlc_linux_alloc(n,true)
#define kfree nlc_linux_free
struct net_device *nlc_linux_alloc_netdev(size_t);
void nlc_linux_free_netdev(struct net_device *);
int nlc_linux_register_netdev(struct net_device *);
void nlc_linux_unregister_netdev(struct net_device *);
#define alloc_etherdev nlc_linux_alloc_netdev
#define free_netdev nlc_linux_free_netdev
#define register_netdev nlc_linux_register_netdev
#define unregister_netdev nlc_linux_unregister_netdev
struct sk_buff *nlc_linux_alloc_skb(struct net_device *,unsigned);
void *nlc_linux_skb_put(struct sk_buff *,unsigned);
void nlc_linux_free_skb(struct sk_buff *);
int nlc_linux_rx(struct sk_buff *);
u16 nlc_linux_eth_type(struct sk_buff *,struct net_device *);
#define netdev_alloc_skb nlc_linux_alloc_skb
#define skb_put nlc_linux_skb_put
#define dev_kfree_skb nlc_linux_free_skb
#define dev_kfree_skb_any nlc_linux_free_skb
#define dev_kfree_skb_irq nlc_linux_free_skb
#define dev_consume_skb_irq nlc_linux_free_skb
#define netif_rx nlc_linux_rx
#define eth_type_trans nlc_linux_eth_type
bool nlc_linux_valid_mac(const u8 *);
void nlc_linux_random_mac(struct net_device *);
int nlc_linux_eth_validate(struct net_device *);
int nlc_linux_eth_mac(struct net_device *,void *);
#define is_valid_ether_addr nlc_linux_valid_mac
#define eth_hw_addr_set(d,a) memcpy((d)->dev_addr,(a),ETH_ALEN)
#define eth_hw_addr_random nlc_linux_random_mac
#define eth_validate_addr nlc_linux_eth_validate
#define eth_mac_addr nlc_linux_eth_mac
size_t nlc_linux_strscpy(char *,const char *,size_t);
u32 nlc_linux_crc(int,const u8 *);
#define strscpy nlc_linux_strscpy
#define ether_crc nlc_linux_crc
#define skb_tailroom(s) ((s)->slot->capacity-(unsigned)((s)->data-(s)->head)-(s)->len)
#define kfree_skb nlc_linux_free_skb
#define wmb() nlc_dma_barrier()
#define rmb() nlc_dma_barrier()
#define dma_wmb() nlc_dma_barrier()
#define dma_rmb() nlc_dma_barrier()
struct napi_struct {
    struct nlc_napi core;
    struct net_device *dev;
    int (*poll)(struct napi_struct *,int);
};
void nlc_linux_napi_enable(struct napi_struct *);
void nlc_linux_napi_disable(struct napi_struct *);
void nlc_linux_napi_add(struct net_device *,struct napi_struct *,int (*)(struct napi_struct *,int));
void nlc_linux_napi_del(struct napi_struct *);
bool nlc_linux_napi_schedule(struct napi_struct *);
#define netif_napi_add nlc_linux_napi_add
#define netif_napi_del nlc_linux_napi_del
#define napi_schedule nlc_linux_napi_schedule
#define napi_schedule_prep nlc_linux_napi_schedule
#define __napi_schedule(n) ((void)(n))
#define napi_complete_done(n,w) nlc_napi_complete(&(n)->core,w)
#define napi_complete(n) nlc_napi_complete(&(n)->core,0)
#define napi_gro_receive(n,s) nlc_linux_rx(s)
#define napi_enable nlc_linux_napi_enable
#define napi_disable nlc_linux_napi_disable
#define readl(p) ioread32(p)
#define readw(p) ioread16(p)
#define readb(p) ioread8(p)
#define writel(v,p) iowrite32(v,p)
#define writew(v,p) iowrite16(v,p)
#define writeb(v,p) iowrite8(v,p)
#define usleep_range(lo,hi) nlc_linux_delay(lo)
void nlc_linux_tx_update(struct net_device *);
unsigned long nlc_linux_now(void);
bool nlc_linux_warn(bool);
void nlc_linux_timer_setup(struct timer_list *,void (*)(struct timer_list *),unsigned);
void nlc_linux_timer_add(struct timer_list *);
int nlc_linux_timer_del(struct timer_list *);
void nlc_linux_timer_shutdown(struct timer_list *);
#define timer_setup nlc_linux_timer_setup
#define add_timer nlc_linux_timer_add
#define del_timer nlc_linux_timer_del
#define del_timer_sync nlc_linux_timer_del
void nlc_linux_delay(unsigned);
void nlc_linux_sleep(unsigned);
#define udelay nlc_linux_delay
#define msleep nlc_linux_sleep
#define yield() nlc_linux_sleep(1)
u32 nlc_linux_read(const volatile void *,unsigned);
void nlc_linux_write(u32,volatile void *,unsigned);
#define ioread32(p) nlc_linux_read(p,4)
#define ioread16(p) nlc_linux_read(p,2)
#define ioread8(p) nlc_linux_read(p,1)
#define iowrite32(v,p) nlc_linux_write(v,p,4)
#define iowrite16(v,p) nlc_linux_write(v,p,2)
#define iowrite8(v,p) nlc_linux_write(v,p,1)
u8 nlc_linux_inb(unsigned long);
void nlc_linux_outb(u8,unsigned long);
#define inb nlc_linux_inb
#define outb nlc_linux_outb
int nlc_linux_pci_enable(struct pci_dev *);
void nlc_linux_pci_master(struct pci_dev *);
int nlc_linux_regions(struct pci_dev *,const char *);
void *nlc_linux_iomap(struct pci_dev *,unsigned,unsigned long);
void nlc_linux_iounmap(struct pci_dev *,void *);
const char *nlc_linux_pci_name(struct pci_dev *);
struct pci_dev *nlc_linux_pci_get(u16,u16,struct pci_dev *);
void nlc_linux_pci_put(struct pci_dev *);
int nlc_linux_config_read(struct pci_dev *,unsigned,unsigned,void *);
int nlc_linux_config_write(struct pci_dev *,unsigned,unsigned,u32);
#define pci_set_drvdata(p,d) ((p)->driver_data=(d))
#define pci_get_drvdata(p) ((p)->driver_data)
void *nlc_linux_drvdata(struct device *);
#define dev_get_drvdata nlc_linux_drvdata
#define pcim_enable_device nlc_linux_pci_enable
#define pci_enable_device nlc_linux_pci_enable
#define pci_set_master nlc_linux_pci_master
#define pci_request_regions nlc_linux_regions
#define pci_iomap nlc_linux_iomap
#define pci_iounmap nlc_linux_iounmap
#define pci_name nlc_linux_pci_name
#define pci_get_device nlc_linux_pci_get
#define pci_dev_put nlc_linux_pci_put
#define pci_read_config_byte(p,r,v) nlc_linux_config_read(p,r,1,v)
#define pci_read_config_word(p,r,v) nlc_linux_config_read(p,r,2,v)
#define pci_read_config_dword(p,r,v) nlc_linux_config_read(p,r,4,v)
#define pci_write_config_byte(p,r,v) nlc_linux_config_write(p,r,1,v)
#define pci_write_config_word(p,r,v) nlc_linux_config_write(p,r,2,v)
#define pci_write_config_dword(p,r,v) nlc_linux_config_write(p,r,4,v)
int nlc_linux_pci_register(struct pci_driver *);
void nlc_linux_pci_unregister(struct pci_driver *);
#define pci_register_driver nlc_linux_pci_register
#define pci_unregister_driver nlc_linux_pci_unregister
void *nlc_linux_request_region(unsigned long,unsigned long,const char *);
#define request_region nlc_linux_request_region
int nlc_linux_dma_mask(struct device *,u64);
void *nlc_linux_dma_alloc(struct device *,size_t,dma_addr_t *,unsigned);
void nlc_linux_dma_free(struct device *,size_t,void *,dma_addr_t);
dma_addr_t nlc_linux_dma_map(struct device *,void *,size_t,int);
void nlc_linux_dma_unmap(struct device *,dma_addr_t,size_t,int);
#define DMA_TO_DEVICE 1
#define DMA_FROM_DEVICE 2
#define DMA_BIDIRECTIONAL 0
#define dma_set_mask nlc_linux_dma_mask
#define dma_alloc_coherent nlc_linux_dma_alloc
#define dma_free_coherent nlc_linux_dma_free
#define dma_map_single nlc_linux_dma_map
#define dma_unmap_single nlc_linux_dma_unmap
#define dma_mapping_error(d,a) ((a)==0)
int nlc_linux_request_irq(unsigned,irqreturn_t (*)(int,void *),unsigned,const char *,void *);
void nlc_linux_free_irq(unsigned,void *);
void nlc_linux_irq_enable(unsigned,bool);
#define request_irq nlc_linux_request_irq
#define free_irq nlc_linux_free_irq
#define disable_irq(i) nlc_linux_irq_enable(i,false)
#define enable_irq(i) nlc_linux_irq_enable(i,true)
int nlc_linux_mii_link(struct mii_if_info *);
int nlc_linux_mii_restart(struct mii_if_info *);
void nlc_linux_mii_get(struct mii_if_info *,struct ethtool_link_ksettings *);
int nlc_linux_mii_set(struct mii_if_info *,const struct ethtool_link_ksettings *);
#define mii_link_ok nlc_linux_mii_link
#define mii_nway_restart nlc_linux_mii_restart
#define mii_ethtool_get_link_ksettings nlc_linux_mii_get
#define mii_ethtool_set_link_ksettings nlc_linux_mii_set
struct firmware {size_t size;const u8 *data;};
int nlc_linux_request_firmware(const struct firmware **,const char *,struct device *);
void nlc_linux_release_firmware(const struct firmware *);
#define request_firmware nlc_linux_request_firmware
#define release_firmware nlc_linux_release_firmware
#define rtl_fw_request_firmware nlc_rtl_fw_request_firmware
#define rtl_fw_release_firmware nlc_rtl_fw_release_firmware
#define rtl_fw_write_firmware nlc_rtl_fw_write_firmware
int nlc_linux_sis_apc(struct pci_dev *,struct net_device *);
#include "extra.h"
#include "remaining.h"
#endif
