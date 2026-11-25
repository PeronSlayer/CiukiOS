/* Independent early-MCP MMIO/PHY/DMA model. Register/descriptor literals
 * follow Linux v6.12 forcedeth.c; production callbacks perform all work.
 * SPDX-License-Identifier: GPL-2.0-or-later */
struct nf_model {
    struct model bus;
    uint32_t regs[4096 / 4];
    uint16_t phy[32];
    unsigned phy_address, tx_cursor, rx_cursor, tx_packets, rx_packets, writes, mii_ops;
    unsigned stop_reads, reset_count, phy_resets, latch_reads, warm_recovery;
    uint8_t transmitted[NET_FRAME_MAX];
    unsigned transmitted_length;
    bool tx_auto, tx_error, retry_error, absent, mii_stuck, mii_error, phy_reset_stuck;
    bool setup_stuck, stop_stuck, reset_stuck, delay_error, missing_phy;
    unsigned fail_mii_at, phy_log_count;
    struct { unsigned reg, value; } phy_log[512];
};
static const uint8_t nf_model_mac[6] = {0x52,0x54,0,0x12,0x34,0x56};
static uint32_t *nf_model_desc(struct nf_model *m, bool tx, unsigned slot)
{
    unsigned base = m->regs[(tx ? 0x100 : 0x104) / 4];
    return model_dma(base + slot * 8, 8);
}
static void nf_model_dma_ready(struct nf_model *m)
{
    struct netif *d = m->bus.device;
    CHECK(d->dma && page_count == 7 && m->regs[0x104 / 4] == d->dma_phys);
    CHECK(m->regs[0x100 / 4] == d->dma_phys + 256 && m->regs[0x108 / 4] == 0x70003);
    CHECK(m->regs[0x90 / 4] == 1564 && m->regs[0x13c / 4] == 0x0200010);
    for (unsigned i = 0; i < 8; i++) {
        uint32_t *r = nf_model_desc(m, false, i);
        CHECK(r[0] == d->dma_phys + 4096 + i * 2048 && r[1] == 0x8000061c);
        CHECK(r[0] + 2048 <= d->dma_phys + 7 * PAGE_SIZE);
    }
    for (unsigned i = 0; i < 4; i++) {
        uint32_t *t = nf_model_desc(m, true, i);
        CHECK(t[0] == d->dma_phys + 20480 + i * 2048 && !t[1]);
    }
    for (unsigned i = 0; i < 3; i++) if (i != 1 || d->claims[i] >= 0)
        CHECK(registry_valid(d->claims[i], d->claim_generation[i]));
    CHECK(!(model_get(m->bus.pci + 4, 2) & 4));
}
static void nf_model_tx(struct nf_model *m)
{
    if (!m->tx_auto || !(m->regs[0x84 / 4] & 1)) return;
    CHECK(model_get(m->bus.pci + 4, 2) & 4);
    for (unsigned n = 0; n < 4; n++) {
        uint32_t *t = nf_model_desc(m, true, m->tx_cursor);
        if (!(t[1] & 0x80000000)) break;
        CHECK(t[0] == m->bus.device->dma_phys + 20480 + m->tx_cursor * 2048);
        unsigned len = (t[1] & 0xffff) + 1;
        CHECK(len >= 60 && len <= NET_FRAME_MAX && (t[1] & 0x10000));
        memcpy(m->transmitted, model_dma(t[0], len), len); m->transmitted_length = len;
        t[1] &= ~0x80000000u;
        if (m->tx_error) t[1] |= 0x40000000;
        if (m->retry_error) t[1] |= 0x40080000;
        m->tx_packets++; m->regs[0] |= m->tx_error || m->retry_error ? 8 : 16;
        m->tx_cursor = (m->tx_cursor + 1) % 4;
    }
}
static uint32_t nf_model_read(void *arg, volatile void *mapping, unsigned reg)
{
    struct nf_model *m = arg;
    CHECK(mapping == &mmio_token && !(reg & 3) && reg < 4096);
    cycles += m->bus.read_cost;
    if (m->absent) return UINT32_MAX;
    if ((reg == 0x88 || reg == 0x98) && m->stop_stuck) { m->stop_reads++; return 1; }
    return m->regs[reg / 4];
}
static void nf_model_write(void *arg, volatile void *mapping, unsigned reg, uint32_t value)
{
    struct nf_model *m = arg; struct netif *d = m->bus.device;
    CHECK(mapping == &mmio_token && !(reg & 3) && reg < 4096);
    CHECK(registry_valid(d->claims[0], d->claim_generation[0]));
    CHECK((host_flags & 0x200) || reg == 0 || reg == 4); /* IRQ never touches PHY/engines */
    m->writes++;
    if (m->absent) return;
    if (!reg || reg == 0x180) { m->regs[reg / 4] &= ~value; return; } /* W1C */
    if (reg == 0x88 || reg == 0x98) return; /* status W1C, busy is read-only */
    if (reg == 0x190) {
        if (value == 0x8000) { if (!m->mii_stuck) m->regs[reg / 4] = 0; return; }
        m->mii_ops++; m->regs[reg / 4] = 0x8000;
        if (m->mii_stuck) return;
        m->regs[reg / 4] = value;
        unsigned phy = (value >> 5) & 31, r = value & 31;
        if (phy != m->phy_address || m->missing_phy || m->mii_error || m->fail_mii_at == m->mii_ops) {
            m->regs[0x180 / 4] |= 1; m->regs[0x194 / 4] = 0xffff; return;
        }
        if (value & 0x400) {
            unsigned v = m->regs[0x194 / 4] & 0xffff;
            CHECK(m->phy_log_count < ARRAY_SIZE(m->phy_log));
            m->phy_log[m->phy_log_count].reg = r; m->phy_log[m->phy_log_count++].value = v;
            m->phy[r] = v;
            if (!r && (v & 0x8000)) {
                m->phy_resets++;
                if (!m->phy_reset_stuck) m->phy[r] &= ~0x8000u;
            }
        } else {
            m->regs[0x194 / 4] = m->phy[r];
            if (r == 1 && m->latch_reads) { m->latch_reads--; m->regs[0x194 / 4] &= ~4u; }
        }
        return;
    }
    m->regs[reg / 4] = value;
    if (reg == 0x144) {
        if (value & 0x10) { m->reset_count++; m->tx_cursor = m->rx_cursor = 0; }
        if (m->reset_stuck) m->regs[reg / 4] |= 0x10;
        if (value & 2) m->regs[0x130 / 4] = m->setup_stuck ? 0 : 0x80000000;
        if (value & 1) nf_model_tx(m);
    }
    if ((reg == 0x84 || reg == 0x94) && (value & 1)) {
        if (model_get(m->bus.pci + 4, 2) & 4) CHECK(m->regs[0x104 / 4] && m->regs[0x100 / 4]);
        else { CHECK(reg == 0x84); m->warm_recovery++; }
    }
}
static void nf_model_port_write(void *arg, uint16_t port, uint32_t value, unsigned width)
{
    struct nf_model *m = arg;
    if (port == 0xcfc && (value & 4) && !(model_get(m->bus.pci + 4, 2) & 4)) nf_model_dma_ready(m);
    model_write(&m->bus, port, value, width);
}
static int nf_model_delay(void *arg, uint32_t us)
{ struct nf_model *m = arg; CHECK(host_flags & 0x200); cycles += us; return m->delay_error ? -110 : 0; }
static void nf_model_setup(struct nf_model *m, struct netif *d, unsigned id)
{
    memset(m, 0, sizeof(*m)); model_setup(&m->bus, d, M_RTL);
    functions[1].vendor = 0x10de; functions[1].device = id; functions[1].command = 2;
    functions[1].bar[0] = 0xf0000000; model_put(m->bus.pci + 4, 0xabcd0002, 4);
    m->regs[0xa8 / 4] = 0x00123456; m->regs[0xac / 4] = 0x5254;
    m->phy_address = 1; m->phy[1] = 0x782c; m->phy[2] = 0x1234; m->phy[3] = 0x5678;
    m->phy[4] = 1; m->phy[5] = 0x5e1; m->tx_auto = true;
    shutting_down = net_sleeping = false; device_count = 0;
}
static int nf_model_attach(struct nf_model *m, struct netif *d)
{
    struct net_io io = {m, model_read, nf_model_port_write, model_now, model_sleep, nf_model_delay,
                        nf_model_read, nf_model_write};
    return netif_attach(d, &functions[1], &io);
}
static bool nf_model_rx(struct nf_model *m, const uint8_t *data, unsigned length, unsigned extra)
{
    if (!(m->regs[0x94 / 4] & 1)) return false;
    bool own = !memcmp(data, m->bus.device->address, 6);
    bool group = data[0] & 1;
    if (!(m->regs[0x8c / 4] & 0x80) && !own && !group) return false;
    CHECK(model_get(m->bus.pci + 4, 2) & 4);
    uint32_t *r = nf_model_desc(m, false, m->rx_cursor);
    if (!(r[1] & 0x80000000)) { m->regs[0] |= 4; return false; }
    CHECK((r[1] & 0xffff) == 1564 && length <= 1564);
    CHECK(r[0] == m->bus.device->dma_phys + 4096 + m->rx_cursor * 2048);
    memcpy(model_dma(r[0], length), data, length);
    r[1] = 0x10000 | length | extra; m->regs[0] |= 2; m->rx_packets++;
    m->rx_cursor = (m->rx_cursor + 1) % 8; return true;
}
static void nf_model_irq(struct nf_model *m, struct netif *d, bool expected)
{
    unsigned ops = m->mii_ops, pages = page_count, slept = sleeps;
    uint32_t flags = irq_save(); CHECK(netif_irq(d) == expected); irq_restore(flags);
    CHECK(m->mii_ops == ops && page_count == pages && sleeps == slept);
    if (expected) CHECK(!m->regs[1]);
}
static void nf_model_link(struct nf_model *m, struct netif *d, bool up)
{
    m->phy[1] = up ? 0x782c : 0x7828; m->regs[0] |= 0x40; m->regs[0x180 / 4] |= 8;
    nf_model_irq(m, d, true); netif_poll(d);
    CHECK(d->link == (up ? NET_LINK_UP : NET_LINK_DOWN));
}
static void test_forcedeth_traffic(unsigned id)
{
    struct nf_model m; struct netif d; nf_model_setup(&m, &d, id);
    CHECK(!nf_model_attach(&m, &d));
    CHECK(d.driver == &net_forcedeth && d.running && d.link == NET_LINK_UP && d.phy == 1);
    CHECK(d.speed == 100 && d.duplex == 2 && !memcmp(d.address, nf_model_mac, 6));
    CHECK(m.warm_recovery == 1);
    CHECK((m.phy[4] & 0xde0) == 0xde0 && (m.phy[0] & 0x1200) == 0x1200 && m.phy_resets == 1);
    CHECK(m.regs[1] == 0xff && m.regs[0x8c / 4] == 0x7f0028);
    CHECK(!m.regs[0xb8 / 4] && !m.regs[0xbc / 4] && m.regs[0xb0 / 4] == 1);
    uint8_t frame[NET_FRAME_MAX]; memset(frame, 0x42, sizeof(frame)); memcpy(frame, d.address, 6);
    frame[12] = 8; frame[13] = 0;
    for (unsigned i = 0; i < 32; i++) {
        unsigned len = i % 3 == 0 ? 14 : i % 3 == 1 ? 60 : NET_FRAME_MAX;
        CHECK(!netif_transmit(&d, d.generation, frame, len));
        CHECK(m.transmitted_length == (len < 60 ? 60 : len) && !memcmp(frame, m.transmitted, len));
        for (unsigned j = len; j < 60; j++) CHECK(!m.transmitted[j]);
        CHECK(nf_model_rx(&m, frame, len < 60 ? 60 : len, 0));
        if (i & 1) nf_model_irq(&m, &d, true); /* also retire with lost TX IRQ */
        CHECK(netif_poll(&d));
        struct net_packet p; CHECK(netif_pop(&d, &p));
        CHECK(p.length == (len < 60 ? 60 : len) && !memcmp(p.data, frame, len));
    }
    CHECK(d.stats.tx_completed == 32 && d.stats.rx_packets == 32);
    nf_model_irq(&m, &d, false);
    nf_model_link(&m, &d, false); CHECK(!nf_model_rx(&m, frame, 60, 0));
    CHECK(!netif_promiscuous(&d, d.generation, true) && !m.regs[0x94 / 4]);
    CHECK(!netif_promiscuous(&d, d.generation, false) && !m.regs[0x94 / 4]);
    nf_model_link(&m, &d, true);
    m.latch_reads = 1; CHECK(nf_link(&d) == NET_LINK_UP);
    m.phy[1] &= ~0x20; g_ticks += 1000; netif_poll(&d); CHECK(d.link == NET_LINK_DOWN);
    m.phy[1] |= 0x20; g_ticks += 1000; netif_poll(&d); CHECK(d.link == NET_LINK_UP);
    frame[0] = 1; CHECK(nf_model_rx(&m, frame, 60, 0)); CHECK(netif_poll(&d));
    struct net_packet p; CHECK(netif_pop(&d, &p)); CHECK(d.stats.rx_nonunicast);
    frame[0] = 0x54; CHECK(!nf_model_rx(&m, frame, 60, 0));
    CHECK(!netif_promiscuous(&d, d.generation, true));
    CHECK(nf_model_rx(&m, frame, 60, 0)); CHECK(netif_poll(&d));
    CHECK(netif_pop(&d, &p)); CHECK(!netif_promiscuous(&d, d.generation, false));
    CHECK(!nf_model_rx(&m, frame, 60, 0));
    memcpy(frame, d.address, 6);
    for (unsigned i = 0; i < NET_QUEUE_MAX + 3; i++) { CHECK(nf_model_rx(&m, frame, 60, 0)); netif_poll(&d); }
    CHECK(d.queue_count == NET_QUEUE_MAX && d.stats.rx_dropped == 3);
    CHECK(!netif_stop(&d) && !page_count && releases == 3 && irq_removes == 1 && unmap_calls == 1);
    CHECK(m.regs[0xa8 / 4] == 0x00123456 && m.regs[0xac / 4] == 0x5254 && !(m.regs[0x10c / 4] & 0x8000));
}
static void test_forcedeth_errors(void)
{
    struct nf_model m; struct netif d; uint8_t frame[1564] = {0}; struct net_packet p;
    nf_model_setup(&m, &d, 0x0066); CHECK(!nf_model_attach(&m, &d)); memcpy(frame, d.address, 6);
    frame[12] = 8;
    const unsigned bad[] = {0x40800000,0x41000000,0x42000000,0x48000000,0x50000000,0x40020000};
    for (unsigned i = 0; i < ARRAY_SIZE(bad); i++) {
        CHECK(nf_model_rx(&m, frame, 60, bad[i])); CHECK(!netif_poll(&d)); CHECK(!d.quarantined && !d.queue_count);
    }
    CHECK(d.stats.rx_errors == ARRAY_SIZE(bad));
    CHECK(nf_model_rx(&m, frame, 61, 0x60040000)); CHECK(netif_poll(&d));
    CHECK(netif_pop(&d, &p) && p.length == 60); /* soft framing subtract-one */
    frame[12] = 0; frame[13] = 46;
    CHECK(nf_model_rx(&m, frame, 80, 0x44000000)); CHECK(netif_poll(&d));
    CHECK(netif_pop(&d, &p) && p.length == 60); /* ERROR4 trim from 802.3 length */
    frame[13] = 90; CHECK(nf_model_rx(&m, frame, 80, 0x44000000)); CHECK(!netif_poll(&d));
    frame[12] = 8; frame[13] = 0;
    m.tx_error = true; CHECK(!netif_transmit(&d, d.generation, frame, 60)); netif_poll(&d);
    CHECK(d.stats.tx_errors == 1 && !d.quarantined);
    m.tx_error = false; m.retry_error = true;
    uint32_t seed = m.regs[0x9c / 4]; CHECK(!netif_transmit(&d, d.generation, frame, 60)); netif_poll(&d);
    CHECK(d.stats.tx_errors == 2 && !d.quarantined && m.regs[0x9c / 4] != seed);
    CHECK(!netif_stop(&d));
    for (unsigned scenario = 0; scenario < 8; scenario++) {
        nf_model_setup(&m, &d, 0x0066); CHECK(!nf_model_attach(&m, &d));
        if (scenario == 0) { nf_model_desc(&m, false, 0)[0]++; }
        if (scenario == 1) { nf_model_desc(&m, false, 0)[1] = 0x10000 | 1600; }
        if (scenario == 2) { m.tx_auto = false; CHECK(!netif_transmit(&d, d.generation, frame, 60)); nf_model_desc(&m, true, 0)[0]++; }
        if (scenario == 3) { m.tx_auto = false; for (unsigned i = 0; i < 4; i++) CHECK(!netif_transmit(&d, d.generation, frame, 60)); CHECK(netif_transmit(&d, d.generation, frame, 60) == -16); g_ticks += NET_TX_TIMEOUT_MS; }
        if (scenario == 4) m.absent = true;
        if (scenario == 5) { m.mii_stuck = true; g_ticks += 1000; }
        if (scenario == 6) m.regs[0] |= 0x8200;
        if (scenario == 7) { m.stop_stuck = true; CHECK(netif_stop(&d)); }
        else netif_poll(&d);
        CHECK(d.quarantined && page_count == 7 && !releases && !unmap_calls);
        CHECK(!(model_get(m.bus.pci + 4, 2) & 4));
    }
}
static void test_forcedeth_admission(void)
{
    struct nf_model m; struct netif d;
    for (unsigned scenario = 0; scenario < 13; scenario++) {
        nf_model_setup(&m, &d, 0x0066);
        if (scenario == 0) functions[1].device = 0x0086;
        if (scenario == 1) g_boot.flags |= CBI_F_SAFE_MODE;
        if (scenario == 2) functions[1].bar[0] |= 1;
        if (scenario == 3) m.regs[0x84 / 4] = 1; /* firmware active: zero device writes */
        if (scenario == 4) claim_fail = 1;
        if (scenario == 5) allocation_fail = 1;
        if (scenario == 6) map_fail = true;
        if (scenario == 7) m.missing_phy = true;
        if (scenario == 8) m.phy_reset_stuck = true;
        if (scenario == 9) m.setup_stuck = true;
        if (scenario == 10) m.reset_stuck = true;
        if (scenario == 11) m.regs[0xa8 / 4] = m.regs[0xac / 4] = 0;
        if (scenario == 12) m.mii_stuck = true;
        CHECK(nf_model_attach(&m, &d) < 0);
        if (scenario <= 6) CHECK(!m.writes && !page_count && !irq_adds);
        if (scenario == 0 || scenario == 1 || scenario == 2) CHECK(!resource_count && !map_calls && !config_writes);
        if (scenario == 8 || scenario == 9 || scenario == 12) CHECK(g_ticks < 2500);
    }
    nf_model_setup(&m, &d, 0x01c3);
    m.regs[0xa8 / 4] = 0x12005452; m.regs[0xac / 4] = 0x5634; m.regs[0x10c / 4] = 0x8000;
    m.phy_address = 0; CHECK(!nf_model_attach(&m, &d));
    CHECK(!memcmp(d.address, nf_model_mac, 6) && !d.phy); CHECK(!netif_stop(&d));
    nf_model_setup(&m, &d, 0x0066); m.phy[0] = 0x0800;
    CHECK(!nf_model_attach(&m, &d) && !(m.phy[0] & 0x0800)); CHECK(!netif_stop(&d));
}
static void test_forcedeth_power(void)
{
    struct nf_model m; struct netif *d = devices[0]; nf_model_setup(&m, d, 0x0066);
    CHECK(!nf_model_attach(&m, d)); device_count = 1;
    CHECK(!netif_promiscuous(d, d->generation, true));
    unsigned pages = page_count; gen_t gen = d->generation; uint8_t *dma = d->dma;
    for (unsigned cycle = 0; cycle < 2; cycle++) {
        uint8_t frame[60] = {0}; memcpy(frame, d->address, 6);
        m.tx_auto = false;
        unsigned transmitted = m.tx_packets;
        uint64_t errors = d->stats.tx_errors;
        CHECK(!netif_transmit(d, d->generation, frame, 60));
        CHECK(nf_model_rx(&m, frame, 60, 0)); /* leave both rings outstanding */
        CHECK(!net_power_suspend() && d->suspended && !d->running);
        CHECK(!m.regs[1] && !(model_get(m.bus.pci + 4, 2) & 4));
        CHECK(d->stats.tx_errors == errors + 1);
        for (unsigned i = 0; i < 4; i++) CHECK(!d->tx_used[i]);
        m.regs[0xa8 / 4] = m.regs[0xac / 4] = m.regs[0x10c / 4] = 0;
        CHECK(!net_power_resume() && d->running && d->ready && !d->suspended);
        CHECK(d->generation == gen && d->dma == dma && page_count == pages && !releases);
        CHECK(!memcmp(d->address, nf_model_mac, 6) && (m.regs[0x8c / 4] & 0x80));
        CHECK(m.regs[1] == 0xff && !d->quarantined);
        m.tx_auto = true; nf_model_tx(&m);
        CHECK(m.tx_packets == transmitted && !netif_poll(d) && !d->queue_count);
        CHECK(!netif_transmit(d, d->generation, frame, 60));
        CHECK(nf_model_rx(&m, frame, 60, 0) && netif_poll(d));
        struct net_packet packet; CHECK(netif_pop(d, &packet) && !memcmp(packet.data, frame, 60));
    }
    CHECK(!netif_stop(d)); device_count = 0;
    nf_model_setup(&m, d, 0x0066); CHECK(!nf_model_attach(&m, d)); device_count = 1;
    CHECK(!net_power_suspend()); m.setup_stuck = true;
    CHECK(net_power_resume() < 0 && d->quarantined && !d->suspended);
    CHECK(page_count == 7 && !releases && !unmap_calls); device_count = 0;
    nf_model_setup(&m, d, 0x0066); CHECK(!nf_model_attach(&m, d)); device_count = 1;
    m.stop_stuck = true;
    CHECK(net_power_suspend() < 0 && d->quarantined && !d->suspended);
    CHECK(page_count == 7 && !releases && !unmap_calls); device_count = 0;
}
static void nf_model_phy_id(struct nf_model *m, unsigned oui, unsigned model, unsigned rev)
{
    m->phy[2] = (oui >> 6) & 0x3ff;
    m->phy[3] = ((oui & 0x3f) << 10) | model;
    m->phy[0x17] = rev;
}
static void nf_expect_phy_write(const struct nf_model *m, unsigned *at, unsigned reg, unsigned value)
{
    /* Check ordered sequences while allowing the generic AN/reset writes. */
    while (*at < m->phy_log_count && m->phy_log[*at].reg != reg) (*at)++;
    if (*at >= m->phy_log_count || m->phy_log[*at].value != value)
        fprintf(stderr, "PHY trace %x:%x at=%u expected reg=%u value=%x got=%x\n", m->phy[2], m->phy[3], *at,
                reg, value, *at < m->phy_log_count ? m->phy_log[*at].value : 0xffff);
    CHECK(*at < m->phy_log_count && m->phy_log[*at].reg == reg && m->phy_log[*at].value == value);
    (*at)++;
}
static void test_forcedeth_phys(void)
{
    struct nf_model m; struct netif d;
    for (unsigned kind = 0; kind < 7; kind++) {
        nf_model_setup(&m, &d, 0x0066);
        if (kind == 0) nf_model_phy_id(&m, 0x03f1, 0x10, 0); /* Cicada */
        if (kind == 1) nf_model_phy_id(&m, 0x01c1, 0x10, 0); /* Vitesse */
        if (kind == 2) nf_model_phy_id(&m, 0x0732, 0x110, 0); /* RTL8211B */
        if (kind == 3) nf_model_phy_id(&m, 0x0732, 0x110, 1); /* RTL8211C */
        if (kind == 4) nf_model_phy_id(&m, 0x0732, 0x200, 0); /* RTL8201 */
        if (kind == 5) nf_model_phy_id(&m, 0x0020, 0x200, 0); /* hardcoded RTL ID1=0 */
        if (kind == 6) nf_model_phy_id(&m, 0x5043, 0x220, 0); /* E3016 erratum */
        m.regs[0xc0 / 4] = 0x10000000;
        CHECK(!nf_model_attach(&m, &d));
        unsigned at = 0;
        if (kind == 0) {
            nf_expect_phy_write(&m, &at, 0x17, 0x1200);
            nf_expect_phy_write(&m, &at, 0x1c, 4);
            nf_expect_phy_write(&m, &at, 0x16, 0x2000);
        }
        if (kind == 1) {
            const unsigned reg[] = {31,16,18,17,16,16,18,17,16,16,18,17,16,31};
            const unsigned val[] = {0x52b5,0xaf8a,0,8,0x8f8a,0xaf86,8,8,0x8f86,0xaf82,8,0x108,0x8f82,0};
            for (unsigned i = 0; i < ARRAY_SIZE(reg); i++) nf_expect_phy_write(&m, &at, reg[i], val[i]);
        }
        if (kind == 2) {
            const unsigned reg[] = {31,25,31,19,20,24,31};
            const unsigned val[] = {0,0x8e00,1,0xad17,0xfb54,0xf5c7,0};
            for (unsigned repeat = 0; repeat < 2; repeat++)
                for (unsigned i = 0; i < ARRAY_SIZE(reg); i++) nf_expect_phy_write(&m, &at, reg[i], val[i]);
        }
        if (kind == 3) {
            nf_expect_phy_write(&m, &at, 17, 8);
            nf_expect_phy_write(&m, &at, 31, 5);
            nf_expect_phy_write(&m, &at, 1, 0x7a2c);
            nf_expect_phy_write(&m, &at, 31, 0);
            CHECK(!m.phy_resets && sleeps == 2);
        }
        if (kind == 4 || kind == 5) {
            nf_expect_phy_write(&m, &at, 31, 1);
            nf_expect_phy_write(&m, &at, 25, 1);
            nf_expect_phy_write(&m, &at, 31, 0);
        }
        if (kind == 6) nf_expect_phy_write(&m, &at, 28, 0);
        CHECK(!d.quarantined && !netif_stop(&d));
        if (kind == 4 || kind == 5) {
            nf_expect_phy_write(&m, &at, 31, 1);
            nf_expect_phy_write(&m, &at, 25, 3);
            nf_expect_phy_write(&m, &at, 31, 0);
        }
    }
    /* Copper Gigabit ability is advertised only on an RGMII interface. */
    for (unsigned rgmii = 0; rgmii < 2; rgmii++) {
        nf_model_setup(&m, &d, 0x0066); m.phy[1] |= 0x100;
        m.phy[9] = 0x100; m.phy[10] = 0x800; m.regs[0xc0 / 4] = rgmii ? 0x10000000 : 0;
        CHECK(!nf_model_attach(&m, &d)); CHECK(d.speed == (rgmii ? 1000u : 100u));
        CHECK((m.phy[9] & 0x300) == (rgmii ? 0x200 : 0)); CHECK(!netif_stop(&d));
    }
    /* Every 10/100 duplex decision synchronizes the MAC; loss of AN cannot
     * publish carrier. Pause reception is disabled for half duplex. */
    const unsigned modes[] = {0x100,0x80,0x40,0x20};
    for (unsigned i = 0; i < ARRAY_SIZE(modes); i++) {
        nf_model_setup(&m, &d, 0x0066); m.phy[5] = modes[i];
        CHECK(!nf_model_attach(&m, &d));
        CHECK(d.speed == (i < 2 ? 100u : 10u) && d.duplex == ((i & 1) ? 1u : 2u));
        CHECK(!(m.regs[0x8c / 4] & 8)); CHECK(!netif_stop(&d));
    }
}
static void test_forcedeth_fallback(void)
{
    struct nf_model m; struct netif d; uint8_t frame[60] = {0};
    for (unsigned failure = 0; failure < 2; failure++) {
        nf_model_setup(&m, &d, 0x0066);
        if (failure) irq_add_fail = 1; else claim_fail = 2;
        CHECK(!nf_model_attach(&m, &d) && d.running && !d.irq_attached && !m.regs[1]);
        memcpy(frame, d.address, 6); CHECK(!netif_transmit(&d, d.generation, frame, 60));
        CHECK(nf_model_rx(&m, frame, 60, 0) && netif_poll(&d));
        CHECK(d.stats.tx_completed == 1); CHECK(!netif_stop(&d));
    }
    nf_model_setup(&m, &d, 0x0066); CHECK(!nf_model_attach(&m, &d));
    memcpy(frame, d.address, 6);
    for (unsigned i = 0; i < 8; i++) CHECK(nf_model_rx(&m, frame, 60, 0));
    CHECK(!nf_model_rx(&m, frame, 60, 0)); /* ring exhausted, RX_NOBUF */
    for (unsigned i = 0; i < 8; i++) CHECK(netif_poll(&d));
    CHECK(!d.quarantined && nf_model_rx(&m, frame, 60, 0)); CHECK(netif_poll(&d));
    CHECK(!netif_stop(&d));
    /* A failure of an identified PHY read is fatal; absent scan addresses
     * are allowed, including a successful match at address 31. */
    nf_model_setup(&m, &d, 0x0066); m.phy_address = 31;
    CHECK(!nf_model_attach(&m, &d) && d.phy == 31);
    m.mii_error = true; g_ticks += 1000; netif_poll(&d); CHECK(d.quarantined);
    nf_model_setup(&m, &d, 0x0066); m.delay_error = true;
    CHECK(nf_model_attach(&m, &d) < 0 && d.quarantined);
}
static void test_forcedeth_pause(void)
{
    struct nf_model m; struct netif d;
    nf_model_setup(&m, &d, 0x0066); CHECK(!nf_model_attach(&m, &d));
    /* Literal Linux RX-pause table; bits index CAP=1, ASYM=2. Keep speed
     * unchanged so each filter-only transition must still reach the MAC. */
    const unsigned enabled_peers[] = {0x0, 0xa, 0x0, 0xe};
    for (unsigned local = 0; local < 4; local++) {
        for (unsigned peer = 0; peer < 4; peer++) {
            m.phy[4] = 0x101 | (local << 10);
            m.phy[5] = 0x101 | (peer << 10);
            g_ticks += 1000; netif_poll(&d);
            bool expected = (enabled_peers[local] >> peer) & 1;
            CHECK(d.link == NET_LINK_UP && d.speed == 100 && d.duplex == 2);
            CHECK(!!(m.regs[0x8c / 4] & 8) == expected);
            CHECK((m.regs[0x84 / 4] & 1) && (m.regs[0x94 / 4] & 1));
            CHECK(!d.quarantined);
        }
    }
    m.phy[4] = m.phy[5] = 0xc81;
    g_ticks += 1000; netif_poll(&d);
    CHECK(d.duplex == 1 && !(m.regs[0x8c / 4] & 8));
    m.phy[4] = m.phy[5] = 0xd01; m.phy[1] &= ~0x20;
    g_ticks += 1000; netif_poll(&d);
    CHECK(d.link == NET_LINK_DOWN && !(m.regs[0x8c / 4] & 8));
    m.phy[1] |= 0x20;
    g_ticks += 1000; netif_poll(&d);
    CHECK(d.link == NET_LINK_UP && (m.regs[0x8c / 4] & 8));
    CHECK(!netif_stop(&d));
}
static void test_forcedeth(void)
{
    test_forcedeth_traffic(0x01c3); test_forcedeth_traffic(0x0066);
    test_forcedeth_errors(); test_forcedeth_admission(); test_forcedeth_power();
    test_forcedeth_phys(); test_forcedeth_fallback(); test_forcedeth_pause();
    puts("PASS forcedeth: MCP/nForce2 MMIO/PHY/DMA, traffic/wrap, IRQ/poll, filters/link, faults, admission, suspend/resume");
}
