/* fx-piixmwdma: multiword DMA on the Intel PIIX/ICH family through the
 * real planner (ata_chipset.c, ata_piix.c), the PCI timing programming,
 * SET FEATURES 03h and the IDENTIFY verification (ata.c), the SFF-8038i
 * bus-master fixture of ata_dma_test.inc and libata's EH (ata_eh_sff.inc).
 * The register oracle is Linux v6.12 drivers/ata/ata_piix.c
 * piix_set_timings and the MWDMA branch of do_pata_set_dmamode,
 * transcribed below on 16-bit configuration words. Included by ata_test.c
 * after ata_vmdma_test.inc. SPDX-License-Identifier: GPL-2.0-only */

/* piix_set_timings(ap, adev, pio) as Linux writes it: adev->pio_mode is
 * pio_mode, ata_pio_need_iordy is (pio_mode > PIO2 || ata_id_has_iordy),
 * ap->udma_mask is udma_port. */
#include <fnmatch.h>
static void linux_piix_set_timings(uint8_t *cfg, unsigned port_no, unsigned devno, unsigned pio,
                                   unsigned pio_mode, bool ata, bool has_iordy, bool udma_port)
{
    static const uint8_t timings[][2] = { { 0, 0 }, { 0, 0 }, { 1, 0 }, { 2, 1 }, { 2, 3 }, };
    unsigned is_slave = devno != 0, master_port = port_no ? 0x42 : 0x40, slave_port = 0x44;
    int control = 0;
    if (pio >= 2) control |= 1;
    if (pio_mode > 2 || has_iordy) control |= 2;
    if (ata) control |= 4;
    if (pio_mode < pio) control |= 8;
    uint16_t master_data = (uint16_t)(cfg[master_port] | cfg[master_port + 1] << 8);
    uint8_t slave_data = 0;
    if (is_slave) {
        master_data &= 0xff0f;
        master_data |= (uint16_t)(control << 4);
        slave_data = cfg[slave_port];
        slave_data &= port_no ? 0x0f : 0xf0;
        slave_data |= (uint8_t)(((timings[pio][0] << 2) | timings[pio][1]) << (port_no ? 4 : 0));
    } else {
        master_data &= 0xccf0;
        master_data |= (uint16_t)control;
        master_data |= (uint16_t)((timings[pio][0] << 12) | (timings[pio][1] << 8));
    }
    master_data |= 0x4000;
    cfg[master_port] = (uint8_t)master_data; cfg[master_port + 1] = (uint8_t)(master_data >> 8);
    if (is_slave) cfg[slave_port] = slave_data;
    if (udma_port) cfg[0x48] &= (uint8_t)~(1u << (2 * port_no + devno));
}
/* ata_do_set_mode step 2 (set_piomode) then step 3 (set_dmamode) for an
 * MWDMA dma_mode: needed_pio[] = { XFER_PIO_0, XFER_PIO_3, XFER_PIO_4 }. */
static void linux_piix_mwdma(uint8_t *cfg, unsigned port_no, unsigned devno, unsigned mwdma,
                             unsigned pio_mode, bool ata, bool has_iordy, bool udma_port)
{
    static const unsigned needed_pio[3] = { 0, 3, 4 };
    linux_piix_set_timings(cfg, port_no, devno, pio_mode, pio_mode, ata, has_iordy, udma_port);
    linux_piix_set_timings(cfg, port_no, devno, needed_pio[mwdma], pio_mode, ata, has_iordy, udma_port);
}
/* The MWDMA mode the libata rules give on PIIX: port mask & word 63, the
 * highest mode whose programmed cycle (PIO0/3/4: 600/180/120 ns) is not
 * shorter than word 65 when word 53 bit 1 validates it. */
static int expected_mwdma(unsigned port_mask, unsigned w53, unsigned w63, unsigned w65)
{
    static const unsigned cycle[3] = { 600, 180, 120 };
    for (int m = 2; m >= 0; m--)
        if ((port_mask & w63 & (1u << m)) && (!(w53 & 2) || !w65 || w65 == 0xffff || w65 <= cycle[m])) return m;
    return -1;
}
static void piix_port(struct fake *f, unsigned ch, uint16_t device)
{
    chip_fixture(f, ATA_CHIP_PIIX, ch);
    pci[0].device = device;
    ata_chipset_init(&f->channel.chipset, &pci[0], ch, &chip_ops, 0);
}
/* QEMU hw/ide/core.c ide_identify words for a disk: DMA, LBA and IORDY,
 * words 53 0-2 valid, MWDMA0-2, PIO3-4, 120 ns cycles; udma: word 88
 * UDMA0-5 (with UDMA5 selected after reset) or no word 88 at all. */
