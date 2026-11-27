/* Production EC transactions and mixer integration with a port model. */
static void ec_native_sleep(uint32_t);
static uint32_t ec_native_pte(uint32_t);
static void *ec_native_phys(uint32_t);
static const void *ec_native_map_ro(uint32_t, uint32_t);
static void ec_native_unmap(void *, uint32_t);
/* fx-brightset: the driver's only direct port write is the \CMOS SMI
 * trigger (OUT 0B2h); this harness never reaches it (no firmware ACPI
 * ownership, no DSDT scan): recorded so a test could assert it. */
static unsigned ec_native_port_writes;
static void ec_native_write_port(uint16_t port, uint8_t value) { (void)port; (void)value; ec_native_port_writes++; }
#undef P2V
#define P2V(p) ec_native_phys(p)
#define inb ec_native_read_port
#define outb ec_native_write_port
#define task_sleep_ms ec_native_sleep
#define vmm_kernel_pte ec_native_pte
#define vmm_map_physical_ro ec_native_map_ro
#define vmm_revoke_mmio ec_native_unmap
#define native_ec hec
/* fx-3: the generic EC broker (src/kernel/acpi/ec.c) is a link-time weak
 * dependency; here it is a set of pointers a test may install. */
#define acpi_ec_quirk_transfer (*host_ec_transfer)
#define acpi_ec_quirk_transfer_counted (*host_ec_transfer_counted)
#define acpi_ec_quirk_attach (*host_ec_attach)
#define acpi_ec_quirk_legacy (*host_ec_legacy)
#include "../../../src/kernel/drivers/thinkpad_ec.c"
#undef acpi_ec_quirk_legacy
#undef acpi_ec_quirk_attach
#undef acpi_ec_quirk_transfer_counted
#undef acpi_ec_quirk_transfer
int (*host_ec_transfer)(bool, uint8_t, uint8_t *);
int (*host_ec_transfer_counted)(bool, uint8_t, uint8_t *, unsigned, unsigned *);
int (*host_ec_attach)(void);
bool (*host_ec_legacy)(void);
#undef native_ec
#undef vmm_revoke_mmio
#undef vmm_map_physical_ro
#undef vmm_kernel_pte
#undef task_sleep_ms
#undef outb
#undef inb
#undef P2V
#define P2V(p) ((void *)(ram + (p)))
struct ec_model {
    uint64_t tick, ready_at;
    uint8_t reg, reply, stage;
    unsigned reads, writes, pauses, register_reads, volume_writes, busy_every, write_delay;
    uint8_t unstable_bits;
    bool absent, stuck_ibf, stuck_obf, reject_write, frozen_clock;
    uint8_t nvram; unsigned nvram_reads; /* fx-26: CMOS byte 60h */
};
static struct ec_model ehw;
static uint8_t ec_bios_memory[0x10000], ec_table_memory[65536];
static bool ec_table_mapped=true;
static uint32_t ec_table_phys=0xe0000, ec_table_bytes;
static uint32_t ec_missing_page=UINT32_MAX, ec_wrong_page=UINT32_MAX;
static unsigned ec_map_calls, ec_unmap_calls, ec_pte_calls;
static bool ec_map_failed, ec_window_active;
static uint8_t ec_mock_read(void *ctx, uint16_t port)
{
    struct ec_model *h=ctx;h->reads++;
    if(h->absent) return 0xff;
    if(port==EC_SC) return (h->stuck_ibf || h->tick<h->ready_at ? EC_IBF : 0) |
        (h->stage==3 && !h->stuck_obf ? EC_OBF : 0);
    CHECK(port==EC_DATA && h->stage==3);h->stage=0;h->register_reads++;
    uint8_t reply=h->reply;
    if(h->register_reads==1)h->reg^=h->unstable_bits;
    return reply;
}
static void ec_mock_write(void *ctx,uint16_t port,uint8_t value)
{
    struct ec_model *h=ctx;h->writes++;CHECK(h->tick>=h->ready_at);
    if(port==EC_SC) {
        CHECK(value==0x80 || value==0x81);CHECK(!h->stuck_ibf);
        CHECK(h->stage!=3 || h->stuck_obf); /* command restarts incomplete input */
        h->stage=value==0x80?1:2;
    }
    else if(h->stage==1) { CHECK(port==EC_DATA && value==EC_AUDIO);h->reply=h->reg;h->stage=3; }
    else if(h->stage==2) { CHECK(port==EC_DATA && value==EC_AUDIO);h->stage=4; }
    else { CHECK(port==EC_DATA && h->stage==4);h->volume_writes++;if(!h->reject_write)h->reg=value;h->stage=0; }
    h->ready_at=h->tick+(h->write_delay ? h->write_delay :
        h->busy_every && h->writes%h->busy_every==0 ? 100 : 1);
}
static uint64_t ec_mock_now(void *ctx) { return ((struct ec_model *)ctx)->tick; }
static uint8_t ec_mock_nvram(void *ctx) { struct ec_model *h=ctx; h->nvram_reads++; return h->nvram; }
static void ec_mock_pause(void *ctx) { struct ec_model *h=ctx;h->pauses++;if(!h->frozen_clock)h->tick++; }
static struct thinkpad_ec_io ec_mock_io(void)
{ return (struct thinkpad_ec_io){&ehw,ec_mock_read,ec_mock_write,ec_mock_now,ec_mock_pause,NULL}; }
static void ec_native_sleep(uint32_t ms) { CHECK(ms==1 || ms==EC_POLL_MS); while(ms--)ec_mock_pause(&ehw);g_ticks=ehw.tick; }
static uint32_t ec_native_pte(uint32_t va)
{
    CHECK(va>=KERNEL_VBASE && va<KERNEL_VBASE+PMM_MAX_PAGES*PAGE_SIZE);
    uint32_t p=va-KERNEL_VBASE;ec_pte_calls++;
    CHECK(p>=PAGE_ALIGN_DOWN(ec_table_phys) && (uint64_t)p<(uint64_t)ec_table_phys+ec_table_bytes);
    if(!ec_table_mapped || p==ec_missing_page)return 0;
    return (p==ec_wrong_page?p+PAGE_SIZE:p)|PTE_P;
}
static void *ec_native_phys(uint32_t p)
{
    if(p==ec_table_phys) { CHECK(ec_table_mapped);return ec_table_memory; }
    CHECK(p>=0xf0000 && p<0x100000);return ec_bios_memory+(p-0xf0000);
}
static const void *ec_native_map_ro(uint32_t p, uint32_t bytes)
{
    CHECK(p==ec_table_phys && bytes==ec_table_bytes && !ec_window_active);
    ec_map_calls++;
    if(ec_map_failed)return NULL;
    ec_window_active=true;return ec_table_memory;
}
static void ec_native_unmap(void *p, uint32_t bytes)
{
    CHECK(p==ec_table_memory && bytes==ec_table_bytes && ec_window_active);
    ec_unmap_calls++;ec_window_active=false;
    /* All logged strings must survive revocation as owned copies. */
    memset(ec_table_memory,0xa5,sizeof(ec_table_memory));
}
static size_t ec_test_table(uint8_t *table, const char *vendor, const char *product, const char *version)
{
    /* Deliberately use reordered string indices for both types. */
    const uint8_t bios[]={0,6,0,0,2,1};
    memcpy(table,bios,sizeof(bios));size_t n=sizeof(bios);
    const char *strings[]={"1AET64WW (1.20 )","IBM"};
    for(unsigned i=0;i<2;i++){size_t bytes=strlen(strings[i])+1;memcpy(table+n,strings[i],bytes);n+=bytes;}
    table[n++]=0;
    const uint8_t system[]={1,8,1,0,3,1,2,0};
    memcpy(table+n,system,sizeof(system));n+=sizeof(system);
    const char *identity[]={product,version,vendor};
    for(unsigned i=0;i<3;i++){size_t bytes=strlen(identity[i])+1;memcpy(table+n,identity[i],bytes);n+=bytes;}
    table[n++]=0;
    const uint8_t end[]={127,4,2,0,0,0};memcpy(table+n,end,sizeof(end));return n+sizeof(end);
}
static unsigned ec_records_containing(const char *needle);
static void ec_capture_begin(void)
{ ec_record_count=0;capture_ec_records=true; }
static void ec_expect_record(unsigned index, const char *record)
{ CHECK(index<ec_record_count && !strcmp(ec_records[index],record)); }
static void ec_test_entry_at(size_t bytes, uint32_t address, unsigned offset, uint8_t minor)
{
    CHECK(offset<=sizeof(ec_bios_memory)-31 && !(offset&15));
    ec_table_phys=address;ec_table_bytes=bytes;
    memset(ec_bios_memory,0,sizeof(ec_bios_memory));uint8_t *entry=ec_bios_memory+offset;
    memcpy(entry,"_SM_",4);entry[5]=31;entry[6]=2;entry[7]=minor;memcpy(entry+16,"_DMI_",5);
    entry[22]=bytes;entry[23]=bytes>>8;
    for(unsigned i=0;i<4;i++)entry[24+i]=address>>(8*i);
    uint8_t sum=0;for(unsigned i=16;i<31;i++)sum+=entry[i];entry[21]-=sum;
    sum=0;for(unsigned i=0;i<31;i++)sum+=entry[i];entry[4]-=sum;
}
static void ec_test_entry(size_t bytes) { ec_test_entry_at(bytes,0xe0000,0,3); }
static void test_thinkpad_ec_init(void)
{
    struct audio_state saved_audio=audio;uint32_t flags=g_boot.flags;uint64_t ticks=g_ticks;
    for(unsigned scenario=0;scenario<12;scenario++) {
        const char *vendor=scenario==2?"QEMU":scenario==3?"Dell Inc.":"IBM";
        size_t n=ec_test_table(ec_table_memory,vendor,"26475FU","Not Available");ec_test_entry(n);
        if(scenario==4)memset(ec_bios_memory,0,sizeof(ec_bios_memory));
        if(scenario==5)ec_bios_memory[4]++;
        if(scenario==7)ec_test_entry(n-1);
        ec_table_mapped=scenario!=6;
        memset(&ehw,0,sizeof(ehw));ehw.reg=7;ehw.absent=scenario==8;
        memset(&hec,0,sizeof(hec));memset(audio_resources,0,sizeof(audio_resources));
        second_claim_next=0;second_claim_failure=scenario==10?0:scenario==11?1:-1;
        audio.master=(struct ciuki_mixer_master){.left=20,.right=20};audio.master_in_hardware=false;
        g_boot.flags=scenario==1?CBI_F_SAFE_MODE:scenario==9?CBI_F_SMBIOS_QEMU:0;g_ticks=0;ec_capture_begin();
        /* Exercise the actual safe-mode audio_init early-return ordering. */
        if(scenario==1) { audio.initialized=false;audio_init(NULL);CHECK(audio.reason && !strcmp(audio.reason,"safe_mode")); }
        else thinkpad_ec_init();
        CHECK(ec_record_count>=4 && strstr(ec_records[1],"[smbios] version=") && strstr(ec_records[2],"[smbios] bios vendor="));
        const char *reason=scenario==1?"safe_mode":(scenario==2 || scenario==9)?"qemu":scenario==3?"not_ibm":
            (!scenario || scenario==8 || scenario>=10)?"generic_ec_unavailable":"no_smbios";
        char gate[80];snprintf(gate,sizeof(gate),"[ec] thinkpad gate=%s",reason);
        CHECK(!hec.active && !audio.master_in_hardware && strstr(ec_records[ec_record_count-1],gate));
        CHECK(!ehw.reads && !ehw.writes && !second_claim_next);
        const char *verdict=scenario==4?"not_found":scenario==5?"bad_entry":scenario==6?"unmapped_table":scenario==7?"malformed_table":"ok";
        char expected[64];snprintf(expected,sizeof(expected),"[smbios] entry=%s ",verdict);CHECK(strstr(ec_records[0],expected));
    }
    ec_table_mapped=true;capture_ec_records=false;memset(&hec,0,sizeof(hec));
    second_claim_next=0;second_claim_failure=-1;audio=saved_audio;g_boot.flags=flags;g_ticks=ticks;
    puts("ThinkPad EC init: production BIOS scan/checksums/mapping, generic EC absence, no independent claims or I/O, safe audio init PASS");
}
static void test_thinkpad_ec_records(void)
{
    uint8_t table[512];struct thinkpad_ec_smbios s;
    size_t n=ec_test_table(table,"IBM","26475FU","Not Available");
    CHECK(thinkpad_ec_smbios_decode(table,n,&s) && s.eligible && s.hint && s.has_bios && s.has_system);
    CHECK(thinkpad_ec_identity(table,n));
    s.major=2;s.minor=3;
    ec_capture_begin();thinkpad_ec_smbios_log(&s);
    ec_expect_record(0,"[smbios] entry=ok address=00000000 table=00000000 bytes=0");
    ec_expect_record(1,"[smbios] version=2.3 vendor=\"IBM\" product=\"26475FU\" version=\"Not Available\" type1=1");
    ec_expect_record(2,"[smbios] bios vendor=\"IBM\" version=\"1AET64WW (1.20 )\" type0=1");
    struct ciuki_mixer_master m={.left=20,.right=20};
    memset(&ehw,0,sizeof(ehw));ehw.reg=0xa7;struct thinkpad_ec_io io=ec_mock_io();
    CHECK(thinkpad_ec_gate(&s,0));ec_expect_record(3,"[ec] thinkpad hint=1");
    CHECK(!thinkpad_ec_probe(&hec,&io,true,&m) && hec.active && m.left==20);
    /* f1-100: one RD_EC when the register already holds the preference. */
    CHECK(ehw.register_reads==1 && ehw.volume_writes==0 && ehw.reg==0xa7 && hec.total_transactions==1);
    CHECK(ec_records_containing("[ec] thinkpad volume=7 mute=0")==1); /* logged once */
    ec_expect_record(ec_record_count-1,"[ec] thinkpad volume=7 mute=0");
    hec.poll_ms=EC_POLL_MS;ehw.reg=0xe8;ehw.tick=hec.next_poll;
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==25 && m.mute);
    ec_expect_record(ec_record_count-1,"[ec] thinkpad volume=8 mute=1");
    /* EC level is a saturating 0..14 key counter (Linux thinkpad_acpi
     * TP_EC_VOLUME_MAX, issue_volchange): every level step between two
     * polls is one press of five master points (fx-3: several presses
     * inside one 2 s poll are no longer dropped), clamped, with no wrap. */
    ehw.reg=0xe9; ehw.tick=hec.next_poll;
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==30 && m.right==30);
    ehw.reg=0xec; ehw.tick=hec.next_poll;          /* three presses up */
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==45);
    ehw.reg=0xe7; ehw.tick=hec.next_poll;          /* five presses down */
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==20);
    ehw.reg=0xee; ehw.tick=hec.next_poll;          /* seven up to the EC maximum */
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==55);
    ehw.reg=0xe0; ehw.tick=hec.next_poll;          /* 14 -> 0 is fourteen downs, not a wrap */
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==0);
    ehw.reg=0xee; ehw.tick=hec.next_poll;
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==70);
    m.left=m.right=90; ehw.reg=0xe0; ehw.tick=hec.next_poll;
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==20);
    m.left=m.right=95; ehw.reg=0xe3; ehw.tick=hec.next_poll;
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==100); /* clamp high */
    m.left=m.right=5; ehw.reg=0xe0; ehw.tick=hec.next_poll;
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==0);   /* clamp low */
    ehw.reg=0xa0; ehw.tick=hec.next_poll;          /* hardware unmute, same level */
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1 && m.left==0 && !m.mute);
    /* Both flags exclude a recognized IBM system before any port access. */
    for(unsigned i=0;i<2;i++) {
        memset(&ehw,0,sizeof(ehw));ec_capture_begin();
        CHECK(!thinkpad_ec_gate(&s,i?CBI_F_SMBIOS_QEMU:CBI_F_SAFE_MODE));
        ec_expect_record(1,i?"[ec] thinkpad gate=qemu":"[ec] thinkpad gate=safe_mode");
        CHECK(!ehw.reads && !ehw.writes);
    }
    const char *vendors[]={"QEMU","Dell Inc.","IBM Corporation","LENOVO","LENOVO","IBM"};
    const char *products[]={"Standard PC (i440FX + PIIX, 1996)","26475FU","ThinkPad T23","20X5S12300","IdeaPad","Unknown"};
    for(unsigned i=0;i<6;i++) {
        n=ec_test_table(table,vendors[i],products[i],"Not Available");
        CHECK(thinkpad_ec_smbios_decode(table,n,&s));
        memset(&ehw,0,sizeof(ehw));ec_capture_begin();thinkpad_ec_smbios_log(&s);
        CHECK(strstr(ec_records[1],vendors[i]) && strstr(ec_records[1],products[i]));
        bool eligible=i==3 || i==5;CHECK(thinkpad_ec_gate(&s,0)==eligible);
        if(!eligible)ec_expect_record(4,i?"[ec] thinkpad gate=not_ibm":"[ec] thinkpad gate=qemu");
        else ec_expect_record(3,i==3?"[ec] thinkpad hint=1":"[ec] thinkpad hint=0");
        CHECK(!ehw.reads && !ehw.writes);
    }
    n=ec_test_table(table,"LENOVO","ThinkPad T60","Not Available");CHECK(thinkpad_ec_identity(table,n));
    n=ec_test_table(table,"LENOVO","Unknown","ThinkPad T60");CHECK(thinkpad_ec_identity(table,n));
    n=ec_test_table(table,"LENOVO","2647-5FU","Not Available");CHECK(thinkpad_ec_identity(table,n));
    /* Printable copies stay within klog capacity; control/quote bytes cannot
     * inject another record. Eligibility still checks the original vendor. */
    char long_string[200];memset(long_string,'X',sizeof(long_string));long_string[199]=0;
    n=ec_test_table(table,"IBM\n","a\"b\\c\td\x80",long_string);
    CHECK(thinkpad_ec_smbios_decode(table,n,&s) && !s.eligible && strlen(s.version)==47);
    ec_capture_begin();thinkpad_ec_smbios_log(&s);
    CHECK(!strcmp(s.vendor,"IBM?") && !strcmp(s.product,"a?b?c?d?"));
    CHECK(strstr(ec_records[1],"vendor=\"IBM?\" product=\"a?b?c?d?\"") && !strchr(ec_records[1],'\n'));
    n=ec_test_table(table,long_string,"01234567890123456789012345678901234567890123456789",long_string);
    CHECK(thinkpad_ec_smbios_decode(table,n,&s));ec_capture_begin();thinkpad_ec_smbios_log(&s);
    CHECK(strlen(ec_records[1])<255 && strstr(ec_records[1],"type1=1"));
    /* Missing type-1 identity and malformed tail fail closed. */
    const uint8_t empty[]={127,4,0,0,0,0};
    CHECK(thinkpad_ec_smbios_decode(empty,sizeof(empty),&s) && !s.has_system);
    ec_capture_begin();thinkpad_ec_smbios_log(&s);CHECK(!thinkpad_ec_gate(&s,0));
    ec_expect_record(1,"[smbios] version=0.0 vendor=\"\" product=\"\" version=\"\" type1=0");
    ec_expect_record(4,"[ec] thinkpad gate=no_smbios");
    n=ec_test_table(table,"IBM","26475FU","Not Available");
    for(size_t i=0;i<n;i++) {
        /* Exact record boundaries are valid for older tables without type127. */
        if(thinkpad_ec_smbios_decode(table,i,&s))continue;
        CHECK(!s.valid);ec_capture_begin();CHECK(!thinkpad_ec_gate(&s,0));
        ec_expect_record(1,"[ec] thinkpad gate=no_smbios");
    }
    CHECK(!thinkpad_ec_smbios_decode(table,n-1,&s));
    ec_capture_begin();thinkpad_ec_smbios_log(&s);CHECK(!thinkpad_ec_gate(&s,0));
    ec_expect_record(0,"[smbios] entry=malformed_table address=00000000 table=00000000 bytes=0");
    ec_expect_record(4,"[ec] thinkpad gate=no_smbios");
    for(unsigned bits=1;bits<=0x80;bits<<=1) {
        /* Before its first write the EC must read the same twice. */
        memset(&ehw,0,sizeof(ehw));ehw.reg=4;ehw.unstable_bits=bits;io=ec_mock_io();
        m=(struct ciuki_mixer_master){.left=20,.right=20,.mute=1};ec_capture_begin();
        CHECK(thinkpad_ec_probe(&hec,&io,true,&m)==-EIO && !hec.active);
        CHECK(ehw.register_reads==2 && !ehw.volume_writes && m.left==20 && m.mute);
        ec_expect_record(0,"[ec] thinkpad gate=ec_handshake_failed stage=probe error=-5");
        /* Nothing to write: one read qualifies the handshake. */
        memset(&ehw,0,sizeof(ehw));ehw.reg=4;ehw.unstable_bits=bits;io=ec_mock_io();
        m=(struct ciuki_mixer_master){.left=20,.right=20};
        CHECK(!thinkpad_ec_probe(&hec,&io,true,&m) && hec.active && ehw.register_reads==1 && !ehw.volume_writes);
    }
    capture_ec_records=false;
    puts("ThinkPad EC records: T23 type-model, BIOS/system strings, printable bounds, QEMU/vendor/safe gates and stable read before write PASS");
}
static void test_thinkpad_ec_reserved_table(void)
{
    struct ciuki_boot_info saved_boot=g_boot;struct audio_state saved_audio=audio;uint64_t ticks=g_ticks;
    for(unsigned scenario=0;scenario<21;scenario++) {
        memset(ec_table_memory,0,sizeof(ec_table_memory));
        size_t n=ec_test_table(ec_table_memory,"IBM","26475FU","Not Available");
        uint32_t address=0x1ff7c000,bytes=1717;
        if(scenario==1 || scenario==4 || scenario==7 || scenario==11) { address+=0xff0;bytes=n; }
        if(scenario==2) { address=0x40000ff0;bytes=n; }
        if(scenario==3) { address=PMM_MAX_PAGES*PAGE_SIZE-16;bytes=n; }
        if(scenario==17)bytes=n-1; /* physically present terminator outside the declared extent */
        if(scenario==18)bytes=UINT16_MAX;
        if(scenario==20)bytes=PAGE_SIZE;
        ec_test_entry_at(bytes,address,0x7350,31);
        memset(&g_boot,0,sizeof(g_boot));g_boot.e820_count=1;
        uint32_t start=PAGE_ALIGN_DOWN(address),end=PAGE_ALIGN_UP(address+bytes);
        g_boot.e820[0]=(struct ciuki_e820){.base=start,.length=end-start,.type=2,.ext=1};
        if(!scenario) {
            /* A realistic normalized map has allocator RAM before the table. */
            g_boot.e820_count=3;g_boot.e820[2]=g_boot.e820[0];
            g_boot.e820[0]=(struct ciuki_e820){.base=0,.length=0xa0000,.type=CBI_E820_RAM,.ext=1};
            g_boot.e820[1]=(struct ciuki_e820){.base=0x100000,.length=start-0x100000,.type=CBI_E820_RAM,.ext=1};
        }
        ec_table_mapped=scenario==5 || scenario==7 || scenario==19;
        ec_missing_page=scenario==7?start+PAGE_SIZE:UINT32_MAX;
        ec_wrong_page=scenario==19?start:UINT32_MAX;
        ec_map_failed=scenario==16;ec_window_active=false;
        ec_map_calls=ec_unmap_calls=ec_pte_calls=0;
        if(scenario==4) {
            /* Coverage may span two adjacent reserved descriptors. */
            g_boot.e820_count=2;g_boot.e820[0].length=PAGE_SIZE;
            g_boot.e820[1]=(struct ciuki_e820){.base=start+PAGE_SIZE,.length=PAGE_SIZE,.type=2,.ext=1};
        }
        if(scenario==5 || scenario==6 || scenario==7 || scenario==19)g_boot.e820[0].type=CBI_E820_RAM;
        if(scenario==8) { g_boot.e820[0].base=address;g_boot.e820[0].length=bytes; }
        if(scenario==9) { g_boot.e820[0].base++;g_boot.e820[0].length--; }
        if(scenario==10)g_boot.e820[0].length--;
        if(scenario==11) {
            g_boot.e820_count=2;g_boot.e820[0].length=PAGE_SIZE-1;
            g_boot.e820[1]=(struct ciuki_e820){.base=start+PAGE_SIZE,.length=PAGE_SIZE,.type=2,.ext=1};
        }
        if(scenario==12)g_boot.e820_count=0;
        if(scenario>=13 && scenario<=15)g_boot.e820[0].type=scenario-10;
        memset(&ehw,0,sizeof(ehw));ehw.reg=7;
        memset(&hec,0,sizeof(hec));memset(audio_resources,0,sizeof(audio_resources));
        second_claim_next=0;second_claim_failure=-1;
        audio.master=(struct ciuki_mixer_master){.left=20,.right=20};audio.master_in_hardware=false;
        g_ticks=0;ec_capture_begin();thinkpad_ec_init();
        bool success=scenario<=5 || scenario==18 || scenario==20;
        bool attempted=success?scenario!=5:scenario==16 || scenario==17;
        CHECK(ec_map_calls==attempted && ec_unmap_calls==(attempted && !ec_map_failed) && !ec_window_active);
        CHECK(!hec.active && !audio.master_in_hardware);
        char record[128];snprintf(record,sizeof(record),"[smbios] entry=%s address=000f7350 table=%08x bytes=%u",
            success?"ok":scenario==17?"malformed_table":"unmapped_table",address,bytes);
        ec_expect_record(0,record);
        if(success) {
            ec_expect_record(1,"[smbios] version=2.31 vendor=\"IBM\" product=\"26475FU\" version=\"Not Available\" type1=1");
            ec_expect_record(2,"[smbios] bios vendor=\"IBM\" version=\"1AET64WW (1.20 )\" type0=1");
            CHECK(audio.master.left==20 && !ehw.reads && !ehw.writes && !second_claim_next);
            ec_expect_record(ec_record_count-1,"[ec] thinkpad gate=generic_ec_unavailable");
        } else {
            ec_expect_record(ec_record_count-1,"[ec] thinkpad gate=no_smbios");
            CHECK(!ehw.reads && !ehw.writes && !second_claim_next);
        }
        if(scenario==2 || scenario==3)CHECK(!ec_pte_calls); /* no probing unrelated/wrapped virtual addresses */
        if(scenario==7)CHECK(ec_pte_calls==2); /* all pages, not just the first */
    }
    /* A table ending exactly at 4 GiB can be borrowed; an overflowing entry
     * cannot reach the mapper. No type-1 record means no EC port access. */
    for(unsigned overflow=0;overflow<2;overflow++) {
        memcpy(ec_table_memory,(const uint8_t[]){127,4,0,0,0,0},6);
        ec_test_entry_at(6,0xfffffffa+overflow,0x7350,31);
        g_boot.e820_count=1;g_boot.e820[0]=(struct ciuki_e820){.base=0xfffff000,.length=PAGE_SIZE,.type=2,.ext=1};
        ec_map_calls=ec_unmap_calls=ec_pte_calls=0;ec_map_failed=false;ec_capture_begin();
        struct thinkpad_ec_smbios s;native_identity(&s);thinkpad_ec_smbios_log(&s);
        CHECK(!strcmp(s.verdict,overflow?"bad_entry":"ok") && !s.has_system && !ec_window_active);
        CHECK(ec_map_calls==!overflow && ec_unmap_calls==!overflow && !ec_pte_calls);
    }
    ec_table_mapped=true;ec_table_phys=0xe0000;ec_missing_page=ec_wrong_page=UINT32_MAX;
    ec_map_failed=false;capture_ec_records=false;memset(&hec,0,sizeof(hec));
    second_claim_next=0;second_claim_failure=-1;g_boot=saved_boot;audio=saved_audio;g_ticks=ticks;
    puts("ThinkPad SMBIOS reserved window: T23 1ff7c000/1717, unaligned/cross-page/above-direct-map tables, copied strings, EC master, E820 refusals, map failure, malformed cleanup and 4 GiB bounds PASS");
}
static unsigned ec_records_containing(const char *needle)
{
    unsigned n=0;
    for(unsigned i=0;i<ec_record_count;i++)if(strstr(ec_records[i],needle))n++;
    return n;
}
static void test_thinkpad_ec_tolerance(void)
{
    audio_settings_load(&vfs);
    struct ciuki_mixer_master m={.version=1,.size=32,.left=20,.right=20};
    memset(&ehw,0,sizeof(ehw));ehw.reg=0xa7;ehw.busy_every=3;
    struct thinkpad_ec_io io=ec_mock_io();
    CHECK(!thinkpad_ec_probe(&hec,&io,true,&m) && hec.available && hec.total_transactions==1);
    ec_capture_begin();
    hec.poll_ms=EC_POLL_MS;unsigned busy=ehw.pauses;
    for(unsigned i=0;i<20;i++) {
        ehw.reg=0xa0|(i%15);ehw.tick=hec.next_poll;
        uint64_t start=ehw.tick;CHECK(thinkpad_ec_volume_poll(&hec,&m)>=0);
        CHECK(hec.active && hec.available && !hec.failures && ehw.tick-start<=500);
    }
    CHECK(ehw.pauses-busy>=100); /* the 100 ms busy windows were waited out */
    hardware_setup(&ac97);ac97.software_master=false;
    audio.ready=true;audio.master_in_codec=true;audio.master_in_hardware=true;audio.master=m;
    uint32_t seq=saved_sequence;
    m=(struct ciuki_mixer_master){.version=1,.size=32,.left=35,.right=35};
    CHECK(!audio_master_set(&m) && m.left==35 && m.save_state==CIUKI_MIXER_SAVED);
    CHECK(saved_sequence==seq+1 && !hw.codec[2/2] && hec.available);
    CHECK(!ec_records_containing("timeout") && !ec_records_containing("disabled"));

    /* A dead EC fails eight operations, not eight constituent transfers.
     * User writes during backoff save exact stereo/mute without retrying it. */
    ehw.busy_every=0;ehw.stuck_ibf=true;
    /* A 250 ms cadence (the pre-f1-94 4 Hz) still exercises the 1 s
     * timeout-record limit; the default 1 Hz cadence is checked below. */
    hec.poll_ms=250;
    for(unsigned i=1;i<=8;i++) {
        ehw.tick=hec.next_poll;uint64_t start=ehw.tick;
        seq=saved_sequence;audio_master_refresh();
        CHECK(ehw.tick-start==500 && hec.failures==i && !hec.available);
        CHECK(hec.active==(i<8) && !audio.master_in_hardware && saved_sequence==seq);
        CHECK(ec_records_containing("disabled")== (i==8));
        unsigned reads=ehw.reads;
        m=(struct ciuki_mixer_master){.version=1,.size=32,.left=25,.right=75,.mute=i%2};
        CHECK(!audio_master_set(&m) && m.left==25 && m.right==75 && m.save_state==CIUKI_MIXER_SAVED);
        CHECK(ehw.reads==reads && saved_sequence==seq+1 && audio.master.mute==i%2);
        CHECK(hw.codec[2/2]==(uint16_t)(0x0802|(m.mute?0x8000:0)));
        struct ciuki_mixer_master loaded=audio.master;
        audio_settings_load(&vfs);
        CHECK(audio.master.left==loaded.left && audio.master.right==loaded.right && audio.master.mute==loaded.mute);
    }
    CHECK(ec_records_containing("timeout stage=ibf ms=500")>=1);
    CHECK(ec_records_containing("timeout")<8); /* one-second rate limit */
    CHECK(hec.next_poll==ehw.tick+10000);
    hec.poll_ms=EC_POLL_MS;
    unsigned reads=ehw.reads;ehw.tick=hec.next_poll-1;audio_master_refresh();CHECK(ehw.reads==reads);
    ehw.tick=hec.next_poll;audio_master_refresh();
    CHECK(!hec.active && hec.failures==8 && ec_records_containing("disabled")==1);
    CHECK(hec.next_poll==ehw.tick+10000);
    ehw.stuck_ibf=false;ehw.reg=0xe1;ehw.tick=hec.next_poll;seq=saved_sequence;
    audio_master_refresh();
    CHECK(hec.active && hec.available && !hec.failures && audio.master_in_hardware);
    CHECK(audio.master.left==25 && audio.master.right==75 && !audio.master.mute && ehw.reg==0xa1);
    CHECK(saved_sequence==seq && ec_records_containing("resumed")==1);

    /* A lone timeout must recover at 250 ms with an offline software master. */
    ac97.software_master=true;audio.master_in_codec=false;
    ehw.stuck_ibf=true;ehw.tick=hec.next_poll;
    m=(struct ciuki_mixer_master){.version=1,.size=32,.left=80,.right=80,.mute=1};seq=saved_sequence;
    uint64_t set_start=ehw.tick;
    CHECK(!audio_master_set(&m) && saved_sequence==seq+1 && m.save_state==CIUKI_MIXER_SAVED);
    CHECK(ehw.tick-set_start==500 && m.left==80 && m.mute);
    CHECK(hec.active && hec.failures==1 && !audio.master_in_hardware);
    struct audio_stream *stream;CHECK(!audio_stream_open(&stream));
    struct audio_frame frame={10000,10000},out;stream->rate=48000;
    CHECK(audio_stream_enqueue(stream,&frame,sizeof(frame))==sizeof(frame));
    audio_mix(&out,1);CHECK(!out.left && !out.right);
    m.mute=0;m.save_state=0;m.save_error=0;CHECK(!audio_master_set(&m));
    CHECK(audio_stream_enqueue(stream,&frame,sizeof(frame))==sizeof(frame));
    audio_mix(&out,1);CHECK(out.left==8000 && out.right==8000);
    m.mute=1;m.save_state=0;m.save_error=0;CHECK(!audio_master_set(&m));
    audio_stream_close(stream);
    ehw.stuck_ibf=false;ehw.tick=hec.next_poll;audio_master_refresh();
    CHECK(hec.available && hec.active && !hec.failures && audio.master_in_hardware &&
          audio.master.left==80 && audio.master.right==80 && audio.master.mute && (ehw.reg&EC_MASK)==0x41);

    /* Late output belongs to the old read and is drained before recovery. */
    ehw.stuck_obf=true;ehw.tick=hec.next_poll;audio_master_refresh();
    CHECK(hec.pending_read && hec.failures==1 && !audio.master_in_hardware);
    ehw.stuck_obf=false;ehw.tick=hec.next_poll;audio_master_refresh();
    CHECK(hec.available && !hec.pending_read && !hec.failures);
    CHECK(ec_records_containing("timeout stage=obf ms=500"));

    /* Firmware reset loses the pending reply; a fresh command must recover. */
    ehw.tick+=1000;ehw.stuck_obf=true;ehw.tick=hec.next_poll+1000;audio_master_refresh();
    CHECK(hec.pending_read && !hec.available);
    ehw.stage=0;ehw.stuck_obf=false;ehw.tick=hec.next_poll;audio_master_refresh();
    CHECK(hec.available && !hec.pending_read && !hec.failures);

    /* Even read/write/readback together cannot exceed the task budget. */
    ehw.tick+=1000;ehw.write_delay=100;m=(struct ciuki_mixer_master){.version=1,.size=32,.left=20,.right=20};
    uint64_t start=ehw.tick;CHECK(thinkpad_ec_volume_set(&hec,&m)==-ETIMEDOUT);
    CHECK(ehw.tick-start==500 && hec.active && !hec.available && hec.failures==1);
    CHECK(ec_records_containing("timeout stage=write ms=500"));
    /* Frozen clock still exhausts a bounded number of sleeping polls. */
    ehw.write_delay=0;ehw.stuck_ibf=true;ehw.frozen_clock=true;ehw.tick=hec.next_poll;
    unsigned pauses=ehw.pauses;CHECK(thinkpad_ec_volume_poll(&hec,&m)==-ETIMEDOUT);
    CHECK(ehw.pauses-pauses==500 && hec.failures==2);
    memset(&ehw,0,sizeof(ehw));ehw.reg=7;ehw.write_delay=600;io=ec_mock_io();
    CHECK(thinkpad_ec_probe(&hec,&io,true,&m)==-ETIMEDOUT && ehw.tick==500);
    CHECK(ec_records_containing("timeout stage=read ms=500"));
    capture_ec_records=false;memset(&hec,0,sizeof(hec));
    audio.ready=audio.master_in_codec=audio.master_in_hardware=false;
    puts("ThinkPad EC tolerance: 100 ms busy windows, shared 500 ms budget, sleeping polls, offline codec/software master persistence, eight failures, 10 s reprobe, late reply, resync and rate-limited records PASS");
}
/* f1-100: each T23 EC transaction costs about two 2.1 ms SMIs; every
 * transaction is counted and bounded. f2-96: one RD_EC every 2 s by default
 * (the volume keys reach the mixer again), 1 Hz with ecpoll=1, none with
 * ecpoll=0. */
