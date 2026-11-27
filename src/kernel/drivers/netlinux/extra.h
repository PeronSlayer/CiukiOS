/* Private UP netdev services. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_EXTRA_H
#define CIUKI_NETLINUX_EXTRA_H
#define __percpu
#define __acquires(...)
#define __releases(...)
#define ETH_GSTRING_LEN 32
#define IFNAMSIZ 16
#define NAPI_POLL_WEIGHT 64
#define TIMER_DEFERRABLE 1
#define DEVICE_COUNT_RESOURCE 6
#define PCI_DEVICE(v,d) .vendor=(v),.device=(d),.subvendor=PCI_ANY_ID,.subdevice=PCI_ANY_ID
#define NETIF_F_IP_CSUM BIT(0)
#define NETIF_F_SG BIT(1)
#define NETIF_F_TSO BIT(2)
#define NETIF_F_RXCSUM BIT(3)
#define NETIF_F_LOOPBACK BIT(4)
#define ETH_P_8021Q 0x8100
#define CHECKSUM_NONE 0
#define CHECKSUM_UNNECESSARY 1
#define CHECKSUM_PARTIAL 3
#define PORT_MII 2
#define PORT_TP 0
#define XCVR_EXTERNAL 1
#define AUTONEG_DISABLE 0
#define ETH_SS_TEST 0
#define ETH_SS_STATS 1
#define ETH_TEST_FL_OFFLINE 1
#define ETH_TEST_FL_FAILED 2
#define ADVERTISED_10baseT_Half BIT(0)
#define ADVERTISED_10baseT_Full BIT(1)
#define ADVERTISED_100baseT_Half BIT(2)
#define ADVERTISED_100baseT_Full BIT(3)
#define ADVERTISED_1000baseT_Half BIT(4)
#define ADVERTISED_1000baseT_Full BIT(5)
#define ADVERTISED_Autoneg BIT(6)
#define ADVERTISED_TP BIT(7)
#define ADVERTISED_MII BIT(9)
#define ADVERTISED_Pause BIT(13)
#define ADVERTISED_Asym_Pause BIT(14)
#define SUPPORTED_10baseT_Half ADVERTISED_10baseT_Half
#define SUPPORTED_10baseT_Full ADVERTISED_10baseT_Full
#define SUPPORTED_100baseT_Half ADVERTISED_100baseT_Half
#define SUPPORTED_100baseT_Full ADVERTISED_100baseT_Full
#define SUPPORTED_1000baseT_Half ADVERTISED_1000baseT_Half
#define SUPPORTED_1000baseT_Full ADVERTISED_1000baseT_Full
#define SUPPORTED_Autoneg ADVERTISED_Autoneg
#define SUPPORTED_TP ADVERTISED_TP
#define SUPPORTED_MII ADVERTISED_MII
#define SUPPORTED_Pause ADVERTISED_Pause
#define SUPPORTED_Asym_Pause ADVERTISED_Asym_Pause
#define pr_info(...) ((void)0)
#define pr_err(...) ((void)0)
#define prefetch(p) __builtin_prefetch(p)
#define htons(x) __builtin_bswap16((u16)(x))
#define ntohs(x) htons(x)
#define time_after(a,b) ((s32)((u32)(b)-(u32)(a))<0)
#define round_jiffies(t) (t)
#define alloc_percpu(t) nlc_linux_alloc(sizeof(t),true)
#define free_percpu nlc_linux_free
#define per_cpu_ptr(p,c) ((void)(c),(p))
#define for_each_online_cpu(c) for((c)=0;(c)<1;(c)++)
#define __this_cpu_inc(v) (++(v))
#define __this_cpu_add(v,n) ((v)+=(n))
struct u64_stats_sync {unsigned sequence;};
static inline void u64_stats_init(struct u64_stats_sync *s) {s->sequence=0;}
static inline void u64_stats_update_begin(struct u64_stats_sync *s) {s->sequence++;nlc_dma_barrier();}
static inline void u64_stats_update_end(struct u64_stats_sync *s) {nlc_dma_barrier();s->sequence++;}
static inline unsigned u64_stats_fetch_begin(const struct u64_stats_sync *s) {nlc_dma_barrier();return s->sequence;}
static inline bool u64_stats_fetch_retry(const struct u64_stats_sync *s,unsigned n) {nlc_dma_barrier();return (n&1)||n!=s->sequence;}
#define spin_lock_bh nlc_linux_lock
#define spin_unlock_bh nlc_linux_unlock
void nlc_linux_assert_owner(void);
#define lockdep_assert_held(p) ((void)(p),nlc_linux_assert_owner())
#define netif_tx_lock_bh(d) nlc_linux_lock(&(d)->tx_lock)
#define netif_tx_unlock_bh(d) nlc_linux_unlock(&(d)->tx_lock)
#define netif_addr_lock(d) nlc_linux_lock(&(d)->addr_lock)
#define netif_addr_unlock(d) nlc_linux_unlock(&(d)->addr_lock)
#define netdev_mc_empty(d) (netdev_mc_count(d)==0)
struct msix_entry {u32 vector;u16 entry;};
struct ethhdr {u8 h_dest[6],h_source[6];u16 h_proto;} __packed;
struct vlan_ethhdr {u8 h_dest[6],h_source[6];u16 h_vlan_proto,h_vlan_TCI,h_vlan_encapsulated_proto;} __packed;
struct sockaddr {u16 sa_family;u8 sa_data[14];};
struct ethtool_regs {u32 version,len;};
struct ethtool_ringparam {u32 rx_max_pending,tx_max_pending,rx_pending,tx_pending,rx_mini_pending,rx_jumbo_pending;};
struct kernel_ethtool_ringparam {unsigned unused;};
struct netlink_ext_ack {unsigned unused;};
struct ethtool_pauseparam {u32 autoneg,rx_pause,tx_pause;};
struct ethtool_stats {u32 n_stats;};
struct ethtool_test {u32 flags;};
struct kernel_ethtool_ts_info {unsigned unused;};
static inline u32 ethtool_op_get_link(struct net_device *d) {return netif_carrier_ok(d);}
static inline int ethtool_op_get_ts_info(struct net_device *d,struct kernel_ethtool_ts_info *i) {(void)d;(void)i;return -EOPNOTSUPP;}
#define ethtool_link_ksettings_add_link_mode(k,m,b) ((k)->link_modes.m |= ADVERTISED_##b)
#define ethtool_link_ksettings_zero_link_mode(k,m) ((k)->link_modes.m=0)
#define ethtool_convert_legacy_u32_to_link_mode(p,v) ((p)=(v))
#define ethtool_convert_link_mode_to_legacy_u32(p,v) (*(p)=(v))
#define skb_shinfo(s) (&(s)->shinfo)
#define skb_headlen(s) ((s)->len)
#define skb_frag_size(f) ((f)->size)
#define skb_is_gso(s) ((s)->shinfo.gso_size!=0)
#define skb_vlan_tag_present(s) ((s)->vlan_present)
#define skb_vlan_tag_get(s) ((s)->vlan_tci)
#define __vlan_hwaccel_put_tag(s,p,t) do {(s)->vlan_present=true;(s)->vlan_proto=(p);(s)->vlan_tci=(t);} while(0)
dma_addr_t nlc_linux_frag_map(struct device *,const skb_frag_t *,size_t,size_t,int);
#define skb_frag_dma_map nlc_linux_frag_map
#define dma_unmap_page nlc_linux_dma_unmap
/* No timestamp socket, batching, offload or scatter-gather producer exists. */
#define skb_tx_timestamp(s) ((void)(s))
#define netdev_xmit_more() false
void nlc_linux_queue_sent(struct net_device *,unsigned);
void nlc_linux_queue_done(struct net_device *,unsigned,unsigned);
#define netdev_sent_queue nlc_linux_queue_sent
#define netdev_completed_queue nlc_linux_queue_done
#define netdev_reset_queue(d) do {(d)->queue_bytes=0;(d)->queue_packets=0;} while(0)
void *nlc_linux_calloc(size_t,size_t);
#define kcalloc(n,s,f) nlc_linux_calloc(n,s)
void nlc_linux_random(void *,size_t);
#define get_random_bytes nlc_linux_random
int nlc_linux_mod_timer(struct timer_list *,unsigned long);
#define mod_timer nlc_linux_mod_timer
#define schedule_timeout_uninterruptible(t) nlc_linux_sleep(t)
u64 nlc_linux_resource(struct pci_dev *,unsigned,unsigned);
#define pci_resource_start(p,b) nlc_linux_resource(p,b,0)
#define pci_resource_len(p,b) nlc_linux_resource(p,b,1)
#define pci_resource_flags(p,b) nlc_linux_resource(p,b,2)
void *nlc_linux_ioremap(unsigned long,size_t);
void nlc_linux_unmap(void *);
#define ioremap nlc_linux_ioremap
#define iounmap nlc_linux_unmap
#define dma_set_mask_and_coherent nlc_linux_dma_mask
int nlc_linux_msi(struct pci_dev *);
void nlc_linux_msi_disable(struct pci_dev *);
#define pci_enable_msi nlc_linux_msi
#define pci_enable_msix_range(p,e,lo,hi) nlc_linux_msi(p)
#define pci_disable_msi nlc_linux_msi_disable
#define pci_disable_msix nlc_linux_msi_disable
void nlc_linux_pci_disable(struct pci_dev *);
void nlc_linux_regions_release(struct pci_dev *);
#define pci_disable_device nlc_linux_pci_disable
#define pci_release_regions nlc_linux_regions_release
int nlc_linux_wakeup(struct device *,bool);
#define device_set_wakeup_enable nlc_linux_wakeup
void nlc_linux_sync_irq(unsigned);
#define synchronize_irq nlc_linux_sync_irq
#define disable_irq_nosync_lockdep_irqsave(i,f) do {*(f)=irq_save();nlc_linux_irq_enable(i,false);} while(0)
#define enable_irq_lockdep_irqrestore(i,f) do {nlc_linux_irq_enable(i,true);irq_restore(*(f));} while(0)
#define to_pci_dev(d) container_of(d,struct pci_dev,dev)
#define skb_end_pointer(s) ((s)->head+(s)->slot->capacity)
#define SPEED_UNKNOWN (-1)
#define DUPLEX_UNKNOWN 0xff
#define kmalloc_array(n,s,f) nlc_linux_calloc(n,s)
#define sprintf(b,...) ksnprintf(b,__builtin_object_size(b,1),__VA_ARGS__)
static inline int spin_trylock(spinlock_t *l) {nlc_linux_lock(l);return 1;}
#include "phy.h"
#endif