static void mwdma_drive(struct fake *f, unsigned u, uint16_t w63, uint16_t w65, bool udma)
{
    uint16_t *id = f->identify[u];
    id[49] |= 0x0900; id[53] = (uint16_t)(3u | (udma ? 4u : 0));
    id[63] = w63; id[64] = 3; id[65] = id[66] = w65; id[67] = id[68] = 120;
    id[88] = udma ? 0x203f : 0; id[93] = udma ? 0x6000 : 0;
}
static void test_mwdma_detect(void)
{
    unsigned before = failures;
    static const struct { uint16_t device; int maximum; uint8_t mwdma; } ports[] = {
        {0x7010,-1,6},{0x7111,2,6},{0x7199,2,6},{0x7601,2,6},{0x84ca,2,6},{0x2421,2,6},{0x2411,4,6},
        {0x244a,5,6},{0x244b,5,6},{0x248a,5,6},{0x248b,5,6},{0x24c1,5,6},{0x24ca,5,6},{0x24cb,5,6},
        {0x24db,5,6},{0x245b,5,6},{0x25a2,5,6},{0x266f,5,6},{0x27df,5,4},{0x269e,5,4},{0x2850,5,6}};
    for (unsigned ch = 0; ch < 2; ch++) for (unsigned i = 0; i < ARRAY_SIZE(ports); i++) {
        struct fake f; piix_port(&f, ch, ports[i].device);
        struct ata_chipset *s = &f.channel.chipset;
        CHECK(s->family == ATA_CHIP_PIIX && s->maximum == ports[i].maximum && s->mwdma_mask == ports[i].mwdma &&
              !strcmp(s->reason, "ready"));
        /* IDETIM IDE Decode Enable clear: piix_pata_prereset -ENOENT. */
        chip_model.regs[0][0x41 + 2 * ch] = 0;
        ata_chipset_init(s, &pci[0], ch, &chip_ops, 0);
        CHECK(s->maximum < 0 && !s->mwdma_mask && !strcmp(s->reason, "channel_disabled"));
        chip_model.regs[0][0x41 + 2 * ch] = 0x80;
        /* piix_check_450nx_errata clears both DMA masks, PIIX3 included. */
        npci = 2; pci[1] = (struct pci_func){ .vendor = 0x8086, .device = 0x84cb, .revision = 0 };
        ata_chipset_init(s, &pci[0], ch, &chip_ops, 0);
        CHECK(s->maximum < 0 && !s->mwdma_mask && !strcmp(s->reason, "intel_450nx_erratum"));
        pci[1].revision = 4; chip_model.regs[1][0x42] = 0x40; ata_chipset_init(s, &pci[0], ch, &chip_ops, 0);
        CHECK(!s->mwdma_mask);
        pci[1].revision = 5; ata_chipset_init(s, &pci[0], ch, &chip_ops, 0);
        CHECK(s->mwdma_mask == ports[i].mwdma && s->maximum == ports[i].maximum);
        CHECK(!chip_model.writes);
    }
    for (unsigned family = ATA_CHIP_VIA; family <= ATA_CHIP_AMD; family++) {
        struct fake f; chip_fixture(&f, (enum ata_family)family, 0);
        CHECK(!f.channel.chipset.mwdma_mask);
    }
    struct fake f; piix_port(&f, 0, 0x1234);
    CHECK(!f.channel.chipset.mwdma_mask && f.channel.chipset.maximum < 0);
    registry_init();
    printf("%s fx-piixmwdma ports: piix_port_info MWDMA masks (MWDMA12_ONLY, ICH7 MWDMA2_ONLY), PIIX3 without UDMA, channel-disabled and 450NX refusals clear MWDMA\n",
           ataerr_verdict(before));
}
/* Every PIIX/ICH layout, channel, unit and drive kind: the plan programs
 * exactly the registers Linux leaves after set_piomode and set_dmamode. */
