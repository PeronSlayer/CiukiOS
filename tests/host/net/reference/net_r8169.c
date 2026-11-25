/* Frozen translated reference for differential host models only.
 * Production compiles the whole upstream units through netlinux. */
/* SPDX-License-Identifier: GPL-2.0-only
 * Linux v6.12 r8169 early PCI/first PCIe path, adapted to the netif seam.
 * Copyright (c) 2002 ShuChen; (c) 2003-2007 Francois Romieu and contributors.
 * MAC 01/TBI: Linux v2.6.20-rc7 r8169.c, blob
 * 577babd4c9386559001b725e030f9b56b878a894 (see PATCHES.md).
 * Source mapping and all adaptations: third_party/linux-r8169-6.12/PATCHES.md. */
#include "../../../../src/kernel/drivers/net_dma.h"
#include <ciuki/cpu.h>

#define R69_IRQS 0x807fu
#define R69_EOR (1u << 30)
#define R69_FS (1u << 29)
#define R69_LS (1u << 28)
#define R69_RX_ERROR (1u << 21)
#define R69_TX_ERROR (1u << 23)
#define R69_RX_SIZE 1536u
/* Exact pre-8125 prefix of rtl8169_counters. The rest of the first DMA
 * page is unused by nic_desc_at/nic_buffer; no extra allocation is needed. */
struct r69_counters {
    uint64_t tx_packets, rx_packets, tx_errors;
    uint32_t rx_errors;
    uint16_t rx_missed, align_errors;
    uint32_t tx_one_collision, tx_multi_collision;
    uint64_t rx_unicast, rx_broadcast;
    uint32_t rx_multicast;
    uint16_t tx_aborted, tx_underrun;
};
struct r69_state {
    struct r69_counters previous;
    uint64_t hw_errors, descriptor_errors, reported_errors;
    uint64_t tally_deadline, recovery_deadline;
    bool tally_pending, tally_valid, recovered, tbi;
};
#define R69_TALLY 512u
#define R69_STATE 640u
_Static_assert(sizeof(struct r69_counters) == 64, "early tally DMA size");
_Static_assert(offsetof(struct r69_counters, rx_missed) == 28, "tally missed offset");
_Static_assert(offsetof(struct r69_counters, tx_aborted) == 60, "tally abort offset");
_Static_assert(NIC_TX_DESC + NIC_TX_COUNT * 16 <= R69_TALLY, "tally after rings");
_Static_assert(R69_TALLY + sizeof(struct r69_counters) <= R69_STATE, "tally before state");
_Static_assert(R69_STATE + sizeof(struct r69_state) <= NIC_RX_DATA, "state before buffers");
static struct r69_state *r69_state(struct netif *d)
{ return (struct r69_state *)(d->dma + R69_STATE); }
static void r69_merge_tx_errors(struct netif *d)
{
    struct r69_state *p = r69_state(d);
    uint64_t errors = p->hw_errors > p->descriptor_errors ? p->hw_errors : p->descriptor_errors;
    d->stats.tx_errors += errors - p->reported_errors; p->reported_errors = errors;
}
static int r69_tally_begin(struct netif *d)
{
    unsigned cmd = net_read(d, 0x37, 1);
    if (cmd == 0xff || !(cmd & 8)) return -5;
    net_write(d, 0x14, 0, 4); (void)net_read(d, 0x37, 1);
    net_write(d, 0x10, d->dma_phys + R69_TALLY, 4);
    net_dma_barrier(); net_write(d, 0x10, (d->dma_phys + R69_TALLY) | 8, 4);
    r69_state(d)->tally_pending = true;
    r69_state(d)->tally_deadline = d->io.now(d->io.cookie) + 10;
    return 0;
}
static int r69_tally_finish(struct netif *d, bool baseline)
{
    uint32_t command = net_read(d, 0x10, 4);
    if ((command & ~9u) != d->dma_phys + R69_TALLY || net_read(d, 0x14, 4)) return -5;
    if (command & 9) return 1;
    net_dma_barrier();
    struct r69_state *p = r69_state(d);
    struct r69_counters current;
    memcpy(&current, d->dma + R69_TALLY, sizeof(current));
    if (!baseline && p->tally_valid) {
        p->hw_errors += current.tx_errors - p->previous.tx_errors;
        unsigned missed = (uint16_t)(current.rx_missed - p->previous.rx_missed);
        d->stats.rx_dropped += missed; d->stats.rx_errors += missed;
        r69_merge_tx_errors(d);
    }
    p->previous = current; p->tally_pending = false; p->tally_valid = true;
    p->tally_deadline = d->io.now(d->io.cookie) + 1000;
    return 0;
}
static int r69_tally_sync(struct netif *d, bool baseline)
{
    int e = 0;
    if (!r69_state(d)->tally_pending) e = r69_tally_begin(d);
    if (e) return e;
    for (unsigned i = 0; i < 1000; i++) {
        if (d->io.delay(d->io.cookie, 10)) return -110;
        e = r69_tally_finish(d, baseline); if (e <= 0) return e;
    }
    return -110;
}
static int r69_tally_poll(struct netif *d)
{
    struct r69_state *p = r69_state(d);
    if (p->tally_pending) {
        int e = r69_tally_finish(d, false);
        if (e <= 0) return e;
        return net_expired(d, p->tally_deadline) ? -110 : 0;
    }
    return net_expired(d, p->tally_deadline) ? r69_tally_begin(d) : 0;
}
struct r69_phy_reg { uint16_t reg, val; };
#include "../../../../src/kernel/drivers/net_r8169_phy.inc"

