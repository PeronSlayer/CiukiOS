/* Private Linux MAC vocabulary. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_MAC_H
#define CIUKI_NETLINUX_MAC_H
#define KBUILD_MODNAME "r8169"
#define MODULE_SOFTDEP(...)
#define BUILD_BUG_ON(c) _Static_assert(!(c),#c)
#define WARN(c,...) nlc_linux_warn(!!(c))
#define WARN_ONCE(c,...) nlc_linux_warn(!!(c))
#define WARN_ON_ONCE WARN_ON
#define netdev_notice_once(...) ((void)0)
#define netdev_warn_once(...) ((void)0)
#define ETH_P_IP 0x0800
#define ETH_P_IPV6 0x86dd
#define VLAN_ETH_HLEN 18
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_RAW 255
#define PACKET_MULTICAST 2
#define MAX_SKB_FRAGS 0
#define SKB_GSO_TCPV4 BIT(0)
#define SKB_GSO_TCPV6 BIT(1)
#define UINT_MAX UINT32_MAX
#define BITS_PER_BYTE 8
#define SZ_1K 1024
#define SZ_16K 16384
#define ELNRNG 48
#define EUNATCH 49
#define IRQF_NO_THREAD 2
#define IFF_MULTICAST 0x1000
#define IFF_LIVE_ADDR_CHANGE 1
#define NETDEV_PCPU_STAT_TSTATS 1
#define NET_ADDR_RANDOM 1
#define NETIF_F_IPV6_CSUM BIT(5)
#define NETIF_F_TSO6 BIT(6)
#define NETIF_F_RXALL BIT(7)
#define NETIF_F_RXFCS BIT(11)
#define NETIF_F_ALL_TSO (NETIF_F_TSO|NETIF_F_TSO6)
#define NETIF_F_CSUM_MASK (NETIF_F_IP_CSUM|NETIF_F_IPV6_CSUM)
#define DIV_ROUND_UP(n,d) (((n)+(d)-1)/(d))
#define DIV_ROUND_CLOSEST(n,d) (((n)+(d)/2)/(d))
#define FIELD_GET(m,v) (((v)&(m))>>__builtin_ctzl(m))
#define FIELD_PREP(m,v) (((v)<<__builtin_ctzl(m))&(m))
#define max(a,b) ((a)>(b)?(a):(b))
#define max_t(t,a,b) max((t)(a),(t)(b))
#define lower_32_bits(v) ((u32)(v))
#define upper_32_bits(v) ((u32)((u64)(v)>>32))
#define cpu_to_le64(v) ((u64)(v))
#define le64_to_cpu(v) ((u64)(v))
#define swab16(v) __builtin_bswap16(v)
#define swab32(v) __builtin_bswap32(v)
#define ffs(v) __builtin_ffs(v)
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p)>=(uintptr_t)-4095)
#define DECLARE_BITMAP(n,b) unsigned long n[DIV_ROUND_UP(b,8*sizeof(unsigned long))]
#define bitmap_zero(p,n) memset(p,0,DIV_ROUND_UP(n,8*sizeof(unsigned long))*sizeof(unsigned long))
#define set_bit(b,p) ((p)[(b)/(8*sizeof(unsigned long))]|=BIT((b)%(8*sizeof(unsigned long))))
#define test_bit(b,p) (!!((p)[(b)/(8*sizeof(unsigned long))]&BIT((b)%(8*sizeof(unsigned long)))))
static inline bool test_and_clear_bit(unsigned b,unsigned long *p) {bool v=test_bit(b,p);p[b/(8*sizeof(unsigned long))]&=~BIT(b%(8*sizeof(unsigned long)));return v;}
#define raw_spinlock_t spinlock_t
#define raw_spin_lock_init spin_lock_init
#define raw_spin_lock_irqsave spin_lock_irqsave
#define raw_spin_unlock_irqrestore spin_unlock_irqrestore
struct mutex {bool held;};
void nlc_linux_mutex_lock(struct mutex *);
void nlc_linux_mutex_unlock(struct mutex *);
#define mutex_init(m) ((m)->held=false)
#define mutex_lock nlc_linux_mutex_lock
#define mutex_unlock nlc_linux_mutex_unlock
#define smp_wmb() nlc_dma_barrier()
#define snprintf ksnprintf
#define fsleep nlc_linux_delay
#define mdelay(ms) nlc_linux_delay((ms)*1000u)
#define dev_err_probe(d,e,...) (e)
#define dev_to_node(d) 0
#define get_order(n) ((n)<=4096 ? 0 : (n)<=8192 ? 1 : 2)
#define net_ratelimit() true
#define PHY_INTERFACE_MODE_MII 1
#define PHY_INTERFACE_MODE_GMII 2
#define PHY_MAC_INTERRUPT (-2)
#define MII_BUS_ID_SIZE 32
#define PHY_INTERFACE_MODE_NA 0
typedef int phy_interface_t;
#define ETHTOOL_LINK_MODE_Pause_BIT 13
#define ETHTOOL_LINK_MODE_Asym_Pause_BIT 14
#define linkmode_clear_bit(b,p) (*(p)&=~BIT(b))
struct work_struct {struct nlc_callback cb;void (*function)(struct work_struct *);};
void nlc_linux_work_init(struct work_struct *,void (*)(struct work_struct *));
bool nlc_linux_work_schedule(struct work_struct *);
bool nlc_linux_work_cancel(struct work_struct *);
#define INIT_WORK nlc_linux_work_init
#define schedule_work nlc_linux_work_schedule
#define cancel_work nlc_linux_work_cancel
#define cancel_work_sync nlc_linux_work_cancel
void nlc_linux_rtnl_lock(void);
void nlc_linux_rtnl_unlock(void);
#define rtnl_lock nlc_linux_rtnl_lock
#define rtnl_unlock nlc_linux_rtnl_unlock
#define synchronize_net() nlc_linux_assert_owner()
struct page {struct nlc_skb *slot;};
struct page *nlc_linux_rx_page(int,unsigned,unsigned);
void nlc_linux_rx_page_free(struct page *,unsigned);
dma_addr_t nlc_linux_page_map(struct device *,struct page *,size_t,size_t,int);
void nlc_linux_dma_sync(struct device *,dma_addr_t,size_t,int);
#define alloc_pages_node nlc_linux_rx_page
#define __free_pages nlc_linux_rx_page_free
#define page_address(p) ((p)->slot->data)
#define dma_map_page nlc_linux_page_map
#define dma_sync_single_for_cpu nlc_linux_dma_sync
#define dma_sync_single_for_device nlc_linux_dma_sync
#define dmam_alloc_coherent nlc_linux_dma_alloc
#define devm_alloc_etherdev(d,s) nlc_linux_alloc_netdev(s)
#define napi_alloc_skb(n,s) nlc_linux_alloc_skb((n)->dev,s)
#define napi_consume_skb(s,b) nlc_linux_free_skb(s)
#define dev_consume_skb_any nlc_linux_free_skb
#define skb_checksum_none_assert(s) nlc_linux_warn((s)->ip_summed!=CHECKSUM_NONE)
#define skb_tail_pointer(s) ((s)->data+(s)->len)
#define skb_frag_address(f) ((f)->data)
#define skb_network_offset(s) ETH_HLEN
#define skb_transport_offset(s) (ETH_HLEN+20)
#define skb_transport_header_was_set(s) false
#define skb_transport_header(s) ((s)->data+skb_transport_offset(s))
struct iphdr {u8 ihl:4,version:4,tos;u16 tot_len,id,frag_off;u8 ttl,protocol;u16 check;u32 saddr,daddr;};
struct ipv6hdr {u32 flow;u16 payload_len;u8 nexthdr,hop_limit;u8 address[32];};
struct tcphdr {u16 source,dest;u32 seq,ack_seq;u8 flags[2];u16 window,check,urg_ptr;};
struct udphdr {u16 source,dest,len,check;};
#define ip_hdr(s) ((struct iphdr *)((s)->data+ETH_HLEN))
#define ipv6_hdr(s) ((struct ipv6hdr *)((s)->data+ETH_HLEN))
#define udp_hdr(s) ((struct udphdr *)skb_transport_header(s))
#define ip_hdrlen(s) (ip_hdr(s)->ihl*4u)
#define tcp_hdrlen(s) 20u
#define tcp_v6_gso_csum_prep(s) nlc_linux_warn(true)
int nlc_linux_skb_pad(struct sk_buff *,unsigned,bool);
#define __skb_put_padto nlc_linux_skb_pad
#define skb_cow_head(s,n) (-EOPNOTSUPP)
void *nlc_linux_skb_header(struct sk_buff *,int,int,void *);
void nlc_linux_skb_copy(struct sk_buff *,const void *,unsigned);
#define skb_header_pointer nlc_linux_skb_header
#define skb_copy_to_linear_data nlc_linux_skb_copy
#define vlan_get_protocol(s) ((s)->protocol)
#define vlan_features_check(s,f) (f)
static inline u16 get_unaligned_le16(const void *p) {u16 v;memcpy(&v,p,2);return v;}
static inline u32 get_unaligned_le32(const void *p) {u32 v;memcpy(&v,p,4);return v;}
static inline void put_unaligned_le16(u16 v,void *p) {memcpy(p,&v,2);}
static inline void put_unaligned_le32(u32 v,void *p) {memcpy(p,&v,4);}
static inline bool __netdev_sent_queue(struct net_device *n,unsigned bytes,bool more) {nlc_linux_queue_sent(n,bytes);return !more;}
bool nlc_linux_subqueue_stop(struct net_device *,unsigned,unsigned,unsigned,unsigned);
void nlc_linux_subqueue_wake(struct net_device *,unsigned,unsigned,unsigned,unsigned,unsigned);
#define netif_subqueue_maybe_stop nlc_linux_subqueue_stop
#define netif_subqueue_completed_wake nlc_linux_subqueue_wake
void nlc_linux_stats_rx(struct net_device *,unsigned);
void nlc_linux_stats_tx(struct net_device *,unsigned,unsigned);
void nlc_linux_stats_copy(struct rtnl_link_stats64 *,const struct net_device_stats *);
#define dev_sw_netstats_rx_add nlc_linux_stats_rx
#define dev_sw_netstats_tx_add nlc_linux_stats_tx
#define dev_fetch_sw_netstats(s,t) nlc_linux_stats_copy(s,t)
#define netdev_stats_to_stats64 nlc_linux_stats_copy
#define eth_hw_addr_crc(d) ether_crc(6,(d)->addr)
#define eth_platform_get_mac_address(d,a) (-ENOENT)
void nlc_linux_random_addr(u8 *);
#define eth_random_addr nlc_linux_random_addr
#define netif_set_tso_max_size(d,n) ((d)->tso_max_size=(n))
#define netif_set_tso_max_segs(d,n) ((d)->tso_max_segs=(n))
#define netdev_sw_irq_coalesce_default_on(d) ((d)->irq_coalesce=true)
#define netdev_update_features(d) ((d)->netdev_ops->ndo_set_features(d,(d)->features))
struct clk {unsigned unused;};
static inline struct clk *devm_clk_get_optional_enabled(struct device *d,const char *n) {(void)d;(void)n;return 0;}
static inline int clk_prepare_enable(struct clk *c) {return c ? -EOPNOTSUPP : 0;}
static inline void clk_disable_unprepare(struct clk *c) {if(c)nlc_linux_warn(true);}
#define PCI_VENDOR_ID_REALTEK 0x10ec
#define PCI_VENDOR_ID_DLINK 0x1186
#define PCI_VENDOR_ID_GIGABYTE 0x1458
#define PCI_VENDOR_ID_LINKSYS 0x1737
#define PCI_VENDOR_ID_NCUBE 0x10ff
#define PCI_VENDOR_ID_USR 0x16ec
#define PCI_VENDOR_ID_AT 0x1259
#define PCI_VDEVICE(v,d) PCI_DEVICE(PCI_VENDOR_ID_##v,d)
#define PCI_SLOT(f) ((f)>>3)
#define PCI_FUNC(f) ((f)&7)
#define PCI_CACHE_LINE_SIZE 12
#define PCI_LATENCY_TIMER 13
#define PCI_COMMAND 4
#define PCI_EXP_LNKCTL 16
#define PCI_EXP_LNKCTL_CLKREQ_EN 0x100
#define PCIBIOS_SUCCESSFUL 0
#define PCIE_LINK_STATE_L0S 1
#define PCIE_LINK_STATE_L1 2
#define PCI_IRQ_INTX 1
#define PCI_IRQ_ALL_TYPES 7
#define PCI_D3hot 3
#define SYSTEM_POWER_OFF 1
#define system_state 0
#define pci_domain_nr(b) 0
#define pci_dev_id(p) ((p)->devfn)
#define pci_dev_run_wake(p) false
#define pci_dev_msi_enabled(p) false
#define pci_is_pcie(p) ((p)->pcie)
#define device_may_wakeup(d) false
#define pcim_set_mwi(p) (-EOPNOTSUPP)
int nlc_linux_select_bars(struct pci_dev *,unsigned);
int nlc_linux_iomap_regions(struct pci_dev *,unsigned,const char *);
void **nlc_linux_iomap_table(struct pci_dev *);
#define pci_select_bars nlc_linux_select_bars
#define pcim_iomap_regions nlc_linux_iomap_regions
#define pcim_iomap_table nlc_linux_iomap_table
int nlc_linux_irq_vectors(struct pci_dev *,unsigned,unsigned,unsigned);
#define pci_alloc_irq_vectors nlc_linux_irq_vectors
#define pci_irq_vector(p,n) ((n)==0 ? (int)(p)->irq : -EINVAL)
void nlc_linux_clear_master(struct pci_dev *);
#define pci_clear_master nlc_linux_clear_master
int nlc_linux_pci_status(struct pci_dev *);
#define pci_status_get_and_clear_errors nlc_linux_pci_status
#define pci_reset_bus(p) (-EOPNOTSUPP)
#define pci_set_power_state(p,s) (-EOPNOTSUPP)
#define pci_wake_from_d3(p,e) nlc_linux_wakeup(&(p)->dev,e)
int nlc_linux_pcie_link(struct pci_dev *,unsigned);
int nlc_linux_pcie_word(struct pci_dev *,unsigned,u16,u16);
int nlc_linux_pcie_readrq(struct pci_dev *,unsigned);
#define pci_disable_link_state nlc_linux_pcie_link
#define pcie_capability_clear_word(p,r,v) nlc_linux_pcie_word(p,r,v,0)
#define pcie_capability_set_word(p,r,v) nlc_linux_pcie_word(p,r,0,v)
#define pcie_set_readrq nlc_linux_pcie_readrq
int nlc_linux_pm_get(struct device *);
int nlc_linux_pm_put(struct device *);
#define pm_runtime_get_sync nlc_linux_pm_get
#define pm_runtime_resume_and_get nlc_linux_pm_get
#define pm_runtime_get_noresume nlc_linux_pm_get
#define pm_runtime_put_sync nlc_linux_pm_put
#define pm_runtime_put_noidle nlc_linux_pm_put
#define pm_runtime_put_noresume nlc_linux_pm_put
#define pm_runtime_active(d) true
#define pm_runtime_idle(d) (-EBUSY)
#define pm_request_resume(d) 0
#define pm_schedule_suspend(d,t) (-EOPNOTSUPP)
#define pm_ptr(p) (p)
#define SYSTEM_SLEEP_PM_OPS(s,r) .suspend=s,.resume=r,
#define RUNTIME_PM_OPS(s,r,i) .runtime_suspend=s,.runtime_resume=r,.runtime_idle=i,
#define ETHTOOL_COALESCE_USECS 1
#define ETHTOOL_COALESCE_MAX_FRAMES 2
struct ethtool_coalesce {u32 tx_coalesce_usecs,rx_coalesce_usecs,tx_max_coalesced_frames,rx_max_coalesced_frames;
    u32 rx_coalesce_usecs_irq,rx_max_coalesced_frames_irq;};
struct kernel_ethtool_coalesce {unsigned unused;};
struct ethtool_keee {unsigned tx_lpi_timer;};
void nlc_linux_fromio(void *,const volatile void *,size_t);
#define memcpy_fromio nlc_linux_fromio
#include "phy_lifecycle.h"
#endif
