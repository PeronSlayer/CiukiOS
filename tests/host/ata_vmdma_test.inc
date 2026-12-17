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
/* Observe the bus rather than the EH implementation: timing at SRST and
 * IDENTIFY, device mode loss, final SET FEATURES and every data taskfile. */
static struct {
    bool timing, mode_set[2];
    unsigned device_pio[2], resets, safe_ids, pio_sets, dma_sets, count;
    struct { uint64_t lba; unsigned sectors; uint8_t command; } data[8];
} vmdma_trace;
static uint8_t vmdma_set_status;
static void vmdma_host_mode(struct ata_channel *c, unsigned unit, unsigned mode)
{
    unsigned ch=c->chipset.channel, port=0x40+2*ch;
    unsigned control=(chip_model.regs[0][port]>>(4*unit))&15;
    CHECK((control&3)==(mode==4 ? 3u : 0u));
    if (unit) CHECK(((chip_model.regs[0][0x44]>>(4*ch))&15)==(mode==4 ? 11u : 0u));
    else CHECK((chip_model.regs[0][port+1]&0x33)==(mode==4 ? 0x23u : 0u));
}
static void vmdma_trace_reset(struct ata_channel *c)
{
    vmdma_trace.resets++;
    for (unsigned u=0;u<ATA_DEVICES;u++) {
        if (!eh_enabled(&c->devices[u]) || !c->devices[u].pio_timing.count) continue;
        if (vmdma_trace.timing) {
            vmdma_host_mode(c,u,0);
            CHECK(!(chip_model.regs[0][0x48]&(1u<<(2*c->chipset.channel+u))));
        }
        /* SRST loses the device's fast PIO/UDMA setting. */
        vmdma_trace.device_pio[u]=0; vmdma_trace.mode_set[u]=false;
    }
}
static void vmdma_trace_command(struct fake *f, unsigned unit, uint8_t command, uint8_t count)
{
    struct ata_channel *c=&f->channel;
    if (command==0xef) {
        CHECK(f->control&ATA_NIEN);
        if ((count&0xf8)==0x08) {
            vmdma_trace.pio_sets++; vmdma_trace.device_pio[unit]=count&7;
        } else { vmdma_trace.dma_sets++; vmdma_trace.device_pio[unit]=4; }
        vmdma_trace.mode_set[unit]=true;
        if (vmdma_trace.timing) vmdma_host_mode(c,unit,4);
    }
    if ((command==0xec || command==0xa1) && vmdma_trace.timing && c->devices[unit].pio_timing.count) {
        vmdma_host_mode(c,unit,vmdma_trace.mode_set[unit] ? 4 : 0);
        if (!vmdma_trace.mode_set[unit]) vmdma_trace.safe_ids++;
    }
    bool dma=command==0xc8 || command==0xca || command==0x25 || command==0x35;
    bool ext=command==0x24 || command==0x34 || command==0x29 || command==0x39 || command==0x25 || command==0x35;
    bool data=dma || command==0x20 || command==0x30 || command==0xc4 || command==0xc5 ||
              command==0x24 || command==0x34 || command==0x29 || command==0x39;
    if (!data) return;
    if (vmdma_trace.timing) {
        vmdma_host_mode(c,unit,4);
        CHECK(vmdma_trace.device_pio[unit]==4 && vmdma_trace.mode_set[unit]);
    }
    unsigned i=vmdma_trace.count++;
    CHECK(i<ARRAY_SIZE(vmdma_trace.data));
    if (i>=ARRAY_SIZE(vmdma_trace.data)) return;
    uint64_t lba=f->registers[3][0]|(uint64_t)f->registers[4][0]<<8|(uint64_t)f->registers[5][0]<<16;
    if (ext) lba|=(uint64_t)f->registers[3][1]<<24|(uint64_t)f->registers[4][1]<<32|(uint64_t)f->registers[5][1]<<40;
    else lba|=(uint64_t)(f->head&15)<<24;
    unsigned n=count+(ext ? (unsigned)f->registers[2][1]<<8 : 0);
    vmdma_trace.data[i].lba=lba; vmdma_trace.data[i].sectors=n ? n : 256;
    vmdma_trace.data[i].command=command;
}
static void vmdma_trace_out8(void *ctx, uint16_t port, uint8_t value)
{
    struct fake *f=ctx;
    if (port==f->channel.control && (value&ATA_SRST)) vmdma_trace_reset(&f->channel);
    if (port==f->channel.base+7) vmdma_trace_command(f,f->selected,value,f->registers[2][0]);
    fake_out8(ctx,port,value);
    if (port==f->channel.base+7 && value==0xef && vmdma_set_status) f->status=vmdma_set_status;
}
static const struct ata_port_ops vmdma_trace_ops={fake_in8,vmdma_trace_out8,fake_in16,fake_out16,
    fake_now,fake_deadline,fake_delay,fake_insw,fake_outsw};
