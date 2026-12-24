/* Included in the real ATA/sync/registry host harness. Packet mock shares
 * one task file with its real production ATA peer, never a second owner. */
struct packet_fake {
    struct fake disk;
    void (*eject_check)(void);
    void (*tur_check)(void); /* fx-syswait: runs at every TEST UNIT READY */
    uint8_t status, reason, command, bytes[65536], cdb[16], sense_key, asc, ascq;
    unsigned phase_bytes, remaining, pos, packet_words, packet_length, packets, polls;
    unsigned phases[40], phase_index, phase_count;
    unsigned packet_unit, attentions;
    bool sense_in_error; /* fx-ataerr: Error bits 7:4 carry the sense key (ATAPI CHECK CONDITION) */
    bool no_medium, zero_status, bad_iso, needs_start;
    bool eject_refused; /* fx-ejectui: START STOP UNIT LoEj answers MEDIUM REMOVAL PREVENTED */
    FILE *image;
    uint32_t image_blocks;
    /* fx-cdread: a generated medium of this many blocks (no image file);
     * every byte of a READ(10) block names its LBA (packet_lba_byte). */
    uint32_t synthetic_blocks;
    const uint8_t (*iso_headers)[2048];
    unsigned directory_reads, data_reads, data_blocks;
    bool timeout, bad_direction, zero_count, over_count, check, packet_selected, responses;
    /* f5-12B2 CD audio: TOC (default one data track at 0), page 2Ah bytes,
     * sub-channel position, and a CHECK CONDITION injected on READ CD. */
    unsigned toc_count; uint8_t toc_control[8]; uint32_t toc_start[8], toc_leadout;
    uint8_t caps[20]; bool caps_fail, read_cd_fail, play_fail, capacity_fail;
    unsigned stop_packets;
    uint8_t audio_status, sub_track, sub_index; uint32_t sub_abs, sub_rel;
    unsigned read_cd_packets, play_packets, pause_packets, subchannel_packets, caps_packets, toc_packets;
    uint32_t read_cd_lba, read_cd_sectors; uint8_t play_start[3], play_end[3], pause_resume;
    /* fx-hlis5: the host's byte count limit (LBA mid/high), string bursts. */
    unsigned host_limit, bursts, burst_words;
    /* Round 2: deterministic phase boundaries and mid-command failures. */
    unsigned read_phase_bytes, fail_after_phase, failed_at, phase_errors;
    /* fx-safedisc round 2: a non-conforming drive appends one more DRQ phase
     * of this many bytes to its next answer (one shot). */
    unsigned extra_phase;
    void (*phase_complete)(struct packet_fake *);
    /* fx-hlautorun: a drive that idled and stopped its spindle holds BSY
     * for spinup_ms after the next medium-access packet (one shot). */
    unsigned spinup_ms; uint64_t busy_until;
    /* ... or answers the next becoming_ready medium-access packets with
     * CHECK CONDITION, NOT READY 04/01 (becoming ready) instead. */
    unsigned becoming_ready, becoming_answers;
    /* fx-dosvideo: SFF-8038i bus master for packet DMA (atapi_dma_test.inc),
     * IDENTIFY PACKET words, SET FEATURES and a media gap between DRQ
     * phases (the drive holds BSY phase_busy_ms after each PIO phase). */
    uint8_t features, sector_count, bm_command, bm_status, set_mode, set_xfer;
    uint32_t bm_table, dma_bytes, dma_direct_phys, count_register;
    uint8_t *dma_direct_buffer;
    bool dma_cmd, dma_ready, dma_live, dma_defer, dma_direct, dma_bm_error, dma_stuck_master;
    bool use_packet_id, set_features_abort, set_features_keep_mode;
    uint16_t packet_id[256];
    unsigned dma_starts, dma_transfers, data_words, set_features, phase_busy_ms, cdb_complete_at_start;
    /* fx-ataerr round 2: the next hang_packets packets (not REQUEST SENSE)
     * keep BSY with no INTRQ until a reset of the channel; REQUEST SENSE
     * reports sense_info in its information field (VALID) when set. */
    unsigned hang_packets, hang_resets; bool hanging, sense_info_valid; uint32_t sense_info;
    /* ... and a DMA READ(10) that moves dma_check_after bytes, then ends in
     * CHECK CONDITION (one INTRQ, master idle, ERR in Status). */
    uint32_t dma_check_after;
    /* fx-safedisc: the MEDIA_CD_SCSI model. A data disc of synthetic_blocks
     * whose [weak_first, weak_first + weak_count) sectors are unreadable as
     * mastered (CHECK CONDITION MEDIUM ERROR 11/05 L-EC uncorrectable, the
     * failing LBA in the VALID information field); READ CD of Mode 1 data
     * (user data or the whole 2,352-byte sector), SET CD SPEED. Synthetic
     * bytes only. */
    bool scsi_model; uint32_t weak_first, weak_count, speed_kbs; unsigned weak_answers;
    /* fx-safedisc round 3: a drive that ends its audio play when a command
     * moves the head (MMC-3 5.11 leaves this to the drive): any command but
     * TEST UNIT READY, REQUEST SENSE, INQUIRY, READ CAPACITY, READ
     * SUB-CHANNEL and PAUSE/RESUME turns 11h/12h into 15h (no current audio
     * status). */
    bool head_ends_play;
    /* fx-safedisc round 4: an administrator's commands. out_command: the
     * current command moves data-out (WRITE(10), MODE SELECT(10)), received
     * into bytes[] (out_received counts it); locked is the PREVENT ALLOW
     * state; a vendor command D8h answers 100 bytes after vendor_busy_ms of
     * BSY. */
    bool out_command; unsigned out_received, locked, vendor_busy_ms, vendor_packets;
};
static void packet_be32_put(uint8_t *p, uint32_t v) { p[0]=(uint8_t)(v>>24); p[1]=(uint8_t)(v>>16); p[2]=(uint8_t)(v>>8); p[3]=(uint8_t)v; }
static uint8_t packet_data_byte(unsigned offset) { return (uint8_t)(offset*13+offset/2048); }
/* fx-cdread: bytes 0-3 of a block are its LBA (big-endian), the rest mix it. */
static uint8_t packet_lba_byte(uint32_t lba, unsigned offset)
{
    if (offset<4) return (uint8_t)(lba>>(24-8*offset));
    return (uint8_t)(lba*0x9du+(lba>>8)*0x3bu+(lba>>16)*0x17u+offset*13u+(offset>>8));
}
/* Deterministic CD-DA sample pattern: sector and offset recoverable. */
static uint8_t packet_cdda_byte(uint32_t lba, uint32_t offset) { return (uint8_t)(lba*31+offset*7+(offset>>8)); }
static struct packet_fake *packet_running;
static uint8_t packet_in8(void *ctx, uint16_t port)
{
    struct packet_fake *f=ctx;
    if (f->disk.channel.dma.base && port==f->disk.channel.dma.base) return f->bm_command;
    if (f->disk.channel.dma.base && port==f->disk.channel.dma.base+2) return f->bm_status;
    if (!f->packet_selected) return fake_in8(&f->disk,port);
    unsigned r=port-f->disk.channel.base;
    if (port==f->disk.channel.control || r==7) {
        f->polls++;
        if (r==7) f->disk.pending=false; /* Status read acknowledges INTRQ */
        if (f->hanging) { if (f->disk.resets==f->hang_resets) return 0x80; f->hanging=false; }
        if (f->busy_until && g_ticks<f->busy_until) return 0x80;
        return f->timeout && f->command ? 0x80 : f->status;
    }
    if (r==2) return f->reason;
    if (r==4) return (uint8_t)(f->zero_count ? 0 : f->over_count ? 4000 : f->phase_bytes);
    if (r==5) return (uint8_t)((f->over_count ? 4000 : f->phase_bytes)>>8);
    if (r==1 && f->command==0xef && f->set_features_abort) return 0x04;
    if (r==1 && f->sense_in_error && (f->status & 1)) return (uint8_t)(f->sense_key << 4);
    return r==1 ? 0x20 : 0;
}
static void packet_out8(void *ctx, uint16_t port, uint8_t value)
{
    struct packet_fake *f=ctx; CHECK(flags&0x200 || port==f->disk.channel.base+7);
    unsigned r=port-f->disk.channel.base;
    if (r==6) {
        f->packet_selected=(unsigned)!!(value&16)==f->packet_unit;
        if (!f->packet_selected) { fake_out8(&f->disk,port,value); return; }
        f->status=f->zero_status ? 0 : 0x40; f->reason=3; f->command=0; return;
    }
    if (!f->packet_selected || port==f->disk.channel.control) { fake_out8(&f->disk,port,value); return; }
    if (r==1) f->features=value;
    if (r==2) f->sector_count=value;
    if (r==4) f->host_limit=(f->host_limit&0xff00u)|value;
    if (r==5) f->host_limit=(f->host_limit&0xffu)|(unsigned)value<<8;
    if (r==7 && value==0xef) {
        /* SET FEATURES 03h: transfer mode in Sector Count (ATA-6 8.46). */
        f->command=value; f->set_features++; f->reason=3;
        f->set_xfer=f->sector_count;
        if (f->set_features_abort && (f->sector_count&0xf8)!=0x08) f->status=0x41;
        else {
            bool pio=(f->sector_count&0xf8)==0x08, mw=(f->sector_count&0xf8)==0x20;
            CHECK(f->features==3 && ((f->sector_count&0xf8)==0x40 || (mw && (f->sector_count&7)<=2) ||
                                     (pio && (f->sector_count&7)<=4)));
            f->set_mode=f->sector_count&7; f->status=0x40;
            if (!f->set_features_keep_mode) {
                f->packet_id[88]=(uint16_t)((f->packet_id[88]&0xff)|(pio || mw ? 0 : 1u<<(8+f->set_mode)));
                f->packet_id[63]=(uint16_t)((f->packet_id[63]&0xf8ff)|(mw ? 1u<<(8+f->set_mode) : 0));
            }
        }
        f->busy_until = g_ticks + f->disk.set_features_delay_ms;
        if (!f->disk.set_features_no_irq) interrupt(&f->disk);
        return;
    }
    if (r==7) {
        f->command=value; f->pos=0; f->packet_words=0; f->out_command=false;
        f->status=0x48; f->reason=1;
        f->count_register=f->host_limit;
    }
}
static void packet_next(struct packet_fake *f)
{
    if (f->cdb[0]==0x28 && f->phase_index) {
        if (f->phase_complete) {
            void (*callback)(struct packet_fake *)=f->phase_complete;
            f->phase_complete=0; callback(f);
        }
        if (f->fail_after_phase==f->phase_index) {
            f->fail_after_phase=0; f->failed_at=f->pos; f->phase_errors++;
            f->status=0x41; f->reason=3; return;
        }
    }
    if (f->phase_index==f->phase_count) { f->status=f->zero_status ? 0 : 0x40; f->reason=3; return; }
    if (f->phase_busy_ms && f->phase_index) f->busy_until=g_ticks+f->phase_busy_ms;
    f->phase_bytes=f->phases[f->phase_index++]; f->remaining=f->phase_bytes;
    f->status=0x48; f->reason=f->out_command!=f->bad_direction ? 0 : 2;
}
static void packet_cdb(struct packet_fake *f);
static void packet_dma_after_cdb(struct packet_fake *f);
static uint16_t packet_in16(void *ctx, uint16_t port)
{
    struct packet_fake *f=ctx;
    if (!f->packet_selected) return fake_in16(&f->disk,port);
    CHECK(flags&0x200);
    if (f->command==0xa1) {
        uint16_t v=f->use_packet_id ? f->packet_id[f->pos] : f->pos==0 ? (uint16_t)(0x8500|(f->packet_length==16)) : 0;
        /* A named packet device, as the ATA fixture's valid model words.
         * Blank/malformed model decoding is exercised separately. */
        if(!f->use_packet_id && f->pos>=27 && f->pos<47)v=f->disk.identify[f->packet_unit][f->pos];
        if (++f->pos==256) { f->status=0x40; f->reason=3; }
        return v;
    }
    CHECK(f->remaining); f->data_words++;
    unsigned i=f->pos; f->pos+=2;
    uint16_t v=f->bytes[i]|(uint16_t)f->bytes[i+1]<<8;
    if (f->remaining<=2) { f->remaining=0; packet_next(f); } else f->remaining-=2;
    return v;
}
static void packet_out16(void *ctx, uint16_t port, uint16_t value)
{
    struct packet_fake *f=ctx;
    if (!f->packet_selected) { fake_out16(&f->disk,port,value); return; }
    CHECK(flags&0x200);
    if (f->out_command && f->packet_words==f->packet_length/2) {   /* round 4: a data-out phase */
        CHECK(f->remaining && f->reason==0);
        fs_wr16(f->bytes+f->pos,value); f->pos+=2; f->out_received+=2;
        if (f->remaining<=2) { f->remaining=0; packet_next(f); } else f->remaining-=2;
        return;
    }
    CHECK(f->packet_words<f->packet_length/2);
    fs_wr16(f->cdb+f->packet_words*2,value);
    if (++f->packet_words!=f->packet_length/2) return;
    f->dma_cmd=f->features&1;
    packet_cdb(f);
    if (f->dma_cmd) packet_dma_after_cdb(f);
}
static void packet_cdb(struct packet_fake *f)
{
    f->packets++; f->phase_index=0; f->pos=0;
    if (f->hang_packets && f->cdb[0]!=3) {
        f->hang_packets--; f->hanging=true; f->hang_resets=f->disk.resets; f->status=0x80; return;
    }
    /* Media access per MMC (independent of the driver's deadline table). */
    if (f->spinup_ms && (f->cdb[0]==0x28 || f->cdb[0]==0xa8 || f->cdb[0]==0xbe || f->cdb[0]==0x43 || f->cdb[0]==0x25 ||
                         f->cdb[0]==0x42 || f->cdb[0]==0x47 || f->cdb[0]==0x4b)) {
        f->busy_until=g_ticks+f->spinup_ms; f->spinup_ms=0;
    }
    if (f->becoming_ready && (f->cdb[0]==0x28 || f->cdb[0]==0xbe || f->cdb[0]==0x43 || f->cdb[0]==0x25 ||
                              f->cdb[0]==0x42 || f->cdb[0]==0x47 || f->cdb[0]==0x4b)) {
        f->becoming_ready--; f->becoming_answers++;
        f->sense_key=2; f->asc=4; f->ascq=1; f->status=0x41; f->reason=3; return;
    }
    if (f->head_ends_play && (f->audio_status==0x11 || f->audio_status==0x12) && f->cdb[0]!=0 && f->cdb[0]!=3 &&
        f->cdb[0]!=0x12 && f->cdb[0]!=0x25 && f->cdb[0]!=0x42 && f->cdb[0]!=0x4b) f->audio_status=0x15;
    if (f->cdb[0]==0x1b && f->cdb[4]==2 && f->eject_check) f->eject_check();
    if (f->cdb[0]==0x1b && f->cdb[4]==2 && (f->audio_status==0x11 || f->audio_status==0x12)) f->audio_status=0x15; /* an eject ends a play */
    if (f->cdb[0]==0x1b && f->cdb[4]==2 && f->eject_refused) {
        f->sense_key=5; f->asc=0x53; f->ascq=2; f->status=0x41; f->reason=3; return;
    }
    if (f->cdb[0]==0 && f->tur_check) f->tur_check();
    if (f->cdb[0]==0 && (f->attentions || f->no_medium || f->needs_start)) {
        f->sense_key=f->attentions ? 6 : 2; f->asc=f->attentions ? 0x29 : 0x3a;
        f->ascq=0;
        if (!f->attentions && !f->no_medium && f->needs_start) { f->asc=4; f->ascq=2; }
        if (f->attentions) f->attentions--;
        f->status=0x41; f->reason=3; return;
    }
    if (f->check && f->cdb[0]!=3) { f->status=0x41; f->reason=3; return; }
    if (f->scsi_model && f->weak_count && (f->cdb[0]==0x28 || f->cdb[0]==0xbe)) {
        uint32_t lba=(uint32_t)f->cdb[2]<<24|(uint32_t)f->cdb[3]<<16|(uint32_t)f->cdb[4]<<8|f->cdb[5];
        uint32_t count=f->cdb[0]==0x28 ? ((uint32_t)f->cdb[7]<<8|f->cdb[8]) : ((uint32_t)f->cdb[6]<<16|(uint32_t)f->cdb[7]<<8|f->cdb[8]);
        if (count && lba<f->weak_first+f->weak_count && lba+count>f->weak_first) {
            f->weak_answers++;
            f->sense_key=3; f->asc=0x11; f->ascq=5; f->sense_info_valid=true;
            f->sense_info=lba>f->weak_first ? lba : f->weak_first;
            f->status=0x41; f->reason=3; return;
        }
    }
    if ((f->read_cd_fail && f->cdb[0]==0xbe) || (f->play_fail && f->cdb[0]==0x47) || (f->caps_fail && f->cdb[0]==0x5a) ||
        (f->capacity_fail && f->cdb[0]==0x25)) {
        f->status=0x41; f->reason=3; return;
    }
    if (f->cdb[0]==3) {
        memset(f->bytes,0,18); f->bytes[0]=0x70; f->bytes[2]=f->sense_key; f->bytes[7]=10; f->bytes[12]=f->asc; f->bytes[13]=f->ascq;
        if (f->sense_info_valid) { f->bytes[0]=0xf0; packet_be32_put(f->bytes+3,f->sense_info); }
        f->phases[0]=18; f->phase_count=1;
    } else if (f->responses) {
        memset(f->bytes,0,sizeof(f->bytes)); f->phase_count=0;
        switch (f->cdb[0]) {
        case 0: break;
        case 0x1e: f->locked=f->cdb[4]&1; break;
        case 0x1b:
            if (f->cdb[4]==2) f->no_medium=true;
            if (f->cdb[4]==3) f->no_medium=false;   /* round 4: an administrator's load */
            if (f->cdb[4]==1) { CHECK(f->cdb[1]==1); f->needs_start=false; }
            break;
        case 0x12: f->bytes[0]=5; f->phases[0]=36; f->phase_count=1; break;
        case 0x25:
            if (f->image) { uint32_t last=f->image_blocks-1; f->bytes[0]=last>>24; f->bytes[1]=last>>16; f->bytes[2]=last>>8; f->bytes[3]=last; }
            else if (f->synthetic_blocks) packet_be32_put(f->bytes,f->synthetic_blocks-1);
            else f->bytes[3]=63;
            f->bytes[6]=8;
            f->phases[0]=8; f->phase_count=1; break;
        case 0x43:
            if (f->cdb[8]==12 && f->cdb[9]==0x40) { /* SFF session information */
                f->bytes[1]=10; f->bytes[2]=f->bytes[3]=1;
                f->phases[0]=12; f->phase_count=1; break;
            }
            /* MMC-3 Table 230/233: TIME=0, format 0 in byte 2, 804-byte allocation. */
            CHECK(!f->cdb[1] && !f->cdb[2] && !f->cdb[6] && f->cdb[7]==3 && f->cdb[8]==0x24);
            f->toc_packets++;
            {
                unsigned count=f->toc_count ? f->toc_count : 1;
                uint32_t leadout=f->toc_count ? f->toc_leadout : (f->image ? f->image_blocks : f->synthetic_blocks ? f->synthetic_blocks : 64);
                f->bytes[0]=(uint8_t)((2+8*(count+1))>>8); f->bytes[1]=(uint8_t)(2+8*(count+1));
                f->bytes[2]=1; f->bytes[3]=(uint8_t)count;
                for (unsigned i=0;i<count;i++) {
                    uint8_t *d=f->bytes+4+8*i; d[1]=(uint8_t)(0x10|(f->toc_count ? f->toc_control[i] : 4)); d[2]=(uint8_t)(i+1);
                    packet_be32_put(d+4,f->toc_count ? f->toc_start[i] : 0);
                }
                uint8_t *d=f->bytes+4+8*count; d[1]=0x10; d[2]=0xaa; packet_be32_put(d+4,leadout);
                f->phases[0]=4+8*(count+1); f->phase_count=1;
            }
            break;
        case 0x5a: /* MODE SENSE(10) page 2Ah: 8-byte header, no block descriptors */
            CHECK(f->cdb[2]==0x2a && f->cdb[8]==64 && !f->cdb[7]);
            f->caps_packets++;
            f->bytes[1]=8+20-2; f->bytes[8]=0x2a; f->bytes[9]=18;
            memcpy(f->bytes+10,f->caps+2,18);
            f->phases[0]=8+20; f->phase_count=1; break;
        case 0xbe: if (f->scsi_model) { /* fx-safedisc: READ CD of Mode 1 data sectors */
            uint32_t lba=(uint32_t)f->cdb[2]<<24|(uint32_t)f->cdb[3]<<16|(uint32_t)f->cdb[4]<<8|f->cdb[5];
            uint32_t sectors=(uint32_t)f->cdb[6]<<16|(uint32_t)f->cdb[7]<<8|f->cdb[8];
            unsigned type=(f->cdb[1]>>2)&7, flags=f->cdb[9], per=flags==0xf8 ? 2352 : 2048;
            CHECK((type==0 || type==2) && (flags==0x10 || flags==0xf8) && !f->cdb[10] && sectors>=1 && sectors<=27);
            CHECK(lba<f->synthetic_blocks && sectors<=f->synthetic_blocks-lba);
            f->read_cd_packets++; f->read_cd_lba=lba; f->read_cd_sectors=sectors;
            for (uint32_t s=0;s<sectors;s++) {
                uint8_t *o=f->bytes+s*per; unsigned at=0;
                if (per==2352) {
                    memset(o,0xff,12); o[0]=o[11]=0; /* ECMA-130 14.2 sync */
                    uint32_t frames=lba+s+150; uint8_t m=(uint8_t)(frames/4500), sec=(uint8_t)(frames/75%60), fr=(uint8_t)(frames%75);
                    o[12]=(uint8_t)(m/10<<4|m%10); o[13]=(uint8_t)(sec/10<<4|sec%10); o[14]=(uint8_t)(fr/10<<4|fr%10); o[15]=1;
                    at=16; memset(o+16+2048,0,288);
                }
                for (unsigned i=0;i<2048;i++) o[at+i]=packet_lba_byte(lba+s,i);
            }
            f->phases[0]=sectors*per; f->phase_count=1; break;
        } else {
            CHECK(f->cdb[1]==0x04 && f->cdb[9]==0x10 && !f->cdb[10] && !f->cdb[11] && !f->cdb[6]);
            uint32_t lba=(uint32_t)f->cdb[2]<<24|(uint32_t)f->cdb[3]<<16|(uint32_t)f->cdb[4]<<8|f->cdb[5];
            uint32_t sectors=(uint32_t)f->cdb[7]<<8|f->cdb[8];
            CHECK(sectors>=1 && sectors<=27);
            f->read_cd_packets++; f->read_cd_lba=lba; f->read_cd_sectors=sectors;
            for (uint32_t i=0;i<sectors*2352;i++) f->bytes[i]=packet_cdda_byte(lba+i/2352,i%2352);
            f->phases[0]=sectors*2352; f->phase_count=1; break;
        }
        case 0xbb: CHECK(f->scsi_model && !f->cdb[1]); f->speed_kbs=(uint32_t)f->cdb[2]<<8|f->cdb[3]; break;
        case 0x2b: CHECK(f->scsi_model && !f->cdb[1] && !f->cdb[9]); break; /* SEEK(10), round 3: no data */
        case 0x47:
            CHECK(!f->cdb[1] && !f->cdb[2] && !f->cdb[9]);
            f->play_packets++; memcpy(f->play_start,f->cdb+3,3); memcpy(f->play_end,f->cdb+6,3);
            f->audio_status=0x11; break;
        case 0x4e: /* STOP PLAY/SCAN: all bytes but the opcode reserved */
            for (unsigned i=1;i<12;i++) CHECK(!f->cdb[i]);
            f->stop_packets++; f->audio_status=0x13; break;
        case 0x45: case 0xa5: /* round 4: PLAY AUDIO (10) and (12), an administrator's */
            f->play_packets++; f->audio_status=0x11; break;
        case 0x2a: { /* round 4: WRITE(10), data-out in 2,048-byte phases */
            uint32_t blocks=(uint32_t)f->cdb[7]<<8|f->cdb[8];
            CHECK(blocks>=1 && blocks<=8);
            f->out_command=true; f->phase_count=0;
            for (uint32_t i=0;i<blocks;i++) f->phases[f->phase_count++]=2048;
            break;
        }
        case 0x55: /* round 4: MODE SELECT(10), its parameter list data-out */
            f->out_command=true; f->phases[0]=(uint32_t)f->cdb[7]<<8|f->cdb[8]; f->phase_count=f->phases[0] ? 1 : 0; break;
        case 0xb6: /* Class SET STREAMING: one performance descriptor. */
            CHECK(!f->cdb[9]&&f->cdb[10]==28);f->out_command=true;f->phases[0]=28;f->phase_count=1;break;
        case 0xa4: /* REPORT KEY invalidation has no transfer payload. */
            CHECK((f->cdb[10]&0x3f)==0x3f&&!f->cdb[8]&&!f->cdb[9]);break;
        case 0xd8: /* round 4: a vendor-specific command, 100 bytes data-in */
            f->vendor_packets++;
            if (f->vendor_busy_ms) { f->busy_until=g_ticks+f->vendor_busy_ms; f->vendor_busy_ms=0; }
            for (unsigned i=0;i<100;i++) f->bytes[i]=(uint8_t)(i*3+1);
            f->phases[0]=100; f->phase_count=1; break;
        case 0x4b:
            CHECK(!f->cdb[1] && !f->cdb[7] && f->cdb[8]<=1);
            f->pause_packets++; f->pause_resume=f->cdb[8]; f->audio_status=f->cdb[8] ? 0x11 : 0x12; break;
        case 0x42: /* READ SUB-CHANNEL: LBA, SubQ, format 01h, 16 bytes */
            CHECK(!f->cdb[1] && f->cdb[2]==0x40 && f->cdb[3]==1 && !f->cdb[6] && f->cdb[8]==16);
            f->subchannel_packets++;
            f->bytes[1]=f->audio_status; f->bytes[3]=12; f->bytes[4]=1; f->bytes[5]=0x10;
            f->bytes[6]=f->sub_track; f->bytes[7]=f->sub_index;
            packet_be32_put(f->bytes+8,f->sub_abs); packet_be32_put(f->bytes+12,f->sub_rel);
            f->phases[0]=16; f->phase_count=1; break;
        case 0x28: case 0xa8: {
            /* fx-hlis5: READ(10) of up to 32 blocks (ISO 9660 runs); a
             * multi-block transfer uses DRQ phases of whole blocks within
             * the host's byte count limit, as drives do. */
            uint32_t lba=(uint32_t)f->cdb[2]<<24 | (uint32_t)f->cdb[3]<<16 | (uint32_t)f->cdb[4]<<8 | f->cdb[5];
            uint32_t blocks=f->cdb[0]==0xa8 ? (uint32_t)f->cdb[6]<<24|(uint32_t)f->cdb[7]<<16|(uint32_t)f->cdb[8]<<8|f->cdb[9] : (uint32_t)f->cdb[7]<<8 | f->cdb[8];
            CHECK(blocks>=1 && blocks<=32);
            if (f->image) {
                CHECK(lba<f->image_blocks && blocks<=f->image_blocks-lba);
                CHECK(!fseek(f->image,(long)lba*2048,SEEK_SET) && fread(f->bytes,2048,blocks,f->image)==blocks);
                if (f->bad_iso && lba<=16 && 16<lba+blocks) memset(f->bytes+(16-lba)*2048,0,2048);
            } else if (f->synthetic_blocks) {
                CHECK(lba<f->synthetic_blocks && blocks<=f->synthetic_blocks-lba && !f->cdb[6] && !f->cdb[9]);
                for (unsigned i=0;i<blocks*2048;i++) f->bytes[i]=packet_lba_byte(lba+i/2048,i%2048);
                if (f->iso_headers) {
                    if (lba>=16 && lba+blocks<=20) {
                        memcpy(f->bytes,f->iso_headers[lba-16],blocks*2048);
                        if (lba>=18) f->directory_reads+=blocks;
                    } else { f->data_reads++; f->data_blocks+=blocks; }
                }
            } else {
                CHECK(!f->cdb[2] && !f->cdb[3] && !f->cdb[4] && f->cdb[5]==7);
                for (unsigned i=0;i<blocks*2048;i++) f->bytes[i]=packet_data_byte(i);
                if (blocks==1) { f->phases[0]=1024; f->phases[1]=1024; f->phase_count=2; break; }
            }
            unsigned per=f->host_limit/2048*2048; CHECK(per);
            if (f->read_phase_bytes) { CHECK(f->read_phase_bytes<=f->host_limit); per=f->read_phase_bytes; }
            f->phase_count=0;
            for (unsigned left=blocks*2048;left;) { unsigned n=left<per ? left : per; CHECK(f->phase_count<40); f->phases[f->phase_count++]=n; left-=n; }
            break;
        }
        default: CHECK(false);
        }
    }
    if (f->extra_phase && f->phase_count && f->phase_count < 40) { f->phases[f->phase_count++]=f->extra_phase; f->extra_phase=0; }
    if (!f->dma_cmd) packet_next(f);
}
static uint64_t packet_now(void *ctx) { (void)ctx; return g_ticks; }
static uint64_t packet_deadline(void *ctx, uint64_t deadline) { (void)ctx; return deadline; }
static int packet_delay(void *ctx, uint32_t us) { (void)ctx; (void)us; return 0; }
static const struct ata_port_ops packet_ops={packet_in8,packet_out8,packet_in16,packet_out16,packet_now,packet_deadline,packet_delay,0,0};
/* fx-hlis5: the production port backend has string I/O (native_insw). */
static void packet_insw(void *ctx, uint16_t port, void *buf, uint32_t words)
{
    struct packet_fake *f=ctx;
    if (!f->packet_selected) { fake_insw(&f->disk,port,buf,words); return; }
    f->bursts++; if (words>f->burst_words) f->burst_words=words;
    for (uint32_t i=0;i<words;i++) fs_wr16((uint8_t *)buf+i*2,packet_in16(ctx,port));
}
static void packet_outsw(void *ctx, uint16_t port, const void *buf, uint32_t words)
{
    struct packet_fake *f=ctx;
    if (!f->packet_selected) { fake_outsw(&f->disk,port,buf,words); return; }
    for (uint32_t i=0;i<words;i++) packet_out16(ctx,port,fs_rd16((const uint8_t *)buf+i*2));
}
static const struct ata_port_ops packet_burst_ops={packet_in8,packet_out8,packet_in16,packet_out16,packet_now,packet_deadline,packet_delay,
                                                    packet_insw,packet_outsw};
