/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_INTERNAL_H
#define CIUKI_NETLINUX_INTERNAL_H
#include "linux.h"
#include "mac.h"
#include "resource.h"
#define NLC_ALLOCATIONS 64u
#define NLC_COHERENT 8u
#define NLC_FILTER_RESERVE 512u
struct nlc_port_ops {
    bool (*idle)(struct netif *);
    const struct pci_driver *(*driver)(void);
    int (*guard)(struct nlc_linux *);
    int (*quiesce)(struct nlc_linux *);
    void (*link)(struct nlc_linux *);
    void (*stats)(struct nlc_linux *,struct rtnl_link_stats64 *);
    unsigned status_reg, mask_reg, irq_width;
    u32 events, service_events, fatal_events;
    bool read_clear,activate_queue,pio;
    int (*isa_probe)(struct nlc_linux *);
    void (*isa_remove)(struct nlc_linux *);
    bool (*irq_top)(struct netif *);
    void (*irq_mask)(struct nlc_linux *,bool);
};
struct nlc_linux {
    struct netif *owner;
    struct nlc_owner core;
    struct pci_dev pci, auxiliary[2];
    bool auxiliary_used[2], suspended;
    struct net_device *netdev;
    struct net_device *netdevs[2];
    unsigned netdev_limit;
    void *bus_private;
    unsigned descriptor_pages;
    struct sk_buff skb[NLC_SKBS];
    void *allocations[NLC_ALLOCATIONS];
    size_t allocation_sizes[NLC_ALLOCATIONS];
    void (*allocation_release[NLC_ALLOCATIONS])(void *);
    struct {void *pointer;size_t size;dma_addr_t bus;} coherent[NLC_COHERENT];

    irqreturn_t (*interrupt)(int,void *);
    void *irq_cookie;
    bool irq_enabled,registered;
    unsigned lock_depth;
    uint32_t lock_flags;
    uint64_t tx_deadline,pio_issued,pio_completed,tx_bytes_retired;
    u32 backoff_seed;
    bool rtnl_owned;
    const struct nlc_port_ops *port;
    bool native, probed, opened, closing, record_owned,link_unknown,isa_dma_wanted;
    bool legacy_copper, legacy_tbi;
    bool recovery_used;
    u64 operation_deadline;
    u64 software_tx_errors[2],software_rx_errors[2];
    u32 replay, desired_mask;
    struct sk_buff *native_tx[4];
    struct netif *native_tx_owner[4];
    u64 native_tx_deadline[4];
    struct rtnl_link_stats64 reported[2];
    struct {
        u64 tx_errors,collisions,aborted,missed,tx_last;
        u32 collisions_last;
        u16 aborted_last,missed_last;
        bool valid;
    } tally;
    struct pci_bus bus;
    void *iomaps[6];
    struct {
        u32 (*read)(void *,unsigned,unsigned);
        void (*write)(void *,unsigned,u32,unsigned);
        void *cookie;
    } registers;
    struct page pages[NLC_SKBS];
    struct vfs *firmware_vfs;
    void *firmware_blob;
    struct {
        int (*load)(void *,const char *,const u8 **,size_t *,void **);
        void (*release)(void *,void *);
        void *cookie;
    } firmware;
};
/* Each device mutex serializes its callbacks. The implicit Linux service
 * owner follows the calling task across sleeps/preemption; a second NIC
 * can run on another task without borrowing the first task's context.
 * Top halves use explicit contexts and never enter this service scope. */
int nlc_linux_enter(struct nlc_linux *);
void nlc_linux_leave(struct nlc_linux *);
int nlc_linux_init(struct nlc_linux *,struct netif *);
void nlc_linux_release(struct nlc_linux *);
int nlc_linux_allocation_release(void *,void (*)(void *));
struct nlc_linux *nlc_linux_current(void);
#define nlc_linux_active (nlc_linux_current())
int nlc_linux_firmware_bind(struct nlc_linux *,struct vfs *);
const struct pci_driver *nlc_sis900_driver(void);
const struct pci_driver *nlc_forcedeth_driver(void);
const struct pci_driver *nlc_r8169_driver(void);
extern const struct nlc_port_ops nlc_sis900_port, nlc_forcedeth_port, nlc_r8169_port;
extern const struct nlc_port_ops nlc_8139cp_port,nlc_natsemi_port,nlc_epic100_port;
extern const struct nlc_port_ops nlc_velocity_port,nlc_b44_port;
extern const struct nlc_port_ops nlc_skge_port;
extern const struct nlc_port_ops nlc_sky2_port,nlc_3c509_port,nlc_3c515_port,nlc_ne_isa_port;
extern const struct nlc_port_ops nlc_pcnet_cs_port,nlc_3c589_cs_port;   /* fx-cardbus round 2 */
struct netif *nlc_native_endpoint(struct nlc_linux *);
int nlc_native_rx_copy(struct nlc_linux *,struct net_device *,u8 *);
unsigned nlc_r8169_identify(u32);
u32 nlc_linux_read_raw(struct nlc_linux *,unsigned,unsigned);
void nlc_linux_write_raw(struct nlc_linux *,unsigned,u32,unsigned);
bool nlc_linux_mapping(struct nlc_linux *,u64,unsigned,enum nlc_dma_direction,const void *);
bool nlc_linux_coherent(struct nlc_linux *,const void *,dma_addr_t,unsigned);
void nlc_linux_dma_error(struct nlc_linux *,dma_addr_t,enum nlc_dma_direction);
int nlc_linux_pcie_prepare(struct pci_dev *);
int nlc_isa_skb_cpu(struct sk_buff *);
void nlc_native_skb_retired(struct nlc_linux *,struct sk_buff *);
#endif
