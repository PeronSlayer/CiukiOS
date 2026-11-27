/* fx-glacc round 2 (build/codex/review-glacc-1.md finding 1): one Automatic
 * Skip Driver policy for the display class, across whole starts, on the
 * production pieces: the loader's step (sector 9 state and skips into the boot
 * flags, as startup.inc and tests/host/bootstat_test.c model it), the boot-status
 * agent (core/bootstat.c), the registry's gate (drivers/video/registry.c
 * display_accel_disabled, which drivers/fbdev.c fbdev_accel_schedule asks
 * before it begins the display class) and DM8 with its per-device record
 * (drivers/video/attempt.c) over the DM8 fixture's committed/cache VFS.
 *
 * Windows 98 ASD "tracks device load failures by identifying the specific
 * device(s)" and disables that device "after two failed attempts to load";
 * the user re-enables it from the Automatic Skip Driver Agent (Resource Kit
 * chapter 27). Before this round the class counter skipped the whole display
 * class at its second blamed start: the gate then refused before DM8 could
 * read the administrator's retry, and it disabled the Savage while DM8's
 * unrelated-panic exemption still allowed an attempt.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main display_attempt_base_main
#define klog display_attempt_base_klog
#include "display_attempt_test.c"
#undef klog
#undef main
#include <stdlib.h>
#include <ciuki/abi.h>
#include <ciuki/boot_info.h>
#include <ciuki/bootstat.h>
#include <ciuki/blackbox.h>
#include <ciuki/fbdev.h>
#include "../../src/kernel/fs/blkdev.h"

void display_attempt_host_boot(void);
bool native_layout_active(void) { return false; }
struct ciuki_boot_info g_boot;
unsigned fs_host_page_fail, fs_host_contig_fail, fs_host_contig_live;

/* registry.c's link: the production Savage declaration, every other driver
 * empty (display_driver_test.c does the same), no PCI or framebuffer. */
const struct display_driver s3savage_driver={.id="s3savage",
    .attempt_files={"accel.cfg","accel-3d-s3savage-5333-%04x.cfg"},.attempt_3d_mask=1u<<1};
#define EMPTY_DRIVER(name) const struct display_driver name={0};
EMPTY_DRIVER(mach64_driver) EMPTY_DRIVER(rage128_driver) EMPTY_DRIVER(radeon2d_driver) EMPTY_DRIVER(sis300_driver)
EMPTY_DRIVER(sis315_driver) EMPTY_DRIVER(cirrus_driver) EMPTY_DRIVER(trident_blade_driver) EMPTY_DRIVER(chipshiqv_driver)
EMPTY_DRIVER(matrox_driver) EMPTY_DRIVER(nv2d_driver) EMPTY_DRIVER(riva128_driver) EMPTY_DRIVER(neomagic_driver)
EMPTY_DRIVER(unichrome_driver) EMPTY_DRIVER(tdfx_driver) EMPTY_DRIVER(vmwaresvga_driver) EMPTY_DRIVER(s3trio64_driver)
EMPTY_DRIVER(s3virge_driver) EMPTY_DRIVER(i740_driver) EMPTY_DRIVER(i810_driver) EMPTY_DRIVER(intel2d_gen2_driver)
EMPTY_DRIVER(intel2d_gen3_driver)
const struct fb_device *fbdev_get(void) { return 0; }
bool fbdev_cpu_ready(void) { return true; }
unsigned fbdev_native_capabilities(void) { return 0; }
unsigned pci_count(void) { return 0; }
const struct pci_func *pci_get(unsigned i) { (void)i; return 0; }
const struct resource *registry_get(unsigned i) { (void)i; return 0; }
bool registry_valid(int handle, gen_t generation) { (void)handle; (void)generation; return false; }
bool display_accel_disabled(const char **reason);

/* The previous boot's black box (core/blackbox.c blackbox_replay). No
 * hangdiag here: how a start ended is unknown, the replay decides. */
static char replay_text[2048];
const char *blackbox_replay(size_t *n) { *n=strlen(replay_text); return replay_text; }

static char lines[64][256];
static unsigned line_count;
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap,fmt);
    char line[256]; vsnprintf(line,sizeof(line),fmt,ap); va_end(ap);
    assert(line_count<ARRAY_SIZE(lines));
    snprintf(lines[line_count++],sizeof(lines[0]),"%s",line);
}
static const char *logged(const char *text)
{
    for (unsigned i=0; i<line_count; i++) if (strstr(lines[i],text)) return lines[i];
    return 0;
}