static void vmdma_packet_trace_out8(void *ctx, uint16_t port, uint8_t value)
{
    struct packet_fake *p=ctx; struct ata_channel *c=&p->disk.channel;
    if (port==c->control && (value&ATA_SRST)) {
        vmdma_trace_reset(c); p->set_mode=0; p->packet_id[88]&=255;
    }
    if (port==c->base+7) {
        unsigned unit=p->packet_selected ? p->packet_unit : p->disk.selected;
        vmdma_trace_command(&p->disk,unit,value,p->packet_selected ? p->sector_count : p->disk.registers[2][0]);
        if (p->packet_selected && value==0xa0 && vmdma_trace.timing) {
            vmdma_host_mode(c,unit,4);
            CHECK(vmdma_trace.mode_set[unit] && p->set_mode==(c->devices[unit].dma_enabled ? 2 : 4));
        }
    }
    packet_out8(ctx,port,value);
    if (port==c->base+7 && value==0xef && vmdma_set_status) p->status=vmdma_set_status;
}
static const struct ata_port_ops vmdma_packet_trace_ops={vmata_packet_in8,vmdma_packet_trace_out8,packet_in16,packet_out16,
    packet_now,packet_deadline,packet_delay,packet_insw,packet_outsw};
static void test_vmdma_eh_modes(void)
{
    unsigned cases=0, before=failures;
    for (unsigned ch=0;ch<2;ch++) for (unsigned unit=0;unit<2;unit++)
    for (unsigned dma=0;dma<2;dma++) for (unsigned drop=0;drop<2;drop++)
    for (unsigned reset=0;reset<2;reset++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,ch); vmata_config(&f.channel,ch,false);
        vmdma_pio4(f.identify[0]);
        if (!dma) f.identify[0][49]&=~0x100u;
        if (unit) { f.kind[0]=ABSENT; f.kind[1]=DISK; memcpy(f.identify[1],f.identify[0],sizeof(f.identify[0])); }
        if (drop) chip_model.readonly[0x4a+ch]=0xff;
        f.set_features_no_irq=true; f.set_features_delay_ms=3;
        CHECK(ata_channel_discover(&f.channel)==1);
        struct ata_device *d=&f.channel.devices[unit]; struct ata_channel *c=&f.channel;
        struct ata_timing_plan saved=d->power_timing, saved_pio=d->pio_timing;
        c->ops=&vmdma_trace_ops; c->modes_published=true;
        memset(&vmdma_trace,0,sizeof(vmdma_trace)); vmdma_trace.timing=true;
        f.reset_loses_udma=true;
        if (reset && !(drop && dma)) {
            /* A real published timeout enters EH, not just its helper. */
            f.hang_times=1;
            vmdma_trace.device_pio[unit]=4; vmdma_trace.mode_set[unit]=true;
            uint8_t buf[2*512]; uint32_t done=0;
            CHECK(!ataerr_request(&d->block,false,7,2,buf,false,&done) && done==2);
            CHECK(ataerr_sectors(buf,7,2));
        } else {
            bool ignored=false;
            kmutex_lock(&c->mutex); c->eh_mode=true;
            /* A reset requested for an unlatched DMA unit (for example by
             * its PIO peer) also needs restoration. An actual stuck DMA
             * still uses the containment checked above, never this entry. */
            CHECK(!eh_recover(c,d,reset ? ATA_EH_ACT_RESET : ATA_EH_ACT_REVALIDATE,false,false,&ignored));
            c->eh_mode=false; kmutex_unlock(&c->mutex);
        }
        CHECK(vmdma_trace.resets==reset && vmdma_trace.safe_ids>=1);
        CHECK(vmdma_trace.pio_sets==!dma && vmdma_trace.dma_sets==dma);
        CHECK(d->dma_enabled==!!dma && !d->block.quarantined && !c->stopped && d->pio_mode==4);
        CHECK(d->power_timing_valid && !memcmp(&d->power_timing,&saved,sizeof(saved)));
        CHECK(!memcmp(&d->pio_timing,&saved_pio,sizeof(saved_pio)));
        vmdma_pio_check(d);
        uint8_t buf[512]; CHECK(!d->block.read(&d->block,19,1,buf) && ataerr_sectors(buf,19,1));
        cases++;
    }
    /* A reset also restores an unfailed packet peer. Both units have fast
     * PIO, and all SET FEATURES (boot/EH) deliberately omit INTRQ. */
    for (unsigned dma=0;dma<2;dma++) for (unsigned drop=0;drop<2;drop++) {
        struct packet_fake p; pdma_fresh(&p,false); pdma_identity(&p,7,0); vmdma_pio4(p.packet_id);
        vmdma_pio4(p.disk.identify[0]); p.disk.identify[0][49]&=~0x100u;
        if (!dma) p.packet_id[49]&=~0x100u;
        struct ata_channel *c=&p.disk.channel; vmata_config(c,0,false);
        c->ops=&vmata_packet_ops; c->dma.ops=&vmata_packet_bm_ops;
        p.disk.set_features_no_irq=true; p.disk.set_features_delay_ms=3;
        if (drop) chip_model.readonly[0x4a]=0xff;
        struct ata_device *cd=&c->devices[1], *disk=&c->devices[0];
        cd->identified=cd->dma_enabled=false;
        kmutex_lock(&c->mutex);
        device_control(c,(uint8_t)(c->control_shadow&~ATA_NIEN));
        CHECK(!identify(disk)); CHECK(!identify_packet(cd)); kmutex_unlock(&c->mutex);
        c->ops=&vmdma_packet_trace_ops; c->modes_published=true;
        memset(&vmdma_trace,0,sizeof(vmdma_trace)); vmdma_trace.timing=true;
        vmdma_trace.device_pio[0]=vmdma_trace.device_pio[1]=4;
        vmdma_trace.mode_set[0]=vmdma_trace.mode_set[1]=true;
        p.disk.hang_times=1;
        uint8_t buf[512]; uint32_t done=0;
        CHECK(!ataerr_request(&disk->block,false,7,1,buf,false,&done) && done==1 && ataerr_sectors(buf,7,1));
        CHECK(vmdma_trace.resets==1 && vmdma_trace.safe_ids==2);
        CHECK(vmdma_trace.pio_sets==(dma ? 1u : 2u) && vmdma_trace.dma_sets==dma);
        CHECK(cd->dma_enabled==!!dma && !c->stopped && !cd->block.quarantined);
        vmdma_pio_check(cd); vmdma_pio_check(disk);
        cases++;
    }
    printf("%s fx-vmdma round 2 EH: %u latching/unlatched, disk/packet peer, PIO4/UDMA, reset/revalidation cases; safe PIO0 before SRST/IDENTIFY, mode loss restored, IRQ-less SET FEATURES\n",ataerr_verdict(before),cases);
}
static void test_vmdma_poll_fences(void)
{
    const uint8_t statuses[]={0xff,ATA_BSY,ATA_DRQ,ATA_ERR,ATA_DF};
    unsigned before=failures;
    for (unsigned packet=0;packet<2;packet++) for (unsigned i=0;i<ARRAY_SIZE(statuses);i++) {
        memset(&vmdma_trace,0,sizeof(vmdma_trace));
        if (!packet) {
            struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,0); vmata_config(&f.channel,0,false);
            vmdma_pio4(f.identify[0]); f.identify[0][49]&=~0x100u;
            f.channel.ops=&vmdma_trace_ops; f.set_features_no_irq=true;
            vmdma_set_status=statuses[i];
            CHECK(ata_channel_discover(&f.channel)<0 && f.channel.stopped && f.channel.devices[0].block.quarantined);
        } else {
            struct packet_fake p; pdma_fresh(&p,false); pdma_identity(&p,7,0); vmdma_pio4(p.packet_id);
            p.packet_id[49]&=~0x100u; p.disk.set_features_no_irq=true;
            struct ata_channel *c=&p.disk.channel; vmata_config(c,0,false);
            c->ops=&vmdma_packet_trace_ops; c->dma.ops=&vmata_packet_bm_ops;
            struct ata_device *d=&c->devices[1]; d->identified=d->dma_enabled=false;
            vmdma_set_status=statuses[i];
            kmutex_lock(&c->mutex); int e=identify_packet(d); kmutex_unlock(&c->mutex);
            CHECK(e<0 && c->stopped && d->block.quarantined);
        }
        CHECK(vmdma_trace.pio_sets==1 && !vmdma_trace.count);
        vmdma_set_status=0;
    }
    for (unsigned fence=0;fence<10;fence++) {
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,0); vmata_config(&f.channel,0,false);
        vmdma_pio4(f.identify[0]); CHECK(ata_channel_discover(&f.channel)==1);
        struct ata_channel *c=&f.channel; struct ata_device *d=&c->devices[0];
        unsigned writes=chip_model.writes;
        c->eh_mode=true; c->modes_published=true; kmutex_lock(&c->mutex);
        switch (fence) {
        case 0: c->eh_mode=false; break;
        case 1: c->stopped=true; break;
        case 2: c->quiescing=true; break;
        case 3: c->sleeping=true; break;
        case 4: c->active=d; break;
        case 5: c->dma.armed=true; break;
        case 6: c->dma.started=true; break;
        case 7: f.bm_command|=1; break;
        case 8: f.bm_status|=ATA_BM_ACTIVE; break;
        case 9: f.kind[0]=ABSENT; f.absent_ff=true; break;
        }
        CHECK(ata_chipset_reset_pio(d)<0 && chip_model.writes==writes);
        kmutex_unlock(&c->mutex);
    }
    printf("%s fx-vmdma round 2 polling/fences: 10 IRQ-less PIO SET FEATURES FF/BSY/DRQ/ERR/DF failures contained; 10 reset-timing ownership/engine/absence fences refuse without writes\n",ataerr_verdict(before));
}
static void vmdma_replay_order(uint64_t base, bool second, bool write, bool failfast)
{
    const unsigned chunk=BLKDEV_READ_SECTORS;
    unsigned first=second ? 1 : 0;
    CHECK(vmdma_trace.data[0].lba==base && vmdma_trace.data[0].sectors==chunk);
    CHECK(vmdma_trace.data[0].command==(write ? 0xca : 0xc8));
    if (second) {
        CHECK(vmdma_trace.data[1].lba==base+chunk && vmdma_trace.data[1].sectors==44);
        CHECK(vmdma_trace.data[1].command==(write ? 0xca : 0xc8));
    }
    CHECK(vmdma_trace.count==(failfast ? first+1 : 3));
    if (failfast) return;
    CHECK(vmdma_trace.data[first+1].lba==base+(second ? chunk : 0));
    CHECK(vmdma_trace.data[first+1].sectors==(second ? 44u : chunk));
    CHECK(vmdma_trace.data[first+1].command==(write ? 0x30 : 0x20));
    if (!second) CHECK(vmdma_trace.data[2].lba==base+chunk && vmdma_trace.data[2].sectors==44 &&
                       vmdma_trace.data[2].command==(write ? 0x30 : 0x20));
}
static void test_vmdma_replay_data(void)
{
    const unsigned chunk=BLKDEV_READ_SECTORS, sectors=chunk+44, bytes=sectors*512, guard=32, base=7;
    uint8_t *storage=malloc(bytes+2*guard), *media=malloc((base+sectors+1)*512);
    CHECK(storage && media);
    if (!storage || !media) { free(storage); free(media); return; }
    uint8_t *buf=storage+guard;
    unsigned cases=0, before=failures;
    for (unsigned write=0;write<2;write++) for (unsigned bounce=0;bounce<2;bounce++)
    for (unsigned second=0;second<2;second++) for (unsigned failfast=0;failfast<2;failfast++) {
        if (write && failfast) continue; /* the block-layer failfast flag is for reads */
        struct fake f; chip_fixture(&f,ATA_CHIP_PIIX,0); vmata_config(&f.channel,0,false);
        vmdma_pio4(f.identify[0]); chip_model.readonly[0x4a]=0xff;
        CHECK(ata_channel_discover(&f.channel)==1);
        struct ata_device *d=&f.channel.devices[0];
        f.channel.ops=&vmdma_trace_ops; f.noncontiguous=bounce;
        memset(&vmdma_trace,0,sizeof(vmdma_trace));
        memset(storage,0xa5,bytes+2*guard); memset(media,0x6d,(base+sectors+1)*512);
        memset(dma_bounce,0xd6,sizeof(dma_bounce));
        if (write) {
            /* A payload unrelated to sector_word detects source offsets,
             * stale bounce reuse and writes to the wrong command's LBA. */
            for (unsigned i=0;i<bytes;i++) buf[i]=(uint8_t)(i*29+(i>>9)*7+(i>>16)*83);
            f.media_bytes=media; f.media_sectors=base+sectors+1;
        }
        unsigned prefix=(second ? chunk : 0)+13;
        f.bad_lba=base+prefix; f.bad_read=!write; f.bad_write=write;
        f.bad_dma_only=true; f.bad_times=1; f.bad_error=0x04;
        uint32_t done=0;
        int e=ataerr_request(&d->block,write,base,sectors,buf,failfast,&done);
        CHECK(e==(failfast ? -FS_EIO : 0) && done==(failfast ? (second ? chunk : 0u) : sectors));
        CHECK(f.bad_hits==1 && f.dma_starts==(second ? 2u : 1u) && f.channel.dma.bounced==!!bounce);
        CHECK(d->dma_retries==!failfast && !d->dma_enabled && d->pio_mode==4 && !f.channel.stopped && !d->block.quarantined);
        vmdma_replay_order(base,second,write,failfast);
        for (unsigned i=0;i<guard;i++) CHECK(storage[i]==0xa5 && buf[bytes+i]==0xa5);
        if (write) {
            CHECK(!memcmp(media+base*512,buf,bytes));
            for (unsigned i=0;i<base*512;i++) CHECK(media[i]==0x6d);
            for (unsigned i=(base+sectors)*512;i<(base+sectors+1)*512;i++) CHECK(media[i]==0x6d);
            for (unsigned i=0;i<bytes;i++) CHECK(buf[i]==(uint8_t)(i*29+(i>>9)*7+(i>>16)*83));
        } else {
            unsigned visible=failfast ? prefix : sectors;
            /* A bounced failed command is not copied out on fallback;
             * direct DMA may already have modified its prefix. */
            if (failfast && bounce) visible=second ? chunk : 0;
            CHECK(ataerr_sectors(buf,base,visible));
            for (unsigned i=visible*512;i<bytes;i++) CHECK(buf[i]==0xa5);
        }
        cases++;
    }
    free(media); free(storage);
    printf("%s fx-vmdma round 2 replay: %u partial direct/bounced reads/writes, sentinel payloads, first/second command failures, LBA order and exact completion accounting\n",ataerr_verdict(before),cases);
}
static void test_vmdma(void)
{
    test_vmdma_modes(); test_vmdma_failure(); test_vmdma_pio(); test_vmdma_containment();
    test_vmdma_retry_fences();
    test_vmdma_eh_modes(); test_vmdma_poll_fences(); test_vmdma_replay_data();
    registry_init();
}
