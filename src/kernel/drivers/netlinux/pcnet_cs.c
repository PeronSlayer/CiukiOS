/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the complete, unmodified Linux v6.12
 * drivers/net/ethernet/8390/pcnet_cs.c (third_party/linux-pcmcia-6.12, Git
 * blob in UPSTREAM.json) with its 8390 core as Linux builds it: 8390.c is
 * lib8390.c (the verified netport2 donor the ISA ne.c unit uses) plus the
 * exported ei_* entry points, defined below as 8390.c v6.12 defines them,
 * under nlc_ names. The card is configured through the PC Card port's
 * bridge (pccard.c); register I/O goes through this environment's bounded
 * port accessors, the attribute and shared memory windows through the
 * bridge's mappings. docs/design/pccard-cardbus.md 9. */
#include "pccard.h"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#define ei_open nlc_pcnet_ei_open
#define ei_close nlc_pcnet_ei_close
#define ei_interrupt nlc_pcnet_ei_interrupt
#define ei_tx_timeout nlc_pcnet_ei_tx_timeout
#define ei_start_xmit nlc_pcnet_ei_start_xmit
#define ei_set_multicast_list nlc_pcnet_ei_set_multicast_list
#define ei_get_stats nlc_pcnet_ei_get_stats
#define ei_netdev_ops nlc_pcnet_ei_netdev_ops
#define __alloc_ei_netdev nlc_pcnet_alloc_ei_netdev
#define NS8390_init nlc_pcnet_NS8390_init
/* The worker owns the physical interrupt mask (as ne_isa.c): an IMR write
 * on page 0 records the driver's mask and writes 0. */
static void nlc_pcnet_write(u8, unsigned long);
#undef outb
#define outb nlc_pcnet_write
#undef outb_p
#define outb_p(v,p) do { nlc_pcnet_write(v,p); nlc_linux_delay(1); } while (0)
#define ei_inb(p) nlc_linux_inb(p)
#define ei_inb_p(p) nlc_isa_inb_delay(p)
#define ei_outb(v,p) nlc_pcnet_write(v,p)
#define ei_outb_p(v,p) do { nlc_pcnet_write(v,p); nlc_linux_delay(1); } while (0)
#include <ciuki_netport2/8390/lib8390.c>
/* drivers/net/ethernet/8390/8390.c (v6.12) */
int ei_open(struct net_device *dev) { return __ei_open(dev); }
int ei_close(struct net_device *dev) { return __ei_close(dev); }
irqreturn_t ei_interrupt(int irq, void *dev_id) { return __ei_interrupt(irq, dev_id); }
netdev_tx_t ei_start_xmit(struct sk_buff *skb, struct net_device *dev) { return __ei_start_xmit(skb, dev); }
struct net_device_stats *ei_get_stats(struct net_device *dev) { return __ei_get_stats(dev); }
void ei_set_multicast_list(struct net_device *dev) { __ei_set_multicast_list(dev); }
void ei_tx_timeout(struct net_device *dev, unsigned int txqueue) { __ei_tx_timeout(dev, txqueue); }
const struct net_device_ops ei_netdev_ops = {
    .ndo_open = ei_open, .ndo_stop = ei_close, .ndo_start_xmit = ei_start_xmit,
    .ndo_tx_timeout = ei_tx_timeout, .ndo_get_stats = ei_get_stats,
    .ndo_set_rx_mode = ei_set_multicast_list, .ndo_validate_addr = eth_validate_addr,
    .ndo_set_mac_address = eth_mac_addr,
};
struct net_device *__alloc_ei_netdev(int size)
{
    struct net_device *dev = ____alloc_ei_netdev(size);
    if (dev) dev->netdev_ops = &ei_netdev_ops;
    return dev;
}
void NS8390_init(struct net_device *dev, int startp) { __NS8390_init(dev, startp); }

/* the PC Card bridge's windows and interrupt gate */
#undef ioremap
#undef iounmap
#undef readb
#undef readw
#undef writew
#define ioremap(a, n) nlc_pccard_ioremap(a, n)
#define iounmap(p) nlc_pccard_iounmap(p)
#define readb(p) ((u8)nlc_pccard_mem_read(p, 1))
#define readw(p) ((u16)nlc_pccard_mem_read(p, 2))
#define writew(v, p) nlc_pccard_mem_write(v, p, 2)
#define __raw_readw(p) ((u16)nlc_pccard_mem_read(p, 2))
#define __raw_writew(v, p) nlc_pccard_mem_write(v, p, 2)
#undef request_irq
#define request_irq nlc_pccard_request_irq
#define NLC_PCCARD_UNIT nlc_pccard_pcnet_cs
#include "../../../../third_party/linux-pcmcia-6.12/drivers/net/ethernet/8390/pcnet_cs.c"

