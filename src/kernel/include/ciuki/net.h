/* Provisional F6 device seam; reconcile with network-contract.md at F6-00.
 * Sources: docs/validation/f6-01-nic-drivers.md; forcedeth-contract.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NET_H
#define CIUKI_NET_H
#include <ciuki/registry.h>
#include <ciuki/abi.h>
#include <ciuki/irq_budget.h>

#define NETIF_MAX 2u
#define NET_FRAME_MAX 1514u
#define NET_QUEUE_MAX 16u
#define NET_TX_TIMEOUT_MS 1000u
enum net_link { NET_LINK_UNKNOWN, NET_LINK_DOWN, NET_LINK_UP };
struct net_packet { uint16_t length; uint8_t data[NET_FRAME_MAX]; };
struct netif;
struct net_io {
    void *cookie;
    uint32_t (*read)(void *, uint16_t port, unsigned width);
    void (*write)(void *, uint16_t port, uint32_t value, unsigned width);
    uint64_t (*now)(void *);
    void (*sleep)(void *, uint32_t ms);
    int (*delay)(void *, uint32_t us);
    uint32_t (*read_mmio)(void *, volatile void *mapping, unsigned reg);
    void (*write_mmio)(void *, volatile void *mapping, unsigned reg, uint32_t value);
};
struct netif_driver {
    const char *name;
    bool (*match)(const struct pci_func *);
    uint32_t aperture;
    unsigned bar, dma_pages;
    bool (*idle)(struct netif *);
    int (*init)(struct netif *);
    int (*start)(struct netif *);
    int (*stop)(struct netif *);
    int (*transmit)(struct netif *, const uint8_t *, unsigned length);
    /* One frame at most, 0 if empty, negative on fault. Also retires TX. */
    int (*receive_poll)(struct netif *, uint8_t *);
    enum net_link (*link_state)(struct netif *);
    void (*mac)(struct netif *, uint8_t address[6]);
    bool (*interrupt)(struct netif *);
    void (*irq_enable)(struct netif *, bool);
    /* Thread-only under the device mutex. No reset or TX-buffer reuse.
     * NULL fails closed; EBUSY leaves the previous receive mode intact. */
    int (*promiscuous)(struct netif *, bool);
};
struct net_stats {
    uint64_t rx_packets, rx_bytes, rx_errors, rx_dropped;
    uint64_t rx_nonunicast,tx_nonunicast,tx_dropped,rx_unknown;
    uint64_t tx_submitted, tx_completed, tx_bytes, tx_errors, tx_busy;
    uint64_t interrupts, budget_violations, max_irq_us, quarantines;
    uint64_t smi_attributed;
    unsigned queued, queue_peak;
};
/* Static device contexts and queue storage remain pinned even on quarantine.
 * Public layout permits register models to exercise production drivers. */