static unsigned ec_window_field(const char *line, const char *name)
{
    const char *at=strstr(line,name);unsigned value=UINT32_MAX;
    CHECK(at && sscanf(at+strlen(name),"%u",&value)==1);return value;
}
static void test_thinkpad_ec_traffic(void)
{
    const char *src=NULL;
    CHECK(EC_POLL_MS==1000u && EC_DEFAULT_POLL_MS==2000u && EC_REFRESH_MS==1000u && EC_OP_TRANSACTIONS==4u);
    CHECK(thinkpad_ec_poll_option("",128,&src)==EC_DEFAULT_POLL_MS && !strcmp(src,"default"));
    static const char *const off[]={"ecpoll=0","safe=1 ecpoll=0","serial=0\r\necpoll=0\r\n"," ecpoll=0 usbscan=0",
                                    "ecpoll=1 ecpoll=0","ecpoll=0\necpoll=1"};
    for(unsigned i=0;i<6;i++) CHECK(thinkpad_ec_poll_option(off[i],strlen(off[i])+1,&src)==0 && !strcmp(src,"ecpoll=0"));
    static const char *const on[]={"ecpoll=1","safe=1 ecpoll=1","serial=0\r\necpoll=1\r\n"," usbscan=0 ecpoll=1 "};
    for(unsigned i=0;i<4;i++) CHECK(thinkpad_ec_poll_option(on[i],strlen(on[i])+1,&src)==EC_POLL_MS && !strcmp(src,"ecpoll=1"));
    static const char *const other[]={"ecpoll=00","ecpoll=11","xecpoll=1","ECPOLL=1","ecpoll=","ecpoll=2","usbscan=0 accel=0"};
    for(unsigned i=0;i<7;i++) CHECK(thinkpad_ec_poll_option(other[i],strlen(other[i])+1,&src)==EC_DEFAULT_POLL_MS && !strcmp(src,"default"));
    CHECK(thinkpad_ec_poll_option("ecpoll=10",8,&src)==EC_POLL_MS); /* bounded: the 9th byte is outside */
    CHECK(thinkpad_ec_poll_option("ecpoll=1",7,NULL)==EC_DEFAULT_POLL_MS); /* a truncated token is no token */
    CHECK(thinkpad_ec_poll_option("ecpoll=0",7,&src)==EC_DEFAULT_POLL_MS && !strcmp(src,"default"));

    /* Probe: one RD_EC. On a ready EC that is 9 port accesses, the T23's
     * ec_io=18 per 2 s window of the 1 Hz poll. */
    struct ciuki_mixer_master m={.version=1,.size=32,.left=20,.right=20};
    memset(&ehw,0,sizeof(ehw));ehw.reg=0xa7;struct thinkpad_ec_io io=ec_mock_io();
    CHECK(!thinkpad_ec_probe(&hec,&io,true,&m) && !hec.poll_ms && ehw.reads+ehw.writes==9);
    char line[192];
    CHECK(thinkpad_ec_window(&hec,line,sizeof(line)));
    CHECK(!strcmp(line,"[ec] thinkpad io=9 transactions=1 max_io=9 refused=0 requests=0 poll_ms=0 total_io=9 total_transactions=1"));
    CHECK(!thinkpad_ec_window(&hec,line,sizeof(line))); /* reset: a quiet window prints nothing */

    /* ecpoll=0 (and a probed EC before thinkpad_ec_start): no periodic
     * traffic, however long the system runs. */
    unsigned reads=ehw.reads,writes=ehw.writes;
    for(unsigned i=0;i<100;i++) { ehw.tick+=1000;CHECK(!thinkpad_ec_volume_poll(&hec,&m)); }
    CHECK(ehw.reads==reads && ehw.writes==writes && !thinkpad_ec_window(&hec,line,sizeof(line)));

    /* f2-96 default cadence: one RD_EC (9 port accesses, one transaction)
     * per 2 s window, a key press mirrored within one period; ecpoll=1: two
     * per window. The worker's wake follows next_poll as in production. */
    uint8_t saved_reg=ehw.reg;unsigned saved_volume_writes=ehw.volume_writes;
    for(unsigned rate=0;rate<2;rate++) {
        hec.poll_ms=rate ? EC_POLL_MS : EC_DEFAULT_POLL_MS;
        hec.next_poll=ehw.tick;(void)thinkpad_ec_window(&hec,line,sizeof(line));
        unsigned polls=0,windows=0,mirrored=0;uint64_t start=ehw.tick,window=ehw.tick+2000;
        uint8_t level=ehw.reg&15u;
        while(ehw.tick-start<60000) {
            if(ehw.tick>=hec.next_poll) {
                unsigned before=hec.total_transactions;
                if(polls==7) { level=(uint8_t)((level+1)%15);ehw.reg=(uint8_t)((ehw.reg&~15u)|level); } /* one key press */
                int changed=thinkpad_ec_volume_poll(&hec,&m);
                CHECK(changed>=0 && hec.total_transactions==before+1);polls++;
                if(changed==1) { mirrored++;CHECK(polls==8); }
            }
            ehw.tick++;
            if(ehw.tick>=window) {
                window+=2000;windows++;
                CHECK(thinkpad_ec_window(&hec,line,sizeof(line)));
                unsigned want=rate ? 2u : 1u;
                CHECK(ec_window_field(line,"transactions=")>=want-1 && ec_window_field(line,"transactions=")<=want+1);
                CHECK(ec_window_field(line,"max_io=")==9 && ec_window_field(line,"refused=")==0);
                CHECK(ec_window_field(line,"poll_ms=")==hec.poll_ms);
            }
        }
        /* 60 s: 30 transactions at 2 s (60 at 1 Hz), never more. */
        CHECK(windows==30 && polls>=(rate ? 59u : 29u) && polls<=(rate ? 61u : 31u) && mirrored==1);
    }
    CHECK(ehw.volume_writes==saved_volume_writes); /* the poll only reads */
    /* Back to the probed register and the poll off for the f1-100 cases. */
    hec.poll_ms=0;ehw.reg=saved_reg;hec.status=saved_reg;m.left=m.right=20;
    (void)thinkpad_ec_window(&hec,line,sizeof(line));unsigned total_before=hec.total_transactions;
    reads=ehw.reads;writes=ehw.writes;
    /* A level-only change has nothing for the EC (register 30h holds no
     * master level we write); a mute change keeps its write: read, write, proof. */
    m.left=m.right=60;CHECK(!thinkpad_ec_volume_set(&hec,&m) && ehw.reads==reads && ehw.writes==writes);
    m.mute=1;CHECK(!thinkpad_ec_volume_set(&hec,&m) && (ehw.reg&EC_MASK)==0x47 && ehw.volume_writes==1 && m.mute);
    CHECK(thinkpad_ec_window(&hec,line,sizeof(line)) && ec_window_field(line,"transactions=")==3 &&
          ec_window_field(line,"total_transactions=")==total_before+3);
    reads=ehw.reads;CHECK(!thinkpad_ec_volume_set(&hec,&m) && ehw.reads==reads); /* already muted */

    /* Requested refresh: one RD_EC, independent of the poll, at most once a second. */
    ehw.reg=0xa8;reads=ehw.reads; /* hardware keys: unmute, one level up */
    CHECK(thinkpad_ec_volume_refresh(&hec,&m)==1 && !m.mute && m.left==65 && ehw.reads>reads);
    ehw.reg=0xa9;reads=ehw.reads;
    CHECK(!thinkpad_ec_volume_refresh(&hec,&m) && ehw.reads==reads);
    ehw.tick=hec.next_refresh-1;CHECK(!thinkpad_ec_volume_refresh(&hec,&m) && ehw.reads==reads);
    ehw.tick=hec.next_refresh;CHECK(thinkpad_ec_volume_refresh(&hec,&m)==1 && m.left==70);
    CHECK(thinkpad_ec_window(&hec,line,sizeof(line)) && ec_window_field(line,"transactions=")==2);

    /* Bound: a fifth transaction of one operation is refused without port I/O. */
    struct ec_budget b=ec_budget_begin(&hec);uint8_t value;
    for(unsigned i=0;i<EC_OP_TRANSACTIONS;i++) CHECK(!ec_read(&hec,&value,&b));
    reads=ehw.reads;writes=ehw.writes;
    CHECK(ec_read(&hec,&value,&b)==-EBUSY && b.refused && ehw.reads==reads && ehw.writes==writes);
    ec_end(&hec,&b);
    CHECK(thinkpad_ec_window(&hec,line,sizeof(line)) && ec_window_field(line,"transactions=")==4 &&
          ec_window_field(line,"refused=")==1);
    /* A dead EC stays within the per-operation port-access bound. */
    for(unsigned frozen=0;frozen<2;frozen++) {
        ehw.stuck_ibf=true;ehw.frozen_clock=frozen;ehw.tick=hec.next_refresh>hec.next_poll?hec.next_refresh:hec.next_poll;
        CHECK(thinkpad_ec_volume_refresh(&hec,&m)==-ETIMEDOUT && !hec.available);
        CHECK(thinkpad_ec_window(&hec,line,sizeof(line)));
        unsigned max_io=ec_window_field(line,"max_io=");CHECK(max_io>=EC_TIMEOUT_MS && max_io<=EC_OP_IO_BOUND);
        ehw.frozen_clock=false;ehw.tick+=EC_POLL_MS;
    }
    /* Without a poll, an explicit action is also the retry, at the failure cadence. */
    ehw.stuck_ibf=false;m.mute=0;reads=ehw.reads;
    hec.next_poll=ehw.tick+EC_POLL_MS;hec.next_refresh=ehw.tick;
    CHECK(thinkpad_ec_volume_set(&hec,&m)==-ENODEV && thinkpad_ec_volume_refresh(&hec,&m)==-ENODEV && ehw.reads==reads);
    ehw.tick=hec.next_poll;
    CHECK(!thinkpad_ec_volume_set(&hec,&m) && hec.available && !hec.failures && !(ehw.reg&0x40) && ehw.reads>reads);
    CHECK(thinkpad_ec_window(&hec,line,sizeof(line)) && ec_window_field(line,"transactions=")==1);

    /* Native start: 2 s by default (one record), ecpoll=1 1 Hz, ecpoll=0
     * off; a request reaches only a running worker and is counted. */
    struct audio_state saved_audio=audio;char saved_options[sizeof(g_boot.options)];
    memcpy(saved_options,g_boot.options,sizeof(saved_options));
    static const char *const options[]={"","ecpoll=1","ecpoll=1 ecpoll=0"};
    static const char *const records[]={"[ec] thinkpad poll_ms=2000 source=default","[ec] thinkpad poll_ms=1000 source=ecpoll=1",
                                        "[ec] thinkpad poll_ms=0 source=ecpoll=0"};
    for(unsigned i=0;i<3;i++) {
        memset(g_boot.options,0,sizeof(g_boot.options));strcpy(g_boot.options,options[i]);
        ec_worker_running=false;ec_capture_begin();alloc_fail=0; /* no worker task in the host replay */
        thinkpad_ec_start();alloc_fail=-1;
        ec_expect_record(0,records[i]);ec_expect_record(1,"[ec] thinkpad worker unavailable error=-12");
        CHECK(hec.poll_ms==(i==0?EC_DEFAULT_POLL_MS:i==1?EC_POLL_MS:0) && thinkpad_ec_poll_state()==(int)hec.poll_ms);
    }
    hec.window_requests=0;thinkpad_ec_refresh_request();CHECK(!hec.window_requests && !ec_refresh_wanted);
    ec_worker_running=true;thinkpad_ec_refresh_request();CHECK(hec.window_requests==1 && ec_refresh_wanted);
    ec_capture_begin();thinkpad_ec_window_emit();
    CHECK(ec_records_containing("[ec] thinkpad io=0 transactions=0 max_io=0 refused=0 requests=1 poll_ms=0")==1);
    hec.poll_ms=0; /* the requested refresh below runs with the poll off (ecpoll=0) */
    ec_worker_running=ec_refresh_wanted=false;
    /* The worker's requested refresh reads even with the poll off. */
    hardware_setup(&ac97);ac97.software_master=false;audio.ready=true;audio.master_in_hardware=true;
    audio.master=(struct ciuki_mixer_master){.version=1,.size=32,.left=50,.right=50};
    ehw.reg=0xe9;ehw.tick=hec.next_refresh>hec.next_poll?hec.next_refresh:hec.next_poll;reads=ehw.reads;
    audio_master_refresh();CHECK(ehw.reads==reads && !audio.master.mute);
    audio_master_refresh_requested();CHECK(ehw.reads>reads && audio.master.mute && audio.master_in_hardware);
    capture_ec_records=false;memcpy(g_boot.options,saved_options,sizeof(saved_options));audio=saved_audio;
    memset(&hec,0,sizeof(hec));
    puts("ThinkPad EC f1-100/f2-96: 2 s default poll of one transaction per window and a key press mirrored within one period (ecpoll=1 1 Hz, ecpoll=0 off and wins), one-transaction probe, no level-only traffic, mute write kept, 1 s requested refresh, counted window record, 4-transaction and port-access bounds, retry by explicit action PASS");
}
/* fx-3: the T23 trial of 9a60215f logged `[ec] thinkpad gate=ec_handshake_failed
 * stage=probe error=-19`: the quirk probed the generic EC at audio init, before
 * the ACPI inventory had settled, and never again on a firmware-owned machine.
 * This T23-shaped broker models the legacy binding of ec.c (register 30h,
 * level 0..14 + mute bit 6) and its attach states. */
