/* fx-vmdma: production discovery, DMA failure containment and PIIX PIO
 * timing against an emulated config space that discards timing writes.
 * SPDX-License-Identifier: GPL-2.0-only */
static void vmdma_pio4(uint16_t id[256])
{
    id[49] |= 0x800;
    id[53] |= 2;
    id[64] = 3; id[67] = 240; id[68] = 120;
}
static void vmdma_log_check(bool unlatched)
{
    const char *line=strstr(captured_logs,"policy=continue");
    CHECK((line!=0)==unlatched);
    if (line) CHECK(!strstr(line+1,"policy=continue"));
    CHECK(!strstr(captured_logs,"chipset rollback") && !strstr(captured_logs,"chipset program refused"));
}
static void vmdma_pio_check(struct ata_device *d)
{
    unsigned ch=d->channel->chipset.channel, unit=d->unit, port=0x40+2*ch;
    CHECK(d->pio_mode==4 && d->pio_timing.count==(unit ? 4u : 3u));
    CHECK(((chip_model.regs[0][port]>>(4*unit))&15)==(d->atapi ? 3u : 7u));
    CHECK(chip_model.regs[0][port+1]&0x40);
    if (unit) CHECK(((chip_model.regs[0][0x44]>>(4*ch))&15)==11);
    else CHECK((chip_model.regs[0][port+1]&0x33)==0x23);
}
static void test_vmdma_modes(void)
{
    unsigned cases=0;
    static uint8_t bytes[4096];
    /* Latching PIIX4, dropped UDMATIM, dropped UDMACTL, both dropped. */
    for (unsigned ch=0;ch<2;ch++) for (unsigned unit=0;unit<2;unit++)
    for (unsigned drop=0;drop<4;drop++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,ch); vmata_config(&f.channel,ch,false);
        vmdma_pio4(f.identify[0]);
        if (unit) { f.kind[0]=ABSENT; f.kind[1]=DISK; memcpy(f.identify[1],f.identify[0],sizeof(f.identify[0])); }
        if (drop&1) chip_model.readonly[0x4a+ch]=0xff;
        if (drop&2) chip_model.readonly[0x48]=0xff;
        capture_logs=true; captured_logs[0]=0;
        CHECK(ata_channel_discover(&f.channel)==1);
        capture_logs=false;
        struct ata_device *d=&f.channel.devices[unit];
        CHECK(d->dma_enabled && d->udma_mode==2 && !f.channel.stopped && !d->block.quarantined);
        CHECK(chip_model.writes==d->power_timing.count); /* complete plan, no rollback */
        vmdma_pio_check(d); vmdma_log_check(drop!=0);
        CHECK(!command_data(d,7,2,bytes,false) && f.dma_starts==1);
        for (unsigned i=0;i<512;i++) CHECK(fs_rd16(bytes+2*i)==sector_word(7+i/256,i%256));
        cases++;

        struct packet_fake p; pdma_fresh(&p,false); pdma_identity(&p,7,0); vmdma_pio4(p.packet_id);
        struct ata_channel *c=&p.disk.channel; vmata_config(c,ch,false);
        c->ops=&vmata_packet_ops; c->dma.ops=&vmata_packet_bm_ops; p.packet_unit=unit;
        d=&c->devices[unit]; d->present=d->atapi=true; d->identified=d->dma_enabled=false;
        if (drop&1) chip_model.readonly[0x4a+ch]=0xff;
        if (drop&2) chip_model.readonly[0x48]=0xff;
        capture_logs=true; captured_logs[0]=0;
        kmutex_lock(&c->mutex);
        CHECK(!identify_packet(d));
        /* A second programming pass must not emit another diagnostic. */
        CHECK(!ata_chipset_program(c,&d->power_timing));
        kmutex_unlock(&c->mutex);
        capture_logs=false;
        CHECK(d->dma_enabled && d->udma_mode==2 && p.set_features==1 && !c->stopped && !d->block.quarantined);
        CHECK(chip_model.writes==2*d->power_timing.count);
        vmdma_pio_check(d); vmdma_log_check(drop!=0);
        uint8_t cmd[12]={0x28,0,0,0,0,7,0,0,2}; uint32_t done=0;
        CHECK(!atapi_packet(d,cmd,sizeof(cmd),bytes,sizeof(bytes),&done) && done==sizeof(bytes) && p.dma_starts==1);
        cases++;
    }
    printf("PASS fx-vmdma modes: %u disk/packet/channel/unit cases; PIIX4 latching or dropped 4A/4B/48, DMA I/O, best PIO4, complete plan and one diagnostic\n",cases);
}
static void test_vmdma_failure(void)
{
    static uint8_t bytes[4096];
    unsigned cases=0;
    for (unsigned ch=0;ch<2;ch++) for (unsigned unit=0;unit<2;unit++)
    for (unsigned drop=1;drop<4;drop++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,ch); vmata_config(&f.channel,ch,false);
        vmdma_pio4(f.identify[0]);
        if (unit) { f.kind[0]=ABSENT; f.kind[1]=DISK; memcpy(f.identify[1],f.identify[0],sizeof(f.identify[0])); }
        if (drop&1) chip_model.readonly[0x4a+ch]=0xff;
        if (drop&2) chip_model.readonly[0x48]=0xff;
        CHECK(ata_channel_discover(&f.channel)==1);
        struct ata_device *d=&f.channel.devices[unit];
        f.fault=DMA_ERROR;
        capture_logs=true; captured_logs[0]=0;
        /* Exercise a published request (EH enabled), not just command_data. */
        uint32_t done=0;
        CHECK(!ataerr_request(&d->block,false,7,2,bytes,false,&done) && done==2);
        capture_logs=false;
        CHECK(!d->dma_enabled && d->dma_quarantined && !f.channel.stopped && !d->block.quarantined);
        CHECK(d->pio_mode==4 && d->power_timing_valid && d->power_timing.count==d->pio_timing.count);
        CHECK(strstr(captured_logs,"mode=pio4 reason=dma_failed_after_unlatched_timing cause=bm_error"));
        CHECK(d->dma_retries==1 && strstr(captured_logs,"dma retry unit="));
        f.fault=GOOD;
        CHECK(!ataerr_request(&d->block,false,7,2,bytes,false,&done) && done==2 && f.dma_starts==1);
        cases++;

        struct packet_fake p; pdma_fresh(&p,false); pdma_identity(&p,7,0); vmdma_pio4(p.packet_id);
        struct ata_channel *c=&p.disk.channel; vmata_config(c,ch,false);
        c->ops=&vmata_packet_ops; c->dma.ops=&vmata_packet_bm_ops; p.packet_unit=unit;
        d=&c->devices[unit]; d->present=d->atapi=true; d->identified=d->dma_enabled=false;
        if (drop&1) chip_model.readonly[0x4a+ch]=0xff;
        if (drop&2) chip_model.readonly[0x48]=0xff;
        kmutex_lock(&c->mutex); CHECK(!identify_packet(d)); kmutex_unlock(&c->mutex);
        p.dma_bm_error=true;
        uint8_t cmd[12]={0x28,0,0,0,0,7,0,0,2}; done=0;
        capture_logs=true; captured_logs[0]=0;
        CHECK(!atapi_packet(d,cmd,sizeof(cmd),bytes,sizeof(bytes),&done) && done==sizeof(bytes));
        capture_logs=false;
        CHECK(!d->dma_enabled && d->dma_quarantined && !c->stopped && !d->block.quarantined);
        CHECK(d->pio_mode==4 && p.dma_starts==1 && p.data_words==2048);
        CHECK(!strcmp(d->packet_dma_reason,"dma_failed_after_unlatched_timing"));
        CHECK(strstr(captured_logs,"mode=pio4 reason=dma_failed_after_unlatched_timing cause=bm_error"));
        CHECK(!atapi_packet(d,cmd,sizeof(cmd),bytes,sizeof(bytes),&done) && p.dma_starts==1 && p.data_words==4096);
        /* Context loss must replay only PIO, never the failed UDMA enable. */
        chip_model.regs[0][0x40+2*ch]=0;
        chip_model.regs[0][0x41+2*ch]=0x80;
        chip_model.regs[0][0x44]=0;
        chip_model.regs[0][0x48]=0;
        c->modes_published=true;
        c->sleeping=true; c->sleep_owner=g_current; power_context_lost=true;
        capture_logs=true; captured_logs[0]=0;
        kmutex_lock(&c->mutex); int resume=ata_power_restore_device(d,false); kmutex_unlock(&c->mutex);
        capture_logs=false;
        if (resume) printf("PIO resume error=%d present=%u identified=%u active=%u armed=%u started=%u\n%s",
                           resume,d->present,d->identified,c->active!=0,c->dma.armed,c->dma.started,captured_logs);
        CHECK(!resume);
        c->sleeping=false; c->sleep_owner=0; power_context_lost=false;
        CHECK(!d->dma_enabled && (p.sector_count&0xf8)==0x08 && p.set_mode==4 && !chip_model.regs[0][0x48]);
        vmdma_pio_check(d);
        cases++;
    }
    printf("PASS fx-vmdma first DMA bus-master failure: %u disk/packet/channel/unit cases demote to PIO4, retain channel and later PIO I/O\n",cases);
}
static void test_vmdma_pio(void)
{
    /* Discrete PIO encoding against explicit mode/cycle/validity fixtures. */
    static const struct { unsigned valid, old, modes, w67, w68, expected; } cases[]={
        {2,0,3,240,120,4}, {2,0,3,240,180,3}, {2,0,3,240,240,2},
        {2,0,1,240,180,3}, {2,0,0,240,120,2}, {2,0,0,600,120,0},
        {0,2,3,600,600,2}, {0,0,3,120,120,0}, {0,255,3,120,120,0},
        {2,0,3,0,0,4}, {2,0,3,65535,65535,4}
    };
    for (unsigned i=0;i<ARRAY_SIZE(cases);i++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,0);
        uint8_t id[512]={0}; struct ata_timing_plan p={0};
        fs_wr16(id+106,(uint16_t)cases[i].valid); id[103]=(uint8_t)cases[i].old; id[128]=(uint8_t)cases[i].modes;
        fs_wr16(id+134,(uint16_t)cases[i].w67); fs_wr16(id+136,(uint16_t)cases[i].w68);
        CHECK(ata_piix_pio_plan(&f.channel.chipset,0,id,&p)==(int)cases[i].expected);
    }
    for (unsigned refusal=0;refusal<4;refusal++) {
        struct packet_fake f; pdma_fresh(&f,false); pdma_identity(&f,7,0); vmdma_pio4(f.packet_id);
        /* No UDMA support, UDMA SET FEATURES ABRT, or mode verify refusal. */
        if (!refusal) f.packet_id[49]&=~0x100u;
        else if (refusal==1) f.set_features_abort=true;
        else if (refusal==2) f.set_features_keep_mode=true;
        CHECK(!pdma_identify(&f,ATA_CHIP_PIIX,refusal!=3));
        struct ata_device *d=&f.disk.channel.devices[1];
        CHECK(!d->dma_enabled && !d->block.quarantined && !f.disk.channel.stopped && d->pio_mode==4);
        CHECK(d->power_timing_valid && d->power_timing.count==d->pio_timing.count);
        vmdma_pio_check(d);
    }
    for (unsigned refusal=0;refusal<3;refusal++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,0); vmdma_pio4(f.identify[0]);
        if (!refusal) f.identify[0][49]&=~0x100u;
        else if (refusal==1) f.fault=DMA_MODE_ERROR;
        else f.channel.dma.ops=0;
        CHECK(ata_channel_discover(&f.channel)==1);
        struct ata_device *d=&f.channel.devices[0];
        CHECK(!d->dma_enabled && !d->block.quarantined && !f.channel.stopped && d->pio_mode==4);
        vmdma_pio_check(d);
    }
    puts("PASS fx-vmdma PIO selection: word 64/51 validity and 67/68 cycles; packet no-UDMA/ABRT/verify refusal/no DMA buffers keeps PIO4");
}
static void test_vmdma_containment(void)
{
    /* A real failure after an unlatched plan never gains a new idle proof. */
    const enum fault faults[]={BUSY,DF,EXTRA_DRQ,DMA_STUCK_MASTER};
    static uint8_t bytes[512];
    for (unsigned i=0;i<ARRAY_SIZE(faults);i++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,0); vmata_config(&f.channel,0,false);
        vmdma_pio4(f.identify[0]); chip_model.readonly[0x4a]=0xff;
        CHECK(ata_channel_discover(&f.channel)==1);
        struct ata_device *d=&f.channel.devices[0]; f.fault=faults[i];
        CHECK(command_data(d,7,1,bytes,false)<0);
        CHECK(f.channel.stopped && d->block.quarantined && !d->dma_enabled);
    }
    for (unsigned active=0;active<2;active++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,0); vmdma_pio4(f.identify[0]);
        f.channel.dma.ops=0;
        if (active) f.bm_status|=ATA_BM_ACTIVE;
        else f.bm_command=1;
        CHECK(ata_channel_discover(&f.channel)<0 && f.channel.stopped && !chip_model.writes);
    }
    puts("PASS fx-vmdma containment: unlatched timing plus BSY/DF/DRQ/stuck master still quarantines");
}
static void test_vmdma_retry_fences(void)
{
    static uint8_t bytes[512];
    const enum fault faults[]={DMA_ERROR,DMA_NO_BM_IRQ,DMA_ERROR_NO_IRQ,GOOD,GOOD};
    for (unsigned fault=0;fault<ARRAY_SIZE(faults);fault++) for (unsigned policy=0;policy<3;policy++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,0); vmata_config(&f.channel,0,false);
        vmdma_pio4(f.identify[0]); chip_model.readonly[0x4a]=0xff;
        CHECK(ata_channel_discover(&f.channel)==1);
        struct ata_device *d=&f.channel.devices[0]; f.fault=faults[fault];
        if (fault>=3) {
            f.bad_lba=7; f.bad_read=f.bad_dma_only=true; f.bad_times=1;
            f.bad_error=fault==3 ? 0x04 : 0x84; /* data-command ABRT or ICRC */
        }
        unsigned commands=f.data_cmds; uint32_t done=0;
        int e=policy==2 ? trial_read(&d->block,7,1,bytes,0xc8) :
                         ataerr_request(&d->block,false,7,1,bytes,policy==1,&done);
        trial_cancel=false;
        CHECK(policy==0 ? !e && done==1 : policy==1 ? e==-FS_EIO && !done : e==-VFS_ECANCELLED);
        CHECK(!d->dma_enabled && d->pio_mode==4 && !f.channel.stopped && !d->block.quarantined);
        CHECK(f.dma_starts==1 && f.data_cmds==commands+(policy ? 1u : 2u));
        CHECK(d->dma_retries==(policy ? 0u : 1u));
        CHECK(!ataerr_request(&d->block,false,7,1,bytes,false,&done) && done==1 && f.dma_starts==1);
    }
    puts("PASS fx-vmdma retry fences: 15 bus-master/timeout/ABRT/CRC cases, one PIO repeat, failfast/cancellation stop between commands, later PIO succeeds");
}
static void test_vmdma(void)
{
    test_vmdma_modes(); test_vmdma_failure(); test_vmdma_pio(); test_vmdma_containment();
    test_vmdma_retry_fences();
    registry_init();
}
