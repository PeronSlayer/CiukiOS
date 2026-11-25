/* Early NVIDIA MCP/nForce and nForce2, Linux v6.12 forcedeth platform port.
 * Copyright (C) 2003-2009 the forcedeth authors (vendor file retains notices).
 * CiukiOS adaptations: third_party/linux-forcedeth/PATCHES.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "net_dma.h"
#define RX_NIC_BUFSIZE 1564u
#include "net_forcedeth_hw.h"

/* IEEE MII register/bit assignments used by upstream's PHY recipes. */
#define MII_BMCR 0
#define MII_BMSR 1
#define MII_ADVERTISE 4
#define MII_LPA 5
#define MII_CTRL1000 9
#define MII_STAT1000 10
#define MII_SREVISION 0x16
#define MII_RESV1 0x17
#define MII_NCONFIG 0x1c
#define BMCR_RESET 0x8000
#define BMCR_PDOWN 0x0800
#define BMCR_ANENABLE 0x1000
#define BMCR_ANRESTART 0x0200
#define ADVERTISE_10HALF 0x0020
#define ADVERTISE_10FULL 0x0040
#define ADVERTISE_100HALF 0x0080
#define ADVERTISE_100FULL 0x0100
#define ADVERTISE_PAUSE_CAP 0x0400
#define ADVERTISE_PAUSE_ASYM 0x0800
#define ADVERTISE_1000HALF 0x0100
#define ADVERTISE_1000FULL 0x0200
#define MII_READ (-1)
#define NF_IRQS (NVREG_IRQMASK_THROUGHPUT | NVREG_IRQ_TIMER)

struct nf_state {
    unsigned phyaddr, phy_oui, phy_model, phy_rev, driver_data, gigabit;
    unsigned seed;
};
_Static_assert(sizeof(struct ring_desc) == 8, "forcedeth descriptor-v1 stride");
_Static_assert(512 + sizeof(struct nf_state) < NIC_RX_DATA, "forcedeth metadata extent");
static struct nf_state *nf_private(struct netif *d) { return (void *)(d->dma + 512); }
static struct ring_desc *nf_desc(struct netif *d, bool tx, unsigned i)
{ return (void *)(d->dma + (tx ? NIC_TX_DESC : NIC_RX_DESC) + i * sizeof(struct ring_desc)); }
static uint32_t nf_read(struct netif *d, unsigned r)
{
    uint32_t v = net_read(d, r, 4);
    if (v == UINT32_MAX) d->fault_pending = true;
    return v;
}
static void nf_write(struct netif *d, unsigned r, uint32_t v) { net_write(d, r, v, 4); }
static void nf_push(struct netif *d) { (void)nf_read(d, NvRegIrqStatus); }
static void nf_sleep(struct netif *d, unsigned ms) { d->io.sleep(d->io.cookie, ms); }
static int nf_delay(struct netif *d, unsigned us) { return d->io.delay(d->io.cookie, us); }
static int nf_wait(struct netif *d, unsigned r, uint32_t mask, uint32_t want,
                   unsigned step, unsigned limit)
{
    uint64_t end = d->io.now(d->io.cookie) + (limit + 999) / 1000;
    nf_push(d);
    for (unsigned elapsed = 0; elapsed <= limit; elapsed += step) {
        if (nf_delay(d, step)) return -110;
        uint32_t v = nf_read(d, r);
        if (d->fault_pending) return -5;
        if ((v & mask) == want) return 0;
        if (net_expired(d, end)) break;
        /* Keep long hardware waits schedulable with interrupts enabled. */
        if (elapsed && !(elapsed % 1000)) nf_sleep(d, 1);
    }
    return -110;
}
static int nf_mii_rw(struct netif *d, int address, int reg, int value)
{
    nf_write(d, NvRegMIIStatus, NVREG_MIISTAT_MASK_RW);
    if (nf_read(d, NvRegMIIControl) & NVREG_MIICTL_INUSE) {
        nf_write(d, NvRegMIIControl, NVREG_MIICTL_INUSE);
        if (nf_delay(d, NV_MIIBUSY_DELAY)) goto failed;
    }
    unsigned command = ((unsigned)address << NVREG_MIICTL_ADDRSHIFT) | (unsigned)reg;
    if (value != MII_READ) {
        nf_write(d, NvRegMIIData, (uint16_t)value); command |= NVREG_MIICTL_WRITE;
    }
    nf_write(d, NvRegMIIControl, command);
    if (nf_wait(d, NvRegMIIControl, NVREG_MIICTL_INUSE, 0, NV_MIIPHY_DELAY, NV_MIIPHY_DELAYMAX)) goto failed;
    if (value != MII_READ) return d->fault_pending ? -1 : 0;
    if (nf_read(d, NvRegMIIStatus) & NVREG_MIISTAT_ERROR) {
        if (reg != 2 && reg != 3) d->fault_pending = true;
        return -1; /* absent PHY IDs are normal during scan */
    }
    value = nf_read(d, NvRegMIIData) & 0xffff;
    return d->fault_pending ? -1 : value;
failed:
    d->fault_pending = true; return -1;
}
#include "net_forcedeth_phy.h"

