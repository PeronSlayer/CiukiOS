/* Frozen translated reference for differential host models only.
 * Production compiles the whole upstream units through netlinux. */
/* SiS 900/7016, ported from Linux v6.12 (GPL-2.0).
 * Copyright 1999 Silicon Integrated System Corporation.
 * Original authors: Jim Huang, Ollie Lho and contributors; see pinned source.
 * Platform adaptations: third_party/linux-sis900/PATCHES.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../../src/kernel/drivers/net_dma.h"
#include "../../../../src/kernel/drivers/net_sis900.h"
#include <ciuki/cpu.h>
#include "../../../../src/kernel/fs/fs_port.h"

#define IS_ENABLED(x) 0
#include "../../../../third_party/linux-sis900/sis900.h"
#undef IS_ENABLED
#undef NUM_RX_DESC
#undef NUM_TX_DESC
#define NUM_RX_DESC NIC_RX_COUNT
#define NUM_TX_DESC NIC_TX_COUNT

#define SIS_IRQS (RxSOVR | RxORN | RxERR | RxOK | TxURN | TxERR | TxDESC | HIBERR | DPERR | SSERR | RMABT | RTABT)
#define SIS_BUS_ERRORS (HIBERR | DPERR | SSERR | RMABT | RTABT)
#define SIS_MAGIC 0x53495339u
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
struct sis_desc { volatile u32 link, cmdsts, bufptr; };
_Static_assert(sizeof(struct sis_desc) == 12, "upstream three-word descriptor");
struct mii_phy {
    struct mii_phy *next;
    int phy_addr;
    u16 phy_id0, phy_id1, status;
    u8 phy_types;
};
enum { HOME = 1, LAN = 2, MIX = 3, UNKNOWN = 0 };
/* Linux's detailed counters remain private; the existing netif ABI carries
 * aggregate packet/byte/error/drop counts without a layout change. */
struct sis_counters {
    uint64_t rx_over_errors, rx_length_errors, rx_frame_errors, rx_crc_errors, multicast;
    uint64_t tx_fifo_errors, tx_aborted_errors, tx_carrier_errors, tx_window_errors, collisions;
    uint64_t tx_timeouts, reset_timeouts;
};
struct sis900_private {
    struct netif *ioaddr;
    struct mii_phy *mii, *first_mii;
    unsigned cur_phy, phy_count;
    struct mii_phy phys[32];
    u8 chipset_rev, host_bridge_rev, autong_complete;
    bool carrier, allmulti;
    u16 mc_filter[16];
    struct sis_counters counters;
    u32 magic;
};
_Static_assert(512 + sizeof(struct sis900_private) <= NIC_RX_DATA, "private state fits pinned arena");
static struct sis900_private *sis_private(struct netif *d) { return (void *)(d->dma + 512); }
static struct sis_desc *sis_desc_at(struct netif *d, bool tx, unsigned i)
{ return (void *)(d->dma + (tx ? NIC_TX_DESC : NIC_RX_DESC) + i * sizeof(struct sis_desc)); }
static u32 sis_read(struct netif *d, unsigned reg, unsigned width)
{
    u32 v = net_read(d, reg, width);
    if (width == 4 && v == UINT32_MAX) d->fault_pending = true;
    return v;
}
static void sis_serial_delay(struct netif *d)
{
    (void)sis_read(d, mear, 4);
    if (d->io.delay(d->io.cookie, 1)) d->fault_pending = true;
}
/* The hardware-only upstream PHY/EEPROM routines, mechanically adapted to
 * netif and a bounded in-arena PHY array. No Linux emulation layer. */
#include "../../../../src/kernel/drivers/net_sis900_phy.inc"

