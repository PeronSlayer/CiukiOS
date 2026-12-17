/* AMD74xx/nForce admission, upstream calculation replay and register model.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "ata_amd_oracle.h"
static void amd_identify(uint8_t id[512])
{
    memset(id,0,512);fs_wr16(id+98,0x100);fs_wr16(id+106,6);
    fs_wr16(id+126,7);fs_wr16(id+176,127);fs_wr16(id+186,0x6000);
}
static void test_amd_admission(void)
{
    const unsigned ids[]={0x7401,0x7409,0x7411,0x7441,0x7469};
    const unsigned maxmode[]={2,4,5,5,6}, clocks[]={1,2,3,3,4};
    for(unsigned ch=0;ch<2;ch++)for(unsigned i=0;i<ARRAY_SIZE(ids);i++)for(unsigned rev=0;rev<256;rev++) {
        struct fake f;chip_fixture(&f,ATA_CHIP_AMD,ch);
        pci[0].device=(uint16_t)ids[i];pci[0].revision=(uint8_t)rev;
        ata_chipset_init(&f.channel.chipset,&pci[0],ch,&chip_ops,0);
        struct ata_chipset *s=&f.channel.chipset;
        CHECK(s->family==ATA_CHIP_AMD&&s->maximum==(int)maxmode[i]&&s->layout==clocks[i]);
        uint8_t id[512];amd_identify(id);struct ata_timing_plan plan;
        CHECK(ata_chipset_plan(s,0,id,&plan)==(int)maxmode[i]);
        CHECK(!chip_model.writes);
    }
    for(unsigned ch=0;ch<2;ch++)for(unsigned cable=0;cable<16;cable++) {
        struct fake f;chip_fixture(&f,ATA_CHIP_AMD,ch);
        chip_model.regs[0][0x42]=(uint8_t)cable;
        ata_chipset_init(&f.channel.chipset,&pci[0],ch,&chip_ops,0);
        CHECK(f.channel.chipset.cable80==!!(cable&(3u<<(2*ch))));
    }
    for(unsigned kind=0;kind<13;kind++) {
        struct fake f;chip_fixture(&f,ATA_CHIP_AMD,0);
        unsigned ch=0;
        switch(kind) {
        case 0:pci[0].device=0x7468;break; /* LPC bridge, never IDE timing */
        case 1:pci[0].device=0x209a;break; /* CS5536 is not this lane */
        case 2:pci[0].device=0x7801;break; /* SATA */
        case 3:pci[0].vendor=0xffff;break;
        case 4:pci[0].class_code=6;break;
        case 5:pci[0].subclass=6;break;
        case 6:pci[0].header_type=1;break;
        case 7:pci[0].command=0;break;
        case 8:ch=2;break;
        case 9:chip_model.regs[0][0x40]=1;break;
        case 10:pci[0].device=0xffff;break;
        case 11:pci[0].device=0x740b;break;
        case 12:pci[0].device=0x7410;break;
        }
        chip_model.reads=0;
        ata_chipset_init(&f.channel.chipset,&pci[0],ch,&chip_ops,0);
        CHECK(f.channel.chipset.maximum<0&&!chip_model.writes);
        if(kind!=9)CHECK(!chip_model.reads);
        uint8_t id[512];amd_identify(id);struct ata_timing_plan plan={0};
        CHECK(ata_chipset_plan(&f.channel.chipset,0,id,&plan)<0&&!plan.count&&!chip_model.writes);
        /* Refused controllers still discover a usable PIO disk. */
        CHECK(ata_channel_discover(&f.channel)==1&&!f.channel.devices[0].dma_enabled&&!chip_model.writes);
    }
    for(unsigned ch=0;ch<2;ch++) {
        struct fake f;chip_fixture(&f,ATA_CHIP_AMD,ch);
        pci[0].sub_vendor=0x1022;pci[0].sub_device=0x36c0;
        ata_chipset_init(&f.channel.chipset,&pci[0],ch,&chip_ops,0);
        CHECK(f.channel.chipset.maximum==5);
        pci[0].sub_vendor=0xffff;
        ata_chipset_init(&f.channel.chipset,&pci[0],ch,&chip_ops,0);CHECK(f.channel.chipset.maximum==6);
        chip_model.regs[0][0x40]=(uint8_t)(2u>>ch);
        ata_chipset_init(&f.channel.chipset,&pci[0],ch,&chip_ops,0);CHECK(f.channel.chipset.maximum==6);
        ata_chipset_init(&f.channel.chipset,&pci[0],ch^1,&chip_ops,0);CHECK(f.channel.chipset.maximum<0);
    }
    /* Each NVIDIA drive has its own BIOS ceiling, independent of either
     * cable report; no absent ACPI GTM data is fabricated. */
    static const int ceiling[]={2,2,2,2,3,4,5,6};
    for(unsigned ch=0;ch<2;ch++)for(unsigned u=0;u<2;u++)for(unsigned saved=0;saved<256;saved++) {
        struct fake f;chip_fixture(&f,ATA_CHIP_NV,ch);
        chip_model.regs[0][0x63-2*ch-u]=(uint8_t)saved;
        ata_chipset_init(&f.channel.chipset,&pci[0],ch,&chip_ops,0);
        uint8_t id[512];amd_identify(id);fs_wr16(id+186,0);
        struct ata_timing_plan plan;
        int expected=(saved&0xc0)==0xc0 ? ceiling[saved&7] : 2;
        CHECK(ata_chipset_plan(&f.channel.chipset,u,id,&plan)==expected);
        CHECK(!chip_model.writes);
    }
    /* An AMD/NV channel cannot use a stale plan after decode or enable
     * is removed. Both guards run before the first timing/FIFO write. */
    for(unsigned family=ATA_CHIP_NV;family<=ATA_CHIP_AMD;family++)for(unsigned disabled=0;disabled<2;disabled++) {
        struct fake f;chip_fixture(&f,(enum ata_family)family,0);
        uint8_t id[512];amd_identify(id);struct ata_timing_plan plan;
        CHECK(ata_chipset_plan(&f.channel.chipset,0,id,&plan)==6);
        if(disabled)chip_model.regs[0][family==ATA_CHIP_AMD ? 0x40 : 0x50]=0;
        else pci[0].command=0;
        kmutex_lock(&f.channel.mutex);
        CHECK(ata_chipset_program(&f.channel,&plan)==-FS_EOPNOTSUPP&&!chip_model.writes);
        kmutex_unlock(&f.channel.mutex);
    }
    registry_init();
    puts("AMD/NVIDIA admission: exact PCI/class/decode/channel, all AMD revisions, Serenade, cable, per-drive BIOS, stale-plan refusal: PASS");
}