/* ---- the system volume's sector 9 (bootstat_test.c's device) ---- */
#define START 2048u
static uint8_t disk[(START+200)*512];
static int rd(struct blkdev *d, uint64_t lba, uint32_t n, void *b)
{ if (blkdev_range(d,lba,n)) return -FS_EINVAL; memcpy(b,disk+lba*512,n*512); return 0; }
static int wr(struct blkdev *d, uint64_t lba, uint32_t n, const void *b)
{ if (blkdev_range(d,lba,n)) return -FS_EINVAL; memcpy(disk+lba*512,b,n*512); return 0; }
static int fl(struct blkdev *d) { (void)d; return 0; }
static struct blkdev dev={.read=rd,.write=wr,.flush=fl,.capacity=START+200,.sector_size=512,
    .write_cache_state=BLKDEV_CACHE_ENABLED};
static uint8_t *sector9(void) { return disk+(START+BOOTSTAT_SECTOR)*512; }
static struct bootstat_record sector_record(void)
{
    struct bootstat_record r; memset(&r,0,sizeof(r));
    assert(bootstat_decode(sector9(),&r));
    return r;
}
static void machine(void)
{
    memset(disk,0,sizeof(disk));
    uint8_t *d=disk+(START+BLACKBOX_DESCRIPTOR)*512;   /* a CiukiOS volume: sector 9 is adopted */
    memcpy(d,"CBB1",4); bootstat_wr32(d+4,1); bootstat_wr32(d+8,BLACKBOX_FIRST); bootstat_wr32(d+12,BLACKBOX_SECTORS);
    reset();
    replay_text[0]=0;
}
/* One start: the loader (an unfinished start sets CBI_F_BOOT_FAILED, the
 * record's disabled and skipped classes become flag bits 24-31, the
 * in-progress state), the kernel's statics zeroed, bootstat_bind. `extra`:
 * the Startup menu's choice (safe mode, Step-by-step answers). */
static void start(uint32_t extra, const char *options)
{
    reboot(); display_attempt_host_boot(); bootstat_reset();
    uint32_t flags=extra;
    struct bootstat_record r;
    if (bootstat_decode(sector9(),&r)) {
        if (r.state) flags|=CBI_F_BOOT_FAILED;
        flags|=(uint32_t)((r.disabled|r.skipped)&BOOTSTAT_CLASS_MASK)<<CBI_F_SKIP_SHIFT;
        sector9()[BOOTSTAT_OFF_STATE]=bootstat_loader_state(sector9(),false);
    }
    memset(&g_boot,0,sizeof(g_boot));
    g_boot.flags=flags;
    if (options) snprintf((char *)g_boot.options,sizeof(g_boot.options),"%s",options);
    line_count=0;
    assert(!bootstat_bind(&dev,START,200) && bootstat_bound());
}
/* The desktop's first full frame: the start completes (grants.c, then the
 * storage writer's turn). */
static void desktop(void) { bootstat_presented(); assert(!bootstat_service()); }
/* drivers/fbdev.c: the gate, the display class begun, the marker worker's
 * DM8 status and BEGIN, the driver's start, the CLEAR and the class end. A
 * hang leaves the class active and the attempt unended. */
enum outcome { GATED, RETAINED, STARTED, HUNG };
static const char *reason;
static enum outcome activation(bool hang)
{
    reason=0;
    if (display_accel_disabled(&reason)) return GATED;
    bootstat_begin(BOOTSTAT_DISPLAY);
    bool retained=true;
    assert(!display_attempt_prepare(&storage,&s3savage_driver,&savage_pci,false,&retained));
    if (retained) { bootstat_end(BOOTSTAT_DISPLAY); reason=DISPLAY_ATTEMPT_RETAINED; return RETAINED; }
    bool previous=true;
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,"accel.cfg",false,&previous,NULL) && !previous);
    if (hang) return HUNG;
    assert(!display_attempt_marker(&storage,"s3savage",0x5333,0x8c2e,NULL,true,NULL,NULL));
    bootstat_end(BOOTSTAT_DISPLAY);
    return STARTED;
}
#define RECORD "C:/System/Settings/accel-s3savage-5333-8c2e-asd.cfg"
static long record_field(const char *key)
{
    int i=file(RECORD);
    if (i<0 || !files[i].size) return -1;
    const char *at=strstr(files[i].disk,key);
    return at ? strtol(at+strlen(key),0,10) : -1;
}
/* CIUKI-ACCEL RETRY / Control Panel: the SYSTEM setting service validated
 * the administrator and the text (sysvc_jobs.c retry_request) and wrote it. */