static bool nf_match(const struct pci_func *p)
{
    return p->vendor == 0x10de && (p->device == 0x01c3 || p->device == 0x0066) &&
           p->class_code == 2 && !p->subclass;
}
static bool nf_idle(struct netif *d)
{
    uint32_t tx = nf_read(d, NvRegTransmitterControl), rx = nf_read(d, NvRegReceiverControl);
    uint32_t ts = nf_read(d, NvRegTransmitterStatus), rs = nf_read(d, NvRegReceiverStatus);
    return !d->fault_pending && !(tx & NVREG_XMITCTL_START) && !(rx & NVREG_RCVCTL_START) &&
           !(ts & NVREG_XMITSTAT_BUSY) && !(rs & NVREG_RCVSTAT_BUSY);
}
static void nf_irq_enable(struct netif *d, bool on)
{ nf_write(d, NvRegIrqMask, on ? NF_IRQS : 0); nf_push(d); }
static bool nf_interrupt(struct netif *d)
{
    uint32_t s = nf_read(d, NvRegIrqStatus);
    if (s == UINT32_MAX) { nf_irq_enable(d, false); return true; }
    if (!(s & NVREG_IRQSTAT_MASK)) return false;
    nf_irq_enable(d, false);
    d->pending |= s & NVREG_IRQSTAT_MASK;
    nf_write(d, NvRegIrqStatus, s & NVREG_IRQSTAT_MASK);
    return true;
}
static int nf_stop_engine(struct netif *d, bool tx)
{
    unsigned ctl = tx ? NvRegTransmitterControl : NvRegReceiverControl;
    unsigned status = tx ? NvRegTransmitterStatus : NvRegReceiverStatus;
    nf_write(d, ctl, nf_read(d, ctl) & ~1u);
    int e = nf_wait(d, status, 1, 0, 10, 500000);
    if (e) return e;
    if (nf_delay(d, 100)) return -110;
    if (tx) nf_write(d, NvRegTransmitPoll, nf_read(d, NvRegTransmitPoll) & NVREG_TRANSMITPOLL_MAC_ADDR_REV);
    else nf_write(d, NvRegLinkSpeed, 0);
    return d->fault_pending ? -5 : 0;
}
static void nf_start_rx(struct netif *d)
{
    nf_write(d, NvRegLinkSpeed, d->media_control); nf_push(d);
    nf_write(d, NvRegReceiverControl, NVREG_RCVCTL_START); nf_push(d);
}
static int nf_reset(struct netif *d)
{
    nf_write(d, NvRegTxRxControl, NVREG_TXRXCTL_BIT2 | NVREG_TXRXCTL_RESET); nf_push(d);
    if (nf_delay(d, NV_TXRX_RESET_DELAY)) return -110;
    nf_write(d, NvRegTxRxControl, NVREG_TXRXCTL_BIT2); nf_push(d);
    return d->fault_pending || (nf_read(d, NvRegTxRxControl) & NVREG_TXRXCTL_RESET) ? -5 : 0;
}
static bool nf_mac_valid(const uint8_t *mac)
{
    unsigned v = 0; for (unsigned i = 0; i < 6; i++) v |= mac[i];
    return v && !(mac[0] & 1);
}
static void nf_mac_write(struct netif *d, bool firmware)
{
    const uint8_t *a = d->address;
    uint32_t lo, hi;
    if (firmware) {
        lo = (uint32_t)a[2] << 24 | (uint32_t)a[3] << 16 | (uint32_t)a[4] << 8 | a[5];
        hi = (uint32_t)a[0] << 8 | a[1];
    } else {
        lo = (uint32_t)a[3] << 24 | (uint32_t)a[2] << 16 | (uint32_t)a[1] << 8 | a[0];
        hi = (uint32_t)a[5] << 8 | a[4];
    }
    nf_write(d, NvRegMacAddrA, lo); nf_write(d, NvRegMacAddrB, hi);
    uint32_t poll = nf_read(d, NvRegTransmitPoll);
    nf_write(d, NvRegTransmitPoll, firmware ? poll & ~NVREG_TRANSMITPOLL_MAC_ADDR_REV : poll | NVREG_TRANSMITPOLL_MAC_ADDR_REV);
}
static int nf_filter(struct netif *d, bool promisc, bool restart)
{
    bool was_running = restart && (nf_read(d, NvRegReceiverControl) & NVREG_RCVCTL_START);
    if (restart) { int e = nf_stop_engine(d, false); if (e) return e; }
    uint32_t flags = nf_read(d, NvRegPacketFilterFlags) & NVREG_PFF_PAUSE_RX;
    /* netif has no multicast list: Linux IFF_ALLMULTI encoding. */
    nf_write(d, NvRegMulticastAddrA, NVREG_MCASTADDRA_FORCE);
    nf_write(d, NvRegMulticastAddrB, 0);
    nf_write(d, NvRegMulticastMaskA, 0); nf_write(d, NvRegMulticastMaskB, 0);
    nf_write(d, NvRegPacketFilterFlags, flags | NVREG_PFF_ALWAYS | (promisc ? NVREG_PFF_PROMISC : NVREG_PFF_MYADDR));
    if (was_running) nf_start_rx(d);
    return d->fault_pending ? -5 : 0;
}
static int nf_promiscuous(struct netif *d, bool on) { return nf_filter(d, on, true); }