static void test_amd_timing(void)
{
    unsigned cases=0;
    static const unsigned modes[]={8,9,10,11,12,32,33,34,64,65,66,67,68,69,70};
    static const unsigned extended[]={0,120,121,180,240,383,600,601,900,65535};
    for(unsigned clock=1;clock<=4;clock++)for(unsigned pio=0;pio<=4;pio++)
    for(unsigned valid=0;valid<2;valid++)for(unsigned e=0;e<ARRAY_SIZE(extended);e++)
    for(unsigned m=0;m<ARRAY_SIZE(modes);m++) {
        uint8_t id[512];amd_identify(id);fs_wr16(id+106,valid ? 6 : 4);
        fs_wr16(id+130,(uint16_t)extended[e]);fs_wr16(id+134,(uint16_t)extended[e]);fs_wr16(id+136,(uint16_t)extended[e]);
        struct ata_amd_timing t;
        CHECK(ata_amd_timing(modes[m],pio,id,clock,&t));
        unsigned expected[8];ata_amd_oracle(modes[m],pio,id,clock,expected);
        CHECK(t.setup==expected[0]&&t.act8b==expected[1]&&t.rec8b==expected[2]&&t.cyc8b==expected[3]&&
              t.active==expected[4]&&t.recover==expected[5]&&t.cycle==expected[6]&&t.udma==expected[7]);
        cases++;
    }
    /* Expected UDMA byte encodings from the upstream clock switch and
     * mode5/6 overrides, separate from the production implementation. */
    static const unsigned udma[4][7]={
        {0xc2,0xc1,0xc0,0,0,0,0}, {0xc2,0xc1,0xc0,0xc4,0xc5,0,0},
        {0xc2,0xc1,0xc0,0xc4,0xc5,0xc6,0}, {0xc2,0xc1,0xc0,0xc4,0xc5,0xc6,0xc7}
    };
    for(unsigned family=ATA_CHIP_NV;family<=ATA_CHIP_AMD;family++)
    for(unsigned clock=family==ATA_CHIP_NV ? 3 : 1;clock<=4;clock++)for(unsigned ch=0;ch<2;ch++)for(unsigned unit=0;unit<2;unit++)
    for(unsigned m=0;m<ARRAY_SIZE(modes);m++)for(unsigned peer=0;peer<2;peer++) {
        struct fake f;chip_fixture(&f,(enum ata_family)family,ch);
        pci[0].device=family==ATA_CHIP_NV ? (clock==3 ? 0x01bc : 0x0065) :
            clock==1 ? 0x7401 : clock==2 ? 0x7409 : clock==3 ? 0x7411 : 0x7469;
        ata_chipset_init(&f.channel.chipset,&pci[0],ch,&chip_ops,0);
        struct ata_chipset *s=&f.channel.chipset;
        unsigned speed=modes[m], mode=speed>=64 ? speed-64 : 0;
        if(speed>=64 && mode>(unsigned)s->maximum)continue;
        uint8_t id[512], peerid[512];amd_identify(id);amd_identify(peerid);
        fs_wr16(peerid+134,900);
        unsigned ref[8], pr[8];ata_amd_oracle(speed,4,id,clock,ref);
        if(peer) {ata_amd_oracle(8,0,peerid,clock,pr);ref[1]=amd_max(ref[1],pr[1]);ref[2]=amd_max(ref[2],pr[2]);}
        struct ata_timing_plan plan={0};
        CHECK(ata_amd_mode_plan(s,unit,speed,4,id,0,peer ? peerid : 0,false,&plan));
        CHECK(plan.count==(speed>=64 ? 4u : 3u)+(family==ATA_CHIP_AMD)&&!chip_model.writes);
        /* Arbitrary peer setup/drive/UDMA bits and the FIFO low nibble
         * must survive every transaction unchanged. */
        uint8_t before[256];memcpy(before,chip_model.regs[0],256);
        unsigned dn=ch*2+unit, shift=(3-dn)*2, base=family==ATA_CHIP_AMD ? 0x40 : 0x50;
        kmutex_lock(&f.channel.mutex);CHECK(!ata_chipset_program(&f.channel,&plan));kmutex_unlock(&f.channel.mutex);
        uint8_t *r=chip_model.regs[0];
        if(family==ATA_CHIP_AMD)CHECK(r[0x41]==(uint8_t)(before[0x41]&~(0xc0u>>(2*ch))));
        CHECK(r[base+12]==(uint8_t)((before[base+12]&~(3u<<shift))|((ref[0]-1)<<shift)));
        CHECK(r[base+15-ch]==((ref[1]-1)<<4 | (ref[2]-1)));
        CHECK(r[base+11-dn]==((ref[4]-1)<<4 | (ref[5]-1)));
        if(speed>=64)CHECK(r[base+19-dn]==udma[clock-1][mode]);
        else CHECK(r[base+19-dn]==before[base+19-dn]); /* donor writes UDMA only for UDMA */
        for(unsigned reg=0;reg<256;reg++) {
            bool written=false;for(unsigned w=0;w<plan.count;w++)if(plan.writes[w].reg==reg)written=true;
            if(!written)CHECK(r[reg]==before[reg]);
        }
    }
    /* Conservative boot plans never speed up existing peer command timing. */
    for(unsigned family=ATA_CHIP_NV;family<=ATA_CHIP_AMD;family++)for(unsigned ch=0;ch<2;ch++)
    for(unsigned u=0;u<2;u++) {
        struct fake f;chip_fixture(&f,(enum ata_family)family,ch);
        unsigned base=family==ATA_CHIP_AMD ? 0x40 : 0x50;
        chip_model.regs[0][base+12]=0xff;chip_model.regs[0][base+15-ch]=0xef;
        chip_model.regs[0][base+11-2*ch-u]=0xfe;
        uint8_t id[512];amd_identify(id);struct ata_timing_plan plan;
        CHECK(ata_chipset_plan(&f.channel.chipset,u,id,&plan)==6);
        kmutex_lock(&f.channel.mutex);CHECK(!ata_chipset_program(&f.channel,&plan));kmutex_unlock(&f.channel.mutex);
        CHECK(chip_model.regs[0][base+12]==0xff&&chip_model.regs[0][base+15-ch]==0xef&&
              chip_model.regs[0][base+11-2*ch-u]==0xfe);
        /* Every byte readback is checked and a dropped write aborts. */
        chip_fixture(&f,(enum ata_family)family,ch);chip_model.drop_write=family==ATA_CHIP_AMD ? 1 : 2;
        CHECK(ata_chipset_plan(&f.channel.chipset,u,id,&plan)==6);
        kmutex_lock(&f.channel.mutex);CHECK(ata_chipset_program(&f.channel,&plan)==-FS_EIO);kmutex_unlock(&f.channel.mutex);
    }
    struct fake f;chip_fixture(&f,ATA_CHIP_AMD,0);uint8_t id[512];amd_identify(id);
    struct ata_timing_plan plan={0}, before=plan;
    fs_wr16(id+134,65535);
    CHECK(!ata_amd_mode_plan(&f.channel.chipset,0,64,0,id,0,0,true,&plan)&&!memcmp(&before,&plan,sizeof(plan)));
    fs_wr16(id+134,0);plan.count=ATA_TIMING_WRITES;before=plan;
    CHECK(!ata_amd_mode_plan(&f.channel.chipset,0,64,0,id,0,0,true,&plan)&&!memcmp(&before,&plan,sizeof(plan)));
    plan.count=0;before=plan;
    const unsigned bad[]={0,7,13,16,31,35,63,71,255};
    for(unsigned i=0;i<ARRAY_SIZE(bad);i++)
        CHECK(!ata_amd_mode_plan(&f.channel.chipset,0,bad[i],0,id,0,0,true,&plan)&&!memcmp(&before,&plan,sizeof(plan)));
    CHECK(!chip_model.writes);
    registry_init();
    printf("AMD timing: %u exact Linux PIO/MWDMA/UDMA calculations, all clock/register/peer/FIFO layouts, bounded refusals: PASS\n",cases);
}