static void administrator_retry(void) { put(DISPLAY_RETRY_PATH,savage_request); }
static void expect(enum outcome got, enum outcome want, const char *where)
{
    if (got==want) return;
    static const char *const names[]={"gated","retained","started","hung"};
    fprintf(stderr,"%s: the activation was %s (reason %s), expected %s; sector 9 skipped=0x%x fail_count[display]=%u\n",
        where,names[got],reason ? reason : "-",names[want],sector_record().skipped,sector_record().fail_count[BOOTSTAT_DISPLAY]);
    abort();
}

/* The review's sequence: two real startup hangs, then the administrator's
 * retry. DM8 disables the Savage at the second failure; the retry must
 * bring it back at the next start. */
static void two_hangs_then_retry(void)
{
    machine();
    start(0,0); expect(activation(true),HUNG,"start 1");                   /* the driver's start hangs */
    start(0,0); assert(sector_record().blamed==1u<<BOOTSTAT_DISPLAY);
    expect(activation(true),HUNG,"start 2 (failures=1, re-armed)");        /* and again */
    start(0,0);
    enum outcome third=activation(false);                                  /* DM8: failures=2, retained */
    const char *third_reason=reason;
    desktop();
    administrator_retry();                                                 /* at start 3, as on the T23 */
    start(0,0);
    expect(activation(false),STARTED,"start 4 (after the retry)");
    expect(third,RETAINED,"start 3 (failures=2)");
    assert(!strcmp(third_reason,DISPLAY_ATTEMPT_RETAINED));
    assert(!size_of(DISPLAY_RETRY_PATH) && !size_of(RECORD) && !size_of(KEY) && logged("[accel] retry re-armed driver=s3savage"));
    struct bootstat_record r=sector_record();
    assert(!(r.skipped & 1u) && !r.fail_count[BOOTSTAT_DISPLAY] && !bootstat_skip(BOOTSTAT_DISPLAY));
    desktop(); start(0,0); expect(activation(false),STARTED,"start 5");
    puts("two startup hangs: DM8 re-arms once, disables at the second (attempt_retained, no class skip), the administrator's "
         "retry starts the Savage at the next start PASS");
}
/* Half-Life's panic in another task interrupts the activation (exempt by
 * DM8), then a real hang: DM8 still allows its second attempt. */
