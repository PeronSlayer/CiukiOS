/* fx-usbstick: usb_storage.c against Linux v6.12 usb-storage and sd
 * behaviour, over the storage_test.c BOT device model (packet facade and
 * the real UHCI TD engine). Quirk table built from the unmodified
 * third_party/linux-usb-storage/drivers/usb/storage/unusual_devs.h.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main storage_fixture_main
#include "storage_test.c"
#undef main
#include <ciuki/usb_quirks.h>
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
    /* A subdriver init function is recorded and not run (Huawei E220). */
    setup(getenv("FAT16"),false);device_id(0x12d1,0x1001,0x0000);attach();
    assert(device()->storage.online && strstr(records,"init=usb_stor_huawei_e220_init") &&
           strstr(records,"[usb-storage] unusual_dev addr=1 vendor=\"HUAWEI MOBILE\" product=\"Mass Storage\""));cleanup();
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
    puts("PASS fx-usbstick claim (usb.c storage_probe/get_device_info): IGNORE_DEVICE and unsupported transports unbound without commands, vendor-class rule, init recorded, SINGLE_LUN skips GET MAX LUN, GO_SLOW dropped at full speed");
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
    assert(m.rw16_commands==3);cleanup();
    /* RC16 refused (ILLEGAL REQUEST 20h): "Using 0xffffffff as device size". */
    setup(path,false);m.rc10_lba=UINT32_MAX;attach();
    assert(block()->capacity==high && m.rc16_commands==1 && strstr(records,"source=rc10_max"));cleanup();
    /* NO_READ_CAPACITY_16: RC10 0xffffffff means no medium; no RC16. */
    setup(path,false);device_id(0x054c,0x02a5,0x0100);m.rc10_lba=UINT32_MAX;
    assert(usb_storage_attach(device())<0 && !m.rc16_commands && block()->quarantined && strstr(records,"sectors=0 reported=0"));cleanup();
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
    /* Block sizes: 0 is taken as 512 (sd); 4096 is refused (512-byte
     * block devices only). */
    setup(path,false);m.sector_size=0;attach();assert(block()->capacity==m.bytes/512);cleanup();
    setup(path,false);m.sector_size=4096;assert(usb_storage_attach(device())<0 && strstr(records,"block=4096"));cleanup();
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
    /* INITIAL_READ10: the first READ(10) is issued twice. */
    setup(path,false);device_id(0x090c,0x6000,0x0100);attach();uint8_t b[512];
    reads=m.read_commands;assert(!block()->read(block(),0,1,b) && m.read_commands==reads+2 && strstr(records,"redo_read10 addr=1"));
    reads=m.read_commands;assert(!block()->read(block(),1,1,b) && m.read_commands==reads+1);cleanup();
    /* SENSE_AFTER_SYNC: REQUEST SENSE follows a good SYNCHRONIZE CACHE. */
    setup(path,false);device_id(0x1949,0x0004,0x0000);attach();
    assert(device()->storage.online && m.flushes==1 && m.request_senses==1 && blkdev_durable(block()));cleanup();
    puts("PASS fx-usbstick sense/limits: SANE_SENSE 96-byte REQUEST SENSE, BAD_SENSE, fallback, descriptor sense, MAX_SECTORS_64, FIX_INQUIRY, INITIAL_READ10, SENSE_AFTER_SYNC");
}

int main(int argc,char **argv)
{
    assert(argc==2);
    setenv("FAT16",argv[1],1);
    quirk_table();claim();capacity();residue();mode_sense();sense_and_sectors();
    puts("PASS USB storage Linux v6.12 behaviour suite (ASan/UBSan)");
    return 0;
}