static int t23_attach_result;
static unsigned t23_transactions, t23_writes;
static uint8_t t23_reg;
static int t23_transfer_counted(bool write, uint8_t address, uint8_t *value, unsigned ms, unsigned *cost)
{
    CHECK(address==EC_AUDIO && ms>0 && ms<=EC_TIMEOUT_MS && !t23_attach_result);
    t23_transactions++;
    if (cost) *cost=7;
    if (write) { t23_reg=*value; t23_writes++; } else *value=t23_reg;
    return 0;
}
static int t23_transfer(bool write, uint8_t address, uint8_t *value)
{ return t23_transfer_counted(write,address,value,EC_TIMEOUT_MS,NULL); }
static int t23_attach(void) { return t23_attach_result; }
static int t23_failing_transfer(bool write, uint8_t address, uint8_t *value, unsigned ms, unsigned *cost)
{ (void)write; (void)address; (void)value; (void)ms; if (cost) *cost=0; t23_transactions++; return -ETIMEDOUT; }
static bool t23_legacy(void) { return true; }
static void test_thinkpad_ec_t23_attach(void)
{
    struct audio_state saved_audio=audio;uint32_t flags=g_boot.flags;uint64_t ticks=g_ticks;
    size_t n=ec_test_table(ec_table_memory,"IBM","26473RG","Not Available");ec_test_entry(n);ec_table_mapped=true;
    memset(&hec,0,sizeof(hec));g_boot.flags=0;g_ticks=1000;
    host_ec_transfer=t23_transfer;host_ec_transfer_counted=t23_transfer_counted;
    host_ec_attach=t23_attach;host_ec_legacy=t23_legacy;
    t23_reg=0x07;t23_transactions=t23_writes=0;t23_attach_result=-EAGAIN;
    audio_settings_load(&vfs);
    audio.master=(struct ciuki_mixer_master){.version=1,.size=32,.left=20,.right=20};audio.master_in_hardware=false;
    /* Audio init, inventory still running: deferred, no EC I/O, no failure. */
    ec_capture_begin();thinkpad_ec_init();
    CHECK(!hec.active && !t23_transactions && !audio.master_in_hardware);
    CHECK(ec_records_containing("[ec] thinkpad deferred until=acpi_inventory")==1 && !ec_records_containing("handshake_failed"));
    unsigned smbios=ec_records_containing("[smbios]");CHECK(smbios==3);
    thinkpad_ec_init();CHECK(ec_records_containing("deferred")==1 && ec_records_containing("[smbios]")==3);
    thinkpad_ec_start();CHECK(!ec_records_containing("poll_ms")); /* nothing to poll yet */
    /* Inventory settled with firmware ownership: legacy attach, one RD_EC. */
    t23_attach_result=0;thinkpad_ec_init();
    CHECK(hec.active && hec.available && audio.master_in_hardware && t23_transactions==1 && !t23_writes);
    CHECK(ec_records_containing("[ec] thinkpad transport=legacy")==1 && ec_records_containing("[smbios]")==3);
    CHECK(ec_records_containing("[ec] thinkpad volume=7 mute=0")==1);
    thinkpad_ec_init();CHECK(t23_transactions==1); /* attach once */
    /* The worker starts once even if both audio init and the attach ask. */
    ec_worker_running=true;thinkpad_ec_start();CHECK(!ec_records_containing("poll_ms"));ec_worker_running=false;
    /* Volume round trip with the shared master (tray/Control Panel/mixer). */
    hardware_setup(&ac97);ac97.software_master=false;audio.ready=true;
    hec.poll_ms=EC_DEFAULT_POLL_MS;
    t23_reg=0x0a;g_ticks=hec.next_poll;unsigned seq=saved_sequence;audio_master_refresh();   /* 3 presses up in one 2 s poll */
    CHECK(audio.master.left==35 && audio.master.right==35 && !audio.master.mute && saved_sequence==seq);
    /* fx-9b: applied, not saved on the key path (the desktop and the
     * shutdown flush persist it) */
    CHECK(audio.master.save_state==CIUKI_MIXER_UNSAVED && !audio.master.save_error && !hw.codec[2/2]); /* codec at unity under the EC amplifier */
    unsigned before=t23_transactions;
    struct ciuki_mixer_master m=audio.master;m.left=m.right=60;m.save_state=m.save_error=0;
    CHECK(!audio_master_set(&m) && audio.master.left==60 && t23_transactions==before); /* level-only: no EC I/O */
    g_ticks=hec.next_poll;audio_master_refresh();
    CHECK(audio.master.left==60 && t23_transactions==before+1);    /* the poll does not undo the tray */
    t23_reg=0x09;g_ticks=hec.next_poll;audio_master_refresh();     /* one press down */
    CHECK(audio.master.left==55 && !audio.master.mute);
    t23_reg=0x49;g_ticks=hec.next_poll;audio_master_refresh();     /* hardware mute */
    CHECK(audio.master.left==55 && audio.master.mute);
    m=audio.master;m.mute=0;m.save_state=m.save_error=0;before=t23_writes;
    CHECK(!audio_master_set(&m) && !audio.master.mute && t23_writes==before+1 && t23_reg==0x09); /* tray unmute reaches the EC */
    g_ticks=hec.next_poll;audio_master_refresh();
    CHECK(audio.master.left==55 && !audio.master.mute);            /* and the next poll agrees */
    /* An attach refusal is reported once, without I/O. */
    memset(&hec,0,sizeof(hec));audio.master_in_hardware=false;t23_attach_result=-19;before=t23_transactions;ec_capture_begin();
    thinkpad_ec_init();CHECK(!hec.active && t23_transactions==before && ec_records_containing("stage=attach error=-19")==1);
    host_ec_transfer=0;host_ec_transfer_counted=0;host_ec_attach=0;host_ec_legacy=0;
    capture_ec_records=false;memset(&hec,0,sizeof(hec));audio=saved_audio;g_boot.flags=flags;g_ticks=ticks;
    puts("ThinkPad EC fx-3: T23 attach deferred until the inventory settles, legacy transport, one probe read, single worker; volume round trip: multi-press poll, tray level kept by the poll, hardware mute, tray unmute written PASS");
}
/* fx-3 follow-up (lead decision 2026-10-23): the system master and the EC
 * level are one volume. A tray/mixer change is written once, 250 ms after
 * the last change; a key press is mirrored first and the EC requantized
 * only after the keys are quiet; 0 <-> 0 and 100 <-> 14 at the limits; mute
 * in the same register write; ecpoll=0 disables EC access entirely. Run for
 * both transports (firmware-owned legacy binding and ACPI-owned engine). */