static void test_mwdma_plan(void)
{
    unsigned before = failures;
    static const uint16_t devices[] = { 0x7010, 0x7111, 0x2421, 0x244b, 0x27df };
    static const uint16_t cycles[] = { 0, 120, 121, 150, 180, 181, 480, 0xffff };
    static const uint16_t words63[] = { 0x0007, 0x0003, 0x0001, 0x0004, 0x0000 };
    /* kind 0: ATA disk PIO4 with IORDY; 1: ATA disk PIO2 without IORDY
     * (DTE: DMA faster than its PIO); 2: ATAPI PIO3; 3: ATA disk without
     * valid words 64-70 (word 65 ignored, PIO2 from word 51). */
    unsigned cases = 0, dte = 0;
    for (unsigned di = 0; di < ARRAY_SIZE(devices); di++)
    for (unsigned ch = 0; ch < 2; ch++) for (unsigned u = 0; u < 2; u++)
    for (unsigned kind = 0; kind < 4; kind++)
    for (unsigned wi = 0; wi < ARRAY_SIZE(words63); wi++)
    for (unsigned ci = 0; ci < ARRAY_SIZE(cycles); ci++) {
        struct fake f; chip_fixture(&f, ATA_CHIP_PIIX, ch);
        uint8_t *r = chip_model.regs[0];
        r[0x40] = 0xa5; r[0x41] = 0x8c; r[0x42] = 0x5a; r[0x43] = 0xb3; r[0x44] = 0x96; r[0x48] = 0x0f;
        pci[0].device = devices[di];
        struct ata_chipset *s = &f.channel.chipset;
        ata_chipset_init(s, &pci[0], ch, &chip_ops, 0);
        uint8_t id[512] = {0};
        unsigned w53 = kind == 3 ? 0 : 3, pio_mode = kind == 0 ? 4 : kind == 2 ? 3 : 2;
        bool atapi = kind == 2, iordy = kind == 0 || kind == 2;
        fs_wr16(id, atapi ? 0x85c0 : 0x0040);
        fs_wr16(id + 49 * 2, (uint16_t)(0x0300 | (kind == 0 ? 0x0800 : 0)));
        fs_wr16(id + 51 * 2, 0x0200);
        fs_wr16(id + 53 * 2, (uint16_t)w53);
        fs_wr16(id + 63 * 2, words63[wi]);
        fs_wr16(id + 64 * 2, kind == 0 ? 3 : kind == 2 ? 1 : 0);
        fs_wr16(id + 65 * 2, cycles[ci]); fs_wr16(id + 66 * 2, cycles[ci]);
        fs_wr16(id + 68 * 2, kind == 2 ? 180 : 120);
        struct ata_timing_plan plan;
        int mode = atapi ? ata_chipset_plan_packet(s, u, id, &plan) : ata_chipset_plan(s, u, id, &plan);
        int expected = expected_mwdma(s->mwdma_mask, w53, words63[wi], cycles[ci]);
        CHECK(mode == expected && plan.mwdma == (expected >= 0) && !chip_model.writes);
        if (mode != expected) continue;
        if (expected < 0) {
            CHECK(!strcmp(s->reason, "identify_no_dma"));
            continue;
        }
        CHECK(!strcmp(s->reason, "negotiated") && plan.count <= ATA_TIMING_WRITES);
        uint8_t model[256]; memcpy(model, r, sizeof(model));
        linux_piix_mwdma(model, ch, u, (unsigned)mode, pio_mode, !atapi, iordy, s->maximum >= 0);
        kmutex_lock(&f.channel.mutex); CHECK(!ata_chipset_program(&f.channel, &plan)); kmutex_unlock(&f.channel.mutex);
        CHECK(!memcmp(model, r, sizeof(model)));
        unsigned control = u ? r[0x40 + 2 * ch] >> 4 : r[0x40 + 2 * ch] & 15;
        static const unsigned needed[3] = { 0, 3, 4 };
        CHECK(!!(control & 8) == (pio_mode < needed[mode]) && !!(control & 4) == !atapi);
        if (s->maximum < 0) CHECK(r[0x48] == 0x0f);              /* PIIX3: no UDMACTL write */
        else CHECK(!(r[0x48] & (1u << (2 * ch + u))));
        dte += !!(control & 8);
        cases++;
    }
    CHECK(dte);
    /* A usable UDMA mode wins on every port that has UDMA (ata_xfer_mask2mode
     * over the packed mask); PIIX3 has none and stays MWDMA. */
    for (unsigned di = 0; di < ARRAY_SIZE(devices); di++) {
        struct fake f; piix_port(&f, 0, devices[di]);
        uint8_t id[512] = {0};
        fs_wr16(id + 49 * 2, 0x0b00); fs_wr16(id + 53 * 2, 7); fs_wr16(id + 63 * 2, 7);
        fs_wr16(id + 64 * 2, 3); fs_wr16(id + 65 * 2, 120); fs_wr16(id + 68 * 2, 120);
        fs_wr16(id + 88 * 2, 0x0007);
        struct ata_timing_plan plan;
        int mode = ata_chipset_plan(&f.channel.chipset, 0, id, &plan);
        CHECK(devices[di] == 0x7010 ? mode == 2 && plan.mwdma : mode == 2 && !plan.mwdma);
        /* Word 49 bit 8 clear: no DMA of either kind. */
        fs_wr16(id + 49 * 2, 0x0a00);
        CHECK(ata_chipset_plan(&f.channel.chipset, 0, id, &plan) < 0 && !plan.mwdma &&
              !strcmp(f.channel.chipset.reason, devices[di] == 0x7010 ? "identify_no_dma" : "identify_no_udma"));
    }
    registry_init();
    printf("%s fx-piixmwdma plan: %u PIIX3/PIIX4/ICH0/ICH2/ICH7 cases program the Linux piix_set_timings values (DTE %u), word 63/65 selection, UDMA preferred\n",
           ataerr_verdict(before), cases, dte);
}
static void test_mwdma_transactions(void)
{
    unsigned before = failures;
    uint8_t *buf = malloc(64 * 512); CHECK(buf);
    /* 1. PIIX3 (QEMU pc-i440fx) with QEMU's disk: MWDMA2, Linux registers,
     * SET FEATURES 22h, IDENTIFY reports MWDMA2 selected, bus-master I/O. */
    {
        struct fake f; piix_port(&f, 0, 0x7010);
        mwdma_drive(&f, 0, 0x0007, 120, true);
        uint8_t model[256]; memcpy(model, chip_model.regs[0], sizeof(model));
        linux_piix_mwdma(model, 0, 0, 2, 4, true, true, false);
        capture_logs = true; captured_logs[0] = 0;
        CHECK(ata_channel_discover(&f.channel) == 1);
        capture_logs = false;
        struct ata_device *d = &f.channel.devices[0];
        struct blkdev *b = &d->block;
        CHECK(d->dma_enabled && d->mwdma && d->udma_mode == 2 && f.xfer_mode[0] == 0x22);
        CHECK(f.commands == 4 && !f.dma_starts && !f.channel.stopped && !b->quarantined);
        CHECK((f.identify[0][63] >> 8) == 4 && !(f.identify[0][88] >> 8));
        CHECK(!memcmp(model, chip_model.regs[0], sizeof(model)));
        CHECK(strstr(captured_logs, "[ata0] dma mode=mwdma2 unit=0 bm=c000"));
        CHECK(strstr(captured_logs, "[ata0] chipset family=1 pci=8086:7010 revision=00 native=0 unit=0 mode=mwdma reason=negotiated"));
        CHECK(!strstr(captured_logs, "piix3_no_udma") && !strstr(captured_logs, "kind=ata mode=pio"));
        CHECK(d->power_timing_valid && d->power_timing.mwdma && d->pio_mode == 4);
        CHECK(d->eh.xfer.dma && d->eh.xfer.mwdma_mask == 0x06 && !d->eh.xfer.udma_mask && !d->eh.xfer.udma_fixed);
        uint64_t dma = b->stats.dma, pio = b->stats.pio;
        unsigned completions = f.dma_completions;
        for (unsigned n = 1; n <= 64; n *= 4) {
            fill(buf, 0x40 + n, n);
            CHECK(!b->write(b, 0x40 + n, n, buf));
            memset(buf, 0, n * 512);
            CHECK(!b->read(b, 0x40 + n, n, buf) && ataerr_sectors(buf, 0x40 + n, n));
        }
        CHECK(b->stats.dma == dma + 8 && b->stats.pio == pio && f.dma_completions == completions + 8);
        CHECK(f.dma_starts == 8 && d->dma_enabled && !d->dma_errors);
        /* Resume replays the plan and SET FEATURES 22h (ata_power_command). */
        f.xfer_mode[0] = 0;
        CHECK(!ata_power_command(d, 0xef) && f.xfer_mode[0] == 0x22);
    }
    /* 2. PIIX4 secondary channel, slave unit, an MWDMA-only drive (no word
     * 88): MWDMA2, UDMACTL bit of that unit cleared, slave timing nibble. */
    {
        struct fake f; chip_fixture(&f, ATA_CHIP_PIIX, 1);
        chip_model.regs[0][0x48] = 0x0f; chip_model.regs[0][0x44] = 0x5a;
        pci[0].device = 0x7111; ata_chipset_init(&f.channel.chipset, &pci[0], 1, &chip_ops, 0);
        f.kind[0] = ABSENT; f.kind[1] = DISK;
        memcpy(f.identify[1], f.identify[0], sizeof(f.identify[0]));
        mwdma_drive(&f, 1, 0x0007, 120, false);
        uint8_t model[256]; memcpy(model, chip_model.regs[0], sizeof(model));
        linux_piix_mwdma(model, 1, 1, 2, 4, true, true, true);
        capture_logs = true; captured_logs[0] = 0;
        CHECK(ata_channel_discover(&f.channel) == 1);
        capture_logs = false;
        struct ata_device *d = &f.channel.devices[1];
        CHECK(d->dma_enabled && d->mwdma && d->udma_mode == 2 && f.xfer_mode[1] == 0x22);
        CHECK(!memcmp(model, chip_model.regs[0], sizeof(model)) && chip_model.regs[0][0x48] == 0x07);
        CHECK(strstr(captured_logs, "[ata1] dma mode=mwdma2 unit=1 bm=c008"));
        CHECK(strstr(captured_logs, "pci=8086:7111 revision=00 native=0 unit=1 mode=mwdma reason=negotiated"));
        struct blkdev *b = &d->block;
        fill(buf, 9, 16); CHECK(!b->write(b, 9, 16, buf));
        memset(buf, 0, 16 * 512); CHECK(!b->read(b, 9, 16, buf) && ataerr_sectors(buf, 9, 16));
        CHECK(f.dma_starts == 2 && b->stats.dma == 2);
    }
    /* 3. Word 65 says 150 ns: MWDMA2's 120 ns cycle is too fast, MWDMA1
     * (PIO3 timing, 180 ns) is used; ICH has UDMA but the drive has none. */
    for (unsigned port = 0; port < 2; port++) {
        struct fake f; piix_port(&f, 0, port ? 0x244b : 0x7010);
        mwdma_drive(&f, 0, 0x0007, 150, !!port);
        if (port) { f.identify[0][53] = 3; f.identify[0][88] = 0; }
        uint8_t model[256]; memcpy(model, chip_model.regs[0], sizeof(model));
        linux_piix_mwdma(model, 0, 0, 1, 4, true, true, port != 0);
        CHECK(ata_channel_discover(&f.channel) == 1);
        struct ata_device *d = &f.channel.devices[0];
        CHECK(d->dma_enabled && d->mwdma && d->udma_mode == 1 && f.xfer_mode[0] == 0x21);
        CHECK((f.identify[0][63] >> 8) == 2 && !memcmp(model, chip_model.regs[0], sizeof(model)));
        CHECK((chip_model.regs[0][0x41] & 0x33) == 0x21 && d->eh.xfer.mwdma_mask == 0x02);
        memset(buf, 0, 8 * 512);
        CHECK(!d->block.read(&d->block, 3, 8, buf) && ataerr_sectors(buf, 3, 8) && f.dma_starts == 1);
    }
    /* 4. Word 65 above 180 ns: MWDMA0 is excluded (ATA_MWDMA12_ONLY), so PIO
     * with the libata reason; the PIO record is the existing one. */
    {
        struct fake f; piix_port(&f, 0, 0x7010);
        mwdma_drive(&f, 0, 0x0007, 181, true);
        capture_logs = true; captured_logs[0] = 0;
        CHECK(ata_channel_discover(&f.channel) == 1);
        capture_logs = false;
        struct ata_device *d = &f.channel.devices[0];
        CHECK(!d->dma_enabled && !d->mwdma && d->pio_mode == 4 && f.xfer_mode[0] == 0x0c);
        CHECK(strstr(captured_logs, "[ata0] unit=0 kind=ata mode=pio4 reason=identify_no_dma"));
        CHECK(strstr(captured_logs, "pci=8086:7010 revision=00 native=0 unit=0 mode=pio reason=identify_no_dma"));
    }
    /* 5. SET FEATURES 22h refused (ABRT): PIO without quarantine, as for
     * UDMA. piix_pio_enable keeps the PIO plan programmed with the DMA plan,
     * so the host timing is not rewritten: MWDMA2 on a PIO2 drive leaves DTE
     * set, which keeps PIO data cycles on the compatible timing (Intel
     * 290550-001 IDETIM); the saved power plan is PIO only. */
    {
        struct fake f; piix_port(&f, 0, 0x7010);
        mwdma_drive(&f, 0, 0x0007, 120, true);
        f.identify[0][49] &= (uint16_t)~0x0800u; f.identify[0][64] = 0;   /* PIO2: MWDMA2 needs DTE */
        uint8_t model[256]; memcpy(model, chip_model.regs[0], sizeof(model));
        linux_piix_mwdma(model, 0, 0, 2, 2, true, false, false);
        f.fault = DMA_MODE_ERROR;
        capture_logs = true; captured_logs[0] = 0;
        CHECK(ata_channel_discover(&f.channel) == 1);
        capture_logs = false;
        f.fault = GOOD;
        struct ata_device *d = &f.channel.devices[0];
        CHECK(!d->dma_enabled && !f.channel.stopped && !d->block.quarantined && d->pio_mode == 2);
        CHECK(!strcmp(f.channel.chipset.reason, "set_features_refused") && f.xfer_mode[0] == 0x22);
        CHECK(strstr(captured_logs, "[ata0] unit=0 kind=ata mode=pio2 reason=set_features_refused"));
        CHECK(!memcmp(model, chip_model.regs[0], sizeof(model)) && (chip_model.regs[0][0x40] & 8));
        CHECK(d->power_timing_valid && !d->power_timing.mwdma);
        memset(buf, 0, 4 * 512);
        CHECK(!d->block.read(&d->block, 5, 4, buf) && ataerr_sectors(buf, 5, 4) && !f.dma_starts);
    }
    free(buf);
    registry_init();
    printf("%s fx-piixmwdma transactions: PIIX3 MWDMA2 and PIIX4 slave MWDMA-only drive with Linux registers, SET FEATURES 22h/21h verified by IDENTIFY, bus-master reads/writes, word 65 forces MWDMA1, MWDMA0 excluded, ABRT leaves the DTE timing and runs PIO\n",
           ataerr_verdict(before));
}
/* QEMU's CD-ROM (hw/ide/core.c ide_atapi_identify: MWDMA0-2, word 65 and
 * 68 180 ns) on PIIX3: PIO3 and MWDMA1, verified by IDENTIFY PACKET, and a
 * READ(10) by bus master. */