static void exemption_not_cut_short(void)
{
    static const char hl_panic[]=
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000267 probe=panic event=DATA group=context task=hl.exe#153 if=0 state=1 "
            "crit=w32_render3d_call crit_site=c02da895 crit_owner=- holds=0 sys=257:00000000 inside=1\n"
        "[blackbox] CIUKI_TEST v=1 run=00000000 seq=000269 probe=panic event=PANIC vector=none "
            "reason=sync:_blocking_operation_outside_thread_context\n";
    machine();
    start(0,0); expect(activation(false),STARTED,"start 1"); desktop();
    expect(activation(true),HUNG,"start 1, mode change");                 /* Half-Life panics meanwhile */
    snprintf(replay_text,sizeof(replay_text),"%s",hl_panic);
    start(0,0); expect(activation(true),HUNG,"start 2 (exempt)");          /* then a real hang */
    assert(record_field("exempt=")==1 && record_field("failures=")==0 && logged("reason=unrelated_panic"));
    replay_text[0]=0;
    start(0,0); expect(activation(false),STARTED,"start 3 (failures=1, the exemption's extra attempt)");
    assert(record_field("failures=")==1 && record_field("exempt=")==1);
    puts("exemption: an unrelated panic then a real hang leave DM8's second attempt to run (no class skip at the second blamed start) PASS");
}
/* Deliberate exclusions are never overridden: the retry waits. */
static void deliberate_exclusions(void)
{
    machine();
    start(0,0); activation(true); start(0,0); activation(true);
    start(0,0); expect(activation(false),RETAINED,"disabled"); desktop();
    administrator_retry();
    start(CBI_F_SAFE_MODE,0); expect(activation(false),GATED,"safe mode");
    assert(!strcmp(reason,"safe_mode") && size_of(DISPLAY_RETRY_PATH)); desktop();
    start(0,"accel=0"); expect(activation(false),GATED,"accel=0");
    assert(!strcmp(reason,"boot_disabled") && size_of(DISPLAY_RETRY_PATH)); desktop();
    start(CBI_F_STEP|(1u<<(CBI_F_SKIP_SHIFT+BOOTSTAT_DISPLAY)),0);
    expect(activation(false),GATED,"Step-by-step N");
    assert(!strcmp(reason,"startup_choice") && size_of(DISPLAY_RETRY_PATH)); desktop();
    assert(!bootstat_configure(1u<<BOOTSTAT_DISPLAY,0));                   /* System Configuration: selective */
    start(0,0); expect(activation(false),GATED,"selective startup");
    assert(!strcmp(reason,"startup_choice") && size_of(DISPLAY_RETRY_PATH) && sector_record().disabled==1u); desktop();
    assert(!bootstat_configure(0,0));
    start(0,0); expect(activation(false),STARTED,"normal start");
    assert(!size_of(DISPLAY_RETRY_PATH) && !size_of(RECORD));
    puts("deliberate exclusions (safe mode, accel=0, Step-by-step, selective startup) keep the retry pending; the next normal start consumes it PASS");
}
/* An older kernel skipped the display class: the device record decides. */
static void legacy_class_skip(void)
{
    static const uint8_t cases[][2]={{0,0},{0,1},{1,0}};   /* {disabled, Step-by-step} */
    for (unsigned i=0; i<ARRAY_SIZE(cases); i++) {
        machine();
        start(0,0); desktop();
        struct bootstat_record r=sector_record();
        r.skipped=1u<<BOOTSTAT_DISPLAY; r.fail_count[BOOTSTAT_DISPLAY]=2; r.skipped_at[BOOTSTAT_DISPLAY]=1;
        r.disabled=cases[i][0] ? 1u<<BOOTSTAT_DISPLAY : 0;
        bootstat_encode(sector9(),&r);
        put(KEY,"accel=attempt\n");                                       /* that hang's marker */
        start(cases[i][1] ? CBI_F_STEP : 0,0);
        r=sector_record();
        assert(!(r.skipped & 1u) && !r.fail_count[BOOTSTAT_DISPLAY] && !r.skipped_at[BOOTSTAT_DISPLAY]);
        bool deliberate=cases[i][0] || cases[i][1];
        assert(logged(deliberate ? "[asd] class=display handed to its device record skipped=1 this_start=1"
                                 : "[asd] class=display handed to its device record skipped=1 this_start=0"));
        if (deliberate) {
            expect(activation(false),GATED,"handed over, deliberate this start");
            desktop(); if (cases[i][0]) assert(!bootstat_configure(0,0));
            start(0,0);
        }
        expect(activation(false),STARTED,"handed over");                  /* DM8: the leftover counts once */
        assert(record_field("failures=")==1 && logged("attempt rearmed driver=s3savage"));
    }
    puts("an older kernel's automatic display skip goes to DM8's record (the leftover counts once); selective startup and "
         "Step-by-step keep this start's bit PASS");
}
/* The class agent still skips the classes without a device record. */
static void other_classes(void)
{
    machine();
    start(0,0); bootstat_begin(BOOTSTAT_SOUND);
    start(0,0); bootstat_begin(BOOTSTAT_SOUND);
    start(0,0);
    assert(bootstat_skip(BOOTSTAT_SOUND) && logged("[asd] skip class=sound failures=2"));
    expect(activation(false),STARTED,"sound skipped");
    puts("other classes: the sound class is still skipped at its second failure, the display is not affected PASS");
}
static const struct { const char *name; void (*run)(void); } groups[]={
    {"retry",two_hangs_then_retry},{"exemption",exemption_not_cut_short},{"deliberate",deliberate_exclusions},
    {"legacy",legacy_class_skip},{"other",other_classes},
};
int main(int argc, char **argv)
{
    setvbuf(stdout,0,_IOLBF,0);
    for (unsigned i=0; i<ARRAY_SIZE(groups); i++) {
        bool run=argc<2;
        for (int a=1; a<argc; a++) if (!strcmp(argv[a],groups[i].name)) run=true;
        if (run) groups[i].run();
    }
    puts("display-asd-boot: PASS");
    return 0;
}
