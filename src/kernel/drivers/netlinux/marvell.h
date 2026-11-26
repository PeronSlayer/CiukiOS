/* Private Linux Marvell services. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_MARVELL_H
#define CIUKI_NETLINUX_MARVELL_H
#include "internal.h"
#define PAGE_SHIFT 12
#define NETIF_MSG_TIMER 0x10
#define __read_mostly
#define NETIF_F_RXHASH BIT(13)
#define PCI_D3cold 4
#define PCI_CAP_ID_PCIX 7
#define PCI_X_CMD 2
#define PCI_X_CMD_MAX_SPLIT 0x70
#define PCI_ERR_UNCOR_STATUS 4
#define PCI_EXP_LNKCTL_ASPMC 3
#define ETHTOOL_COALESCE_RX_USECS_IRQ 4
#define ETHTOOL_COALESCE_RX_MAX_FRAMES_IRQ 8
#define PKT_HASH_TYPE_L3 1
#define DMI_SYS_VENDOR 2
#define DMI_PRODUCT_NAME 3
#define roundup(n,a) (DIV_ROUND_UP(n,a)*(a))
#define PTR_ALIGN(p,a) ((__typeof__(p))(((uintptr_t)(p)+(a)-1)&~((uintptr_t)(a)-1)))
#define IS_ALIGNED(n,a) (!((n)&((a)-1)))
#define netif_err(...) ((void)0)
#define netdev_printk(...) ((void)0)
#define cpu_to_be16 htons
#define be16_to_cpu ntohs
#define skb_frag_size_set(f,n) ((f)->size=(n))
#define skb_set_hash(s,v,t) ((s)->hash=(v))
#define skb_clear_hash(s) ((s)->hash=0)
#define skb_copy_hash(d,s) ((d)->hash=(s)->hash)
#define __vlan_hwaccel_copy_tag(d,s) do {(d)->vlan_present=(s)->vlan_present;(d)->vlan_proto=(s)->vlan_proto;(d)->vlan_tci=(s)->vlan_tci;} while(0)
#define __vlan_hwaccel_clear_tag(s) ((s)->vlan_present=false)
#define netdev_rss_key_fill nlc_linux_random
typedef unsigned gfp_t;
/* The native producer has no jumbo or scatter/gather frames. Fail allocation
 * if an unreachable non-linear RX branch is requested, rather than fabricate
 * a DMA page. */
static inline struct page *alloc_page(gfp_t flags) {(void)flags;return 0;}
static inline void skb_fill_page_desc(struct sk_buff *s,unsigned i,struct page *p,unsigned o,unsigned n)
{(void)s;(void)i;(void)p;(void)o;(void)n;nlc_linux_warn(true);}
static inline void __skb_frag_unref(skb_frag_t *f,bool recycle) {(void)f;(void)recycle;nlc_linux_warn(true);}
static inline unsigned skb_tcp_all_headers(const struct sk_buff *s) {(void)s;nlc_linux_warn(true);return 0;}
static inline bool pci_pme_capable(struct pci_dev *p,unsigned state) {(void)p;(void)state;return false;}
static inline int of_get_ethdev_address(void *of,struct net_device *n) {(void)of;(void)n;return -ENODEV;}
static inline unsigned long roundup_pow_of_two(unsigned long value)
{unsigned long n=1;while(n<value && n<=~0ul/2)n<<=1;return n;}
void nlc_linux_napi_sync(struct napi_struct *);
#define napi_synchronize nlc_linux_napi_sync
void nlc_linux_timer_shutdown(struct timer_list *);
#define timer_shutdown_sync nlc_linux_timer_shutdown
/* MSI stays disabled through pci_enable_msi's unsupported return. These
 * tokens preserve its complete donor test path without simulating success. */
typedef struct {bool signalled;} wait_queue_head_t;
#define init_waitqueue_head(q) ((q)->signalled=false)
#define wake_up(q) ((q)->signalled=true)
#define wait_event_timeout(q,condition,ticks) ((void)(q),(condition) ? (ticks) : 0)
int nlc_linux_vpd_read(struct pci_dev *,unsigned,unsigned,void *);
int nlc_linux_vpd_write(struct pci_dev *,unsigned,unsigned,const void *);
#define pci_read_vpd_any nlc_linux_vpd_read
#define pci_write_vpd_any nlc_linux_vpd_write
#define ____cacheline_aligned_in_smp
#define CHECKSUM_COMPLETE 2
#define PCI_VENDOR_ID_3COM 0x10b7
#define PCI_VENDOR_ID_SYSKONNECT 0x1148
#define PCI_VENDOR_ID_MARVELL 0x11ab
#define PCI_VENDOR_ID_CNET 0x1371
#define PCI_VENDOR_ID_LINKSYS 0x1737
#define PCI_STATUS_ERROR_BITS 0xf900
#define PCI_CAP_ID_VPD 3
#define PCI_COMMAND_SERR 0x100
#define PCI_COMMAND_PARITY 0x40
#define NETIF_MSG_IFUP 0x40
#define NETIF_MSG_IFDOWN 0x20
#define PCI_VPD_ADDR 2
#define PCI_VPD_DATA 4
#define PCI_VPD_ADDR_F 0x8000
#define DEFINE_DMA_UNMAP_ADDR(n) dma_addr_t n
#define DEFINE_DMA_UNMAP_LEN(n) unsigned n
#define dma_unmap_addr(p,n) ((p)->n)
#define dma_unmap_len(p,n) ((p)->n)
#define dma_unmap_addr_set(p,n,v) ((p)->n=(v))
#define dma_unmap_len_set(p,n,v) ((p)->n=(v))
#define dma_set_mask nlc_linux_dma_mask
#define dma_set_coherent_mask nlc_linux_dma_mask
#define netif_printk(...) ((void)0)
#define netif_tx_lock(d) nlc_linux_lock(&(d)->tx_lock)
#define netif_tx_unlock(d) nlc_linux_unlock(&(d)->tx_lock)
#define netif_info(...) ((void)0)
#define skb_checksum_start_offset(s) ((s)->csum_start)
#define ipip_hdr(s) ip_hdr(s)
#define memcpy_toio(to,from,n) nlc_linux_copy_io((void *)(from),to,n,true)
void nlc_linux_copy_io(void *,volatile void *,size_t,bool);
#define pr_warn(...) ((void)0)
#define NET_IP_ALIGN 2
#define __netdev_alloc_skb(d,n,f) nlc_linux_alloc_skb(d,n)
#define device_can_wakeup(d) ((d)->wakeup_capable)
#define smp_mb() nlc_dma_barrier()
#define netif_tx_disable netif_stop_queue
#define min(a,b) ((a)<(b)?(a):(b))
#define min_t(t,a,b) min((t)(a),(t)(b))
static inline unsigned netif_msg_init(int debug,unsigned defaults)
{return debug<0 ? defaults : debug>=32 ? ~0u : (1u<<debug)-1;}
void nlc_linux_dev_close(struct net_device *);
#define dev_close nlc_linux_dev_close
int nlc_linux_find_capability(struct pci_dev *,unsigned);
#define pci_find_capability nlc_linux_find_capability
bool nlc_linux_vpd_wait(struct pci_dev *,unsigned,bool);
#define DMI_BOARD_VENDOR 0
#define DMI_BOARD_NAME 1
#define DMI_MATCH(k,s) {k,s}
struct dmi_system_id {const char *ident;struct {unsigned key;const char *value;} matches[2];};
/* The adapter always requests 32-bit DMA, covering the donor's DMI quirks. */
static inline int dmi_check_system(const struct dmi_system_id *ids) {(void)ids;return 1;}
#endif