static void packet_yield_check(void)
{
    /* Task-file ownership remains held even at every deliberate yield. */
    struct ata_channel *c=&packet_running->disk.channel;
    CHECK(c->mutex.owner==g_current && c->active==&c->devices[packet_running->packet_unit]);
    CHECK(flags&0x200);
}
static void packet_fresh(struct packet_fake *f, unsigned length)
{
    memset(f,0,sizeof(*f)); qualify(&f->disk,false);
    f->packet_length=length; f->packet_unit=1;
    struct ata_channel *c=&f->disk.channel; c->ops=&packet_ops; c->port_ctx=f;
    struct ata_device *d=&c->devices[1]; d->present=d->atapi=true;
    kmutex_lock(&c->mutex); CHECK(!identify_packet(d)); kmutex_unlock(&c->mutex);
    CHECK(d->identified && d->packet_type==5 && d->packet_bytes==length && d->block.sector_size==2048);
    packet_running=f;
}
static void test_packets(void)
{
    struct packet_fake f; uint8_t p[12]={0x12}, data[4098]; uint32_t done;
    for (unsigned length=12; length<=16; length+=4) {
        packet_fresh(&f,length);
        for (unsigned i=0;i<sizeof(f.bytes);i++) f.bytes[i]=(uint8_t)(i*13);
        f.phases[0]=2; f.phases[1]=4; f.phases[2]=3; f.phase_count=3;
        memset(data,0xa5,sizeof(data)); on_yield=packet_yield_check;
        CHECK(!atapi_packet(&f.disk.channel.devices[1],p,sizeof(p),data+1,9,&done));
        on_yield=0; CHECK(done==9 && data[0]==0xa5 && data[10]==0xa5 && f.packets==1);
        CHECK(!memcmp(data+1,f.bytes,9));
        uint8_t peer[512]; CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
        CHECK(fs_rd16(peer)==sector_word(0,0));
    }
    for (unsigned fault=0;fault<5;fault++) {
        packet_fresh(&f,12); f.phases[0]=2; f.phase_count=1;
        f.bad_direction=fault==0; f.zero_count=fault==1; f.over_count=fault==2; f.timeout=fault==3;
        if (fault==4) { f.phases[0]=3; f.phases[1]=2; f.phase_count=2; }
        /* fx-ataerr round 2: an HSM violation or timeout of a packet command
         * goes through libata EH (freeze, reset, IDENTIFY PACKET, UNIT
         * ATTENTION cleared), not the channel quarantine; a passthrough
         * packet is not retried. This drive keeps failing every command, so
         * its revalidation fails ATA_EH_DEV_TRIES times and only the packet
         * unit is disabled (ata_dev_disable): the disk and the channel stay. */
        struct ata_device *d=&f.disk.channel.devices[1]; uint64_t start=g_ticks;
        CHECK(atapi_packet(d,p,sizeof(p),data,16,&done)==-FS_EIO);
        CHECK(!f.disk.channel.stopped && d->block.quarantined && !f.disk.channel.devices[0].block.quarantined);
        CHECK(d->eh.disabled && d->eh.resets==0 && f.disk.channel.eh_resets>=ATA_EH_DEV_TRIES);
        CHECK(g_ticks-start<=ATAPI_COMMAND_MS+3u*(ATA_EH_PRERESET_TIMEOUT_MS+ATA_EH_RESET_COOL_DOWN_MS+30000u));
        unsigned issued=f.packets; CHECK(atapi_packet(d,p,sizeof(p),data,16,&done)==-FS_EQUARANTINED && f.packets==issued);
        uint8_t peer[512]; CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
    }
    for (unsigned sense=0;sense<3;sense++) {
        packet_fresh(&f,12); f.check=true; f.sense_key=sense==2 ? 6 : 2; f.asc=sense==0 ? 0x3a : 4;
        struct ata_device *d=&f.disk.channel.devices[1]; uint32_t gen=d->block.media_generation;
        CHECK(atapi_packet(d,p,sizeof(p),data,16,&done)==-FS_EIO);
        CHECK(!f.disk.channel.stopped && !f.disk.channel.devices[0].block.quarantined);
        CHECK(d->block.media_generation>gen && d->sense_key==f.sense_key && f.packets==2);
        uint8_t peer[512]; CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
    }
    packet_fresh(&f,12); f.responses=true;
    struct ata_device *d=&f.disk.channel.devices[1]; uint8_t peer[512];
    CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY && d->block.capacity==64 && d->session_lba==0 && f.packets==5);
    CHECK(!d->block.read(&d->block,7,1,data)); CHECK(!memcmp(data,f.bytes,2048));
    unsigned issued=f.packets; CHECK(!atapi_ready(d) && f.packets==issued+1);
    CHECK(atapi_packet(d,(uint8_t[]){0x2a},1,data,2048,&done)==-FS_EOPNOTSUPP);
    uint32_t gen=d->block.media_generation;
    CHECK(!atapi_eject(d) && f.cdb[0]==0x1b && f.cdb[4]==2 && d->media==ATAPI_NO_MEDIUM && !d->block.capacity && d->block.media_generation>gen);
    CHECK(!atapi_start(d) && f.cdb[4]==3);
    CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
    CHECK(!d->block.write && !d->block.flush && !d->media_writes);
    packet_fresh(&f,12); f.responses=true; f.attentions=1; f.zero_status=true;
    d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY && f.packets==7 && !d->block.quarantined);
    packet_fresh(&f,12); f.responses=true; f.attentions=4;
    d=&f.disk.channel.devices[1];
    CHECK(atapi_ready(d)==-FS_EIO && f.packets==6 && f.attentions==1 && !d->block.quarantined);
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY);
    packet_fresh(&f,12); f.responses=true; f.needs_start=true;
    d=&f.disk.channel.devices[1];
    CHECK(atapi_ready(d)==-FS_EIO && !f.needs_start && f.packets==3 && f.cdb[0]==0x1b && f.cdb[4]==1);
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY);
    puts("ATAPI production packets: PASS (12/16-byte identify, odd/short/multi-phase, canaries, sense, deadline, peer mutex/quarantine, ready/read/eject/start commands)");
}
static void test_packet_r28(const char *name)
{
    static uint8_t data[2048]; struct packet_fake f; uint32_t done;
    packet_fresh(&f,12);f.responses=true;
    struct ata_device *d=&f.disk.channel.devices[1];CHECK(!atapi_ready(d));
    uint8_t read[12]={0x28,0,0,0,0,7,0,0,1};
    if(!strcmp(name,"read12")){
        read[0]=0xa8;read[8]=0;read[9]=1;f.spinup_ms=500;
        capture_logs=true;captured_logs[0]=0;
        CHECK(!atapi_packet(d,read,12,data,2048,&done)&&done==2048);
        while(read_trace.count)read_trace_drain(0);
        CHECK(strstr(captured_logs,"opcode=a8 address=7 bytes=2048 done=2048"));
        CHECK(strstr(captured_logs,"result=0 key=00 asc=00 ascq=00 sense_valid=0"));
    }else{
        /* A previous real CHECK CONDITION poisons persistent drive sense. */
        uint8_t bad[12]={0x12};f.check=true;f.sense_key=5;f.asc=0x24;f.ascq=0;
        CHECK(atapi_packet(d,bad,12,0,0,&done)==-FS_EIO&&d->sense_key==5&&d->asc==0x24);
        f.check=false;
        if(!strcmp(name,"stale-sense"))f.hang_packets=1;
        else {CHECK(!strcmp(name,"valid-sense"));f.check=true;f.sense_key=3;f.asc=0x11;f.ascq=5;f.spinup_ms=500;}
        capture_logs=true;captured_logs[0]=0;
        CHECK(atapi_packet(d,read,12,data,2048,&done)==-FS_EIO&&!done);
        while(read_trace.count)read_trace_drain(0);
        CHECK(strstr(captured_logs,"[optical] read-result")&&strstr(captured_logs,"opcode=28 address=7"));
        if(!strcmp(name,"stale-sense")){
            CHECK(strstr(captured_logs,"key=00 asc=00 ascq=00 sense_valid=0"));
            CHECK(!strstr(captured_logs,"result=-5 key=05 asc=24"));
        }else CHECK(strstr(captured_logs,"key=03 asc=11 ascq=05 sense_valid=1"));
    }
    capture_logs=false;printf("PASS R28 packet %s\n",name);
}
/* fx-hlautorun (beta-img13 trial): a READ(10) issued after the drive had
 * idled for two minutes stayed BSY past the 2 s ordinary deadline while the
 * spindle restarted; the channel was quarantined, D: went away and the
 * read returned ERROR_IO_DEVICE (1117). Medium-access packets now wait up
 * to ATAPI_MEDIUM_MS; the poller's TEST UNIT READY and the other control
 * packets keep two seconds; a stopped packet-only channel is contained for
 * the power-off fence, a stopped channel with a fixed disk still refuses. */
static void test_packet_spinup(void)
{
    /* The deadline table. */
    struct { uint8_t opcode, byte1; uint32_t ms; } table[] = {
        {0x28,0,ATAPI_MEDIUM_MS}, {0xbe,0,ATAPI_MEDIUM_MS}, {0x43,0,ATAPI_MEDIUM_MS}, {0x25,0,ATAPI_MEDIUM_MS},
        {0x42,0,ATAPI_MEDIUM_MS}, {0x47,0,ATAPI_MEDIUM_MS}, {0x4b,0,ATAPI_MEDIUM_MS},
        {0x00,0,ATAPI_COMMAND_MS}, {0x03,0,ATAPI_COMMAND_MS}, {0x12,0,ATAPI_COMMAND_MS}, {0x5a,0,ATAPI_COMMAND_MS},
        {0x1e,0,ATAPI_COMMAND_MS}, {0x4e,0,ATAPI_COMMAND_MS}, {0x1b,1,ATAPI_COMMAND_MS}, {0x1b,0,ATAPI_START_MS},
    };
    for (unsigned i=0;i<sizeof(table)/sizeof(table[0]);i++) {
        uint8_t p[12]={table[i].opcode,table[i].byte1};
        CHECK(atapi_packet_deadline_ms(p,sizeof(p))==table[i].ms);
    }
    CHECK(ATAPI_MEDIUM_MS>ATAPI_START_MS && ATAPI_START_MS>ATAPI_COMMAND_MS);
    static uint8_t data[2048]; struct packet_fake f; uint32_t done;
    /* A 5 s spin-up: the read completes, nothing is quarantined. */
    packet_fresh(&f,12); f.responses=true;
    struct ata_device *d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY);
    uint32_t gen=d->block.media_generation;
    f.spinup_ms=5000; uint64_t start=g_ticks;
    capture_logs=true;captured_logs[0]=0;
    CHECK(!d->block.read(&d->block,7,1,data) && !memcmp(data,f.bytes,2048));
    while(read_trace.count)read_trace_drain(0);
    CHECK(strstr(captured_logs,"[optical] read-result") && strstr(captured_logs,"opcode=28 address=7 bytes=2048 done=2048"));
    CHECK(strstr(captured_logs,"commands=1 deadline_ms=30000 result=0 key=00 asc=00 ascq=00"));
    CHECK(strstr(captured_logs,"channel_ms=0 poll_busy=0") && strstr(captured_logs,"irq_ms="));
    const char *clock=strstr(captured_logs,"start_tick=");unsigned long long packet_start=0,packet_end=0;
    CHECK(clock&&sscanf(clock,"start_tick=%llu end_tick=%llu",&packet_start,&packet_end)==2);
    if(clock){CHECK(packet_start>=start&&packet_end==g_ticks&&packet_end-packet_start>=5000);}
    capture_logs=false;
    CHECK(g_ticks-start>=5000 && g_ticks-start<ATAPI_MEDIUM_MS);
    CHECK(!f.disk.channel.stopped && !d->block.quarantined && !f.disk.channel.devices[0].block.quarantined);
    CHECK(d->block.media_generation==gen && d->media==ATAPI_READY && d->max_packet_ms>=5000);
    /* TEST UNIT READY stays bounded at two seconds; a drive that keeps BSY
     * for it now goes through libata EH (fx-ataerr round 2): the reset and
     * revalidation fail on every try, the packet unit alone is disabled. */
    packet_fresh(&f,12); f.responses=true; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d));
    f.timeout=true; start=g_ticks;
    uint8_t tur[12]={0};
    unsigned tur_resets=f.disk.resets;
    CHECK(atapi_packet(d,tur,sizeof(tur),0,0,&done)==-FS_EIO);
    CHECK(f.disk.resets>tur_resets && !f.disk.channel.stopped && d->block.quarantined && d->eh.disabled);
    CHECK(!f.disk.channel.devices[0].block.quarantined);
    /* A READ(10) whose drive never leaves BSY fails after the medium
     * deadline and EH; the channel and the disk stay in service. */
    packet_fresh(&f,12); f.responses=true; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d));
    f.timeout=true; start=g_ticks;
    CHECK(d->block.read(&d->block,7,1,data)==-FS_EIO);
    CHECK(g_ticks-start>ATAPI_COMMAND_MS && !f.disk.channel.stopped && d->block.quarantined && d->eh.disabled);
    CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,data));
    /* A stopped channel: the READ(10) times out and the reset never
     * succeeds (the disk keeps BSY): libata gives up, CiukiOS contains the
     * channel. */
    packet_fresh(&f,12); f.responses=true; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d));
    f.timeout=true; f.disk.bsy_resets=UINT32_MAX;
    CHECK(d->block.read(&d->block,7,1,data)==-FS_EIO && f.disk.channel.stopped);
    f.disk.bsy_resets=0;
    /* Power-off fence of that stopped channel: with its fixed-disk peer it
     * refuses (the disk's data may not be durable) and names the channel;
     * with only the packet device it is contained. */
    CHECK(ata_channel_power_fence(&f.disk.channel)==-FS_EBUSY);
    const char *cause=NULL;
    CHECK(ata_power_refused_channel(&cause)==f.disk.channel.index && cause && !strcmp(cause,"stopped_disk"));
    CHECK(f.disk.channel.quiescing && (f.disk.control & ATA_NIEN));
    packet_fresh(&f,12); f.responses=true; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d));
    f.disk.channel.devices[0].present=false;   /* the CD-ROM alone on its channel */
    f.timeout=true; f.disk.bsy_resets=UINT32_MAX;
    CHECK(d->block.read(&d->block,7,1,data)==-FS_EIO && f.disk.channel.stopped);
    f.disk.bsy_resets=0;
    CHECK(!ata_channel_idle(&f.disk.channel));   /* never a release proof */
    CHECK(!ata_channel_power_fence(&f.disk.channel));
    CHECK(f.disk.channel.quiescing && (f.disk.control & ATA_NIEN));
    /* A live (not stopped) channel whose device stays busy still refuses. */
    packet_fresh(&f,12); f.responses=true; d=&f.disk.channel.devices[1];
    f.disk.channel.devices[0].present=false;
    f.busy_until=g_ticks+100000;
    CHECK(ata_channel_power_fence(&f.disk.channel)==-FS_EBUSY);
    CHECK(ata_power_refused_channel(&cause)==f.disk.channel.index && !strcmp(cause,"device_busy"));
    puts("ATAPI spin-up: PASS (medium packets wait out a 5 s spin-up; TUR keeps 2 s; a wedged READ fails at the medium deadline; stopped packet-only channel contained for power-off, stopped disk channel and busy live channel refuse)");
}
/* fx-hlautorun, the same class: a drive that answers a medium access during
 * spin-up with NOT READY 04/01 (becoming ready) instead of holding BSY. The
 * old code took the sense as a medium change (new generation, D: dropped)
 * and returned EIO, as the trial's timeout did. The READ is now repeated
 * within the medium deadline; other senses and other packets are not. */