/* ------------------------------------------------------ the interface */
#include "native.h"
static void nlc_pcnet_write(u8 value, unsigned long port)
{
    struct nlc_linux *c = nlc_linux_active;
    if (c && c->owner->base && port == c->owner->base + EN0_IMR && !(nlc_isa_read(c->owner->base, 1) & 0xc0)) {
        if (value) c->desired_mask = value;
        value = 0;
    }
    nlc_isa_write(port, value, 1);
}
/* No register decodes before the driver's probe configured the card; a
 * removed card reads all ones. */
static bool nlc_pcnet_idle(struct netif *d)
{
    if (!d->base) return true;
    u32 cmd = net_read(d, E8390_CMD, 1);
    if (cmd == 0xff) return true;
    /* As net_ne2000.c ne_idle: a started controller (STA without STP) or a transmit is activity. */
    return !(cmd & E8390_TRANS) && ((cmd & E8390_STOP) || !(cmd & E8390_START));
}
static int nlc_pcnet_guard(struct nlc_linux *c)
{
    struct ei_device *p = netdev_priv(c->netdev);
    u32 cmd = nlc_linux_read_raw(c, E8390_CMD, 1);
    if (cmd == 0xff) return nlc_pccard_gone(c) ? 0 : -EIO;
    return p->tx_start_page >= p->rx_start_page || p->rx_start_page >= p->stop_page ||
        p->current_page < p->rx_start_page || p->current_page >= p->stop_page ? -EIO : 0;
}
static int nlc_pcnet_quiesce(struct nlc_linux *c)
{
    if (nlc_pccard_gone(c)) return 0;
    __ei_close(c->netdev);
    return nlc_pcnet_idle(c->owner) ? 0 : -EIO;
}
/* DL10019/DL10022 cards keep their carrier from the MII (the driver's
 * ei_watchdog); the plain NE2000 has no readable link indication. */
static void nlc_pcnet_link(struct nlc_linux *c)
{
    struct pcnet_dev *info = PRIV(c->netdev);
    bool mii = info->flags & (IS_DL10019 | IS_DL10022);
    c->link_unknown = !mii;
    if (!mii) netif_carrier_on(c->netdev);
    c->owner->speed = mii ? 100 : 10;
    c->owner->duplex = 0;
}
static void nlc_pcnet_mask(struct nlc_linux *c, bool enable)
{
    u32 flags = irq_save();
    u32 cmd = nlc_linux_read_raw(c, E8390_CMD, 1);
    if (cmd != 0xff && !(cmd & 0xc0)) nlc_linux_write_raw(c, EN0_IMR, enable ? c->desired_mask : 0, 1);
    irq_restore(flags);
}
/* Top half, interrupts off. The line can be shared (the socket's PCI line
 * or an ISA line of a multifunction card): a page other than 0, or all
 * ones, is not this card's interrupt now (the worker or a removal owns
 * it; the worker's guard decides). */
static bool nlc_pcnet_irq(struct netif *d)
{
    struct nlc_linux *c = d->driver_context;
    u32 flags = irq_save();
    u32 cmd = nlc_linux_read_raw(c, E8390_CMD, 1);
    if (cmd == 0xff || (cmd & 0xc0)) { irq_restore(flags); return false; }
    u32 s = nlc_linux_read_raw(c, EN0_ISR, 1);
    if (s == 0xff || !(s & c->desired_mask)) { irq_restore(flags); return false; }
    nlc_linux_write_raw(c, EN0_IMR, 0, 1);
    d->pending |= s;
    irq_restore(flags);
    return true;
}
const struct netif_driver nlc_net_pcnet_cs = NLC_NATIVE_DRIVER("pcnet_cs", NULL, 32, 0);
const struct nlc_port_ops nlc_pcnet_cs_port = { .pio = true, .idle = nlc_pcnet_idle, .isa_probe = nlc_pccard_probe,
    .isa_remove = nlc_pccard_remove, .guard = nlc_pcnet_guard, .quiesce = nlc_pcnet_quiesce,
    .link = nlc_pcnet_link, .irq_top = nlc_pcnet_irq, .irq_mask = nlc_pcnet_mask };
