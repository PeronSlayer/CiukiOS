/* fx-vmata: rejected PCI timing writes before SET FEATURES must preserve
 * working ATA and ATAPI PIO. The old VMware logs do not contain register
 * echoes: read-only UDMA registers and a busy peer are explicit hypotheses,
 * not claimed measurements of VMware's configuration space. */
static void vmata_config(struct ata_channel *c, unsigned ch, bool subsystem)
{
    memset(&chip_model, 0, sizeof(chip_model));
    memset(pci, 0, MAX_PCI * sizeof(*pci)); npci = 1;
    pci[0] = (struct pci_func){ .vendor=0x8086, .device=0x7111, .bus=0, .dev=7, .fn=1,
        .sub_vendor=subsystem ? 0x15ad : 0, .sub_device=subsystem ? 0x1976 : 0,
        .class_code=1, .subclass=1, .command=5, .prog_if=0x80, .bar={0,0,0,0,0xc001} };
    chip_model.regs[0][0x41] = chip_model.regs[0][0x43] = 0x80;
    c->pci = &pci[0]; c->index = ch; c->dma.base = (uint16_t)(0xc000 + 8 * ch);
    ata_chipset_init(&c->chipset, &pci[0], ch, &chip_ops, 0);
    CHECK(c->chipset.maximum == 2 && !c->chipset.layout && !c->chipset.cable80);
}
static void vmata_refuse(unsigned variant, unsigned ch, unsigned unit)
{
    if (variant == 1) { /* UDMATIM stays zero: UDMA2 cannot be verified. */
        chip_model.readonly[0x4a + ch] = 0xff;
    } else if (variant == 2) { /* Timing works, UDMA enable does not stick. */
        chip_model.readonly[0x48] = 0xff;
    } else if (variant == 3) { /* Refusal before any PCI write. */
        chip_model.peer_status = ATA_BM_ACTIVE;
    } else if (variant == 4) { /* A partial plan whose rollback also fails. */
        chip_model.regs[0][0x48] = (uint8_t)(1u << (2 * ch + unit));
        chip_model.drop_from = 2;
    }
}
static uint8_t vmata_packet_bm_read(void *ctx, uint16_t port)
{
    struct packet_fake *f=ctx;
    unsigned peer=f->disk.channel.dma.base ^ 8u;
    if (port==peer) return chip_model.peer_command;
    if (port==peer+2) return chip_model.peer_status;
    return pbm_in8(ctx,port);
}
static const struct ata_dma_ops vmata_packet_bm_ops={vmata_packet_bm_read,pbm_out8,pbm_out32,pbm_physical};
/* A stale Error register (01h) with successful Status (50h) is the
 * VMware packet trace. ERR is clear, so it must not turn A1h into a fault. */
static uint8_t vmata_packet_in8(void *ctx, uint16_t port)
{
    struct packet_fake *f=ctx;
    uint8_t v=packet_in8(ctx,port);
    if (!f->packet_selected) return v;
    if (port==f->disk.channel.base+1) return 1;
    if ((port==f->disk.channel.control || port==f->disk.channel.base+7) && v==0x40) return 0x50;
    return v;
}
static const struct ata_port_ops vmata_packet_ops={vmata_packet_in8,packet_out8,packet_in16,packet_out16,
    packet_now,packet_deadline,packet_delay,packet_insw,packet_outsw};