static void test_packet_becoming_ready(void)
{
    static uint8_t data[2048]; struct packet_fake f; uint32_t done;
    packet_fresh(&f,12); f.responses=true;
    struct ata_device *d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY);
    uint32_t gen=d->block.media_generation; unsigned before=f.packets;
    f.becoming_ready=3; uint64_t start=g_ticks;
    CHECK(!d->block.read(&d->block,7,1,data) && !memcmp(data,f.bytes,2048));
    CHECK(f.becoming_answers==3 && f.packets-before==7);   /* 3 x (READ + REQUEST SENSE) + READ */
    CHECK(g_ticks-start>=3*ATAPI_BECOMING_READY_MS && g_ticks-start<ATAPI_MEDIUM_MS);
    CHECK(d->block.media_generation==gen && d->media==ATAPI_READY && !d->sense_key);
    CHECK(!f.disk.channel.stopped && !d->block.quarantined);
    /* A drive that never becomes ready: EIO within the medium deadline, as a
     * NOT READY medium (new generation), never a transport fault. */
    packet_fresh(&f,12); f.responses=true; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d)); gen=d->block.media_generation;
    f.becoming_ready=100000; start=g_ticks;
    CHECK(d->block.read(&d->block,7,1,data)==-FS_EIO);
    CHECK(g_ticks-start<=ATAPI_MEDIUM_MS+1 && g_ticks-start+2*ATAPI_BECOMING_READY_MS>=ATAPI_MEDIUM_MS);
    CHECK(!f.disk.channel.stopped && !d->block.quarantined);
    CHECK(d->block.media_generation==gen+1 && d->media==ATAPI_NOT_READY);
    /* A control packet with the same sense keeps the single-shot rule. */
    packet_fresh(&f,12); f.responses=true; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d));
    f.check=true; f.sense_key=2; f.asc=4; f.ascq=1; before=f.packets;
    uint8_t inquiry[12]={0x12,0,0,0,36}, reply[36];
    CHECK(atapi_packet(d,inquiry,sizeof(inquiry),reply,sizeof(reply),&done)==-FS_EIO);
    CHECK(f.packets-before==2 && !f.disk.channel.stopped);
    /* Any other NOT READY sense on a READ is not repeated either. */
    packet_fresh(&f,12); f.responses=true; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d));
    f.check=true; f.sense_key=2; f.asc=0x3a; f.ascq=0; before=f.packets;
    CHECK(d->block.read(&d->block,7,1,data)==-FS_EIO && f.packets-before==2 && d->media==ATAPI_NO_MEDIUM);
    puts("ATAPI becoming ready: PASS (READ repeated through NOT READY 04/01 within the medium deadline, same generation; a drive that never becomes ready fails as NOT READY, no quarantine; control packets and other senses single-shot)");
}
/* fx-hlis5: with string I/O the data phases move as bursts of at most 1024
 * words (2048 bytes): odd, short and multi-phase transfers keep their bytes
 * and canaries; a 32-block READ(10) crosses the byte-count limit. */
static void test_packet_bursts(void)
{
    struct packet_fake f; uint8_t p[12]={0x12}, data[65536+2]; uint32_t done;
    packet_fresh(&f,12); f.disk.channel.ops=&packet_burst_ops;
    for (unsigned i=0;i<sizeof(f.bytes);i++) f.bytes[i]=(uint8_t)(i*13);
    f.phases[0]=2; f.phases[1]=4; f.phases[2]=3; f.phase_count=3;
    memset(data,0xa5,sizeof(data)); on_yield=packet_yield_check;
    CHECK(!atapi_packet(&f.disk.channel.devices[1],p,sizeof(p),data+1,9,&done));
    on_yield=0; CHECK(done==9 && data[0]==0xa5 && data[10]==0xa5 && !memcmp(data+1,f.bytes,9));
    CHECK(f.bursts==3 && f.burst_words==2);
    packet_fresh(&f,12); f.disk.channel.ops=&packet_burst_ops; f.responses=true;
    struct ata_device *d=&f.disk.channel.devices[1]; uint8_t peer[512];
    CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY);
    unsigned issued=f.packets; f.bursts=f.burst_words=0; memset(data,0xa5,sizeof(data)); on_yield=packet_yield_check;
    CHECK(!d->block.read(&d->block,7,16,data+1)); on_yield=0;
    CHECK(f.packets==issued+1 && f.cdb[0]==0x28 && f.cdb[8]==16 && data[0]==0xa5 && data[32769]==0xa5);
    for (unsigned i=0;i<32768;i++) if (data[1+i]!=packet_data_byte(i)) { CHECK(!"burst data"); break; }
    CHECK(f.bursts==16 && f.burst_words==1024 && d->read_blocks>=16);
    /* 64 KiB cannot be encoded as one DRQ count. Test both the maximum
     * legal phase (0xfffe + 2) and three smaller phases; neither the
     * host limit nor offsets may wrap at 16 bits (ATA/ATAPI-6 8.23.4–5). */
    const unsigned phase_sizes[]={0xfffe,32766};
    for (unsigned test=0;test<2;test++) {
        unsigned per=phase_sizes[test];
        f.read_phase_bytes=per; issued=f.packets; f.bursts=f.burst_words=0;
        memset(data,0xa5,sizeof(data)); on_yield=packet_yield_check;
        CHECK(!d->block.read(&d->block,7,32,data+1)); on_yield=0;
        CHECK(f.packets==issued+1 && f.cdb[0]==0x28 && f.cdb[7]==0 && f.cdb[8]==32);
        CHECK(f.host_limit==0xfffe && f.phase_count==(per==0xfffe ? 2u : 3u) && f.phase_index==f.phase_count);
        CHECK(data[0]==0xa5 && data[65537]==0xa5 && f.burst_words==1024);
        CHECK(f.bursts==33);
        for (unsigned i=0;i<65536;i++) if (data[1+i]!=packet_data_byte(i)) { CHECK(!"64 KiB burst data"); break; }
    }
    /* A completed phase followed by CHECK CONDITION must report no valid
     * transfer, even though the transport buffer contains partial bytes. */
    f.read_phase_bytes=32766; f.fail_after_phase=1; f.sense_key=3; f.asc=0x11;
    uint8_t read32[12]={0x28,0,0,0,0,7,0,0,32};
    memset(data,0xa5,sizeof(data)); done=123; issued=f.packets;
    CHECK(atapi_packet(d,read32,sizeof(read32),data+1,65536,&done)==-FS_EIO);
    CHECK(!done && f.failed_at==32766 && f.phase_errors==1 && f.packets==issued+2);
    for (unsigned i=0;i<32766;i++) if (data[1+i]!=packet_data_byte(i)) { CHECK(!"partial phase data"); break; }
    CHECK(data[0]==0xa5 && data[32767]==0xa5 && data[65537]==0xa5);
    CHECK(!d->block.quarantined && !f.disk.channel.stopped);
    CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
    puts("PASS fx-hlis5 ATAPI string-I/O bursts: odd/multi-phase canaries, 16/32-block READ(10), 0xfffe boundary, post-DRQ error with done=0, peer intact");
}
/* Exercise cache publication on the production packet transport, after one
 * successful DRQ. No scheduling timing or second thread is required. */
static struct {
    struct block_cache *cache;
    struct cache_block *reserved[32];
    unsigned mode, count, captured, callbacks;
} packet_fill;
static unsigned packet_cached_blocks(struct block_cache *c,struct blkdev *d)
{
    unsigned count=0; /* Caller holds the cache lock. */
    for (unsigned i=0;i<cache_hash_buckets(c);i++)
        for (struct cache_block *b=*cache_hash_bucket(c,i);b;b=b->hash_next)
            if (b->dev==d) count++;
    return count;
}
static void packet_fill_phase(struct packet_fake *f)
{
    struct block_cache *c=packet_fill.cache;
    struct blkdev *d=&f->disk.channel.devices[f->packet_unit].block;
    packet_fill.callbacks++;
    CHECK(f->phase_index==1 && f->pos && f->pos<packet_fill.count*2048);
    fs_lock_take(&c->lock);
    CHECK(packet_cached_blocks(c,d)==packet_fill.count);
    for (unsigned i=0;i<cache_hash_buckets(c);i++)
        for (struct cache_block *b=*cache_hash_bucket(c,i);b;b=b->hash_next) if (b->dev==d) {
            CHECK(b->busy && b->sector_size==2048 && b->capacity==2048);
            CHECK(packet_fill.captured<32);
            if (packet_fill.captured<32) packet_fill.reserved[packet_fill.captured++]=b;
        }
    fs_lock_drop(&c->lock);
    uint8_t sector[2048]; memset(sector,0xa5,sizeof(sector));
    CHECK(cache_peek(c,d,7,sector)==-FS_EAGAIN);
    for (unsigned i=0;i<sizeof(sector);i++) if (sector[i]!=0xa5) { CHECK(!"busy fill published"); break; }
    if (packet_fill.mode==2 || packet_fill.mode==4) d->media_generation++;
    if (packet_fill.mode==3 || packet_fill.mode==5) cache_invalidate(c,d,false);
}
/* fx-cdread: READ(10) addresses on a medium of the size of the T23 StarCraft
 * disc (320,814 blocks, boot 63) and on the largest one READ CAPACITY can
 * describe. Bytes 2-5 of the CDB carry the whole 32-bit LBA (MMC-3 6.1.15 /
 * SFF-8020i READ(10)), bytes 7-8 the block count; each returned block names
 * its own LBA, so a truncated or reused address shows as a wrong block. A
 * range past READ CAPACITY, and any read after a medium change, issue no
 * packet. */
static void test_packet_large_lba(void)
{
    static struct packet_fake f; static uint8_t data[65536+2];
    const uint32_t sizes[2]={320814u,0xffffffffu};
    for (unsigned m=0;m<2;m++) {
        packet_fresh(&f,12); f.disk.channel.ops=&packet_burst_ops; f.responses=true;
        f.synthetic_blocks=sizes[m];
        struct ata_device *d=&f.disk.channel.devices[1];
        CHECK(!atapi_ready(d) && d->media==ATAPI_READY && d->block.capacity==sizes[m]);
        const uint32_t cap=sizes[m];
        const uint32_t at[]={0,16,0xffff-3,0x10000,0x1ffff-1,0x20000,175536,175537,190536,0x3ffff-5,0x40000,cap-32,cap-1,
                             0xffffff-7,0x1000000,0x7fffffff-1,0x80000000u,0xfffffffeu-31};
        for (unsigned i=0;i<sizeof(at)/sizeof(at[0]);i++) {
            if (at[i]>=cap) continue;
            uint32_t n=cap-at[i]<32 ? cap-at[i] : (i&1 ? 32u : 17u);
            unsigned issued=f.packets; memset(data,0xa5,sizeof(data));
            CHECK(!d->block.read(&d->block,at[i],n,data+1));
            CHECK(f.packets==issued+1 && f.cdb[0]==0x28 && !f.cdb[1] && !f.cdb[6] && !f.cdb[9]);
            CHECK(((uint32_t)f.cdb[2]<<24|(uint32_t)f.cdb[3]<<16|(uint32_t)f.cdb[4]<<8|f.cdb[5])==at[i]);
            CHECK(((uint32_t)f.cdb[7]<<8|f.cdb[8])==n && data[0]==0xa5 && data[1+n*2048]==0xa5);
            for (unsigned j=0;j<n*2048;j++) if (data[1+j]!=packet_lba_byte(at[i]+j/2048,j%2048)) { CHECK(!"large LBA block"); break; }
        }
        unsigned issued=f.packets;
        CHECK(d->block.read(&d->block,cap-1,2,data+1)==-FS_EINVAL && f.packets==issued);
        CHECK(d->block.read(&d->block,cap,1,data+1)==-FS_EINVAL && f.packets==issued);
        /* The packet boundary itself refuses an LBA it cannot encode. */
        CHECK(d->block.request_read(&d->block,(uint64_t)UINT32_MAX+1,1,data+1)!=0 && f.packets==issued);
        /* Medium removed (MMC-3 02/3A at TEST UNIT READY): new generation,
         * capacity 0; the old generation's reads never reach the drive. */
        uint32_t generation=d->block.media_generation;
        f.no_medium=true;
        CHECK(atapi_ready(d)==-FS_EIO && d->block.media_generation!=generation && !d->block.capacity);
        issued=f.packets; memset(data,0xa5,sizeof(data));
        CHECK(d->block.read(&d->block,175537,1,data+1)!=0 && f.packets==issued);
        CHECK(data[1]==0xa5 && data[2048]==0xa5);
    }
    puts("PASS fx-cdread ATAPI READ(10) LBA bytes 2-5 at 2^16/2^17/2^18/2^24/2^31 and disc ends, refusal past capacity and after removal");
}
static void test_packet_cache_fills(void)
{
    /* First prove 64 KiB read-ahead really issues one 32-sector command,
     * then fail it after phase one. Also invalidate both run and single-
     * sector (2048-byte) fills by media generation and by cache epoch. */
    for (unsigned mode=0;mode<6;mode++) {
        struct packet_fake f; packet_fresh(&f,12);
        f.disk.channel.ops=&packet_burst_ops; f.responses=true;
        struct ata_device *d=&f.disk.channel.devices[1];
        CHECK(!atapi_ready(d));
        struct block_cache c; CHECK(!cache_init(&c,2u*1024*1024));
        CHECK(!cache_attach(&c,&d->block) && c.slots[1]/2>=32);
        unsigned count=mode<2 ? 32 : mode<4 ? 2 : 1;
        memset(&packet_fill,0,sizeof(packet_fill));
        packet_fill.cache=&c; packet_fill.mode=mode; packet_fill.count=count;
        f.read_phase_bytes=count==32 ? 32766 : 2048;
        if (mode) f.phase_complete=packet_fill_phase;
        /* fx-ataerr round 2: the drive names the failing block (VALID,
         * information field): block 22, the first one the second DRQ phase
         * would have completed. */
        if (mode==1) { f.fail_after_phase=1; f.sense_key=3; f.asc=0x11; f.sense_info_valid=true; f.sense_info=7+15; }
        uint32_t gen=d->block.media_generation, epoch=c.device_epoch;
        unsigned issued=f.packets; uint64_t blocks=d->read_blocks;
        uint8_t demand[2048+2]; memset(demand,0xa5,sizeof(demand));
        /* fx-ataerr round 2: the run is a failfast read-ahead; after its
         * MEDIUM ERROR (mode 1) the blocks before the failing one complete
         * (sr_done) and are cached, so the demanded block is a hit and the
         * call succeeds; a medium change or an invalidation (modes 2-5)
         * still fails it without another read. */
        CHECK(cache_read_ahead(&c,&d->block,7,count,demand+1)==(mode>=2 ? -FS_EIO : 0));
        CHECK(demand[0]==0xa5 && demand[2049]==0xa5);
        if (mode==1) {
            CHECK(packet_fill.callbacks==1 && packet_fill.captured==count && !c.fills);
            CHECK(f.packets==issued+2 && f.phase_errors==1 && f.failed_at==32766 && d->read_blocks==blocks+15);
            for (unsigned i=0;i<2048;i++) if (demand[i+1]!=packet_data_byte(i)) { CHECK(!"demand after read-ahead"); break; }
            uint8_t sector[2048];
            for (unsigned block=0;block<15;block++) {
                CHECK(!cache_peek(&c,&d->block,7+block,sector));
                for (unsigned i=0;i<2048;i++) if (sector[i]!=packet_data_byte(block*2048+i)) { CHECK(!"partial run data"); break; }
            }
            /* The 64-block fixture disc: block 22 lies in the last 75 blocks,
             * sr's run-out rule makes it the capacity. */
            CHECK(d->block.capacity==22 && cache_peek(&c,&d->block,22,sector)!=0);
        } else if (!mode) {
            CHECK(f.host_limit==0xfffe && f.cdb[8]==32 && f.phase_count==3);
            CHECK(f.packets==issued+1 && d->read_blocks==blocks+32);
            for (unsigned i=0;i<2048;i++) CHECK(demand[i+1]==packet_data_byte(i));
            uint8_t sector[2048];
            for (unsigned block=0;block<32;block++) {
                CHECK(!cache_peek(&c,&d->block,7+block,sector));
                for (unsigned i=0;i<2048;i++) if (sector[i]!=packet_data_byte(block*2048+i)) { CHECK(!"cached run data"); break; }
            }
        } else {
            CHECK(packet_fill.callbacks==1 && packet_fill.captured==count && !c.fills);
            CHECK(f.packets==issued+(mode==1 ? 2u : 1u));
            if (mode==1) CHECK(f.phase_errors==1 && f.failed_at==32766 && d->read_blocks==blocks);
            CHECK(d->block.media_generation==gen+((mode==2 || mode==4) ? 1u : 0u));
            CHECK((c.device_epoch!=epoch)==(mode==3 || mode==5));
            for (unsigned i=0;i<sizeof(demand);i++) if (demand[i]!=0xa5) { CHECK(!"failed demand changed"); break; }
            fs_lock_take(&c.lock); CHECK(!packet_cached_blocks(&c,&d->block));
            for (unsigned bucket=0;bucket<cache_hash_buckets(&c);bucket++)
                for (struct cache_block *b=*cache_hash_bucket(&c,bucket);b;b=b->hash_next)
                    for (unsigned i=0;i<packet_fill.captured;i++) CHECK(b!=packet_fill.reserved[i]);
            fs_lock_drop(&c.lock);
            for (unsigned i=0;i<packet_fill.captured;i++) {
                struct cache_block *b=packet_fill.reserved[i];
                CHECK(!b->dev && !b->hash_next && !b->busy && !b->dirty && !b->pins);
            }
            uint8_t sector[2048]; memset(sector,0xa5,sizeof(sector));
            for (unsigned block=0;block<count;block++) CHECK(cache_peek(&c,&d->block,7+block,sector)==-FS_EAGAIN);
            for (unsigned i=0;i<sizeof(sector);i++) if (sector[i]!=0xa5) { CHECK(!"failed cache data published"); break; }
            /* New/current generation must perform fresh I/O, then cache it. */
            issued=f.packets;
            CHECK(!cache_read_ahead(&c,&d->block,7,count,demand+1) && f.packets==issued+1);
            CHECK(demand[0]==0xa5 && demand[2049]==0xa5);
            for (unsigned i=0;i<2048;i++) CHECK(demand[i+1]==packet_data_byte(i));
        }
        CHECK(!d->block.quarantined && !f.disk.channel.stopped);
        uint8_t peer[512]; CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
        cache_destroy(&c);
    }
    memset(&packet_fill,0,sizeof(packet_fill));
    puts("PASS fx-hlis5 optical cache fills: 64 KiB/three DRQs, post-DRQ error, demand untouched, reservations unhashed, media/epoch invalidation of 2048-byte and run fills, fresh retry");
}
static struct storage optical_store;
static unsigned tur_checked,tur_unreserved;
static void tur_reservation_check(void)
{
    tur_checked++;
    uint32_t held=optical_store.vfs.active|optical_store.vfs.reserved|optical_store.vfs.mutating;
    if (!held) tur_unreserved++;
}
static struct vfs_table optical_handles;
static void iso_both32(uint8_t *p, uint32_t n)
{
    fs_wr32(p,n); packet_be32_put(p+4,n);
}
static unsigned iso_entry(uint8_t *p, unsigned lba, const char *name, unsigned n, unsigned bytes)
{
    unsigned len=33+n+!(n&1);
    p[0]=len; iso_both32(p+2,lba); iso_both32(p+10,bytes);
    p[25]=n==1 ? 2 : 0; p[28]=p[31]=1; p[32]=n; memcpy(p+33,name,n);
    return len;
}
/* A PVD, terminator and two directory sectors. File bytes come from the
 * packet model's absolute-LBA pattern, including the four-byte header. */
