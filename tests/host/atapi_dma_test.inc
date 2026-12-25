/* fx-dosvideo: ATAPI bus-master DMA (READ(10)/READ CD) through the real
 * ata.c packet paths, an SFF-8038i master model on the packet fake and the
 * PIIX chipset model. Included by ata_test.c after ata_chipset_test.inc.
 * SPDX-License-Identifier: GPL-2.0-only */
static _Alignas(4) struct ata_prd pdma_table[ATA_DMA_PRDS];
static _Alignas(4096) uint8_t pdma_bounce[ATA_DMA_BYTES];
#define PDMA_PRD_PHYS 0x100000u
#define PDMA_BOUNCE_PHYS 0x200000u
#define PDMA_DIRECT_PHYS 0x300000u
static uint8_t pbm_in8(void *ctx, uint16_t port)
{
    struct packet_fake *f=ctx; uint16_t base=f->disk.channel.dma.base;
    if (port==base) return f->bm_command;
    if (port==base+2) return f->bm_status;
    return 0; /* the peer engine of this function is idle */
}
static void packet_dma_run(struct packet_fake *f);
static void pbm_out8(void *ctx, uint16_t port, uint8_t value)
{
    struct packet_fake *f=ctx; uint16_t base=f->disk.channel.dma.base;
    if (port==base) {
        CHECK(!((value^f->bm_command)&8) || !(f->bm_command&1));
        f->bm_command=value;
        if (value&1) {
            f->dma_starts++; f->bm_status|=1;
            f->cdb_complete_at_start=f->packet_words==f->packet_length/2;
            if (f->dma_ready) { if (f->dma_defer) f->dma_live=true; else packet_dma_run(f); }
        } else {
            f->dma_live=false;
            if (!f->dma_stuck_master) f->bm_status&=~1u;
        }
        return;
    }
    if (port==base+2) {
        CHECK((value&0x60)==(f->bm_status&0x60));
        f->bm_status=(uint8_t)((f->bm_status&0x81)|(value&0x60)|((f->bm_status&6)&~value));
    }
}
static void pbm_out32(void *ctx, uint16_t port, uint32_t value)
{
    struct packet_fake *f=ctx;
    CHECK(port==f->disk.channel.dma.base+4 && !(f->bm_command&1)); f->bm_table=value;
}
static bool pbm_physical(void *ctx, const void *buf, uint32_t bytes, bool writable, uint32_t *phys)
{
    struct packet_fake *f=ctx; (void)bytes; CHECK(writable);
    if (!f->dma_direct) return false;
    f->dma_direct_buffer=(uint8_t *)buf; *phys=f->dma_direct_phys; return true;
}
static const struct ata_dma_ops pbm_ops={pbm_in8,pbm_out8,pbm_out32,pbm_physical};
/* The device ends the command: INTRQ, which the master latches. */
static void packet_dma_end(struct packet_fake *f)
{
    f->bm_status|=ATA_BM_IRQ; interrupt(&f->disk);
}
static void packet_dma_after_cdb(struct packet_fake *f)
{
    if (f->status&1) { packet_dma_end(f); return; }      /* CHECK CONDITION before data */
    uint32_t total=0;
    for (unsigned i=0;i<f->phase_count;i++) total+=f->phases[i];
    f->phase_index=f->phase_count;
    f->dma_bytes=total; f->status=0x58; f->reason=2; f->dma_ready=true; /* DMARQ */
}
static void packet_dma_run(struct packet_fake *f)
{
    struct ata_dma *m=&f->disk.channel.dma;
    CHECK(f->dma_ready && m->armed && (f->bm_command&8) && f->bm_table==m->prd_phys);
    uint32_t phys=m->bounced ? m->bounce_phys : f->dma_direct_phys, off=0;
    for (unsigned i=0;i<ATA_DMA_PRDS;i++) {
        struct ata_prd *prd=&m->prd[i]; uint32_t count=prd->count ? prd->count : 65536u;
        CHECK(prd->address==phys+off && !(prd->address&1) && !(count&1));
        CHECK((prd->address&65535u)+count<=65536u && !(prd->flags&0x7fff));
        off+=count;
        if (prd->flags&0x8000) break;
    }
    CHECK(off==f->dma_bytes && off==m->bytes);
    uint32_t moved=f->dma_check_after && f->dma_check_after<off ? f->dma_check_after : off;
    memcpy(m->bounced ? m->bounce : f->dma_direct_buffer,f->bytes,moved);
    f->dma_ready=false; f->dma_transfers++;
    g_ticks+=1; /* deterministic transfer time, no CPU data-port words */
    f->status=f->dma_check_after ? 0x41 : f->zero_status ? 0 : 0x40; f->reason=3;
    f->dma_check_after=0;
    f->bm_status=(uint8_t)((f->bm_status&0xe0)|(f->dma_bm_error ? ATA_BM_ERROR : 0));
    packet_dma_end(f);
}
static void packet_dma_schedule(void)
{
    struct packet_fake *f=packet_running;
    if (f->dma_live && !f->disk.pending) { f->dma_live=false; packet_dma_run(f); }
    irq_schedule();
}
/* Packet unit with the master attached as ata_dma_setup would (the channel
 * is already discovered, so the fields are assigned directly). */