static void test_vmata(void)
{
    unsigned disks = 0, packets = 0;
    static uint8_t data[4096];
    for (unsigned ch=0; ch<2; ch++) for (unsigned unit=0; unit<2; unit++)
    for (unsigned variant=0; variant<5; variant++) {
        struct fake f; chip_fixture(&f, ATA_CHIP_PIIX, ch);
        vmata_config(&f.channel, ch, variant & 1);
        f.identify[0][47] = 16; /* C6h succeeds before the PCI refusal. */
        if (unit) {
            f.kind[0] = ABSENT; f.kind[1] = DISK;
            memcpy(f.identify[1], f.identify[0], sizeof(f.identify[0]));
        }
        vmata_refuse(variant, ch, unit);
        uint8_t before[256]; memcpy(before, chip_model.regs[0], sizeof(before));
        capture_logs=true; captured_logs[0]=0;
        int e=ata_channel_discover(&f.channel);
        capture_logs=false;
        struct ata_device *d=&f.channel.devices[unit];
        if (variant==4) {
            CHECK(e<0 && f.channel.stopped && d->block.quarantined && !d->dma_enabled);
            CHECK(strstr(captured_logs, "reason=chipset_rollback"));
            continue;
        }
        CHECK(e==1 && d->identified && !f.channel.stopped && !d->block.quarantined);
        CHECK(d->multiple_sectors==16 && f.multiple[unit]==16);
        CHECK(d->dma_enabled==(variant==0) && d->power_timing_valid==(variant==0));
        if (!variant) {
            CHECK(d->udma_mode==2 && (chip_model.regs[0][0x48] & (1u<<(2*ch+unit))));
        } else {
            CHECK(!memcmp(before, chip_model.regs[0], sizeof(before)));
            CHECK(strstr(captured_logs, variant==3 ? "reason=chipset_master_busy" : "reason=chipset_readback"));
            CHECK(!strstr(captured_logs, "fault unit="));
            if (variant==1) CHECK(strstr(captured_logs, "expected=02 observed=00") ||
                                  strstr(captured_logs, "expected=20 observed=00"));
        }
        CHECK(!command_data(d, 7, 2, data, false));
        for (unsigned i=0; i<512; i++) CHECK(fs_rd16(data+2*i)==sector_word(7+i/256,i%256));
        CHECK(f.dma_starts==(variant==0 ? 1u : 0u));
        disks++;
    }
    for (unsigned ch=0; ch<2; ch++) for (unsigned unit=0; unit<2; unit++)
    for (unsigned variant=0; variant<5; variant++) {
        struct packet_fake f; pdma_fresh(&f, false); pdma_identity(&f, 7, 0);
        struct ata_channel *c=&f.disk.channel;
        vmata_config(c, ch, variant & 1);
        c->ops=&vmata_packet_ops; c->dma.ops=&vmata_packet_bm_ops;
        f.packet_unit=unit;
        struct ata_device *d=&c->devices[unit];
        d->present=d->atapi=true; d->identified=d->dma_enabled=false;
        vmata_refuse(variant, ch, unit);
        uint8_t before[256]; memcpy(before, chip_model.regs[0], sizeof(before));
        capture_logs=true; captured_logs[0]=0;
        kmutex_lock(&c->mutex); int e=identify_packet(d); kmutex_unlock(&c->mutex);
        capture_logs=false;
        if (variant==4) {
            CHECK(e<0 && c->stopped && d->block.quarantined && !d->dma_enabled && !f.set_features);
            CHECK(strstr(captured_logs, "reason=chipset_rollback"));
            continue;
        }
        CHECK(!e && d->identified && !c->stopped && !d->block.quarantined);
        CHECK(d->dma_enabled==(variant==0) && d->power_timing_valid==(variant==0));
        CHECK(f.set_features==(variant==0 ? 1u : 0u));
        if (variant) {
            CHECK(!memcmp(before, chip_model.regs[0], sizeof(before)));
            CHECK(!strcmp(d->packet_dma_reason, variant==3 ? "chipset_master_busy" : "chipset_readback"));
            CHECK(strstr(captured_logs, variant==3 ? "mode=pio reason=chipset_master_busy" : "mode=pio reason=chipset_readback"));
            CHECK(!strstr(captured_logs, "fault unit="));
        } else CHECK(d->udma_mode==2 && !strcmp(d->packet_dma_reason, "negotiated"));
        uint8_t p[12]={0x28,0,0,0,0,7,0,0,2}; uint32_t done=0;
        CHECK(!atapi_packet(d,p,sizeof(p),data,sizeof(data),&done) && done==sizeof(data));
        CHECK(f.dma_starts==(variant==0 ? 1u : 0u));
        CHECK(f.data_words==(variant==0 ? 0u : 2048u));
        packets++;
    }
    registry_init();
    printf("PASS fx-vmata PIIX4: %u disk and %u packet cases, UDMA2 or readable PIO, C6/A1 success, rollback containment\n", disks, packets);
}