static void test_optical_headers(void)
{
    struct packet_fake f; packet_fresh(&f,12);
    struct ata_device *d=&f.disk.channel.devices[1];
    static uint8_t iso[4][2048];
    uint8_t *p=iso[0];
    f.responses=true; f.synthetic_blocks=5120; f.iso_headers=iso;
    p[0]=1; memcpy(p+1,"CD001",5); p[6]=p[881]=1;
    iso_both32(p+80,f.synthetic_blocks); p[120]=p[123]=p[124]=p[127]=1;
    p[129]=p[130]=8; iso_entry(p+156,18,"\0",1,4096);
    iso[1][0]=255; memcpy(iso[1]+1,"CD001",5); iso[1][6]=1;
    unsigned at=iso_entry(iso[2],18,"\0",1,4096);
    at+=iso_entry(iso[2]+at,18,"\1",1,4096);
    for (unsigned i=0;i<70;i++) {
        char name[16]; snprintf(name,sizeof(name),"F%02u.WAV;1",i);
        if (i==35) at=0;
        at+=iso_entry(iso[2+i/35]+at,32+48*i,name,9,65536); CHECK(at<=2048);
    }
    /* Disjoint 1 MiB extents give each access pattern a cold start. */
    enum { seq_lba=3456, scatter_lba=seq_lba+512, map_lba=scatter_lba+512 };
    const char *files[]={"SEQ.BIN;1","RND.BIN;1","MAP.BIN;1"};
    for (unsigned i=0;i<ARRAY_SIZE(files);i++) {
        at+=iso_entry(iso[3]+at,seq_lba+512*i,files[i],9,1u<<20);
        CHECK(at<=2048);
    }
    CHECK(!storage_setup(&optical_store,2u<<20));
    CHECK(!optical_bind(&optical_store,1,d)); optical_service(&optical_store,0);
    CHECK(optical_store.optical[1].mounted);
    CHECK(!vfs_table_init(&optical_store.vfs,&optical_handles,2));
    unsigned warm=0, issued=f.packets;
    tur_checked=0; f.tur_check=tur_reservation_check;
    for (unsigned i=0;i<70;i++) {
        char name[20]; snprintf(name,sizeof(name),"D:/F%02u.WAV",i);
        int h=vfs_open(&optical_handles,name,VFS_READ,VFS_DENY_NONE,0);
        CHECK(h>=0); if (h<0) break;
        CHECK(f.directory_reads==2);
        for (unsigned j=0;j<2;j++) {
            unsigned before=f.packets; uint64_t pos; size_t done; uint8_t buf[4];
            if (j) {
                /* The transport can be occupied throughout a warm hit. */
                kmutex_lock(&d->channel->mutex);
                CHECK(!vfs_seek(&optical_handles,h,0,VFS_SEEK_SET,&pos));
            }
            CHECK(!vfs_read(&optical_handles,h,buf,sizeof(buf),&done) && done==4);
            CHECK(packet_be32(buf)==32+48*i);
            if (j) {
                kmutex_unlock(&d->channel->mutex);
                warm+=f.packets-before;
            }
        }
        CHECK(!vfs_close(&optical_handles,h));
    }
    printf("optical headers: packets=%u tur=%u dir_blocks=%u data_reads=%u data_blocks=%u warm_packets=%u\n",
           f.packets-issued,tur_checked,f.directory_reads,f.data_reads,f.data_blocks,warm);
    CHECK(!tur_checked && !warm && f.data_reads==70 && f.data_blocks==70 && f.directory_reads==2);
    CHECK(optical_store.optical[1].view_builds==1);
    /* A busy peer gets one interval of priority, then the poll takes a
     * normal channel turn even when requests are queued continuously. */
    issued=f.packets;
    struct blk_queue *q=&d->channel->requests;
    q->requests++;
    optical_service(&optical_store,1000);
    CHECK(f.packets==issued && !d->channel->mutex.owner && d->channel->poll_deferred==1);
    optical_service(&optical_store,1900);
    CHECK(f.packets==issued && d->channel->poll_deferred==2 && !d->channel->poll_forced);
    optical_service(&optical_store,2000);
    CHECK(f.packets==issued+1 && tur_checked==1 && f.cdb[0]==0 && d->channel->poll_forced==1);
    optical_service(&optical_store,2900);
    CHECK(f.packets==issued+1 && d->channel->poll_deferred==2);
    optical_service(&optical_store,3000);
    CHECK(f.packets==issued+1 && d->channel->poll_deferred==3);
    q->requests--;
    optical_service(&optical_store,3100);
    CHECK(f.packets==issued+2 && tur_checked==2 && f.cdb[0]==0 && d->channel->poll_forced==1);
    int h=vfs_open(&optical_handles,"D:/F00.WAV",VFS_READ,VFS_DENY_NONE,0);
    int peer=vfs_open(&optical_handles,"D:/F01.WAV",VFS_READ,VFS_DENY_NONE,0);
    uint8_t sector[PAGE_SIZE]; size_t done; uint64_t pos;
    CHECK(h>=0 && !vfs_seek(&optical_handles,h,2048,VFS_SEEK_SET,&pos));
    CHECK(peer>=0 && !vfs_seek(&optical_handles,peer,2048,VFS_SEEK_SET,&pos));
    const unsigned growth[]={2,0,8};
    for(unsigned i=0;i<3;i++) for(unsigned j=0;j<2;j++) {
        unsigned before=f.data_blocks;
        CHECK(!vfs_read(&optical_handles,j ? peer : h,sector,2048,&done) && done==2048);
        CHECK(packet_be32(sector)==33+48*j+i && f.data_blocks==before+growth[i]);
    }
    CHECK(!vfs_close(&optical_handles,peer));
    unsigned before=f.data_blocks;
    CHECK(!vfs_seek(&optical_handles,h,24*2048,VFS_SEEK_SET,&pos));
    CHECK(!vfs_read(&optical_handles,h,sector,4,&done) && done==4 && packet_be32(sector)==56);
    CHECK(f.data_blocks==before+1 && !vfs_close(&optical_handles,h));
    /* A 4 KiB header is also the first read of a sequential stream. */
    h=vfs_open(&optical_handles,"D:/SEQ.BIN",VFS_READ,VFS_DENY_NONE,0);
    CHECK(h>=0);
    issued=f.data_reads; before=f.data_blocks;
    for (unsigned i=0;i<256;i++) {
        CHECK(!vfs_read(&optical_handles,h,sector,PAGE_SIZE,&done) && done==PAGE_SIZE);
        CHECK(packet_be32(sector)==seq_lba+2*i && packet_be32(sector+2048)==seq_lba+2*i+1);
        if (!i) {
            printf("optical 4 KiB header: commands=%u blocks=%u\n",f.data_reads-issued,f.data_blocks-before);
            CHECK(f.data_reads==issued+1 && f.data_blocks==before+2);
        }
    }
    printf("optical 1 MiB sequential: commands=%u blocks=%u\n",f.data_reads-issued,f.data_blocks-before);
    CHECK(f.data_reads-issued<=19 && f.data_blocks-before==512);
    CHECK(!vfs_close(&optical_handles,h));
    h=vfs_open(&optical_handles,"D:/RND.BIN",VFS_READ,VFS_DENY_NONE,0);
    CHECK(h>=0);
    issued=f.data_reads; before=f.data_blocks;
    unsigned largest=0;
    for (unsigned i=0;i<64;i++) {
        unsigned page=(17+73*i)%256, start=f.data_blocks;
        CHECK(!vfs_seek(&optical_handles,h,page*PAGE_SIZE,VFS_SEEK_SET,&pos));
        CHECK(!vfs_read(&optical_handles,h,sector,PAGE_SIZE,&done) && done==PAGE_SIZE);
        CHECK(packet_be32(sector)==scatter_lba+2*page && packet_be32(sector+2048)==scatter_lba+2*page+1);
        if (f.data_blocks-start>largest) largest=f.data_blocks-start;
    }
    printf("optical scattered: commands=%u blocks=%u max_blocks=%u\n",f.data_reads-issued,f.data_blocks-before,largest);
    CHECK(largest<=2 && f.data_blocks-before==128); /* 64 distinct pages */
    CHECK(!vfs_close(&optical_handles,h));
    /* backing_window refills a 64 KiB-aligned run. Test it cold and
     * after a separate page read immediately before the final window.
     * EOF prevents extra read-ahead from hiding a shifted transfer. */
    static uint8_t window[BLKDEV_READ_BYTES];
    h=vfs_open(&optical_handles,"D:/MAP.BIN",VFS_READ,VFS_DENY_NONE,0);
    CHECK(h>=0);
    for (unsigned i=0;i<2;i++) {
        unsigned offset=i ? (1u<<20)-sizeof(window) : sizeof(window);
        if (i) {
            CHECK(!vfs_seek(&optical_handles,h,offset-PAGE_SIZE,VFS_SEEK_SET,&pos));
            CHECK(!vfs_read(&optical_handles,h,sector,PAGE_SIZE,&done) && done==PAGE_SIZE);
            CHECK(packet_be32(sector)==map_lba+offset/2048-2);
        }
        CHECK(!vfs_seek(&optical_handles,h,offset,VFS_SEEK_SET,&pos));
        issued=f.data_reads; before=f.data_blocks;
        CHECK(!vfs_read(&optical_handles,h,window,sizeof(window),&done) && done==sizeof(window));
        for (unsigned j=0;j<32;j++) CHECK(packet_be32(window+j*2048)==map_lba+offset/2048+j);
        printf("optical 64 KiB offset=%u: commands=%u blocks=%u lba=%u\n",
               offset,f.data_reads-issued,f.data_blocks-before,packet_be32(f.cdb+2));
        CHECK(f.data_reads==issued+1 && f.data_blocks==before+32 &&
              f.cdb[0]==0x28 && packet_be32(f.cdb+2)==map_lba+offset/2048);
    }
    CHECK(!vfs_close(&optical_handles,h));
    /* Refresh reader 0 on a cache hit, then introduce reader 4. Reader
     * 1 alone loses its prediction and must grow again from two blocks. */
    int streams[5];
    for (unsigned i=0;i<5;i++) {
        char name[20]; snprintf(name,sizeof(name),"D:/F%02u.WAV",3+i);
        streams[i]=vfs_open(&optical_handles,name,VFS_READ,VFS_DENY_NONE,0);
        CHECK(streams[i]>=0 && !vfs_seek(&optical_handles,streams[i],2048,VFS_SEEK_SET,&pos));
    }
    const unsigned order[]={0,1,2,3,0,4,0,1,1}, blocks[]={2,2,2,2,0,2,8,0,4};
    for (unsigned i=0;i<ARRAY_SIZE(order);i++) {
        before=f.data_blocks;
        CHECK(!vfs_read(&optical_handles,streams[order[i]],sector,2048,&done) && done==2048);
        CHECK(f.data_blocks==before+blocks[i]);
    }
    for (unsigned i=0;i<5;i++) CHECK(!vfs_close(&optical_handles,streams[i]));
    /* fx-gtaload review r3 Low 1: while a program disables media change
     * notification (IOCTL_STORAGE_MCN_CONTROL) the poll skips the slot and
     * issues nothing, so the mount check is the base's TEST UNIT READY: a
     * disc swapped behind the drive fails the next cached read and advances
     * the generation instead of serving the old disc's data (NT CDFS
     * CdVerifyVcb). Re-enabled notification restores passive warm hits.
     * Without the check (published state only) the read returns the old
     * disc's bytes and the generation stays. */
    CHECK(media_cd_file_devctl && media_cd_description_close);
    if (media_cd_file_devctl && media_cd_description_close) {
        struct file_description mcn={0};
        struct ciuki_media_cd_tray r={.version=1,.size=sizeof(r),.slot=1,.action=1};
        h=vfs_open(&optical_handles,"D:/F00.WAV",VFS_READ,VFS_DENY_NONE,0);
        CHECK(h>=0 && !vfs_read(&optical_handles,h,sector,4,&done) && done==4 && packet_be32(sector)==32);
        memcpy(cd_user+256,&r,sizeof(r));
        CHECK(!media_cd_file_devctl(&mcn,&optical_store,MEDIA_CD_MCN,CD_USER_BASE+256,sizeof(r)) && d->mcn_off);
        uint32_t generation=d->block.media_generation;
        f.attentions=1; issued=f.packets;
        optical_service(&optical_store,10000); optical_service(&optical_store,20000);
        CHECK(f.packets==issued && f.attentions==1);
        int e=vfs_read(&optical_handles,h,sector,4,&done); /* bytes 4-7: a cache hit */
        printf("optical mcn swap: read=%d generation=%u->%u packets=%u\n",
               e,generation,d->block.media_generation,f.packets-issued);
        CHECK(e==-FS_EIO && d->block.media_generation!=generation && !f.attentions);
        vfs_close(&optical_handles,h);
        media_cd_description_close(&mcn); CHECK(!d->mcn_off);
        /* The next poll publishes the new disc; its warm hits issue no TUR. */
        optical_service(&optical_store,30000); optical_service(&optical_store,40000);
        CHECK(optical_store.optical[1].mounted);
        h=vfs_open(&optical_handles,"D:/F01.WAV",VFS_READ,VFS_DENY_NONE,0);
        CHECK(h>=0 && !vfs_read(&optical_handles,h,sector,4,&done) && done==4 && packet_be32(sector)==80);
        unsigned tur=tur_checked; issued=f.packets;
        CHECK(!vfs_seek(&optical_handles,h,0,VFS_SEEK_SET,&pos));
        CHECK(!vfs_read(&optical_handles,h,sector,4,&done) && done==4 && packet_be32(sector)==80);
        CHECK(f.packets==issued && tur_checked==tur);
        CHECK(!vfs_close(&optical_handles,h));
    }
    vfs_table_destroy(&optical_handles); storage_destroy(&optical_store);
    /* A fresh binding on this channel inherits no overdue poll. */
    CHECK(!storage_setup(&optical_store,2u<<20));
    CHECK(!optical_bind(&optical_store,1,d));
    unsigned forced=d->channel->poll_forced, tur=tur_checked;
    optical_service(&optical_store,5000);
    CHECK(tur_checked==tur+1 && optical_store.optical_bindings[1].next_poll==6000);
    CHECK(d->channel->poll_forced==forced);
    storage_destroy(&optical_store);
}
static void check_eject_unmounted(void)
{
    for (unsigned slot=0;slot<STORAGE_DISKS;slot++) CHECK(!optical_store.optical[slot].mounted);
    for (unsigned drive=3;drive<26;drive++) CHECK(!optical_store.vfs.ro_volumes[drive]);
}
/* fx-ejectui: the tray command runs after the detach and outside every
 * drive reservation; a metadata call on the letter meanwhile is answered at
 * once (not ready), and the generation being ejected stays attempted, so
 * the readiness poll cannot publish the disc again while the tray opens. */
static unsigned eject_unreserved, eject_answered, eject_fenced;
static uint32_t eject_generation; static unsigned eject_slot;
static void check_eject_unreserved(void)
{
    check_eject_unmounted();
    uint32_t held=optical_store.vfs.active|optical_store.vfs.reserved|optical_store.vfs.mutating;
    if (held) return;
    eject_unreserved++;
    eject_fenced+=optical_store.optical_bindings[eject_slot].attempted_generation==eject_generation;
    struct vfs_table probe;
    if (vfs_table_init(&optical_store.vfs,&probe,2)) return;
    eject_answered+=vfs_open(&probe,"D:/README.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENXIO;
    vfs_table_destroy(&probe);
}
static void test_optical_lifecycle(void)
{
    test_optical_headers();
    FILE *image=fopen("build/host/optical/fixture-0.iso","rb");
    CHECK(image); if (!image) return;
    CHECK(!fseek(image,0,SEEK_END)); long size=ftell(image); CHECK(size>0 && !(size%2048));
    for (unsigned unit=0;unit<2;unit++) {
        struct packet_fake f; packet_fresh(&f,12);
        struct ata_channel *c=&f.disk.channel;
        /* Repeat discovery on a secondary master as well as the fixture's
         * secondary slave. The other unit remains a real ATA peer. */
        c->irq=15;
        c->index=1;
        if (!unit) {
            struct ata_device peer=c->devices[0];
            memset(&c->devices[0],0,sizeof(c->devices[0]));
            c->devices[0].channel=c; c->devices[0].present=c->devices[0].atapi=true;
            c->devices[0].block.ctx=&c->devices[0];
            c->devices[1]=peer; c->devices[1].unit=1; c->devices[1].block.ctx=&c->devices[1];
            f.packet_unit=0; f.packet_selected=false;
            kmutex_lock(&c->mutex); CHECK(!identify_packet(&c->devices[0])); kmutex_unlock(&c->mutex);
        }
        struct ata_device *d=&c->devices[unit]; unsigned slot=2+unit;
        f.responses=true; f.image=image; f.image_blocks=(uint32_t)(size/2048); f.no_medium=true;
        CHECK(!storage_setup(&optical_store,32768));
        CHECK(!optical_bind(&optical_store,slot,d));
        captured_logs[0]=0; capture_logs=true;
        optical_service(&optical_store,0);
        CHECK(d->media==ATAPI_NO_MEDIUM && !optical_store.optical[slot].mounted && !vfs_drive_present(&optical_store.vfs,3));
        /* fx-emptydrive: the empty drive owns D: from its first pass, after
         * the hard-disk letters; paths on it are not ready, not missing. */
        CHECK(optical_store.optical_bindings[slot].drive==3 && vfs_drive_slot(&optical_store.vfs,3)==VFS_SLOT_OPTICAL);
        CHECK(vfs_letter_taken(&optical_store.vfs,3) && optical_store.next_drive==4);
        CHECK(strstr(captured_logs,"stage=letter drive=D result=0") && strstr(captured_logs,"drive=D mode=ro") && strstr(captured_logs,"reason=no_medium"));
        capture_logs=false;
        {
            struct vfs_table probe; CHECK(!vfs_table_init(&optical_store.vfs,&probe,2));
            CHECK(vfs_open(&probe,"D:/README.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENXIO);
            CHECK(vfs_open(&probe,"E:/README.TXT",VFS_READ,VFS_DENY_NONE,0)==-FS_ENOENT);
            vfs_table_destroy(&probe);
        }
        unsigned issued=f.packets; optical_service(&optical_store,999); CHECK(f.packets==issued);
        f.no_medium=false; f.attentions=1;
        optical_service(&optical_store,1000);
        CHECK(optical_store.optical[slot].mounted && vfs_drive_present(&optical_store.vfs,3));
        CHECK(!vfs_table_init(&optical_store.vfs,&optical_handles,2));
        int h=vfs_open(&optical_handles,"D:/Caf\xc3\xa9/Gr\xc3\xbc\xc3\x9f" "e.txt",VFS_READ,VFS_DENY_NONE,0);
        CHECK(h>=0); uint8_t bytes[80]; size_t count=0;
        CHECK(!vfs_read(&optical_handles,h,bytes,sizeof(bytes),&count));
        static const char text[]="Ciuki: caff\xc3\xa8, Gr\xc3\xbc\xc3\x9f" "e.\n";
        CHECK(count==sizeof(text)-1 && !memcmp(bytes,text,count));
        CHECK(vfs_open(&optical_handles,"D:/README.TXT",VFS_WRITE,VFS_DENY_NONE,0)==-FS_EROFS);
        CHECK(optical_eject(&optical_store,3,d->block.media_generation-1)==-FS_EIO);
        CHECK(optical_eject(&optical_store,3,d->block.media_generation)==-FS_EBUSY);
        uint32_t generation=d->block.media_generation;
        /* fx-syswait: the 1 s readiness packet holds no reservation of D:
         * (a reader on the disc is never queued behind it), on a steady
         * poll as on the poll that finds the disc gone. */
        tur_unreserved=tur_checked=0; f.tur_check=tur_reservation_check;
        f.no_medium=true; optical_service(&optical_store,2000);
        CHECK(tur_checked>=1 && tur_unreserved==tur_checked); f.tur_check=0;
        CHECK(!vfs_drive_present(&optical_store.vfs,3) && !optical_store.optical[slot].mounted && d->block.media_generation>generation);
        CHECK(optical_store.optical_bindings[slot].drive==3 && vfs_drive_slot(&optical_store.vfs,3)==VFS_SLOT_OPTICAL); /* kept */
        CHECK(vfs_read(&optical_handles,h,bytes,1,&count)==-FS_EIO && !count);
        f.no_medium=false; optical_service(&optical_store,3000);
        CHECK(vfs_drive_present(&optical_store.vfs,3));
        CHECK(vfs_read(&optical_handles,h,bytes,1,&count)==-FS_EIO && !count);
        CHECK(!vfs_close(&optical_handles,h));
        /* fx-ejectui: a refused tray command (MEDIUM REMOVAL PREVENTED)
         * leaves the disc unmounted and lets the next readiness pass
         * publish it again at its letter. */
        f.eject_refused=true;
        CHECK(optical_eject(&optical_store,3,d->block.media_generation)<0 && !vfs_drive_present(&optical_store.vfs,3));
        f.eject_refused=false;
        CHECK(!optical_store.optical_bindings[slot].attempted_generation && !optical_store.optical[slot].mounted);
        optical_store.optical_bindings[slot].next_poll=0; optical_service(&optical_store,3000);
        CHECK(vfs_drive_present(&optical_store.vfs,3) && optical_store.vfs.ro_volumes[3]==&optical_store.optical[slot]);
        eject_unreserved=eject_answered=eject_fenced=0; eject_slot=slot; eject_generation=d->block.media_generation;
        f.eject_check=check_eject_unreserved;
        CHECK(!optical_eject(&optical_store,3,d->block.media_generation) && !vfs_drive_present(&optical_store.vfs,3));
        f.eject_check=0;
        CHECK(eject_unreserved==1 && eject_answered==1 && eject_fenced==1);
        CHECK(!optical_store.optical_bindings[slot].attempted_generation && d->block.media_generation>eject_generation);
        CHECK(vfs_drive_slot(&optical_store.vfs,3)==VFS_SLOT_OPTICAL); /* the letter outlives the eject */
        struct fs_ro_volume occupied={.mounted=true,.cache=&optical_store.cache};
        optical_store.vfs.ro_volumes[3]=&occupied;
        f.no_medium=false; optical_service(&optical_store,4000);
        CHECK(vfs_drive_present(&optical_store.vfs,4) && optical_store.vfs.ro_volumes[4]==&optical_store.optical[slot]);
        f.no_medium=true; optical_service(&optical_store,5000);
        CHECK(!vfs_drive_present(&optical_store.vfs,4));
        f.no_medium=false; f.bad_iso=true; optical_service(&optical_store,6000);
        CHECK(!optical_store.optical[slot].mounted && optical_store.optical_bindings[slot].result<0 && !d->block.quarantined);
        issued=f.packets; optical_service(&optical_store,7000);
        CHECK(f.packets==issued+1); /* readiness only, no repeated ISO mount */
        optical_store.vfs.ro_volumes[3]=0;
        CHECK(!d->media_writes && !d->block.write && !d->block.flush && !d->dma_enabled && !c->stopped);
        vfs_table_destroy(&optical_handles); storage_destroy(&optical_store);
    }
    /* fx-emptydrive: hard-disk volumes C:, D: and E: (next_drive 5): the
     * empty CD-ROM drive takes F:, and a disc inserted later mounts there. */
    {
        struct packet_fake f; packet_fresh(&f,12);
        struct ata_device *d=&f.disk.channel.devices[1];
        f.responses=true; f.image=image; f.image_blocks=(uint32_t)(size/2048); f.no_medium=true;
        CHECK(!storage_setup(&optical_store,32768));
        optical_store.next_drive=5;
        CHECK(!optical_bind(&optical_store,1,d));
        optical_service(&optical_store,0);
        CHECK(optical_store.optical_bindings[1].drive==5 && optical_store.next_drive==6 && vfs_drive_slot(&optical_store.vfs,5)==VFS_SLOT_OPTICAL);
        f.no_medium=false; f.attentions=1; optical_service(&optical_store,1000);
        CHECK(optical_store.vfs.ro_volumes[5]==&optical_store.optical[1] && !vfs_drive_present(&optical_store.vfs,3));
        /* fx-syswait: a steady poll of a mounted disc: unreserved packet, mount kept. */
        tur_unreserved=tur_checked=0; f.tur_check=tur_reservation_check;
        unsigned before=f.packets; optical_service(&optical_store,2000);
        CHECK(tur_checked==1 && tur_unreserved==1 && f.packets==before+1 && optical_store.vfs.ro_volumes[5]==&optical_store.optical[1]);
        f.tur_check=0;
        storage_destroy(&optical_store);
    }
    fclose(image);
    puts("PASS optical lifecycle: secondary master/slave, empty boot, 1s insertion polling, reset attention, Joliet reads, EROFS, busy/stale eject, removal/stale handles, reinsertion, zero writes/PIO, readiness polls outside the drive reservation (fx-syswait); fx-ejectui: tray command after the detach and outside the reservation (D: not ready at once, generation fenced), refused tray re-publishes the disc");
    puts("PASS fx-emptydrive optical letters: empty drive owns D: (after C:) or F: (after three hard-disk letters) from its first pass, record names it, D: paths not ready (FS_ENXIO), letter kept after removal and eject, disc mounts at the owned letter");
}

/* f5-12B2: CD-audio packet paths (optical_cd.c) on the same packet fake:
 * TOC cache and track typing, page 2Ah capability bits, READ CD CDB and
 * data, range refusals before any packet, PLAY AUDIO MSF / PAUSE / READ
 * SUB-CHANNEL, injected sense, audio-only readiness without a mount. */
static void cd_mixed_toc(struct packet_fake *f)
{
    f->toc_count=3; f->toc_leadout=9000;
    f->toc_control[0]=4; f->toc_start[0]=0;      /* data track 1 */
    f->toc_control[1]=0; f->toc_start[1]=1000;   /* audio track 2 */
    f->toc_control[2]=2; f->toc_start[2]=5000;   /* audio track 3, copy permitted */
}
static void cd_caps_all(struct packet_fake *f)
{ memset(f->caps,0,sizeof(f->caps)); f->caps[4]=0x01; f->caps[5]=0x03; f->caps[6]=0x29; f->caps[7]=0x01; f->caps[10]=1; f->caps[11]=0; }
static void test_cd_audio(void)
{
    struct packet_fake f; static uint8_t audio[27*2352];
    uint8_t status,track,index; uint32_t absolute,relative;
    /* Conversions (MMC-3 4.2): LBA 0 is 00:02:00, 1000 is 00:15:25, 5150 is 01:10:50. */
    uint8_t msf[3]; atapi_lba_to_msf(0,msf); CHECK(msf[0]==0 && msf[1]==2 && msf[2]==0);
    atapi_lba_to_msf(1000,msf); CHECK(msf[0]==0 && msf[1]==15 && msf[2]==25 && atapi_msf_to_lba(msf)==1000);
    atapi_lba_to_msf(5150,msf); CHECK(msf[0]==1 && msf[1]==10 && msf[2]==50 && atapi_msf_to_lba(msf)==5150);
    atapi_lba_to_msf(333000,msf); CHECK(msf[0]==74 && msf[1]==2 && msf[2]==0);

    /* Data-only disc (the F4 default): ready as before, CD audio refused
     * before any packet, capabilities fetched once. */
    packet_fresh(&f,12); f.responses=true; cd_caps_all(&f);
    struct ata_device *d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY && f.packets==5 && f.toc_packets==1);
    CHECK(d->toc.valid && d->toc.count==1 && !d->toc.first_audio && !d->toc.audio_only && d->toc.leadout==64 && !d->audio_only);
    unsigned issued=f.packets;
    CHECK(atapi_cd_read_audio(d,d->block.media_generation,0,1,audio)==-FS_EINVAL && f.packets==issued);
    CHECK(atapi_cd_play(d,d->block.media_generation,0,10)==-FS_EINVAL && f.packets==issued);
    CHECK(atapi_cd_read_audio(d,d->block.media_generation+1,0,1,audio)==-FS_EAGAIN && f.packets==issued);
    capture_logs=true; captured_logs[0]=0;
    CHECK(!atapi_cd_caps(d) && f.caps_packets==1 && d->cd_caps_valid && (d->cd_caps[5]&3)==3 && (d->cd_caps[4]&1));
    CHECK(!atapi_cd_caps(d) && f.caps_packets==1); /* cached per drive */
    CHECK(!atapi_cd_toc(d,false) && f.toc_packets==1); /* cached per generation */
    CHECK(strstr(captured_logs,"stage=caps audio_play=1 cdda_read=1 cdda_accurate=1 eject=1 volume_levels=256"));
    capture_logs=false;

    /* Mixed-mode disc: data track 1 then two audio tracks. */
    packet_fresh(&f,12); f.responses=true; cd_caps_all(&f); cd_mixed_toc(&f);
    d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY && d->toc.count==3 && !d->toc.first_audio && !d->toc.audio_only);
    CHECK(d->toc.start[1]==1000 && d->toc.control[2]==2 && d->toc.leadout==9000 && d->session_lba==0);
    uint32_t gen=d->block.media_generation; issued=f.packets;
    /* Refused before any packet: data track, straddling into data, beyond
     * the lead-out, before track 1, zero or oversize counts, stale generation. */
    CHECK(atapi_cd_read_audio(d,gen,999,2,audio)==-FS_EINVAL);
    CHECK(atapi_cd_read_audio(d,gen,500,1,audio)==-FS_EINVAL);
    CHECK(atapi_cd_read_audio(d,gen,8990,27,audio)==-FS_EINVAL);
    CHECK(atapi_cd_read_audio(d,gen,9000,1,audio)==-FS_EINVAL);
    CHECK(atapi_cd_read_audio(d,gen,1000,0,audio)==-FS_EINVAL);
    CHECK(atapi_cd_read_audio(d,gen,1000,28,audio)==-FS_EINVAL);
    CHECK(atapi_cd_read_audio(d,gen,1000,1,0)==-FS_EINVAL);
    CHECK(atapi_cd_read_audio(d,gen+1,1000,1,audio)==-FS_EAGAIN);
    CHECK(atapi_cd_play(d,gen,900,1100)==-FS_EINVAL && atapi_cd_play(d,gen,1000,1000)==-FS_EINVAL && atapi_cd_play(d,gen,1000,9001)==-FS_EINVAL);
    CHECK(f.packets==issued && !f.read_cd_packets && !f.play_packets);
    /* One 27-sector READ CD: CDB and the 63,504-byte CD-DA stream. */
    memset(audio,0xee,sizeof(audio)); on_yield=packet_yield_check;
    CHECK(!atapi_cd_read_audio(d,gen,1000,27,audio)); on_yield=0;
    CHECK(f.read_cd_packets==1 && f.read_cd_lba==1000 && f.read_cd_sectors==27 && f.packets==issued+1);
    bool same=true; for (uint32_t i=0;i<27*2352;i++) if (audio[i]!=packet_cdda_byte(1000+i/2352,i%2352)) same=false;
    CHECK(same && d->cd_audio_sectors==27 && d->cd_audio_packets==1);
    /* Crossing from one audio track into the next audio track is allowed. */
    CHECK(!atapi_cd_read_audio(d,gen,4990,27,audio) && f.read_cd_lba==4990 && f.read_cd_sectors==27);
    CHECK(!atapi_cd_read_audio(d,gen,8999,1,audio) && f.read_cd_sectors==1);
    /* The ATA peer still answers after CD traffic. */
    uint8_t peer[512]; CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
    /* Analog path: PLAY AUDIO MSF absolute addresses, pause/resume, position. */
    CHECK(!atapi_cd_play(d,gen,1000,5150) && f.play_packets==1 && d->cd_play_commands==1);
    CHECK(f.play_start[0]==0 && f.play_start[1]==15 && f.play_start[2]==25 && f.play_end[0]==1 && f.play_end[1]==10 && f.play_end[2]==50);
    f.sub_track=2; f.sub_index=1; f.sub_abs=1300; f.sub_rel=300;
    CHECK(!atapi_cd_position(d,gen,&status,&track,&index,&absolute,&relative) && f.subchannel_packets==1);
    CHECK(status==0x11 && track==2 && index==1 && absolute==1300 && relative==300);
    CHECK(!atapi_cd_pause(d,gen,false) && f.pause_packets==1 && f.pause_resume==0);
    CHECK(!atapi_cd_position(d,gen,&status,&track,&index,&absolute,&relative) && status==0x12);
    CHECK(!atapi_cd_pause(d,gen,true) && f.pause_packets==2 && f.pause_resume==1);
    CHECK(atapi_cd_pause(d,gen+1,true)==-FS_EAGAIN && atapi_cd_position(d,gen+1,&status,&track,&index,&absolute,&relative)==-FS_EAGAIN);
    /* STOP PLAY/SCAN 4Eh (MMC-3 5.37): all bytes but the opcode zero; stale generation refused before a packet. */
    CHECK(!atapi_cd_stop(d,gen) && f.stop_packets==1 && f.cdb[0]==0x4e);
    CHECK(!atapi_cd_position(d,gen,&status,&track,&index,&absolute,&relative) && status==0x13);
    issued=f.packets; CHECK(atapi_cd_stop(d,gen+1)==-FS_EAGAIN && f.packets==issued);
    /* Injected ILLEGAL REQUEST on READ CD: EIO for that request only, the
     * generation and the peer untouched, nothing retried. */
    f.read_cd_fail=true; f.sense_key=5; f.asc=0x64; f.ascq=0; issued=f.packets;
    CHECK(atapi_cd_read_audio(d,gen,1000,4,audio)==-FS_EIO && f.packets==issued+2 && d->block.media_generation==gen);
    CHECK(d->sense_key==5 && d->asc==0x64 && !d->block.quarantined && !f.disk.channel.stopped);
    CHECK(!f.disk.channel.devices[0].block.read(&f.disk.channel.devices[0].block,0,1,peer));
    /* MEDIUM NOT PRESENT mid-stream: the generation moves, the TOC expires. */
    f.sense_key=2; f.asc=0x3a;
    CHECK(atapi_cd_read_audio(d,gen,1000,4,audio)==-FS_EIO && d->media==ATAPI_NO_MEDIUM && d->block.media_generation>gen && !d->toc.valid);
    CHECK(atapi_cd_read_audio(d,gen,1000,4,audio)==-FS_ENOENT); /* not ready: refused before a packet */
    f.read_cd_fail=false;
    /* A drive without CD-DA commands refuses the digital path; one without
     * Audio Play refuses the analog one; both before any packet. */
    packet_fresh(&f,12); f.responses=true; cd_caps_all(&f); cd_mixed_toc(&f); f.caps[5]=0; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d) && !atapi_cd_caps(d)); gen=d->block.media_generation; issued=f.packets;
    CHECK(atapi_cd_read_audio(d,gen,1000,1,audio)==-FS_EOPNOTSUPP && f.packets==issued);
    CHECK(!atapi_cd_play(d,gen,1000,2000) && f.play_packets==1);
    packet_fresh(&f,12); f.responses=true; cd_caps_all(&f); cd_mixed_toc(&f); f.caps[4]=0; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d) && !atapi_cd_caps(d)); gen=d->block.media_generation; issued=f.packets;
    CHECK(atapi_cd_play(d,gen,1000,2000)==-FS_EOPNOTSUPP && f.packets==issued);
    CHECK(!atapi_cd_read_audio(d,gen,1000,1,audio));
    /* A drive that rejects MODE SENSE leaves the bits unknown: both paths stay open. */
    packet_fresh(&f,12); f.responses=true; cd_mixed_toc(&f); f.caps_fail=true; f.sense_key=5; f.asc=0x24; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d)); gen=d->block.media_generation;
    CHECK(atapi_cd_caps(d)==-FS_EIO && !d->cd_caps_valid && !d->block.quarantined);
    CHECK(!atapi_cd_read_audio(d,gen,1000,1,audio) && !atapi_cd_play(d,gen,1000,2000));

    /* Drives that refuse READ CAPACITY on CD-DA (ILLEGAL REQUEST / MEDIUM ERROR) are still
     * ready when the TOC says audio; a data disc keeps the F4 refusal; a missing
     * medium or a transport error never reaches the TOC. */
    packet_fresh(&f,12); f.responses=true; cd_caps_all(&f);
    f.toc_count=2; f.toc_leadout=20000; f.toc_control[0]=0; f.toc_start[0]=0; f.toc_control[1]=0; f.toc_start[1]=12000;
    f.capacity_fail=true; f.sense_key=5; f.asc=0x30; f.ascq=2; d=&f.disk.channel.devices[1];
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY && d->toc.first_audio && d->block.capacity==20000 && d->session_lba==0);
    issued=f.packets; CHECK(!atapi_ready(d) && f.packets==issued+1); /* repeat poll: the test-unit-ready only */
    packet_fresh(&f,12); f.responses=true; cd_caps_all(&f); cd_mixed_toc(&f);
    f.capacity_fail=true; f.sense_key=3; f.asc=0x30; d=&f.disk.channel.devices[1]; capture_logs=true; captured_logs[0]=0;
    CHECK(atapi_ready(d)==-FS_EIO && d->media!=ATAPI_READY && !d->block.capacity && f.toc_packets==1);
    CHECK(strstr(captured_logs,"stage=capacity result=-5") && !strstr(captured_logs,"stage=toc"));
    unsigned toc_seen=f.toc_packets; captured_logs[0]=0;
    CHECK(atapi_ready(d)==-FS_EIO && f.toc_packets==toc_seen+1);
    CHECK(!strstr(captured_logs,"stage=toc")); /* the refusal is logged as F4 does, never as a TOC result */
    capture_logs=false;
    packet_fresh(&f,12); f.responses=true; cd_mixed_toc(&f);
    f.capacity_fail=true; f.sense_key=2; f.asc=0x3a; d=&f.disk.channel.devices[1];
    CHECK(atapi_ready(d)==-FS_EIO && d->media==ATAPI_NO_MEDIUM && !f.toc_packets);
    packet_fresh(&f,12); f.responses=true; cd_mixed_toc(&f);
    f.capacity_fail=true; f.sense_key=4; f.asc=0x44; d=&f.disk.channel.devices[1]; /* hardware failure: not a CD-DA refusal */
    CHECK(atapi_ready(d)==-FS_EIO && !f.toc_packets && d->media!=ATAPI_READY);

    /* Audio-only disc: ready for CD audio, never mounted, no ISO probe. */
    packet_fresh(&f,12); f.responses=true; cd_caps_all(&f);
    f.toc_count=2; f.toc_leadout=20000; f.toc_control[0]=0; f.toc_start[0]=0; f.toc_control[1]=0; f.toc_start[1]=12000;
    d=&f.disk.channel.devices[1]; capture_logs=true; captured_logs[0]=0;
    CHECK(!atapi_ready(d) && d->media==ATAPI_READY && d->toc.first_audio && d->toc.audio_only && d->audio_only && f.packets==4);
    CHECK(strstr(captured_logs,"stage=audio result=0"));
    gen=d->block.media_generation;
    CHECK(!atapi_cd_read_audio(d,gen,0,27,audio) && f.read_cd_lba==0);
    CHECK(!atapi_cd_read_audio(d,gen,19999,1,audio) && atapi_cd_read_audio(d,gen,19999,2,audio)==-FS_EINVAL);
    CHECK(!storage_setup(&optical_store,32768));
    CHECK(!optical_bind(&optical_store,3,d));
    issued=f.packets; captured_logs[0]=0;
    unsigned notifications=media_notifications;
    uint32_t namespace_before[26];memcpy(namespace_before,optical_store.vfs.generation,sizeof(namespace_before));
    optical_service(&optical_store,0);
    CHECK(media_notifications==notifications+1);
    CHECK(!optical_store.optical[3].mounted && !vfs_drive_present(&optical_store.vfs,3) && !optical_store.optical[3].state);
    CHECK(f.packets==issued+1 && strstr(captured_logs,"reason=audio_cd") && strstr(captured_logs,"stage=audio generation="));
    issued=f.packets; captured_logs[0]=0; optical_service(&optical_store,1000);
    CHECK(f.packets==issued+1 && !strstr(captured_logs,"stage=iso")); /* readiness only, once per second */
    CHECK(media_notifications==notifications+1); /* unchanged CD: no extra wake */
    /* The disc goes away and comes back: a new generation, still no mount. */
    f.no_medium=true; optical_service(&optical_store,2000);
    CHECK(media_notifications==notifications+2);
    CHECK(d->media==ATAPI_NO_MEDIUM && d->block.media_generation>gen && !d->toc.valid);
    f.no_medium=false; optical_service(&optical_store,3000);
    CHECK(media_notifications==notifications+3);
    CHECK(!memcmp(namespace_before,optical_store.vfs.generation,sizeof(namespace_before)));
    CHECK(d->media==ATAPI_READY && d->toc.first_audio && !optical_store.optical[3].mounted && !vfs_drive_present(&optical_store.vfs,3));
    CHECK(!atapi_eject(d) && d->media==ATAPI_NO_MEDIUM);
    CHECK(!d->media_writes && !d->block.quarantined && !f.disk.channel.stopped);
    capture_logs=false; storage_destroy(&optical_store);
    /* Both packet lengths, read/streaming errors, unit attention, timeout.
     * No failed READ CD is retried; REQUEST SENSE is the only extra packet. */
    for (unsigned format=0;format<2;format++) {
        packet_fresh(&f,format ? 16 : 12); f.responses=true; cd_caps_all(&f); cd_mixed_toc(&f);
        d=&f.disk.channel.devices[1]; CHECK(!atapi_ready(d)); gen=d->block.media_generation;
        CHECK(!atapi_cd_read_audio(d,gen,1000,1,audio) && f.packet_length==(format ? 16u : 12u));
        for (unsigned fault=0;fault<2;fault++) {
            f.read_cd_fail=true; f.sense_key=fault ? 0xb : 3; f.asc=0x11; f.ascq=fault ? 5 : 0;
            issued=f.packets; CHECK(atapi_cd_read_audio(d,gen,1000,1,audio)==-FS_EIO && f.packets==issued+2);
            CHECK(!d->block.quarantined && d->block.media_generation==gen);
        }
        f.sense_key=6; f.asc=0x28; f.ascq=0; issued=f.packets;
        CHECK(atapi_cd_read_audio(d,gen,1000,1,audio)==-FS_EIO && f.packets==issued+2 && !d->toc.valid);
        CHECK(d->block.media_generation!=gen && !d->block.quarantined);
        f.read_cd_fail=false; CHECK(!atapi_ready(d)); gen=d->block.media_generation;
        f.timeout=true;   /* fx-ataerr round 2: EH; the drive hangs every command: the unit alone is disabled */
        CHECK(atapi_cd_read_audio(d,gen,1000,1,audio)<0 && d->block.quarantined && !f.disk.channel.stopped);
        CHECK(!f.disk.channel.devices[0].block.quarantined);
    }
    puts("PASS CD audio packets: TOC cache/types, page 2Ah bits, READ CD CDB/stream (27 sectors), refusals before any packet, PLAY AUDIO MSF/PAUSE/SUB-CHANNEL, injected sense, capability refusals, audio-only readiness without a mount");
}