static void test_amd_transactions(void)
{
    const unsigned ids[]={0x7401,0x7409,0x7411,0x7441,0x7469,0x0065};
    const unsigned expected[]={2,4,5,5,5,5};
    unsigned cases=0;
    for(unsigned i=0;i<ARRAY_SIZE(ids);i++)for(unsigned ch=0;ch<2;ch++)
    for(unsigned u=0;u<2;u++)for(unsigned ext=0;ext<2;ext++) {
        struct fake f;chip_fixture(&f,i==5 ? ATA_CHIP_NV : ATA_CHIP_AMD,ch);
        pci[0].device=(uint16_t)ids[i];
        ata_chipset_init(&f.channel.chipset,&pci[0],ch,&chip_ops,0);
        if(u) {f.kind[0]=ABSENT;f.kind[1]=DISK;memcpy(f.identify[1],f.identify[0],sizeof(f.identify[0]));}
        if(ext)f.identify[u][83]|=0x2400;
        if(i==5)f.identify[u][93]=0; /* unreliable NV drive-side report */
        CHECK(ata_channel_discover(&f.channel)==1);
        struct ata_device *d=&f.channel.devices[u];
        CHECK(d->dma_enabled&&d->udma_mode==expected[i]&&d->power_timing_valid);
        uint8_t data[1024], content[1024];uint64_t lba=ext ? 0x123456789ull : 17;
        fill(content,lba,2);memset(data,0,sizeof(data));unsigned starts=f.dma_starts;
        CHECK(!d->block.read(&d->block,lba,2,data)&&!memcmp(data,content,sizeof(data)));
        CHECK(!d->block.write(&d->block,lba,2,content));
        CHECK(!d->block.flush(&d->block));
        CHECK(f.dma_starts==starts+2&&f.command==(ext ? 0xea : 0xe7));
        CHECK(!f.channel.stopped&&!f.channel.active&&!f.channel.mutex.owner);
        cases++;
    }
    for(unsigned family=ATA_CHIP_NV;family<=ATA_CHIP_AMD;family++)for(unsigned fault=0;fault<6;fault++) {
        struct fake f;chip_fixture(&f,(enum ata_family)family,0);
        if(fault==0)chip_model.peer_command=1;
        if(fault==1)chip_model.peer_status=ATA_BM_ACTIVE;
        if(fault==2)chip_model.drop_write=family==ATA_CHIP_AMD ? 1 : 2;
        if(fault==3)f.fault=DMA_MODE_ERROR;
        if(fault>=4){chip_corrupt_verify=false;chip_corrupt_mode=fault==5;command_hook=chip_command_fault;}
        uint8_t before[256];memcpy(before,chip_model.regs[0],sizeof(before));
        int e=ata_channel_discover(&f.channel);command_hook=0;
        if(fault<3) {
            struct ata_device *d=&f.channel.devices[0];uint8_t data[512];
            CHECK(e==1&&d->identified&&!f.channel.stopped&&!d->dma_enabled&&!d->power_timing_valid);
            CHECK(!memcmp(before,chip_model.regs[0],sizeof(before)));
            CHECK(!d->block.read(&d->block,0,1,data)&&!d->block.write(&d->block,0,1,data));
            CHECK(!d->block.flush(&d->block)&&!f.dma_starts);
        } else CHECK(e<0&&f.channel.stopped&&!f.channel.devices[0].dma_enabled);
        if(fault<2)CHECK(!chip_model.writes);
    }
    /* Both disks may be present; the second plan may only lengthen shared
     * timing installed for the first drive. ATAPI DMA remains refused. */
    for(unsigned family=ATA_CHIP_NV;family<=ATA_CHIP_AMD;family++) {
        struct fake f;chip_fixture(&f,(enum ata_family)family,0);f.kind[1]=DISK;
        memcpy(f.identify[1],f.identify[0],sizeof(f.identify[0]));
        f.identify[0][53]|=2;f.identify[0][67]=900;
        CHECK(ata_channel_discover(&f.channel)==2&&f.channel.devices[0].dma_enabled&&f.channel.devices[1].dma_enabled);
        unsigned base=family==ATA_CHIP_AMD ? 0x40 : 0x50;
        CHECK(chip_model.regs[0][base+15]==0xfd);
        chip_fixture(&f,(enum ata_family)family,0);
        uint8_t id[512];amd_identify(id);fs_wr16(id,0x8000);struct ata_timing_plan p;
        CHECK(ata_chipset_plan_packet(&f.channel.chipset,0,id,&p)<0&&!p.count&&!chip_model.writes);
    }
    /* Ignoring NVIDIA cable bits must not weaken any mode integrity check. */
    uint8_t id[512];amd_identify(id);fs_wr16(id+176,0x407f);fs_wr16(id+186,0);
    CHECK(ata_dma_mode(id)<0&&ata_dma_mode_cable(id,false)==6);
    fs_wr16(id+176,0x607f);CHECK(ata_dma_mode_cable(id,false)<0);
    fs_wr16(id+176,0x407f);fs_wr16(id+126,0x407);CHECK(ata_dma_mode_cable(id,false)<0);
    fs_wr16(id+126,7);fs_wr16(id+106,0);CHECK(ata_dma_mode_cable(id,false)<0);
    fs_wr16(id+106,4);fs_wr16(id+176,0x4001);CHECK(ata_dma_mode_cable(id,false)<0);
    registry_init();
    printf("AMD/NVIDIA transport: %u master/slave/channel/LBA28/48 DMA read/write/flush cases, peer-idle/FIFO/readback/SET/IDENTIFY failures: PASS\n",cases);
}