static enum net_link nf_link(struct netif *d)
{
    struct nf_state *np = nf_private(d);
    int status = nf_mii_rw(d, d->phy, MII_BMSR, MII_READ);
    if (status < 0) goto failed;
    status = nf_mii_rw(d, d->phy, MII_BMSR, MII_READ); /* latch-low */
    if (status < 0 || status == 0xffff) goto failed;
    bool up = (status & 0x24) == 0x24;
    unsigned speed = 10, full = 0;
    int adv = 0, lpa = 0;
    if (up) {
        adv = nf_mii_rw(d, d->phy, MII_ADVERTISE, MII_READ);
        lpa = nf_mii_rw(d, d->phy, MII_LPA, MII_READ);
        if (adv < 0 || lpa < 0 || adv == 0xffff || lpa == 0xffff) goto failed;
        unsigned both = adv & lpa;
        if (both & 0x100) { speed = 100; full = 1; }
        else if (both & 0x80) speed = 100;
        else if (both & 0x40) full = 1;
        if (np->gigabit) {
            int ctl = nf_mii_rw(d, d->phy, MII_CTRL1000, MII_READ);
            int peer = nf_mii_rw(d, d->phy, MII_STAT1000, MII_READ);
            if (ctl < 0 || peer < 0 || ctl == 0xffff || peer == 0xffff) goto failed;
            if ((ctl & 0x200) && (peer & 0x800)) { speed = 1000; full = 1; }
        }
    }
    uint32_t ls = NVREG_LINKSPEED_FORCE | (speed == 1000 ? 50 : speed == 100 ? 100 : 1000);
    uint32_t flags = nf_read(d, NvRegPacketFilterFlags) & ~NVREG_PFF_PAUSE_RX;
    /* nv_update_linkspeed's RX branch of pause resolution. Early chips
     * cannot transmit pause. CAP alone requires peer CAP; receiving pause
     * from an ASYM-only peer also requires local ASYM advertisement. */
    unsigned local_pause = adv & (ADVERTISE_PAUSE_CAP | ADVERTISE_PAUSE_ASYM);
    unsigned peer_pause = lpa & (ADVERTISE_PAUSE_CAP | ADVERTISE_PAUSE_ASYM);
    bool pause_rx = (local_pause & ADVERTISE_PAUSE_CAP) &&
        ((peer_pause & ADVERTISE_PAUSE_CAP) ||
         (local_pause == (ADVERTISE_PAUSE_CAP | ADVERTISE_PAUSE_ASYM) && peer_pause == ADVERTISE_PAUSE_ASYM));
    if (up && full && pause_rx)
        flags |= NVREG_PFF_PAUSE_RX;
    if (d->media_control != ls || d->duplex != (full ? 2u : 1u) ||
        nf_read(d, NvRegPacketFilterFlags) != flags) {
        bool tx = nf_read(d, NvRegTransmitterControl) & 1, rx = nf_read(d, NvRegReceiverControl) & 1;
        if (tx && nf_stop_engine(d, true)) goto failed;
        if (rx && nf_stop_engine(d, false)) goto failed;
        if (np->gigabit) {
            uint32_t slot = nf_read(d, NvRegSlotTime) & ~0x3ff00u;
            nf_write(d, NvRegSlotTime, slot | (speed == 1000 ? NVREG_SLOTTIME_1000_FULL : NVREG_SLOTTIME_10_100_FULL));
        }
        uint32_t phy = nf_read(d, NvRegPhyInterface) & ~(PHY_HALF | PHY_100 | PHY_1000);
        phy |= (full ? 0 : PHY_HALF) | (speed == 100 ? PHY_100 : speed == 1000 ? PHY_1000 : 0);
        nf_write(d, NvRegPhyInterface, phy);
        nf_write(d, NvRegTxDeferral, phy & PHY_RGMII ?
                 (speed == 1000 ? NVREG_TX_DEFERRAL_RGMII_1000 : NVREG_TX_DEFERRAL_RGMII_10_100) : NVREG_TX_DEFERRAL_DEFAULT);
        nf_write(d, NvRegTxWatermark, NVREG_TX_WM_DESC1_DEFAULT);
        nf_write(d, NvRegMisc1, NVREG_MISC1_FORCE | (full ? 0 : NVREG_MISC1_HD)); nf_push(d);
        d->media_control = ls; d->speed = up ? speed : 0; d->duplex = full ? 2 : 1;
        nf_write(d, NvRegLinkSpeed, ls); nf_push(d);
        nf_write(d, NvRegPacketFilterFlags, flags);
        if (tx) { nf_write(d, NvRegTransmitterControl, 1); nf_push(d); }
        if (rx && up) nf_start_rx(d);
    }
    /* A down/up transition with unchanged negotiated media also restarts RX. */
    if (!up && (nf_read(d, NvRegReceiverControl) & 1) && nf_stop_engine(d, false)) goto failed;
    if (up && d->running && !(nf_read(d, NvRegReceiverControl) & 1)) nf_start_rx(d);
    if (d->fault_pending) goto failed;
    d->speed = up ? speed : 0;
    return up ? NET_LINK_UP : NET_LINK_DOWN;
failed:
    d->fault_pending = true; return NET_LINK_UNKNOWN;
}
static int nf_init(struct netif *d)
{
    nf_irq_enable(d, false);
    nf_write(d, NvRegWakeUpFlags, 0);
    if (!nf_idle(d)) return -5;
    /* Stop restores reversed firmware order. A resume uses the retained MAC
     * even if the device lost all MAC registers/its workaround bit. */
    if (!nf_mac_valid(d->address)) {
        uint32_t a = nf_read(d, NvRegMacAddrA), b = nf_read(d, NvRegMacAddrB);
        if (nf_read(d, NvRegTransmitPoll) & NVREG_TRANSMITPOLL_MAC_ADDR_REV) {
            for (unsigned i = 0; i < 4; i++) d->address[i] = a >> (i * 8);
            d->address[4] = b; d->address[5] = b >> 8;
        } else {
            d->address[0] = b >> 8; d->address[1] = b;
            for (unsigned i = 0; i < 4; i++) d->address[2 + i] = a >> ((3 - i) * 8);
        }
    }
    if (d->fault_pending || !nf_mac_valid(d->address)) return -5;
    nf_mac_write(d, false);
    struct nf_state *np = nf_private(d); memset(np, 0, sizeof(*np));
    d->phy = 0xff;
    np->driver_data = DEV_NEED_TIMERIRQ | DEV_NEED_LINKTIMER;
    np->seed = (unsigned)d->io.now(d->io.cookie) ^ ((unsigned)d->address[4] << 8) ^ d->address[5];
    for (unsigned i = 1; i <= 32; i++) {
        unsigned address = i & 31;
        int id1 = nf_mii_rw(d, address, 2, MII_READ);
        if (d->fault_pending) return -110;
        if (id1 < 0 || id1 == 0xffff) continue;
        int id2 = nf_mii_rw(d, address, 3, MII_READ);
        if (d->fault_pending) return -110;
        if (id2 < 0 || id2 == 0xffff || (!id1 && !id2)) continue;
        np->phyaddr = address; d->phy = address;
        np->phy_model = id2 & PHYID2_MODEL_MASK;
        np->phy_oui = ((id1 & PHYID1_OUI_MASK) << PHYID1_OUI_SHFT) | ((id2 & PHYID2_OUI_MASK) >> PHYID2_OUI_SHFT);
        if (np->phy_oui == PHY_OUI_REALTEK2) np->phy_oui = PHY_OUI_REALTEK;
        if (np->phy_oui == PHY_OUI_REALTEK && np->phy_model == PHY_MODEL_REALTEK_8211)
            np->phy_rev = nf_mii_rw(d, address, MII_RESV1, MII_READ) & PHY_REV_MASK;
        if (nf_phy_init(d) || d->fault_pending) return -5;
        break;
    }
    if (d->phy == 0xff) return -19;
    /* nv_probe's warm-reboot TX-pause recovery, while PCI mastering is off.
     * nv_open then brings a firmware-powered-down PHY back up. */
    nf_write(d, NvRegPacketFilterFlags, nf_read(d, NvRegPacketFilterFlags) & ~NVREG_PFF_PAUSE_RX);
    nf_write(d, NvRegTransmitterControl, nf_read(d, NvRegTransmitterControl) | NVREG_XMITCTL_START);
    nf_push(d);
    int recover = nf_stop_engine(d, true); if (recover) return recover;
    int bmcr = nf_mii_rw(d, d->phy, MII_BMCR, MII_READ);
    if (bmcr < 0 || nf_mii_rw(d, d->phy, MII_BMCR, bmcr & ~BMCR_PDOWN)) return -5;
    /* nv_open ordering: controls off, rings ready, reset, bases, setup. */
    nf_write(d, NvRegPacketFilterFlags, 0);
    nf_write(d, NvRegTransmitterControl, 0); nf_write(d, NvRegReceiverControl, 0);
    nf_write(d, NvRegAdapterControl, 0);
    (void)net_take_pending(d);
    d->rx_head = d->tx_head = 0; memset(d->tx_used, 0, sizeof(d->tx_used));
    for (unsigned i = 0; i < NIC_RX_COUNT; i++) {
        struct ring_desc *r = nf_desc(d, false, i);
        r->buf = nic_buffer_phys(d, false, i); r->flaglen = RX_NIC_BUFSIZE | NV_RX_AVAIL;
    }
    for (unsigned i = 0; i < NIC_TX_COUNT; i++) {
        struct ring_desc *t = nf_desc(d, true, i); t->buf = nic_buffer_phys(d, true, i); t->flaglen = 0;
    }
    nf_write(d, NvRegLinkSpeed, 0);
    nf_write(d, NvRegTransmitPoll, NVREG_TRANSMITPOLL_MAC_ADDR_REV);
    int e = nf_reset(d); if (e) return e;
    nf_write(d, NvRegUnknownSetupReg6, 0); net_dma_barrier();
    nf_write(d, NvRegRxRingPhysAddr, d->dma_phys + NIC_RX_DESC);
    nf_write(d, NvRegTxRingPhysAddr, d->dma_phys + NIC_TX_DESC);
    nf_write(d, NvRegRingSizes, ((NIC_RX_COUNT - 1) << 16) | (NIC_TX_COUNT - 1));
    d->media_control = NVREG_LINKSPEED_FORCE | NVREG_LINKSPEED_10;
    d->speed = 0; d->duplex = 1;
    nf_write(d, NvRegLinkSpeed, d->media_control);
    nf_write(d, NvRegTxWatermark, NVREG_TX_WM_DESC1_DEFAULT);
    nf_write(d, NvRegTxRxControl, 0); nf_push(d);
    nf_write(d, NvRegTxRxControl, NVREG_TXRXCTL_BIT1);
    e = nf_wait(d, NvRegUnknownSetupReg5, NVREG_UNKSETUP5_BIT31, NVREG_UNKSETUP5_BIT31, NV_SETUP5_DELAY, NV_SETUP5_DELAYMAX);
    if (e) return e;
    nf_write(d, NvRegMIIMask, 0); nf_write(d, NvRegIrqStatus, NVREG_IRQSTAT_MASK);
    nf_write(d, NvRegMIIStatus, NVREG_MIISTAT_MASK_ALL);
    nf_write(d, NvRegMisc1, NVREG_MISC1_FORCE | NVREG_MISC1_HD);
    nf_write(d, NvRegTransmitterStatus, nf_read(d, NvRegTransmitterStatus));
    nf_write(d, NvRegPacketFilterFlags, NVREG_PFF_ALWAYS);
    nf_write(d, NvRegOffloadConfig, RX_NIC_BUFSIZE);
    nf_write(d, NvRegReceiverStatus, nf_read(d, NvRegReceiverStatus));
    nf_write(d, NvRegSlotTime, NVREG_SLOTTIME_DEFAULT | (np->seed & NVREG_SLOTTIME_MASK));
    nf_write(d, NvRegTxDeferral, NVREG_TX_DEFERRAL_DEFAULT);
    nf_write(d, NvRegRxDeferral, NVREG_RX_DEFERRAL_DEFAULT);
    nf_write(d, NvRegPollingInterval, NVREG_POLL_DEFAULT_THROUGHPUT);
    nf_write(d, NvRegUnknownSetupReg6, NVREG_UNKSETUP6_VAL);
    nf_write(d, NvRegAdapterControl, (d->phy << 24) | NVREG_ADAPTCTL_PHYVALID | NVREG_ADAPTCTL_RUNNING);
    nf_write(d, NvRegMIISpeed, NVREG_MIISPEED_BIT8 | NVREG_MIIDELAY);
    nf_write(d, NvRegMIIMask, NVREG_MII_LINKCHANGE);
    uint32_t power = nf_read(d, NvRegPowerState);
    nf_write(d, NvRegPowerState, power | NVREG_POWERSTATE_POWEREDUP); nf_push(d);
    if (nf_delay(d, 10)) return -110;
    nf_write(d, NvRegPowerState, nf_read(d, NvRegPowerState) | NVREG_POWERSTATE_VALID);
    nf_write(d, NvRegMIIStatus, NVREG_MIISTAT_MASK_ALL); nf_write(d, NvRegIrqStatus, NVREG_IRQSTAT_MASK);
    return nf_filter(d, d->promiscuous, false);
}
static int nf_start(struct netif *d)
{
    d->media_control = 0; /* force a MAC update even at 10 half */
    enum net_link link = nf_link(d);
    if (link == NET_LINK_UNKNOWN) return -5;
    net_dma_barrier();
    if (link == NET_LINK_UP) nf_start_rx(d);
    nf_write(d, NvRegTransmitterControl, NVREG_XMITCTL_START); nf_push(d);
    return d->fault_pending ? -5 : 0;
}
static int nf_stop(struct netif *d)
{
    nf_irq_enable(d, false);
    /* These two IDs have no TX-pause capability; disable RX pause too. */
    nf_write(d, NvRegPacketFilterFlags, nf_read(d, NvRegPacketFilterFlags) & ~NVREG_PFF_PAUSE_RX);
    int e = nf_stop_engine(d, false); if (e) return e;
    e = nf_stop_engine(d, true); if (e) return e;
    e = nf_reset(d); if (e || !nf_idle(d)) return e ? e : -5;
    nf_write(d, NvRegMIIMask, 0); nf_write(d, NvRegIrqStatus, NVREG_IRQSTAT_MASK);
    nf_write(d, NvRegRxRingPhysAddr, 0); nf_write(d, NvRegTxRingPhysAddr, 0);
    /* nv_restore_phy: return RTL8201 crossover detection to firmware mode. */
    struct nf_state *np = nf_private(d);
    if (d->phy != 0xff && np->phy_oui == PHY_OUI_REALTEK && np->phy_model == PHY_MODEL_REALTEK_8201) {
        if (nf_mii_rw(d, d->phy, PHY_REALTEK_INIT_REG1, PHY_REALTEK_INIT3)) return -5;
        int v = nf_mii_rw(d, d->phy, PHY_REALTEK_INIT_REG2, MII_READ);
        if (v < 0 || nf_mii_rw(d, d->phy, PHY_REALTEK_INIT_REG2, (v & ~PHY_REALTEK_INIT_MSK1) | PHY_REALTEK_INIT8) ||
            nf_mii_rw(d, d->phy, PHY_REALTEK_INIT_REG1, PHY_REALTEK_INIT1)) return -5;
        v = nf_mii_rw(d, d->phy, MII_BMCR, MII_READ);
        if (v < 0 || nf_mii_rw(d, d->phy, MII_BMCR, v | BMCR_ANRESTART | BMCR_ANENABLE)) return -5;
    }
    if (nf_mac_valid(d->address)) nf_mac_write(d, true);
    return d->fault_pending ? -5 : 0;
}
static int nf_transmit(struct netif *d, const uint8_t *data, unsigned length)
{
    unsigned i = d->tx_head;
    if (d->tx_used[i]) return -16;
    struct ring_desc *t = nf_desc(d, true, i);
    if (t->buf != nic_buffer_phys(d, true, i) || (t->flaglen & NV_TX_VALID)) return -5;
    length = nic_tx_copy(d, i, data, length);
    net_dma_barrier();
    *(volatile uint32_t *)&t->flaglen = NV_TX_VALID | NV_TX_LASTPACKET | (length - 1);
    net_dma_barrier(); nf_write(d, NvRegTxRxControl, NVREG_TXRXCTL_KICK);
    d->tx_head = (i + 1) % NIC_TX_COUNT;
    return d->fault_pending ? -5 : 0;
}
static int nf_reseed(struct netif *d)
{
    struct nf_state *np = nf_private(d); np->seed = np->seed * 1664525u + 1013904223u;
    uint32_t slot = (nf_read(d, NvRegSlotTime) & ~NVREG_SLOTTIME_MASK) | (np->seed & NVREG_SLOTTIME_MASK);
    bool tx = nf_read(d, NvRegTransmitterControl) & 1, rx = nf_read(d, NvRegReceiverControl) & 1;
    if (tx && nf_stop_engine(d, true)) return -5;
    if (nf_stop_engine(d, false)) return -5;
    nf_write(d, NvRegSlotTime, slot);
    if (tx) { nf_write(d, NvRegTransmitterControl, 1); nf_push(d); }
    if (rx) nf_start_rx(d);
    return d->fault_pending ? -5 : 0;
}
/* nv_getlen: the descriptor ERROR4 length workaround, with bounded parsing. */
static int nf_getlen(const uint8_t *p, unsigned len)
{
    if (len < 14) return -1;
    unsigned proto = (unsigned)p[12] << 8 | p[13], header = 14;
    if (proto == 0x8100) {
        if (len < 18) return -1;
        proto = (unsigned)p[16] << 8 | p[17];
        header = 4; /* Linux v6.12 nv_getlen uses VLAN_HLEN here. */
    }
    if (proto > 1500) return (int)len;
    proto += header;
    if (len > 60) return len >= proto ? (int)proto : -1;
    return proto > 60 ? -1 : (int)len;
}
static int nf_poll(struct netif *d, uint8_t *out)
{
    uint32_t status = nf_read(d, NvRegIrqStatus), causes = status | net_take_pending(d);
    nf_write(d, NvRegIrqStatus, status & NVREG_IRQSTAT_MASK);
    if (d->fault_pending || (causes & NVREG_IRQ_RECOVER_ERROR)) return -5;
    if (causes & NVREG_IRQ_LINK) {
        nf_write(d, NvRegMIIStatus, NVREG_MIISTAT_LINKCHANGE);
        d->link_deadline = d->io.now(d->io.cookie);
    }
    net_dma_barrier();
    for (unsigned i = 0; i < NIC_TX_COUNT; i++) if (d->tx_used[i]) {
        struct ring_desc *t = nf_desc(d, true, i);
        uint32_t flags = *(volatile uint32_t *)&t->flaglen;
        if (t->buf != nic_buffer_phys(d, true, i)) return -5;
        if (!(flags & NV_TX_VALID)) {
            if (!(flags & NV_TX_LASTPACKET)) return -5;
            if ((flags & (NV_TX_ERROR | NV_TX_RETRYERROR)) == (NV_TX_ERROR | NV_TX_RETRYERROR) &&
                !(flags & NV_TX_RETRYCOUNT_MASK) && nf_reseed(d)) return -5;
            net_tx_complete(d, i, !(flags & NV_TX_ERROR));
        } else if (net_expired(d, d->tx_deadline[i])) { d->stats.tx_errors++; return -110; }
    }
    struct ring_desc *r = nf_desc(d, false, d->rx_head);
    uint32_t flags = *(volatile uint32_t *)&r->flaglen;
    if (r->buf != nic_buffer_phys(d, false, d->rx_head)) { d->stats.rx_errors++; return -5; }
    if (flags & NV_RX_AVAIL) return 0;
    /* Ownership must be observed before the compiler reads DMA payload. */
    net_dma_barrier();
    unsigned len = flags & LEN_MASK_V1;
    bool good = flags & NV_RX_DESCRIPTORVALID;
    uint8_t *data = nic_buffer(d, false, d->rx_head);
    if (len > RX_NIC_BUFSIZE) { d->stats.rx_errors++; return -5; }
    if (flags & NV_RX_ERROR) {
        if ((flags & NV_RX_ERROR_MASK) == NV_RX_ERROR4) {
            int fixed = nf_getlen(data, len); if (fixed < 0) good = false; else len = (unsigned)fixed;
        } else if ((flags & NV_RX_ERROR_MASK) == NV_RX_FRAMINGERR) {
            if (flags & NV_RX_SUBTRACT1) { if (len) len--; else good = false; }
        } else good = false;
    }
    if (len < 14 || len > NET_FRAME_MAX) good = false;
    if (good) memcpy(out, data, len); else d->stats.rx_errors++;
    net_dma_barrier(); *(volatile uint32_t *)&r->flaglen = RX_NIC_BUFSIZE | NV_RX_AVAIL;
    net_dma_barrier(); d->rx_head = (d->rx_head + 1) % NIC_RX_COUNT;
    return good ? (int)len : 0;
}
const struct netif_driver net_forcedeth = {
    "forcedeth", nf_match, 4096, 0, NIC_DMA_PAGES, nf_idle, nf_init, nf_start, nf_stop,
    nf_transmit, nf_poll, nf_link, nic_mac, nf_interrupt, nf_irq_enable, nf_promiscuous
};
