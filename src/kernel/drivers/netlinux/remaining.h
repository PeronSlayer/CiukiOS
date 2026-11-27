/* Additional private netdevice services. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_REMAINING_H
#define CIUKI_NETLINUX_REMAINING_H
bool nlc_linux_wait_clear(const volatile void *,u32,unsigned,unsigned);
typedef u64 resource_size_t;
#define MODULE_VERSION(...)
#define ____cacheline_aligned __aligned(64)
#define netif_dbg(...) ((void)0)
#define pr_info_once(...) ((void)0)
#define NETIF_MSG_PROBE 0x2
#define PCI_STATUS 6
#define PCI_DEVICE_ID_REALTEK_8139 0x8139
#define PCI_VENDOR_ID_TTTECH 0x0357
#define PCI_DEVICE_ID_TTTECH_MC322 0x000a
#define PCI_D0 0
#define PCI_VENDOR_ID_NS 0x100b
#define PCI_DEVICE_ID_NS_83815 0x0020
#define PCI_PM_CTRL_STATE_MASK 3
#define PCI_CLASS_NETWORK_ETHERNET 0x0200
#define NETIF_MSG_WOL 0x4000
#define PORT_FIBRE 3
#define ADVERTISED_FIBRE BIT(10)
#define SUPPORTED_FIBRE ADVERTISED_FIBRE
#define U32_MAX UINT32_MAX
#define VLAN_N_VID 4096
#define PCI_VENDOR_ID_VIA 0x1106
#define PCI_DEVICE_ID_VIA_612X 0x3119
#define NETIF_F_HW_VLAN_CTAG_FILTER BIT(12)
#define BITS_TO_LONGS(n) DIV_ROUND_UP(n,8*sizeof(unsigned long))
#define clear_bit(b,p) ((p)[(b)/(8*sizeof(unsigned long))]&=~BIT((b)%(8*sizeof(unsigned long))))
#define for_each_set_bit(b,p,n) for((b)=0;(b)<(n);(b)++)if(test_bit(b,p))
#define dev_notice(...) ((void)0)
#define netdev_notice(...) ((void)0)
#define pr_notice(...) ((void)0)
#define rcu_read_lock() nlc_linux_assert_owner()
#define rcu_read_unlock() nlc_linux_assert_owner()
#define rcu_dereference(p) (p)
#define skb_copy_from_linear_data(s,p,n) memcpy(p,(s)->data,n)
#define __skb_linearize(s) ((s)->shinfo.nr_frags ? -EOPNOTSUPP : 0)
struct in_ifaddr {struct in_ifaddr *ifa_next;u32 ifa_local,ifa_address;};
struct in_device {struct in_ifaddr *ifa_list;};
/* Native addresses belong to lwIP, and are not published as Linux IPv4
 * objects. Consequently there is no Linux WoL address to program. */
static inline struct in_device *__in_dev_get_rcu(struct net_device *n) {(void)n;return 0;}
struct nlc_linux_resource {resource_size_t start,end;};
struct of_device_id {const char *compatible;const void *data;};
struct platform_device {struct device dev;int id;};
struct platform_driver {int (*suspend)(struct platform_device *,int);int (*resume)(struct platform_device *);int (*probe)(struct platform_device *);void (*remove_new)(struct platform_device *);
    struct {const char *name;const struct of_device_id *of_match_table;const struct dev_pm_ops *pm;} driver;};