static void amd_lose_timings(struct fake *f)
{
    struct ata_chipset *s = &f->channel.chipset;
    unsigned base = s->family == ATA_CHIP_AMD ? 0x40 : 0x50;
    if (s->family == ATA_CHIP_AMD) chip_model.regs[0][0x41] |= 0xc0u >> (2 * s->channel);
    chip_model.regs[0][base + 12] &= (uint8_t)~(15u << (4 * (1 - s->channel)));
    chip_model.regs[0][base + 15 - s->channel] = 0;
    for (unsigned u = 0; u < 2; u++) {
        chip_model.regs[0][base + 11 - 2 * s->channel - u] = 0;
        chip_model.regs[0][base + 19 - 2 * s->channel - u] = 0;
        f->identify[u][88] &= 255;
        f->multiple[u] = 0;
    }
}

static void test_amd_power(void)
{
    unsigned restored = 0;
    /* Exercise the production per-device resume sequence with publication
     * already sealed, two units, both channels and all existing families. */
    for (unsigned family = ATA_CHIP_PIIX; family <= ATA_CHIP_AMD; family++)
    for (unsigned ch = 0; ch < 2; ch++) for (unsigned lost = 0; lost < 2; lost++) {
        struct fake f; chip_fixture(&f, (enum ata_family)family, ch);
        f.kind[1] = DISK;
        memcpy(f.identify[1], f.identify[0], sizeof(f.identify[0]));
        for (unsigned u = 0; u < 2; u++) {
            f.identify[u][47] = 0x108;
            f.identify[u][82] |= 8;
        }
        CHECK(ata_channel_discover(&f.channel) == 2);
        struct ata_channel *c = &f.channel;
        uint8_t expected[256]; memcpy(expected, chip_model.regs[0], sizeof(expected));
        c->modes_published = true;
        for (unsigned u = 0; u < 2; u++) {
            CHECK(c->devices[u].dma_enabled && c->devices[u].power_timing_valid);
            c->devices[u].standby_count = 12;
        }
        /* The real suspend fence, retained across timing and command replay. */
        ata_lock(c);
        c->sleeping = true; c->sleep_owner = g_current;
        for (unsigned u = 0; u < 2; u++) CHECK(!ata_power_command(&c->devices[u], 0xe0));
        ata_unlock(c);
        if (lost && family >= ATA_CHIP_NV) amd_lose_timings(&f);
        power_context_lost = !!lost;
        unsigned writes = chip_model.writes;
        ata_lock(c);
        CHECK(ata_chipset_program(c, &c->devices[0].power_timing) == -FS_EBUSY);
        CHECK(chip_model.writes == writes && c->modes_published);
        for (unsigned u = 0; u < 2; u++) {
            CHECK(!ata_power_restore_device(&c->devices[u], true));
            CHECK(c->sleeping && c->sleep_owner == g_current && c->modes_published);
            if (lost) CHECK(f.multiple[u] == 8 && c->devices[u].dma_enabled);
        }
        CHECK(!memcmp(expected, chip_model.regs[0], sizeof(expected)));
        CHECK(lost ? chip_model.writes > writes : chip_model.writes == writes);
        c->sleeping = false; c->sleep_owner = NULL;
        ata_unlock(c);
        power_context_lost = false;
        CHECK(!c->stopped && !c->active && !c->mutex.owner);
        for (unsigned u = 0; u < 2; u++) {
            uint8_t content[512], data[512]; fill(content, 17, 1);
            CHECK(!c->devices[u].block.read(&c->devices[u].block, 17, 1, data));
            CHECK(!memcmp(data, content, sizeof(data)));
            CHECK(!c->devices[u].block.write(&c->devices[u].block, 17, 1, content));
            CHECK(!c->devices[u].block.flush(&c->devices[u].block));
            restored++;
        }
    }
    /* The restore entry cannot serve as a general runtime timing bypass. */
    for (unsigned state = 0; state < 12; state++) {
        struct fake f; chip_fixture(&f, ATA_CHIP_AMD, 0);
        CHECK(ata_channel_discover(&f.channel) == 1);
        struct ata_channel *c = &f.channel;
        struct ata_device *d = &c->devices[0];
        c->modes_published = true; c->sleeping = true; c->sleep_owner = g_current;
        if (state != 2) kmutex_lock(&c->mutex);
        if (state == 0) c->sleeping = false;
        if (state == 1) c->sleep_owner = &user_actor;
        if (state == 3) c->active = d;
        if (state == 4) c->dma.armed = true;
        if (state == 5) c->dma.started = true;
        if (state == 6) c->quiescing = true;
        if (state == 7) c->stopped = true;
        if (state == 8) d->power_timing_valid = false;
        if (state == 9) d->identified = false;
        if (state == 10) chip_model.peer_command = 1;
        if (state == 11) chip_model.peer_status = ATA_BM_ACTIVE;
        unsigned writes = chip_model.writes, commands = f.commands;
        CHECK(ata_chipset_restore(d) < 0 && chip_model.writes == writes && f.commands == commands);
        if (state != 2) kmutex_unlock(&c->mutex);
    }
    for (unsigned family = ATA_CHIP_NV; family <= ATA_CHIP_AMD; family++)
    for (unsigned fault = 0; fault < 5; fault++) {
        struct fake f; chip_fixture(&f, (enum ata_family)family, 0); f.kind[1] = DISK;
        memcpy(f.identify[1], f.identify[0], sizeof(f.identify[0]));
        CHECK(ata_channel_discover(&f.channel) == 2);
        struct ata_channel *c = &f.channel;
        c->modes_published = true; c->sleeping = true; c->sleep_owner = g_current;
        amd_lose_timings(&f); power_context_lost = true;
        unsigned writes = chip_model.writes;
        if (fault == 0) chip_model.drop_write = writes + 1;
        if (fault == 1) f.fault = DMA_MODE_ERROR;
        if (fault == 2) chip_model.peer_command = 1;
        if (fault == 3) chip_model.peer_status = ATA_BM_ACTIVE;
        if (fault == 4) chip_model.regs[0][family == ATA_CHIP_AMD ? 0x40 : 0x50] = 0;
        ata_lock(c);
        CHECK(ata_power_restore_device(&c->devices[0], false) < 0);
        CHECK(c->stopped && c->devices[0].block.quarantined && c->devices[1].block.quarantined);
        CHECK(!c->devices[0].dma_enabled && !c->devices[1].dma_enabled);
        unsigned commands = f.commands;
        CHECK(ata_power_restore_device(&c->devices[1], true) == -FS_EQUARANTINED && f.commands == commands);
        if (fault >= 2) CHECK(chip_model.writes == writes);
        c->sleeping = false; c->sleep_owner = NULL;
        ata_unlock(c); power_context_lost = false;
        CHECK(!c->mutex.owner && c->modes_published);
    }
    CHECK(!held && !owned_queues && !actor.preempt_holds);
    registry_init();
    printf("ATA resume: %u unit/context-loss/channel/family restores with DMA I/O; sleep/owner/idle guards; AMD/NVIDIA restore failures quarantine both units: PASS\n", restored);
}