static bool sis_match(const struct pci_func *p)
{
    return p->vendor == 0x1039 && (p->device == 0x0900 || p->device == 0x7016) &&
        p->class_code == 2 && !p->subclass;
}
static bool sis_idle(struct netif *d)
{
    u32 v = net_read(d, cr, 4);
    return v != UINT32_MAX && !(v & (RxENA | TxENA | RESET | RxRESET | TxRESET));
}
static void sis_irq_enable(struct netif *d, bool on)
{
    net_write(d, imr, on ? SIS_IRQS : 0, 4);
    net_write(d, ier, on ? IE : 0, 4);
}
static bool sis_interrupt(struct netif *d)
{
    u32 v = sis_read(d, isr, 4); /* read-to-clear, never W1C */
    if (v == UINT32_MAX) { sis_irq_enable(d, false); return true; }
    if (!(v & SIS_IRQS)) return false;
    sis_irq_enable(d, false); d->pending |= v & SIS_IRQS; return true;
}
static int sis_reset(struct netif *d)
{
    sis_irq_enable(d, false); net_write(d, rfcr, 0, 4);
    u32 control = sis_read(d, cr, 4);
    if (d->fault_pending) return -EIO;
    net_write(d, cr, control | RxRESET | TxRESET | RESET, 4);
    u32 left = TxRCMP | RxRCMP;
    for (unsigned i = 0; i < 1000; i++) {
        left &= ~sis_read(d, isr, 4);
        if (d->fault_pending) return -EIO;
        if (!left && sis_idle(d)) {
            net_write(d, cfg, PESEL | ((d->pci.revision >= SIS635A_900_REV ||
                d->pci.revision == SIS900B_900_REV) ? RND_CNT : 0), 4);
            return 0;
        }
        if (d->io.delay(d->io.cookie, 1)) break;
    }
    sis_private(d)->counters.reset_timeouts++;
    return -ETIMEDOUT;
}
/* Atomic PCI configuration transactions; never echo PCI status W1C bits. */
static u32 sis_pci_read(struct netif *d, const struct pci_func *p, unsigned reg)
{
    u32 f = irq_save();
    d->io.write(d->io.cookie, 0xcf8, 0x80000000u | (u32)p->bus << 16 |
        (u32)p->dev << 11 | (u32)p->fn << 8 | (reg & ~3u), 4);
    u32 v = d->io.read(d->io.cookie, 0xcfc, 4); irq_restore(f); return v;
}
static void sis_pci_byte(struct netif *d, const struct pci_func *p, unsigned reg, u8 v)
{
    u32 f = irq_save();
    d->io.write(d->io.cookie, 0xcf8, 0x80000000u | (u32)p->bus << 16 |
        (u32)p->dev << 11 | (u32)p->fn << 8 | (reg & ~3u), 4);
    d->io.write(d->io.cookie, 0xcfc + (reg & 3), v, 1); irq_restore(f);
}
static int sis_apc_mac(struct netif *d)
{
    const struct pci_func *bridge = NULL;
    for (unsigned pass = 0; pass < 2 && !bridge; pass++)
        for (unsigned i = 0; i < pci_count(); i++) {
            const struct pci_func *p = pci_get(i);
            if (p && p->vendor == 0x1039 && p->device == (pass ? 0x0018 : 0x0008)) { bridge = p; break; }
        }
    if (!bridge) return -ENODEV;
    /* RTC owns 70/71. On this UP, non-preemptible kernel one IF=0
     * transaction serializes with its CMOS reads; no waits in the window. */
    u32 f = irq_save(), v = sis_pci_read(d, bridge, 0x48);
    if (v == UINT32_MAX) { irq_restore(f); return -EIO; }
    u8 saved = v;
    sis_pci_byte(d, bridge, 0x48, saved | 0x40);
    bool opened = (sis_pci_read(d, bridge, 0x48) & 0xff) == (u8)(saved | 0x40);
    /* Port 70h is not readable. The sole native accessor maintains its
     * selector/NMI shadow and restores it around each read. */
    if (opened) for (unsigned i = 0; i < 6; i++) d->address[i] = fs_cmos_read(9 + i);
    sis_pci_byte(d, bridge, 0x48, saved);
    bool restored = (sis_pci_read(d, bridge, 0x48) & 0xff) == saved;
    irq_restore(f); return opened && restored ? 0 : -EIO;
}
static int sis_mac_address(struct netif *d)
{
    unsigned revision = d->pci.revision;
    if (revision == SIS630E_900_REV) return sis_apc_mac(d);
    if (revision > 0x81 && revision <= 0x90) {
        u32 saved = sis_read(d, rfcr, 4);
        net_write(d, cr, saved | RELOAD, 4); net_write(d, cr, 0, 4);
        net_write(d, rfcr, saved & ~RFEN, 4);
        for (unsigned i = 0; i < 3; i++) {
            net_write(d, rfcr, i << RFADDR_shift, 4);
            u16 v = sis_read(d, rfdr, 2); d->address[i * 2] = v; d->address[i * 2 + 1] = v >> 8;
        }
        net_write(d, rfcr, saved | RFEN, 4);
        return d->fault_pending ? -EIO : 0;
    }
    bool shared = revision == SIS96x_900_REV;
    if (shared) {
        net_write(d, mear, EEREQ, 4); bool granted = false;
        for (unsigned i = 0; i < 2000 && !d->fault_pending; i++) {
            if (sis_read(d, mear, 4) & EEGNT) { granted = !d->fault_pending; break; }
            if (d->io.delay(d->io.cookie, 1)) break;
        }
        if (!granted) { net_write(d, mear, EEDONE, 4); return -ETIMEDOUT; }
    } else {
        u16 signature = read_eeprom(d, EEPROMSignature);
        if (!signature || signature == 0xffff || d->fault_pending) return -EIO;
    }
    for (unsigned i = 0; i < 3; i++) {
        u16 v = read_eeprom(d, EEPROMMACAddr + i);
        d->address[i * 2] = v; d->address[i * 2 + 1] = v >> 8;
    }
    if (shared) net_write(d, mear, EEDONE, 4);
    return d->fault_pending ? -EIO : 0;
}
static unsigned sis_table_entries(struct netif *d)
{ return d->pci.revision >= SIS635A_900_REV || d->pci.revision == SIS900B_900_REV ? 16 : 8; }
static void sis_filter(struct netif *d, bool promiscuous)
{
    struct sis900_private *s = sis_private(d);
    net_write(d, rfcr, 0, 4);
    for (unsigned i = 0; i < 3; i++) {
        net_write(d, rfcr, i << RFADDR_shift, 4);
        net_write(d, rfdr, d->address[i * 2] | (u32)d->address[i * 2 + 1] << 8, 4);
    }
    for (unsigned i = 0; i < sis_table_entries(d); i++) {
        net_write(d, rfcr, (4 + i) << RFADDR_shift, 4);
        net_write(d, rfdr, s->allmulti || promiscuous ? 0xffff : s->mc_filter[i], 4);
    }
    net_write(d, rfcr, RFEN | (promiscuous ? RFPromiscuous : RFAAB | (s->allmulti ? RFAAM : 0)), 4);
}
static int sis_promiscuous(struct netif *d, bool on)
{ sis_filter(d, on); return d->fault_pending ? -EIO : 0; }
int net_sis900_multicast(struct netif *d, const u8 (*addresses)[6], unsigned count, bool all)
{
    if (!d || d->driver != &net_sis900 || !d->dma || count > 128 || (count && !addresses)) return -EINVAL;
    if (!d->ready || !d->running || d->quarantined || d->suspended) return -ENODEV;
    u16 filter[16] = {0};
    for (unsigned i = 0; i < count; i++) {
        if (!(addresses[i][0] & 1)) return -EINVAL;
        u32 crc = UINT32_MAX;
        /* Linux ether_crc: Ethernet polynomial, LSB first input, MSB output. */
        for (unsigned j = 0; j < 6; j++) for (unsigned bit = 0; bit < 8; bit++) {
            bool carry = !!(crc & 0x80000000u) ^ !!(addresses[i][j] & (1u << bit));
            crc <<= 1; if (carry) crc ^= 0x04c11db7;
        }
        unsigned nr = crc >> (sis_table_entries(d) == 16 ? 24 : 25);
        filter[nr >> 4] |= 1u << (nr & 15);
    }
    struct sis900_private *s = sis_private(d); memcpy(s->mc_filter, filter, sizeof(filter)); s->allmulti = all;
    sis_filter(d, d->promiscuous); return d->fault_pending ? -EIO : 0;
}
static int sis_init(struct netif *d)
{
    sis_irq_enable(d, false);
    struct sis900_private *s = sis_private(d);
    bool retained = s->magic == SIS_MAGIC, all = !retained || s->allmulti;
    struct sis_counters counters = {0}; if (retained) counters = s->counters;
    u16 filter[16] = {0}; if (retained) memcpy(filter, s->mc_filter, sizeof(filter));
    memset(s, 0, sizeof(*s)); s->ioaddr = d; s->chipset_rev = d->pci.revision;
    s->host_bridge_rev = 0xff; s->allmulti = all; s->magic = SIS_MAGIC;
    s->counters = counters;
    memcpy(s->mc_filter, filter, sizeof(filter));
    /* Read permanent address before reset: the 635 path reloads APC. */
    int e = sis_mac_address(d); if (e) return e;
    if (s->chipset_rev == SIS630ET_900_REV) net_write(d, cr, ACCESSMODE | sis_read(d, cr, 4), 4);
    e = sis900_mii_probe(d); if (e <= 0 || d->fault_pending) return e < 0 ? e : -ENODEV;
    d->phy = s->cur_phy;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->vendor == 0x1039 && p->device == SIS630_DEVICE_ID) { s->host_bridge_rev = p->revision; break; }
    }
    if ((e = sis_reset(d))) return e;
    /* A reset can clear software MII mode on the 630ET. */
    if (s->chipset_rev == SIS630ET_900_REV) net_write(d, cr, ACCESSMODE | sis_read(d, cr, 4), 4);
    sis630_set_eq(d, s->chipset_rev);
    for (unsigned tx = 0; tx < 2; tx++) for (unsigned i = 0; i < (tx ? NIC_TX_COUNT : NIC_RX_COUNT); i++) {
        struct sis_desc *r = sis_desc_at(d, tx, i);
        r->link = d->dma_phys + (tx ? NIC_TX_DESC : NIC_RX_DESC) +
            ((i + 1) % (tx ? NIC_TX_COUNT : NIC_RX_COUNT)) * sizeof(*r);
        r->bufptr = nic_buffer_phys(d, tx, i); r->cmdsts = tx ? 0 : RX_BUF_SIZE;
    }
    d->tx_head = d->rx_head = 0; memset(d->tx_used, 0, sizeof(d->tx_used));
    net_dma_barrier(); net_write(d, txdp, d->dma_phys + NIC_TX_DESC, 4); net_write(d, rxdp, d->dma_phys, 4);
    sis_filter(d, d->promiscuous);
    sis900_set_mode(s, HW_SPEED_10_MBPS, FDX_CAPABLE_HALF_SELECTED); /* upstream EDB workaround */
    sis900_check_mode(d, s->mii);
    return d->fault_pending ? -EIO : 0;
}
static int sis_start(struct netif *d)
{
    net_dma_barrier(); net_write(d, cr, RxENA | sis_read(d, cr, 4), 4);
    return !d->fault_pending && (sis_read(d, cr, 4) & RxENA) ? 0 : -EIO;
}
static int sis_stop(struct netif *d)
{
    sis_irq_enable(d, false);
    u32 c = sis_read(d, cr, 4); if (d->fault_pending) return -EIO;
    net_write(d, cr, RxDIS | TxDIS | c, 4);
    /* Reset-complete indications prove both engines stopped before reuse.
     * Unlike Linux close, a posted disable alone never releases DMA. */
    int e = sis_reset(d); if (e) return e;
    net_write(d, rxdp, 0, 4); net_write(d, txdp, 0, 4);
    return 0;
}
static bool sis_descriptor(struct netif *d, bool tx, unsigned i)
{
    const struct sis_desc *r = sis_desc_at(d, tx, i);
    return r->link == d->dma_phys + (tx ? NIC_TX_DESC : NIC_RX_DESC) +
        ((i + 1) % (tx ? NIC_TX_COUNT : NIC_RX_COUNT)) * sizeof(*r) && r->bufptr == nic_buffer_phys(d, tx, i);
}
static int sis_transmit(struct netif *d, const u8 *data, unsigned len)
{
    unsigned i = d->tx_head; if (d->tx_used[i]) return -EBUSY;
    struct sis_desc *t = sis_desc_at(d, true, i);
    if (!sis_descriptor(d, true, i) || (t->cmdsts & OWN)) return -EIO;
    len = nic_tx_copy(d, i, data, len);
    net_dma_barrier(); t->cmdsts = OWN | INTR | len; net_dma_barrier();
    net_write(d, cr, TxENA | sis_read(d, cr, 4), 4); d->tx_head = (i + 1) % NIC_TX_COUNT;
    return d->fault_pending ? -EIO : 0;
}
static int sis_poll(struct netif *d, u8 *out)
{
    struct sis_counters *c = &sis_private(d)->counters;
    u32 cause = sis_read(d, isr, 4) | net_take_pending(d);
    if (d->fault_pending || (cause & SIS_BUS_ERRORS)) return -EIO;
    if (cause & (RxSOVR | RxORN)) { d->stats.rx_errors++; c->rx_over_errors++; }
    net_dma_barrier();
    for (unsigned i = 0; i < NIC_TX_COUNT; i++) if (d->tx_used[i]) {
        struct sis_desc *t = sis_desc_at(d, true, i); u32 status = t->cmdsts;
        if (!sis_descriptor(d, true, i)) return -EIO;
        if (status & OWN) {
            if (net_expired(d, d->tx_deadline[i])) { d->stats.tx_errors++; c->tx_timeouts++; return -ETIMEDOUT; }
        } else {
            if (status & UNDERRUN) c->tx_fifo_errors++;
            if (status & (ABORT | EXCCOLL | EXCDEFER)) c->tx_aborted_errors++;
            if (status & NOCARRIER) c->tx_carrier_errors++;
            if (status & OWCOLL) c->tx_window_errors++;
            c->collisions += (status & COLCNT) >> 16;
            net_tx_complete(d, i, !(status & (ABORT | UNDERRUN | OWCOLL | NOCARRIER | EXCCOLL | EXCDEFER)) && !!(status & OK));
            t->cmdsts = 0;
        }
    }
    struct sis_desc *r = sis_desc_at(d, false, d->rx_head); u32 status = r->cmdsts;
    if (!(status & OWN)) {
        /* Upstream sis900_rx restarts the idle receive machine even when
         * an overrun left no completed descriptor to deliver. */
        if (cause & (RxSOVR | RxORN | RxIDLE)) net_write(d, cr, RxENA | sis_read(d, cr, 4), 4);
        return d->fault_pending ? -EIO : 0;
    }
    unsigned bytes = status & DSIZE;
    bool frame_size_error = bytes < 18 || bytes > NET_FRAME_MAX + CRC_SIZE;
    if (!sis_descriptor(d, false, d->rx_head) || bytes > RX_BUF_SIZE ||
        (frame_size_error && !(status & (RUNT | TOOLONG))) || (status & MORE)) {
        d->stats.rx_errors++; c->rx_length_errors++; return -EIO;
    }
    bool good = !frame_size_error && !(status & (ABORT | OVERRUN | TOOLONG | RUNT | RXISERR | CRCERR | FAERR)) && (status & OK);
    if (good) {
        memcpy(out, nic_buffer(d, false, d->rx_head), bytes - CRC_SIZE);
        if ((status & BCAST) == MCAST) c->multicast++;
    } else {
        d->stats.rx_errors++;
        if (status & OVERRUN) c->rx_over_errors++;
        if (status & (TOOLONG | RUNT)) c->rx_length_errors++;
        if (status & (RXISERR | FAERR)) c->rx_frame_errors++;
        if (status & CRCERR) c->rx_crc_errors++;
    }
    net_dma_barrier(); r->cmdsts = RX_BUF_SIZE; net_dma_barrier();
    d->rx_head = (d->rx_head + 1) % NIC_RX_COUNT;
    net_write(d, cr, RxENA | sis_read(d, cr, 4), 4);
    return d->fault_pending ? -EIO : good ? (int)bytes - CRC_SIZE : 0;
}
static enum net_link sis_link(struct netif *d)
{
    struct sis900_private *s = sis_private(d);
    u16 status = mdio_read(d, s->cur_phy, MII_STATUS);
    status = mdio_read(d, s->cur_phy, MII_STATUS);
    if (status == 0xffff || d->fault_pending) { d->fault_pending = true; return NET_LINK_UNKNOWN; }
    if (s->carrier && !(status & MII_STAT_LINK)) {
        s->carrier = false;
        if (s->mii->phy_id0 == 0x001d && (s->mii->phy_id1 & 0xfff0) == 0x8000) sis900_reset_phy(d, s->cur_phy);
        sis630_set_eq(d, s->chipset_rev);
    }
    if (!s->carrier) {
        status = sis900_default_phy(d); d->phy = s->cur_phy;
        if (status == 0xffff) { d->fault_pending = true; return NET_LINK_UNKNOWN; }
    }
    if (!(status & MII_STAT_LINK)) { d->speed = d->duplex = 0; return NET_LINK_DOWN; }
    int speed = 0, duplex = 0;
    if (s->mii->phy_types == HOME) { speed = HW_SPEED_HOME; duplex = FDX_CAPABLE_HALF_SELECTED; }
    else if (!(status & MII_STAT_AUTO_DONE)) { d->speed = d->duplex = 0; return NET_LINK_DOWN; }
    else sis900_read_mode(d, &speed, &duplex);
    if (!duplex || d->fault_pending) return NET_LINK_UNKNOWN;
    sis900_set_mode(s, speed, duplex);
    s->carrier = true; sis630_set_eq(d, s->chipset_rev);
    d->speed = speed; d->duplex = duplex;
    return d->fault_pending ? NET_LINK_UNKNOWN : NET_LINK_UP;
}
const struct netif_driver net_sis900 = {
    "sis900", sis_match, SIS900_TOTAL_SIZE, 0, NIC_DMA_PAGES, sis_idle, sis_init, sis_start, sis_stop,
    sis_transmit, sis_poll, sis_link, nic_mac, sis_interrupt, sis_irq_enable, sis_promiscuous
};