static bool t23_legacy_mode;
static bool t23_mode(void) { return t23_legacy_mode; }
static void t23_turn(uint64_t tick) { g_ticks=tick; audio_master_refresh(); }
static void t23_tray(unsigned level, unsigned mute)
{
    struct ciuki_mixer_master m=audio.master;m.left=m.right=level;m.mute=mute;m.save_state=m.save_error=0;
    CHECK(!audio_master_set(&m) && audio.master.left==level && audio.master.mute==mute);
}
static void test_thinkpad_ec_one_volume(bool legacy)
{
    struct audio_state saved_audio=audio;uint32_t flags=g_boot.flags;uint64_t ticks=g_ticks;
    char saved_options[sizeof(g_boot.options)];memcpy(saved_options,g_boot.options,sizeof(saved_options));
    size_t n=ec_test_table(ec_table_memory,"IBM","26473RG","Not Available");ec_test_entry(n);ec_table_mapped=true;
    memset(&hec,0,sizeof(hec));g_boot.flags=0;g_ticks=1000;memset(g_boot.options,0,sizeof(g_boot.options));
    host_ec_transfer=t23_transfer;host_ec_transfer_counted=t23_transfer_counted;host_ec_attach=t23_attach;
    t23_legacy_mode=legacy;host_ec_legacy=t23_mode;
    t23_reg=0x07;t23_transactions=t23_writes=0;t23_attach_result=0;
    audio_settings_load(&vfs);hardware_setup(&ac97);ac97.software_master=false;audio.ready=true;
    audio.master=(struct ciuki_mixer_master){.version=1,.size=32,.left=20,.right=20};audio.master_in_hardware=false;
    ec_capture_begin();thinkpad_ec_init();
    CHECK(hec.active && audio.master_in_hardware && t23_transactions==1 && !t23_writes);
    CHECK(ec_records_containing(legacy?"[ec] thinkpad transport=legacy":"[ec] thinkpad transport=acpi")==1);
    ec_worker_running=false;alloc_fail=0;thinkpad_ec_start();alloc_fail=-1; /* no worker task in the host replay */
    CHECK(hec.poll_ms==EC_DEFAULT_POLL_MS && hec.level_sync && hec.sync_pending);
    CHECK(thinkpad_ec_level(0)==0 && thinkpad_ec_level(5)==1 && thinkpad_ec_level(20)==3 && thinkpad_ec_level(50)==7 &&
          thinkpad_ec_level(95)==13 && thinkpad_ec_level(100)==14);
    /* Boot: the saved master (20) sets the EC once (7 -> 3). */
    t23_turn(g_ticks);CHECK(t23_reg==0x03 && t23_writes==1 && audio.master.left==20);
    /* Tray drag 60, 65 within 100 ms: no EC access until 250 ms after the last, then one write. */
    unsigned before=t23_transactions;uint64_t t=g_ticks+100;g_ticks=t;
    t23_tray(60,0);g_ticks=t+100;t23_tray(65,0);CHECK(t23_transactions==before && hec.sync_pending);
    t23_turn(t+300);CHECK(t23_transactions==before && t23_reg==0x03);           /* 200 ms after the last: not yet */
    t23_turn(t+350);CHECK(t23_reg==0x09 && t23_writes==2 && audio.master.left==65 && !hec.sync_pending);
    /* A key press after a tray change: the press wins, then one requantizing write. */
    t=g_ticks+1000;g_ticks=t;t23_tray(70,0);                                      /* EC target 10 */
    t23_reg=0x0a;                                                                 /* user presses up: 9 -> 10 */
    t23_turn(t+250);CHECK(audio.master.left==75 && t23_writes==2 && t23_reg==0x0a); /* mirrored, no write yet */
    t23_turn(t+400);CHECK(t23_writes==2);                                         /* keys not quiet for 250 ms */
    t23_turn(t+500);CHECK(t23_reg==0x0b && t23_writes==3 && audio.master.left==75); /* 75 -> 11 */
    /* Limits: 100 <-> 14 and 0 <-> 0; a press at a bound changes nothing. */
    t=g_ticks+1000;g_ticks=t;t23_tray(100,0);t23_turn(t+250);CHECK(t23_reg==0x0e && audio.master.left==100);
    unsigned writes=t23_writes;t23_turn(hec.next_poll);CHECK(audio.master.left==100 && t23_writes==writes); /* up at 14 */
    t23_reg=0x0d;t23_turn(hec.next_poll);CHECK(audio.master.left==95);           /* one press down: 95 -> 13, no write */
    t23_turn(hec.sync_due>hec.next_poll?hec.sync_due:hec.next_poll);CHECK(t23_writes==writes && t23_reg==0x0d);
    t=g_ticks+1000;g_ticks=t;t23_tray(0,0);t23_turn(t+250);CHECK(t23_reg==0x00 && audio.master.left==0);
    t23_reg=0x01;t23_turn(hec.next_poll);CHECK(audio.master.left==5);            /* one press up from 0: 5 -> 1 */
    writes=t23_writes;t23_turn(hec.next_poll);CHECK(t23_writes==writes);
    /* Mute: the tray writes bit 6 at once (level kept); a hardware unmute is mirrored, no write. */
    writes=t23_writes;t23_tray(5,1);CHECK(t23_reg==0x41 && t23_writes==writes+1);
    t23_reg=0x01;t23_turn(hec.next_poll);CHECK(!audio.master.mute && audio.master.left==5 && t23_writes==writes+1);
    /* A failing sync write never spins the worker: it waits for the failure cadence. */
    t23_attach_result=-5; /* the broker refuses: every transfer fails */
    t=g_ticks+1000;g_ticks=t;t23_tray(60,0);CHECK(hec.sync_pending);
    g_ticks=t+250;CHECK(ec_wait_ms()==0);
    host_ec_transfer_counted=t23_failing_transfer;audio_master_refresh();
    CHECK(!hec.available && hec.sync_pending && hec.sync_due==hec.next_poll && ec_wait_ms()==hec.poll_ms);
    host_ec_transfer_counted=t23_transfer_counted;t23_attach_result=0;
    capture_ec_records=false;memset(&hec,0,sizeof(hec));
    /* ecpoll=0: no EC access at all; the tray stays the software/codec master. */
    strcpy(g_boot.options,"ecpoll=0");audio.master_in_hardware=false;before=t23_transactions;ec_capture_begin();
    thinkpad_ec_init();CHECK(!hec.active && !audio.master_in_hardware && t23_transactions==before);
    CHECK(ec_records_containing("[ec] thinkpad gate=ecpoll_off")==1);
    t23_tray(40,0);t23_turn(g_ticks+5000);CHECK(t23_transactions==before && hw.codec[2/2]!=0);
    host_ec_transfer=0;host_ec_transfer_counted=0;host_ec_attach=0;host_ec_legacy=0;
    capture_ec_records=false;memset(&hec,0,sizeof(hec));memcpy(g_boot.options,saved_options,sizeof(saved_options));
    audio=saved_audio;g_boot.flags=flags;g_ticks=ticks;
    printf("ThinkPad EC fx-3 one volume (%s): boot sync, coalesced tray write, press after tray change, limits 0/14, mute, ecpoll=0 without EC access PASS\n",
           legacy?"legacy":"acpi");
}
/* fx-9b: what a volume key cost before (f4-29: AUDIO.CFG saved on the EC
 * worker, vfs_commit = a barrier over every dirty block of the system disk)
 * and the key path now: applied only, no filesystem or disk access, one
 * AUDIO.CFG write at the shutdown flush, none if a tray save came later. */
