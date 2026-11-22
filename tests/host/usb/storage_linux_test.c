/* fx-usbstick: usb_storage.c against Linux v6.12 usb-storage and sd
 * behaviour, over the storage_test.c BOT device model (packet facade and
 * the real UHCI TD engine). Quirk table built from the unmodified
 * third_party/linux-usb-storage/drivers/usb/storage/unusual_devs.h.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main storage_fixture_main
#include "storage_test.c"
#undef main
#include <ciuki/usb_quirks.h>
#include <pthread.h>
#include <time.h>
#ifndef UNUSUAL_DEVS_ENTRIES
#error "storage_run.sh passes the entry count of the vendored unusual_devs.h"
#endif

static void device_id(uint16_t vendor, uint16_t product, uint16_t bcd)
{ device()->vendor=vendor; device()->product=product; device()->storage.bcd_device=bcd; }
static int entry_of(uint16_t vendor, uint16_t product, uint16_t bcd)
{ return usb_storage_quirk_match(vendor,product,bcd,0,USB_SC_SCSI,USB_PR_BULK); }
static void fill_window(uint8_t seed)
{ for(unsigned i=0;i<sizeof(m.window);i++) m.window[i]=(uint8_t)(i*7u+seed); }

static void quirk_table(void)
{
    /* usual-tables.c: one usb_device_id per UNUSUAL_DEV/COMPLIANT_DEV/
     * USUAL_DEV line, the SDDR-09 entries included (no subdriver). */
    assert(usb_storage_usb_id_count==UNUSUAL_DEVS_ENTRIES);
    const struct usb_device_id *last=&usb_storage_usb_ids[usb_storage_usb_id_count-1];
    assert(last->match_flags==(USB_DEVICE_ID_MATCH_INT_CLASS|USB_DEVICE_ID_MATCH_INT_SUBCLASS|USB_DEVICE_ID_MATCH_INT_PROTOCOL));
    assert(last->bInterfaceClass==8 && last->bInterfaceSubClass==USB_SC_SCSI && last->bInterfaceProtocol==USB_PR_BULK);
    assert(!usb_storage_usb_ids[usb_storage_usb_id_count].match_flags); /* terminator */
    static const struct { uint16_t vendor, product, bcd; uint32_t flags; bool device; } cases[]={
        {0x03eb,0x2002,0x0100,US_FL_IGNORE_RESIDUE,true},             /* ATMEL SND1 Storage */
        {0x03eb,0x2002,0x0101,0,false},                                /* outside its bcdDevice range */
        {0x04ce,0x0002,0x0000,US_FL_FIX_CAPACITY|US_FL_BULK_IGNORE_TAG,true}, /* ScanLogic 0000-026b */
        {0x04ce,0x0002,0x026b,US_FL_FIX_CAPACITY|US_FL_BULK_IGNORE_TAG,true},
        {0x04ce,0x0002,0x026c,US_FL_FIX_CAPACITY,true},                /* ScanLogic 026c */
        {0x04ce,0x0002,0x026d,0,false},
        {0xe5b7,0x0811,0x0100,US_FL_IGNORE_DEVICE,true},               /* JieLi BR21 */
        {0x0409,0x0040,0x1234,US_FL_SINGLE_LUN,true},                  /* NEC 0000-9999 */
        {0x0421,0x0019,0x0600,US_FL_MAX_SECTORS_64,true},              /* Nokia 6288 0592-0610 */
        {0x0421,0x0019,0x0591,0,false},
        {0x04fc,0x80c2,0x0100,US_FL_BULK32,true},
        {0x174c,0x55aa,0x0100,US_FL_NEEDS_CAP16,true},                 /* ASMedia */
        {0x054c,0x02a5,0x0100,US_FL_NO_READ_CAPACITY_16,true},
        {0xed06,0x4500,0x0001,US_FL_CAPACITY_HEURISTICS,true},         /* DataStor USB4500 */
        {0x0951,0x1697,0x0100,US_FL_NO_WP_DETECT,true},
        {0x090c,0x6000,0x0100,US_FL_INITIAL_READ10,true},
        {0x1949,0x0004,0x0000,US_FL_SENSE_AFTER_SYNC,true},            /* Amazon Kindle */
        {0x067b,0x1063,0x0100,US_FL_BAD_SENSE,true},
        {0x4971,0x8024,0x0000,US_FL_ALWAYS_SYNC,true},
        {0x0781,0x5567,0x0100,0,false},                                /* an ordinary 64 GB stick */
    };
    for(unsigned i=0;i<ARRAY_SIZE(cases);i++) {
        int k=entry_of(cases[i].vendor,cases[i].product,cases[i].bcd);
        assert(k>=0 && (unsigned)k<usb_storage_usb_id_count);
        const struct usb_device_id *id=&usb_storage_usb_ids[k];
        if(cases[i].device) assert((id->match_flags & USB_DEVICE_ID_MATCH_VENDOR) && id->idVendor==cases[i].vendor &&
                                   id->idProduct==cases[i].product && id->bcdDevice_lo<=cases[i].bcd && id->bcdDevice_hi>=cases[i].bcd);
        else assert(id==last);
        assert(id->driver_info==cases[i].flags);
    }
    /* usb.c us_unusual_dev_list[] is parallel: names, overrides, init. */
    int k=entry_of(0x03f0,0x0107,0x0200);
    assert(k>=0 && !strcmp(us_unusual_dev_list[k].vendorName,"HP") && !strcmp(us_unusual_dev_list[k].productName,"CD-Writer+"));
    assert(us_unusual_dev_list[k].useProtocol==USB_SC_8070 && us_unusual_dev_list[k].useTransport==USB_PR_CB);
    k=entry_of(0x12d1,0x1001,0x0000);
    assert(k>=0 && us_unusual_dev_list[k].initFunction && !strcmp(us_unusual_dev_list[k].initFunction,"usb_stor_huawei_e220_init"));
    k=entry_of(0x03eb,0x2002,0x0100);
    assert(!us_unusual_dev_list[k].initFunction && us_unusual_dev_list[k].useProtocol==USB_SC_DEVICE);
    /* driver.c usb_match_one_id_intf: a vendor-specific device class does
     * not match the interface-class (USUAL_DEV) entries, only entries that
     * name the vendor. */
    assert(usb_storage_quirk_match(0x0781,0x5567,0x0100,0xff,USB_SC_SCSI,USB_PR_BULK)==-1);
    assert(usb_storage_quirk_match(0x03eb,0x2002,0x0100,0xff,USB_SC_SCSI,USB_PR_BULK)==entry_of(0x03eb,0x2002,0x0100));
    printf("PASS fx-usbstick quirk table: %u entries from unusual_devs.h (Linux v6.12), first match wins, bcdDevice ranges, overrides, init names, vendor-class rule\n",
           usb_storage_usb_id_count);
}

