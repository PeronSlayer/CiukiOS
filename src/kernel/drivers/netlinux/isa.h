/* Private legacy Linux device vocabulary; no ISA probing outside leases.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_ISA_H
#define CIUKI_NETLINUX_ISA_H
#include "internal.h"
#define CONFIG_PNP 1
typedef unsigned short ushort;
#define pr_debug(...) ((void)0)
#define pr_warn(...) ((void)0)
#define ether_addr_equal(a,b) (!memcmp(a,b,6))
#define module_param_hw_array(...)
#define module_param_hw(...)
#define pr_cont(...) ((void)0)
#define PORT_AUI 1
#define PORT_BNC 3
#define SUPPORTED_AUI BIT(8)
#define SUPPORTED_BNC BIT(10)
struct isa_driver {
    int (*match)(struct device *,unsigned);
    void (*remove)(struct device *,unsigned);
    struct {const char *name;} driver;
};
static inline int isa_register_driver(struct isa_driver *d,unsigned n)
{(void)d;(void)n;return -EOPNOTSUPP;}
static inline void isa_unregister_driver(struct isa_driver *d) {(void)d;}
struct pnp_device_id {char id[8];unsigned long driver_data;};
struct pnp_dev {struct device dev;unsigned port,irq;void *data;};
struct pnp_driver {
    const char *name;
    const struct pnp_device_id *id_table;
    int (*probe)(struct pnp_dev *,const struct pnp_device_id *);
    void (*remove)(struct pnp_dev *);
};
static inline unsigned pnp_port_start(struct pnp_dev *d,unsigned n) {return n ? 0 : d->port;}
static inline unsigned pnp_irq(struct pnp_dev *d,unsigned n) {return n ? 0 : d->irq;}
#define pnp_set_drvdata(d,p) ((d)->data=(p))
#define pnp_get_drvdata(d) ((d)->data)
static inline int pnp_register_driver(struct pnp_driver *d) {(void)d;return -EOPNOTSUPP;}
static inline void pnp_unregister_driver(struct pnp_driver *d) {(void)d;}
#define dev_set_drvdata(d,p) ((d)->context->pci.driver_data=(p))
u32 nlc_isa_read(unsigned long,unsigned);
void nlc_isa_write(unsigned long,u32,unsigned);
void nlc_isa_ins(unsigned long,void *,unsigned,unsigned);
void nlc_isa_outs(unsigned long,const void *,unsigned,unsigned);
#define inw(p) nlc_isa_read(p,2)
#define inl(p) nlc_isa_read(p,4)
#define outw(v,p) nlc_isa_write(p,v,2)
#define outl(v,p) nlc_isa_write(p,v,4)
#define insl(p,b,n) nlc_isa_ins(p,b,n,4)
#define outsl(p,b,n) nlc_isa_outs(p,b,n,4)
#define insb(p,b,n) nlc_isa_ins(p,b,n,1)
#define outsb(p,b,n) nlc_isa_outs(p,b,n,1)
#define le16_to_cpus(p) ((void)(p))
static inline unsigned long probe_irq_on(void) {return 0;}
static inline int probe_irq_off(unsigned long n) {(void)n;return 0;}
#define insw(p,b,n) nlc_isa_ins(p,b,n,2)
#define outsw(p,b,n) nlc_isa_outs(p,b,n,2)
#define release_region(b,n) nlc_isa_release_region(b,n)
void nlc_isa_release_region(unsigned long,unsigned long);
#define __ISAPNP__ 1
struct list_head {struct list_head *next,*prev;};
#define LIST_HEAD(n) struct list_head n={&(n),&(n)}
static inline void list_del_init(struct list_head *p) {if(p->next && p->prev){p->next->prev=p->prev;p->prev->next=p->next;}p->next=p->prev=p;}
static inline void netdev_boot_setup_check(struct net_device *d) {(void)d;}
#define to_pnp_dev(d) container_of(d,struct pnp_dev,dev)
#define DMA_MODE_CASCADE 0xc0
int nlc_isa_request_dma(unsigned,const char *);
void nlc_isa_free_dma(unsigned);
void nlc_isa_enable_dma(unsigned);
void nlc_isa_disable_dma(unsigned);
void nlc_isa_set_dma_mode(unsigned,unsigned);
dma_addr_t nlc_isa_bus(const void *);
void *nlc_isa_bus_pointer(dma_addr_t);
#define isa_bus_to_virt nlc_isa_bus_pointer
static inline void nlc_isa_skb_copy(struct sk_buff *s,const void *p,unsigned n)
{if(!p){nlc_linux_warn(true);return;}void *dst=skb_put(s,n);if(dst)memcpy(dst,p,n);}
#define skb_put_data nlc_isa_skb_copy
#define request_dma nlc_isa_request_dma
#define free_dma nlc_isa_free_dma
#define enable_dma nlc_isa_enable_dma
#define disable_dma nlc_isa_disable_dma
#define set_dma_mode nlc_isa_set_dma_mode
#define isa_virt_to_bus nlc_isa_bus
#define __initdata
#define NET_NAME_UNKNOWN 0
#define dev_trans_start(d) nlc_linux_now()
#define netif_err(...) ((void)0)
#ifndef netif_msg_init
#define netif_msg_init(v,d) ((v)<0 || (v)>=32 ? (d) : (1u<<(v))-1)
#endif
#define skb_defer_rx_timestamp(s) false
#define disable_irq_nosync_lockdep(i) nlc_linux_irq_enable(i,false)
#define enable_irq_lockdep(i) nlc_linux_irq_enable(i,true)
#undef disable_irq_nosync_lockdep_irqsave
#undef enable_irq_lockdep_irqrestore
#define disable_irq_nosync_lockdep_irqsave(i,f) do {*(f)=nlc_linux_spin_save(NULL);nlc_linux_irq_enable(i,false);} while(0)
#define enable_irq_lockdep_irqrestore(i,f) do {nlc_linux_irq_enable(i,true);nlc_linux_spin_restore(NULL,*(f));} while(0)
#define inb_p(p) nlc_isa_inb_delay(p)
#define outb_p(v,p) nlc_isa_outb_delay(v,p)
static inline u8 nlc_isa_inb_delay(unsigned long p) {u8 v=nlc_isa_read(p,1);nlc_linux_delay(1);return v;}
static inline void nlc_isa_outb_delay(u8 v,unsigned long p) {nlc_isa_write(p,v,1);nlc_linux_delay(1);}
static inline void ether_setup(struct net_device *d) {d->mtu=1500;d->min_mtu=68;d->max_mtu=1500;d->flags|=IFF_MULTICAST;}
static inline struct net_device *nlc_isa_alloc_netdev(unsigned size,void (*setup)(struct net_device *))
{struct net_device *d=alloc_etherdev(size);if(d)setup(d);return d;}
#define alloc_netdev(size,name,type,setup) nlc_isa_alloc_netdev(size,setup)
#define IS_MODULE(x) 0
#define ISAPNP_VENDOR(a,b,c) (((a)-'@')<<2|((b)-'@')>>3|(((b)-'@')&7)<<13|((c)-'@')<<8)
#define ISAPNP_FUNCTION(p) (((p)&255)<<8|((p)>>8))
#define ISAPNP_CARD_ID(a,b,c,p) ISAPNP_VENDOR(a,b,c),ISAPNP_FUNCTION(p)
#define ISAPNP_ANY_ID 0xffff
struct isapnp_device_id {u16 card_vendor,card_device,vendor,function;unsigned long driver_data;};
static inline bool isapnp_present(void) {return false;}
static inline struct pnp_dev *pnp_find_dev(void *card,unsigned v,unsigned f,struct pnp_dev *from)
{(void)card;(void)v;(void)f;(void)from;return NULL;}
static inline int pnp_device_attach(struct pnp_dev *d) {(void)d;return -EOPNOTSUPP;}
static inline int pnp_activate_dev(struct pnp_dev *d) {(void)d;return -EOPNOTSUPP;}
static inline void pnp_device_detach(struct pnp_dev *d) {(void)d;}
#define pnp_port_valid(d,n) (pnp_port_start(d,n)!=0)
#define pnp_irq_valid(d,n) (pnp_irq(d,n)>2 && pnp_irq(d,n)<16)
#endif
