/* fx-vmata: rejected PCI timing writes before SET FEATURES must preserve
 * working ATA and ATAPI PIO. The old VMware logs do not contain register
 * echoes: read-only UDMA registers and a busy peer are explicit hypotheses,
 * not claimed measurements of VMware's configuration space. */
static struct {
    unsigned kind, unit, injected;
} vmata_observation;
/* Discovery marks the unit identified immediately before the timing plan.
 * Inject exactly the first programming observation; later reads are idle. */
static bool vmata_observe(struct ata_channel *c, uint16_t port, uint8_t *value)
{
    if (!vmata_observation.kind || vmata_observation.injected ||
        !c->devices[vmata_observation.unit].identified) return false;
    static const uint8_t device_status[]={0xff,0,ATA_BSY,ATA_DRQ};
    unsigned kind=vmata_observation.kind;
    if (kind<=4 && port==c->control) *value=device_status[kind-1];
    else if (kind==5 && port==c->dma.base) *value=1;
    else if (kind==6 && port==c->dma.base+2) *value=ATA_BM_ACTIVE;
    else return false;
    vmata_observation.injected++;
    return true;
}
static uint8_t vmata_disk_in8(void *ctx, uint16_t port)
{
    struct fake *f=ctx; uint8_t value;
    return vmata_observe(&f->channel,port,&value) ? value : fake_in8(ctx,port);
}
static uint8_t vmata_disk_bm_read(void *ctx, uint16_t port)
{
    struct fake *f=ctx; uint8_t value;
    return vmata_observe(&f->channel,port,&value) ? value : chip_bm_read(ctx,port);
}
static const struct ata_port_ops vmata_disk_ops={vmata_disk_in8,fake_out8,fake_in16,fake_out16,
    fake_now,fake_deadline,fake_delay,fake_insw,fake_outsw};
static const struct ata_dma_ops vmata_disk_bm_ops={vmata_disk_bm_read,fake_out8,dma_out32,dma_physical};
static void vmata_config(struct ata_channel *c, unsigned ch, bool subsystem)
{
    memset(&vmata_observation,0,sizeof(vmata_observation));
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
    struct packet_fake *f=ctx; uint8_t value;
    if (vmata_observe(&f->disk.channel,port,&value)) return value;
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
    uint8_t observation;
    if (vmata_observe(&f->disk.channel,port,&observation)) return observation;
    uint8_t v=packet_in8(ctx,port);
    if (!f->packet_selected) return v;
    if (port==f->disk.channel.base+1) return 1;
    if ((port==f->disk.channel.control || port==f->disk.channel.base+7) && v==0x40) return 0x50;
    return v;
}
static const struct ata_port_ops vmata_packet_ops={vmata_packet_in8,packet_out8,packet_in16,packet_out16,
    packet_now,packet_deadline,packet_delay,packet_insw,packet_outsw};