static void claim(void)
{
    /* IGNORE_DEVICE: never claimed, no command, not quarantined. */
    setup(getenv("FAT16"),false);device_id(0xe5b7,0x0811,0x0100);
    assert(usb_storage_attach(device())==-FS_ENXIO && !m.commands && !m.max_lun_requests && !m.packets);
    assert(!device()->storage.bound && !device()->quarantined && !block()->quarantined && !strcmp(device()->reason,"storage_unclaimed"));
    assert(strstr(records,"[usb-storage] unclaimed addr=1 vid:pid=e5b7:0811 reason=ignore_device"));
    usb_storage_service(&m.h);assert(!storage_get()->vfs.volumes[4]);cleanup();
    /* A CB/8070i override (HP CD-Writer+): no transport here, unclaimed. */
    setup(getenv("FAT16"),false);device_id(0x03f0,0x0107,0x0200);
    assert(usb_storage_attach(device())==-FS_ENXIO && !m.commands && !device()->storage.bound && !device()->quarantined);
    assert(strstr(records,"reason=unsupported_transport subclass=05 protocol=01"));cleanup();
    /* Vendor-specific device class without a vendor entry. */
    setup(getenv("FAT16"),false);device_id(0x0781,0x5567,0x0100);device()->class_code=0xff;
    assert(usb_storage_attach(device())==-FS_ENXIO && !m.commands && strstr(records,"reason=no_id_match"));cleanup();
    /* fx-usbstick round 2: the entry's init function runs before GET MAX
     * LUN (usb_stor_acquire_resources), Huawei E220: SET_FEATURE(1). */
    setup(getenv("FAT16"),false);device_id(0x12d1,0x1001,0x0000);attach();
    static const uint8_t feature[8]={0x00,0x03,0x01,0x00,0x00,0x00,0x00,0x00};
    assert(device()->storage.online && strstr(records,"init=usb_stor_huawei_e220_init") &&
           strstr(records,"[usb-storage] unusual_dev addr=1 vendor=\"HUAWEI MOBILE\" product=\"Mass Storage\""));
    assert(m.setup_count==2 && !memcmp(m.setups[0],feature,8) && m.setups[1][0]==0xa1 && m.setups[1][1]==0xfe);cleanup();
    /* An ordinary stick: the USUAL_DEV(SCSI, BULK) entry, flags 0, GET MAX LUN sent. */
    setup(getenv("FAT16"),false);device_id(0x0781,0x5567,0x0100);attach();
    assert(m.max_lun_requests==1 && !device()->storage.quirks && strstr(records,"kind=usual_dev subclass=06 protocol=50 flags=00000000 init=none"));
    cleanup();
    /* SINGLE_LUN: GET MAX LUN is not sent (usb_stor_scan_dwork). */
    setup(getenv("FAT16"),false);device_id(0x0409,0x0040,0x0100);attach();
    assert(!m.max_lun_requests && device()->storage.online && strstr(records,"max_lun=0 selected=0 source=quirk"));cleanup();
    /* GO_SLOW is only kept at high speed (get_device_info). */
    setup(getenv("FAT16"),false);device_id(0x059f,0x0643,0x0000);attach();
    assert(device()->storage.online && !(device()->storage.quirks & US_FL_GO_SLOW) && strstr(records,"flags=00000100"));cleanup();
    puts("PASS fx-usbstick claim (usb.c storage_probe/get_device_info): IGNORE_DEVICE and unsupported transports unbound without commands, vendor-class rule, init run before GET MAX LUN, SINGLE_LUN skips GET MAX LUN, GO_SLOW dropped at full speed");
}

static void capacity(void)
{
    const char *path=getenv("FAT16");
    /* A 64 GB stick: 125,045,424 blocks, READ CAPACITY(10) exact, READ(10). */
    const uint64_t stick=125045424u;
    setup(path,false);use_uhci();device_id(0x0781,0x5567,0x0100);m.rc10_lba=(uint32_t)(stick-1);
    m.window_lba=stick-64;fill_window(3);attach();
    struct usb_storage *s=&device()->storage;
    assert(block()->capacity==stick && !s->use_16_for_rw && !m.rc16_commands);
    assert(strstr(records,"capacity addr=1 sectors=125045424 reported=125045424 block=512 source=rc10 cdb=10"));
    uint8_t *buf=malloc(128*512);assert(buf);
    unsigned reads=m.read_commands;
    assert(!block()->read(block(),stick-1,1,buf) && m.last_rw[0]==0x28 && m.last_rw_lba==stick-1 && m.last_cdb_len==10);
    assert(!memcmp(buf,m.window+63*512,512) && m.read_commands==reads+1);
    /* last_sector_bug: 8 blocks up to the threshold, then one per command. */
    reads=m.read_commands;
    assert(!block()->read(block(),stick-16,16,buf) && m.read_commands==reads+9 && !memcmp(buf,m.window+48*512,16*512));
    /* A command crossing capacity-8 is split as sd_setup_read_write_cmnd
     * does with last_sector_bug: (cap-10, 2 blocks), then one block each. */
    reads=m.read_commands;
    assert(!block()->read(block(),stick-10,4,buf) && m.read_commands==reads+3 && !memcmp(buf,m.window+54*512,4*512));
    assert(m.last_rw[0]==0x28 && m.last_rw_lba==stick-7 && m.last_rw_count==1);
    /* Writes follow the same rule (and the qualified read length). */
    unsigned writes=m.writes;memset(buf,0x6c,8*512);
    assert(!block()->write(block(),stick-12,8,buf) && m.writes==writes+5 && m.last_rw[0]==0x2a);
    assert(m.last_rw_lba==stick-5 && m.last_rw_count==1 && !memcmp(m.window+52*512,buf,8*512));
    assert(block()->read(block(),stick,1,buf)==-FS_EINVAL);
    free(buf);cleanup();
    /* RC10 0xffffffff -> READ CAPACITY(16): a 3 TiB disk, READ(16)/WRITE(16)
     * for every command (sd use_16_for_rw), LBAs above 2^32. */
    const uint64_t big=3ull*1024*1024*1024*1024/512, high=1ull<<32;
    setup(path,false);use_uhci();m.rc10_lba=UINT32_MAX;m.rc16_sectors=big;m.window_lba=high;fill_window(9);attach();
    s=&device()->storage;
    assert(block()->capacity==big && s->use_16_for_rw && m.rc10_commands==1 && m.rc16_commands==1);
    assert(strstr(records,"capacity addr=1 very_big=1 cmd=9e") && strstr(records,"sectors=6442450944 reported=6442450944 block=512 source=rc16 cdb=16"));
    uint8_t data[4*512],back[4*512];
    assert(!block()->read(block(),high+5,3,back) && m.last_rw[0]==0x88 && m.last_cdb_len==16);
    assert(m.last_rw_lba==high+5 && m.last_rw_count==3 && be32(m.last_rw+2)==1 && be32(m.last_rw+6)==5 && be32(m.last_rw+10)==3);
    assert(!memcmp(back,m.window+5*512,3*512));
    for(unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)(0xc3^i);
    writes=m.writes;
    assert(!block()->write(block(),high+10,2,data) && m.writes==writes+1 && m.last_rw[0]==0x8a && m.last_rw_lba==high+10);
    assert(!memcmp(m.window+10*512,data,2*512));
    assert(!block()->read(block(),0,1,back) && m.last_rw[0]==0x88 && !memcmp(back,m.image,512));
    assert(m.rw16_commands==4);cleanup(); /* and the bind's block-zero READ(16) */
    /* RC16 refused (ILLEGAL REQUEST 20h): "Using 0xffffffff as device size". */
    setup(path,false);m.rc10_lba=UINT32_MAX;attach();
    assert(block()->capacity==high && m.rc16_commands==1 && strstr(records,"source=rc10_max"));cleanup();
    /* NO_READ_CAPACITY_16: RC10 0xffffffff means no medium ("they really
     * mean no media is present"), no RC16; round 2 (I2): bound with an
     * empty letter as sd keeps the zero-capacity disk. */
    setup(path,false);device_id(0x054c,0x02a5,0x0100);m.rc10_lba=UINT32_MAX;attach();
    assert(!m.rc16_commands && !block()->quarantined && !block()->capacity && device()->storage.online &&
           !m.read_commands && !m.modes && strstr(records,"sectors=0 reported=0"));cleanup();
    /* NEEDS_CAP16: RC16 first only above SPC-2 (sd_try_rc16_first). */
    for(unsigned version=4;version<=6;version+=2) for(unsigned refuse=0;refuse<2;refuse++) {
        if(version==4 && refuse) continue;
        setup(path,false);device_id(0x174c,0x55aa,0x0100);m.inquiry_version=version;
        uint64_t sectors=m.bytes/512;m.rc16_sectors=refuse ? 0 : sectors;attach();
        assert(block()->capacity==sectors);
        if(version==4) assert(m.rc10_commands==1 && !m.rc16_commands);
        else if(!refuse) assert(!m.rc10_commands && m.rc16_commands==1 && strstr(records,"source=rc16 cdb=10"));
        else assert(m.rc10_commands==1 && m.rc16_commands==1 && strstr(records,"source=rc10 cdb=10"));
        cleanup();
    }
    /* FIX_CAPACITY decrements; CAPACITY_HEURISTICS decrements an odd count;
     * the Nokia/Nikon/Pentax/Motorola vendor default (scsiglue.c). */
    static const struct { uint16_t vendor, product, bcd; uint32_t lba; uint64_t expect; } fixes[]={
        {0x04ce,0x0002,0x026c,4000,4000},  /* FIX_CAPACITY: 4001 reported */
        {0xed06,0x4500,0x0001,4000,4000},  /* heuristics: 4001 is odd */
        {0xed06,0x4500,0x0001,4001,4002},  /* heuristics: 4002 is even */
        {0x0421,0x0001,0x0100,4000,4000},  /* Nokia default heuristics */
        {0x0421,0x042e,0x0100,4001,4001},  /* Nokia FIX_CAPACITY entry: 4002 - 1 */
        {0x0781,0x5567,0x0100,4000,4001},  /* no quirk */
    };
    for(unsigned i=0;i<ARRAY_SIZE(fixes);i++) {
        setup(path,false);device_id(fixes[i].vendor,fixes[i].product,fixes[i].bcd);m.rc10_lba=fixes[i].lba;attach();
        assert(block()->capacity==fixes[i].expect);cleanup();
    }
    /* Block sizes: 0 is taken as 512 (sd); 4096 is accepted (round 2, I1;
     * block4k below). */
    setup(path,false);m.sector_size=0;attach();assert(block()->capacity==m.bytes/512);cleanup();
    setup(path,false);m.sector_size=4096;attach();
    assert(block()->logical_block_size==4096 && block()->capacity==m.bytes/512 && strstr(records,"block=4096"));cleanup();
    puts("PASS fx-usbstick capacity (sd_read_capacity): 64 GB stick exact with READ(10) and the last-sector split, RC10 0xffffffff -> RC16 3 TiB with READ(16)/WRITE(16) above 2^32, RC16 refusal, NO_READ_CAPACITY_16, NEEDS_CAP16 by SCSI level, FIX_CAPACITY/heuristics, block sizes");
}