/* f5-12B2: the /dev/media CD-audio devctls (media_cd.c) over the same packet
 * fake: record validation, STATE/INFO/TOC, READ_AUDIO with the transient
 * bounce run and user-copy faults, the analog commands, tray, errno mapping. */
static int cd_ctl(struct process *proc, uint32_t op, void *record, uint32_t bytes)
{
    memcpy(cd_user + 256, record, bytes);
    cd_user_calls = 0;
    int e = media_cd_devctl(proc, &optical_store, op, CD_USER_BASE + 256, bytes);
    cd_user_fail_at = 0;
    if (!e) memcpy(record, cd_user + 256, bytes);
    return e;
}
static void test_media_cd_r19(const char *which)
{
    struct packet_fake f; struct process proc; memset(&proc,0,sizeof(proc));
    packet_fresh(&f,12);f.responses=true;cd_caps_all(&f);cd_mixed_toc(&f);
    struct ata_device *d=&f.disk.channel.devices[1];
    CHECK(!storage_setup(&optical_store,32768) && !optical_bind(&optical_store,1,d));
    CHECK(!atapi_ready(d));
    if(!strcmp(which,"mode")) {
        struct ciuki_media_cd_info in={.version=1,.size=sizeof(in),.slot=1};
        static const struct ata_dma_ops mode_only_ops={0};
        d->dma_enabled=true;d->channel->dma.ops=&mode_only_ops;
        CHECK(!cd_ctl(&proc,MEDIA_CD_INFO,&in,sizeof(in)) && (in.capabilities&64u));
        d->dma_enabled=false;
        CHECK(!cd_ctl(&proc,MEDIA_CD_INFO,&in,sizeof(in)) && !(in.capabilities&64u));
        d->dma_enabled=true;d->channel->dma.ops=0;
        CHECK(!cd_ctl(&proc,MEDIA_CD_INFO,&in,sizeof(in)) && !(in.capabilities&64u));
        d->dma_enabled=false;
    } else {
        CHECK(!strcmp(which,"lock"));
        struct ciuki_media_cd_tray r={.version=1,.size=sizeof(r),.slot=1,.action=1};
        memcpy(cd_user+256,&r,sizeof(r));
        /* Older revisions have only the generic CD dispatch: its ENOTTY is
         * a behavioral failure of this same fixture, not a missing symbol. */
        int e=media_cd_removal_devctl ? media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(r),true) :
            media_cd_devctl(&proc,&optical_store,0x4d2au,CD_USER_BASE+256,sizeof(r));
        CHECK(!e && f.locked);
        if(e) { storage_destroy(&optical_store);return; }
        unsigned packets=f.packets;
        d->block.media_generation++; /* drive UNIT ATTENTION; physical lock survives */
        r.action=0;memcpy(cd_user+256,&r,sizeof(r));
        CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(r),true));
        CHECK(!f.locked && f.packets>packets && f.cdb[0]==0x1e && !f.cdb[4]);
    }
    storage_destroy(&optical_store);
    printf("R19 kernel CD %s: %s\n",which,failures?"FAIL":"PASS");
}
static void test_media_cd_r23(void)
{
    CHECK(media_cd_file_devctl&&media_cd_description_close);
    if(!media_cd_file_devctl||!media_cd_description_close)return;
    struct packet_fake f;struct process proc={0};struct file_description a={0},b={0};
    packet_fresh(&f,12);f.responses=true;cd_caps_all(&f);cd_mixed_toc(&f);
    f.toc_control[0]=0; /* Audio-only disc: polling never attempts ISO reads. */
    struct ata_device *d=&f.disk.channel.devices[1];
    CHECK(!storage_setup(&optical_store,32768)&&!optical_bind(&optical_store,1,d)&&!atapi_ready(d));
    struct ciuki_media_cd_tray r={.version=1,.size=sizeof(r),.slot=1,.action=1};
    memcpy(cd_user+256,&r,sizeof(r));
    CHECK(!media_cd_file_devctl(&a,&optical_store,MEDIA_CD_EJECTION,CD_USER_BASE+256,sizeof(r))&&f.locked);
    CHECK(!media_cd_file_devctl(&a,&optical_store,MEDIA_CD_EJECTION,CD_USER_BASE+256,sizeof(r))&&f.locked);
    struct ciuki_media_cd_tray tray={.version=1,.size=sizeof(tray),.slot=1,.action=CIUKI_CD_TRAY_OPEN};
    unsigned locked_packets=f.packets;CHECK(cd_ctl(&proc,MEDIA_CD_TRAY,&tray,sizeof(tray))==-EBUSY&&f.packets==locked_packets);
    tray.action=CIUKI_CD_TRAY_CLOSE;CHECK(cd_ctl(&proc,MEDIA_CD_TRAY,&tray,sizeof(tray))==-EBUSY&&f.packets==locked_packets);
    r.action=0;memcpy(cd_user+256,&r,sizeof(r));unsigned packets=f.packets;
    CHECK(!media_cd_file_devctl(&b,&optical_store,MEDIA_CD_EJECTION,CD_USER_BASE+256,sizeof(r))&&f.locked&&packets==f.packets);
    d->block.media_generation++;
    CHECK(!media_cd_file_devctl(&a,&optical_store,MEDIA_CD_EJECTION,CD_USER_BASE+256,sizeof(r))&&f.locked);
    media_cd_description_close(&a);CHECK(!f.locked&&f.packets>packets);
    /* Simple locks survive close; protected close cannot consume one. */
    r.action=1;memcpy(cd_user+256,&r,sizeof(r));
    CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(r),false));
    CHECK(!media_cd_file_devctl(&a,&optical_store,MEDIA_CD_EJECTION,CD_USER_BASE+256,sizeof(r)));
    media_cd_description_close(&a);CHECK(f.locked);
    r.action=0;memcpy(cd_user+256,&r,sizeof(r));CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(r),false)&&!f.locked);
    r.action=1;memcpy(cd_user+256,&r,sizeof(r));
    CHECK(!media_cd_file_devctl(&a,&optical_store,MEDIA_CD_MCN,CD_USER_BASE+256,sizeof(r)));
    packets=f.packets;optical_store.optical_bindings[1].next_poll=0;optical_service(&optical_store,0);CHECK(packets==f.packets);
    media_cd_description_close(&b);optical_service(&optical_store,0);CHECK(packets==f.packets);
    media_cd_description_close(&a);optical_service(&optical_store,0);CHECK(f.packets>packets);
    /* Production class validator, not a model: audio-only MODE SELECT is
     * admitted for a non-admin; geometry, writes and vendor commands fail
     * before reaching the ATA transport. Raw SPTI keeps its original rule. */
    struct ciuki_media_cd_scsi s={.version=1,.size=84,.slot=1,.cdb_length=12,.buffer=CD_USER_BASE+4096,
        .buffer_bytes=24,.direction=1,.cdb={0x55,0x10,0,0,0,0,0,0,24}};
    cd_bounce_mode=true;
    memset(cd_user+4096,0,24);cd_user[4104]=0x0e;cd_user[4105]=14;
    int status=cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s));
    if(status)fprintf(stderr,"R23 audio page status=%d opcode=%02x quarantine=%u\n",status,f.cdb[0],d->block.quarantined);
    CHECK(!status&&f.cdb[0]==0x55);
    packets=f.packets;cd_user[4104]=0x08;CHECK(cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s))==-EPERM&&packets==f.packets);
    cd_user[4104]=0x0e;CHECK(cd_ctl(&proc,MEDIA_CD_SCSI,&s,sizeof(s))==-EPERM&&packets==f.packets);
    s.cdb[0]=0x2a;CHECK(cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s))==-EPERM&&packets==f.packets);
    s.cdb[0]=0xc0;CHECK(cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s))==-EPERM&&packets==f.packets);
    memset(s.cdb,0,sizeof(s.cdb));s.cdb[0]=0xa3;s.cdb[9]=8;s.cdb[10]=6;s.buffer_bytes=8;
    memset(cd_user+4096,0,8);cd_user[4097]=6;
    CHECK(cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s))==-EPERM&&packets==f.packets);
    CHECK(media_cd_class_devctl);
    f.check=true;f.sense_key=5;f.asc=0x24;memcpy(cd_user+256,&s,sizeof(s));
    CHECK(!media_cd_class_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(s),true)&&f.packets>packets);
    memcpy(&s,cd_user+256,sizeof(s));CHECK(s.status==CIUKI_CD_SCSI_CHECK_CONDITION&&s.sense[12]==0x24);f.check=false;
    memset(s.cdb,0,sizeof(s.cdb));s.cdb[0]=0xb6;s.cdb[10]=28;s.buffer_bytes=28;
    memset(cd_user+4096,0,28);CHECK(!cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s)));
    packets=f.packets;d->block.media_generation++;media_cd_speed_media_changed(1,d);
    CHECK(f.packets==packets+1&&f.cdb[0]==0xb6&&f.bytes[0]==4);
    s.reserved=CIUKI_CD_CLASS_SPEED_PERSIST;CHECK(!cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s)));
    packets=f.packets;d->block.media_generation++;media_cd_speed_media_changed(1,d);CHECK(f.packets==packets);
    cd_bounce_mode=false;CHECK(!cd_bounce_pages_out);
    media_cd_description_close(&a);media_cd_description_close(&b);storage_destroy(&optical_store);
    printf("R23 kernel class authority, protected locks, MCN, final close: %s\n",failures?"FAIL":"PASS");
}
static void test_media_cd_r24(const char *which)
{
    struct packet_fake f;struct process proc={0};
    packet_fresh(&f,12);f.responses=true;cd_caps_all(&f);cd_mixed_toc(&f);
    struct ata_device *d=&f.disk.channel.devices[1];
    CHECK(!storage_setup(&optical_store,32768)&&!optical_bind(&optical_store,1,d)&&!atapi_ready(d));
    struct ciuki_media_cd_scsi s={.version=1,.size=84,.slot=1,.cdb_length=12};
    if(!strcmp(which,"report-key")){
        s.cdb[0]=0xa4;
        for(unsigned id=0;id<4;id++){
            s.cdb[10]=(uint8_t)(id<<6|0x3f);unsigned before=f.packets;
            CHECK(!cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s))&&f.packets==before+1&&f.cdb[10]==s.cdb[10]);
        }
        unsigned before=f.packets;
        CHECK(cd_ctl(&proc,MEDIA_CD_SCSI,&s,sizeof(s))==-EPERM&&before==f.packets);
        for(unsigned key=9;key<0x3f;key++){
            s.cdb[10]=(uint8_t)key;CHECK(cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s))==-EPERM&&before==f.packets);
        }
        s.cdb[10]=0x3f;s.cdb[1]=1;CHECK(cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s))==-EPERM&&before==f.packets);
    }else{
        CHECK(!strcmp(which,"stream-lock"));cd_bounce_mode=true;r24_check_stream_lock=true;r24_stream_lock_checks=0;
        s.cdb[0]=0xb6;s.cdb[10]=28;s.buffer=CD_USER_BASE+4096;s.buffer_bytes=28;s.direction=1;
        memset(cd_user+4096,0,28);CHECK(!cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s)));
        CHECK(cd_speed[1].restore&&!cd_removal_mutex.owner);
        unsigned before=f.packets;d->block.media_generation++;media_cd_speed_media_changed(1,d);
        CHECK(f.packets==before+1&&f.bytes[0]==4&&!cd_removal_mutex.owner);
        s.reserved=CIUKI_CD_CLASS_SPEED_PERSIST;CHECK(!cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s)));
        CHECK(!cd_speed[1].restore&&!cd_removal_mutex.owner);
        before=f.packets;d->block.media_generation++;media_cd_speed_media_changed(1,d);CHECK(f.packets==before);
        /* Failed setters cannot overwrite a successful persistent policy. */
        f.check=true;f.sense_key=5;f.asc=0x24;s.reserved=0;
        CHECK(!cd_ctl(&proc,MEDIA_CD_CLASS_PACKET,&s,sizeof(s))&&s.status==CIUKI_CD_SCSI_CHECK_CONDITION);
        CHECK(!cd_speed[1].restore&&!cd_removal_mutex.owner);f.check=false;
        CHECK(r24_stream_lock_checks==8);r24_check_stream_lock=false;cd_bounce_mode=false;CHECK(!cd_bounce_pages_out);
    }
    storage_destroy(&optical_store);printf("R24 kernel %s: %s\n",which,failures?"FAIL":"PASS");
}
static void test_media_cd(void)
{
    struct packet_fake f; struct process proc; memset(&proc, 0, sizeof(proc));
    packet_fresh(&f, 12); f.responses = true; cd_caps_all(&f); cd_mixed_toc(&f);
    struct ata_device *d = &f.disk.channel.devices[1];
    CHECK(!storage_setup(&optical_store, 32768) && !optical_bind(&optical_store, 1, d));
    CHECK(!atapi_ready(d)); uint32_t gen = d->block.media_generation;
    struct ciuki_media_cd_state st = { .version = 1, .size = sizeof(st), .slot = 1 };
    /* Record validation: version, size, slot; unknown operation. */
    CHECK(cd_ctl(&proc, MEDIA_CD_STATE, &st, sizeof(st)) == 0 && st.present && st.state == CIUKI_CD_READY && st.generation == gen);
    CHECK(!st.audio_ready && !st.mounted && st.drive == 26); /* mixed-mode: first track is data */
    /* fx-endsave: a healthy drive reports no fault; its letter is the one the
     * binding owns (none before the first service pass). */
    CHECK(!st.fault && st.letter == 26 && !st.reserved[0]);
    optical_store.optical_bindings[1].drive = 3;
    CHECK(cd_ctl(&proc, MEDIA_CD_STATE, &st, sizeof(st)) == 0 && !st.fault && st.letter == 3);
    /* A quarantined drive (an ATA failure() stopped its channel) says so:
     * the desktop names "Drive error", not "Disc ejected". */
    d->block.quarantined = true;
    st = (struct ciuki_media_cd_state){ .version = 1, .size = sizeof(st), .slot = 1 };
    CHECK(cd_ctl(&proc, MEDIA_CD_STATE, &st, sizeof(st)) == 0 && st.present && st.fault == 1 && st.letter == 3);
    d->block.quarantined = false; optical_store.optical_bindings[1].drive = 0;
    st = (struct ciuki_media_cd_state){ .version = 1, .size = sizeof(st), .slot = 1 };
    st = (struct ciuki_media_cd_state){ .version = 2, .size = sizeof(st), .slot = 1 };
    CHECK(cd_ctl(&proc, MEDIA_CD_STATE, &st, sizeof(st)) == -EOPNOTSUPP);
    st = (struct ciuki_media_cd_state){ .version = 1, .size = sizeof(st) - 4, .slot = 1 };
    CHECK(cd_ctl(&proc, MEDIA_CD_STATE, &st, sizeof(st)) == -EINVAL);
    st = (struct ciuki_media_cd_state){ .version = 1, .size = sizeof(st), .slot = STORAGE_DISKS };
    CHECK(cd_ctl(&proc, MEDIA_CD_STATE, &st, sizeof(st)) == -EINVAL);
    st = (struct ciuki_media_cd_state){ .version = 1, .size = sizeof(st), .slot = 0 };
    CHECK(cd_ctl(&proc, MEDIA_CD_STATE, &st, sizeof(st)) == 0 && !st.present && st.drive == 26 && st.letter == 26 && !st.fault);
    CHECK(media_cd_devctl(&proc, &optical_store, 0x4d1fu, CD_USER_BASE, 4) == -ENOTTY);
    struct ciuki_media_cd_info in = { .version = 1, .size = sizeof(in), .slot = 0 };
    CHECK(cd_ctl(&proc, MEDIA_CD_INFO, &in, sizeof(in)) == -ENODEV);
    in.slot = 1; unsigned issued = f.packets;
    CHECK(cd_ctl(&proc, MEDIA_CD_INFO, &in, sizeof(in)) == 0 && f.caps_packets == 1 && f.packets == issued + 1);
    CHECK(in.capabilities == (CIUKI_CD_CAP_REPORTED | CIUKI_CD_CAP_AUDIO_PLAY | CIUKI_CD_CAP_CDDA_READ | CIUKI_CD_CAP_CDDA_ACCURATE |
                              CIUKI_CD_CAP_EJECT | CIUKI_CD_CAP_SEPARATE_VOLUME));
    CHECK(in.volume_levels == 256 && in.packet_bytes == 12 && in.max_read_sectors == 27 && in.generation == gen && in.model[0]);
    CHECK(cd_ctl(&proc, MEDIA_CD_INFO, &in, sizeof(in)) == 0 && f.caps_packets == 1); /* cached per drive */
    /* TOC through the cache: no packet; a stale generation is EAGAIN. */
    static struct ciuki_media_cd_toc toc;
    toc = (struct ciuki_media_cd_toc){ .version = 1, .size = sizeof(toc), .slot = 1 };
    issued = f.packets; CHECK(cd_ctl(&proc, MEDIA_CD_TOC, &toc, sizeof(toc)) == 0 && f.packets == issued);
    CHECK(toc.count == 3 && toc.first == 1 && toc.last == 3 && toc.leadout_lba == 9000 && toc.generation == gen);
    CHECK(toc.tracks[0].number == 1 && toc.tracks[0].control == 4 && toc.tracks[0].start_lba == 0);
    CHECK(toc.tracks[1].number == 2 && toc.tracks[1].control == 0 && toc.tracks[1].adr == 1 && toc.tracks[1].start_lba == 1000);
    CHECK(toc.tracks[2].control == 2 && toc.tracks[2].start_lba == 5000);
    toc = (struct ciuki_media_cd_toc){ .version = 1, .size = sizeof(toc), .slot = 1, .generation = gen + 1 };
    CHECK(cd_ctl(&proc, MEDIA_CD_TOC, &toc, sizeof(toc)) == -EAGAIN);

    /* READ_AUDIO: one bounce run per call, freed on every path. */
    cd_bounce_mode = true;
    struct ciuki_media_cd_read rd = { .version = 1, .size = sizeof(rd), .slot = 1, .generation = gen, .lba = 1000, .sectors = 27,
                                      .buffer = CD_USER_BASE + 4096 };
    memset(cd_user + 4096, 0xee, 27 * 2352);
    CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == 0 && rd.done == 27 * 2352);
    bool same = true;
    for (uint32_t i = 0; i < 27 * 2352; i++) if (cd_user[4096 + i] != packet_cdda_byte(1000 + i / 2352, i % 2352)) same = false;
    CHECK(same && cd_bounce_allocs == 1 && cd_bounce_frees == 1 && !cd_bounce_pages_out && f.read_cd_packets == 1);
    rd.lba = 8999; rd.sectors = 1; rd.done = 0; /* the last audio sector: one 2,352-byte run of 1 page */
    CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == 0 && rd.done == 2352 && f.read_cd_lba == 8999 &&
          cd_bounce_allocs == 2 && cd_bounce_frees == 2);
    /* Refused before any packet and any allocation. */
    issued = f.packets; unsigned allocs = cd_bounce_allocs;
    rd.lba = 999; rd.sectors = 2; CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -EINVAL);   /* data track */
    rd.lba = 1000; rd.sectors = 28; CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -EINVAL); /* too many */
    rd.sectors = 0; CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -EINVAL);
    rd.sectors = 1; rd.buffer = 0; CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -EINVAL);
    rd.buffer = 16; CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -EFAULT);              /* outside user space */
    rd.buffer = CD_USER_BASE + sizeof(cd_user) - 100; CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -EFAULT);
    rd.buffer = CD_USER_BASE + 4096; rd.generation = gen + 1;
    CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -EAGAIN);
    CHECK(f.packets == issued && cd_bounce_allocs == allocs);
    rd.generation = gen; cd_bounce_fail = true;
    CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -ENOMEM && f.packets == issued);       /* no bounce run: no packet */
    cd_bounce_fail = false;
    /* A user-copy fault after the transfer (bounce copy, then record copy) frees the run. */
    memcpy(cd_user + 256, &rd, sizeof(rd)); cd_user_calls = 0; cd_user_fail_at = 1; /* the record copy-in itself */
    CHECK(media_cd_devctl(&proc, &optical_store, MEDIA_CD_READ_AUDIO, CD_USER_BASE + 256, sizeof(rd)) == -EFAULT);
    cd_user_fail_at = 0;
    CHECK(f.packets == issued && cd_bounce_pages_out == 0);
    for (unsigned at = 2; at <= 3; at++) {
        unsigned frees = cd_bounce_frees; issued = f.packets;
        memcpy(cd_user + 256, &rd, sizeof(rd)); cd_user_calls = 0; cd_user_fail_at = at;
        CHECK(media_cd_devctl(&proc, &optical_store, MEDIA_CD_READ_AUDIO, CD_USER_BASE + 256, sizeof(rd)) == -EFAULT);
        cd_user_fail_at = 0;
        CHECK(cd_bounce_frees == frees + 1 && !cd_bounce_pages_out && f.packets == issued + 1);
    }
    /* Packet failures: EIO for the request only; MEDIUM NOT PRESENT -> ENXIO. */
    f.read_cd_fail = true; f.sense_key = 5; f.asc = 0x64; f.ascq = 0; rd.sectors = 4; rd.lba = 1000;
    allocs = cd_bounce_frees;
    CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -EINVAL && cd_bounce_pages_out == 0 && cd_bounce_frees == allocs + 1);
    CHECK(d->media == ATAPI_READY && d->block.media_generation == gen);
    f.sense_key = 2; f.asc = 0x3a;
    CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -ENXIO && d->media == ATAPI_NO_MEDIUM);
    rd.generation = d->block.media_generation;
    CHECK(cd_ctl(&proc, MEDIA_CD_READ_AUDIO, &rd, sizeof(rd)) == -ENXIO);
    st = (struct ciuki_media_cd_state){ .version = 1, .size = sizeof(st), .slot = 1 };
    CHECK(cd_ctl(&proc, MEDIA_CD_STATE, &st, sizeof(st)) == 0 && st.state == CIUKI_CD_NO_MEDIUM && st.generation > gen);
    toc = (struct ciuki_media_cd_toc){ .version = 1, .size = sizeof(toc), .slot = 1 };
    CHECK(cd_ctl(&proc, MEDIA_CD_TOC, &toc, sizeof(toc)) == -ENXIO);
    f.read_cd_fail = false; cd_bounce_mode = false;

    /* Analog commands and the tray on a fresh disc. */
    packet_fresh(&f, 12); f.responses = true; cd_caps_all(&f); cd_mixed_toc(&f);
    d = &f.disk.channel.devices[1];
    optical_store.optical_bindings[1].device = d;
    CHECK(!atapi_ready(d)); gen = d->block.media_generation;
    struct ciuki_media_cd_play pl = { .version = 1, .size = sizeof(pl), .slot = 1, .generation = gen, .start_lba = 1000, .end_lba = 5150 };
    CHECK(cd_ctl(&proc, MEDIA_CD_PLAY, &pl, sizeof(pl)) == 0 && f.play_packets == 1 && f.play_start[1] == 15 && f.play_end[1] == 10);
    struct ciuki_media_cd_tray busy_tray = {.version=1,.size=sizeof(busy_tray),.slot=1,.generation=gen,.action=CIUKI_CD_TRAY_OPEN};
    issued=f.packets;
    CHECK(cd_ctl(&proc,MEDIA_CD_TRAY,&busy_tray,sizeof(busy_tray))==-EBUSY && f.packets==issued);
    pl.start_lba = 900; CHECK(cd_ctl(&proc, MEDIA_CD_PLAY, &pl, sizeof(pl)) == -EINVAL && f.play_packets == 1);
    pl.start_lba = 1000; pl.generation = gen + 1; CHECK(cd_ctl(&proc, MEDIA_CD_PLAY, &pl, sizeof(pl)) == -EAGAIN);
    struct ciuki_media_cd_pause pa = { .version = 1, .size = sizeof(pa), .slot = 1, .generation = gen, .action = CIUKI_CD_ACTION_PAUSE };
    CHECK(cd_ctl(&proc, MEDIA_CD_PAUSE, &pa, sizeof(pa)) == 0 && f.pause_packets == 1 && f.pause_resume == 0);
    pa.action = CIUKI_CD_ACTION_RESUME; CHECK(cd_ctl(&proc, MEDIA_CD_PAUSE, &pa, sizeof(pa)) == 0 && f.pause_packets == 2 && f.pause_resume == 1);
    pa.action = CIUKI_CD_ACTION_STOP; CHECK(cd_ctl(&proc, MEDIA_CD_PAUSE, &pa, sizeof(pa)) == 0 && f.stop_packets == 1);
    pa.action = 3; CHECK(cd_ctl(&proc, MEDIA_CD_PAUSE, &pa, sizeof(pa)) == -EINVAL && f.stop_packets == 1);
    pa.action = 0; pa.reserved = 1; CHECK(cd_ctl(&proc, MEDIA_CD_PAUSE, &pa, sizeof(pa)) == -EINVAL);
    f.sub_track = 2; f.sub_index = 1; f.sub_abs = 1300; f.sub_rel = 300; f.audio_status = 0x11;
    struct ciuki_media_cd_position po = { .version = 1, .size = sizeof(po), .slot = 1, .generation = gen };
    CHECK(cd_ctl(&proc, MEDIA_CD_POSITION, &po, sizeof(po)) == 0 && po.audio_status == 0x11 && po.track == 2 && po.index == 1 &&
          po.absolute_lba == 1300 && po.relative_lba == 300);
    po.generation = gen + 1; CHECK(cd_ctl(&proc, MEDIA_CD_POSITION, &po, sizeof(po)) == -EAGAIN);
    f.play_fail = true; f.sense_key = 5; f.asc = 0x21; pl.generation = gen; pl.start_lba = 1000;
    CHECK(cd_ctl(&proc, MEDIA_CD_PLAY, &pl, sizeof(pl)) == -EINVAL && d->media == ATAPI_READY);
    f.play_fail = false;
    pa.action = CIUKI_CD_ACTION_STOP; pa.reserved = 0;
    CHECK(cd_ctl(&proc, MEDIA_CD_PAUSE, &pa, sizeof(pa)) == 0 && !d->cd_playing);
    { /* R18: production per-physical-drive class count; raw SPTI stays literal. */
        struct ciuki_media_cd_tray lock={.version=1,.size=sizeof(lock),.slot=1,.action=1};
        memcpy(cd_user+256,&lock,sizeof(lock));
        /* R23: class removal is available to an interactive non-admin. */
        CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),false));
        lock.action=0;memcpy(cd_user+256,&lock,sizeof(lock));
        CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),false));
        lock.action=1;memcpy(cd_user+256,&lock,sizeof(lock));
        unsigned packets=f.packets;
        f.check=true;f.sense_key=5;f.asc=0x20;f.ascq=0;
        CHECK(media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),true)==-EOPNOTSUPP && !f.locked);
        f.check=false;
        CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),true)&&f.locked);
        unsigned locked_packets=f.packets;CHECK(locked_packets>packets);
        /* R19: 06/2A/01 updates the generation without releasing PREVENT.
         * The counter must still require the matching final ALLOW. */
        d->block.media_generation++;
        CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),true)&&f.packets==locked_packets);
        lock.action=0;memcpy(cd_user+256,&lock,sizeof(lock));
        CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),true)&&f.locked&&f.packets==locked_packets);
        f.check=true;f.sense_key=5;f.asc=0x20;
        CHECK(media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),true)==-EOPNOTSUPP && f.locked);
        f.check=false;
        CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),true)&&!f.locked&&f.packets>locked_packets);
        packets=f.packets;
        CHECK(!media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),true)&&f.packets==packets);
        lock.action=2;memcpy(cd_user+256,&lock,sizeof(lock));
        CHECK(media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),true)==-EINVAL);
        lock.action=1;lock.generation=d->block.media_generation+1;memcpy(cd_user+256,&lock,sizeof(lock));
        CHECK(media_cd_removal_devctl(&proc,&optical_store,CD_USER_BASE+256,sizeof(lock),true)==-EAGAIN);
        CHECK(f.packets==packets);
    }
    struct ciuki_media_cd_tray tr = { .version = 1, .size = sizeof(tr), .slot = 1, .action = 9 };
    CHECK(cd_ctl(&proc, MEDIA_CD_TRAY, &tr, sizeof(tr)) == -EINVAL);
    tr.action = CIUKI_CD_TRAY_CLOSE; CHECK(cd_ctl(&proc, MEDIA_CD_TRAY, &tr, sizeof(tr)) == 0 && f.cdb[0] == 0x1b && f.cdb[4] == 3);
    tr.action = CIUKI_CD_TRAY_OPEN; CHECK(cd_ctl(&proc, MEDIA_CD_TRAY, &tr, sizeof(tr)) == 0 && f.cdb[0] == 0x1b && f.cdb[4] == 2);
    CHECK(d->media == ATAPI_NO_MEDIUM && d->block.media_generation > gen);
    st = (struct ciuki_media_cd_state){ .version = 1, .size = sizeof(st), .slot = 1 };
    CHECK(cd_ctl(&proc, MEDIA_CD_STATE, &st, sizeof(st)) == 0 && st.state == CIUKI_CD_NO_MEDIUM && !st.audio_ready);
    CHECK(!d->media_writes && !d->block.quarantined && !f.disk.channel.stopped && !cd_bounce_pages_out);
    storage_destroy(&optical_store);
    puts("PASS /dev/media CD audio devctls: record validation, STATE/INFO/TOC, READ_AUDIO bounce run and user faults, refusals before any packet, errno mapping, PLAY/PAUSE/STOP/POSITION, tray");
}