static void test_thinkpad_ec_key_persistence(void)
{
    struct audio_state saved_audio=audio;uint32_t flags=g_boot.flags;uint64_t ticks=g_ticks;
    char saved_options[sizeof(g_boot.options)];memcpy(saved_options,g_boot.options,sizeof(saved_options));
    size_t n=ec_test_table(ec_table_memory,"IBM","26473RG","Not Available");ec_test_entry(n);ec_table_mapped=true;
    memset(&hec,0,sizeof(hec));g_boot.flags=0;g_ticks=1000;memset(g_boot.options,0,sizeof(g_boot.options));
    host_ec_transfer=t23_transfer;host_ec_transfer_counted=t23_transfer_counted;host_ec_attach=t23_attach;
    t23_legacy_mode=true;host_ec_legacy=t23_mode;
    t23_reg=0x07;t23_transactions=t23_writes=0;t23_attach_result=0;
    audio_settings_load(&vfs);hardware_setup(&ac97);ac97.software_master=false;audio.ready=true;audio.initialized=true;
    audio.master=(struct ciuki_mixer_master){.version=1,.size=32,.left=35,.right=35};audio.master_in_hardware=false;
    ec_capture_begin();thinkpad_ec_init();CHECK(hec.active && audio.master_in_hardware);
    hec.poll_ms=EC_DEFAULT_POLL_MS;
    /* Another writer's uncommitted file on C: (its FAT and directory
     * sectors are dirty in the shared cache). */
    static struct vfs_table table;CHECK(!vfs_table_init(&vfs,&table,2));
    int fd=vfs_open(&table,"C:\\GAME.SAV",VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0);CHECK(fd>=0);
    static uint8_t block[4096];
    for(unsigned i=0;i<16;i++){memset(block,i+1,sizeof(block));size_t done;CHECK(!vfs_write(&table,fd,block,sizeof(block),&done)&&done==sizeof(block));}
    /* f4-29's save, as the EC worker ran it per key press: a 48-byte record
     * and vfs_commit, a barrier over the whole device. */
    unsigned writes=disk[0].writes,flushes=disk[0].flush_calls;uint32_t seq=saved_sequence;
    kmutex_lock(&audio_lock.control);CHECK(!save_master());kmutex_unlock(&audio_lock.control);
    unsigned old_writes=disk[0].writes-writes,old_flushes=disk[0].flush_calls-flushes;
    CHECK(saved_sequence==seq+1 && old_writes>=2 && old_flushes>=1);
    /* fx-9b key path: a burst of presses over six 2 s polls (7 -> 13). */
    writes=disk[0].writes;flushes=disk[0].flush_calls;unsigned reads=disk[0].reads;seq=saved_sequence;
    unsigned transactions=t23_transactions;
    for(unsigned press=1;press<=6;press++) {
        t23_reg=(uint8_t)(0x07+press);g_ticks=hec.next_poll;audio_master_refresh();
        CHECK(audio.master.left==35u+press*5u && audio.master.save_state==CIUKI_MIXER_UNSAVED && !audio.master.save_error);
    }
    CHECK(disk[0].writes==writes && disk[0].flush_calls==flushes && disk[0].reads==reads && saved_sequence==seq);
    unsigned key_transactions=t23_transactions-transactions;CHECK(key_transactions==6); /* one RD_EC per poll */
    /* Shutdown: one AUDIO.CFG record, then nothing more to write. */
    CHECK(!audio_settings_flush() && saved_sequence==seq+1 && audio.master.save_state==CIUKI_MIXER_SAVED);
    CHECK(!audio_settings_flush() && saved_sequence==seq+1);
    struct ciuki_mixer_master burst=audio.master;
    audio_settings_load(&vfs);CHECK(audio.master.left==burst.left && audio.master.right==burst.right && !audio.master.mute);
    audio.master=burst;audio.master_in_hardware=true;
    /* A tray save after a key change already holds the newest master. */
    t23_reg=0x0c;g_ticks=hec.next_poll;audio_master_refresh();CHECK(audio.master.save_state==CIUKI_MIXER_UNSAVED);
    struct ciuki_mixer_master m=audio.master;m.left=m.right=40;m.save_state=m.save_error=0;
    seq=saved_sequence;CHECK(!audio_master_set(&m) && saved_sequence==seq+1);
    CHECK(!audio_settings_flush() && saved_sequence==seq+1);
    CHECK(!vfs_close(&table,fd));vfs_table_destroy(&table);
    host_ec_transfer=0;host_ec_transfer_counted=0;host_ec_attach=0;host_ec_legacy=0;
    capture_ec_records=false;memset(&hec,0,sizeof(hec));memcpy(g_boot.options,saved_options,sizeof(saved_options));
    audio=saved_audio;g_boot.flags=flags;g_ticks=ticks;
    printf("ThinkPad EC fx-9b: f4-29 key save wrote %u sectors with %u FLUSH CACHE (device-wide barrier, other writers' metadata included); key path now 6 presses = %u RD_EC, 0 disk reads/writes/flushes, 0 AUDIO.CFG records; shutdown flush 1 record; tray save supersedes PASS\n",
           old_writes,old_flushes,key_transactions);
}
/* fx-26: a volume key reaches the master within one NVRAM watch period
 * (100 ms) instead of the 2 s poll, with no EC traffic while idle beyond
 * the f2-96 poll; repeated presses follow at the active cadence even when
 * the NVRAM byte does not move; key-driven reads are bounded. The worker
 * model wakes exactly when ec_next_ms says, as ec_worker does. */