static void residue(void)
{
    const char *path=getenv("FAT16");
    /* A passed, complete 36-byte INQUIRY with a residue: IGNORE_RESIDUE. */
    for(unsigned kind=0;kind<3;kind++) {
        setup(path,false);
        m.bogus_residue_cmd=kind==1 ? 0x25 : 0x12;m.bogus_residue=kind==2 ? 1000 : kind==1 ? 8 : 4;
        attach();
        struct usb_storage *s=&device()->storage;
        assert(s->online && (s->quirks & US_FL_IGNORE_RESIDUE) && block()->capacity==m.bytes/512);
        assert(strstr(records,kind==1 ? "flag=ignore_residue source=auto cmd=25" : "flag=ignore_residue source=auto cmd=12"));
        /* Later residues are ignored, as on Linux: a READ(10) with one passes. */
        m.bogus_residue_cmd=0x28;m.bogus_residue=512;uint8_t b[512];
        assert(!block()->read(block(),0,1,b) && !memcmp(b,m.image,512) && !block()->quarantined);
        cleanup();
    }
    /* Without the flag a READ(10) residue is a short command: the read
     * fails after the reset-qualified retry and quarantines (no wrong data). */
    setup(path,false);attach();m.bogus_residue_cmd=0x28;m.bogus_residue=512;uint8_t b[512];
    assert(block()->read(block(),0,1,b)<0 && block()->quarantined && strstr(records,"reason=short_command"));cleanup();
    /* A genuinely short READ CAPACITY(10) still fails, and sets no flag. */
    setup(path,false);m.capacity_bytes=4;
    assert(usb_storage_attach(device())<0 && !(device()->storage.quirks & US_FL_IGNORE_RESIDUE) && strstr(records,"reason=short_command"));cleanup();
    /* A short INQUIRY with its consistent residue is a valid INQUIRY. */
    setup(path,false);m.inquiry_bytes=20;attach();
    assert(device()->storage.online && !(device()->storage.quirks & US_FL_IGNORE_RESIDUE));cleanup();
    /* BULK_IGNORE_TAG accepts CSWs whose tag does not match. */
    setup(path,false);device_id(0x13fe,0x3600,0x0100);m.bad_tag=true;attach();
    assert(device()->storage.online && !block()->read(block(),0,1,b) && !memcmp(b,m.image,512));cleanup();
    /* A zero-length packet before the CSW is followed by a second CSW read;
     * a 13-byte CSW in place of the data stage is the status ("Device
     * skipped data phase"); a learnt odd CSW signature is accepted. */
    setup(path,false);attach();m.zlp_csw=1;
    assert(!block()->read(block(),0,1,b) && !m.zlp_csw && !block()->quarantined);cleanup();
    setup(path,false);m.skip_data_phase=true;attach();
    assert(device()->storage.online && !device()->storage.write_protected && strstr(records,"skipped_data_phase addr=1") &&
           strstr(records,"mode_sense addr=1 reason=short got=0 assume_writable=1"));
    assert(!block()->read(block(),0,1,b) && !memcmp(b,m.image,512));cleanup();
    /* BULK32: a 32-byte CBW. */
    setup(path,false);device_id(0x04fc,0x80c2,0x0100);m.cbw32=true;attach();
    assert(device()->storage.online && device()->storage.cbw_length==32 && !block()->read(block(),0,1,b));cleanup();
    puts("PASS fx-usbstick transport (usb_stor_Bulk_transport): IGNORE_RESIDUE auto-detection on INQUIRY/READ CAPACITY, residue beyond length, short READ(10) and READ CAPACITY still failing, BULK_IGNORE_TAG, 0-length CSW, skipped data phase, BULK32");
}

static void mode_sense(void)
{
    const char *path=getenv("FAT16");
    /* 192-byte MODE SENSE(6), DBD=0, page 3Fh; WP bit in the header. */
    for(unsigned bytes=4;bytes<=12;bytes+=8) {
        setup(path,false);m.wp=true;m.mode_bytes=bytes;mount_device();
        assert(device()->storage.write_protected && m.modes==1 && m.mode_alloc==192 && !m.mode10_commands);
        assert(storage_get()->volumes[4].fat.readonly && !m.writes && strstr(records,"mode=ro_write_protected"));cleanup();
    }
    /* NO_WP_DETECT and ALWAYS_SYNC skip it (skip_ms_page_3f). */
    for(unsigned kind=0;kind<2;kind++) {
        setup(path,false);m.wp=true;
        if(kind) device_id(0x4971,0x8024,0x0000); else device_id(0x0951,0x1697,0x0100);
        attach();assert(!m.modes && !device()->storage.write_protected && strstr(records,"mode_sense addr=1 reason=quirk assume_writable=1"));
        cleanup();
    }
    /* RBC override (Trumpion MP3 player): MODE SENSE(10), WP at byte 3. */
    setup(path,false);device_id(0x090a,0x1200,0x0000);m.mode10_wp=1;attach();
    assert(m.mode10_commands==1 && device()->storage.write_protected && device()->storage.subclass==USB_SC_RBC);cleanup();
    puts("PASS fx-usbstick MODE SENSE (sd_read_write_protect_flag): 192 bytes, write protect bit, NO_WP_DETECT/ALWAYS_SYNC skip, MODE SENSE(10) for RBC");
}