/* fx-safedisc: MEDIA_CD_SCSI, the read-only pass-through under WNASPI32.
 * GOOD answers with data, CHECK CONDITION with the drive's whole sense (a
 * mastered unreadable sector: MEDIUM ERROR 11/05, information = LBA) and the
 * unit kept up; commands outside the list refused before any packet and
 * logged once; record validation; the bounce run freed on every path. */
static int scsi_ctl(struct process *proc, struct ciuki_media_cd_scsi *r)
{
    return cd_ctl(proc, MEDIA_CD_SCSI, r, sizeof(*r));
}
static struct ciuki_media_cd_scsi scsi_record(uint32_t slot, const uint8_t *cdb, unsigned length, uint32_t buffer, uint32_t bytes)
{
    struct ciuki_media_cd_scsi r = { .version = 1, .size = sizeof(r), .slot = slot, .cdb_length = length,
                                     .buffer = buffer, .buffer_bytes = bytes };
    memcpy(r.cdb, cdb, length);
    return r;
}
/* fx-safedisc round 2 (F6), kept in round 3: a task queued on the channel
 * mutex during a pass-through packet; on_sleep lets it take the channel. */
static struct task handoff_task;
static struct kwaiter handoff_waiter;
static struct ata_channel *handoff_channel;
static unsigned handoff_sleeps;
/* Round 3: the waiter is the system disk's request; handoff_at records the
 * CD packet count at each of its turns. */
