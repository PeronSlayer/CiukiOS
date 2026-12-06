/* SiS900 wire/register/DMA model, Linux v6.12 protocol oracle.
 * Included by net_test.c for production registry/PMM/worker fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
struct sis_model {
    struct model fixture;
    uint16_t phy[32][32], filter[32], eeprom[64];
    unsigned pins, ee_bits, ee_command, ee_sample;
    unsigned md_phase, md_bits, md_word, md_sample, md_phy, md_reg;
    unsigned phy_writes[32], md_reads, delay_calls, tx_cursor, rx_cursor;
    unsigned tx_count, tx_size, resets, reloads, requests, dones;
    uint8_t tx_frame[NET_FRAME_MAX], bridge48;
    uint32_t status;
    uint32_t tx_error_bits;
    bool tx_auto, tx_error, absent, reset_stuck, grant_stuck, granted, edb, bridge_reject;
    bool reset_replay, reset_active, reset_delay_fail, reset_repeat;
    unsigned reset_sample, reset_tx_at, reset_rx_at, reset_idle_at;
    unsigned reset_drop[32];
};
struct sis_wire_desc { uint32_t link, status, buffer; };
static void sis_model_serial(struct sis_model *h, unsigned v)
{
    if (!(v & 8)) h->ee_bits = h->ee_command = 0;
    else if ((v & 4) && !(h->pins & 4)) {
        if (h->ee_bits < 9) h->ee_command = (h->ee_command << 1) | (v & 1);
        else {
            CHECK((h->ee_command & 0x1c0) == 0x180 && h->ee_bits < 25);
            h->ee_sample = (h->eeprom[h->ee_command & 63] >> (24 - h->ee_bits)) & 1;
        }
        h->ee_bits++;
    }
    /* MII command: preamble, idle one, 16-bit command (including TA), data.
     * Reads sample MDIO while MDC is low, writes change on rising MDC. */
    if (!(v & 0x20) && !(v & 0x40) && h->md_phase == 1) {
        uint16_t value = h->phy[h->md_phy][h->md_reg];
        if (h->md_reg == 1 && h->reset_drop[h->md_phy]) value &= ~4u;
        h->md_sample = (value >> (15 - h->md_bits)) & 1;
    }
    if ((v & 0x40) && !(h->pins & 0x40)) {
        unsigned bit = !!(v & 0x10);
        if (v & 0x20) {
            if (!h->md_phase) {
                if (h->md_bits || !bit) {
                    h->md_word = (h->md_word << 1) | bit; h->md_bits++;
                    if (h->md_bits == 16) {
                        CHECK((h->md_word & 0xf000) == 0x6000 || (h->md_word & 0xf000) == 0x5000);
                        h->md_phy = (h->md_word >> 7) & 31; h->md_reg = (h->md_word >> 2) & 31;
                        h->md_phase = (h->md_word & 0xf000) == 0x6000 ? 1 : 2;
                        h->md_bits = h->md_word = 0;
                    }
                }
            } else if (h->md_phase == 2) {
                h->md_word = (h->md_word << 1) | bit;
                if (++h->md_bits == 16) {
                    if (h->phy[h->md_phy][1] != 0xffff) {
                        h->phy[h->md_phy][h->md_reg] = h->md_word; h->phy_writes[h->md_reg]++;
                        if (h->md_reg == 0 && (h->md_word & 0x8000)) {
                            h->phy[h->md_phy][0] = 0x1000; h->reset_drop[h->md_phy] = 1;
                        }
                    }
                    h->md_phase = h->md_bits = h->md_word = 0;
                }
            }
        } else if (h->md_phase == 1 && ++h->md_bits == 16) {
            if (h->md_reg == 1 && h->reset_drop[h->md_phy]) h->reset_drop[h->md_phy]--;
            h->md_phase = h->md_bits = h->md_word = 0; h->md_reads++;
        }
    }
    h->pins = v;
}
static void sis_model_tx(struct sis_model *h)
{
    struct netif *d = h->fixture.device;
    if (!h->tx_auto) return;
    CHECK(model_get(h->fixture.pci + 4, 2) & 4);
    for (unsigned n = 0; n < 4; n++) {
        struct sis_wire_desc *t = model_dma(h->tx_cursor, 12);
        unsigned bytes = t->status & 0xfff;
        if (!(t->status & 0x80000000u)) break;
        CHECK(bytes >= 60 && bytes <= NET_FRAME_MAX && (t->status & 0x20000000));
        CHECK(t->buffer >= d->dma_phys + 20480 && t->buffer + bytes <= d->dma_phys + 7 * PAGE_SIZE);
        CHECK(t->link >= d->dma_phys + 256 && t->link < d->dma_phys + 256 + 4 * 12);
        memcpy(h->tx_frame, model_dma(t->buffer, bytes), bytes); h->tx_size = bytes; h->tx_count++;
        t->status = bytes | (h->tx_error ? 0x04000000 : h->tx_error_bits ? h->tx_error_bits : 0x08000000);
        h->status |= h->tx_error || h->tx_error_bits ? 0x100 : 0x80; h->tx_cursor = t->link;
    }
}
static uint32_t sis_model_read(void *arg, uint16_t port, unsigned width)
{
    struct sis_model *h = arg;
    CHECK(port != 0x70 && port != 0x71); /* sole production CMOS accessor */
    if (port == 0xcfc && ((h->fixture.cfg_address >> 11) & 31) == 1 && (h->fixture.cfg_address & 0xfc) == 0x48)
        return h->bridge48;
    if (port < 0x1000 || port >= 0x1100) return model_read(&h->fixture, port, width);
    unsigned reg = port - 0x1000;
    if (h->absent) return width == 4 ? UINT32_MAX : 0xffff;
    if (reg == 0x10) {
        CHECK(width == 4);
        if (h->reset_active) {
            h->reset_sample++;
            if (h->reset_sample == h->reset_tx_at) h->status |= 0x02000000;
            if (h->reset_sample == h->reset_rx_at) h->status |= 0x01000000;
            if (h->reset_repeat && h->reset_sample == 3)
                h->status |= h->reset_tx_at == 2 ? 0x02000000 : 0x01000000;
            if (h->reset_idle_at && h->reset_sample >= h->reset_idle_at) model_put(h->fixture.reg, 0, 4);
        }
        uint32_t v = h->status; h->status = 0; return v;
    }
    if (reg == 8) return (h->pins & ~(2u | 16u | 0x100u)) | (h->ee_sample ? 2 : 0) |
        (h->md_sample ? 16 : 0) | (h->granted ? 0x100 : 0);
    if (reg == 0x4c) {
        unsigned index = model_get(h->fixture.reg + 0x48, 4) >> 16 & 31; return h->filter[index];
    }
    return model_get(h->fixture.reg + reg, width);
}
static void sis_model_write(void *arg, uint16_t port, uint32_t v, unsigned width)
{
    struct sis_model *h = arg; struct netif *d = h->fixture.device;
    CHECK(port != 0x70 && port != 0x71);
    if (port == 0xcfc && ((h->fixture.cfg_address >> 11) & 31) == 1 && (h->fixture.cfg_address & 0xfc) == 0x48) {
        CHECK(width == 1 && !(host_flags & 0x200)); if (!h->bridge_reject) h->bridge48 = v; return;
    }
    if (port == 0xcf8 || port == 0xcfc) {
        if (port == 0xcfc && (v & 4)) {
            CHECK(width == 2 && page_count == 7 && !(model_get(h->fixture.reg, 4) & 5));
            for (unsigned tx = 0; tx < 2; tx++) for (unsigned i = 0; i < (tx ? 4u : 8u); i++) {
                struct sis_wire_desc *r = model_dma(d->dma_phys + (tx ? 256 : 0) + i * 12, 12);
                CHECK(r->buffer == d->dma_phys + (tx ? 20480 : 4096) + i * 2048);
                CHECK(r->link == d->dma_phys + (tx ? 256 : 0) + ((i + 1) % (tx ? 4 : 8)) * 12);
                CHECK(r->status == (tx ? 0u : 1536u));
            }
        }
        model_write(&h->fixture, port, v, width); return;
    }
    CHECK(port >= 0x1000 && port < 0x1100 && registry_valid(d->claims[0], d->claim_generation[0]));
    unsigned reg = port - 0x1000;
    if (reg == 0x10) CHECK(false); /* ISR is read-to-clear. */
    if (reg == 8) {
        if (v == 0x400) { h->requests++; h->granted = !h->grant_stuck; }
        if (v == 0x200) { h->dones++; h->granted = false; }
        sis_model_serial(h, v); return;
    }
    if (reg == 0x4c) {
        unsigned index = model_get(h->fixture.reg + 0x48, 4) >> 16 & 31; h->filter[index] = v; return;
    }
    if (reg == 0x20) h->tx_cursor = v;
    if (reg == 0x30) h->rx_cursor = 0;
    if (reg == 0) {
        if (v & 0x100) {
            h->resets++; v = h->reset_stuck ? 0x130 : 0;
            if (!h->reset_stuck) {
                memset(h->filter, 0, sizeof(h->filter));
                if (h->reset_replay) {
                    h->reset_active = true; h->reset_sample = 0;
                    h->status &= ~0x03000000u; v = 0x130;
                } else h->status |= 0x03000000;
            }
        } else if (v & 0x400) {
            h->reloads++; for (unsigned i = 0; i < 3; i++) h->filter[i] = second_mac[i * 2] | second_mac[i * 2 + 1] << 8;
            v = 0;
        } else {
            if (v & 8) v &= ~12u;
            if (v & 2) v &= ~3u;
        }
    }
    if (reg == 4 && h->edb) v |= 0x2000; /* read-only bus strap */
    model_put(h->fixture.reg + reg, v, width);
    if (!reg && (v & 1)) sis_model_tx(h);
}
static int sis_model_delay(void *arg, uint32_t us)
{
    struct sis_model *h = arg; h->delay_calls++;
    if (h->reset_active && h->reset_delay_fail) return -ETIMEDOUT;
    return model_delay(&h->fixture, us);
}
static void sis_model_setup(struct sis_model *h, struct netif *d, unsigned revision)
{
    memset(h, 0, sizeof(*h)); model_setup(&h->fixture, d, M_RTL);
    memset(h->fixture.reg, 0, sizeof(h->fixture.reg)); memset(h->phy, 0xff, sizeof(h->phy));
    memset(h->phy[1], 0, sizeof(h->phy[1]));
    h->phy[1][0] = 0x1000; h->phy[1][1] = 0x782c; h->phy[1][2] = 0x0016; h->phy[1][3] = 0xf830;
    h->phy[1][4] = h->phy[1][5] = 0x1e1;
    h->tx_auto = true; h->bridge48 = 0x12;
    rtc_index_shadow = test_cmos_index = 0x8b;
    memcpy(test_cmos_data + 9, second_mac, 6);
    h->eeprom[0] = 0x900; for (unsigned i = 0; i < 3; i++) h->eeprom[8 + i] = second_mac[i * 2] | second_mac[i * 2 + 1] << 8;
    functions[1].vendor = 0x1039; functions[1].device = 0x0900; functions[1].revision = revision;
    if (revision == 0x81) { functions[0].vendor = 0x1039; functions[0].device = 0x0008; }
}
static int sis_model_attach(struct sis_model *h, struct netif *d)
{
    struct net_io io = {h, sis_model_read, sis_model_write, model_now, model_sleep, sis_model_delay, NULL, NULL};
    return netif_attach(d, &functions[1], &io);
}
static void sis_model_rx(struct sis_model *h, const uint8_t *frame, unsigned len, uint32_t errors)
{
    struct netif *d = h->fixture.device;
    struct sis_wire_desc *r = model_dma(d->dma_phys + h->rx_cursor * 12, 12);
    CHECK(r->status == 1536 && !(r->status & 0x80000000u));
    CHECK(r->buffer == d->dma_phys + 4096 + h->rx_cursor * 2048);
    memcpy(model_dma(r->buffer, len + 4), frame, len);
    memset((uint8_t *)model_dma(r->buffer, len + 4) + len, 0xcc, 4);
    r->status = 0x80000000u | (errors ? errors : 0x08000000) | (len + 4);
    h->status |= errors ? 4 : 1; h->rx_cursor = (h->rx_cursor + 1) % 8;
}
static void test_sis900_traffic(unsigned revision)
{
    struct sis_model h; struct netif d; sis_model_setup(&h, &d, revision);
    /* fx-pirq: no route oracle; the SiS 630E (ISA bridge 1039:0008) attaches its line like the others. */
    CHECK(!sis_model_attach(&h, &d) && d.ready && d.running && d.irq_attached && !d.quarantined);
    CHECK(!memcmp(d.address, second_mac, 6) && d.link == NET_LINK_UP && d.speed == 100 && d.duplex == 2);
    CHECK(h.filter[0] == 0x5452 && h.filter[1] == 0x1200 && h.filter[2] == 0x5634);
    CHECK(model_get(h.fixture.reg + 0x48, 4) == 0xe0000000u); /* broadcast + ALLMULTI */
    CHECK(model_get(h.fixture.reg + 0x24, 4) == 0xd0001030u); /* full, 100Mb, EDB-safe init */
    uint8_t frame[NET_FRAME_MAX]; for (unsigned i = 0; i < sizeof(frame); i++) frame[i] = i;
    for (unsigned n = 0; n < 80; n++) {
        unsigned len = n % 2 ? NET_FRAME_MAX : 61;
        CHECK(!netif_transmit(&d, d.generation, frame, n ? len : 42)); netif_poll(&d);
        CHECK(d.stats.tx_completed == n + 1 && h.tx_count == n + 1 && !d.quarantined);
        CHECK(h.tx_size == (n ? len : 60) && !memcmp(h.tx_frame, frame, n ? len : 42));
        if (!n) for (unsigned i = 42; i < 60; i++) CHECK(h.tx_frame[i] == 0);
        sis_model_rx(&h, frame, len, 0);
        unsigned delays = h.delay_calls, slept = sleeps, pages = page_count;
        uint32_t f = irq_save(); CHECK(netif_irq(&d)); irq_restore(f);
        CHECK(delays == h.delay_calls && slept == sleeps && pages == page_count);
        CHECK(!model_get(h.fixture.reg + 0x18, 4));
        netif_poll(&d); struct net_packet packet; CHECK(netif_pop(&d, &packet));
        CHECK(packet.length == len && !memcmp(packet.data, frame, len));
    }
    CHECK(d.stats.rx_packets == 80 && d.stats.tx_submitted == 80);
    uint32_t f = irq_save(); CHECK(!netif_irq(&d)); irq_restore(f);
    const uint32_t errors[] = {0x02000000,0x00400000,0x00200000,0x00100000,0x00080000,0x00040000};
    for (unsigned i = 0; i < ARRAY_SIZE(errors); i++) { sis_model_rx(&h, frame, 60, errors[i]); netif_poll(&d); }
    CHECK(d.stats.rx_errors == ARRAY_SIZE(errors) && !d.queue_count && !d.quarantined);
    CHECK(sis_private(&d)->counters.rx_over_errors == 1 && sis_private(&d)->counters.rx_length_errors == 2);
    CHECK(sis_private(&d)->counters.rx_frame_errors == 2 && sis_private(&d)->counters.rx_crc_errors == 1);
    /* Malformed wire packets are ordinary drops, not DMA metadata faults. */
    sis_model_rx(&h, frame, 12, 0x00200000); netif_poll(&d);
    uint8_t oversize[1532] = {0}; sis_model_rx(&h, oversize, sizeof(oversize), 0x00400000); netif_poll(&d);
    CHECK(d.stats.rx_errors == 8 && !d.quarantined && !d.queue_count);
    h.status |= 0x10020; model_put(h.fixture.reg, 0, 4); netif_poll(&d);
    CHECK((model_get(h.fixture.reg, 4) & 4) && !d.quarantined && sis_private(&d)->counters.rx_over_errors == 2);
    h.tx_error = true; CHECK(!netif_transmit(&d, d.generation, frame, 60)); netif_poll(&d);
    CHECK(d.stats.tx_errors == 1 && !d.quarantined); h.tx_error = false;
    const uint32_t tx_errors[] = {0x02000000,0x01000000,0x00200000,0x00100000,0x00400000};
    for (unsigned i = 0; i < ARRAY_SIZE(tx_errors); i++) {
        h.tx_error_bits = tx_errors[i]; CHECK(!netif_transmit(&d, d.generation, frame, 60)); netif_poll(&d);
    }
    h.tx_error_bits = 0;
    CHECK(d.stats.tx_errors == 6 && !d.quarantined);
    CHECK(sis_private(&d)->counters.tx_fifo_errors == 1 && sis_private(&d)->counters.tx_carrier_errors == 1);
    CHECK(sis_private(&d)->counters.tx_window_errors == 1 && sis_private(&d)->counters.tx_aborted_errors == 3);
    for (unsigned i = 0; i < NET_QUEUE_MAX + 3; i++) { sis_model_rx(&h, frame, 60, 0); netif_poll(&d); }
    CHECK(d.queue_count == NET_QUEUE_MAX && d.stats.rx_dropped == 3);
    h.phy[1][1] &= ~4u; g_ticks += 1000; netif_poll(&d); CHECK(d.link == NET_LINK_DOWN && !d.speed);
    h.phy[1][1] |= 4; h.phy[1][5] = 0xa1; g_ticks += 1000; netif_poll(&d);
    CHECK(d.link == NET_LINK_UP && d.speed == 100 && d.duplex == 1);
    CHECK(!(model_get(h.fixture.reg + 0x24, 4) & 0xc0000000));
    CHECK(!netif_stop(&d) && !page_count && releases == 3u && !d.running && !d.irq_attached);
    CHECK(!model_get(h.fixture.reg + 0x20, 4) && !model_get(h.fixture.reg + 0x30, 4));
    if (revision == 0x81) CHECK(h.bridge48 == 0x12 && test_cmos_index == 0x8b && rtc_index_shadow == 0x8b);
    if (revision == 0x91) CHECK(h.requests == 1 && h.dones == 1 && !h.granted);
}
static void test_sis900_faults(void)
{
    uint8_t frame[60] = {0};
    for (unsigned fault = 0; fault < 13; fault++) {
        struct sis_model h; struct netif d; sis_model_setup(&h, &d, 3); CHECK(!sis_model_attach(&h, &d));
        if (fault == 0) { h.tx_auto = false; CHECK(!netif_transmit(&d, d.generation, frame, 60)); g_ticks += 1001; }
        else if (fault == 1) h.absent = true;
        else if (fault < 7 || fault == 12) h.status |= 1u << (fault == 12 ? 23 : fault == 2 ? 15 : fault + 17);
        else {
            sis_model_rx(&h, frame, 60, 0);
            struct sis_wire_desc *r = model_dma(d.dma_phys, 12);
            if (fault == 7) r->buffer++;
            if (fault == 8) r->link++;
            if (fault == 9) r->status |= 0xfff;
            if (fault == 10) r->status = 0x88000003;
            if (fault == 11) r->status |= 0x40000000;
        }
        unsigned pages = page_count;
        if (fault == 6) { /* stop/reset timeout must retain claims and pins */
            h.status = 0; h.reset_stuck = true; CHECK(netif_stop(&d));
        } else netif_poll(&d);
        CHECK(d.quarantined && !d.running && page_count == pages && quarantines == 3 && !releases);
    }
    struct sis_model h; struct netif d; sis_model_setup(&h, &d, 3); CHECK(!sis_model_attach(&h, &d));
    h.tx_auto = false;
    for (unsigned i = 0; i < 4; i++) CHECK(!netif_transmit(&d, d.generation, frame, 60));
    CHECK(netif_transmit(&d, d.generation, frame, 60) == -EBUSY && !d.quarantined);
    CHECK(!netif_stop(&d) && !page_count);
}
static void test_sis900_admission(void)
{
    struct sis_model h; struct netif d;
    for (unsigned failure = 0; failure < 9; failure++) {
        sis_model_setup(&h, &d, failure == 4 ? 0x91 : 3);
        if (failure == 0) functions[1].device = 0x0190;
        if (failure == 1) functions[1].bar[0] += 4;
        if (failure == 2) model_put(h.fixture.reg, 5, 4);
        if (failure == 3) h.eeprom[0] = 0xffff;
        if (failure == 4) h.grant_stuck = true;
        if (failure == 5) h.reset_stuck = true;
        if (failure == 6) memset(h.phy, 0xff, sizeof(h.phy));
        if (failure == 7) h.eeprom[8] |= 1; /* multicast station address */
        if (failure == 8) g_boot.flags |= CBI_F_SAFE_MODE;
        CHECK(sis_model_attach(&h, &d));
        CHECK(failure < 3 || failure == 8 ? !d.quarantined && !page_count : d.quarantined && page_count == 7);
        if (failure == 4) CHECK(h.requests == 1 && h.dones == 1);
    }
    sis_model_setup(&h, &d, 3); functions[1].device = 0x7016;
    functions[1].sub_vendor = 0x1234; functions[1].sub_device = 0xabcd;
    CHECK(!sis_model_attach(&h, &d)); CHECK(!netif_stop(&d));
    sis_model_setup(&h, &d, 0x81); functions[0].device = 0x0018;
    CHECK(!sis_model_attach(&h, &d) && h.bridge48 == 0x12); CHECK(!netif_stop(&d));
    sis_model_setup(&h, &d, 0x81); functions[0].vendor = 0x8086; CHECK(sis_model_attach(&h, &d) == -ENODEV);
    sis_model_setup(&h, &d, 0x81); h.bridge_reject = true; CHECK(sis_model_attach(&h, &d) == -EIO);
}
static void test_sis900_filter_sleep(void)
{
    for (unsigned rev = 0; rev < 2; rev++) {
        struct sis_model h; struct netif *d = devices[0]; sis_model_setup(&h, d, rev ? 0x90 : 0);
        CHECK(!sis_model_attach(&h, d));
        const uint8_t groups[][6] = {{1,0,0x5e,0,0,1},{0x33,0x33,0,0,0,1}};
        CHECK(!net_sis900_multicast(d, groups, 2, false));
        /* Independent CRC oracle values from Linux ether_crc (top bits). */
        CHECK(h.filter[4 + (rev ? 127 : 63) / 16] & (1u << ((rev ? 127 : 63) % 16)));
        CHECK(model_get(h.fixture.reg + 0x48, 4) == 0xc0000000u);
        CHECK(!netif_promiscuous(d, d->generation, true) && model_get(h.fixture.reg + 0x48, 4) == 0xf0000000u);
        CHECK(!netif_promiscuous(d, d->generation, false));
        uint16_t saved[32]; memcpy(saved, h.filter, sizeof(saved));
        CHECK(net_sis900_multicast(d, groups, 129, false) == -EINVAL);
        const uint8_t bad[][6] = {{2,0,0,0,0,1}};
        CHECK(net_sis900_multicast(d, bad, 1, false) == -EINVAL && !memcmp(saved, h.filter, sizeof(saved)));
        device_count = 1; shutting_down = false;
        unsigned pages = page_count; gen_t generation = d->generation;
        uint8_t frame[60] = {0};
        for (unsigned i = 0; i < 2; i++) {
            h.tx_auto = false;
            CHECK(!netif_transmit(d, d->generation, frame, sizeof(frame)));
            unsigned errors = d->stats.tx_errors;
            CHECK(!net_power_suspend() && d->suspended && !d->running);
            CHECK(d->stats.tx_errors == errors + 1);
            CHECK(!net_power_resume() && d->running && d->ready && !memcmp(saved, h.filter, sizeof(saved)));
            CHECK(d->generation == generation && page_count == pages && !releases);
            h.tx_auto = true;
            CHECK(!netif_transmit(d, d->generation, frame, sizeof(frame))); netif_poll(d);
            CHECK(d->stats.tx_completed == i + 1);
            sis_model_rx(&h, frame, sizeof(frame), 0); netif_poll(d);
            struct net_packet packet; CHECK(netif_pop(d, &packet) && packet.length == sizeof(frame));
        }
        CHECK(!netif_stop(d)); device_count = 0;
    }
}
static void test_sis900_phy_quirks(void)
{
    struct sis_model h; struct netif d;
    sis_model_setup(&h, &d, 3); h.edb = true; model_put(h.fixture.reg + 4, 0x2000, 4);
    h.phy[1][2] = 0x0015; h.phy[1][3] = 0xf440;
    CHECK(!sis_model_attach(&h, &d)); CHECK(h.phy[1][0x18] == 0xd200);
    CHECK((model_get(h.fixture.reg + 0x24, 4) & 0x00700000) == 0x00500000);
    CHECK(!netif_stop(&d));
    sis_model_setup(&h, &d, 3); h.phy[1][2] = 0; h.phy[1][3] = 0x8200;
    h.phy[1][0] = 0x1100; h.phy[1][0x19] = 1;
    CHECK(!sis_model_attach(&h, &d)); h.phy[1][0] |= 0x100;
    CHECK(d.driver->link_state(&d) == NET_LINK_UP && d.speed == 100 && d.duplex == 2); CHECK(!netif_stop(&d));
    sis_model_setup(&h, &d, 0x83); h.phy[1][2] = 0x001d; h.phy[1][3] = 0x8000;
    h.phy[1][0x14] = 8 << 3;
    CHECK(!sis_model_attach(&h, &d)); CHECK(h.phy_writes[0x14] && (h.phy[1][0x14] & 0x6000) == 0x6000);
    CHECK(!netif_stop(&d));
    sis_model_setup(&h, &d, 3); memcpy(h.phy[4], h.phy[1], sizeof(h.phy[4]));
    h.phy[1][1] &= ~4u; CHECK(!sis_model_attach(&h, &d) && d.phy == 4);
    CHECK(h.phy[1][0] & 0x400); CHECK(!netif_stop(&d));
    /* Every upstream PHY identity, including MIX LAN/HOME classification. */
    for (unsigned i = 0; mii_chip_table[i].name; i++) {
        sis_model_setup(&h, &d, 3);
        h.phy[1][2] = mii_chip_table[i].phy_id0; h.phy[1][3] = mii_chip_table[i].phy_id1;
        CHECK(!sis_model_attach(&h, &d));
        if (mii_chip_table[i].phy_types == HOME) CHECK(d.speed == 1 && d.duplex == 1);
        CHECK(!netif_stop(&d));
    }
    sis_model_setup(&h, &d, 3); h.phy[1][1] &= ~0x20u;
    CHECK(!sis_model_attach(&h, &d) && d.link == NET_LINK_DOWN && !d.speed);
    h.phy[1][1] |= 0x20; g_ticks += 1000; netif_poll(&d); CHECK(d.link == NET_LINK_UP);
    CHECK(!netif_stop(&d));
    sis_model_setup(&h, &d, 0x80); functions[0].vendor = 0x1039; functions[0].device = 0x0630; functions[0].revision = 0x10;
    h.phy[1][0x14] = 0;
    CHECK(!sis_model_attach(&h, &d) && ((h.phy[1][0x14] >> 3) & 31) == 3); CHECK(!netif_stop(&d));
}
static void test_sis900_stop_proof(void)
{
    /* Independent read-to-clear events, including repeated TX indications:
     * neither an empty read nor a duplicate may undo an observed completion. */
    for (unsigned order = 0; order < 2; order++) {
        struct sis_model h; struct netif d; sis_model_setup(&h, &d, 3);
        h.reset_replay = h.reset_repeat = true;
        h.reset_tx_at = order ? 5 : 2; h.reset_rx_at = order ? 2 : 5; h.reset_idle_at = 7;
        CHECK(!sis_model_attach(&h, &d) && h.reset_sample >= 7);
        CHECK(!netif_stop(&d) && h.reset_sample == 7 && !page_count && releases == 3);
    }
    /* Missing TX, missing RX, no idle proof despite both events, and an
     * unavailable timing service must all fail without releasing the arena. */
    for (unsigned failure = 0; failure < 4; failure++) {
        struct sis_model h; struct netif d; sis_model_setup(&h, &d, 3); CHECK(!sis_model_attach(&h, &d));
        h.reset_replay = true; h.reset_tx_at = failure == 0 ? 0 : 2;
        h.reset_rx_at = failure == 1 ? 0 : 5; h.reset_idle_at = failure == 2 ? 0 : 7;
        h.reset_delay_fail = failure == 3;
        uint32_t physical = d.dma_phys; unsigned delays = h.delay_calls;
        CHECK(netif_stop(&d) == -EIO && d.quarantined && !d.running && !d.ready);
        CHECK(d.dma_phys == physical && page_count == 7 && !releases && quarantines == 3);
        CHECK(h.reset_sample == (failure == 3 ? 1u : 1000u));
        CHECK(h.delay_calls - delays == (failure == 3 ? 1u : 1000u));
        CHECK(!(model_get(h.fixture.pci + 4, 2) & 4) && !model_get(h.fixture.reg + 0x18, 4));
        CHECK(sis_private(&d)->counters.reset_timeouts == 1);
        CHECK(netif_stop(&d) == -EIO && !releases); /* quarantine is retained */
    }
    /* Failed suspend and failed reinitialization on resume must use the same
     * production quarantine path, with all claims and DMA still retained. */
    for (unsigned resume = 0; resume < 2; resume++) {
        struct sis_model h; struct netif *d = devices[0]; sis_model_setup(&h, d, 3);
        CHECK(!sis_model_attach(&h, d)); device_count = 1; shutting_down = false;
        uint32_t physical = d->dma_phys; gen_t generation = d->generation;
        if (resume) CHECK(!net_power_suspend() && d->suspended);
        h.reset_stuck = true;
        CHECK((resume ? net_power_resume() : net_power_suspend()) == -ETIMEDOUT);
        CHECK(d->quarantined && !d->running && !d->ready && !d->suspended);
        CHECK(d->dma_phys == physical && d->generation == generation && page_count == 7 && !releases && quarantines == 3);
        CHECK(!(model_get(h.fixture.pci + 4, 2) & 4) && !d->irq_attached);
        for (unsigned i = 0; i < 3; i++) CHECK(registry_get(d->claims[i])->state == RS_QUARANTINED);
        device_count = 0;
    }
    /* CPU-owned and NIC-owned TX metadata corruption both fail before any
     * descriptor can be retired or its buffer reused. */
    for (unsigned fault = 0; fault < 4; fault++) {
        struct sis_model h; struct netif d; sis_model_setup(&h, &d, 3); CHECK(!sis_model_attach(&h, &d));
        uint8_t frame[60] = {0}; h.tx_auto = false;
        if (fault >= 2) CHECK(!netif_transmit(&d, d.generation, frame, sizeof(frame)));
        struct sis_wire_desc *t = model_dma(d.dma_phys + 256, 12);
        if (fault & 1) t->link++; else t->buffer++;
        if (fault >= 2) netif_poll(&d);
        else CHECK(netif_transmit(&d, d.generation, frame, sizeof(frame)) == -EIO);
        CHECK(d.quarantined && page_count == 7 && !releases && !h.tx_count);
    }
    puts("PASS SiS900 stop proof: independent reset events, bounded failure, retained DMA on stop/suspend/resume/TX faults");
}
static void test_sis900_cold_link(void)
{
    const uint16_t modes[] = {0x21, 0x41, 0x81, 0x101}; /* 10H, 10F, 100H, 100F */
    for (unsigned mode = 0; mode < ARRAY_SIZE(modes); mode++) {
        struct sis_model h; struct netif d; sis_model_setup(&h, &d, 3); h.phy[1][1] &= ~4u;
        CHECK(!sis_model_attach(&h, &d) && d.link == NET_LINK_DOWN && !d.speed && !d.duplex);
        h.phy[1][5] = modes[mode]; h.phy[1][1] |= 4; g_ticks += 1000; netif_poll(&d);
        CHECK(d.link == NET_LINK_UP && d.speed == (mode < 2 ? 10 : 100) && d.duplex == (mode & 1 ? 2 : 1));
        CHECK(!!(model_get(h.fixture.reg + 0x24, 4) & 0xc0000000) == !!(mode & 1));
        CHECK((model_get(h.fixture.reg + 0x24, 4) & 0x3f) == (mode < 2 ? 16u : 48u));
        uint8_t frame[60] = {0}; CHECK(!netif_transmit(&d, d.generation, frame, sizeof(frame))); netif_poll(&d);
        sis_model_rx(&h, frame, sizeof(frame), 0); netif_poll(&d);
        struct net_packet packet; CHECK(netif_pop(&d, &packet) && d.stats.tx_completed == 1);
        CHECK(!netif_stop(&d));
    }
    puts("PASS SiS900 cold cable recovery: 10/100 half/full MAC mode and bidirectional traffic");
}
static void test_sis900(void)
{
    rtc_begin(NULL); rtc_write(NULL, 0x7f, 0xa5); rtc_end(NULL);
    CHECK(fs_cmos_read(0x7f) == 0xa5);
    const unsigned revisions[] = {0,3,0x80,0x81,0x82,0x83,0x84,0x90,0x91};
    for (unsigned i = 0; i < ARRAY_SIZE(revisions); i++) test_sis900_traffic(revisions[i]);
    test_sis900_faults(); test_sis900_admission(); test_sis900_filter_sleep(); test_sis900_phy_quirks();
    test_sis900_stop_proof(); test_sis900_cold_link();
    puts("PASS SiS900/7016: serial EEPROM/MDIO, MAC variants, DMA traffic/wrap, IRQ, errors, link, multicast, reset, suspend/resume");
}