static bool r69_match(const struct pci_func *p)
{
    if (p->class_code != 2 || p->subclass) return false;
    return (p->vendor == 0x10ec && (p->device == 0x8169 || p->device == 0x8167 || p->device == 0x8129 || p->device == 0x8168)) ||
        (p->vendor == 0x10ff && p->device == 0x8168) ||
        (p->vendor == 0x0001 && p->device == 0x8168 && p->sub_device == 0x2410) ||
        (p->vendor == 0x1186 && (p->device == 0x4300 || p->device == 0x4302)) ||
        (p->vendor == 0x1259 && p->device == 0xc107) ||
        (p->vendor == 0x16ec && p->device == 0x0116) ||
        (p->vendor == 0x1737 && p->device == 0x1032 && p->sub_device == 0x0024);
}
static unsigned r69_version(uint32_t config)
{
    unsigned xid = (config >> 20) & 0xfcf;
    static const uint16_t ids[] = {0x008, 0x040, 0x100, 0x180, 0x980};
    for (unsigned i = 0; i < ARRAY_SIZE(ids); i++) if ((xid & 0xfc8) == ids[i]) return i + 2;
    /* Historical MAC 01 only: never use the old unknown-chip catch-all. */
    if (!(xid & 0xfc8)) return 1;
    /* Exact first-PCIe match retained in the v6.12 donor's comment. */
    if ((xid & 0x7c8) == 0x300) return 11;
    return 0;
}
static unsigned r69_irq_mask(struct netif *d)
{ return d->media_control == 11 ? R69_IRQS & ~0x8000u : R69_IRQS; }
static bool r69_idle(struct netif *d)
{
    unsigned c = net_read(d, 0x37, 1);
    return c != 0xff && !(c & 0x1c);
}
static void r69_irq_enable(struct netif *d, bool on)
{ net_write(d, 0x3c, on ? r69_irq_mask(d) : 0, 2); }
static bool r69_interrupt(struct netif *d)
{
    unsigned s = net_read(d, 0x3e, 2);
    if (s == 0xffff) { r69_irq_enable(d, false); d->fault_pending = true; return true; }
    unsigned mask = r69_irq_mask(d);
    if (!(s & mask)) return false;
    r69_irq_enable(d, false); d->pending |= s & mask;
    net_write(d, 0x3e, s & mask, 2); return true;
}
static int r69_reset(struct netif *d)
{
    net_write(d, 0x37, 0x10, 1);
    for (unsigned i = 0; i < 100; i++) {
        if (d->io.delay(d->io.cookie, 100)) return -110;
        unsigned c = net_read(d, 0x37, 1);
        if (c == 0xff) return -5;
        if (!(c & 0x10)) return r69_idle(d) ? 0 : -5;
    }
    return -110;
}
/* r8169_mdio_{read,write}: poll every 25 us, 20 attempts, then the mandatory
 * 20 us command spacing. Unlike Linux's void write, propagate every failure. */