static struct packet_fake *handoff_fake;
static unsigned handoff_turns, handoff_at[8];
static void handoff_take(void)
{
    handoff_sleeps++;
    if (handoff_fake && handoff_turns < 8) handoff_at[handoff_turns++] = handoff_fake->packets;
    handoff_channel->mutex.owner = &handoff_task;
    handoff_channel->mutex.wait.head = 0;
}
/* Round 5: occurrences of a text in the captured log lines. */
static unsigned log_count(const char *needle)
{
    unsigned n = 0;
    for (const char *at = captured_logs; (at = strstr(at, needle)); at += strlen(needle)) n++;
    return n;
}
static void test_media_cd_scsi(void)
{
    struct packet_fake f; struct process proc; memset(&proc, 0, sizeof(proc));
    packet_fresh(&f, 12); f.responses = true; f.scsi_model = true; f.synthetic_blocks = 1000;
    f.weak_first = 500; f.weak_count = 10;
    struct ata_device *d = &f.disk.channel.devices[1];
    CHECK(!storage_setup(&optical_store, 32768) && !optical_bind(&optical_store, 1, d));
    CHECK(!atapi_ready(d)); uint32_t gen = d->block.media_generation;
    cd_bounce_mode = true;
    const uint32_t data = CD_USER_BASE + 4096;
    /* INQUIRY: 36 bytes, peripheral device type 5 (CD/DVD). */
    uint8_t inquiry[6] = { 0x12, 0, 0, 0, 36, 0 };
    struct ciuki_media_cd_scsi r = scsi_record(1, inquiry, 6, data, 36);
    unsigned issued = f.packets;
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 36 && !r.sense_bytes);
    CHECK(cd_user[4096] == 5 && f.packets == issued + 1 && f.cdb[0] == 0x12 && f.cdb[4] == 36 && r.generation == gen);
    CHECK(!cd_bounce_pages_out && cd_bounce_allocs == cd_bounce_frees);
    /* TEST UNIT READY: no data, no bounce run. */
    uint8_t tur[6] = { 0 }; unsigned allocs = cd_bounce_allocs;
    r = scsi_record(1, tur, 6, 0, 0);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && !r.done && cd_bounce_allocs == allocs);
    /* READ(10) of a good sector: its synthetic bytes. */
    uint8_t read10[10] = { 0x28, 0, 0, 0, 0, 20, 0, 0, 1, 0 };
    r = scsi_record(1, read10, 10, data, 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 2048);
    bool same = true;
    for (unsigned i = 0; i < 2048; i++) if (cd_user[4096 + i] != packet_lba_byte(20, i)) same = false;
    CHECK(same);
    /* READ(10) of a mastered unreadable sector: CHECK CONDITION, the sense
     * of that packet, nothing copied, the unit and its medium unchanged. */
    memset(cd_user + 4096, 0xcc, 2048);
    read10[4] = 1; read10[5] = 0xf9; /* LBA 505 */
    r = scsi_record(1, read10, 10, data, 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_CHECK_CONDITION && !r.done && r.sense_bytes == 18);
    CHECK((r.sense[0] & 0x7f) == 0x70 && (r.sense[0] & 0x80) && (r.sense[2] & 15) == 3 && r.sense[12] == 0x11 && r.sense[13] == 5);
    CHECK(r.sense[3] == 0 && r.sense[4] == 0 && r.sense[5] == 1 && r.sense[6] == 0xf9 && f.weak_answers == 1);
    CHECK(cd_user[4096] == 0xcc && d->media == ATAPI_READY && d->block.media_generation == gen && !d->block.quarantined);
    CHECK(!f.disk.channel.stopped && !cd_bounce_pages_out);
    /* The next good packet reports no stale sense. */
    read10[4] = 0; read10[5] = 21;
    r = scsi_record(1, read10, 10, data, 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && !r.sense_bytes && r.done == 2048);
    /* READ CD, Mode 1: user data, then the whole 2,352-byte sector with its
     * sync and BCD header; a weak sector answers as READ(10) does. */
    uint8_t readcd[12] = { 0xbe, 2 << 2, 0, 0, 0, 30, 0, 0, 2, 0x10, 0, 0 };
    r = scsi_record(1, readcd, 12, data, 2 * 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 4096 && cd_user[4096 + 2048] == packet_lba_byte(31, 0));
    readcd[9] = 0xf8; readcd[8] = 1;
    r = scsi_record(1, readcd, 12, data, 2352);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 2352 && cd_user[4096] == 0 && cd_user[4097] == 0xff && cd_user[4107] == 0);
    CHECK(cd_user[4096 + 12] == 0x00 && cd_user[4096 + 13] == 0x02 && cd_user[4096 + 14] == 0x30 && cd_user[4096 + 15] == 1); /* 00:02:30 */
    CHECK(cd_user[4096 + 16] == packet_lba_byte(30, 0));
    readcd[5] = 0xff; readcd[4] = 1; /* LBA 511: 509 is weak, 511 is not */
    r = scsi_record(1, readcd, 12, data, 2352);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD);
    readcd[5] = 0xf5; /* LBA 501 */
    r = scsi_record(1, readcd, 12, data, 2352);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_CHECK_CONDITION && (r.sense[2] & 15) == 3 && r.sense[12] == 0x11);
    /* SET CD SPEED reaches the drive (no data). */
    uint8_t speed[12] = { 0xbb, 0, 0x02, 0xc2, 0xff, 0xff };
    r = scsi_record(1, speed, 12, 0, 0);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && f.speed_kbs == 706);
    CHECK(atapi_packet_deadline_ms(speed, 12) == ATAPI_MEDIUM_MS);   /* round 2 (F5): the spindle may re-clock */
    /* Refused before any packet and any bounce: write and format commands,
     * MODE SELECT, eject, load and stop through START STOP UNIT, the tray
     * lock, the analog audio transport (MEDIA_CD_PLAY/PAUSE own it), the
     * DVD key exchange and a vendor-specific command. Each opcode is
     * logged once. */
    /* Round 2 (F3): START STOP UNIT with a Power Conditions field (Sleep 5h,
     * Standby 3h, Idle 2h: Start and LoEj are then ignored, MMC-3 5.19) or
     * any byte 1 bit other than Immed is refused too. */
    const uint8_t refused[][6] = { { 0x2a }, { 0x0a }, { 0x04 }, { 0x55 }, { 0x3b }, { 0x1e, 0, 0, 0, 1 }, { 0x1b, 0, 0, 0, 2 },
                                   { 0xa1 }, { 0x5b }, { 0x1a }, { 0x47 }, { 0x4b }, { 0x4e }, { 0x1b, 0, 0, 0, 0 },
                                   { 0x1b, 0, 0, 0, 3 }, { 0xa3 }, { 0xa4 }, { 0xc0 }, { 0x1b, 0, 0, 0, 0x51 },
                                   { 0x1b, 0, 0, 0, 0x31 }, { 0x1b, 0, 0, 0, 0x21 }, { 0x1b, 1, 0, 0, 0x11 },
                                   { 0x1b, 2, 0, 0, 1 }, { 0x1b, 0x20, 0, 0, 1 } };
    issued = f.packets; allocs = cd_bounce_allocs;
    captured_logs[0] = 0; capture_logs = true;
    for (unsigned i = 0; i < sizeof(refused) / sizeof(refused[0]); i++) {
        r = scsi_record(1, refused[i], 6, data, 512);
        CHECK(scsi_ctl(&proc, &r) == -EPERM);
        CHECK(d->passthrough_refused[refused[i][0] >> 5] & (1u << (refused[i][0] & 31)));
    }
    capture_logs = false;
    /* Round 5 (R2-6): the bitmap is a test-and-set; START STOP UNIT, refused
     * ten times above, is named once, and so is the second refused lock. */
    CHECK(log_count("opcode=1b stage=refused") == 1 && log_count("opcode=1e stage=refused") == 1 && log_count("opcode=2a stage=refused") == 1);
    CHECK(f.packets == issued && cd_bounce_allocs == allocs);
    uint8_t spin[6] = { 0x1b, 1, 0, 0, 1, 0 }; /* Start=1, LoEj=0: allowed, immediate spin-up */
    r = scsi_record(1, spin, 6, 0, 0);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && f.packets == issued + 1 && d->media == ATAPI_READY);
    /* Round 2 (F2): a buffer shorter than the packet's own transfer. The
     * drive's excess is read and discarded (Linux's ATAPI drain) and reported
     * as overrun, never an HSM failure or a channel reset: the review's
     * probe, INQUIRY of 36 bytes into 16 and into none, 40 times each. The
     * byte count limit covers the packet's own transfer. */
    unsigned resets0 = f.disk.resets, failures0 = d->eh.failures;
    for (unsigned i = 0; i < 40; i++) {
        memset(cd_user + 4096, 0xcc, 64);
        r = scsi_record(1, inquiry, 6, data, 16);
        CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 16 && r.overrun == 20);
        /* Round 5 (R2-1): INQUIRY is libata's ATAPI_MISC, so the byte count
         * limit covers the buffer plus the 16 KiB drain. */
        CHECK(cd_user[4096] == 5 && cd_user[4096 + 15] == 0 && cd_user[4096 + 16] == 0xcc && f.host_limit == 16 + ATAPI_PT_DRAIN);
        allocs = cd_bounce_allocs;
        r = scsi_record(1, inquiry, 6, 0, 0);
        CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && !r.done && r.overrun == 36);
        CHECK(f.host_limit == ATAPI_PT_DRAIN && cd_bounce_allocs == allocs);
    }
    CHECK(f.disk.resets == resets0 && d->eh.failures == failures0 && !d->block.quarantined && !f.disk.channel.stopped);
    /* An odd split: the last kept byte shares its word with the first
     * discarded one. A larger buffer is an ordinary short transfer. */
    memset(cd_user + 4096, 0xcc, 64); f.bytes[34] = 0x5a; f.bytes[35] = 0xa5;
    r = scsi_record(1, inquiry, 6, data, 35);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 35 && r.overrun == 1 && cd_user[4096] == 5 && cd_user[4096 + 35] == 0xcc);
    r = scsi_record(1, inquiry, 6, data, 64);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 36 && !r.overrun && f.host_limit == 64 + ATAPI_PT_DRAIN);
    /* Round 5 (review R2-1, the probe's 40/40): a drive that answers an odd
     * allocation length with the word-rounded count (INQUIRY 35 into 35, the
     * drive sends 36), or ignores a small allocation (8 into 8, the drive
     * sends 36), is drained as Linux drains it (atapi_xlat's even byte count
     * limit, the ATAPI_MISC drain): done is the buffer, the rest is overrun,
     * never an HSM failure or a channel reset. 40 times each. */
    {
        uint8_t inq35[6] = { 0x12, 0, 0, 0, 35, 0 }, inq8[6] = { 0x12, 0, 0, 0, 8, 0 };
        unsigned resets1 = f.disk.resets, failures1 = d->eh.failures;
        for (unsigned i = 0; i < 40; i++) {
            memset(cd_user + 4096, 0xcc, 64);
            r = scsi_record(1, inq35, 6, data, 35);
            CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 35 && r.overrun == 1);
            CHECK(cd_user[4096] == 5 && cd_user[4096 + 34] == f.bytes[34] && cd_user[4096 + 35] == 0xcc);
            memset(cd_user + 4096, 0xcc, 64);
            r = scsi_record(1, inq8, 6, data, 8);
            CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 8 && r.overrun == 28);
            CHECK(cd_user[4096] == 5 && cd_user[4096 + 7] == f.bytes[7] && cd_user[4096 + 8] == 0xcc);
        }
        CHECK(f.disk.resets == resets1 && d->eh.failures == failures1 && !d->block.quarantined && !f.disk.channel.stopped);
        CHECK(atapi_passthrough_drain_bound(inq35, 6, 35, 35) == 35 + ATAPI_PT_DRAIN);
        CHECK(atapi_passthrough_drain_bound(inq35, 6, 35, CIUKI_CD_SCSI_MAX_BYTES) == CIUKI_CD_SCSI_MAX_BYTES);
        const uint8_t r10[10] = { 0x28 }, r12[12] = { 0xa8 }, rcd[12] = { 0xbe }, rmsf[12] = { 0xb9 };
        CHECK(atapi_passthrough_drain_bound(r10, 10, 4096, 2048) == 4096 && atapi_passthrough_drain_bound(r12, 12, 2048, 0) == 2048);
        CHECK(atapi_passthrough_drain_bound(rcd, 12, 2352, 2352) == 2352 && atapi_passthrough_drain_bound(rmsf, 12, 0, 0) == 0);
        CHECK(atapi_passthrough_drain_bound(rcd, 12, UINT32_MAX, 0) == UINT32_MAX);
        CHECK(atapi_passthrough_drain_bound(rcd, 12, 2353, 0) == 2354);   /* an odd transfer rounded up to even */
    }
    /* READ(10) of two blocks into one block's buffer: the second is drained. */
    uint8_t read2[10] = { 0x28, 0, 0, 0, 0, 40, 0, 0, 2, 0 };
    r = scsi_record(1, read2, 10, data, 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 2048 && r.overrun == 2048);
    same = true;
    for (unsigned i = 0; i < 2048; i++) if (cd_user[4096 + i] != packet_lba_byte(40, i)) same = false;
    CHECK(same && f.disk.resets == resets0 && !d->block.quarantined);
    /* A packet whose own transfer exceeds 64 KiB is refused before the
     * drive (E2BIG): READ(10) of 33 blocks, READ(12) of 33, READ CD of 28
     * whole sectors, READ CD MSF of 28 frames with C2 and sub-channel. */
    issued = f.packets;
    unsigned big_allocs = cd_bounce_allocs;
    const uint8_t big[][12] = { { 0x28, 0, 0, 0, 0, 0, 0, 0, 33 }, { 0xa8, 0, 0, 0, 0, 0, 0, 0, 0, 33 },
                                { 0xbe, 0, 0, 0, 0, 0, 0, 0, 28, 0xf8 }, { 0xb9, 0, 0, 0, 2, 0, 0, 2, 24, 0xfa, 1 } };
    for (unsigned i = 0; i < sizeof(big) / sizeof(big[0]); i++) {
        r = scsi_record(1, big[i], 12, data, 65536);
        CHECK(scsi_ctl(&proc, &r) == -E2BIG);
    }
    /* ... before the bounce run is allocated. Round 3: the limit is the one
     * WNASPI32's host adapter inquiry declares (CIUKI_CD_SCSI_MAX_BYTES =
     * ATAPI_MAX_BYTES); a transfer of exactly that much reaches the drive. */
    CHECK(f.packets == issued && cd_bounce_allocs == big_allocs);
    const uint8_t limit[12] = { 0x28, 0, 0, 0, 0, 0, 0, 0, 32 };
    CHECK(atapi_passthrough_transfer(limit, 12) == CIUKI_CD_SCSI_MAX_BYTES && CIUKI_CD_SCSI_MAX_BYTES == ATAPI_MAX_BYTES);
    r = scsi_record(1, limit, 12, data, 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 2048 && r.overrun == 65536 - 2048);
    CHECK(f.packets == issued + 1);
    /* The transfer bound per command (SPC-2/MMC-3 allocation and transfer
     * lengths; READ CD by expected sector type and field selection). */
    const struct { uint8_t cdb[12]; uint32_t bytes; } bound[] = {
        { { 0x00 }, 0 }, { { 0x03, 0, 0, 0, 252 }, 252 }, { { 0x12, 0, 0, 0, 96 }, 96 }, { { 0x12, 0, 0, 1, 0 }, 256 },
        { { 0x25 }, 8 }, { { 0x28, 0, 0, 0, 0, 0, 0, 0, 32 }, 65536 }, { { 0x2b, 0, 0, 0, 0, 9 }, 0 },
        { { 0x43, 0, 0, 0, 0, 0, 0, 3, 0x24 }, 804 }, { { 0x5a, 0, 0x2a, 0, 0, 0, 0, 0xff, 0xff }, 65535 },
        { { 0xad, 0, 0, 0, 0, 0, 0, 0, 0x10, 4 }, 4100 }, { { 0xbd, 0, 0, 0, 0, 0, 0, 0, 0, 8 }, 8 },
        { { 0xbb, 0, 0xff, 0xff }, 0 }, { { 0x1b, 1, 0, 0, 1 }, 0 },
        { { 0xbe, 2 << 2, 0, 0, 0, 0, 0, 0, 32, 0x10 }, 65536 },          /* Mode 1 user data */
        { { 0xbe, 0, 0, 0, 0, 0, 0, 0, 1, 0x10 }, 2352 },                /* any type: CD-DA size */
        { { 0xbe, 4 << 2, 0, 0, 0, 0, 0, 0, 1, 0xf8 }, 2352 },           /* Form 1, whole sector */
        { { 0xbe, 3 << 2, 0, 0, 0, 0, 0, 0, 1, 0x30 }, 2340 },           /* formless: header + 2,336 */
        { { 0xbe, 1 << 2, 0, 0, 0, 0, 0, 0, 2, 0xfc, 4 }, 2 * (2352 + 296 + 96) },
        { { 0xbe, 0, 0, 0, 0, 0, 0, 0, 1, 0xf8, 2 }, 2352 + 16 },
        { { 0xb9, 0, 0, 0, 2, 0, 0, 2, 75, 0xf8 }, 75 * 2352 > 65536 ? UINT32_MAX : 0 },
        { { 0xb9, 0, 0, 0, 2, 10, 0, 2, 0, 0xf8 }, 0 },                   /* end before start: none */
        { { 0xb9, 2 << 2, 0, 0, 2, 0, 0, 2, 3, 0x10 }, 3 * 2048 },
        { { 0x28, 0, 0, 0, 0, 0, 0, 0, 33 }, UINT32_MAX }, { { 0x47 }, UINT32_MAX },
    };
    for (unsigned i = 0; i < sizeof(bound) / sizeof(bound[0]); i++) CHECK(atapi_passthrough_transfer(bound[i].cdb, 12) == bound[i].bytes);
    /* Round 2 (F4): a pass-through REQUEST SENSE that consumes a UNIT
     * ATTENTION keeps the medium-change notice for the poller: the kernel
     * reads the whole fixed-format sense (allocation 18) and moves the
     * media generation; the caller gets the bytes its allocation asked for. */
    gen = d->block.media_generation;
    f.sense_key = 6; f.asc = 0x28; f.ascq = 0; f.sense_info_valid = false;
    uint8_t sense4[6] = { 0x03, 0, 0, 0, 4, 0 };
    memset(cd_user + 4096, 0xcc, 64);
    r = scsi_record(1, sense4, 6, data, 4);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 4 && !r.overrun);
    CHECK(f.cdb[0] == 3 && f.cdb[4] == 18 && cd_user[4096] == 0x70 && (cd_user[4096 + 2] & 15) == 6 && cd_user[4096 + 4] == 0xcc);
    CHECK(d->block.media_generation == gen + 1 && d->media == ATAPI_CHANGED && r.generation == gen + 1 && d->sense_key == 6);
    /* NO SENSE moves nothing; an allocation of 18 into 8 bytes overruns 10. */
    f.sense_key = 0; f.asc = 0;
    CHECK(!atapi_ready(d) && d->media == ATAPI_READY);
    gen = d->block.media_generation;
    uint8_t sense18[6] = { 0x03, 0, 0, 0, 18, 0 };
    r = scsi_record(1, sense18, 6, data, 8);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 8 && r.overrun == 10 && d->block.media_generation == gen && d->media == ATAPI_READY);
    /* Round 3 (lead decision, Windows 98): a command is sent while the drive
     * plays CD audio (or holds a paused play); nothing is refused. A drive
     * that ends the play for it ends it, and the kernel's play record follows
     * the drive (one READ SUB-CHANNEL after the command). INQUIRY, READ
     * CAPACITY, TEST UNIT READY, REQUEST SENSE and READ SUB-CHANNEL keep the
     * play and cost no query (MMC-3 5.11). */
    read10[4] = 0; read10[5] = 21;
    d->cd_playing = true; f.audio_status = 0x11; f.head_ends_play = false;
    unsigned subq = f.subchannel_packets; issued = f.packets;
    r = scsi_record(1, read10, 10, data, 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 2048 && f.cdb[0] == 0x42);
    CHECK(f.packets == issued + 2 && f.subchannel_packets == subq + 1 && d->cd_playing && f.audio_status == 0x11);
    const uint8_t keeps[][12] = { { 0x12, 0, 0, 0, 36 }, { 0x25 }, { 0x00 }, { 0x42, 0, 0x40, 1, 0, 0, 0, 0, 16 } };
    subq = f.subchannel_packets; issued = f.packets;
    for (unsigned i = 0; i < sizeof(keeps) / sizeof(keeps[0]); i++) {
        r = scsi_record(1, keeps[i], 12, data, keeps[i][0] ? 64 : 0);
        CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD);
    }
    CHECK(f.packets == issued + 4 && f.subchannel_packets == subq + 1 && d->cd_playing); /* only the caller's own */
    /* The drive ends the play for a head-moving command: SEEK, READ CD,
     * SET CD SPEED, READ TOC each reach it; the record clears after the
     * first, and no further query follows. A paused play is ended too. */
    f.head_ends_play = true;
    const uint8_t moves[][12] = { { 0x2b }, { 0xbe, 0, 0, 0, 0, 30, 0, 0, 1, 0x10 }, { 0xbb, 0, 0xff, 0xff }, { 0x43, 0, 0, 0, 0, 0, 0, 3, 0x24 } };
    subq = f.subchannel_packets; issued = f.packets;
    for (unsigned i = 0; i < sizeof(moves) / sizeof(moves[0]); i++) {
        r = scsi_record(1, moves[i], 12, data, 4096);
        CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD);
        CHECK(f.cdb[0] == (i ? moves[i][0] : 0x42) && f.audio_status == 0x15 && !d->cd_playing);
    }
    CHECK(f.packets == issued + 5 && f.subchannel_packets == subq + 1);
    d->cd_playing = true; f.audio_status = 0x12; issued = f.packets;  /* paused: the READ ends it */
    r = scsi_record(1, read10, 10, data, 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 2048 && !d->cd_playing && f.packets == issued + 2 && f.audio_status == 0x15);
    issued = f.packets;
    CHECK(scsi_ctl(&proc, &r) == 0 && f.packets == issued + 1);       /* no further query */
    /* A CHECK CONDITION during play still refreshes the record, and the
     * caller keeps its own sense (MEDIUM ERROR), not the query's. */
    d->cd_playing = true; f.audio_status = 0x11; issued = f.packets;
    read10[4] = 1; read10[5] = 0xf9; /* LBA 505: weak */
    r = scsi_record(1, read10, 10, data, 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_CHECK_CONDITION && (r.sense[2] & 15) == 3 && r.sense[12] == 0x11);
    CHECK(!d->cd_playing && f.packets >= issued + 2 && f.cdb[0] == 0x42);
    read10[4] = 0; read10[5] = 21; f.head_ends_play = false;
    /* The tray follows the drive: with the record cleared an eject is not
     * held back as "playing" any more (MEDIA_CD_TRAY checks cd_playing). */
    CHECK(!d->cd_playing);
    /* Round 3 (lead decision): no per-process channel budget. A command
     * that holds the channel 12 s (the drive keeps BSY while it spins up)
     * keeps its medium deadline, and the next command is not paused. */
    f.spinup_ms = 12000;
    uint64_t t0 = g_ticks;
    r = scsi_record(1, read10, 10, data, 2048);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 2048 && g_ticks - t0 >= 12000 && g_ticks - t0 < 12100);
    t0 = g_ticks;
    r = scsi_record(1, tur, 6, 0, 0);
    CHECK(scsi_ctl(&proc, &r) == 0 && g_ticks - t0 < 100);
    /* Back to back, 30 commands of 2 s each take 60 s: nothing paces them. */
    t0 = g_ticks;
    for (unsigned i = 0; i < 30; i++) {
        f.spinup_ms = 2000; r = scsi_record(1, read10, 10, data, 2048);
        CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 2048);
    }
    CHECK(g_ticks - t0 >= 60000 && g_ticks - t0 < 60000 + 30 * 100);
    /* The fair hand-off (kept, round 3): the system disk's request, queued
     * on the channel during a CD command, owns the channel before the
     * caller's next CD command reaches the drive; it never waits for one
     * without a waiter, and a waiter that never runs holds the caller at
     * most ATAPI_HANDOFF_MS. */
    struct ata_channel *ch = &f.disk.channel;
    handoff_task = (struct task){ .id = 9, .state = T_READY };
    memset(&handoff_waiter, 0, sizeof(handoff_waiter));
    handoff_waiter.task = &handoff_task; handoff_waiter.queue = &ch->mutex.wait;
    handoff_channel = ch; handoff_sleeps = 0; handoff_fake = &f; handoff_turns = 0;
    for (unsigned i = 0; i < 8; i++) {
        unsigned before = f.packets;
        ch->mutex.wait.head = &handoff_waiter; on_sleep = handoff_take;   /* queued during this command */
        r = scsi_record(1, read10, 10, data, 2048);
        CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 2048 && f.packets == before + 1);
        CHECK(handoff_turns == i + 1 && handoff_at[i] == before + 1);      /* served after this CD command */
        CHECK(ch->mutex.owner == &handoff_task && !ch->mutex.wait.head);
        on_sleep = 0; ch->mutex.owner = 0;                                 /* the system disk's turn ends */
    }
    CHECK(handoff_sleeps == 8);
    for (unsigned i = 1; i < 8; i++) CHECK(handoff_at[i] == handoff_at[i - 1] + 1); /* one disk turn between each two */
    ch->mutex.wait.head = &handoff_waiter; t0 = g_ticks;               /* a waiter that never runs */
    CHECK(scsi_ctl(&proc, &r) == 0 && g_ticks - t0 >= ATAPI_HANDOFF_MS && g_ticks - t0 < ATAPI_HANDOFF_MS + 10);
    ch->mutex.wait.head = 0; t0 = g_ticks;
    CHECK(scsi_ctl(&proc, &r) == 0 && g_ticks - t0 < 5 && !ch->mutex.owner);
    /* Record validation. */
    issued = f.packets;
    r = scsi_record(1, inquiry, 6, data, 36); r.cdb_length = 0; CHECK(scsi_ctl(&proc, &r) == -EINVAL);
    r = scsi_record(1, inquiry, 6, data, 36); r.cdb_length = 17; CHECK(scsi_ctl(&proc, &r) == -EINVAL);
    r = scsi_record(1, inquiry, 6, data, 36); r.cdb_length = 16; r.cdb[13] = 1; CHECK(scsi_ctl(&proc, &r) == -EINVAL); /* 12-byte packets */
    r = scsi_record(1, inquiry, 6, data, 36); r.cdb_length = 16; CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 36);
    issued = f.packets;
    r = scsi_record(1, inquiry, 6, data, CIUKI_CD_SCSI_MAX_BYTES + 1); CHECK(scsi_ctl(&proc, &r) == -EINVAL);
    r = scsi_record(1, inquiry, 6, 0, 36); CHECK(scsi_ctl(&proc, &r) == -EINVAL);
    r = scsi_record(1, inquiry, 6, data, 36); r.reserved = 1; CHECK(scsi_ctl(&proc, &r) == -EINVAL);
    r = scsi_record(1, inquiry, 6, data, 36); r.direction = 2; CHECK(scsi_ctl(&proc, &r) == -EINVAL);
    r = scsi_record(1, inquiry, 6, 16, 36); CHECK(scsi_ctl(&proc, &r) == -EFAULT);                 /* outside user space */
    r = scsi_record(0, inquiry, 6, data, 36); CHECK(scsi_ctl(&proc, &r) == -ENODEV);              /* no drive in slot 0 */
    r = scsi_record(1, inquiry, 6, data, 36); r.version = 2; CHECK(scsi_ctl(&proc, &r) == -EOPNOTSUPP);
    CHECK(cd_ctl(&proc, MEDIA_CD_SCSI, &r, sizeof(r) - 4) == -EINVAL);
    cd_bounce_fail = true;
    r = scsi_record(1, inquiry, 6, data, 36); CHECK(scsi_ctl(&proc, &r) == -ENOMEM);
    cd_bounce_fail = false;
    CHECK(f.packets == issued && !cd_bounce_pages_out);
    /* A user-copy fault after the transfer frees the run. */
    for (unsigned at = 2; at <= 3; at++) {
        unsigned frees = cd_bounce_frees; issued = f.packets;
        r = scsi_record(1, inquiry, 6, data, 36);
        memcpy(cd_user + 256, &r, sizeof(r)); cd_user_calls = 0; cd_user_fail_at = at;
        CHECK(media_cd_devctl(&proc, &optical_store, MEDIA_CD_SCSI, CD_USER_BASE + 256, sizeof(r)) == -EFAULT);
        cd_user_fail_at = 0;
        CHECK(cd_bounce_frees == frees + 1 && !cd_bounce_pages_out && f.packets == issued + 1);
    }
    /* No medium: TEST UNIT READY reaches the drive and answers NOT READY 3A. */
    f.no_medium = true;
    r = scsi_record(1, tur, 6, 0, 0);
    CHECK(scsi_ctl(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_CHECK_CONDITION && (r.sense[2] & 15) == 2 && r.sense[12] == 0x3a);
    CHECK(d->media == ATAPI_NO_MEDIUM);
    f.no_medium = false;
    /* Round 2 (F2), round 5 (R2-1): the drain is bounded. INQUIRY (libata's
     * ATAPI_MISC) may receive its buffer plus the 16 KiB drain: a drive that
     * sends 4 bytes more than its allocation length in a second phase is
     * drained; one that sends beyond the drain violates the protocol and the
     * call fails. A READ(10) keeps its exact transfer: one more phase is a
     * failure. Nothing beyond the buffer reaches the caller. */
    {
        uint8_t inq36[6] = { 0x12, 0, 0, 0, 36, 0 };
        memset(cd_user + 4096, 0xcc, 64);
        f.extra_phase = 4;
        r = scsi_record(1, inq36, 6, data, 16);
        CHECK(scsi_ctl(&proc, &r) == 0 && r.done == 16 && r.overrun == 24 && !f.extra_phase);
        f.extra_phase = ATAPI_PT_DRAIN - 18;   /* 36 + 16366 = 16402 > 16 + 16384 */
        r = scsi_record(1, inq36, 6, data, 16);
        CHECK(scsi_ctl(&proc, &r) == -EIO && !r.done && !r.overrun);
        bool untouched = true; for (unsigned i = 16; i < 64; i++) if (cd_user[4096 + i] != 0xcc) untouched = false;
        CHECK(untouched && !f.extra_phase && !cd_bounce_pages_out);
        uint8_t read1[10] = { 0x28, 0, 0, 0, 0, 40, 0, 0, 1, 0 };
        f.extra_phase = 2;
        r = scsi_record(1, read1, 10, data, 2048);
        CHECK(scsi_ctl(&proc, &r) == -EIO && !f.extra_phase && !cd_bounce_pages_out);
    }
    /* A transport failure is EIO with no sense; the quarantined unit then
     * refuses without a packet. */
    f.timeout = true;
    r = scsi_record(1, inquiry, 6, data, 36);
    CHECK(scsi_ctl(&proc, &r) == -EIO && d->block.quarantined && !cd_bounce_pages_out);
    issued = f.packets;
    CHECK(scsi_ctl(&proc, &r) == -EIO && f.packets == issued);
    f.timeout = false;
    CHECK(!d->media_writes && !cd_bounce_pages_out);
    cd_bounce_mode = false;
    storage_destroy(&optical_store);
    puts("PASS fx-safedisc /dev/media MEDIA_CD_SCSI: INQUIRY/TUR/READ(10)/READ CD Mode 1 (2048 and 2352)/SET CD SPEED, mastered unreadable sectors as CHECK CONDITION 03/11/05 with the LBA and the unit kept up, refused write/format/MODE SELECT/eject/stop/tray lock/analog audio/key exchange/vendor packets before any packet (logged once), record validation, bounce run freed on every path, no-medium sense, transport failure EIO");
    puts("PASS fx-safedisc round 2 MEDIA_CD_SCSI: overrun drained and reported, never a reset (INQUIRY 36 into 16 and 0, 40 times; odd split; READ(10) 2 into 1), E2BIG above 64 KiB, transfer bounds, START STOP power conditions refused, SET CD SPEED medium deadline, REQUEST SENSE keeps the unit attention, fair hand-off");
    puts("PASS fx-safedisc round 5 MEDIA_CD_SCSI drain (review R2-1): an odd allocation answered word-padded (INQUIRY 35 into 35, 36 sent) and an ignored small allocation (8 into 8, 36 sent) drained as overrun 40 times each with no reset or EH failure; ATAPI_MISC commands drain up to the buffer + 16 KiB, beyond it EIO; READ(10) keeps its exact transfer");
    puts("PASS fx-safedisc round 3 MEDIA_CD_SCSI: commands sent during CD audio (the drive ends the play, the record follows it; the five MMC-3 5.11 commands keep it, no query), no per-process budget (12 s command kept, 30 x 2 s = 60 s), the system disk served between every two CD commands, E2BIG only above the 64 KiB the adapter declares (64 KiB reaches the drive)");
}