struct netif {
    /* Private shared-hardware endpoint, owned by its parent's mutex. */
    struct netif *sibling;
    const struct netif_driver *driver;
    struct net_io io;
    struct pci_func pci;
    char owner[20];
    uint16_t base, saved_command;
    uint32_t mmio_phys;
    volatile void *mmio;
    uint8_t address[6], phy, eeprom_bits, next_page;
    enum net_link link;
    gen_t generation;
    uint32_t bridge_epoch; /* latched link loss/revocation, including down/up */
    uint32_t config_epoch; /* rejects native frames queued before an apply */
    uint32_t dma_phys;
    uint8_t *dma;
    int claims[3];
    gen_t claim_generation[3];
    struct kmutex mutex;
    struct net_stats stats;
    struct irq_budget irq_budget;
    uint64_t smi_reported;
    struct net_packet queue[NET_QUEUE_MAX], scratch;
    unsigned queue_head, queue_count, rx_offset, rx_head, rx_tail;
    bool tx_used[4];
    uint16_t tx_length[4];
    uint32_t pending, media_control;
    unsigned tx_head;
    unsigned configured_speed, configured_duplex, speed, duplex;
    uint64_t tx_deadline[4], link_deadline;
    bool ready, running, stopping, quarantined, touched, irq_attached, administratively_down;
    bool irq_pending, fault_pending, servicing, promiscuous;
    /* fx-11: frames found by a deadline pass with no interrupt signalled;
     * three passes in a row switch the device to the bounded fallback poll. */
    bool irq_fallback, rx_more; /* rx_more: the last pass received a frame */
    bool budget_poll; /* img34: interrupt work overran its budget; the NIC stays masked and the worker polls it */
    unsigned irq_missed;
    uint64_t rx_activity; /* ticks of the last received frame (fallback pacing) */
    const char *reason;
    /* A foreign host owns its own registry/fence lifecycle. The common
     * network worker still owns copied queues and public state records. */
    void *driver_context;
    bool external_owner;
    bool isa,isa_stopped;
    unsigned isa_dma;
    int isa_claims[3];
    gen_t isa_generations[3];
    void *isa_cookie;
    int (*isa_restore)(void *);
    bool suspended, sleep_running;
    uint16_t sleep_command;
    bool (*power_ready)(struct netif *);
    int (*power_suspend)(struct netif *);
    int (*power_resume)(struct netif *);
    void (*external_fault)(struct netif *,const char *);
    /* fx-cardbus round 2: a 16-bit PC Card NIC (netif_attach_pccard). Its
     * I/O window and interrupt line are the PC Card port's (borrowed, never
     * claimed here; base is set when the driver's pcmcia_request_io
     * succeeds); pccard_irq attaches/detaches the interrupt member through
     * the port. vacant: the card left; the slot stays listed, is skipped by
     * standby and is reused by the next insertion. */
    void *pccard;
    int (*pccard_irq)(struct netif *,bool attach);
    bool vacant;
};
int net_e100_media(struct netif *, unsigned, unsigned);
int net_e1000_media(struct netif *, unsigned, unsigned);
extern const struct netif_driver net_e100, net_rtl8139, net_ne2000;
extern const struct netif_driver net_e1000, net_pcnet, net_tulip, net_3c90x, net_rhine;
extern const struct netif_driver net_forcedeth;
extern const struct netif_driver net_r8169;
uint32_t net_read(struct netif *, unsigned reg, unsigned width);
void net_write(struct netif *, unsigned reg, uint32_t value, unsigned width);
void net_dma_barrier(void);
unsigned net_take_pending(struct netif *);
bool net_expired(struct netif *, uint64_t deadline);
void net_tx_complete(struct netif *, unsigned slot, bool ok);

/* Thread context, IF=1. Attach is also the register-model boundary; claims,
 * DMA allocation, PCI admission, init, start and rollback are production. */
int netif_attach(struct netif *, const struct pci_func *, const struct net_io *);
/* ISA leases are established before activation. Restore runs only after
 * donor stop and IRQ revocation, before any lease is released. */
int netif_attach_isa(struct netif *,const struct netif_driver *,unsigned,unsigned,
                     const struct net_io *,void *,int (*)(void *),int (*)(void *));
/* fx-cardbus round 2: a 16-bit PC Card NIC (src/kernel/drivers/netlinux/
 * pccard.c, the PC Card port's client bridge, whose net_io is the port's
 * port I/O and clock). net_pccard_add takes a free or vacant slot and attaches it as netif_attach_isa does, without port or
 * IRQ claims: init runs the Linux driver's probe, which configures the card
 * through the port; net_pccard_remove stops the interface when its card is
 * stopped or removed (task context, the PC Card thread) and leaves the slot
 * vacant. Standby: the interface is masked and kept; the card's own
 * suspend/resume run in the PC Card stage (Linux PM), net_power_resume
 * unmasks it again. */
int netif_attach_pccard(struct netif *,const struct netif_driver *,unsigned irq,const struct net_io *,
                        void *pccard,int (*pccard_irq)(struct netif *,bool));