static int r69_mdio(struct netif *d, unsigned reg, bool write, uint16_t *value)
{
    net_write(d, 0x60, (write ? NIC_OWN : 0) | ((reg & 31) << 16) | (write ? *value : 0), 4);
    int err = -110;
    for (unsigned i = 0; i < 20; i++) {
        if (d->io.delay(d->io.cookie, 25)) break;
        uint32_t v = net_read(d, 0x60, 4);
        if (v == UINT32_MAX) { err = -5; break; }
        if (!!(v & NIC_OWN) != write) { if (!write) *value = v; err = 0; break; }
    }
    if (d->io.delay(d->io.cookie, 20)) return -110;
    return err;
}
static int r69_phy_write(struct netif *d, unsigned reg, uint16_t value)
{ return r69_mdio(d, reg, true, &value); }
static int r69_phy_paged(struct netif *d, unsigned page, unsigned reg, uint16_t value)
{
    uint16_t old;
    int e = r69_mdio(d, 31, false, &old); if (e) return e;
    e = r69_phy_write(d, 31, page);
    if (!e) e = r69_phy_write(d, reg, value);
    int restore = r69_phy_write(d, 31, old); return e ? e : restore;
}
static int r69_pci_byte(struct netif *d, unsigned reg, unsigned value)
{
    uint32_t f = irq_save();
    d->io.write(d->io.cookie, 0xcf8, 0x80000000u | (uint32_t)d->pci.bus << 16 |
        (uint32_t)d->pci.dev << 11 | (uint32_t)d->pci.fn << 8 | (reg & ~3u), 4);
    d->io.write(d->io.cookie, 0xcfc + (reg & 3), value, 1);
    unsigned read = d->io.read(d->io.cookie, 0xcfc + (reg & 3), 1);
    irq_restore(f); return read == value ? 0 : -5;
}
static unsigned r69_pci_read(struct netif *d, unsigned reg, unsigned width)
{
    uint32_t f = irq_save();
    d->io.write(d->io.cookie, 0xcf8, 0x80000000u | (uint32_t)d->pci.bus << 16 |
        (uint32_t)d->pci.dev << 11 | (uint32_t)d->pci.fn << 8 | (reg & ~3u), 4);
    unsigned value = d->io.read(d->io.cookie, 0xcfc + (reg & 3), width);
    irq_restore(f); return value;
}
static int r69_pci_modify(struct netif *d, unsigned reg, unsigned clear, unsigned set)
{
    uint32_t f = irq_save();
    d->io.write(d->io.cookie, 0xcf8, 0x80000000u | (uint32_t)d->pci.bus << 16 |
        (uint32_t)d->pci.dev << 11 | (uint32_t)d->pci.fn << 8 | (reg & ~3u), 4);
    unsigned port = 0xcfc + (reg & 3), old = d->io.read(d->io.cookie, port, 2);
    unsigned value = (old & ~clear) | set;
    if (old != 0xffff) d->io.write(d->io.cookie, port, value, 2);
    unsigned read = d->io.read(d->io.cookie, port, 2);
    irq_restore(f); return old != 0xffff && read == value ? 0 : -5;
}
/* Endpoint-only PCIe glue: do not take ownership of an upstream bridge.
 * Capability walks are bounded even for firmware's cyclic/corrupt lists. */