static void test_mwdma_atapi(void)
{
    unsigned before = failures;
    struct packet_fake f; struct ata_device *d; static uint8_t data[4096]; uint32_t done;
    d = pdma_fresh(&f, false); pdma_identity(&f, 0x203f, 0);
    f.packet_id[0] = 0x85c0; f.packet_id[49] = 0x0300; f.packet_id[53] = 0x0007;
    f.packet_id[64] = 3; f.packet_id[65] = f.packet_id[66] = 0xb4; f.packet_id[67] = 0x12c; f.packet_id[68] = 0xb4;
    pdma_device = 0x7010;
    capture_logs = true; captured_logs[0] = 0;
    CHECK(!pdma_identify(&f, ATA_CHIP_PIIX, true));
    capture_logs = false;
    pdma_device = 0x244a;
    CHECK(d->identified && d->dma_enabled && d->mwdma && d->udma_mode == 1 && d->pio_mode == 3);
    CHECK(f.set_xfer == 0x21 && (f.packet_id[63] >> 8) == 2 && !strcmp(d->packet_dma_reason, "negotiated"));
    CHECK(strstr(captured_logs, "kind=atapi type=5 packet_bytes=12 mode=mwdma1 bm=c000 dmadir=0 reason=negotiated"));
    uint8_t model[256] = {0}; model[0x41] = model[0x43] = 0x80;
    linux_piix_mwdma(model, 0, 1, 1, 3, false, true, false);
    CHECK(!memcmp(model, chip_model.regs[0], sizeof(model)));
    CHECK(d->eh.xfer.mwdma_mask == 0x02 && !d->eh.xfer.udma_mask);
    uint8_t p[12] = {0x28,0,0,0,0,7,0,0,2};
    CHECK(!atapi_packet(d, p, sizeof(p), data, 4096, &done) && done == 4096 && f.dma_starts == 1 && !f.data_words);
    /* An ICH2-M with the same drive: UDMA wins (word 88 UDMA0-5). */
    d = pdma_fresh(&f, false); pdma_identity(&f, 0x003f, 0);
    f.packet_id[53] = 0x0007; f.packet_id[65] = 0xb4;
    CHECK(!pdma_identify(&f, ATA_CHIP_PIIX, true) && d->dma_enabled && !d->mwdma && d->udma_mode == 2 &&
          f.set_xfer == 0x42);
    registry_init();
    printf("%s fx-piixmwdma ATAPI: QEMU CD-ROM on PIIX3 runs MWDMA1 (word 65 180 ns) with PIO3, IDENTIFY PACKET verify, READ(10) by bus master; UDMA preferred on ICH\n",
           ataerr_verdict(before));
}
/* libata speed-down on an MWDMA unit (Linux v6.12 ata_eh_speed_down and
 * ata_down_xfermask_limit): ATA_DNXFER_DMA drops MWDMA2 to MWDMA1 (PIO3
 * timing, SET FEATURES 21h), ATA_DNXFER_40C changes nothing, the seventh
 * error after that falls back to PIO (ATA_DNXFER_FORCE_PIO); MWDMA0 is never
 * used. Interface CRC errors stand for any ATA_BUS class error. */