int net_pccard_add(const struct netif_driver *,const struct net_io *,unsigned irq,void *pccard,
                   int (*pccard_irq)(struct netif *,bool),struct netif **out);
void net_pccard_remove(struct netif *);
struct netif *netif_publish_sibling(struct netif *,const struct netif_driver *,
                                   const uint8_t[6],void (*)(struct netif *,const char *));
int netif_transmit(struct netif *, gen_t, const void *, unsigned length);
int netif_promiscuous(struct netif *, gen_t, bool);
int netif_stop(struct netif *);
/* Kernel owner after a completed external-driver stop. Detaches its exact
 * context/generation, leaving a vacant stable row; never clears a fault. */
bool netif_retire_external(struct netif *,void *context,gen_t generation);
void netif_quarantine(struct netif *, const char *reason);
bool netif_irq(struct netif *);
bool netif_poll(struct netif *); /* true: one frame was received */
bool netif_pop(struct netif *, struct net_packet *);
void netif_snapshot(struct netif *, struct net_stats *);
/* First running adapter, otherwise first detected adapter; no hardware I/O. */
void net_state_snapshot(struct ciuki_net_state *);
/* fx-idlework2: moves with every change of the NET_GET_STATE facts. */
uint32_t net_state_serial(void);
void net_state_changed(void);
struct process;
int net_devctl(struct process *, int32_t fd, uint32_t op, uint32_t address, uint32_t bytes);
void net_mac_text(const uint8_t address[6], char text[18]);
const char *net_link_text(enum net_link);

typedef void (*net_input_fn)(struct netif *, const uint8_t *, unsigned, void *);
/* Called only by the net worker with IF=1 and no device mutex. Frame borrowed
 * until return; consumer must copy and return/yield within 1 ms. Registration
 * is thread-only; clearing synchronizes with an in-progress callback.
 * A consumer may transmit a response, but cannot replace its own callback. */
void net_set_input(net_input_fn, void *);
int net_init(void);
void net_shutdown(void);
int net_power_quiesce(void); /* bounded shutdown barrier; errors retain uncertain DMA */
unsigned net_count(void);
struct netif *net_get(unsigned);
struct netif *netif_publish_external(const struct pci_func *,const struct netif_driver *,
                                      void *context,const uint8_t mac[6],gen_t,bool carrier,
                                      void (*fault)(struct netif *,const char *));
/* Non-PCI external owner, keyed by its enumerator's stable instance path. */
struct netif *netif_publish_external_isa(const char *instance,unsigned irq,const struct netif_driver *,
                                        void *context,const uint8_t mac[6],gen_t,bool carrier,
                                        void (*fault)(struct netif *,const char *));
/* fx-11: the net-input worker sleeps until an interrupt, a transmit, a
 * shutdown or a deadline. One pass returns the milliseconds to wait before
 * the next one: 0 = a frame was received; NET_WORKER_IDLE_MS when every
 * device has a working IRQ; a bounded fallback poll otherwise. At most
 * NET_WORKER_BATCH passes run back to back before a 1 ms sleep. */
#define NET_WORKER_BATCH 16u
#define NET_WORKER_IDLE_MS 250u
#define NET_FALLBACK_ACTIVE_MS 2u
#define NET_FALLBACK_IDLE_MS 20u
#define NET_FALLBACK_WINDOW_MS 100u
unsigned net_worker_step(void);
void net_worker_kick(void); /* thread context: a transmit or a state change needs a pass */
struct net_worker_stats { uint64_t passes, irq_wakes, kicks, frames, fallbacks; };
void net_worker_snapshot(struct net_worker_stats *);
unsigned net_arp_request(uint8_t frame[60], const uint8_t mac[6]);
bool net_arp_reply(const uint8_t *, unsigned, const uint8_t local[6], uint8_t peer[6]);
#endif
