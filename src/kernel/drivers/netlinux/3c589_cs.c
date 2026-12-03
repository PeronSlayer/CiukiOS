/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the complete, unmodified Linux v6.12
 * drivers/net/ethernet/3com/3c589_cs.c (third_party/linux-pcmcia-6.12, Git
 * blob in UPSTREAM.json), configured through the PC Card port's bridge
 * (pccard.c); register I/O through this environment's bounded port
 * accessors. docs/design/pccard-cardbus.md 9. */
#include "pccard.h"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
/* The worker owns the physical interrupt enable (as 3c509.c): SetIntrEnb
 * records the driver's mask and enables nothing. */
static void nlc_tc589_write(u32, unsigned long);
#undef outw
#define outw(v,p) nlc_tc589_write(v,p)
#define NLC_PCCARD_UNIT nlc_pccard_3c589_cs
#include "../../../../third_party/linux-pcmcia-6.12/drivers/net/ethernet/3com/3c589_cs.c"

#include "native.h"
static void nlc_tc589_write(u32 value, unsigned long port)
{
    struct nlc_linux *c = nlc_linux_active;
    if (c && c->owner->base && port == c->owner->base + EL3_CMD && (value & 0xf800) == SetIntrEnb) {
        if (value & 0x7ff) c->desired_mask = value & 0x7ff;
        value = SetIntrEnb;
    }
    nlc_isa_write(port, value, 2);
}
static bool nlc_tc589_idle(struct netif *d)
{
    if (!d->base) return true;
    u32 status = net_read(d, EL3_STATUS, 2);
    return status == 0xffff || !(status & CmdBusy);
}
static int nlc_tc589_guard(struct nlc_linux *c)
{
    u32 s = nlc_linux_read_raw(c, EL3_STATUS, 2);
    /* AdapterFailure is the driver's (el3_interrupt resets the FIFO) */
    return s == 0xffff && !nlc_pccard_gone(c) ? -EIO : 0;
}
static int nlc_tc589_quiesce(struct nlc_linux *c)
{
    if (nlc_pccard_gone(c)) return 0;
    unsigned int ioaddr = c->owner->base;
    outw(RxDisable, ioaddr + EL3_CMD);
    outw(TxDisable, ioaddr + EL3_CMD);
    for (unsigned i = 0; i < 1000; i++) {
        if (nlc_tc589_idle(c->owner)) return 0;
        nlc_linux_delay(1);
    }
    return -EIO;
}
/* media_check keeps the WN4_MEDIA status: link beat on 10baseT. */
static void nlc_tc589_link(struct nlc_linux *c)
{
    struct el3_private *lp = netdev_priv(c->netdev);
    bool tp = lp->media_status & 0x8000;
    c->link_unknown = !tp;
    if (!tp || (lp->media_status & 0x0800)) netif_carrier_on(c->netdev); else netif_carrier_off(c->netdev);
    c->owner->speed = 10; c->owner->duplex = 0;
}
static void nlc_tc589_mask(struct nlc_linux *c, bool enable)
{
    u32 flags = irq_save();
    if (nlc_linux_read_raw(c, EL3_STATUS, 2) != 0xffff)
        nlc_linux_write_raw(c, EL3_CMD, SetIntrEnb | (enable ? c->desired_mask : 0), 2);
    irq_restore(flags);
}
/* Top half: EL3_STATUS is readable in every window. All ones: not this
 * card's (a removal; the worker's guard decides). */
static bool nlc_tc589_irq(struct netif *d)
{
    struct nlc_linux *c = d->driver_context;
    u32 status = nlc_linux_read_raw(c, EL3_STATUS, 2);
    if (status == 0xffff || !(status & IntLatch)) return false;
    nlc_tc589_mask(c, false);
    d->pending |= 1;
    return true;
}
const struct netif_driver nlc_net_3c589_cs = NLC_NATIVE_DRIVER("3c589_cs", NULL, 16, 0);
const struct nlc_port_ops nlc_3c589_cs_port = { .pio = true, .idle = nlc_tc589_idle, .isa_probe = nlc_pccard_probe,
    .isa_remove = nlc_pccard_remove, .guard = nlc_tc589_guard, .quiesce = nlc_tc589_quiesce,
    .link = nlc_tc589_link, .irq_top = nlc_tc589_irq, .irq_mask = nlc_tc589_mask };