static void test_mwdma_speed_down(void)
{
    unsigned before = failures;
    uint8_t *buf = malloc(8 * 512); CHECK(buf);
    struct fake f; piix_port(&f, 0, 0x7010);
    mwdma_drive(&f, 0, 0x0007, 120, true);
    CHECK(ata_channel_discover(&f.channel) == 1);
    struct ata_device *d = &f.channel.devices[0];
    struct blkdev *b = &d->block;
    CHECK(d->dma_enabled && d->mwdma && d->udma_mode == 2);
    CHECK(!b->read(b, 0, 8, buf));
    f.bad_lba = 0x60; f.bad_read = true; f.bad_dma_only = true; f.bad_error = 0x84;
    f.bad_times = 4;
    memset(buf, 0, 8 * 512);
    /* Round 2: the speed-down records spell each class as a literal word. */
    capture_logs = true; captured_logs[0] = 0;
    CHECK(b->read(b, 0x60, 8, buf) == 0 && ataerr_sectors(buf, 0x60, 8));
    capture_logs = false;
    CHECK(strstr(captured_logs, "[ata0] eh unit=0 mode=mwdma1 was=mwdma2 reason=speed_down"));
    CHECK(d->dma_enabled && d->mwdma && d->udma_mode == 1 && f.bad_hits == 4 && f.xfer_mode[0] == 0x21);
    CHECK((f.identify[0][63] >> 8) == 2 && (chip_model.regs[0][0x41] & 0x33) == 0x21);
    CHECK(d->eh.xfer.mwdma_mask == 0x02 && d->eh.xfer.spdn_cnt == 1);
    f.bad_times = 4;
    CHECK(b->read(b, 0x60, 8, buf) == 0 && ataerr_sectors(buf, 0x60, 8));
    CHECK(d->dma_enabled && d->udma_mode == 1 && f.bad_hits == 8 && d->eh.xfer.spdn_cnt == 2);
    f.bad_times = 2;
    CHECK(b->read(b, 0x60, 8, buf) == 0 && d->dma_enabled && d->udma_mode == 1 && f.bad_hits == 10);
    f.bad_times = 1;
    capture_logs = true; captured_logs[0] = 0;
    CHECK(b->read(b, 0x60, 8, buf) == 0 && ataerr_sectors(buf, 0x60, 8));
    capture_logs = false;
    CHECK(strstr(captured_logs, "[ata0] eh unit=0 mode=pio was=mwdma1 reason=speed_down"));
    CHECK(!d->dma_enabled && f.bad_hits == 11 && f.command == 0x20 && f.xfer_mode[0] == 0x0c);
    CHECK(d->eh.speed_downs == 2 && !d->eh.xfer.mwdma_mask && !d->eh.xfer.udma_mask);
    uint8_t model[256]; memcpy(model, chip_model.regs[0], sizeof(model));
    linux_piix_set_timings(model, 0, 0, 4, 4, true, true, false);
    CHECK(!memcmp(model, chip_model.regs[0], sizeof(model)));
    CHECK(!f.channel.stopped && !b->quarantined);
    ataerr_usable(&f, b, 0x80);
    free(buf);
    registry_init();
    printf("%s fx-piixmwdma speed-down: MWDMA2 -> MWDMA1 -> PIO with chipset reprogramming and SET FEATURES, never MWDMA0, data intact\n",
           ataerr_verdict(before));
}
/* fx-piixmwdma round 2: Linux v6.12 libata device quirks (ata_quirks.c).
 * IDENTIFY words 27-46 (model) and 23-26 (firmware revision): two ASCII
 * characters per word, the first in bits 15:8, padded with spaces. */