static void sense_and_sectors(void)
{
    const char *path=getenv("FAT16");
    /* SPC-3 and later: SANE_SENSE, 96-byte REQUEST SENSE (scsiglue.c). */
    setup(path,false);m.inquiry_version=6;m.initial_ua=1;attach();
    assert(device()->storage.online && (device()->storage.quirks & US_FL_SANE_SENSE) && m.sense_alloc==96);cleanup();
    /* More than 18 bytes of sense from an SPC-2 device sets SANE_SENSE. */
    setup(path,false);m.initial_ua=2;m.sense_additional=24;attach();
    assert((device()->storage.quirks & US_FL_SANE_SENSE) && m.sense_alloc==96 && m.request_senses==2);
    assert(strstr(records,"flag=sane_sense source=auto length=32"));cleanup();
    /* BAD_SENSE entry keeps 18 bytes. */
    setup(path,false);device_id(0x067b,0x1063,0x0100);m.inquiry_version=6;m.initial_ua=1;attach();
    assert(!(device()->storage.quirks & US_FL_SANE_SENSE) && m.sense_alloc==18);cleanup();
    /* A failed 96-byte request drops to 18 bytes and sets BAD_SENSE. */
    setup(path,false);m.inquiry_version=6;m.initial_ua=1;m.sense96_fail=true;attach();
    assert(device()->storage.online && (device()->storage.quirks & US_FL_BAD_SENSE) && m.sense_alloc==18);
    assert(strstr(records,"flag=bad_sense source=auto"));cleanup();
    /* Descriptor-format sense (72h) decodes 02/04/03: no START STOP UNIT. */
    setup(path,false);m.descriptor_sense=true;m.never_ready=true;m.not_ready_ascq=3;
    assert(usb_storage_attach(device())<0 && !m.start_stops && m.ready_commands==4 && strstr(records,"sense=02/04/03"));cleanup();
    /* MAX_SECTORS_64 (Nokia 6288) on the UHCI engine: 64-sector READ(10)s. */
    setup(path,false);use_uhci();device_id(0x0421,0x0019,0x0600);attach();
    struct usb_storage *s=&device()->storage;uint8_t *buf=malloc(128*512);assert(buf);
    assert(s->max_sectors==64);unsigned reads=m.read_commands;
    assert(!block()->read(block(),0,128,buf) && m.read_commands==reads+2 && m.max_read_sectors==64 && !memcmp(buf,m.image,128*512));
    free(buf);cleanup();
    /* FIX_INQUIRY: no INQUIRY, the entry's names. */
    setup(path,false);device_id(0x054c,0x0058,0x0123);attach();
    assert(!m.inquiries && device()->storage.online && strstr(records,"vendor=\"Sony\" product=\"PEG N760c Memory\" rev=\"0123\" source=fix_inquiry"));cleanup();
    /* INITIAL_READ10: the first READ(10) of the binding is issued twice;
     * since round 2 that is sd_read_block_zero's READ(10) at bind. */
    setup(path,false);device_id(0x090c,0x6000,0x0100);attach();uint8_t b[512];
    assert(m.read_commands==2 && strstr(records,"redo_read10 addr=1 lba=0 sectors=1 result=0"));
    reads=m.read_commands;assert(!block()->read(block(),0,1,b) && m.read_commands==reads+1);
    reads=m.read_commands;assert(!block()->read(block(),1,1,b) && m.read_commands==reads+1);cleanup();
    /* SENSE_AFTER_SYNC: REQUEST SENSE follows a good SYNCHRONIZE CACHE. */
    setup(path,false);device_id(0x1949,0x0004,0x0000);attach();
    assert(device()->storage.online && m.flushes==1 && m.request_senses==1 && blkdev_durable(block()));cleanup();
    puts("PASS fx-usbstick sense/limits: SANE_SENSE 96-byte REQUEST SENSE, BAD_SENSE, fallback, descriptor sense, MAX_SECTORS_64, FIX_INQUIRY, INITIAL_READ10, SENSE_AFTER_SYNC");
}

/* fx-usbstick round 2: sd_read_block_zero before MODE SENSE (Linux v6.12
 * sd_revalidate_disk with read_before_ms, set by scsiglue.c). */
static void block_zero(void)
{
    const char *path=getenv("FAT16");
    setup(path,false);attach();
    static const uint8_t ops[]={0x12,0x00,0x25,0x28,0x1a,0x35};
    assert(m.op_count==6 && !memcmp(m.ops,ops,sizeof(ops)) && !m.last_rw_lba && m.last_rw_count==1 && m.last_rw[0]==0x28);
    assert(strstr(records,"block_zero addr=1 cmd=28 block=512 result=0") && strstr(records,"stage=block_zero addr=1"));cleanup();
    /* Above 2^32 blocks the read is a READ(16). */
    setup(path,false);m.rc10_lba=UINT32_MAX;m.rc16_sectors=3ull<<32;attach();
    static const uint8_t big[]={0x12,0x00,0x25,0x9e,0x88,0x1a,0x35};
    assert(m.op_count==7 && !memcmp(m.ops,big,sizeof(big)) && m.rw16_commands==1 && strstr(records,"block_zero addr=1 cmd=88"));cleanup();
    /* Its result is ignored (sd ignores scsi_execute_cmd's): a CHECK
     * CONDITION, then MODE SENSE and the cache probe as usual. */
    setup(path,false);m.fail_lba0=true;attach();
    static const uint8_t failed_ops[]={0x12,0x00,0x25,0x28,0x03,0x1a,0x35};
    assert(device()->storage.online && !block()->quarantined && m.op_count==7 && !memcmp(m.ops,failed_ops,sizeof(failed_ops)));
    assert(strstr(records,"block_zero addr=1 cmd=28 block=512 result=-5") && blkdev_durable(block()));cleanup();
    /* Without a medium nothing follows TEST UNIT READY ("Without media
     * there is no reason to ask"). */
    setup(path,false);m.no_medium=true;attach();
    static const uint8_t empty[]={0x12,0x00,0x03};
    assert(m.op_count==3 && !memcmp(m.ops,empty,sizeof(empty)) && device()->storage.online);cleanup();
    puts("PASS fx-usbstick round 2 block zero (sd_read_block_zero, read_before_ms): READ(10)/READ(16) of one block after READ CAPACITY and before MODE SENSE, result ignored, none without a medium");
}

/* fx-usbstick round 2: the unusual_devs.h initialisation functions, byte
 * for byte, before GET MAX LUN (usb.c usb_stor_acquire_resources). */