static struct ata_device *pdma_fresh(struct packet_fake *f, bool enabled)
{
    packet_fresh(f,12); f->responses=true;
    struct ata_channel *c=&f->disk.channel;
    memset(pdma_table,0,sizeof(pdma_table));
    c->dma=(struct ata_dma){ .ops=&pbm_ops, .ctx=f, .base=0xc000, .prd=pdma_table, .prd_phys=PDMA_PRD_PHYS,
        .bounce=pdma_bounce, .bounce_phys=PDMA_BOUNCE_PHYS, .claim=-1 };
    f->bm_status=0x60; f->dma_direct_phys=PDMA_DIRECT_PHYS;
    on_schedule=packet_dma_schedule;
    struct ata_device *d=&c->devices[1];
    d->dma_enabled=enabled; d->udma_mode=2;
    /* fx-ataerr: as identify_packet, EH's transfer masks follow the
     * negotiated mode (eh_init_device runs after packet_dma_enable). */
    d->eh.xfer.udma_mask=enabled ? 0x07 : 0; d->eh.xfer.dma=enabled;
    return d;
}
static void unexpected_dma_sleep(void) { CHECK(!"fixed sleep during READ(10)"); }
static void test_atapi_dma_reads(void)
{
    struct packet_fake f; static uint8_t data[65536+32]; uint32_t done;
    /* 1. READ(10) 1..32 blocks, bounce and direct, immediate and deferred. */
    for (unsigned variant=0;variant<4;variant++) for (unsigned blocks=1;blocks<=32;blocks+=blocks<4 ? 1 : 7) {
        struct ata_device *d=pdma_fresh(&f,true);
        f.dma_direct=variant&1; f.dma_defer=variant&2;
        uint8_t p[12]={0x28,0,0,0,0,7,0,0,(uint8_t)blocks};
        memset(data,0xa5,sizeof(data)); uint64_t start=g_ticks;
        unsigned sleeps=schedules;
        uint32_t edges=d->channel->irq_sequence;
        on_sleep=unexpected_dma_sleep;
        CHECK(!atapi_packet(d,p,sizeof(p),data,blocks*2048,&done));
        on_sleep=0;
        CHECK(d->channel->irq_sequence==edges+1);
        CHECK(done==blocks*2048 && data[blocks*2048]==0xa5);
        for (unsigned i=0;i<blocks*2048;i++) if (data[i]!=packet_data_byte(i)) { CHECK(data[i]==packet_data_byte(i)); break; }
        CHECK(f.dma_starts==1 && f.dma_transfers==1 && f.cdb_complete_at_start && !f.data_words);
        CHECK((f.features&5)==1 && f.count_register==(blocks*2048>63u*1024u ? 63u*1024u : blocks*2048));
        CHECK(d->packet_dma_commands==1 && !d->packet_pio_commands && d->dma_enabled && !d->dma_quarantined);
        CHECK(!f.disk.channel.stopped && !f.disk.channel.dma.armed && !(f.bm_status&1) && !dma_pin_live);
        CHECK(g_ticks-start<=3 && schedules-sleeps<=2); /* one interrupt wait, no polling sleeps */
    }
    /* 2. The same read without DMA: every byte through the data port. */
    {
        struct ata_device *d=pdma_fresh(&f,false);
        uint8_t p[12]={0x28,0,0,0,0,7,0,0,4};
        CHECK(!atapi_packet(d,p,sizeof(p),data,4*2048,&done) && done==4*2048);
        CHECK(!f.dma_starts && f.data_words==4*1024 && !(f.features&1) && d->packet_pio_commands==1);
    }
    /* 3. Small control packets stay PIO even with DMA enabled. */
    {
        struct ata_device *d=pdma_fresh(&f,true);
        uint8_t p[12]={0x12,0,0,0,36};
        CHECK(!atapi_packet(d,p,sizeof(p),data,36,&done) && done==36 && !f.dma_starts && !(f.features&1));
        uint8_t q[12]={0x28,0,0,0,0,7,0,0,1};
        unsigned words=f.data_words;
        CHECK(!atapi_packet(d,q,sizeof(q),data+1,2048,&done) && f.dma_starts==1 && f.data_words==words); /* odd buffer: bounce */
        for (unsigned i=0;i<2048;i++) if (data[1+i]!=packet_data_byte(i)) { CHECK(false); break; }
    }
    /* 4. CHECK CONDITION under DMA: sense by PIO, DMA stays enabled. */
    for (unsigned sense=0;sense<3;sense++) {
        struct ata_device *d=pdma_fresh(&f,true);
        f.check=true; f.sense_key=sense==2 ? 6 : 2; f.asc=sense==0 ? 0x3a : 4;
        uint32_t gen=d->block.media_generation;
        uint8_t p[12]={0x28,0,0,0,0,7,0,0,2};
        CHECK(atapi_packet(d,p,sizeof(p),data,4096,&done)==-FS_EIO && !done);
        CHECK(d->dma_enabled && !d->dma_quarantined && !f.disk.channel.stopped && !d->block.quarantined);
        CHECK(d->block.media_generation>gen && d->sense_key==f.sense_key && f.packets==2 && f.dma_starts==1);
        CHECK(!dma_pin_live && !(f.bm_status&1));
    }
    /* 5. Master error with both engines idle (and a zero packet status,
     *    no DRDY). fx-ataerr round 2: libata EH, not the f1-92 one-shot PIO
     *    repeat: AC_ERR_HOST_BUS (ata_bmdma_error_handler), revalidation
     *    without a reset, DMA kept (a host bus error never slows the unit,
     *    ata_eh_speed_down). A passthrough packet is not retried
     *    (scsi_noretry_cmd); the block layer's READ(10) gets sr's
     *    MAX_RETRIES and succeeds by DMA once the master error is gone. */
    for (unsigned zero=0;zero<2;zero++) {
        struct ata_device *d=pdma_fresh(&f,true);
        f.dma_bm_error=true; f.zero_status=zero;
        uint8_t p[12]={0x28,0,0,0,0,7,0,0,4};
        unsigned resets=f.disk.resets;
        capture_logs=true; captured_logs[0]=0;
        memset(data,0,sizeof(data));
        CHECK(atapi_packet(d,p,sizeof(p),data,4*2048,&done)==-FS_EIO && !done);
        capture_logs=false;
        CHECK(d->dma_enabled && !d->dma_quarantined && !d->dma_retries && !d->packet_pio_commands);
        CHECK(!f.disk.channel.stopped && !d->block.quarantined && f.dma_starts==1);
        CHECK(strstr(captured_logs,"dma error unit=1") && strstr(captured_logs,"cause=bm_error"));
        if (zero) {
            /* No DRDY in the result: ata_eh_analyze_tf adds AC_ERR_HSM, which
             * asks a reset; the unit is revalidated and stays in DMA. */
            CHECK((d->eh.err_mask&(ATA_AC_HOST_BUS|ATA_AC_HSM))==(ATA_AC_HOST_BUS|ATA_AC_HSM) && f.disk.resets==resets+1);
            CHECK(strstr(captured_logs,"class=hsm"));
            continue;
        }
        CHECK(d->eh.err_mask==ATA_AC_HOST_BUS && !d->eh.speed_downs && f.disk.resets==resets);
        CHECK(strstr(captured_logs,"class=host_bus") && strstr(captured_logs,"action=revalidate"));
        CHECK(!atapi_ready(d) && d->block.capacity);   /* READ CAPACITY for the block layer */
        unsigned starts=f.dma_starts;
        CHECK(d->block.read(&d->block,7,4,data)==-FS_EIO && f.dma_starts==starts+1+ATA_EH_SR_MAX_RETRIES);
        CHECK(d->dma_enabled && !d->eh.speed_downs && !d->block.quarantined && !f.disk.channel.stopped);
        f.dma_bm_error=false; starts=f.dma_starts;
        CHECK(!d->block.read(&d->block,7,4,data) && f.dma_starts==starts+1);
        for (unsigned i=0;i<4*2048;i++) if (data[i]!=packet_data_byte(i)) { CHECK(data[i]==packet_data_byte(i)); break; }
    }
    /* 6. A drive stuck BSY after PACKET under DMA: the medium deadline ends
     *    it; fx-ataerr round 2: libata EH (reset, IDENTIFY PACKET); the
     *    drive hangs every command, so the packet unit alone is disabled
     *    and the channel and the disk stay in service. */
    {
        struct ata_device *d=pdma_fresh(&f,true); f.timeout=true;
        uint8_t p[12]={0x28,0,0,0,0,7,0,0,2};
        CHECK(atapi_packet(d,p,sizeof(p),data,4096,&done)==-FS_EIO);
        CHECK(!f.disk.channel.stopped && d->block.quarantined && !f.disk.channel.devices[0].block.quarantined);
        CHECK(!f.dma_starts && !dma_pin_live);
        uint8_t peer[512]; CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
    }
    /* 7. READ CD (CD-DA, 2352-byte sectors) also moves by DMA. */
    {
        struct ata_device *d=pdma_fresh(&f,true);
        uint8_t p[12]={0xbe,0x04,0,0,0,150,0,0,3,0x10};
        CHECK(!atapi_packet(d,p,sizeof(p),data,3*2352,&done) && done==3*2352 && f.dma_starts==1 && !f.data_words);
        for (uint32_t i=0;i<3*2352;i++) if (data[i]!=packet_cdda_byte(150+i/2352,i%2352)) { CHECK(false); break; }
    }
    /* fx-ataerr round 2: a DMA READ(10) that ends in MEDIUM ERROR after three
     *    blocks (information field = the fourth): sr_done completes the three,
     *    through the bounce and directly; REQUEST SENSE by PIO leaves the bounce. */
    for (unsigned direct=0;direct<2;direct++) {
        struct ata_device *d=pdma_fresh(&f,true); f.dma_direct=direct;
        CHECK(!atapi_ready(d) && d->block.capacity==64);
        f.dma_check_after=3*2048; f.sense_key=3; f.asc=0x11; f.sense_info_valid=true; f.sense_info=7+3;
        memset(data,0,sizeof(data)); uint32_t good=0;
        CHECK(ataerr_request(&d->block,false,7,8,data,false,&good)==-FS_EIO && good==3 && f.dma_starts==1);
        for (unsigned i=0;i<3*2048;i++) if (data[i]!=packet_data_byte(i)) { CHECK(!"DMA partial data"); break; }
        CHECK(d->dma_enabled && !d->block.quarantined && !f.disk.channel.stopped);
        CHECK(d->block.capacity==10);   /* the 64-block fixture: block 10 lies in the run-out area */
        f.sense_info_valid=false;
    }
    /* 8. Time and CPU bound against PIO on a drive with a 1 ms media gap
     *    between 2 KiB DRQ phases (the T23's CD in PIO): 32 blocks. */
    {
        struct ata_device *d=pdma_fresh(&f,false);
        f.read_phase_bytes=2048; f.phase_busy_ms=1;
        uint8_t p[12]={0x28,0,0,0,0,7,0,0,32}; uint64_t start=g_ticks;
        CHECK(!atapi_packet(d,p,sizeof(p),data,65536,&done) && done==65536);
        uint64_t pio_ticks=g_ticks-start; unsigned pio_words=f.data_words;
        d=pdma_fresh(&f,true); f.read_phase_bytes=2048; f.phase_busy_ms=1; start=g_ticks;
        CHECK(!atapi_packet(d,p,sizeof(p),data,65536,&done) && done==65536);
        uint64_t dma_ticks=g_ticks-start;
        CHECK(pio_words==32768 && !f.data_words && pio_ticks>=31 && dma_ticks<=3);
        printf("PASS fx-dosvideo ATAPI 64 KiB READ(10): PIO %u data-port words %llu ms, DMA 0 words %llu ms (model)\n",
               pio_words,(unsigned long long)pio_ticks,(unsigned long long)dma_ticks);
    }
}
/* Discovery: IDENTIFY PACKET -> PIIX timing plan -> SET FEATURES -> verify. */
static void pdma_identity(struct packet_fake *f, uint16_t udma, uint16_t cable)
{
    memset(f->packet_id,0,sizeof(f->packet_id)); f->use_packet_id=true;
    f->packet_id[0]=0x8580;                 /* ATAPI, CD-ROM, 12-byte packet */
    f->packet_id[49]=0x0300; f->packet_id[53]=0x0006;
    f->packet_id[63]=0x0007; f->packet_id[88]=udma; f->packet_id[93]=cable; f->packet_id[80]=0x00f0;
    for (unsigned i=27;i<47;i++) f->packet_id[i]=0x4344;
}
/* fx-piixmwdma: the Intel function pdma_identify models (ICH2-M by default). */
static uint16_t pdma_device = 0x244a;
static int pdma_identify(struct packet_fake *f, enum ata_family family, bool attach)
{
    struct ata_channel *c=&f->disk.channel; struct ata_device *d=&c->devices[1];
    memset(&chip_model,0,sizeof(chip_model)); memset(pci,0,MAX_PCI*sizeof(*pci)); npci=2;
    pci[0]=(struct pci_func){.bus=0,.dev=31,.fn=1,.class_code=1,.subclass=1,.command=5,.prog_if=0x80,
        .bar={0,0,0,0,0xc001}};
    pci[1]=(struct pci_func){.class_code=6,.subclass=1,.dev=7};
    uint8_t *r=chip_model.regs[0];
    if (family==ATA_CHIP_PIIX) { pci[0].vendor=0x8086; pci[0].device=pdma_device; r[0x41]=r[0x43]=0x80; }
    else { pci[0].vendor=pci[1].vendor=0x1106; pci[0].device=0x0571; pci[1].device=0x0686; pci[1].revision=0x40; r[0x40]=3; }
    ata_chipset_init(&c->chipset,&pci[0],0,&chip_ops,0); c->pci=&pci[0];
    if (!attach) c->dma.ops=0;
    d->identified=false; d->dma_enabled=false; d->dma_quarantined=false; d->packet_dma_reason=0;
    kmutex_lock(&c->mutex); int e=identify_packet(d); kmutex_unlock(&c->mutex);
    return e;
}
static void test_atapi_dma_negotiation(void)
{
    struct packet_fake f; struct ata_device *d; static uint8_t data[8192]; uint32_t done;
    /* ICH2-M (8086:244A), no 80-wire cable: UDMA2, programmed and verified. */
    d=pdma_fresh(&f,false); pdma_identity(&f,0x0007,0);
    capture_logs=true; captured_logs[0]=0;
    CHECK(!pdma_identify(&f,ATA_CHIP_PIIX,true));
    capture_logs=false;
    CHECK(d->identified && d->dma_enabled && d->udma_mode==2 && f.set_features==1 && f.set_mode==2);
    CHECK(!strcmp(d->packet_dma_reason,"negotiated") && d->power_timing_valid && !d->packet_dmadir);
    CHECK((chip_model.regs[0][0x48]&2) && ((chip_model.regs[0][0x4a]>>4)&3)==2);
    CHECK(strstr(captured_logs,"kind=atapi type=5 packet_bytes=12 mode=udma2 bm=c000 dmadir=0 reason=negotiated"));
    CHECK(!f.disk.channel.stopped && !d->block.quarantined);
    uint8_t p[12]={0x28,0,0,0,0,7,0,0,2};
    CHECK(!atapi_packet(d,p,sizeof(p),data,4096,&done) && done==4096 && f.dma_starts==1 && !f.data_words);
    /* ATA/ATAPI-7 device with DMADIR (word 62 bit 15): Features bit 2. */
    d=pdma_fresh(&f,false); pdma_identity(&f,0x0007,0); f.packet_id[80]=0x0080; f.packet_id[62]=0x8000;
    CHECK(!pdma_identify(&f,ATA_CHIP_PIIX,true) && d->dma_enabled && d->packet_dmadir);
    CHECK(!atapi_packet(d,p,sizeof(p),data,4096,&done) && (f.features&5)==5);
    /* SET FEATURES refused (ABRT): PIO, no quarantine, reads still work. */
    d=pdma_fresh(&f,false); pdma_identity(&f,0x0007,0); f.set_features_abort=true;
    CHECK(!pdma_identify(&f,ATA_CHIP_PIIX,true));
    CHECK(d->identified && !d->dma_enabled && !strcmp(d->packet_dma_reason,"set_features_refused"));
    CHECK(!f.disk.channel.stopped && !d->block.quarantined);
    f.set_features_abort=false; f.command=0;
    CHECK(!atapi_packet(d,p,sizeof(p),data,4096,&done) && !f.dma_starts && f.data_words==2048);
    /* The device does not report the new mode: PIO (mode_verify). */
    d=pdma_fresh(&f,false); pdma_identity(&f,0x0007,0); f.set_features_keep_mode=true;
    CHECK(!pdma_identify(&f,ATA_CHIP_PIIX,true) && !d->dma_enabled && !strcmp(d->packet_dma_reason,"mode_verify"));
    /* No UDMA in IDENTIFY PACKET, an unqualified family, no bus master. */
    d=pdma_fresh(&f,false); pdma_identity(&f,0x0007,0); f.packet_id[49]=0x0200;
    CHECK(!pdma_identify(&f,ATA_CHIP_PIIX,true) && !d->dma_enabled && !f.set_features &&
          !strcmp(d->packet_dma_reason,"identify_no_udma"));
    d=pdma_fresh(&f,false); pdma_identity(&f,0x0007,0);
    CHECK(!pdma_identify(&f,ATA_CHIP_VIA,true) && !d->dma_enabled && !f.set_features &&
          !strcmp(d->packet_dma_reason,"atapi_dma_unqualified"));
    d=pdma_fresh(&f,false); pdma_identity(&f,0x0007,0);
    CHECK(!pdma_identify(&f,ATA_CHIP_PIIX,false) && !d->dma_enabled && !f.set_features &&
          !strcmp(d->packet_dma_reason,"bm_unavailable"));
    /* An ATA IDENTIFY block is never accepted by the packet plan, nor a
     * packet block by the ATA plan. */
    struct ata_timing_plan plan; uint8_t id[512]={0};
    for (unsigned i=0;i<256;i++) fs_wr16(id+i*2,f.packet_id[i]);
    struct ata_chipset s=f.disk.channel.chipset; s.family=ATA_CHIP_PIIX; s.maximum=5;
    CHECK(ata_chipset_plan(&s,1,id,&plan)<0);
    fs_wr16(id,0x0040); CHECK(ata_chipset_plan_packet(&s,1,id,&plan)<0);
    puts("PASS fx-dosvideo ATAPI DMA: PIIX negotiation and verify, DMADIR, refusal/verify/unqualified stay PIO, READ(10)/READ CD by bus master, CHECK CONDITION keeps DMA, idle master error repeats once by PIO, stuck drive quarantines");
}
/* fx-safedisc round 2 (F1): MEDIA_CD_SCSI on a DMA-enabled unit is PIO.
 * A short READ(10) or READ CD into an oversized buffer reports the bytes the
 * drive moved; the caller's buffer beyond them is untouched and the rest of
 * the kernel bounce is zero (allocated zeroed); no bus-master start, no
 * failure, no reset, DMA stays enabled for the block layer. */