struct ec_keys_run { uint64_t first_change, transactions, reads; unsigned changes; };
static struct ec_keys_run ec_keys_until(struct ciuki_mixer_master *m, uint64_t until, uint64_t press_at, unsigned presses,
                                        unsigned spacing, bool nvram_tracks)
{
    struct ec_keys_run r={UINT64_MAX,hec.total_transactions,ehw.register_reads,0};
    uint64_t wake=ehw.tick; unsigned pressed=0;
    while (ehw.tick<until) {
        if (pressed<presses && ehw.tick>=press_at+(uint64_t)pressed*spacing) {
            static int direction=1;
            uint8_t level=(uint8_t)(ehw.reg&15u);
            if (level>=14) direction=-1;
            if (level==0) direction=1;
            level=(uint8_t)(level+direction);
            ehw.reg=(uint8_t)((ehw.reg&~15u)|level);
            if (nvram_tracks) ehw.nvram=(uint8_t)(((ehw.nvram&0x80u)^0x80u)|(ehw.reg&0x4fu));
            pressed++;
        }
        if (ehw.tick>=wake) {
            int changed=thinkpad_ec_volume_poll(&hec,m); CHECK(changed>=0);
            if (changed==1) { r.changes++; if (r.first_change==UINT64_MAX) r.first_change=ehw.tick; }
            wake=ehw.tick+ec_next_ms(&hec,ehw.tick,hec.poll_ms);
            if (wake==ehw.tick) wake++;
        }
        ehw.tick++;
    }
    r.transactions=hec.total_transactions-r.transactions; r.reads=ehw.register_reads-r.reads;
    return r;
}
static void test_thinkpad_ec_keys(void)
{
    CHECK(EC_WATCH_MS==100u && EC_TRIGGER_MS==100u && EC_ACTIVE_MS==250u && EC_ACTIVE_HOLD_MS==3000u);
    struct ciuki_mixer_master m={.version=1,.size=32,.left=50,.right=50};
    char line[192];
    /* Before (f2-96, no key watch): the press waits for the 2 s poll. */
    memset(&ehw,0,sizeof(ehw));ehw.reg=0x07;struct thinkpad_ec_io io=ec_mock_io();
    CHECK(!thinkpad_ec_probe(&hec,&io,true,&m));hec.poll_ms=EC_DEFAULT_POLL_MS;hec.next_poll=ehw.tick+EC_DEFAULT_POLL_MS;
    uint64_t start=ehw.tick;
    struct ec_keys_run before=ec_keys_until(&m,start+2100,start+10,1,0,false);
    uint64_t before_ms=before.first_change-(start+10);
    CHECK(before.changes==1 && before_ms>1900);
    /* fx-26: NVRAM tracks the keys. Idle: one RD_EC per 2 s, ten NVRAM reads per second, no other EC I/O. */
    memset(&ehw,0,sizeof(ehw));ehw.reg=0x07;ehw.nvram=0x07;io=ec_mock_io();io.nvram=ec_mock_nvram;
    m=(struct ciuki_mixer_master){.version=1,.size=32,.left=50,.right=50};
    CHECK(!thinkpad_ec_probe(&hec,&io,true,&m));hec.poll_ms=EC_DEFAULT_POLL_MS;hec.next_poll=ehw.tick+EC_DEFAULT_POLL_MS;
    (void)thinkpad_ec_window(&hec,line,sizeof(line));(void)thinkpad_ec_keys_window(&hec,line,sizeof(line));
    start=ehw.tick;
    struct ec_keys_run idle=ec_keys_until(&m,start+60000,0,0,0,true);
    unsigned idle_nvram=ehw.nvram_reads;
    CHECK(!idle.changes && idle.transactions>=29 && idle.transactions<=31 && idle_nvram>=590 && idle_nvram<=610);
    CHECK(!thinkpad_ec_keys_window(&hec,line,sizeof(line))); /* nothing to report while idle */
    /* One press, at any phase of the 2 s poll: mirrored within one watch period. */
    uint64_t worst=0;
    for (unsigned phase=0;phase<2000;phase+=37) {
        start=ehw.tick;
        struct ec_keys_run one=ec_keys_until(&m,start+4000,start+phase,1,0,true);
        CHECK(one.changes==1 && one.first_change>=start+phase);
        uint64_t ms=one.first_change-(start+phase); if (ms>worst) worst=ms;
        CHECK(one.transactions<=1+2+12); /* the trigger, the 2 s polls, the active cadence */
        (void)ec_keys_until(&m,ehw.tick+4000,0,0,0,true); /* quiet again */
    }
    CHECK(worst<=EC_WATCH_MS);
    CHECK(!thinkpad_ec_window(&hec,line,sizeof(line)) || ec_window_field(line,"refused=")==0);
    /* A held key (a press every 100 ms for 2 s): every step mirrored, at most
     * one key-driven RD_EC per 100 ms (2.1 ms SMI each on the T23: <= 2.1 %). */
    (void)thinkpad_ec_keys_window(&hec,line,sizeof(line));
    ehw.reg=0x00;ehw.nvram=hec.nvram_byte=0x00;hec.status=0x00;m.left=m.right=0;
    start=ehw.tick;
    struct ec_keys_run held=ec_keys_until(&m,start+2500,start+5,14,100,true);
    CHECK(held.changes>=10 && m.left==70 && held.transactions<=26);
    CHECK(thinkpad_ec_keys_window(&hec,line,sizeof(line)));
    CHECK(ec_window_field(line,"nvram_changes=")==14 && ec_window_field(line,"missed=")==0);
    CHECK(ec_window_field(line,"triggered=")>=10 && ec_window_field(line,"triggered=")<=14);
    (void)ec_keys_until(&m,ehw.tick+4000,0,0,0,true);
    /* NVRAM does not track: the first press waits for the 2 s poll (counted
     * as missed), the next presses follow at the 250 ms active cadence, and
     * 3 s after the last one the cadence is 2 s again. */
    (void)thinkpad_ec_keys_window(&hec,line,sizeof(line));
    ehw.reg=0x05;hec.status=0x05;m.left=m.right=25;
    start=ehw.tick;uint64_t first_press=hec.next_poll-1500; if (first_press<start) first_press=start;
    struct ec_keys_run blind=ec_keys_until(&m,hec.next_poll+10,first_press,1,0,false);
    CHECK(blind.changes==1);
    start=ehw.tick;
    struct ec_keys_run follow=ec_keys_until(&m,start+400,start+100,1,0,false);
    uint64_t follow_ms=follow.first_change-(start+100);
    CHECK(follow.changes==1 && follow_ms<=EC_ACTIVE_MS);
    CHECK(thinkpad_ec_keys_window(&hec,line,sizeof(line)) && ec_window_field(line,"missed=")==2 &&
          ec_window_field(line,"active_reads=")>=1);
    start=ehw.tick;
    struct ec_keys_run settle=ec_keys_until(&m,start+10000,0,0,0,false);
    CHECK(!settle.changes && settle.transactions<=12+5);
    start=ehw.tick;
    struct ec_keys_run later=ec_keys_until(&m,start+10000,0,0,0,false);
    CHECK(later.transactions>=4 && later.transactions<=6); /* back to one RD_EC per 2 s */
    /* ecpoll=0 (poll off): no NVRAM watch, no EC traffic. */
    hec.poll_ms=0;unsigned nv=ehw.nvram_reads;start=ehw.tick;
    for (unsigned i=0;i<100;i++) { ehw.tick+=100;CHECK(!thinkpad_ec_volume_poll(&hec,&m)); }
    CHECK(ehw.nvram_reads==nv && ec_next_ms(&hec,ehw.tick,60000u)==60000u);
    memset(&hec,0,sizeof(hec));
    printf("ThinkPad EC fx-26: volume key to master before (2 s poll) %llu ms, with the NVRAM watch at most %llu ms at every poll phase; "
           "idle 60 s = %llu RD_EC and %u NVRAM reads; held key 14 steps in %llu RD_EC; blind NVRAM: next press within %llu ms (active cadence) PASS\n",
           (unsigned long long)before_ms,(unsigned long long)worst,(unsigned long long)idle.transactions,
           idle_nvram,(unsigned long long)held.transactions,(unsigned long long)follow_ms);
}
/* volkeys: a failed transaction followed by recovery must adopt the keys the
 * firmware applied meanwhile; the old recovery rewrote the register from the
 * stale shared master (each press reverted, nothing logged). */
