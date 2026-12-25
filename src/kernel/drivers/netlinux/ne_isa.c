/* Whole Linux v6.12 lib8390 and ne in one private translation unit.
 * SPDX-License-Identifier: GPL-1.0-or-later */
#include "isa.h"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#define NS8390p_init nlc_8390_init
#define eip_open nlc_8390_open
#define eip_close nlc_8390_close
#define eip_interrupt nlc_8390_interrupt
#define eip_tx_timeout nlc_8390_timeout
#define eip_start_xmit nlc_8390_transmit
#define eip_set_multicast_list nlc_8390_filter
#define eip_get_stats nlc_8390_stats
#define __alloc_eip_netdev nlc_8390_alloc
#define eip_netdev_ops nlc_8390_netdev_ops
static void nlc_ne_write(u8,unsigned long);
#undef outb
#define outb nlc_ne_write
#undef outb_p
#define outb_p(v,p) do {nlc_ne_write(v,p);nlc_linux_delay(1);} while(0)
#define ei_inb(p) nlc_linux_inb(p)
#define ei_inb_p(p) nlc_isa_inb_delay(p)
#define ei_outb(v,p) nlc_ne_write(v,p)
#define ei_outb_p(v,p) do {nlc_ne_write(v,p);nlc_linux_delay(1);} while(0)
#include <ciuki_netport2/8390/lib8390.c>
void NS8390p_init(struct net_device *n,int start) {__NS8390_init(n,start);}
int eip_open(struct net_device *n) {return __ei_open(n);}
int eip_close(struct net_device *n) {return __ei_close(n);}
irqreturn_t eip_interrupt(int irq,void *n) {return __ei_interrupt(irq,n);}
void eip_tx_timeout(struct net_device *n,unsigned q) {__ei_tx_timeout(n,q);}
netdev_tx_t eip_start_xmit(struct sk_buff *s,struct net_device *n) {return __ei_start_xmit(s,n);}
void eip_set_multicast_list(struct net_device *n) {__ei_set_multicast_list(n);}
struct net_device_stats *eip_get_stats(struct net_device *n) {return __ei_get_stats(n);}
struct net_device *__alloc_eip_netdev(int size) {return ____alloc_ei_netdev(size);}
const struct net_device_ops eip_netdev_ops={.ndo_open=eip_open,.ndo_stop=eip_close,
    .ndo_start_xmit=eip_start_xmit,.ndo_get_stats=eip_get_stats,.ndo_set_rx_mode=eip_set_multicast_list,
    .ndo_tx_timeout=eip_tx_timeout,.ndo_set_mac_address=eth_mac_addr,.ndo_validate_addr=eth_validate_addr};
#define resource nlc_linux_resource
static inline struct resource *platform_get_resource(struct platform_device *p,unsigned type,unsigned n)
{(void)p;(void)type;(void)n;return NULL;}
static inline int platform_get_irq(struct platform_device *p,unsigned n) {(void)p;(void)n;return -ENODEV;}
#define platform_get_drvdata(p) ((p)->dev.context->pci.driver_data)
#define platform_set_drvdata(p,v) ((p)->dev.context->pci.driver_data=(v))
static inline void platform_device_unregister(struct platform_device *p) {(void)p;}
static inline struct platform_device *platform_device_register_simple(const char *n,int id,void *r,int num)
{(void)n;(void)id;(void)r;(void)num;return ERR_PTR(-EOPNOTSUPP);}
static inline int platform_driver_probe(struct platform_driver *p,int (*fn)(struct platform_device *))
{(void)p;(void)fn;return -EOPNOTSUPP;}
#include <ciuki_netport2/8390/ne.c>

#undef resource
#include "native.h"
static void nlc_ne_write(u8 value,unsigned long port)
{
    struct nlc_linux *c=nlc_linux_active;
    if(c && port==c->owner->base+15 && !(nlc_isa_read(c->owner->base,1)&0xc0)) {
        if(value)c->desired_mask=value;
        value=0;
    }
    nlc_isa_write(port,value,1);
}
/* As net_ne2000.c ne_idle: STP is idle, STA without STP or TXP is activity, and neither STA nor STP
 * is idle only with ISR.RST set (QEMU's NE2000 powers on with CR = 0x00, ISR = RST). Register 7
 * is the ISR only in page 0 (CURR in page 1). */
static bool nlc_ne_idle(struct netif *d)
{
    u32 cmd=net_read(d,0,1);
    if(cmd==255 || (cmd&4))return false;
    if(cmd&1)return true;
    if((cmd&2) || (cmd&0xc0))return false;
    u32 isr=net_read(d,7,1);return isr!=255 && (isr&0x90)==0x80;   /* RST with OVW: an overflowed running chip */
}
static int nlc_ne_probe(struct nlc_linux *c)
{
    struct net_device *n=alloc_eip_netdev();if(!n)return -ENOMEM;
    n->base_addr=c->owner->base;n->irq=c->owner->pci.irq_line;
    int e=ne_probe1(n,n->base_addr);if(e)free_netdev(n);return e;
}
static void nlc_ne_remove(struct nlc_linux *c)
{unregister_netdev(c->netdev);free_irq(c->pci.irq,c->netdev);release_region(c->owner->base,32);free_netdev(c->netdev);}
static int nlc_ne_guard(struct nlc_linux *c)
{
    struct ei_device *p=netdev_priv(c->netdev);
    u32 cmd=nlc_linux_read_raw(c,0,1);
    return cmd==255 || p->tx_start_page!=0x40 || p->rx_start_page!=0x4c ||
        p->stop_page!=0x80 || p->current_page<0x4c || p->current_page>=0x80 ? -EIO : 0;
}
static int nlc_ne_quiesce(struct nlc_linux *c)
{__ei_close(c->netdev);return nlc_ne_idle(c->owner) ? 0 : -EIO;}
static void nlc_ne_link(struct nlc_linux *c)
{
    /* 8390/NE2000 has no universal readable PHY/link indication. */
    netif_carrier_on(c->netdev);c->owner->speed=10;c->owner->duplex=1;
}
static void nlc_ne_mask(struct nlc_linux *c,bool enable)
{
    u32 flags=irq_save();u32 cmd=nlc_linux_read_raw(c,0,1);
    if(cmd==255 || (cmd&0xc0)) {c->core.fault=c->owner->fault_pending=true;irq_restore(flags);return;}
    nlc_linux_write_raw(c,15,enable ? c->desired_mask : 0,1);irq_restore(flags);
}
static bool nlc_ne_irq(struct netif *d)
{
    struct nlc_linux *c=d->driver_context;u32 flags=irq_save();
    u32 cmd=nlc_linux_read_raw(c,0,1),s=nlc_linux_read_raw(c,7,1);
    if(cmd==255 || (cmd&0xc0) || s==255) {d->fault_pending=c->core.fault=true;irq_restore(flags);return true;}
    if(!(s&c->desired_mask)) {irq_restore(flags);return false;}
    nlc_linux_write_raw(c,15,0,1);d->pending|=s;irq_restore(flags);return true;
}
const struct netif_driver nlc_net_ne_isa=NLC_NATIVE_DRIVER("ne-isapnp",NULL,32,0);
const struct nlc_port_ops nlc_ne_isa_port={.pio=true,.idle=nlc_ne_idle,.isa_probe=nlc_ne_probe,
    .isa_remove=nlc_ne_remove,.guard=nlc_ne_guard,.quiesce=nlc_ne_quiesce,
    .link=nlc_ne_link,.irq_top=nlc_ne_irq,.irq_mask=nlc_ne_mask};