static void test_media_cd_scsi_dma(void)
{
    struct packet_fake f; struct process proc; memset(&proc, 0, sizeof(proc));
    void (*schedule_hook)(void) = on_schedule;
    struct ata_device *d = pdma_fresh(&f, true); f.scsi_model = true; f.synthetic_blocks = 1000;
    CHECK(!storage_setup(&optical_store, 32768) && !optical_bind(&optical_store, 1, d));
    cd_bounce_mode = true;
    const uint32_t data = CD_USER_BASE + 4096;
    unsigned starts = f.dma_starts, resets = f.disk.resets, eh_failures = d->eh.failures;   /* not `failures`: CHECK's counter */
    const uint8_t reads[][12] = { { 0x28, 0, 0, 0, 0, 20, 0, 0, 1 }, { 0xbe, 2 << 2, 0, 0, 0, 21, 0, 0, 1, 0x10 },
                                  { 0xbe, 2 << 2, 0, 0, 0, 22, 0, 0, 1, 0xf8 } };
    const uint32_t moved[] = { 2048, 2048, 2352 };
    for (unsigned k = 0; k < 3; k++) {
        memset(cd_bounce_memory, 0x5a, sizeof(cd_bounce_memory));
        memset(cd_user + 4096, 0xcc, 65536 + 16);
        unsigned words = f.data_words;
        struct ciuki_media_cd_scsi r = scsi_record(1, reads[k], reads[k][0] == 0x28 ? 10 : 12, data, 65536);
        CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == moved[k] && !r.overrun);
        CHECK(f.dma_starts == starts && f.data_words - words == moved[k] / 2);
        uint32_t lba = 20 + k, at = k == 2 ? 16 : 0;
        bool same = true, untouched = true, zero = true;
        for (unsigned i = 0; i < 2048; i++) if (cd_user[4096 + at + i] != packet_lba_byte(lba, i)) same = false;
        for (uint32_t i = moved[k]; i < 65536 + 16; i++) if (cd_user[4096 + i] != 0xcc) untouched = false;
        for (uint32_t i = moved[k]; i < 65536; i++) if (cd_bounce_memory[i] != 0) zero = false;
        CHECK(same && untouched && zero && !cd_bounce_pages_out);
    }
    CHECK(f.disk.resets == resets && d->eh.failures == eh_failures && !d->block.quarantined && d->dma_enabled &&
          !d->dma_quarantined && !d->packet_dma_commands);
    cd_bounce_mode = false;
    storage_destroy(&optical_store);
    on_schedule = schedule_hook;
    puts("PASS fx-safedisc round 2 MEDIA_CD_SCSI on a DMA unit: PIO only, short READ(10)/READ CD into a 64 KiB buffer report the bytes moved, zeroed bounce, untouched user tail, DMA kept for the block layer");
}
static void test_atapi_dma(void)
{
    test_atapi_dma_reads();
    test_atapi_dma_negotiation();
    test_media_cd_scsi_dma();
}