static void vmata_check_contained(struct ata_channel *c)
{
    CHECK(c->stopped && c->devices[0].block.quarantined && c->devices[1].block.quarantined);
    CHECK(!chip_model.writes && vmata_observation.injected==1);
    /* A second observation is idle, but must never overturn the refusal. */
    uint8_t status=c->ops->in8(c->port_ctx,c->control);
    CHECK(status && status!=0xff && !(status & (ATA_BSY|ATA_DRQ|ATA_ERR|ATA_DF)));
    CHECK(!(c->dma.ops->in8(c->dma.ctx,c->dma.base) & 1));
    CHECK(!(c->dma.ops->in8(c->dma.ctx,c->dma.base+2) & ATA_BM_ACTIVE));
    CHECK(!strcmp(c->chipset.reason,vmata_observation.kind<=4 ? "chipset_device_busy" : "chipset_master_busy"));
    CHECK(!strstr(captured_logs,"kind=ata mode=pio reason=chipset_") &&
          !strstr(captured_logs,"kind=atapi mode=pio reason=chipset_"));
}
static void test_vmata_first_refusal(void)
{
    unsigned cases=0;
    for (unsigned ch=0;ch<2;ch++) for (unsigned unit=0;unit<2;unit++)
    for (unsigned kind=1;kind<=6;kind++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,ch);
        vmata_config(&f.channel,ch,true);
        f.channel.ops=&vmata_disk_ops; f.channel.dma.ops=&vmata_disk_bm_ops;
        if (unit) {
            f.kind[0]=ABSENT; f.kind[1]=DISK;
            memcpy(f.identify[1],f.identify[0],sizeof(f.identify[0]));
        }
        vmata_observation.kind=kind; vmata_observation.unit=unit;
        capture_logs=true; captured_logs[0]=0;
        int e=ata_channel_discover(&f.channel);
        capture_logs=false;
        CHECK(e<0 && !f.channel.devices[unit].dma_enabled && !f.dma_starts && f.command!=0xef);
        vmata_check_contained(&f.channel);
        cases++;

        struct packet_fake p; pdma_fresh(&p,false); pdma_identity(&p,7,0);
        struct ata_channel *c=&p.disk.channel;
        vmata_config(c,ch,true);
        c->ops=&vmata_packet_ops; c->dma.ops=&vmata_packet_bm_ops; p.packet_unit=unit;
        struct ata_device *d=&c->devices[unit];
        d->present=d->atapi=true; d->identified=d->dma_enabled=false;
        vmata_observation.kind=kind; vmata_observation.unit=unit;
        capture_logs=true; captured_logs[0]=0;
        kmutex_lock(&c->mutex); e=identify_packet(d); kmutex_unlock(&c->mutex);
        capture_logs=false;
        CHECK(e<0 && !d->dma_enabled && !p.dma_starts && !p.set_features);
        vmata_check_contained(c);
        cases++;
    }
    memset(&vmata_observation,0,sizeof(vmata_observation));
    printf("PASS fx-vmata first refusal: %u disk/packet cases, FF/zero/BSY/DRQ/local Start/Active stay contained despite idle second samples\n",cases);
}
static void test_vmata_scope(void)
{
    unsigned cases=0;
    for (unsigned family=ATA_CHIP_PIIX;family<=ATA_CHIP_AMD;family++)
    for (unsigned ch=0;ch<2;ch++) for (unsigned unit=0;unit<2;unit++)
    for (unsigned refusal=0;refusal<3;refusal++) {
        struct fake f; chip_fixture(&f,(enum ata_family)family,ch);
        if (unit) {
            f.kind[0]=ABSENT; f.kind[1]=DISK;
            memcpy(f.identify[1],f.identify[0],sizeof(f.identify[0]));
        }
        if (!refusal) chip_model.peer_command=1;
        else if (refusal==1) chip_model.peer_status=ATA_BM_ACTIVE;
        else memset(chip_model.readonly,0xff,sizeof(chip_model.readonly));
        uint8_t before[256]; memcpy(before,chip_model.regs[0],sizeof(before));
        CHECK(ata_channel_discover(&f.channel)<0 && f.channel.stopped);
        CHECK(f.channel.devices[0].block.quarantined && f.channel.devices[1].block.quarantined);
        CHECK(!f.channel.devices[unit].dma_enabled && !f.channel.devices[unit].power_timing_valid);
        CHECK(!memcmp(before,chip_model.regs[0],sizeof(before)));
        CHECK(!strcmp(f.channel.chipset.reason,refusal==2 ? "chipset_readback" : "chipset_peer_busy"));
        cases++;
    }
    /* Same family or device number is insufficient without the Intel ID. */
    struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,0); vmata_config(&f.channel,0,true);
    pci[0].vendor=0x1234; chip_model.readonly[0x4a]=0xff;
    CHECK(ata_channel_discover(&f.channel)<0 && f.channel.stopped);
    struct packet_fake p; pdma_fresh(&p,false); pdma_identity(&p,7,0);
    /* ICH2-M shares ATA_CHIP_PIIX, but its packet refusal still contains. */
    struct ata_channel *c=&p.disk.channel;
    vmata_config(c,0,true); pci[0].device=0x244a;
    ata_chipset_init(&c->chipset,&pci[0],0,&chip_ops,0);
    chip_model.readonly[0x4a]=0xff;
    struct ata_device *d=&c->devices[1]; d->identified=d->dma_enabled=false;
    kmutex_lock(&c->mutex); int e=identify_packet(d); kmutex_unlock(&c->mutex);
    CHECK(e<0 && c->stopped && !p.set_features);
    printf("PASS fx-vmata scope: %u ICH/VIA/SiS/ALi/NVIDIA/AMD disk refusals, vendor mismatch and ICH packet refusal retain containment\n",cases);
}
static void test_vmata_bmdma_status(void)
{
    static const uint16_t ids[][4]={
        {0x8086,0x7111,0x15ad,0x1976}, {0x8086,0x7111,0,0},
        {0x8086,0x7111,0x15ac,0x1976}, {0x8086,0x7111,0x15ad,0x1977},
        {0x8086,0x7199,0x15ad,0x1976}, {0x8086,0x244b,0x15ad,0x1976},
        {0x1106,0x0571,0x15ad,0x1976}, {0x1039,0x5513,0x15ad,0x1976},
        {0x10b9,0x5229,0x15ad,0x1976}, {0x10de,0x0065,0x15ad,0x1976},
        {0x1022,0x7469,0x15ad,0x1976}, {0x1234,0x7111,0x15ad,0x1976}
    };
    unsigned cases=0;
    native_dma_ports=true;
    for (unsigned id=0;id<ARRAY_SIZE(ids);id++) for (unsigned ch=0;ch<2;ch++) {
        struct pci_func p={.vendor=ids[id][0],.device=ids[id][1],.sub_vendor=ids[id][2],.sub_device=ids[id][3]};
        struct ata_channel c={.pci=&p};
        c.dma=(struct ata_dma){.ops=&bm_ops,.ctx=&c,.base=(uint16_t)(0xc000+ch*8)};
        for (unsigned raw=0;raw<256;raw++) {
            native_dma_status[ch]=(uint8_t)raw; native_dma_command[ch]=(uint8_t)raw;
            native_dma_status[ch^1]=(uint8_t)raw;
            uint8_t expected=(uint8_t)(id ? raw : raw & ~ATA_BM_ERROR);
            CHECK(c.dma.ops->in8(c.dma.ctx,c.dma.base+2)==expected);
            CHECK(c.dma.ops->in8(c.dma.ctx,c.dma.base)==raw);
            CHECK(c.dma.ops->in8(c.dma.ctx,(c.dma.base^8u)+2)==raw);
            cases++;
        }
        /* Drive the actual production IRQ snapshot with an idle completion.
         * The generic PIIX4 and every near match must retain the error. */
        c.dma.started=true; native_dma_command[ch]=1;
        native_dma_status[ch]=0x60|ATA_BM_IRQ|ATA_BM_ERROR;
        ata_dma_irq(&c);
        CHECK(c.dma.irq_status==(0x60|ATA_BM_IRQ|(id ? ATA_BM_ERROR : 0)));
        CHECK(!native_dma_command[ch]);
        c.pci=0; native_dma_status[ch]=ATA_BM_ERROR;
        CHECK(c.dma.ops->in8(c.dma.ctx,c.dma.base+2)==ATA_BM_ERROR);
    }
    native_dma_ports=false;
    printf("PASS fx-vmata VMware BMDMA: %u exact/near-match raw-byte cases, command/peer reads preserved, completion errors retained outside 8086:7111/15ad:1976\n",cases);
}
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
            CHECK(strstr(captured_logs, variant==3 ? "reason=chipset_peer_busy" : "reason=chipset_readback"));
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
            CHECK(!strcmp(d->packet_dma_reason, variant==3 ? "chipset_peer_busy" : "chipset_readback"));
            CHECK(strstr(captured_logs, variant==3 ? "mode=pio reason=chipset_peer_busy" : "mode=pio reason=chipset_readback"));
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
    test_vmata_first_refusal();
    test_vmata_scope();
    test_vmata_bmdma_status();
    registry_init();
}