static void quirk_words(uint16_t *w, const char *model, const char *rev)
{
    char m[40], r[8];
    memset(m, ' ', sizeof(m)); memset(r, ' ', sizeof(r));
    memcpy(m, model, strlen(model)); memcpy(r, rev, strlen(rev));
    for (unsigned i = 0; i < 20; i++) w[27 + i] = (uint16_t)((uint8_t)m[2 * i] << 8 | (uint8_t)m[2 * i + 1]);
    for (unsigned i = 0; i < 4; i++) w[23 + i] = (uint16_t)((uint8_t)r[2 * i] << 8 | (uint8_t)r[2 * i + 1]);
}
static unsigned quirks_of(const char *model, const char *rev)
{
    uint16_t w[256] = {0}; uint8_t id[512];
    quirk_words(w, model, rev);
    for (unsigned i = 0; i < 256; i++) fs_wr16(id + 2 * i, w[i]);
    return ata_id_quirks(id);
}
/* lib/glob.c glob_match(): the whole string, ?, *, [..] with ranges and a
 * leading !, \ escapes, a malformed [ matched literally. Each vector is
 * also checked against POSIX fnmatch(pat, str, 0), which glob.c names as
 * its equivalent. */
static void test_mwdma_glob(void)
{
    unsigned before = failures;
    static const struct { const char *pat, *str; bool match; } v[] = {
        {"CRD-848[02]B", "CRD-8480B", true}, {"CRD-848[02]B", "CRD-8482B", true},
        {"CRD-848[02]B", "CRD-8481B", false}, {"CRD-848[02]B", "CRD-848B", false},
        {"HITACHI CDR-8[34]35", "HITACHI CDR-8335", true}, {"HITACHI CDR-8[34]35", "HITACHI CDR-8435", true},
        {"HITACHI CDR-8[34]35", "HITACHI CDR-8535", false}, {"HITACHI CDR-8", "HITACHI CDR-8435", false},
        {"VRFDFC22048UCHC-TE*", "VRFDFC22048UCHC-TE", true}, {"VRFDFC22048UCHC-TE*", "VRFDFC22048UCHC-TE12", true},
        {"VRFDFC22048UCHC-TE*", "VRFDFC22048UCHC-T", false}, {"CRD-84", "CRD-84", true},
        {"CRD-84", "CRD-8400B", false}, {"CRD-84", "CRD-8", false}, {"SD1[5-9]", "SD15", true},
        {"SD1[5-9]", "SD19", true}, {"SD1[5-9]", "SD14", false}, {"SD1[5-9]", "SD1A", false},
        {"[!a]x", "bx", true}, {"[!a]x", "ax", false}, {"a?c", "abc", true}, {"a?c", "ac", false},
        {"?", "", false}, {"*", "", true}, {"", "", true}, {"", "a", false}, {"[a]", "", false},
        {"*aaaaa", "aaaaaaaaaa", true}, {"*aaaaa", "aaaa", false}, {"a*b*c", "axxbyyc", true},
        {"a*b*c", "axxbyy", false}, {"Maxtor *", "Maxtor 6Y080L0", true}, {"Maxtor *", "Maxtor", false},
        {"\\*", "*", true}, {"\\*", "x", false}, {"[", "[", true}, {"[a", "[a", true},
        {"[]]", "]", true}, {"[a-]", "-", true}, {"[a-]", "b", false}, {"ST[1248][0248]0[FH]*", "ST100FM0002", true},
        {"ST[1248][0248]0[FH]*", "ST300FM0002", false}, {"TSSTcorp CDDVDW SH-S202[HJN]", "TSSTcorp CDDVDW SH-S202J", true},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(v); i++) {
        bool got = ata_glob_match(v[i].pat, v[i].str);
        if (got != v[i].match) fprintf(stderr, "glob %u: '%s' '%s' -> %d\n", i, v[i].pat, v[i].str, got);
        CHECK(got == v[i].match && got == !fnmatch(v[i].pat, v[i].str, 0));
    }
    /* The table, through IDENTIFY words: exact rows, firmware rows, pattern
     * rows, Linux's untrimmed leading space, the IVB rows, unlisted models. */
    static const struct { const char *model, *rev; unsigned quirks; } t[] = {
        {"WDC AC22100H", "", ATA_QUIRK_NODMA}, {"WDC AC22100H", "anything", ATA_QUIRK_NODMA},
        {"WDC AC11000H", "1.0", ATA_QUIRK_NODMA}, {"WDC AC22100HX", "", 0}, {"WDC AC2210", "", 0},
        {"WDC AC32100H", "24.09P07", ATA_QUIRK_NODMA}, {"WDC AC32100H", "24.09P08", 0},
        {"WDC AC23200L", "21.10N21", ATA_QUIRK_NODMA}, {"WDC AC23200L", "", 0},
        {"CRD-8400B", "1.00", ATA_QUIRK_NODMA}, {"CRD-8480B", "", ATA_QUIRK_NODMA},
        {"CRD-8482B", "", ATA_QUIRK_NODMA}, {"CRD-8481B", "", 0}, {"CRD-84", "", ATA_QUIRK_NODMA},
        {"CRD-8401B", "", 0}, {"HITACHI CDR-8335", "", ATA_QUIRK_NODMA},
        {"HITACHI CDR-8435", "", ATA_QUIRK_NODMA}, {"HITACHI CDR-8", "", ATA_QUIRK_NODMA},
        {"HITACHI CDR-8535", "", 0}, {"SAMSUNG CD-ROM SN-124", "N001", ATA_QUIRK_NODMA},
        {"SAMSUNG CD-ROM SN-124", "N002", 0}, {"SAMSUNG CD-ROM SC", "", ATA_QUIRK_NODMA},
        {"CD-ROM Drive/F5A", "", ATA_QUIRK_NODMA}, {"_NEC DV5800A", "", ATA_QUIRK_NODMA},
        {" 2GB ATA Flash Disk", "ADMA428M", ATA_QUIRK_NODMA}, {"2GB ATA Flash Disk", "ADMA428M", 0},
        {" 2GB ATA Flash Disk", "ADMA428", 0}, {"VRFDFC22048UCHC-TE", "", ATA_QUIRK_NODMA},
        {"VRFDFC22048UCHC-TE0123456789", "", ATA_QUIRK_NODMA},
        {"QUANTUM FIREBALLlct10 05", "A03.0900", ATA_QUIRK_IVB}, {"QUANTUM FIREBALLlct10 05", "A03.0A00", 0},
        {"TSSTcorp CDDVDW SH-S202N", "SB00", ATA_QUIRK_IVB}, {"TSSTcorp CDDVDW SH-S202H", "SB01", ATA_QUIRK_IVB},
        {"TSSTcorp CDDVDW SH-S202N", "SB02", 0}, {"TSSTcorp CDDVDW SH-S202M", "SB00", 0},
        {"QEMU HARDDISK", "2.5+", 0}, {"QEMU DVD-ROM", "2.5+", 0}, {"", "", 0},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(t); i++) {
        unsigned got = quirks_of(t[i].model, t[i].rev);
        if (got != t[i].quirks) fprintf(stderr, "quirk %u: '%s' '%s' -> %#x\n", i, t[i].model, t[i].rev, got);
        CHECK(got == t[i].quirks);
    }
    CHECK(!ata_id_quirks(0));
    registry_init();
    printf("%s fx-piixmwdma quirks: lib/glob.c semantics (%u vectors, fnmatch agrees), __ata_dev_quirks NODMA/IVB rows by model and firmware through IDENTIFY (%u cases)\n",
           ataerr_verdict(before), (unsigned)ARRAY_SIZE(v), (unsigned)ARRAY_SIZE(t));
}
/* ata_dev_xfermask's NODMA clause on every port and path: a listed device
 * gets neither MWDMA nor UDMA (reason nodma_quirk, no register or SET
 * FEATURES DMA write), an unlisted one keeps its mode; ATA_QUIRK_IVB
 * decodes word 93 by bit 13 alone (ata_drive_40wire_relaxed). */