static void test_thinkpad_ec_volkeys(void)
{
    struct ciuki_mixer_master m={.version=1,.size=32,.left=0,.right=0};
    memset(&ehw,0,sizeof(ehw));ehw.reg=0;struct thinkpad_ec_io io=ec_mock_io();
    CHECK(!thinkpad_ec_probe(&hec,&io,true,&m) && hec.available);
    hec.poll_ms=EC_DEFAULT_POLL_MS;hec.level_sync=true;hec.sync_pending=false;
    uint64_t t0=ehw.tick;hec.next_poll=t0;
    ehw.stuck_ibf=true;CHECK(thinkpad_ec_volume_poll(&hec,&m)<0 && !hec.available);   /* one failed read */
    ehw.stuck_ibf=false;ehw.reg=3;                                                    /* three presses meanwhile */
    ehw.tick+=EC_REPROBE_MS+1;hec.next_poll=ehw.tick;
    CHECK(thinkpad_ec_volume_poll(&hec,&m)==1);
    CHECK(ehw.reg==3 && ehw.volume_writes==0);   /* the register was not rewritten */
    CHECK(m.left==15 && m.right==15 && hec.available);
    char line[256];
    CHECK(thinkpad_ec_poll_window(&hec,line,sizeof(line),&m) && strstr(line,"mirrors=2 changes=1 errors=1") && strstr(line,"status=03"));
}
static void test_thinkpad_ec(void)
{
    test_thinkpad_ec_init();
    test_thinkpad_ec_records();
    test_thinkpad_ec_reserved_table();
    const uint8_t table[]={1,8,0,0,1,2,3,0,'I','B','M',0,'2','6','4','7',0,'T','h','i','n','k','P','a','d',' ','T','2','3',0,0,127,4,0,0,0,0};
    CHECK(thinkpad_ec_identity(table,sizeof(table)));
    uint8_t bad[sizeof(table)];memcpy(bad,table,sizeof(table));bad[8]='L';CHECK(!thinkpad_ec_identity(bad,sizeof(bad)));
    memcpy(bad,table,sizeof(table));bad[1]=3;CHECK(!thinkpad_ec_identity(bad,sizeof(bad)));
    for(unsigned n=0;n<sizeof(table);n++) if(n<31) CHECK(!thinkpad_ec_identity(table,n));
    uint8_t entry[31]={0};memcpy(entry,"_SM_",4);entry[5]=31;memcpy(entry+16,"_DMI_",5);
    entry[22]=sizeof(table);entry[25]=0xe0;/* set both checksums below */
    uint8_t sum=0;for(unsigned i=16;i<31;i++)sum+=entry[i];entry[21]-=sum;
    sum=0;for(unsigned i=0;i<31;i++)sum+=entry[i];entry[4]-=sum;
    uint32_t addr;uint16_t len;CHECK(thinkpad_ec_entry(entry,31,&addr,&len)&&addr==0xe000&&len==sizeof(table));
    entry[4]++;CHECK(!thinkpad_ec_entry(entry,31,&addr,&len));
    struct ciuki_mixer_master m={.version=1,.size=32,.left=20,.right=20};
    memset(&ehw,0,sizeof(ehw));ehw.reg=0xa7;struct thinkpad_ec_io io=ec_mock_io();
    CHECK(thinkpad_ec_probe(&hec,&io,false,&m)==-ENODEV && !ehw.reads && !ehw.writes);
    CHECK(!thinkpad_ec_probe(&hec,&io,true,&m)&&hec.active&&m.left==20&&m.right==20&&!m.mute&&ehw.reg==0xa7);
    unsigned reads=ehw.reads;CHECK(!thinkpad_ec_volume_poll(&hec,&m)&&ehw.reads==reads); /* off by default */
    hec.poll_ms=EC_POLL_MS;CHECK(!thinkpad_ec_volume_poll(&hec,&m)&&ehw.reads==reads);  /* not due yet */
    for(unsigned i=1;i<=7;i++) {                  /* up to the saturating maximum 14 */
        ehw.reg=0xa0|(7+i);ehw.tick=hec.next_poll;
        int changed=thinkpad_ec_volume_poll(&hec,&m);
        CHECK(changed==1&&m.left==20u+i*5u&&m.right==m.left&&!m.mute);
    }
    for(unsigned i=1;i<=14;i++) {                 /* and down to 0, clamped at 0 */
        ehw.reg=0xa0|(14-i);ehw.tick=hec.next_poll;
        int changed=thinkpad_ec_volume_poll(&hec,&m);
        CHECK(changed==1&&m.left==(i<11?55u-i*5u:0u)&&m.right==m.left&&!m.mute);
    }
    ehw.reg=0xe7;ehw.tick=hec.next_poll;CHECK(thinkpad_ec_volume_poll(&hec,&m)==1&&m.left==35&&m.mute);
    ehw.reg=0xa7;ehw.tick=hec.next_poll;CHECK(thinkpad_ec_volume_poll(&hec,&m)==1&&!m.mute);
    hardware_setup(&ac97);ac97.software_master=false;audio.ready=true;audio.master_in_hardware=true;
    audio.master=m;ehw.reg=0xa7;ehw.tick=hec.next_poll;audio_master_refresh();
    CHECK(audio.master.left==35&&!audio.master.mute);
    m=(struct ciuki_mixer_master){.version=1,.size=32,.left=20,.right=20};
    CHECK(!audio_master_set(&m)&&m.left==20&&ehw.reg==0xa7);
    /* EC observations save the new master preference through the normal path
     * (7 -> 4 between two polls: three presses down, fx-3). */
    uint32_t sequence=saved_sequence;ehw.reg=0xe4;ehw.tick=hec.next_poll;audio_master_refresh();
    CHECK(audio.master.left==5&&audio.master.mute&&audio.master.save_state==CIUKI_MIXER_UNSAVED&&saved_sequence==sequence&&hw.codec[2/2]==0x8000);
    audio.master_in_hardware=false;audio.ready=false;
    for(unsigned fault=0;fault<5;fault++) {
        memset(&ehw,0,sizeof(ehw));ehw.reg=7;m=(struct ciuki_mixer_master){.left=20,.right=20,.mute=fault==3};
        ehw.absent=fault==0;ehw.stuck_ibf=fault==1;ehw.stuck_obf=fault==2;ehw.reject_write=fault==3;
        if(fault==4){ehw.stuck_ibf=true;ehw.frozen_clock=true;}
        io=ec_mock_io();CHECK(thinkpad_ec_probe(&hec,&io,true,&m)<0&&!hec.active&&ehw.tick<=EC_TIMEOUT_MS&&ehw.pauses<=EC_TIMEOUT_MS);
        CHECK(strstr(audio_log,"[ec] thinkpad gate=ec_handshake_failed stage=probe error="));
        reads=ehw.reads;CHECK(thinkpad_ec_volume_poll(&hec,&m)==-ENODEV&&ehw.reads==reads);
    }
    memset(&ehw,0,sizeof(ehw));ehw.reg=15;io=ec_mock_io();CHECK(thinkpad_ec_probe(&hec,&io,true,&m)==-EIO);
    test_thinkpad_ec_tolerance();
    test_thinkpad_ec_traffic();
    test_thinkpad_ec_t23_attach();
    test_thinkpad_ec_one_volume(true);
    test_thinkpad_ec_one_volume(false);
    test_thinkpad_ec_key_persistence();
    test_thinkpad_ec_keys();
    test_thinkpad_ec_volkeys();
    puts("ThinkPad EC: IBM/DMI gates, timed IBF/OBF read/write/readback, levels/mute, preserved bits, amplifier unity and bounded faults PASS");
}