static int r69_pcie_prepare(struct netif *d)
{
    unsigned status = r69_pci_read(d, 6, 2);
    if (status == 0xffff || !(status & 0x10)) return -19;
    unsigned pos = r69_pci_read(d, 0x34, 1), express = 0, msi = 0;
    uint64_t seen = 0;
    while (pos) {
        if (pos < 0x40 || pos > 0xfc || (pos & 3) || (seen & (1ull << (pos / 4)))) return -19;
        seen |= 1ull << (pos / 4);
        unsigned cap = r69_pci_read(d, pos, 2);
        if (cap == 0xffff) return -5;
        if ((cap & 0xff) == 0x10) { if (express || pos > 0xe8) return -19; express = pos; }
        if ((cap & 0xff) == 0x05) { if (msi || pos > 0xf8) return -19; msi = pos; }
        pos = cap >> 8;
    }
    if (!express) return -19;
    unsigned flags = r69_pci_read(d, express + 2, 2);
    if (flags == 0xffff || !(flags & 15) || (flags & 15) > 2 || (flags & 0xf0)) return -19; /* endpoint */
    /* MSI control, never adjacent status W1C bits; then disable link L1. */
    if ((msi && r69_pci_modify(d, msi + 2, 1, 0)) ||
        r69_pci_modify(d, express + 0x10, 2, 0)) return -5;
    /* rtl_jumbo_config, MTU 1500: pcie_set_readrq(4096). */
    return r69_pci_modify(d, express + 8, 0x7000, 0x5000);
}
static int r69_phy_init(struct netif *d)
{
    uint16_t hi, lo, status, ext, control;
    /* External Clause 22 PHYs need not implement Realtek's page register. */
    if ((d->media_control != 1 && r69_phy_write(d, 31, 0)) ||
        r69_mdio(d, 2, false, &hi) || r69_mdio(d, 3, false, &lo)) return -5;
    uint32_t id = (uint32_t)hi << 16 | lo;
    if (!id || id == UINT32_MAX) return -19;
    if (id == 0x001cc800) d->phy = 0;
    else if (id == 0x001cc910) d->phy = 1;
    else if (id == 0x001cc912) d->phy = 2;
    else if (id == 0x001cc913) d->phy = 3;
    else if (d->media_control == 1) d->phy = 4; /* historical generic external PHY */
    else return -19;
    /* realtek.c: RTL8226 shares the generic ID, but needs a different PHY
     * driver. Restore page zero even on a failed probe; never guess a model. */
    if (!d->phy) {
        uint16_t ability = 0;
        int e = r69_phy_write(d, 31, 0xa61);
        if (!e) e = r69_mdio(d, 0x13, false, &ability);
        int restore = r69_phy_write(d, 31, 0);
        if (e || restore) return e ? e : restore;
        if (ability & 0x2000) return -19; /* MDIO_PMA_SPEED_2_5G */
    }
    /* RTL8211B resume, then generic PHY resume. */
    if (d->phy == 2 && r69_phy_write(d, 14, 0)) return -5;
    if (r69_mdio(d, 0, false, &control) || r69_phy_write(d, 0, control & ~0x800)) return -5;
    if (!d->phy) d->io.sleep(d->io.cookie, 20); /* rtlgen_resume */
    const struct r69_phy_reg *batch = 0; unsigned n = 0;
    switch (d->media_control) {
    case 1: break; /* historical rtl8169_hw_phy_config returns immediately */
    case 2: case 3: batch = r69_rtl8169s; n = ARRAY_SIZE(r69_rtl8169s); break;
    case 4: if (r69_phy_paged(d, 2, 1, 0x90d0)) return -5; break;
    case 5: batch = r69_rtl8169scd; n = ARRAY_SIZE(r69_rtl8169scd); break;
    case 6: batch = r69_rtl8169sce; n = ARRAY_SIZE(r69_rtl8169sce); break;
    case 11: { /* rtl8168bb_hw_phy_config */
        uint16_t value;
        if (r69_phy_write(d, 31, 1) || r69_mdio(d, 0x16, false, &value) ||
            r69_phy_write(d, 0x16, value | 1) || r69_phy_write(d, 0x10, 0xf41b) ||
            r69_phy_write(d, 31, 0)) return -5;
        break;
    }
    default: return -19;
    }
    for (unsigned i = 0; i < n; i++) {
        int e = r69_phy_write(d, batch[i].reg, batch[i].val); if (e) return e;
    }
    if (d->media_control <= 6) {
        if (r69_pci_byte(d, 0x0d, 0x40) || r69_pci_byte(d, 0x0c, 8)) return -5;
        net_write(d, 0x82, 1, 1);
    }
    if (d->media_control == 5 && d->pci.sub_vendor == 0x1458 && d->pci.sub_device == 0xe000 &&
        r69_phy_paged(d, 1, 16, 0xf01b)) return -5;
    /* genphy_soft_reset: isolate and power-down must be cleared. */
    if (r69_mdio(d, 0, false, &control) || r69_phy_write(d, 0, (control & ~0xc00) | 0x8200)) return -5;
    unsigned i;
    /* phy_poll_reset: Clause 22 permits 500 ms; upstream allows 600 ms,
     * polls every 50 ms and gives the PHY 1 ms to settle after reset. */
    for (i = 0; i < 12; i++) {
        d->io.sleep(d->io.cookie, 50);
        if (r69_mdio(d, 0, false, &control)) return -5;
        if (!(control & 0x8000)) break;
    }
    if (i == 12) return -110;
    d->io.sleep(d->io.cookie, 1);
    if (r69_mdio(d, 1, false, &status) || status == 0xffff || !(status & 8)) return -19;
    /* Advertise supported copper modes, no pause. BMSR abilities -> ANAR. */
    uint16_t advertise, gigabit;
    if (r69_mdio(d, 4, false, &advertise)) return -5;
    advertise = (advertise & ~0xfe0u) | ((status >> 6) & 0x1e0);
    if (r69_phy_write(d, 4, advertise)) return -5;
    if (status & 0x100) {
        if (r69_mdio(d, 15, false, &ext) || ext == 0xffff || r69_mdio(d, 9, false, &gigabit)) return -5;
        gigabit &= ~0x300u;
        if (ext & 0x1000) gigabit |= 0x100;
        if (ext & 0x2000) gigabit |= 0x200;
        /* RTL8211C must be the gigabit master (Linux realtek.c). */
        if (d->phy == 3) gigabit |= 0x1800;
        if (r69_phy_write(d, 9, gigabit)) return -5;
    }
    /* genphy_restart_aneg runs before the RTL8211 vendor quirk. */
    if (r69_phy_write(d, 0, (control & ~0x400u) | 0x1200)) return -5;
    if (d->phy == 1 && (r69_phy_write(d, 0x17, 0x2108) || r69_phy_write(d, 0x0e, 0))) return -5;
    return 0;
}
/* Linux v2.6.20-rc7 rtl8169_tbi_reset/set_speed: no copper MDIO here. */
static int r69_tbi_init(struct netif *d)
{
    uint32_t status = net_read(d, 0x64, 4);
    if (status == UINT32_MAX) return -5;
    net_write(d, 0x64, status | 0x80000000u, 4);
    for (unsigned i = 0; i < 100; i++) {
        d->io.sleep(d->io.cookie, 1);
        status = net_read(d, 0x64, 4);
        if (status == UINT32_MAX) return -5;
        if (!(status & 0x80000000u)) {
            net_write(d, 0x64, status | 0x30000000u, 4);
            if (r69_pci_byte(d, 0x0d, 0x40) || r69_pci_byte(d, 0x0c, 8)) return -5;
            net_write(d, 0x82, 1, 1); return 0;
        }
    }
    return -110;
}
static uint32_t r69_eor(bool tx, unsigned i)
{ return i + 1 == (tx ? NIC_TX_COUNT : NIC_RX_COUNT) ? R69_EOR : 0; }
static bool r69_descriptor(struct netif *d, bool tx, unsigned i)
{
    struct nic_desc *r = nic_desc_at(d, tx, i);
    uint32_t metadata = r->word[1];
    bool valid_metadata = !metadata || (!tx && d->media_control == 5 &&
        (metadata & 0x10000) && !(metadata & ~0x1ffffu));
    return r->word[2] == nic_buffer_phys(d, tx, i) && !r->word[3] &&
        (r->word[0] & R69_EOR) == r69_eor(tx, i) && valid_metadata;
}
static void r69_rx_own(struct netif *d, unsigned i)
{
    struct nic_desc *r = nic_desc_at(d, false, i); r->word[1] = 0;
    net_dma_barrier(); r->word[0] = NIC_OWN | r69_eor(false, i) | R69_RX_SIZE;
}
static void r69_rings(struct netif *d)
{
    d->rx_head = d->tx_head = 0; (void)net_take_pending(d);
    for (unsigned i = 0; i < NIC_RX_COUNT; i++) {
        struct nic_desc *r = nic_desc_at(d, false, i);
        r->word[2] = nic_buffer_phys(d, false, i); r->word[3] = 0; r69_rx_own(d, i);
    }
    for (unsigned i = 0; i < NIC_TX_COUNT; i++) {
        struct nic_desc *t = nic_desc_at(d, true, i);
        t->word[0] = r69_eor(true, i); t->word[1] = 0;
        t->word[2] = nic_buffer_phys(d, true, i); t->word[3] = 0; d->tx_used[i] = false;
    }
}
static int r69_init(struct netif *d)
{
    uint32_t config = net_read(d, 0x40, 4);
    d->media_control = r69_version(config);
    unsigned phy_status = net_read(d, 0x6c, 1);
    if (config == UINT32_MAX || !d->media_control || phy_status == 0xff) return -19;
    r69_state(d)->tbi = !!(phy_status & 0x80);
    if (r69_state(d)->tbi && d->media_control != 1) return -19;
    if ((d->pci.device == 0x8168) != (d->media_control == 11)) return -19;
    if (d->media_control == 11) { int e = r69_pcie_prepare(d); if (e) return e; }
    /* EEPROM has already autoloaded MAC0/MAC4; read before resetting. */
    if (!d->address[0] && !d->address[1] && !d->address[2] && !d->address[3] && !d->address[4] && !d->address[5]) {
        uint32_t low = net_read(d, 0, 4), high = net_read(d, 4, 2);
        for (unsigned i = 0; i < 4; i++) d->address[i] = low >> (8 * i);
        d->address[4] = high; d->address[5] = high >> 8;
    }
    r69_irq_enable(d, false);
    int e = r69_reset(d); if (e) return e;
    net_write(d, 0x3e, 0xffff, 2);
    e = r69_state(d)->tbi ? r69_tbi_init(d) : r69_phy_init(d);
    if (e) return e;
    r69_rings(d);
    r69_state(d)->tally_valid = r69_state(d)->tally_pending = false;
    return 0;
}
static int r69_receive_mode(struct netif *d, bool promiscuous)
{
    uint32_t config = net_read(d, 0x44, 4); if (config == UINT32_MAX) return -5;
    /* Upstream IFF_ALLMULTI branch: no multicast-list operation in netif. */
    net_write(d, 12, UINT32_MAX, 4); net_write(d, 8, UINT32_MAX, 4);
    net_write(d, 0x44, (config & ~0x3fu) | 0x0e | (promiscuous ? 1 : 0), 4);
    return 0;
}
static int r69_start(struct netif *d)
{
    net_write(d, 0x50, 0xc0, 1);
    /* rtl_alloc_irq: early PCI chips must select INTx, preserving clock bits. */
    if (d->media_control >= 2 && d->media_control <= 6) {
        net_write(d, 0x53, net_read(d, 0x53, 1) & ~0x20u, 1);
        if (net_read(d, 0x53, 1) & 0x20) { net_write(d, 0x50, 0, 1); return -5; }
    }
    uint32_t low = 0; for (unsigned i = 0; i < 4; i++) low |= (uint32_t)d->address[i] << (8 * i);
    net_write(d, 4, d->address[4] | (unsigned)d->address[5] << 8, 4); (void)net_read(d, 0x37, 1);
    net_write(d, 0, low, 4); (void)net_read(d, 0x37, 1);
    net_write(d, 0xe0, 0, 2); net_write(d, 0xec, 0x3f, 1);
    /* Upstream SCd quirk: RxVlan must stay set or interrupts stop under load.
     * Tagged RX is dropped below: stripped payload must not become native LAN. */
    net_write(d, 0xe0, (d->media_control <= 6 ? 8u : 0u) |
        (d->media_control == 2 || d->media_control == 3 ? 0x4000 : 0) |
        (d->media_control == 5 ? 0x40 : 0), 2);
    if (d->media_control == 11) net_write(d, 0x54, net_read(d, 0x54, 1) & ~1u, 1);
    if (d->media_control == 5 || d->media_control == 6) net_write(d, 0x7c,
        (d->media_control == 5 ? 0x000fff00 : 0x00ffff00) | (net_read(d, 0x53, 1) & 1 ? 0xff : 0), 4);
    net_write(d, 0xe2, 0, 2); net_write(d, 0xda, R69_RX_SIZE, 2);
    net_dma_barrier();
    net_write(d, 0x24, 0, 4); net_write(d, 0x20, d->dma_phys + NIC_TX_DESC, 4);
    net_write(d, 0xe8, 0, 4); net_write(d, 0xe4, d->dma_phys + NIC_RX_DESC, 4);
    net_write(d, 0x50, 0, 1); (void)net_read(d, 0x37, 1);
    net_write(d, 0x37, 0x0c, 1);
    net_write(d, 0x44, 0xe700, 4); net_write(d, 0x40, 0x03000700, 4);
    int e = r69_receive_mode(d, d->promiscuous);
    if (e) return e;
    unsigned command = net_read(d, 0x37, 1);
    if (command == 0xff || (command & 0x1c) != 0x0c) return -5;
    return r69_tally_sync(d, true);
}
static int r69_cleanup(struct netif *d)
{
    r69_irq_enable(d, false);
    uint32_t rx = net_read(d, 0x44, 4); unsigned cmd = net_read(d, 0x37, 1);
    if (rx == UINT32_MAX || cmd == 0xff) return -5;
    if ((cmd & 8) && r69_state(d)->tally_valid) {
        int e = r69_tally_sync(d, false); if (e) return e;
    }
    net_write(d, 0x44, rx & ~0x3fu, 4);
    net_write(d, 0x37, cmd | 0x80, 1);
    if (d->io.delay(d->io.cookie, 100)) return -110;
    int e = r69_reset(d); if (e) return e;
    net_write(d, 0x3e, 0xffff, 2);
    net_write(d, 0x24, 0, 4); net_write(d, 0x20, 0, 4);
    net_write(d, 0xe8, 0, 4); net_write(d, 0xe4, 0, 4);
    net_write(d, 0x14, 0, 4); net_write(d, 0x10, 0, 4);
    r69_state(d)->tally_pending = false;
    return 0;
}
static int r69_stop(struct netif *d)
{
    int e = r69_cleanup(d); if (e) return e;
    /* The shared sleep path keeps D0 and disables bus mastering. No WOL. */
    if (d->media_control && !r69_state(d)->tbi) {
        uint16_t control;
        if (d->phy == 2 && r69_phy_write(d, 14, 0x200)) return -5;
        if (r69_mdio(d, 0, false, &control) || r69_phy_write(d, 0, control | 0x800)) return -5;
    }
    return 0;
}
/* rtl_reset_work, serialized by the existing net worker's device mutex.
 * Reset/idle proof precedes descriptor reuse; failed work retains all pins. */