static void test_mwdma_nodma(void)
{
    unsigned before = failures;
    uint8_t *buf = malloc(8 * 512); CHECK(buf);
    /* 1. The planner, every family: a UDMA5 (and MWDMA2) drive. */
    for (unsigned family = ATA_CHIP_PIIX; family <= ATA_CHIP_AMD; family++)
    for (unsigned listed = 0; listed < 2; listed++) {
        struct fake f; chip_fixture(&f, (enum ata_family)family, 0);
        uint16_t w[256] = {0}; uint8_t id[512];
        w[0] = 0x0040; w[49] = 0x0b00; w[53] = 7; w[63] = 7; w[64] = 3; w[65] = w[66] = w[67] = w[68] = 120;
        w[80] = 0x007e; w[88] = 0x003f; w[93] = 0x6000;
        quirk_words(w, listed ? "WDC AC22100H" : "WDC AC22000H", "");
        for (unsigned i = 0; i < 256; i++) fs_wr16(id + 2 * i, w[i]);
        struct ata_timing_plan plan;
        int mode = ata_chipset_plan(&f.channel.chipset, 0, id, &plan);
        if (listed) CHECK(mode < 0 && !plan.mwdma && !strcmp(f.channel.chipset.reason, "nodma_quirk"));
        else CHECK(mode >= 0 && !strcmp(f.channel.chipset.reason, "negotiated"));
        CHECK(!chip_model.writes);
    }
    /* 2. WDC AC22100H (MWDMA0-2, no UDMA) on PIIX4 and on PIIX3: PIO4. */
    for (unsigned port = 0; port < 2; port++) {
        struct fake f; piix_port(&f, 0, port ? 0x7010 : 0x7111);
        mwdma_drive(&f, 0, 0x0007, 120, false);
        quirk_words(f.identify[0], "WDC AC22100H", "");
        capture_logs = true; captured_logs[0] = 0;
        CHECK(ata_channel_discover(&f.channel) == 1);
        capture_logs = false;
        struct ata_device *d = &f.channel.devices[0];
        CHECK(d->quirks == ATA_QUIRK_NODMA && !d->dma_enabled && !d->mwdma && d->pio_mode == 4);
        CHECK(f.xfer_mode[0] == 0x0c && !strcmp(f.channel.chipset.reason, "nodma_quirk"));
        CHECK(strstr(captured_logs, "[ata0] unit=0 kind=ata mode=pio4 reason=nodma_quirk"));
        CHECK(strstr(captured_logs, port ? "pci=8086:7010 revision=00 native=0 unit=0 mode=pio reason=nodma_quirk" :
                                           "pci=8086:7111 revision=00 native=0 unit=0 mode=pio reason=nodma_quirk"));
        CHECK(!strstr(captured_logs, " dma mode=") && !d->eh.xfer.dma && !d->eh.xfer.mwdma_mask && !d->eh.xfer.udma_mask);
        CHECK(!d->power_timing.mwdma);
        memset(buf, 0, 8 * 512);
        CHECK(!d->block.read(&d->block, 7, 8, buf) && ataerr_sectors(buf, 7, 8) && !f.dma_starts);
        fill(buf, 0x30, 8); CHECK(!d->block.write(&d->block, 0x30, 8, buf) && !f.dma_starts);
        /* The same drive with an unlisted model: MWDMA2. */
        struct fake g; piix_port(&g, 0, port ? 0x7010 : 0x7111);
        mwdma_drive(&g, 0, 0x0007, 120, false);
        quirk_words(g.identify[0], "WDC AC22000H", "");
        CHECK(ata_channel_discover(&g.channel) == 1);
        CHECK(!g.channel.devices[0].quirks && g.channel.devices[0].dma_enabled && g.channel.devices[0].mwdma &&
              g.channel.devices[0].udma_mode == 2 && g.xfer_mode[0] == 0x22);
    }
    /* 3. A firmware-version row on an ICH UDMA port: UDMA cleared too. */
    for (unsigned listed = 0; listed < 2; listed++) {
        struct fake f; piix_port(&f, 0, 0x244b);
        mwdma_drive(&f, 0, 0x0007, 120, true);
        quirk_words(f.identify[0], "WDC AC32100H", listed ? "24.09P07" : "24.09P08");
        CHECK(ata_channel_discover(&f.channel) == 1);
        struct ata_device *d = &f.channel.devices[0];
        if (listed) CHECK(!d->dma_enabled && f.xfer_mode[0] == 0x0c && !strcmp(f.channel.chipset.reason, "nodma_quirk"));
        else CHECK(d->dma_enabled && !d->mwdma && d->udma_mode == 5 && f.xfer_mode[0] == 0x45);
    }
    /* 4. Without a chipset plan the firmware's UDMA mode is not restored. */
    for (unsigned listed = 0; listed < 2; listed++) {
        struct fake f; dma_fresh(&f, false);
        quirk_words(f.identify[0], listed ? "WDC AC22100H" : "WDC AC22000H", "");
        capture_logs = true; captured_logs[0] = 0;
        CHECK(ata_channel_discover(&f.channel) == 1);
        capture_logs = false;
        CHECK(f.channel.devices[0].dma_enabled == !listed);
        if (listed) CHECK(strstr(captured_logs, "unit=0 mode=pio reason=nodma_quirk"));
        else CHECK(strstr(captured_logs, "unit=0 mode=udma reason=firmware_restore"));
    }
    /* 5. ATAPI: CRD-8400B on PIIX3 keeps PIO3; SN-124 by firmware. */
    for (unsigned c = 0; c < 3; c++) {
        struct packet_fake f; struct ata_device *d; static uint8_t data[4096]; uint32_t done;
        d = pdma_fresh(&f, false); pdma_identity(&f, 0, 0);
        f.packet_id[0] = 0x85c0; f.packet_id[49] = 0x0300; f.packet_id[53] = 0x0003; f.packet_id[63] = 7;
        f.packet_id[64] = 3; f.packet_id[65] = f.packet_id[66] = 120; f.packet_id[67] = 0x12c; f.packet_id[68] = 0xb4;
        quirk_words(f.packet_id, c == 0 ? "CRD-8400B" : "SAMSUNG CD-ROM SN-124", c == 2 ? "N002" : "N001");
        pdma_device = 0x7010;
        capture_logs = true; captured_logs[0] = 0;
        CHECK(!pdma_identify(&f, ATA_CHIP_PIIX, true));
        capture_logs = false;
        pdma_device = 0x244a;
        CHECK(d->identified && d->pio_mode == 3 && d->quirks == (c < 2 ? ATA_QUIRK_NODMA : 0u));
        if (c < 2) {
            CHECK(!d->dma_enabled && f.set_xfer == 0x0b && !strcmp(d->packet_dma_reason, "nodma_quirk"));
            CHECK(strstr(captured_logs, "kind=atapi type=5 packet_bytes=12 mode=pio3 reason=nodma_quirk"));
            uint8_t p[12] = {0x28,0,0,0,0,7,0,0,2};
            CHECK(!atapi_packet(d, p, sizeof(p), data, 4096, &done) && done == 4096 && !f.dma_starts);
        } else CHECK(d->dma_enabled && d->mwdma && d->udma_mode == 2 && f.set_xfer == 0x22);
    }
    /* 6. ATA_QUIRK_IVB: word 93 = 2000h (80-conductor bit, validity bit 14
     * clear) on an ICH2 port that reports an 80-conductor cable. */
    for (unsigned c = 0; c < 4; c++) {
        struct fake f; piix_port(&f, 0, 0x244b);
        mwdma_drive(&f, 0, 0x0007, 120, true);
        f.identify[0][93] = 0x2000;
        quirk_words(f.identify[0], "QUANTUM FIREBALLlct10 05", c == 1 ? "A03.0901" : "A03.0900");
        if (c == 2) {                                   /* host: 40-conductor */
            chip_model.regs[0][0x54] = 0; ata_chipset_init(&f.channel.chipset, &pci[0], 0, &chip_ops, 0);
            CHECK(!f.channel.chipset.cable80);
        }
        if (c == 3) f.identify[0][93] = 0x4000;         /* valid, 40-conductor */
        capture_logs = true; captured_logs[0] = 0;
        CHECK(ata_channel_discover(&f.channel) == 1);
        capture_logs = false;
        struct ata_device *d = &f.channel.devices[0];
        CHECK(d->dma_enabled && !d->mwdma && d->quirks == (c == 1 ? 0u : ATA_QUIRK_IVB));
        CHECK(d->udma_mode == (c == 0 ? 5 : 2));
        CHECK(strstr(captured_logs, c == 0 ? "[ata0] dma mode=udma5 unit=0 bm=c000 cable80=1" :
                                    c == 1 ? "[ata0] dma mode=udma2 unit=0 bm=c000 cable80=0" :
                                             "[ata0] dma mode=udma2 unit=0 bm=c000 cable80=0"));
    }
    free(buf);
    registry_init();
    printf("%s fx-piixmwdma NODMA/IVB: listed devices run PIO on every family, port and path (PIIX3/PIIX4 disk, ICH firmware row, firmware restore, CRD-8400B/SN-124 ATAPI) with reason nodma_quirk; unlisted models keep MWDMA/UDMA; IVB relaxes word 93\n",
           ataerr_verdict(before));
}
static void test_piix_mwdma(void)
{
    test_mwdma_detect();
    test_mwdma_plan();
    test_mwdma_transactions();
    test_mwdma_atapi();
    test_mwdma_speed_down();
    test_mwdma_glob();
    test_mwdma_nodma();
}