/* fx-safedisc round 4 (lead decision, Windows XP SPTI): an administrator's
 * MEDIA_CD_SCSI (media_dev.c passes security_storage_admin) sends any
 * command: tray lock, the analog audio transport with the kernel's play
 * record following it, eject during play and load, stop, data-out (WRITE,
 * MODE SELECT) copied in before the channel, a vendor command with its
 * excess drained, the medium deadline; a non-administrator keeps the
 * read-only list and no data-out; protocol violations are EIO. */
static int scsi_admin(struct process *proc, struct ciuki_media_cd_scsi *r)
{
    memcpy(cd_user + 256, r, sizeof(*r));
    cd_user_calls = 0;
    int e = media_cd_scsi_devctl(proc, &optical_store, CD_USER_BASE + 256, sizeof(*r), true);
    cd_user_fail_at = 0;
    if (!e) memcpy(r, cd_user + 256, sizeof(*r));
    return e;
}
static void test_media_cd_scsi_admin(void)
{
    struct packet_fake f; struct process proc; memset(&proc, 0, sizeof(proc));
    packet_fresh(&f, 12); f.responses = true; f.scsi_model = true; f.synthetic_blocks = 1000;
    struct ata_device *d = &f.disk.channel.devices[1];
    CHECK(!storage_setup(&optical_store, 32768) && !optical_bind(&optical_store, 1, d));
    CHECK(!atapi_ready(d));
    cd_bounce_mode = true;
    const uint32_t data = CD_USER_BASE + 4096;
    struct ciuki_media_cd_scsi r;
    /* A non-administrator (media_cd_devctl, the role false): unchanged. The
     * tray lock is refused before any packet, a DATA_OUT record too, even
     * for a listed command. */
    const uint8_t lock[6] = { 0x1e, 0, 0, 0, 1, 0 }, unlock[6] = { 0x1e };
    uint8_t inquiry[6] = { 0x12, 0, 0, 0, 36, 0 };
    unsigned issued = f.packets;
    r = scsi_record(1, lock, 6, 0, 0);
    CHECK(scsi_ctl(&proc, &r) == -EPERM && media_cd_scsi_devctl(&proc, &optical_store, CD_USER_BASE + 256, sizeof(r), false) == -EPERM);
    r = scsi_record(1, inquiry, 6, data, 36); r.direction = CIUKI_CD_SCSI_DATA_OUT;
    CHECK(scsi_ctl(&proc, &r) == -EPERM);
    r = scsi_record(1, inquiry, 6, 0, 0); r.direction = CIUKI_CD_SCSI_DATA_OUT;   /* no data: still a data-out record */
    CHECK(scsi_ctl(&proc, &r) == -EPERM && f.packets == issued && !f.locked);
    /* The administrator: lock and unlock, logged once per opcode. */
    captured_logs[0] = 0; capture_logs = true;
    r = scsi_record(1, lock, 6, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && f.locked == 1 && f.packets == issued + 1);
    CHECK(d->passthrough_admin[0x1e >> 5] & (1u << (0x1e & 31)));
    r = scsi_record(1, unlock, 6, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && !f.locked && f.packets == issued + 2);
    capture_logs = false;
    CHECK(log_count("opcode=1e stage=administrator") == 1);   /* round 5 (R2-6): once, by atapi_opcode_once */
    /* A listed command is the same request for an administrator; marked
     * DATA_OUT with data it is malformed (EINVAL, before any packet). */
    r = scsi_record(1, inquiry, 6, data, 36);
    CHECK(scsi_admin(&proc, &r) == 0 && r.done == 36 && cd_user[4096] == 5 && !(d->passthrough_admin[0] & 1u << 0x12));
    issued = f.packets;
    r = scsi_record(1, inquiry, 6, data, 36); r.direction = CIUKI_CD_SCSI_DATA_OUT;
    CHECK(scsi_admin(&proc, &r) == -EINVAL);
    r = scsi_record(1, lock, 6, 0, 0); r.direction = 2; CHECK(scsi_admin(&proc, &r) == -EINVAL);
    r = scsi_record(1, lock, 6, 0, 0); r.reserved = 1; CHECK(scsi_admin(&proc, &r) == -EINVAL);
    CHECK(f.packets == issued);
    /* The analog audio transport: PLAY AUDIO (10), (12) and MSF set the
     * play record (the kernel then asks the drive), STOP PLAY/SCAN clears it,
     * PAUSE keeps it; MEDIA_CD_TRAY's eject is held back while it plays. */
    const uint8_t play10[10] = { 0x45, 0, 0, 0, 0, 100, 0, 0, 75, 0 };
    const uint8_t play12[12] = { 0xa5, 0, 0, 0, 0, 100, 0, 0, 0, 75, 0, 0 };
    const uint8_t playmsf[10] = { 0x47, 0, 0, 0, 2, 0, 0, 4, 0, 0 };
    const uint8_t pause[10] = { 0x4b, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, stop[12] = { 0x4e };
    unsigned plays = f.play_packets, subq = f.subchannel_packets;
    r = scsi_record(1, play10, 10, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && d->cd_playing && f.audio_status == 0x11 && f.play_packets == plays + 1);
    CHECK(f.subchannel_packets == subq + 1 && f.cdb[0] == 0x42);
    struct ciuki_media_cd_tray tr = { .version = 1, .size = sizeof(tr), .slot = 1, .generation = d->block.media_generation,
                                      .action = CIUKI_CD_TRAY_OPEN };
    issued = f.packets;
    CHECK(cd_ctl(&proc, MEDIA_CD_TRAY, &tr, sizeof(tr)) == -EBUSY && f.packets == issued);
    r = scsi_record(1, pause, 10, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && d->cd_playing && f.audio_status == 0x12);
    r = scsi_record(1, stop, 12, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && !d->cd_playing && f.audio_status == 0x13);
    r = scsi_record(1, play12, 12, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && d->cd_playing && f.play_packets == plays + 2);
    r = scsi_record(1, stop, 12, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && !d->cd_playing);
    r = scsi_record(1, playmsf, 10, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && d->cd_playing && f.play_packets == plays + 3 && f.play_start[1] == 2 && f.play_end[1] == 4);
    /* An eject during play is sent, as Windows XP sends it: the drive ends
     * the play, the record follows the drive, and the media poller sees the
     * medium go and, after a load, come back with a new generation. */
    uint32_t gen = d->block.media_generation;
    const uint8_t eject[6] = { 0x1b, 0, 0, 0, 2, 0 }, load[6] = { 0x1b, 0, 0, 0, 3, 0 }, halt[6] = { 0x1b, 0, 0, 0, 0, 0 };
    r = scsi_record(1, eject, 6, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && f.no_medium && !d->cd_playing && f.audio_status == 0x15);
    CHECK(atapi_ready(d) && d->media == ATAPI_NO_MEDIUM && d->block.media_generation > gen);
    r = scsi_record(1, load, 6, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && !f.no_medium);
    int ready = -1;
    for (unsigned i = 0; i < 3 && ready; i++) ready = atapi_ready(d);
    CHECK(!ready && d->media == ATAPI_READY);
    r = scsi_record(1, halt, 6, 0, 0);                                      /* stop the spindle */
    CHECK(scsi_admin(&proc, &r) == 0 && f.cdb[0] == 0x1b && !f.cdb[4] && d->media == ATAPI_READY);
    /* Data-out: WRITE(10) of two blocks and MODE SELECT(10). The bytes are
     * copied in before the command, reach the drive in order, and nothing
     * is copied back; done is what the drive took. */
    for (unsigned i = 0; i < 4096; i++) cd_user[4096 + i] = (uint8_t)(i * 7 + 3);
    const uint8_t write10[10] = { 0x2a, 0, 0, 0, 0, 50, 0, 0, 2, 0 };
    unsigned outs = f.out_received;
    r = scsi_record(1, write10, 10, data, 4096); r.direction = CIUKI_CD_SCSI_DATA_OUT;
    CHECK(scsi_admin(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && r.done == 4096 && !r.overrun);
    CHECK(f.out_received == outs + 4096 && !memcmp(f.bytes, cd_user + 4096, 4096));
    bool kept = true; for (unsigned i = 0; i < 4096; i++) if (cd_user[4096 + i] != (uint8_t)(i * 7 + 3)) kept = false;
    CHECK(kept);
    const uint8_t select10[10] = { 0x55, 0x10, 0, 0, 0, 0, 0, 0, 24, 0 };
    r = scsi_record(1, select10, 10, data, 24); r.direction = CIUKI_CD_SCSI_DATA_OUT;
    CHECK(scsi_admin(&proc, &r) == 0 && r.done == 24 && f.out_received == outs + 4096 + 24 && !memcmp(f.bytes, cd_user + 4096, 24));
    /* A read-only data-out buffer (a const parameter list) is enough: the
     * kernel only reads it; a data-in command into the same read-only pages
     * is EFAULT before any packet. */
    cd_user_ro_base = CD_USER_BASE + 4096; cd_user_ro_bytes = 4096;
    r = scsi_record(1, select10, 10, data, 24); r.direction = CIUKI_CD_SCSI_DATA_OUT;
    CHECK(scsi_admin(&proc, &r) == 0 && r.done == 24 && f.out_received == outs + 4096 + 48 && !memcmp(f.bytes, cd_user + 4096, 24));
    issued = f.packets;
    r = scsi_record(1, inquiry, 6, data, 36); CHECK(scsi_admin(&proc, &r) == -EFAULT && f.packets == issued);
    r = scsi_record(1, inquiry, 6, data, 36); CHECK(scsi_ctl(&proc, &r) == -EFAULT && f.packets == issued);
    cd_user_ro_base = cd_user_ro_bytes = 0;
    /* A data-out fault in the caller's buffer: EFAULT before any packet. */
    issued = f.packets;
    r = scsi_record(1, select10, 10, data, 24); r.direction = CIUKI_CD_SCSI_DATA_OUT;
    memcpy(cd_user + 256, &r, sizeof(r)); cd_user_calls = 0; cd_user_fail_at = 2;
    CHECK(media_cd_scsi_devctl(&proc, &optical_store, CD_USER_BASE + 256, sizeof(r), true) == -EFAULT);
    cd_user_fail_at = 0;
    CHECK(f.packets == issued && !cd_bounce_pages_out && cd_bounce_allocs == cd_bounce_frees);
    /* A vendor-specific command: the drive's bytes; beyond the buffer they
     * are drained and reported as overrun; it gets the medium deadline (the
     * drive holds BSY 12 s, beyond the 2 s of an ordinary command). */
    const uint8_t vendor[12] = { 0xd8, 0, 0, 0, 0, 0, 0, 0, 0, 100 };
    memset(cd_user + 4096, 0xcc, 128);
    r = scsi_record(1, vendor, 12, data, 64);
    CHECK(scsi_admin(&proc, &r) == 0 && r.done == 64 && r.overrun == 36 && cd_user[4096] == 1 && cd_user[4096 + 63] == (uint8_t)(63 * 3 + 1));
    CHECK(cd_user[4096 + 64] == 0xcc && f.host_limit == 0xfffe);
    r = scsi_record(1, vendor, 12, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && !r.done && r.overrun == 100);
    f.vendor_busy_ms = 12000;
    uint64_t t0 = g_ticks;
    r = scsi_record(1, vendor, 12, data, 128);
    CHECK(scsi_admin(&proc, &r) == 0 && r.done == 100 && g_ticks - t0 >= 12000 && g_ticks - t0 < 12100);
    CHECK(f.vendor_packets == 3 && !d->block.quarantined && !f.disk.channel.stopped);
    /* Round 5 (review R2-4): SPTI's TimeOutValue. An administrator's command
     * that runs 45 s (a BLANK or FORMAT without Immed) completes with a
     * TimeOutValue of 60 s; a TimeOutValue shorter than the kernel's own
     * deadline (1 s for a 12 s command) never shortens it; above 30 hours the
     * record is EINVAL before any packet, for both roles. */
    unsigned resets_t = f.disk.resets;
    f.vendor_busy_ms = 45000;
    t0 = g_ticks;
    r = scsi_record(1, vendor, 12, data, 128); r.timeout_seconds = 60;
    CHECK(scsi_admin(&proc, &r) == 0 && r.done == 100 && g_ticks - t0 >= 45000 && g_ticks - t0 < 45100);
    f.vendor_busy_ms = 12000;
    t0 = g_ticks;
    r = scsi_record(1, vendor, 12, data, 128); r.timeout_seconds = 1;
    CHECK(scsi_admin(&proc, &r) == 0 && r.done == 100 && g_ticks - t0 >= 12000 && g_ticks - t0 < 12100);
    CHECK(f.vendor_packets == 5 && !d->block.quarantined && f.disk.resets == resets_t);
    issued = f.packets;
    r = scsi_record(1, vendor, 12, data, 128); r.timeout_seconds = CIUKI_CD_SCSI_TIMEOUT_MAX + 1;
    CHECK(scsi_admin(&proc, &r) == -EINVAL);
    r = scsi_record(1, inquiry, 6, data, 36); r.timeout_seconds = CIUKI_CD_SCSI_TIMEOUT_MAX + 1;
    CHECK(scsi_ctl(&proc, &r) == -EINVAL && f.packets == issued);
    {
        struct atapi_passthrough pt;
        CHECK(atapi_passthrough_full(d, vendor, 12, 0, 0, false, ATAPI_PT_TIMEOUT_MAX_S + 1, &pt) == -FS_EINVAL && f.packets == issued);
    }
    /* A non-administrator keeps the kernel's deadline: a listed READ(10)
     * whose drive spins up for 45 s times out at the medium deadline (30 s)
     * whatever TimeOutValue says. */
    {
        uint8_t read1[10] = { 0x28, 0, 0, 0, 0, 40, 0, 0, 1, 0 };
        f.spinup_ms = 45000;
        t0 = g_ticks;
        r = scsi_record(1, read1, 10, data, 2048); r.timeout_seconds = 60;
        /* EIO (an honoured TimeOutValue would have completed at 45 s); the
         * libata EH that follows the timeout waits for the drive's BSY. */
        CHECK(scsi_ctl(&proc, &r) == -EIO && g_ticks - t0 >= ATAPI_MEDIUM_MS);
        f.spinup_ms = 0; f.busy_until = 0;
        int up = -1;
        for (unsigned i = 0; i < 3 && up; i++) up = atapi_ready(d);
        CHECK(!up && !d->block.quarantined);
    }
    /* Round 5 (review R2-6): an administrator's DATA_OUT with no buffer is a
     * command without data, as Windows XP SPTI sends DataTransferLength 0
     * with no data-transfer flag: the tray lock reaches the drive. */
    r = scsi_record(1, lock, 6, 0, 0); r.direction = CIUKI_CD_SCSI_DATA_OUT;
    CHECK(scsi_admin(&proc, &r) == 0 && r.status == CIUKI_CD_SCSI_GOOD && f.locked == 1 && !r.done);
    r = scsi_record(1, unlock, 6, 0, 0);
    CHECK(scsi_admin(&proc, &r) == 0 && !f.locked);
    /* Protocol violations are transport failures (EIO), never data: a
     * WRITE(10) marked DATA_IN meets a data-out phase; a drive that asks for
     * more data-out than the buffer holds. */
    r = scsi_record(1, write10, 10, data, 4096);
    unsigned eh_failures = d->eh.failures, resets = f.disk.resets;   /* not `failures`: CHECK's counter */
    CHECK(scsi_admin(&proc, &r) == -EIO && !cd_bounce_pages_out);
    CHECK(d->eh.failures == eh_failures + 1 && f.disk.resets > resets && !d->block.quarantined);   /* libata EH, the unit kept */
    r = scsi_record(1, write10, 10, data, 2048); r.direction = CIUKI_CD_SCSI_DATA_OUT;
    CHECK(scsi_admin(&proc, &r) == -EIO && !cd_bounce_pages_out && d->eh.failures == eh_failures + 2);
    r = scsi_record(1, inquiry, 6, data, 36);                              /* the drive still answers */
    CHECK(scsi_admin(&proc, &r) == 0 && r.done == 36);
    CHECK(!d->media_writes && cd_bounce_allocs == cd_bounce_frees);
    cd_bounce_mode = false;
    storage_destroy(&optical_store);
    puts("PASS fx-safedisc round 4 MEDIA_CD_SCSI administrators: tray lock/unlock, PLAY AUDIO (10)/(12)/MSF, PAUSE and STOP with the play record following, eject during play and load seen by the media poller, spindle stop, WRITE(10) and MODE SELECT(10) data-out copied in before the command (a read-only buffer enough, data-in into it EFAULT), a vendor command drained and given the medium deadline, direction mismatch and data-out beyond the buffer EIO; non-administrators keep the read-only list and no data-out");
    puts("PASS fx-safedisc round 5 MEDIA_CD_SCSI TimeOutValue: an administrator's 45 s command completes with TimeOutValue 60, a shorter TimeOutValue never shortens the kernel's deadline, above 30 hours EINVAL for both roles before any packet, a non-administrator keeps the medium deadline; an administrator's DATA_OUT of 0 bytes sent without data");
}