static inline int platform_driver_register(struct platform_driver *p) {(void)p;return -EOPNOTSUPP;}
static inline void platform_driver_unregister(struct platform_driver *p) {(void)p;}
static inline const void *of_device_get_match_data(struct device *d) {(void)d;return 0;}
static inline int of_address_to_resource(void *n,unsigned i,struct nlc_linux_resource *r) {(void)n;(void)i;(void)r;return -ENODEV;}
static inline unsigned irq_of_parse_and_map(void *n,unsigned i) {(void)n;(void)i;return 0;}
static inline bool of_property_read_bool(void *n,const char *p) {(void)n;(void)p;return false;}
#define resource_size(r) ((r)->end-(r)->start+1)
#define dev_set_drvdata(d,p) ((d)->context->pci.driver_data=(p))
#define netif_msg_drv(p) ((p)->msg_enable&1)
#define netif_msg_ifup(p) ((p)->msg_enable&0x40)
#define netif_msg_ifdown(p) ((p)->msg_enable&0x20)
#define netif_msg_timer(p) ((p)->msg_enable&0x10)
#define netif_msg_pktdata(p) ((p)->msg_enable&0x1000)
#define netif_msg_tx_done(p) ((p)->msg_enable&0x400)
#define pr_cont(...) ((void)0)
#define barrier() __asm__ volatile("" ::: "memory")
#define netif_receive_skb nlc_linux_rx
#define skb_padto(s,n) nlc_linux_skb_pad(s,n,true)
void nlc_linux_skb_reserve(struct sk_buff *,unsigned);
#define skb_reserve nlc_linux_skb_reserve
u32 nlc_linux_crc_le(int,const u8 *);
#define ether_crc_le nlc_linux_crc_le
static inline unsigned mii_nway_result(unsigned n)
{return n&LPA_100FULL ? LPA_100FULL : n&LPA_100BASE4 ? LPA_100BASE4 : n&LPA_100HALF ? LPA_100HALF : n&LPA_10FULL ? LPA_10FULL : LPA_10HALF;}
typedef intptr_t ssize_t;
struct device_attribute {unsigned unused;};
#define DEVICE_ATTR(n,m,s,t) struct device_attribute dev_attr_##n
#define to_net_dev(d) container_of(d,struct net_device,dev)
/* No sysfs namespace is exposed; optional attributes retain their donor
 * implementations but registration has no userspace publication. */
static inline int device_create_file(struct device *d,const struct device_attribute *a) {(void)d;(void)a;return 0;}
static inline void device_remove_file(struct device *d,const struct device_attribute *a) {(void)d;(void)a;}
#define netif_device_present(n) (!(n)->detached)
#define napi_schedule_irqoff nlc_linux_napi_schedule
void nlc_linux_napi_weight(struct net_device *,struct napi_struct *,int (*)(struct napi_struct *,int),int);
#define netif_napi_add_weight nlc_linux_napi_weight
struct sk_buff *nlc_linux_aligned_skb(struct net_device *,unsigned);
#define netdev_alloc_skb_ip_align nlc_linux_aligned_skb
unsigned nlc_linux_mii_media(struct mii_if_info *,unsigned,unsigned);
#define mii_check_media nlc_linux_mii_media
int nlc_linux_mii_ioctl(struct mii_if_info *,struct mii_ioctl_data *,int,unsigned *);
#define generic_mii_ioctl nlc_linux_mii_ioctl
int nlc_linux_mwi(struct pci_dev *,bool);
#define pci_set_mwi(p) nlc_linux_mwi(p,true)
#define pci_clear_mwi(p) ((void)nlc_linux_mwi(p,false))
#define pci_enable_wake(p,s,e) nlc_linux_wakeup(&(p)->dev,e)
#define netdev_WARN_ONCE(d,...) nlc_linux_warn(true)
/* Assertions are replaced by typed early returns in generated donor units.
 * Their original text is kept intact in third_party. */
/* Shared hardware owners opt into two netdevice records before probe. Each
 * record retains its own queue/MAC/NAPI. Native publication remains explicit. */
int nlc_linux_netdev_limit(unsigned);
struct tasklet_struct {struct nlc_callback cb;void (*function)(struct tasklet_struct *);};
void nlc_linux_tasklet_setup(struct tasklet_struct *,void (*)(struct tasklet_struct *));
void nlc_linux_tasklet_schedule(struct tasklet_struct *);
void nlc_linux_tasklet_kill(struct tasklet_struct *);
#define tasklet_setup nlc_linux_tasklet_setup
#define tasklet_schedule nlc_linux_tasklet_schedule
#define tasklet_kill nlc_linux_tasklet_kill
#define from_tasklet(v,t,m) container_of(t,__typeof__(*v),m)
#endif