static int r69_recover(struct netif *d, bool pci_error)
{
    struct r69_state *p = r69_state(d);
    if (p->recovered && !net_expired(d, p->recovery_deadline)) return -5;
    for (unsigned i = 0; i < NIC_RX_COUNT; i++) if (!r69_descriptor(d, false, i)) return -5;
    for (unsigned i = 0; i < NIC_TX_COUNT; i++) if (!r69_descriptor(d, true, i)) return -5;
    p->recovered = true; p->recovery_deadline = d->io.now(d->io.cookie) + 1000;
    r69_irq_enable(d, false);
    if (pci_error) {
        uint32_t f = irq_save();
        d->io.write(d->io.cookie, 0xcf8, 0x80000004u | (uint32_t)d->pci.bus << 16 |
            (uint32_t)d->pci.dev << 11 | (uint32_t)d->pci.fn << 8, 4);
        unsigned status = d->io.read(d->io.cookie, 0xcfe, 2);
        if (status != 0xffff) d->io.write(d->io.cookie, 0xcfe, status & 0xf900, 2);
        unsigned remaining = d->io.read(d->io.cookie, 0xcfe, 2);
        irq_restore(f);
        if (status == 0xffff || remaining == 0xffff || (remaining & 0xf900)) return -5;
    }
    int e = r69_cleanup(d); if (e) return e;
    for (unsigned i = 0; i < NIC_TX_COUNT; i++) if (d->tx_used[i]) d->stats.tx_dropped++;
    r69_rings(d);
    e = r69_start(d); if (e) return e;
    d->link_deadline = d->io.now(d->io.cookie);
    return 0;
}
static int r69_transmit(struct netif *d, const uint8_t *data, unsigned len)
{
    unsigned i = d->tx_head; if (d->tx_used[i]) return -16;
    struct nic_desc *t = nic_desc_at(d, true, i);
    if (!r69_descriptor(d, true, i) || (t->word[0] & NIC_OWN)) return -5;
    len = nic_tx_copy(d, i, data, len); t->word[1] = 0;
    net_dma_barrier(); t->word[0] = NIC_OWN | r69_eor(true, i) | R69_FS | R69_LS | len;
    net_dma_barrier(); net_write(d, 0x38, 0x40, 1);
    d->tx_head = (i + 1) % NIC_TX_COUNT; return 0;
}
static int r69_poll(struct netif *d, uint8_t *out)
{
    unsigned s = net_read(d, 0x3e, 2), cause = (s | net_take_pending(d)) & r69_irq_mask(d);
    if (s == 0xffff) return -5;
    if (cause & 0x8000) return r69_recover(d, true);
    net_write(d, 0x3e, s & r69_irq_mask(d), 2);
    if (d->media_control == 11 && (cause & 0x40)) return r69_recover(d, false);
    if (cause & 0x20) d->link_deadline = d->io.now(d->io.cookie);
    if (cause & 0x40) d->stats.rx_errors++; /* RDU losses come from the exact tally delta. */
    bool completed = false, pending = false;
    for (unsigned i = 0; i < NIC_TX_COUNT; i++) if (d->tx_used[i]) {
        struct nic_desc *t = nic_desc_at(d, true, i); uint32_t v = t->word[0];
        if (v & NIC_OWN) {
            if (net_expired(d, d->tx_deadline[i])) { d->stats.tx_errors++; return r69_recover(d, false); }
            pending = true;
            continue;
        }
        net_dma_barrier(); if (!r69_descriptor(d, true, i)) return -5;
        if (v & R69_TX_ERROR) {
            d->tx_used[i] = false; r69_state(d)->descriptor_errors++; r69_merge_tx_errors(d);
        } else net_tx_complete(d, i, true);
        completed = true;
    }
    /* rtl_tx: closely spaced TxPoll requests can be lost. Completion of
     * part of a burst warrants one extra kick for still-owned descriptors. */
    if (completed && pending) { net_dma_barrier(); net_write(d, 0x38, 0x40, 1); }
    int e = r69_tally_poll(d); if (e) return e;
    unsigned i = d->rx_head; struct nic_desc *r = nic_desc_at(d, false, i); s = r->word[0];
    if (s & NIC_OWN) return 0;
    net_dma_barrier();
    if (!r69_descriptor(d, false, i)) { d->stats.rx_errors++; return -5; }
    unsigned bytes = s & 0x3fff;
    bool tagged = !!(r->word[1] & 0x10000);
    bool good = !tagged && !(s & R69_RX_ERROR) && (s & (R69_FS | R69_LS)) == (R69_FS | R69_LS) &&
        bytes >= 18 && bytes <= NET_FRAME_MAX + 4;
    if (good) memcpy(out, nic_buffer(d, false, i), bytes - 4);
    else { if (!tagged) d->stats.rx_errors++; d->stats.rx_dropped++; }
    r69_rx_own(d, i); net_dma_barrier(); d->rx_head = (i + 1) % NIC_RX_COUNT;
    return good ? (int)bytes - 4 : 0;
}
static enum net_link r69_link(struct netif *d)
{
    if (r69_state(d)->tbi) {
        uint32_t s = net_read(d, 0x64, 4);
        if (s == UINT32_MAX) goto failed;
        bool up = (s & 0x02000000) && !(s & 0x90000000u) &&
            (!(s & 0x20000000) || (s & 0x01000000));
        d->speed = up ? 1000 : 0; d->duplex = up ? 2 : 0;
        return up ? NET_LINK_UP : NET_LINK_DOWN;
    }
    unsigned s = net_read(d, 0x6c, 1);
    uint16_t control, status;
    if (s == 0xff || r69_mdio(d, 0, false, &control) || control == 0xffff) goto failed;
    /* genphy_update_link: restart can leave stale MAC link/media bits set. */
    bool up = false;
    if (!(control & 0x200)) {
        if (r69_mdio(d, 1, false, &status) || r69_mdio(d, 1, false, &status) || status == 0xffff)
            goto failed;
        up = (s & 2) && (status & 4) && (!(control & 0x1000) || (status & 0x20));
    }
    d->speed = !up ? 0 : s & 0x10 ? 1000 : s & 8 ? 100 : 10;
    d->duplex = !up ? 0 : s & 1 ? 2 : 1;
    return up ? NET_LINK_UP : NET_LINK_DOWN;
failed:
    d->speed = d->duplex = 0; d->fault_pending = true; return NET_LINK_UNKNOWN;
}
const struct netif_driver net_r8169 = {
    "r8169", r69_match, 256, 0, NIC_DMA_PAGES, r69_idle, r69_init, r69_start, r69_stop,
    r69_transmit, r69_poll, r69_link, nic_mac, r69_interrupt, r69_irq_enable, r69_receive_mode
};