static void init_functions(void)
{
    const char *path=getenv("FAT16");
    /* usb_stor_euscsi_init (Shuttle eUSCSI 04e6:000f, SCM_MULT_TARG: no GET MAX LUN). */
    setup(path,false);device_id(0x04e6,0x000f,0x0100);attach();
    static const uint8_t euscsi[8]={0x41,0x0c,0x01,0x00,0x00,0x00,0x00,0x00};
    assert(m.setup_count==1 && !memcmp(m.setups[0],euscsi,8) && !m.max_lun_requests && device()->storage.online);
    assert(strstr(records,"init addr=1 function=usb_stor_euscsi_init result=0 action=bind"));cleanup();
    /* usb_stor_huawei_e220_init (12d1:1003): SET_FEATURE, then GET MAX LUN and the bind. */
    setup(path,false);device_id(0x12d1,0x1003,0x0000);attach();
    static const uint8_t feature[8]={0x00,0x03,0x01,0x00,0x00,0x00,0x00,0x00};
    assert(m.setup_count==2 && !memcmp(m.setups[0],feature,8) && m.setups[1][1]==0xfe && device()->storage.online);cleanup();
    /* usb_stor_ucr61s2b_init (1019:0c55, bcdDevice <= 0110): its CBW and status. */
    setup(path,false);device_id(0x1019,0x0c55,0x0100);attach();
    static const uint8_t ucr[31]={0x55,0x53,0x42,0x43,0,0,0,0,0,0,0,0,0,0,12,
        0xec,0x0a,0x06,0x00,'$','P','C','C','H','I','P','S',0,0,0,0};
    assert(m.init_cbws==1 && !memcmp(m.init_cbw,ucr,31) && m.ops[0]==0xec && m.ops[1]==0x12 && device()->storage.online);cleanup();
    /* A failed activation (stalled CBW) fails the probe: unbound, not quarantined. */
    setup(path,false);device_id(0x1019,0x0c55,0x0100);m.cbw_stall=true;
    assert(usb_storage_attach(device())==-FS_ENXIO && !device()->storage.bound && !device()->quarantined && !block()->quarantined);
    assert(!m.inquiries && !strcmp(device()->reason,"storage_init_unbound") &&
           strstr(records,"function=usb_stor_ucr61s2b_init result=-6 action=unbound"));cleanup();
    /* option_ms_init (05c6:1000): its INQUIRY CBW; not an Option device: no action. */
    static const uint8_t option_inquiry[31]={0x55,0x53,0x42,0x43,0x12,0x34,0x56,0x78,0x24,0x00,0x00,0x00,0x80,0x00,0x06,0x12,
        0x00,0x00,0x00,0x24,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
    setup(path,false);device_id(0x05c6,0x1000,0x0000);attach();
    assert(m.init_cbws==1 && !memcmp(m.init_cbw,option_inquiry,31) && m.inquiries==2 && !m.rezeros && device()->storage.online);
    assert(strstr(records,"function=option_ms_init inquiry=0 genuine=0"));cleanup();
    /* A genuine Option device (0af0:6971, vendor "Option"): REZERO UNIT,
     * response and CSW reads, then the probe fails (modem mode). */
    static const uint8_t rezero[31]={0x55,0x53,0x42,0x43,0x78,0x56,0x34,0x12,0x01,0x00,0x00,0x00,0x80,0x00,0x06,0x01,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00};
    setup(path,false);device_id(0x0af0,0x6971,0x0000);m.inquiry_text="Option  GlobeTrotter    1.00";
    assert(usb_storage_attach(device())==-FS_ENXIO && m.rezeros==1 && !memcmp(m.init_cbw,rezero,31) && m.inquiries==1);
    assert(!device()->storage.bound && !device()->quarantined && m.stage==0 && strstr(records,"action=modem_mode rezero=0"));cleanup();
    /* sierra_ms_init (1199:0fff): GetSwocInfo; a Linux package (SKU 2100h) keeps mass storage. */
    static const uint8_t swoc[8]={0xc0,0x0a,0x00,0x00,0x00,0x00,60,0x00};
    setup(path,false);device_id(0x1199,0x0fff,0x0000);m.swoc_bytes=60;m.swoc[10]=0x21;attach();
    assert(m.swoc_requests==1 && !memcmp(m.setups[0],swoc,8) && device()->storage.online && strstr(records,"sku=2100 version=0000 action=mass_storage"));cleanup();
    /* No Linux package: SetSwocMode(modem), the probe fails. */
    static const uint8_t modem[8]={0x40,0x0b,0x01,0x00,0x00,0x00,0x00,0x00};
    setup(path,false);device_id(0x1199,0x0fff,0x0000);m.swoc_bytes=60;
    assert(usb_storage_attach(device())==-FS_ENXIO && m.setup_count==2 && !memcmp(m.setups[1],modem,8) && !m.inquiries && !device()->storage.bound);cleanup();
    /* A short answer is a failure (6.12.118): three queries, 2 s apart. */
    setup(path,false);device_id(0x1199,0x0fff,0x0000);m.swoc_bytes=20;uint64_t begin=m.now;
    assert(usb_storage_attach(device())==-FS_ENXIO && m.swoc_requests==3 && m.now-begin>=6000 && !m.commands && !device()->storage.bound);cleanup();
    puts("PASS fx-usbstick round 2 init functions (initializers.c, option_ms.c, sierra_ms.c): euscsi/huawei control requests, UCR-61S2B CBW, Option INQUIRY/REZERO mode switch, Sierra SWoC query and modem switch, failures unbound without quarantine");
}

/* fx-usbstick round 2 (I1): a 4096-byte logical block medium, as Linux sd
 * drives it, under the 512-byte block layer: whole blocks straight, partial
 * head/tail blocks through the bounce block (read-modify-write). */
static void block4k(void)
{
    const char *path=getenv("FAT16");
    setup(path,false);use_uhci();m.sector_size=4096;attach();
    struct usb_storage *s=&device()->storage;uint64_t blocks=m.bytes/4096,cap=block()->capacity;
    assert(block()->logical_block_size==4096 && block()->sector_size==512 && cap==blocks*8 && s->bounce && s->bounce_bytes==4096);
    assert(strstr(records,"block=4096 source=rc10") && strstr(records,"block_zero addr=1 cmd=28 block=4096 result=0") && m.last_rw_count==1);
    uint8_t *buf=malloc(128*512),*expect=malloc(24*512);assert(buf && expect);
    unsigned reads=m.read_commands;
    assert(!block()->read(block(),8,8,buf) && m.read_commands==reads+1 && m.last_rw_lba==1 && m.last_rw_count==1 && !memcmp(buf,m.image+8*512,8*512));
    reads=m.read_commands;
    assert(!block()->read(block(),0,128,buf) && m.read_commands==reads+1 && m.last_rw_count==16 && !memcmp(buf,m.image,128*512));
    /* Partial head: sectors 3-4 of block 0. Head, whole and tail: 6-17. */
    reads=m.read_commands;
    assert(!block()->read(block(),3,2,buf) && m.read_commands==reads+1 && !m.last_rw_lba && !memcmp(buf,m.image+3*512,2*512));
    reads=m.read_commands;
    assert(!block()->read(block(),6,12,buf) && m.read_commands==reads+3 && !memcmp(buf,m.image+6*512,12*512));
    /* One sector inside block 1: READ then WRITE of the block, neighbours kept. */
    memcpy(expect,m.image+8*512,8*512);memset(buf,0xa5,512);memcpy(expect+512,buf,512);
    unsigned writes=m.writes;reads=m.read_commands;
    assert(!block()->write(block(),9,1,buf) && m.writes==writes+1 && m.read_commands==reads+1);
    assert(m.last_rw[0]==0x2a && m.last_rw_lba==1 && m.last_rw_count==1 && !memcmp(m.image+8*512,expect,8*512));
    /* Sectors 4-19: block 0 and 2 read-modify-write, block 1 written whole. */
    for(unsigned i=0;i<16*512;i++) buf[i]=(uint8_t)(i*13+1);
    memcpy(expect,m.image,24*512);memcpy(expect+4*512,buf,16*512);
    writes=m.writes;reads=m.read_commands;
    assert(!block()->write(block(),4,16,buf) && m.writes==writes+3 && m.read_commands==reads+2 && !memcmp(m.image,expect,24*512));
    /* The read of a read-modify-write fails (MEDIUM ERROR): no write is issued. */
    m.data_stall=true;writes=m.writes;memcpy(expect,m.image+8*512,8*512);
    assert(block()->write(block(),9,1,buf)==-FS_EIO && m.writes==writes && !block()->quarantined && s->online);
    assert(!memcmp(m.image+8*512,expect,8*512) && strstr(records,"command_error addr=1 cmd=28 lba=8 sectors=8 sense=03/11/00"));
    /* The last block, and the last-sector rule counted in logical blocks:
     * 16 blocks ending at the end are 8 up to capacity-8, then one each. */
    reads=m.read_commands;
    assert(!block()->read(block(),cap-1,1,buf) && m.read_commands==reads+1 && m.last_rw_lba==blocks-1 && !memcmp(buf,m.image+(cap-1)*512,512));
    reads=m.read_commands;
    assert(!block()->read(block(),cap-128,128,buf) && m.read_commands==reads+9 && !memcmp(buf,m.image+(cap-128)*512,128*512));
    writes=m.writes;memset(buf,0x3c,512);
    assert(!block()->write(block(),cap-2,1,buf) && m.writes==writes+1 && m.last_rw_lba==blocks-1 && m.last_rw_count==1);
    assert(!memcmp(m.image+(cap-2)*512,buf,512) && block()->read(block(),cap,1,buf)==-FS_EINVAL);
    free(buf);free(expect);cleanup();
    /* 1024- and 2048-byte blocks. */
    for(unsigned size=1024;size<=2048;size*=2) {
        setup(path,false);m.sector_size=size;attach();uint8_t b[3*512];
        assert(block()->logical_block_size==size && block()->capacity==m.bytes/512);
        assert(!block()->read(block(),1,3,b) && !memcmp(b,m.image+512,3*512));
        memset(b,0x77,512);assert(!block()->write(block(),1,1,b) && !memcmp(m.image+512,b,512));cleanup();
    }
    puts("PASS fx-usbstick round 2 4 KiB logical blocks (I1): capacity in 512-byte sectors, whole-block READ/WRITE, partial head/tail bounce reads, read-modify-write writes, failed read issues no write, last block and last-sector rule in logical blocks, 1024/2048");
}

/* fx-usbstick round 2 (I2): card readers and removable media. */
static char letter_path[16];
static const char *on_letter(const char *name) { snprintf(letter_path,sizeof(letter_path),"%c:/%s",'A'+usb_letter(),name); return letter_path; }
static void read_short(void)
{
    struct vfs_table table;assert(usb_letter()>=4 && !vfs_table_init(&storage_get()->vfs,&table,(unsigned)usb_letter()));
    int fd=vfs_open(&table,on_letter("SHORT.BIN"),VFS_READ,VFS_DENY_NONE,0);assert(fd>=0);
    uint8_t data[64];size_t got;assert(!vfs_read(&table,fd,data,sizeof(data),&got) && got==sizeof(data));
    assert(!vfs_close(&table,fd));vfs_table_destroy(&table);
}
static volatile bool worker_stop;
static void *worker_main(void *arg)
{
    (void)arg;
    struct timespec pause={0,500000};
    while(!worker_stop) { usb_storage_service(&m.h); m.now++; nanosleep(&pause,NULL); }
    return NULL;
}
static void card_reader(void)
{
    const char *path=getenv("FAT16");
    char fat12[512];snprintf(fat12,sizeof(fat12),"%s",path);char *n=strstr(fat12,"fat16");assert(n);memcpy(n,"fat12",5);
    /* An empty reader binds and publishes an empty letter. */
    setup(path,false);m.no_medium=true;attach();usb_storage_service(&m.h);
    struct usb_storage *s=&device()->storage;struct storage *st=storage_get();
    assert(s->published && s->online && !s->medium_present && s->removable && !block()->capacity && stub_empty_letters==1);
    assert(strstr(records,"[usb-storage] ready addr=1 sectors=0") && strstr(records,"mode=no_medium") && strstr(records,"volume addr=1 medium=0 letter=empty"));
    /* mount.c (D2): the reader's letter, no volume, "not ready". */
    assert(!st->volumes[4].present && st->volumes[4].no_media && vfs_drive_slot(&st->vfs,4)==VFS_SLOT_REMOVABLE);
    assert(st->volumes[4].part.parent==block() && !st->vfs.volumes[4]);
    /* Polled every 2 s (systemd events_dfl_poll_msecs); no change is reported. */
    unsigned tur=m.ready_commands;usb_storage_service(&m.h);assert(m.ready_commands==tur+1);
    m.now+=1000;usb_storage_service(&m.h);assert(m.ready_commands==tur+1);
    m.now+=1000;usb_storage_service(&m.h);assert(m.ready_commands==tur+2 && !stub_media_changed_calls);
    assert(usb_storage_media_poll(block(),1000)==-FS_ENXIO && !stub_media_changed_calls && m.ready_commands==tur+3);
    /* A card inserted (UNIT ATTENTION 28h, then ready): revalidated, a new
     * generation, storage_removable_media_changed with its capacity. */
    uint32_t generation=block()->media_generation;m.no_medium=false;m.ua=true;m.op_count=0;m.now+=2000;
    usb_storage_service(&m.h);
    static const uint8_t insert[]={0x00,0x03,0x00,0x00,0x25,0x28,0x1a,0x35};
    assert(!memcmp(m.ops,insert,sizeof(insert)) && stub_media_changed_calls==1 && stub_media_changed_capacity==m.bytes/512);
    assert(block()->capacity==m.bytes/512 && block()->media_generation!=generation && stub_media_changed_generation==block()->media_generation);
    assert(s->medium_present && !s->media_changed && !block()->quarantined && strstr(records,"media_change addr=1 present=1 was_present=0 sense=00/00/00 source=poll"));
    read_short();
    assert(!usb_storage_media_poll(block(),1000) && stub_media_changed_calls==1);
    /* The card removed, reader attached (02/3A): capacity 0, new generation, empty letter. */
    generation=block()->media_generation;m.no_medium=true;m.now+=1000;usb_storage_service(&m.h);
    assert(stub_media_changed_calls==2 && !stub_media_changed_capacity && !block()->capacity && block()->media_generation!=generation);
    assert(!s->medium_present && usb_letter()<0 && !block()->quarantined && s->published);
    assert(st->volumes[4].no_media && vfs_drive_slot(&st->vfs,4)==VFS_SLOT_REMOVABLE);
    assert(strstr(records,"media_change addr=1 present=0 was_present=1 sense=02/3a/00 source=poll"));
    /* Inserted again and found by usb_storage_media_poll (Files' Retry). */
    m.no_medium=false;m.ua=true;
    assert(!usb_storage_media_poll(block(),5000) && stub_media_changed_calls==3 && block()->capacity && usb_letter()==4);
    read_short();
    /* Swapped while attached: UNIT ATTENTION on the next command, another
     * medium (the FAT12 image): the READ waits for the verify (round 3),
     * which finds another capacity, and fails; nothing else reaches the
     * medium until the check, then the new medium is mounted. */
    int fd=open(fat12,O_RDONLY);assert(fd>=0);struct stat sb;assert(!fstat(fd,&sb));
    uint8_t *other=mmap(NULL,(size_t)sb.st_size,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0);assert(other!=MAP_FAILED);close(fd);
    assert(!munmap(m.image,m.bytes));m.image=other;m.bytes=(size_t)sb.st_size;m.ua=true;
    generation=block()->media_generation;uint8_t b[512];hook_arm();unsigned writes=m.writes;
    assert(block()->read(block(),0,1,b)==-FS_EIO && s->media_changed && !s->media_attention && !block()->quarantined);
    assert(strstr(records,"media_verified addr=1 result=-18 state=changed reason=capacity") && m.writes==writes);
    unsigned commands=m.commands;
    assert(block()->read(block(),0,1,b)==-FS_EIO && m.commands==commands); /* refused without a command */
    assert(strstr(records,"media_change addr=1 cmd=00 sense=06/28/00 source=command"));
    usb_storage_service(&m.h);
    /* Two calls in order: the FAT16 volume retired (capacity 0) while
     * READ/WRITE are refused, then the FAT12 medium mounted; no WRITE
     * reached the device in between (between_calls). */
    assert(stub_media_changed_calls==5 && !stub_media_changed_log[3] && stub_media_changed_log[4]==m.bytes/512 && hook_calls==2);
    assert(block()->capacity==m.bytes/512 && block()->media_generation!=generation && strstr(records,"media_retired addr=1"));
    stub_media_changed_hook=NULL;
    assert(usb_letter()==4 && st->volumes[4].fat.type==12);read_short();
    /* The medium gone under a READ (02/3A on its TEST UNIT READY). */
    m.no_medium=true;assert(block()->read(block(),0,1,b)==-FS_EIO && s->media_changed);
    usb_storage_service(&m.h);assert(stub_media_changed_calls==6 && !stub_media_changed_log[5] && !block()->capacity && usb_letter()<0);
    /* usb_storage_media_poll through a worker task: the request is served
     * by the worker's turn and the caller waits for it. */
    m.no_medium=false;m.ua=true;m.h.rh_worker=&m;worker_stop=false;
    pthread_t worker;assert(!pthread_create(&worker,NULL,worker_main,NULL));
    int e=usb_storage_media_poll(block(),10000);
    worker_stop=true;assert(!pthread_join(worker,NULL));
    assert(!e && stub_media_changed_calls==7 && block()->capacity && s->media_poll_done==s->media_poll_requests);
    /* Its bound: no worker turn, the caller gives up after timeout_ms. */
    m.no_medium=true;m.now_step=100;uint64_t begin=m.now;
    e=usb_storage_media_poll(block(),500);
    assert(e==-VFS_ETIMEOUT && m.now-begin>=500 && m.now-begin<=1000 && s->media_poll_done!=s->media_poll_requests);
    m.now_step=0;assert(strstr(records,"media_poll addr=1 result=timeout timeout_ms=500"));
    /* The pending request is served by the next turn. */
    m.now+=1000;usb_storage_service(&m.h);
    assert(s->media_poll_done==s->media_poll_requests && s->media_poll_result==-FS_ENXIO && stub_media_changed_calls==8);
    m.h.rh_worker=NULL;cleanup();
    /* A reader unplugged entirely: storage_remove_removable as before. */
    setup(path,false);m.no_medium=true;attach();usb_storage_service(&m.h);s=&device()->storage;st=storage_get();
    assert(s->published && st->volumes[4].no_media && vfs_drive_slot(&st->vfs,4)==VFS_SLOT_REMOVABLE);
    m.connected=false;device()->present=false;usb_storage_detach(device());usb_storage_service(&m.h);
    assert(!s->published && !st->volumes[4].present && !vfs_drive_slot(&st->vfs,4) && strstr(records,"[usb-storage] detached addr=1"));
    assert(usb_storage_media_poll(block(),100)==-FS_EIO);cleanup();
    /* Safely Remove of an empty reader ejects it: no further commands. */
    setup(path,false);m.no_medium=true;attach();usb_storage_service(&m.h);s=&device()->storage;st=storage_get();
    commands=m.commands;
    assert(usb_storage_eject(st,4,block()->media_generation+1)==-FS_EIO && s->online);
    assert(!usb_storage_eject(st,4,block()->media_generation) && s->ejected && !s->online && !s->published && block()->quarantined);
    assert(!st->volumes[4].present && !vfs_drive_slot(&st->vfs,4) && st->volumes[4].safely_removed);
    assert(strstr(records,"safely_removed addr=1 drive=E") && strstr(records,"medium=0") && m.commands==commands);
    m.now+=5000;usb_storage_service(&m.h);assert(m.commands==commands && usb_storage_media_poll(block(),100)==-FS_EIO);cleanup();
    /* A fixed medium (RMB=0) keeps the f1-74 rule: a UNIT ATTENTION loses it. */
    setup(path,false);m.not_removable=true;mount_device();m.ua=true;
    assert(!device()->storage.removable && block()->read(block(),0,1,b)<0 && block()->quarantined && !strcmp(device()->reason,"media_changed"));
    usb_storage_service(&m.h);assert(!storage_get()->vfs.volumes[4] && !stub_media_changed_calls);cleanup();
    /* The old volumes cannot be retired (the storage layer refuses): I/O
     * stays refused and the next turn retries the whole sequence. (Round
     * 3: another medium, the volume serial changed, so the verify fails.) */
    setup(path,false);mount_device();m.image[39]^=0x5a;m.ua=true;stub_media_changed_force=-FS_EBUSY;
    assert(block()->read(block(),0,1,b)==-FS_EIO);usb_storage_service(&m.h);
    assert(stub_media_changed_calls==1 && !stub_media_changed_log[0] && device()->storage.media_changed && device()->storage.medium_present);
    commands=m.commands;assert(block()->read(block(),0,1,b)<0 && m.commands==commands);
    stub_media_changed_force=0;usb_storage_service(&m.h);
    assert(stub_media_changed_calls==3 && !stub_media_changed_log[1] && stub_media_changed_log[2]==block()->capacity && !device()->storage.media_changed);
    assert(usb_letter()>=4 && !block()->read(block(),0,1,b));cleanup();
    /* A storage layer refusal of the new medium is returned to the poller. */
    setup(path,false);m.no_medium=true;attach();usb_storage_service(&m.h);
    m.no_medium=false;stub_media_changed_force=-FS_EBUSY;
    assert(usb_storage_media_poll(block(),1000)==-FS_EBUSY && device()->storage.online && !block()->quarantined);cleanup();
    puts("PASS fx-usbstick round 2 card reader (I2): empty reader bound with an empty letter, 2 s poll, card inserted/removed/swapped/gone under a READ: new generation, old volumes retired (capacity 0) with I/O refused before revalidation and the mount call, retire refusal retried, usb_storage_media_poll inline, through a worker and its bound, unplug and Safely Remove of an empty reader, fixed media unchanged");
}

/* fx-usbstick round 3: the same medium after a UNIT ATTENTION, as Windows
 * decides it: classpnp ClassInterpretSenseInfo answers STATUS_VERIFY_REQUIRED
 * for a mounted removable medium, FastFAT FatPerformVerify/FatVerifyVolume
 * compares the boot sector's serial and BPB and the root directory's label
 * and re-posts the request. Here media_verify (usb_storage.c) and
 * storage_removable_verify (the real mount.c): the same volume stays
 * mounted with its media generation, mount generation and open handles,
 * and the refused request is issued again; another medium is retired and
 * mounted anew. */
static int root_label_slot(unsigned *at)
{
    /* FAT16 fixture: the first root entry that is the volume label, else
     * the first free one. */
    unsigned root=(fs_rd16(m.image+14)+m.image[16]*fs_rd16(m.image+22))*512u;
    for(unsigned i=0;i<fs_rd16(m.image+17);i++) {
        uint8_t *e=m.image+root+i*32;
        if((e[11]&~0x20)==0x08 && e[0]!=0xe5) {*at=root+i*32;return 1;}
        if(!e[0]) {*at=root+i*32;return 0;}
    }
    assert(0);return -1;
}
static void same_medium(void)
{
    const char *path=getenv("FAT16");uint8_t b[512];
    /* 1. 06/28 on a READ, no worker: verified inline, the READ issued again;
     * an open handle carries on. */
    setup(path,false);mount_device();
    struct usb_storage *s=&device()->storage;struct storage *st=storage_get();
    int letter=usb_letter();assert(letter>=4);
    uint32_t generation=block()->media_generation,mounted=st->vfs.generation[letter];
    assert(st->volumes[letter].identity.kind==STORAGE_IDENTITY_FAT && st->volumes[letter].identity.boot_len==29);
    assert(st->volumes[letter].identity.label_state==STORAGE_LABEL_ABSENT); /* mkfs.fat without -n: no label entry */
    struct vfs_table table;assert(!vfs_table_init(&st->vfs,&table,(unsigned)letter));
    int fd=vfs_open(&table,on_letter("SHORT.BIN"),VFS_READ,VFS_DENY_NONE,0);assert(fd>=0);
    m.ua=true;m.op_count=0;
    assert(!block()->read(block(),0,1,b) && !memcmp(b,m.image,512));
    /* TUR (UNIT ATTENTION) and REQUEST SENSE; sd_revalidate_disk (TUR,
     * READ CAPACITY, block zero, MODE SENSE, SYNCHRONIZE CACHE); the
     * verify's READs (block 0 for the table and the boot sector, the root
     * directory); the request's TUR and READ again. */
    static const uint8_t verify_ops[]={0x00,0x03,0x00,0x25,0x28,0x1a,0x35,0x28};
    assert(!memcmp(m.ops,verify_ops,sizeof(verify_ops)) && m.ops[m.op_count-2]==0x00 && m.ops[m.op_count-1]==0x28);
    assert(!s->media_changed && s->media_verifies==1 && block()->media_generation==generation && st->vfs.generation[letter]==mounted);
    assert(!stub_media_changed_calls && strstr(records,"[usb-storage] verify volumes=1") && strstr(records,"reason=same"));
    uint8_t data[64];size_t got;assert(!vfs_read(&table,fd,data,sizeof(data),&got) && got==sizeof(data));
    /* 2. 06/29 (power on or bus reset) under a WRITE through the VFS:
     * the WRITE is issued after the verify, the data reads back. */
    uint8_t payload[1500];for(unsigned i=0;i<sizeof(payload);i++) payload[i]=(uint8_t)(i*13u+1u);
    m.ua=true;m.ua_asc=0x29;unsigned writes=m.writes;size_t done;
    int w=vfs_open(&table,on_letter("UA.BIN"),VFS_READ|VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0);assert(w>=0);
    assert(!vfs_write(&table,w,payload,sizeof(payload),&done) && done==sizeof(payload) && !vfs_commit(&table,w));
    uint64_t position;assert(!vfs_seek(&table,w,0,VFS_SEEK_SET,&position));
    uint8_t back[sizeof(payload)];assert(!vfs_read(&table,w,back,sizeof(back),&done) && done==sizeof(back) && !memcmp(back,payload,done));
    assert(!vfs_close(&table,w) && m.writes>writes && s->media_verifies==2 && strstr(records,"sense=06/29/00"));
    assert(block()->media_generation==generation && st->vfs.generation[letter]==mounted && !stub_media_changed_calls);
    m.ua_asc=0;
    /* 3. The worker's 1 s readiness poll meets the UNIT ATTENTION: the
     * verify runs on the worker, nothing is retired. */
    m.ua=true;m.now+=1000;usb_storage_service(&m.h);
    assert(s->media_verifies==3 && !s->media_changed && block()->media_generation==generation && !stub_media_changed_calls);
    assert(strstr(records,"media_verify addr=1 source=poll"));
    /* 4. With a worker task: the request waits (media_verify_wait) for the
     * worker's verify, then is issued again. The worker's own poll is
     * pushed away so only the request meets the UNIT ATTENTION. */
    size_t from=records_at;s->next_check=m.now+1000000;
    m.ua=true;m.h.rh_worker=&m;worker_stop=false;
    pthread_t worker;assert(!pthread_create(&worker,NULL,worker_main,NULL));
    int e=block()->read(block(),0,1,b);
    worker_stop=true;assert(!pthread_join(worker,NULL));m.h.rh_worker=NULL;
    assert(!e && !memcmp(b,m.image,512) && s->media_verifies==4 && block()->media_generation==generation);
    assert(strstr(records+from,"media_verify addr=1 source=command") && strstr(records+from,"verify_retry addr=1 op=read"));
    assert(!vfs_read(&table,fd,data,sizeof(data),&got) && got==sizeof(data) && !vfs_close(&table,fd));
    /* 5. A label written by this system (fat_set_label) since the mount
     * is still this volume (FastFAT keeps Vpb->VolumeLabel current). */
    assert(!fat_set_label(&st->volumes[letter].fat,"RELABELED  "));
    unsigned at;assert(root_label_slot(&at)==1 && !memcmp(m.image+at,"RELABELED  ",11));
    m.ua=true;assert(!block()->read(block(),0,1,b) && s->media_verifies==5 && block()->media_generation==generation);
    /* 6. Another medium with the same size and BPB, its label entry
     * changed: reason=label, the READ fails, the change path remounts. */
    m.image[at]='X';m.ua=true;
    assert(block()->read(block(),0,1,b)==-FS_EIO && s->media_changed && !s->media_attention && s->media_verify_failures==1);
    assert(strstr(records,"reason=label") && strstr(records,"media_verified addr=1 result=-18 state=changed reason=volume"));
    unsigned commands=m.commands;assert(block()->read(block(),0,1,b)==-FS_EIO && m.commands==commands);
    usb_storage_service(&m.h);
    assert(stub_media_changed_calls==2 && block()->media_generation!=generation && usb_letter()==letter && !s->media_changed);
    assert(st->vfs.generation[letter]!=mounted && st->volumes[letter].identity.label_state==STORAGE_LABEL_PRESENT);
    assert(!memcmp(st->volumes[letter].identity.label,"XELABELED",9));
    generation=block()->media_generation;mounted=st->vfs.generation[letter];
    /* 7. Another serial (reason=boot): the same. */
    m.image[39]^=0xff;m.ua=true;
    assert(block()->read(block(),0,1,b)==-FS_EIO && strstr(records,"reason=boot"));
    usb_storage_service(&m.h);
    assert(stub_media_changed_calls==4 && block()->media_generation!=generation && st->vfs.generation[letter]!=mounted);
    read_short();
    vfs_table_destroy(&table);cleanup();
    /* 8. A medium gone between the UNIT ATTENTION and the verify (MEDIUM
     * NOT PRESENT in the revalidation): not the same, retired, empty letter. */
    setup(path,false);mount_device();s=&device()->storage;st=storage_get();letter=usb_letter();
    generation=block()->media_generation;m.ua=true;m.now+=1000;
    m.ready_commands=0;m.no_medium_at=3; /* the poll's TURs: UA, then ready; the revalidation's: 02/3A */
    usb_storage_service(&m.h);
    assert(!s->medium_present && !block()->capacity && block()->media_generation!=generation && usb_letter()<0);
    assert(stub_media_changed_calls==1 && !stub_media_changed_log[0] && st->volumes[letter].no_media);
    cleanup();
    puts("PASS fx-usbstick round 3 same medium after UNIT ATTENTION (classpnp STATUS_VERIFY_REQUIRED, FastFAT FatVerifyVolume): 28h under a READ and 29h under a VFS WRITE verified and re-issued with the generation, mount and open handle kept; the worker's poll verifies; a request waits for a worker's verify; a label set by fat_set_label accepted; another label or serial retired and remounted; a medium gone during the verify retired to the empty letter");
}

int main(int argc,char **argv)
{
    assert(argc==2);
    setvbuf(stdout,NULL,_IOLBF,0); /* PASS lines survive an abort */
    setenv("FAT16",argv[1],1);
    quirk_table();claim();capacity();residue();mode_sense();sense_and_sectors();
    block_zero();init_functions();block4k();card_reader();same_medium();
    puts("PASS USB storage Linux v6.12 behaviour suite (ASan/UBSan)");
    return 0;
}
