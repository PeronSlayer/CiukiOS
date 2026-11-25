/* SPDX-License-Identifier: GPL-2.0-only
 * Hardware-facing RTL8169 PCI register/DMA model, using literal encodings.
 * Included in the existing production netif/registry/power harness. */
struct r69_model {
    struct model fixture;
    uint16_t phy[4][32], page;
    struct r69_phy_reg writes[256];
    unsigned write_count, tx_cursor, rx_cursor, tx_packets, rx_packets, delay_us;
    unsigned byte_writes, desc_order;
    struct r69_counters tally;
    unsigned tally_order, tally_dumps, pci_error_acks;
    unsigned tx_poll_writes, drop_polls, tx_limit, phy_reset_ms, gigabit_accesses;
    unsigned mdio_commands, mdio_fail_command, generic_probes, phy_resumes;
    uint16_t phy_speed_ability;
    uint64_t phy_resume_started;
    uint64_t phy_reset_started, phy_reset_cleared;
    uint8_t wire[NET_FRAME_MAX];
    unsigned wire_length;
    bool absent, mdio_stuck, phy_stuck, reset_stuck, tx_hold, tx_error, no_irq;
    bool delay_fail, started;
    bool tally_stuck, tally_defer, msi_stuck, phy_reset_active;
    bool enforce_resume_delay, resume_wait;
};
static void r69_model_tally_complete(struct r69_model *h)
{
    uint32_t addr = model_get(h->fixture.reg + 0x10, 4);
    CHECK((addr & ~0x3fu) == h->fixture.device->dma_phys + 512);
    CHECK((addr & 9) == 8 && !model_get(h->fixture.reg + 0x14, 4));
    memcpy(model_dma(addr & ~0x3fu, 64), &h->tally, 64);
    model_put(h->fixture.reg + 0x10, addr & ~8u, 4);
}
static uint32_t r69_model_read(void *arg, uint16_t port, unsigned width)
{
    struct r69_model *h = arg;
    if (port >= 0xcfc && port <= 0xcff) {
        unsigned reg = (h->fixture.cfg_address & 0xfc) + port - 0xcfc;
        if (((h->fixture.cfg_address >> 11) & 31) == 1) return reg == 0x60 ? 0x0b0b0b0b : 0;
        return model_get(h->fixture.pci + reg, width);
    }
    if (port == 0x4d1) return 8;
    CHECK(port >= 0x1000 && port + width <= 0x1100);
    if (h->absent) return width == 1 ? 0xff : width == 2 ? 0xffff : UINT32_MAX;
    if (port == 0x1037) return h->fixture.reg[0x37] | 1; /* RxBufEmpty is status, not an enable bit */
    return model_get(h->fixture.reg + (port - 0x1000), width);
}
static void r69_model_tx(struct r69_model *h)
{
    struct netif *d = h->fixture.device;
    CHECK(h->started && (model_get(h->fixture.pci + 4, 2) & 4));
    if (h->tx_hold) return;
    for (unsigned n = 0; n < 4; n++) {
        if (h->tx_limit && n == h->tx_limit) break;
        unsigned i = h->tx_cursor;
        struct nic_desc *t = model_dma(model_get(h->fixture.reg + 0x20, 4) + i * 16, 16);
        if (!(t->word[0] & 0x80000000)) break;
        CHECK((t->word[0] & 0x30000000) == 0x30000000 && !t->word[1] && !t->word[3]);
        CHECK(t->word[2] == nic_buffer_phys(d, true, i));
        unsigned bytes = t->word[0] & 0xffff;
        CHECK(bytes >= 60 && bytes <= NET_FRAME_MAX);
        memcpy(h->wire, model_dma(t->word[2], bytes), bytes); h->wire_length = bytes; h->tx_packets++;
        bool end = !!(t->word[0] & 0x40000000); CHECK(end == (i == 3));
        t->word[0] &= ~0x80000000u;
        if (h->tx_error) { t->word[0] |= 0x800000; h->tally.tx_errors++; }
        else h->tally.tx_packets++;
        if (!h->no_irq) h->fixture.reg[0x3e] |= h->tx_error ? 8 : 4;
        h->tx_cursor = end ? 0 : i + 1;
    }
}
static void r69_model_write(void *arg, uint16_t port, uint32_t value, unsigned width)
{
    struct r69_model *h = arg; struct netif *d = h->fixture.device;
    if (port == 0xcf8) { CHECK(width == 4); h->fixture.cfg_address = value; return; }
    if (port >= 0xcfc && port <= 0xcff) {
        unsigned reg = (h->fixture.cfg_address & 0xfc) + port - 0xcfc;
        if (reg == 4) { CHECK(width == 2); config_writes++; }
        else if (reg == 6) {
            CHECK(width == 2 && !(value & ~0xf900u)); h->pci_error_acks++;
            if (!h->fixture.config_reject) model_put(h->fixture.pci + reg,
                model_get(h->fixture.pci + reg, 2) & ~value, 2);
            return;
        }
        else { CHECK((reg == 0x0c || reg == 0x0d) && width == 1); h->byte_writes++; }
        if (!h->fixture.config_reject) model_put(h->fixture.pci + reg, value, width);
        return;
    }
    CHECK(port >= 0x1000 && port + width <= 0x1100);
    unsigned reg = port - 0x1000; h->fixture.writes++;
    CHECK(d->claims[0] >= 0 && registry_valid(d->claims[0], d->claim_generation[0]));
    if (h->absent) return;
    if (reg == 0x3c || reg == 0x3e || reg == 0xe0 || reg == 0xe2 || reg == 0xda) CHECK(width == 2);
    if (reg == 0x37 || reg == 0x38 || reg == 0x50 || reg == 0x82 || reg == 0xec) CHECK(width == 1);
    if (reg == 0x3e) { model_put(h->fixture.reg + reg, model_get(h->fixture.reg + reg, 2) & ~value, 2); return; }
    if (reg == 0x40) value = (value & ~0xfcf00000u) | (model_get(h->fixture.reg + reg, 4) & 0xfcf00000u);
    if (reg == 0x53) {
        CHECK(width == 1 && h->fixture.reg[0x50] == 0xc0);
        if (h->msi_stuck) value |= 0x20;
    }
    if (reg == 0x14) { CHECK(width == 4 && !value); h->tally_order = 1; }
    if (reg == 0x10 && value) {
        CHECK(width == 4 && h->started && (model_get(h->fixture.pci + 4, 2) & 4));
        CHECK(!(value & 1)); /* no CounterReset on these early chips */
        if (value & 8) { CHECK(h->tally_order == 2); h->tally_order = 3; h->tally_dumps++; }
        else { CHECK(h->tally_order == 1 && !(value & 63)); h->tally_order = 2; }
    }
    if (reg == 0x60) {
        CHECK(width == 4 && (host_flags & 0x200)); unsigned r = (value >> 16) & 31;
        h->mdio_commands++;
        if (h->mdio_stuck || h->mdio_commands == h->mdio_fail_command) {
            model_put(h->fixture.reg + reg, value, width); return;
        }
        if (h->resume_wait && r != 31) {
            if (h->enforce_resume_delay) CHECK(g_ticks >= h->phy_resume_started + 20);
            h->resume_wait = false;
        }
        if (!h->page && (r == 9 || r == 15)) h->gigabit_accesses++;
        if (!h->page && h->phy_reset_cleared && (r == 1 || r == 4 || r == 9 || r == 15))
            CHECK(g_ticks >= h->phy_reset_cleared + 1);
        if (value & 0x80000000) {
            CHECK(h->write_count < ARRAY_SIZE(h->writes));
            h->writes[h->write_count++] = (struct r69_phy_reg){r, value};
            if (r == 31) h->page = value & 0xffff;
            else {
                CHECK(h->page < 4); uint16_t v = value;
                if (!h->page && !r && (v & 0x8000)) {
                    CHECK(v & 0x200); /* genphy_soft_reset restarts autoneg */
                    h->phy_reset_active = true; h->phy_reset_started = g_ticks;
                    h->phy_reset_cleared = 0;
                }
                if (!h->page && !r && !(v & 0x8800) &&
                    ((h->phy[0][0] & 0x800) || !h->phy_resumes)) {
                    h->phy_resume_started = g_ticks; h->phy_resumes++;
                    h->resume_wait = h->phy[0][3] == 0xc800;
                }
                h->phy[h->page][r] = v;
            }
            model_put(h->fixture.reg + reg, 0, 4);
        } else {
            CHECK(h->page < 4 || (h->page == 0xa61 && r == 0x13));
            if (!h->page && !r && h->phy_reset_active && !h->phy_stuck &&
                g_ticks >= h->phy_reset_started + h->phy_reset_ms) {
                h->phy[0][0] &= ~0x8000;
                h->phy_reset_active = false; h->phy_reset_cleared = g_ticks;
            }
            uint16_t v;
            if (h->page == 0xa61 && r == 0x13) { v = h->phy_speed_ability; h->generic_probes++; }
            else v = r == 31 ? h->page : h->phy[h->page][r];
            model_put(h->fixture.reg + reg, 0x80000000 | v, 4);
        }
        return;
    }
    if (reg == 0x37 && (value & 0x10)) {
        h->fixture.stop_count++;
        if (!h->reset_stuck) {
            h->started = false; h->tx_cursor = h->rx_cursor = 0;
            h->fixture.reg[reg] = 0;
            memset(h->fixture.reg, 0, 6); /* reset loses MAC; resume must restore */
            memset(h->fixture.reg + 0x10, 0, 8); /* reset aborts tally DMA, not counters */
        } else h->fixture.reg[reg] = value;
        return;
    }
    if (reg == 0x24) { CHECK(width == 4 && !value); h->desc_order = 1; }
    if (reg == 0x20 && value) { CHECK(h->desc_order == 1 && !(value & 255)); h->desc_order = 2; }
    if (reg == 0xe8) { CHECK(width == 4 && !value); h->desc_order = 3; }
    if (reg == 0xe4 && value) { CHECK(h->desc_order == 3 && !(value & 255)); h->desc_order = 4; }
    if (reg == 0x37 && value == 0x0c) {
        CHECK(h->desc_order == 4 && (model_get(h->fixture.pci + 4, 2) & 4));
        CHECK(!memcmp(h->fixture.reg, second_mac, 6));
        CHECK(!(h->fixture.reg[0x53] & 0x20));
        CHECK(model_get(h->fixture.reg + 0xe0, 2) == (d->media_control <= 3 ? 0x4008 : d->media_control == 5 ? 0x48 : 8));
        CHECK(model_get(h->fixture.reg + 0x20, 4) == d->dma_phys + 256);
        CHECK(model_get(h->fixture.reg + 0xe4, 4) == d->dma_phys);
        for (unsigned i = 0; i < 8; i++) {
            struct nic_desc *r = model_dma(d->dma_phys + i * 16, 16);
            CHECK(r->word[0] == (0x80000000u | (i == 7 ? 0x40000000 : 0) | 1536));
            CHECK(!r->word[1] && r->word[2] == d->dma_phys + 4096 + i * 2048 && !r->word[3]);
        }
        h->started = true;
    }
    model_put(h->fixture.reg + reg, value, width);
    if (reg == 0x10 && (value & 8) && !h->tally_stuck && !h->tally_defer) r69_model_tally_complete(h);
    if (reg == 0x38) {
        CHECK(value == 0x40); h->tx_poll_writes++;
        if (h->drop_polls) h->drop_polls--; else r69_model_tx(h);
    }
}
static int r69_model_delay(void *arg, uint32_t us)
{
    struct r69_model *h = arg; CHECK(host_flags & 0x200);
    h->delay_us += us; cycles += us; return h->delay_fail ? -110 : 0;
}
static void r69_model_setup(struct r69_model *h, struct netif *d, unsigned version)
{
    memset(h, 0, sizeof(*h)); model_setup(&h->fixture, d, M_RTL);
    functions[1].device = 0x8169;
    static const uint32_t cfg[] = {0x00800000, 0x04000000, 0x10000000, 0x18000000, 0x98000000};
    model_put(h->fixture.reg + 0x40, cfg[version - 2], 4);
    h->fixture.reg[0x6c] = 0x13; /* copper, 1000, full, link */
    h->fixture.reg[0x53] = 0x20; /* firmware-selected MSI must be disabled before INTx */
    h->phy[0][0] = 0x1140; h->phy[0][1] = 0x792d;
    h->phy[0][4] = 1; /* IEEE 802.3 selector, preserved by phylib */
    h->phy[0][2] = 0x001c; h->phy[0][3] = 0xc800; h->phy[0][15] = 0x3000;
    shutting_down = net_sleeping = false; device_count = 0;
}
static int r69_model_attach(struct r69_model *h, struct netif *d)
{
    struct net_io io = {h, r69_model_read, r69_model_write, model_now, model_sleep, r69_model_delay, 0, 0};
    return netif_attach(d, &functions[1], &io);
}
static bool r69_model_irq(struct r69_model *h)
{
    uint32_t flags = irq_save(); bool handled = netif_irq(h->fixture.device); irq_restore(flags); return handled;
}
static bool r69_model_receive(struct r69_model *h, const uint8_t *data, unsigned len, uint32_t flags)
{
    CHECK(h->started); struct netif *d = h->fixture.device; unsigned i = h->rx_cursor;
    struct nic_desc *r = model_dma(model_get(h->fixture.reg + 0xe4, 4) + i * 16, 16);
    if (!(r->word[0] & 0x80000000)) { h->fixture.reg[0x3e] |= 0x10; h->tally.rx_missed++; return false; }
    CHECK(r->word[2] == nic_buffer_phys(d, false, i) && !r->word[3]);
    CHECK((r->word[0] & 0x3fff) >= len + 4);
    memcpy(model_dma(r->word[2], len + 4), data, len);
    memset((uint8_t *)model_dma(r->word[2], len + 4) + len, 0x5a, 4);
    r->word[0] = (i == 7 ? 0x40000000 : 0) | flags | (len + 4);
    if (!h->no_irq) h->fixture.reg[0x3e] |= 1;
    h->rx_cursor = i == 7 ? 0 : i + 1; h->rx_packets++; return true;
}
static void r69_test_batch(struct r69_model *h, unsigned version)
{
    const struct r69_phy_reg *b = version <= 3 ? r69_rtl8169s : version == 5 ? r69_rtl8169scd : r69_rtl8169sce;
    unsigned n = version <= 3 ? ARRAY_SIZE(r69_rtl8169s) : version == 5 ? ARRAY_SIZE(r69_rtl8169scd) : ARRAY_SIZE(r69_rtl8169sce);
    if (version == 4) { CHECK(h->phy[2][1] == 0x90d0); return; }
    bool found = false;
    for (unsigned i = 0; i + n <= h->write_count; i++) if (!memcmp(h->writes + i, b, n * sizeof(*b))) found = true;
    CHECK(found);
}
static void r69_test_traffic(void)
{
    for (unsigned version = 2; version <= 6; version++) for (unsigned irq = 0; irq < 2; irq++) {
        struct r69_model h; struct netif d; r69_model_setup(&h, &d, version);
        h.fixture.reg[0x53] |= 1; if (!irq) functions[1].irq_pin = 0;
        CHECK(!r69_model_attach(&h, &d)); r69_test_batch(&h, version);
        CHECK(d.media_control == version && d.speed == 1000 && d.duplex == 2 && d.link == NET_LINK_UP);
        CHECK(h.phy[0][4] == 0x1e1 && h.phy[0][9] == 0x300 && (h.phy[0][0] & 0x1200) == 0x1200);
        CHECK(h.byte_writes == 2 && h.fixture.pci[12] == 8 && h.fixture.pci[13] == 0x40);
        CHECK(model_get(h.fixture.reg + 0xe0, 2) == (version <= 3 ? 0x4008 : version == 5 ? 0x48 : 8));
        CHECK(h.fixture.reg[0x53] == 1);
        if (version >= 5) CHECK(model_get(h.fixture.reg + 0x7c, 4) == (version == 5 ? 0x000fffff : 0x00ffffff));
        CHECK(model_get(h.fixture.reg + 0x44, 4) == 0xe70e && model_get(h.fixture.reg + 8, 4) == UINT32_MAX);
        unsigned writes = h.fixture.writes;
        CHECK(!r69_model_irq(&h) && h.fixture.writes == writes); /* shared IRQ: no cause, no writes */
        CHECK(!netif_promiscuous(&d, d.generation, true) && model_get(h.fixture.reg + 0x44, 4) == 0xe70f);
        CHECK(!netif_promiscuous(&d, d.generation, false));
        uint8_t frame[NET_FRAME_MAX]; for (unsigned i = 0; i < sizeof(frame); i++) frame[i] = i;
        struct net_packet p;
        for (unsigned n = 0; n < 33; n++) {
            unsigned bytes = n & 1 ? sizeof(frame) : 42;
            CHECK(!netif_transmit(&d, d.generation, frame, bytes));
            CHECK(h.wire_length == (bytes < 60 ? 60 : bytes) && !memcmp(h.wire, frame, bytes));
            for (unsigned j = bytes; j < h.wire_length; j++) CHECK(!h.wire[j]);
            if (irq) CHECK(r69_model_irq(&h));
            if (irq) CHECK(!model_get(h.fixture.reg + 0x3c, 2) && !model_get(h.fixture.reg + 0x3e, 2));
            CHECK(r69_model_receive(&h, frame, n & 1 ? 1514 : 60, 0x30000000));
            CHECK(netif_poll(&d) && netif_pop(&d, &p));
            CHECK(p.length == (n & 1 ? 1514 : 60) && !memcmp(p.data, frame, p.length));
        }
        CHECK(d.stats.tx_completed == 33 && d.stats.rx_packets == 33);
        h.no_irq = true;
        CHECK(!netif_transmit(&d, d.generation, frame, 60));
        CHECK(r69_model_receive(&h, frame, 60, 0x30000000)); CHECK(netif_poll(&d));
        CHECK(d.stats.tx_completed == 34 && netif_pop(&d, &p));
        /* Link IRQ and periodic resampling independently observe cable loss. */
        h.fixture.reg[0x6c] = 0; h.fixture.reg[0x3e] |= 0x20;
        CHECK(r69_model_irq(&h)); (void)netif_poll(&d); CHECK(d.link == NET_LINK_DOWN && !d.speed);
        h.fixture.reg[0x6c] = 0x0a; g_ticks += 1000; (void)netif_poll(&d);
        CHECK(d.link == NET_LINK_UP && d.speed == 100 && d.duplex == 1);
        h.fixture.reg[0x6c] = 0x07; g_ticks += 1000; (void)netif_poll(&d);
        CHECK(d.link == NET_LINK_UP && d.speed == 10 && d.duplex == 2);
        CHECK(!netif_stop(&d) && !page_count && releases == (irq ? 3u : 2u));
    }
    puts("PASS r8169: all five XIDs, PHY batches, gigabit autoneg, MAC/filter, IRQ/poll/lost IRQ, bidirectional traffic and ring wrap");
}
static void r69_test_phy_timing(void)
{
    const unsigned reset_ms[] = {0, 150, 500, 600};
    for (unsigned version = 2; version <= 6; version++) for (unsigned i = 0; i < ARRAY_SIZE(reset_ms); i++) {
        struct r69_model h; struct netif d; r69_model_setup(&h, &d, version);
        h.phy_reset_ms = reset_ms[i];
        CHECK(!r69_model_attach(&h, &d));
        CHECK(h.phy_reset_cleared - h.phy_reset_started == (reset_ms[i] ? reset_ms[i] : 50));
        CHECK(g_ticks == h.phy_reset_cleared + 1 && sleeps <= 14);
        CHECK(!(h.phy[0][0] & 0x8c00) && (h.phy[0][0] & 0x1200) == 0x1200);
        CHECK(!netif_stop(&d));
    }
    for (unsigned version = 2; version <= 6; version++) for (unsigned i = 0; i < 4; i++) {
        struct r69_model h; struct netif d; r69_model_setup(&h, &d, version);
        /* Restricted copper abilities; preserve selector, remote-fault and
         * reserved ANAR bits plus board-specific CTRL1000 master preferences. */
        h.phy[0][4] = 0xade1; h.phy[0][9] = 0x1700;
        h.phy[0][1] = i == 0 ? 0x0808 : i == 1 ? 0x4008 : 0x7908;
        h.phy[0][15] = i == 2 ? 0x1000 : 0x2000;
        CHECK(!r69_model_attach(&h, &d));
        CHECK(h.phy[0][4] == (0xa001 | (i == 0 ? 0x20 : i == 1 ? 0x100 : 0x1e0)));
        CHECK(h.phy[0][9] == (i < 2 ? 0x1700 : i == 2 ? 0x1500 : 0x1600));
        CHECK(i < 2 ? !h.gigabit_accesses : h.gigabit_accesses == 3);
        CHECK(!netif_stop(&d));
    }
    for (unsigned failure = 0; failure < 2; failure++) {
        struct r69_model h; struct netif d; r69_model_setup(&h, &d, 4);
        h.phy_stuck = !failure; h.phy_reset_ms = failure ? 650 : 0;
        CHECK(r69_model_attach(&h, &d) == -110);
        CHECK(g_ticks - h.phy_reset_started == 600 && sleeps == 13);
        CHECK(d.quarantined && page_count == 7 && !releases && !h.started);
    }
    puts("PASS r8169 PHY: upstream 600 ms reset bound/50 ms polls/1 ms settle, last-retry success, stuck timeout, ANRESTART, capability masks, selector/master preservation, no absent gigabit-register accesses");
}
static void r69_test_lost_doorbell(void)
{
    for (unsigned version = 2; version <= 6; version++) for (unsigned irq = 0; irq < 2; irq++) {
        struct r69_model h; struct netif d; r69_model_setup(&h, &d, version);
        if (!irq) functions[1].irq_pin = 0;
        h.no_irq = !irq; CHECK(!r69_model_attach(&h, &d));
        uint8_t frame[60] = {0}; struct net_packet packet;
        /* Start bursts at a nonzero index so each one spans EOR. */
        CHECK(!netif_transmit(&d, d.generation, frame, 60)); (void)netif_poll(&d);
        unsigned resets = h.fixture.stop_count;
        for (unsigned burst = 0; burst < 9; burst++) {
            unsigned polls = h.tx_poll_writes, packets = h.tx_packets;
            h.tx_hold = true;
            CHECK(!netif_transmit(&d, d.generation, frame, 60));
            h.drop_polls = 3;
            for (unsigned i = 0; i < 3; i++) CHECK(!netif_transmit(&d, d.generation, frame, 60));
            CHECK(!h.drop_polls && h.tx_poll_writes == polls + 4);
            (void)netif_poll(&d); /* no completion -> no speculative kick */
            CHECK(h.tx_poll_writes == polls + 4 && !d.quarantined);
            h.tx_hold = false; h.tx_limit = 1; r69_model_tx(&h); h.tx_limit = 0;
            CHECK(h.tx_packets == packets + 1);
            if (irq) CHECK(r69_model_irq(&h));
            CHECK(r69_model_receive(&h, frame, 60, 0x30000000));
            CHECK(netif_poll(&d) && netif_pop(&d, &packet) && packet.length == 60);
            CHECK(h.tx_poll_writes == polls + 5 && h.tx_packets == packets + 4);
            (void)netif_poll(&d); (void)netif_poll(&d);
            CHECK(d.stats.tx_completed == 1 + (burst + 1) * 4 && h.tx_poll_writes == polls + 5);
            CHECK(!d.stats.tx_errors && !d.stats.tx_dropped && !d.quarantined);
            for (unsigned i = 0; i < 4; i++) CHECK(!d.tx_used[i]);
        }
        CHECK(h.fixture.stop_count == resets && !netif_stop(&d));
    }
    puts("PASS r8169 lost doorbell: all XIDs, partial burst completion re-kicks queued TX once, EOR wrap/IRQ/poll/RX progress, no idle kick/reset/error/duplicate TX");
}
static void r69_test_faults(void)
{
    struct r69_model h; struct netif d; uint8_t frame[60] = {0}; struct net_packet p;
    r69_model_setup(&h, &d, 2); CHECK(!r69_model_attach(&h, &d));
    h.tx_hold = true;
    for (unsigned i = 0; i < 4; i++) CHECK(!netif_transmit(&d, d.generation, frame, 60));
    CHECK(netif_transmit(&d, d.generation, frame, 60) == -16 && !d.quarantined);
    h.tx_hold = false; r69_model_tx(&h); (void)netif_poll(&d); CHECK(d.stats.tx_completed == 4);
    h.tx_error = true; CHECK(!netif_transmit(&d, d.generation, frame, 60)); (void)netif_poll(&d);
    CHECK(d.stats.tx_errors == 1 && !d.quarantined);
    for (unsigned i = 0; i < 8; i++) CHECK(r69_model_receive(&h, frame, 60, 0x30000000));
    CHECK(!r69_model_receive(&h, frame, 60, 0x30000000));
    for (unsigned i = 0; i < 8; i++) { CHECK(netif_poll(&d)); CHECK(netif_pop(&d, &p)); }
    g_ticks += 1000; (void)netif_poll(&d); (void)netif_poll(&d);
    CHECK(d.stats.rx_errors == 1 && d.stats.rx_dropped == 1);
    const uint32_t bad[] = {0x30200000, 0x20000000, 0x10000000, 0};
    for (unsigned i = 0; i < ARRAY_SIZE(bad); i++) {
        CHECK(r69_model_receive(&h, frame, 60, bad[i])); CHECK(!netif_poll(&d) && !netif_pop(&d, &p) && !d.quarantined);
    }
    CHECK(r69_model_receive(&h, frame, 60, 0x30000000));
    nic_desc_at(&d, false, d.rx_head)->word[0] |= 0x3fff;
    CHECK(!netif_poll(&d) && !d.quarantined); CHECK(!netif_stop(&d));
    for (unsigned fault = 0; fault < 10; fault++) {
        r69_model_setup(&h, &d, 4); CHECK(!r69_model_attach(&h, &d));
        unsigned pages = page_count;
        if (fault == 0) { h.tx_hold = h.reset_stuck = true; CHECK(!netif_transmit(&d, d.generation, frame, 60)); g_ticks += 1001; }
        if (fault == 1) { h.fixture.reg[0x3f] |= 0x80; model_put(h.fixture.pci + 6, 0xf900, 2); h.fixture.config_reject = true; }
        if (fault == 2) { h.absent = true; CHECK(r69_model_irq(&h)); }
        if (fault >= 3 && fault <= 5) {
            CHECK(r69_model_receive(&h, frame, 60, 0x30000000));
            struct nic_desc *r = nic_desc_at(&d, false, d.rx_head);
            if (fault == 3) r->word[2] += 4096;
            if (fault == 4) r->word[3] = 1;
            if (fault == 5) r->word[0] ^= 0x40000000;
        }
        if (fault == 6) { h.reset_stuck = true; CHECK(netif_stop(&d) < 0); }
        if (fault >= 7) {
            h.tx_hold = true; CHECK(!netif_transmit(&d, d.generation, frame, 60));
            struct nic_desc *t = nic_desc_at(&d, true, 0);
            t->word[0] &= ~0x80000000u;
            if (fault == 7) t->word[2] += 2048;
            if (fault == 8) t->word[3] = 1;
            if (fault == 9) t->word[0] ^= 0x40000000;
        }
        if (fault != 6) CHECK(!netif_poll(&d));
        CHECK(d.quarantined && page_count == pages && !releases);
    }
    puts("PASS r8169 faults: full RX/TX rings, packet errors, malformed frames, timeout, SYSErr, absent device, corrupt DMA and stop timeout retain pins");
}
static void r69_test_recovery(void)
{
    for (unsigned version = 2; version <= 6; version++) for (unsigned pci_error = 0; pci_error < 2; pci_error++) {
        struct r69_model h; struct netif d; r69_model_setup(&h, &d, version);
        CHECK(!r69_model_attach(&h, &d)); CHECK(!netif_promiscuous(&d, d.generation, true));
        uint8_t frame[60] = {0}; struct net_packet packet;
        uint8_t *dma = d.dma; gen_t generation = d.generation;
        unsigned pages = page_count, irqs = irq_adds, packets = h.tx_packets;
        uint16_t command = model_get(h.fixture.pci + 4, 2);
        for (unsigned cycle = 0; cycle < 2; cycle++) {
            h.tx_hold = true;
            for (unsigned i = 0; i < 4; i++) CHECK(!netif_transmit(&d, d.generation, frame, 60));
            CHECK(r69_model_receive(&h, frame, 60, 0x30000000));
            unsigned resets = h.fixture.stop_count, writes = h.write_count;
            if (pci_error) {
                model_put(h.fixture.pci + 6, 0xfb10, 2); /* W1C errors + unrelated status */
                h.fixture.reg[0x3f] |= 0x80; CHECK(r69_model_irq(&h));
            } else g_ticks += 1001;
            CHECK(!netif_poll(&d) && !d.quarantined && d.running && h.started);
            CHECK(h.fixture.stop_count == resets + 1 && h.write_count == writes); /* no PHY restart */
            CHECK(d.stats.tx_dropped == (cycle + 1) * 4 && h.tx_packets == packets);
            CHECK(d.stats.tx_errors == (pci_error ? 0 : cycle + 1));
            CHECK(d.dma == dma && d.generation == generation && page_count == pages && irq_adds == irqs && !releases);
            CHECK(model_get(h.fixture.pci + 4, 2) == command && model_get(h.fixture.reg + 0x44, 4) == 0xe70f);
            if (pci_error) CHECK(h.pci_error_acks == cycle + 1 && model_get(h.fixture.pci + 6, 2) == 0x210);
            CHECK(!netif_pop(&d, &packet));
            for (unsigned i = 0; i < 4; i++) CHECK(!d.tx_used[i]);
            h.tx_hold = false; CHECK(!netif_transmit(&d, d.generation, frame, 60)); (void)netif_poll(&d);
            packets++; CHECK(h.tx_packets == packets);
            CHECK(r69_model_receive(&h, frame, 60, 0x30000000) && netif_poll(&d) && netif_pop(&d, &packet));
            if (!cycle) g_ticks += 1001;
        }
        /* A storm immediately after the second successful reset fails closed. */
        h.fixture.reg[0x3f] |= 0x80; (void)netif_poll(&d);
        CHECK(d.quarantined && page_count == pages && !releases);
    }
    puts("PASS r8169 recovery: all five revisions, TX timeout/PCI W1C, reset proof, retained ownership/filter, discarded stale traffic, successful post-reset RX/TX, bounded storm");
}
static void r69_test_tally(void)
{
    struct r69_model h; struct netif d; r69_model_setup(&h, &d, 2);
    h.tally.tx_errors = UINT64_MAX - 1; h.tally.rx_missed = 65534;
    h.tally.tx_multi_collision = 0x12345678; h.tally.tx_underrun = 0x1234;
    CHECK(!r69_model_attach(&h, &d));
    CHECK(h.tally_dumps == 1 && !d.stats.tx_errors && !d.stats.rx_dropped);
    CHECK(r69_state(&d)->previous.tx_multi_collision == 0x12345678 && r69_state(&d)->previous.tx_underrun == 0x1234);
    uint8_t frame[60] = {0}; h.tx_error = true;
    CHECK(!netif_transmit(&d, d.generation, frame, 60)); (void)netif_poll(&d); CHECK(d.stats.tx_errors == 1);
    g_ticks += 1000; (void)netif_poll(&d); (void)netif_poll(&d); CHECK(d.stats.tx_errors == 1);
    h.tally.tx_errors += 3; h.tally.rx_missed += 5; /* wrap both hardware counters */
    g_ticks += 1000; (void)netif_poll(&d); (void)netif_poll(&d);
    CHECK(d.stats.tx_errors == 4 && d.stats.rx_errors == 5 && d.stats.rx_dropped == 5);
    CHECK(!netif_transmit(&d, d.generation, frame, 60)); (void)netif_poll(&d);
    CHECK(d.stats.tx_errors == 4); /* descriptor catches up with already observed hardware errors */
    h.tally_defer = true; g_ticks += 1000; unsigned delays = h.delay_us;
    (void)netif_poll(&d); CHECK(r69_state(&d)->tally_pending && h.delay_us == delays);
    g_ticks += 9; (void)netif_poll(&d); CHECK(!d.quarantined && h.delay_us == delays);
    r69_model_tally_complete(&h); (void)netif_poll(&d);
    CHECK(!r69_state(&d)->tally_pending && !d.quarantined && d.stats.tx_errors == 5);
    h.tally_defer = false; CHECK(!netif_stop(&d));
    for (unsigned failure = 0; failure < 6; failure++) {
        r69_model_setup(&h, &d, 6);
        if (!failure) h.tally_stuck = true;
        if (failure == 1) h.tally_defer = true;
        if (failure < 2) {
            unsigned delays = h.delay_us; CHECK(r69_model_attach(&h, &d) < 0);
            CHECK(h.delay_us - delays < 30000 && d.quarantined && page_count == 7 && !releases);
        } else {
            CHECK(!r69_model_attach(&h, &d)); h.tally_stuck = true;
            g_ticks += 1000; (void)netif_poll(&d); CHECK(!d.quarantined);
            if (failure == 3) CHECK(netif_stop(&d) < 0);
            else {
                if (failure == 2) g_ticks += 10;
                if (failure == 4) model_put(h.fixture.reg + 0x10, d.dma_phys + 1024, 4);
                if (failure == 5) model_put(h.fixture.reg + 0x14, 1, 4);
                (void)netif_poll(&d);
            }
            CHECK(d.quarantined && page_count == 7 && !releases);
        }
    }
    puts("PASS r8169 tally: exact 64-byte DMA, high/commit/low/dump order, early-chip offsets, 64/16-bit wrap, merged TX errors, missed RX, asynchronous completion/deadline, stuck dump retains pins");
}
static void r69_test_rx_metadata(void)
{
    for (unsigned version = 2; version <= 6; version++) {
        struct r69_model h; struct netif d; r69_model_setup(&h, &d, version);
        CHECK(!r69_model_attach(&h, &d));
        uint8_t frame[60] = {0}; struct net_packet packet;
        CHECK(r69_model_receive(&h, frame, 60, 0x30000000));
        nic_desc_at(&d, false, d.rx_head)->word[1] = 0x1002a; /* stripped VLAN 42 */
        CHECK(!netif_poll(&d) && !netif_pop(&d, &packet));
        if (version != 5) { CHECK(d.quarantined && !releases); continue; }
        CHECK(!d.quarantined && d.stats.rx_dropped == 1 && !d.stats.rx_errors);
        CHECK(!nic_desc_at(&d, false, 0)->word[1]);
        CHECK(r69_model_receive(&h, frame, 60, 0x30000000) && netif_poll(&d) && netif_pop(&d, &packet));
        CHECK(r69_model_receive(&h, frame, 60, 0x30000000));
        nic_desc_at(&d, false, d.rx_head)->word[1] = 0x2002a; /* invalid options bit */
        CHECK(!netif_poll(&d) && d.quarantined && !releases);
    }
    puts("PASS r8169 SCd: upstream RxVlan interrupt workaround, tagged payload never delivered untagged, metadata cleared, normal traffic preserved, malformed options quarantined");
}
static void r69_test_admission(void)
{
    for (unsigned fault = 0; fault < 16; fault++) {
        struct r69_model h; struct netif d; r69_model_setup(&h, &d, 3);
        if (fault == 0) functions[1].device = 0x8168;
        if (fault == 1) claim_fail = 1;
        if (fault == 2) allocation_fail = 1;
        if (fault == 3) h.fixture.reg[0x37] = 0x0c;
        if (fault == 4) model_put(h.fixture.reg + 0x40, 0, 4); /* MAC 01, removed upstream */
        if (fault == 5) h.fixture.reg[0x6c] |= 0x80; /* TBI */
        if (fault == 6) h.mdio_stuck = true;
        if (fault == 7) h.reset_stuck = true;
        if (fault == 8) h.phy_stuck = true;
        if (fault == 9) h.phy[0][2] = 0xffff;
        if (fault == 10) g_boot.flags |= CBI_F_SAFE_MODE;
        if (fault == 11) functions[1].bar[0] = 0x1081; /* misaligned aperture */
        if (fault == 12) g30_enabled = false;
        if (fault == 13) { functions[1].irq_pin = 0; h.delay_fail = true; }
        if (fault == 14) h.fixture.reg[0] |= 1; /* invalid permanent multicast MAC */
        if (fault == 15) h.msi_stuck = true;
        CHECK(r69_model_attach(&h, &d) < 0);
        if (fault <= 3 || (fault >= 10 && fault <= 12)) CHECK(!h.fixture.writes && !config_writes && !page_count);
        else CHECK(d.quarantined && page_count == 7 && !releases);
        g30_enabled = true;
        CHECK(sleeps <= 100);
    }
    puts("PASS r8169 admission: unknown PCI/XID/TBI/PHY rejected, claims precede writes, reset/MDIO/PHY reset waits bounded");
}
static void r69_test_power(void)
{
    for (unsigned version = 2; version <= 6; version++) {
        struct r69_model h; struct netif *d = devices[0]; r69_model_setup(&h, d, version);
        functions[1].device = 0x8167;
        if (version == 5) { functions[1].sub_vendor = 0x1458; functions[1].sub_device = 0xe000; }
        if (version == 3) h.phy[0][3] = 0xc912;
        if (version == 4) h.phy[0][3] = 0xc913;
        if (version == 6) h.phy[0][3] = 0xc910;
        CHECK(!r69_model_attach(&h, d)); device_count = 1;
        if (version == 5) CHECK(h.phy[1][16] == 0xf01b);
        if (version == 4) CHECK(h.phy[0][9] == 0x1b00);
        if (version == 6) CHECK(h.phy[0][23] == 0x2108 && !h.phy[0][14]);
        CHECK(!netif_promiscuous(d, d->generation, true));
        uint8_t frame[60] = {0}; uint8_t *dma = d->dma; gen_t generation = d->generation;
        unsigned pages = page_count, irqs = irq_adds;
        for (unsigned n = 0; n < 2; n++) {
            h.tx_hold = true; CHECK(!netif_transmit(d, d->generation, frame, 60));
            h.tally.tx_errors += 2; h.tally.rx_missed += 3;
            CHECK(!net_power_suspend() && d->suspended && !h.started && (h.phy[0][0] & 0x800));
            CHECK(d->stats.tx_errors == (n + 1) * 3 && d->stats.rx_dropped == (n + 1) * 3);
            if (version == 3) CHECK(h.phy[0][14] == 0x200);
            memset(&h.tally, 0, sizeof(h.tally)); /* D3 power loss resets hardware counters */
            h.write_count = 0;
            CHECK(!net_power_resume() && !d->suspended && d->running && h.started);
            CHECK(d->stats.tx_errors == (n + 1) * 3 && d->stats.rx_dropped == (n + 1) * 3);
            CHECK(d->dma == dma && d->generation == generation && page_count == pages && irq_adds == irqs && !releases);
            CHECK(!d->tx_used[0] && !d->tx_used[1] && !d->tx_used[2] && !d->tx_used[3]);
            CHECK(!(h.phy[0][0] & 0x800) && model_get(h.fixture.reg + 0x44, 4) == 0xe70f);
            r69_test_batch(&h, version);
            h.tx_hold = false; CHECK(!netif_transmit(d, d->generation, frame, 60)); (void)netif_poll(d);
        }
        CHECK(!netif_stop(d)); device_count = 0;
    }
    puts("PASS r8169 power: all XIDs and 8167 alias, Gigabyte/8211/B/C quirks, retained claims/DMA, two complete resume replays, no stale TX");
}
static void r69_test_phy_identity(void)
{
    const uint16_t accepted[] = {0xc800, 0xc910, 0xc912, 0xc913};
    const uint16_t rejected[] = {0xc801, 0xc80f, 0xc816, 0xc880, 0xc90f,
        0xc911, 0xc914, 0xc915, 0xc916, 0xcbff};
    for (unsigned version = 2; version <= 6; version++) {
        for (unsigned i = 0; i < ARRAY_SIZE(accepted); i++) {
            struct r69_model h; struct netif *d = devices[0]; r69_model_setup(&h, d, version);
            h.phy[0][3] = accepted[i]; h.enforce_resume_delay = true;
            /* Other capability bits do not select the 2.5G PHY driver. */
            h.phy_speed_ability = version & 1 ? 0xdfff : 0x20;
            CHECK(!r69_model_attach(&h, d)); device_count = 1;
            CHECK(d->phy == i && !h.page && h.generic_probes == (i ? 0 : 1));
            CHECK(h.phy_resumes == 1 && h.phy_reset_started - h.phy_resume_started == (i ? 0 : 20));
            uint8_t frame[60] = {0}; struct net_packet packet;
            uint8_t *dma = d->dma; gen_t generation = d->generation;
            for (unsigned cycle = 0; cycle < 2; cycle++) {
                h.tx_hold = true; CHECK(!netif_transmit(d, d->generation, frame, 60));
                CHECK(!net_power_suspend()); h.write_count = 0;
                CHECK(!net_power_resume() && !d->quarantined && d->running && h.started);
                CHECK(h.phy_resumes == cycle + 2 && !h.page && h.generic_probes == (i ? 0 : cycle + 2));
                CHECK(h.phy_reset_started - h.phy_resume_started == (i ? 0 : 20));
                CHECK(d->dma == dma && d->generation == generation && !h.tx_packets && !releases);
                for (unsigned slot = 0; slot < 4; slot++) CHECK(!d->tx_used[slot]);
            }
            h.tx_hold = false; CHECK(!netif_transmit(d, d->generation, frame, 60));
            CHECK(r69_model_receive(&h, frame, 60, 0x30000000) && netif_poll(d) && netif_pop(d, &packet));
            CHECK(h.tx_packets == 1 && d->stats.tx_completed == 1 && packet.length == 60);
            CHECK(!netif_stop(d)); device_count = 0;
        }
        for (unsigned i = 0; i < ARRAY_SIZE(rejected); i++) {
            struct r69_model h; struct netif d; r69_model_setup(&h, &d, version);
            h.phy[0][3] = rejected[i];
            CHECK(r69_model_attach(&h, &d) == -19);
            CHECK(d.quarantined && page_count == 7 && !h.started && !h.phy_resumes && !h.generic_probes && !releases);
        }
        for (unsigned resume = 0; resume < 2; resume++) for (unsigned failure = 0; failure < 5; failure++) {
            struct r69_model h; struct netif *d = devices[0]; r69_model_setup(&h, d, version);
            if (resume) {
                CHECK(!r69_model_attach(&h, d)); device_count = 1;
                uint8_t frame[60] = {0}; h.tx_hold = true;
                CHECK(!netif_transmit(d, d->generation, frame, 60));
                CHECK(!net_power_suspend()); h.write_count = 0;
            }
            unsigned commands = h.mdio_commands, irqs = irq_adds;
            uint8_t *dma = d->dma; gen_t generation = d->generation;
            if (failure == 0) h.phy_speed_ability = 0x2000; /* RTL8226 shares c800 */
            if (failure == 1) h.phy_speed_ability = 0xffff; /* absent high page */
            /* Commands 1..3 select page zero/read ID; 4..6 probe/restore. */
            if (failure >= 2) h.mdio_fail_command = commands + failure + 2;
            CHECK((resume ? net_power_resume() : r69_model_attach(&h, d)) < 0);
            CHECK(d->quarantined && page_count == 7 && !h.started && h.phy_resumes == resume && !releases);
            CHECK(!h.tx_packets && !d->stats.tx_completed);
            if (resume) CHECK(d->dma == dma && d->generation == generation && irq_adds == irqs);
            if (failure < 4) CHECK(!h.page); /* restoration is attempted after probe errors */
            else CHECK(h.page == 0xa61); /* failed restore never permits PHY programming */
            CHECK(h.mdio_commands - commands == (failure == 2 ? 5 : 6));
            device_count = 0;
        }
    }
    puts("PASS r8169 PHY identity: exact generic/8211/B/C IDs on all XIDs, neighboring PHYs/2.5G rejected, probe faults restore page or quarantine, generic 20 ms resume and two power replays with RX/TX");
}
static void test_r8169(void)
{
    r69_test_phy_identity(); r69_test_traffic(); r69_test_phy_timing(); r69_test_lost_doorbell(); r69_test_faults(); r69_test_recovery(); r69_test_tally(); r69_test_rx_metadata(); r69_test_admission(); r69_test_power();
}
