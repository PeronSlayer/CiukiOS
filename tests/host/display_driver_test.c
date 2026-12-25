#include "boot_buffers_fixture.h"
/* Integrated production registry/fbdev/swdib with a recording adapter.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_DRIVER_FIXTURE_REAL
#define DISPLAY_ATTEMPT_FIXTURE_CUSTOM
#define main fbdev_regression_main
#include "fbdev_test.c"
#undef main
const struct display_driver mach64_driver = {0};
const struct display_driver rage128_driver = {0};
const struct display_driver radeon2d_driver = {0};
const struct display_driver sis300_driver = {0};
const struct display_driver sis315_driver = {0};
const struct display_driver cirrus_driver = {0};
const struct display_driver trident_blade_driver = {0};
const struct display_driver chipshiqv_driver = {0};
const struct display_driver matrox_driver = {0};
const struct display_driver nv2d_driver = {0};
const struct display_driver riva128_driver = {0};
const struct display_driver neomagic_driver = {0};
const struct display_driver unichrome_driver = {0};
const struct display_driver tdfx_driver = {0};
const struct display_driver vmwaresvga_driver = {0};
const struct display_driver s3trio64_driver = {0};
const struct display_driver s3virge_driver = {0};
const struct display_driver i740_driver = {0};
const struct display_driver i810_driver = {0};
const struct display_driver intel2d_gen2_driver = {0};
const struct display_driver intel2d_gen3_driver = {0};
#include "../../src/kernel/drivers/video/registry.c"

static uint8_t pixels[32*32*4], before[sizeof(pixels)];
/* Registry keyed attempt status (DM8): the production storage side is
 * display_attempt_test.c; here the integrated fbdev/registry outcome. */
static bool attempt_retained_fixture;
static int attempt_status_fixture;
static unsigned attempt_prepares;
static struct pci_func gpu;
static unsigned gpu_count, probes, eligible_calls, starts, begins, clears, records;
static bool refuse_probe, unsafe, quarantined, start_fail, marker_fail, clear_fail, stop_fail, sliced, corrupt;
static int refuse;
static unsigned syncs, submissions, stops, hides, yields, cursor_checks;
static bool native_cursor;
static bool settle_stop_active;
static bool power_stop_on_recovery_yield;
static int (*pause_fn)(void *);
static void *pause_ctx;
unsigned pci_count(void) { return gpu_count; }
/* fx-kmod: a second display function (a subordinate die) when gpu_sub_used. */
static struct pci_func gpu_sub;
static bool gpu_sub_used;
const struct pci_func *pci_get(unsigned i) { return i==1 && gpu_sub_used ? &gpu_sub : i<gpu_count ? &gpu : NULL; }
static bool fake_probe(const struct pci_func *p) { CHECK(!locks && p==&gpu); probes++; return !refuse_probe; }
static bool fake_eligible(const struct fb_device *d) { CHECK(!locks && d==&device); eligible_calls++; return true; }
static unsigned fake_caps(void *ctx) { (void)ctx; return quarantined ? 0 : native_cursor ? 3 : 1; }
static bool fake_ready(void *ctx) { (void)ctx; return !unsafe; }
static int fake_sync(void *ctx)
{
    (void)ctx; CHECK(locks==1); syncs++;
    if (sliced && batch_recovery_active && pause_fn) CHECK(!pause_fn(pause_ctx));
    return unsafe ? -EIO : 0;
}
static int fake_fill(void *ctx,const struct fb_rect *r,uint32_t c)
{
    (void)ctx; CHECK(locks==1); submissions++;
    if (unsafe) return -EIO;
    if (refuse) return refuse;
    if (sliced && pause_fn) CHECK(!pause_fn(pause_ctx));
    if (!corrupt) swdib_fill(&device,r,c);
    return 0;
}
static int fake_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{
    (void)ctx; CHECK(locks==1); submissions++;
    if (refuse==-EIO) { pixels[0]^=1; return refuse; }
    if (refuse) return refuse;
    if (!corrupt) swdib_copy(&device,r,x,y);
    return 0;
}
static int fake_pattern(void *ctx,const struct fb_rect *r,const uint8_t p[8],uint32_t fg,uint32_t bg)
{
    (void)ctx; CHECK(locks==1); submissions++;
    if (refuse) return refuse;
    swdib_pattern(&device,r,p,fg,bg); return 0;
}
static int fake_write(void *ctx,const struct fb_rect *r,const struct fb_rect *c,const void *rows,uint32_t stride)
{
    (void)ctx; CHECK(locks==1); submissions++;
    if (refuse) return refuse;
    swdib_write(&device,r,c,rows,stride); return 0;
}
static int fake_stop(void *ctx)
{
    (void)ctx; CHECK(locks==1);
    if(batch_recovery_active || settle_stop_active) {
        CHECK(!mode_stop && mode_stop_task==g_current && fbdev_stop_task()==(g_current!=NULL));
        CHECK(changing && fbdev_render3d_enter(device.generation)==-EBUSY && locks==1);
    }
    stops++; hides++; return stop_fail ? -EIO : 0;
}
static uint32_t fake_rows(void *ctx,uint32_t *first) { (void)ctx; *first=32; return quarantined ? 0 : 48; }
static void fake_pause(void *ctx,int (*pause)(void *),void *arg) { (void)ctx; pause_fn=pause; pause_ctx=arg; }
/* fx-animfluid round 4: the driver's write-combined alias of off-screen rows
 * [32, 48) at the screen's pitch (owner.c offscreen_cpu), when wc_alias. */
static bool wc_alias;
static uint8_t offmem[16*128];
static unsigned wc_calls;
static uint8_t *fake_offscreen_cpu(void *ctx,uint32_t *first,uint32_t *end,uint32_t *pitch)
{
    (void)ctx; CHECK(locks==1); wc_calls++;
    if (!wc_alias || quarantined) return NULL;
    *first=32; *end=48; *pitch=128; return offmem;
}
static const struct accel_ops fake_ops={
    .sync=fake_sync,.copy_rect=fake_copy,.fill_rect=fake_fill,.pattern_rect=fake_pattern,
    .stop=fake_stop,.capabilities=fake_caps,.cpu_ready=fake_ready,.write_rect=fake_write,
    .offscreen=fake_rows,.set_pause=fake_pause,.offscreen_cpu=fake_offscreen_cpu
};
static const struct accel_ops *fake_guard(void) { return unsafe ? &fake_ops : NULL; }
static int pixel_probe(void *ctx)
{
    (void)ctx; CHECK(locks==1 && drawing==PRESENT_BUSY);
    CHECK(!fbdev_console_begin()); CHECK(fbdev_change_begin()==-EBUSY);
    return start_fail ? -EIO : 0;
}
static const struct accel_ops *fake_start(const struct fb_device *d,struct vfs *vfs)
{
    CHECK(!locks && d==&device && !vfs); starts++;
    CHECK(fbdev_accel_probe(d,pixel_probe,NULL)==(start_fail ? -EIO : 0));
    return start_fail ? NULL : &fake_ops;
}
static int fake_begin(struct vfs *vfs) { (void)vfs; CHECK(!locks); begins++; return marker_fail ? -EIO : 0; }
static int fake_clear(struct vfs *vfs) { (void)vfs; CHECK(!locks); clears++; return clear_fail ? -EIO : 0; }
static int fake_failed(struct vfs *vfs) { (void)vfs; CHECK(!locks); return 0; }
static void fake_quarantine(const char *why) { CHECK(locks==1 && why); quarantined=true; hides++; }
static void fake_record(void) { CHECK(!locks); records++; }
static bool fake_summary(bool *ready,bool *used,const char **reason)
{ *ready=starts && !quarantined; *used=false; *reason=quarantined ? "fault" : starts ? "none" : "pending"; return true; }
static void fake_snapshot(struct ciuki_accel_info *out) { CHECK(locks==1); out->driver=1; out->quarantined=quarantined; }
static int fake_cursor_test(const struct accel_ops *ops,uint64_t deadline,bool (*cancel)(void *),void *ctx)
{
    CHECK(ops==&fake_ops && locks==1 && drawing==PRESENT_BUSY && accel_inflight && deadline>g_ticks);
    CHECK(!cancel || !cancel(ctx)); cursor_checks++; return 0;
}
static bool fake_mode_adapter(const struct pci_func *p) { return p==&gpu; }
static const struct display_mode_provider fake_modes={0};
static const struct display_match fake_matches[]={{0x1234,0x5678,3,255}};
const struct display_driver s3savage_driver={
    .id="fake",.name="Recording adapter",.matches=fake_matches,.match_count=1,.framebuffer_bar=1,
    .probe=fake_probe,.eligible=fake_eligible,.start=fake_start,.fallback=fake_guard,
    .attempt_begin=fake_begin,.attempt_end=fake_clear,.attempt_failed=fake_failed,
    .quarantine=fake_quarantine,.record=fake_record,.summary=fake_summary,.snapshot=fake_snapshot,
    .modes=&fake_modes,.mode_adapter=fake_mode_adapter,.cursor_test=fake_cursor_test
};
int display_attempt_prepare(struct vfs *vfs,const struct display_driver *d,const struct pci_func *p,bool recovered_2d,bool *retained)
{ (void)recovered_2d;
    CHECK(!locks && !vfs && (d==&s3savage_driver || d==display_driver_bound() || display_driver_is_stub(d)) && p==&gpu && retained);
    attempt_prepares++; *retained=attempt_retained_fixture; return attempt_status_fixture;
}
/* The fake loader below is part of this file's own build and of includers that
 * ask for it (display_commands_test.c); kmod_display_test.c brings its own. */
#if !defined(DISPLAY_DRIVER_NO_MAIN) && !defined(DISPLAY_DRIVER_FAKE_LOADER)
#define DISPLAY_DRIVER_FAKE_LOADER 1
#endif
#ifdef DISPLAY_DRIVER_FAKE_LOADER
/* fx-kmod K2 (docs/design/kernel-modules.md KM8, KM9): every family is a manifest
 * stub, so the recording adapter is reached as fbdev's marker worker reaches a
 * module: one manifest provider "fake" with the adapter's own declaration, a
 * fake loader whose kmod_bind returns the adapter, and the built-in keyed DM8
 * marker the worker BEGINs before the load. kmod_display_test.c, which includes
 * this file with DISPLAY_DRIVER_NO_MAIN, brings its own loader fakes. Each
 * scenario starts with no module bound (display_driver_unbind in setup), so
 * every activation below runs the stub's load. */
#include <ciuki/kmod.h>
static struct {
    struct kmod_manifest_header header;
    struct kmod_manifest_module module;
    struct kmod_manifest_provider provider;
    struct kmod_manifest_device device;
} fake_mf;
static struct kmod_manifest fake_view;
static unsigned module_binds, module_commits, keyed_begins, keyed_clears;
const struct kmod_manifest *kmod_manifest(void)
{
    if (!fake_view.header) {
        fake_mf.header=(struct kmod_manifest_header){.magic=KMOD_MANIFEST_MAGIC,.version=KMOD_MANIFEST_VERSION,
            .module_count=1,.provider_count=1,.device_count=1};
        memcpy(fake_mf.module.name,"FAKE.CKM",8); fake_mf.module.class_id=CKM_DISPLAY;
        fake_mf.module.provider_count=1; fake_mf.module.device_count=1;
        snprintf(fake_mf.provider.id,sizeof(fake_mf.provider.id),"%s",s3savage_driver.id);
        snprintf(fake_mf.provider.name,sizeof(fake_mf.provider.name),"%s",s3savage_driver.name);
        fake_mf.provider.class_id=CKM_DISPLAY; fake_mf.provider.framebuffer_bar=s3savage_driver.framebuffer_bar;
        fake_mf.device=(struct kmod_manifest_device){.kind=CKM_META_PCI,.vendor=fake_matches[0].vendor,
            .device=fake_matches[0].device,.subvendor=CKM_ANY16,.subdevice=CKM_ANY16,
            .class_code=fake_matches[0].class_code,.class_mask=fake_matches[0].class_mask};
        fake_view=(struct kmod_manifest){.header=&fake_mf.header,.modules=&fake_mf.module,
            .providers=&fake_mf.provider,.devices=&fake_mf.device};
    }
    return &fake_view;
}
int kmod_bind(uint32_t provider,const struct kmod_device *dev,uint32_t context,struct kmod_binding *out,
    const void **ops,struct kmod_error *err)
{
    (void)err;
    CHECK(!provider && dev && dev->kind==KMOD_DEVICE_PCI && dev->vendor==gpu.vendor && dev->device==gpu.device);
    CHECK(context==KMOD_CONTEXT_DISPLAY && !locks);   /* no presenter held while module code may run */
    module_binds++; *out=(struct kmod_binding){2,11}; *ops=&s3savage_driver;
    return 0;
}
void kmod_binding_commit(struct kmod_binding b) { CHECK(b.index==2 && b.generation==11); module_commits++; }
void kmod_binding_reject(struct kmod_binding b,const char *reason) { CHECK(b.index==2 && b.generation==11 && reason); }
bool kmod_enter(struct kmod_binding b) { return b.index==2 && b.generation==11; }
void kmod_leave(struct kmod_binding b) { CHECK(b.index==2 && b.generation==11); }
const char *kmod_reason_name(enum kmod_reason r) { return r ? "fixture_refused" : "none"; }
bool kmod_worker_queue(void (*fn)(void *),void *arg) { (void)fn; (void)arg; return true; }
int display_attempt_marker(struct vfs *vfs,const char *id,uint16_t vendor,uint16_t device,const char *legacy,
    bool clear,bool *previous,const char *diagnostic)
{
    CHECK(!vfs && !legacy && !diagnostic && !strcmp(id,"fake") && vendor==gpu.vendor && device==gpu.device && !locks);
    if (clear) { keyed_clears++; return 0; }
    CHECK(previous); *previous=false; keyed_begins++;
    return 0;
}
#define LOADER_RESET() display_driver_unbind()
#else
#define LOADER_RESET() ((void)0)
#endif
void grants_display_yield(void)
{
    CHECK(!locks && drawing==PRESENT_BUSY && accel_inflight); yields++;
    if (power_stop_on_recovery_yield) {
        power_stop_on_recovery_yield=false;
        CHECK(batch_recovery_active && changing && mode_stop_task==g_current);
        CHECK(fbdev_power_stop(0)==-EBUSY && changing && power_stopped);
    }
    CHECK(!fbdev_console_begin());
    if (sliced) CHECK(fbdev_change_begin()==-EBUSY);
    if (batch_owner) {
        if (batch_recovery_active && batch_owner->reply.state==CIUKI_FENCE_RECOVERING)
            CHECK(!fbdev_batch_recover(batch_owner)); /* concurrent WAIT cannot re-enter proof */
        static struct display_batch contender;
        memset(&contender,0,sizeof(contender)); contender.header.generation=device.generation;
        CHECK(fbdev_batch_execute(&contender)==-EBUSY && !contender.reply.admitted);
        struct fb_rect rect={0,0,1,1};
        CHECK(fbdev_fill(&rect,0x123456)==-EBUSY);
        CHECK(batch_owner && drawing==PRESENT_BUSY && accel_inflight);
    }
    struct ciuki_accel_request q={.size=sizeof(q),.generation=42,.operation=CIUKI_ACCEL_CURSOR_SHOW};
    CHECK(fbdev_accel_request(&q)==-EBUSY);
    fbdev_cursor_hide();
}
void console_framebuffer_revoke(void) { }
void console_framebuffer_changed(const struct fb_device *fb) { (void)fb; }
static struct system_perf graphics_policy;
const struct system_perf *system_performance(void) { return &graphics_policy; }
static void setup(void)
{
    LOADER_RESET();
    graphics_policy=system_perf_default();
    memset(&g_boot,0,sizeof(g_boot)); g_boot.display.vram_bytes=8*1024*1024;
    device=(struct fb_device){.width=32,.height=32,.pitch=128,.size=sizeof(pixels),.phys=0xe0000000,
        .mapped=pixels,.bpp=32,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,
        .rsvd_size=8,.rsvd_pos=24,.present=true,.handle=0,.generation=42};
    reservation=(struct resource){.type=RES_MMIO,.start=device.phys,.end=device.phys+device.size,
        .owner="fbdev",.state=RS_ACTIVE,.generation=42};
    gpu=(struct pci_func){.vendor=0x1234,.device=0x5678,.class_code=3,.command=3,.bar={0,device.phys}};
    gpu_count=1; probes=eligible_calls=starts=begins=clears=records=0;
    attempt_retained_fixture=false; attempt_status_fixture=0; attempt_prepares=0;
    unsafe=quarantined=start_fail=marker_fail=clear_fail=stop_fail=sliced=corrupt=refuse_probe=false;
    syncs=submissions=stops=hides=yields=cursor_checks=0; native_cursor=false; refuse=0; pause_fn=NULL; pause_ctx=NULL;
    acceleration=NULL; adapter=NULL; bound=NULL; owner=NULL;
    initialized=true; changing=power_stopped=render3d_shutdown=accel_queued=accel_initializing=accel_inflight=accel_blocked=false;
    power_stop_on_recovery_yield=false; presenter_holder=NULL;
    drawing=console_rows=0; locks=0; accel_marker_task=NULL; accel_marker_request=ACCEL_MARKER_IDLE;
    memset(native_count,0,sizeof(native_count)); memset(software_count,0,sizeof(software_count));
    memset(command_native_count,0,sizeof(command_native_count)); memset(command_software_count,0,sizeof(command_software_count));
    for (unsigned i=0;i<sizeof(pixels);i++) pixels[i]=(uint8_t)(i*71+13);
    memcpy(before,pixels,sizeof(pixels));
}
static void activate(void)
{
    fbdev_accel_schedule(NULL);
    CHECK(accel_marker_request==ACCEL_MARKER_BEGIN);
    accel_marker_run();
    if (accel_marker_request==ACCEL_MARKER_INIT) accel_marker_run();
    if (accel_marker_request==ACCEL_MARKER_CLEAR) {
        CHECK(accel_initializing && fbdev_change_begin()==-ETIMEDOUT && !render3d_mode_waiting);
        struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_FILL,.generation=42,
            .rect={.width=4,.height=4}};
        CHECK(fbdev_accel_request(&q)==-EBUSY);
        q.operation=CIUKI_ACCEL_QUERY; CHECK(!fbdev_accel_request(&q));
    }
    if (accel_marker_request!=ACCEL_MARKER_IDLE) accel_marker_run();
    CHECK(!locks && !accel_queued);
}
/* The registry nominates the manifest stub from declarative data alone (no
 * adapter code runs); the loader's commit then makes the adapter the bound
 * provider, as fbdev's marker worker does after kmod_bind. */
static const struct display_driver *bind_adapter(void)
{
    const struct display_driver *d=display_driver_bind(&device);
    if (d && display_driver_is_stub(d)) {
        CHECK(!strcmp(d->id,"fake") && !d->probe && !d->start && !probes && d->match_count==1);
        CHECK(!display_driver_commit(d,&s3savage_driver,(struct display_binding_ref){2,11}));
        d=display_driver_bind(&device);
    }
    return d;
}
static void selection(void)
{
    setup(); const struct pci_func *found=NULL;
    CHECK(bind_adapter()==&s3savage_driver && owner==&gpu && probes==1);
    struct display_driver first=s3savage_driver, second=s3savage_driver;
    first.probe=NULL; second.id="second";
    const struct display_driver *table[]={&first,&second};
    CHECK(display_driver_select(&device,table,2,&found)==&first && found==&gpu);
    first.probe=fake_probe; refuse_probe=true;
    CHECK(display_driver_select(&device,table,2,&found)==NULL && !found);
    second.probe=NULL;
    CHECK(display_driver_select(&device,table,2,&found)==&second && found==&gpu);
    refuse_probe=false;
    reservation.end--; CHECK(!display_driver_bind(&device)); reservation.end++;
    reservation.generation++; CHECK(!display_driver_bind(&device)); reservation.generation--;
    reservation.state=RS_QUARANTINED; CHECK(!display_driver_bind(&device)); reservation.state=RS_ACTIVE;
    gpu_count=2; CHECK(!display_driver_bind(&device));
    const struct display_mode_provider *provider=NULL;
    CHECK(display_driver_mode_bind(&device,&provider)==-EIO && !provider);
    gpu_count=1; gpu.bar[1]|=4; CHECK(!display_driver_bind(&device));
    gpu.bar[1]=device.phys; g_boot.display.vram_bytes=device.size-1; CHECK(!display_driver_bind(&device));
    g_boot.display.vram_bytes=8*1024*1024;
    g_boot.e820_count=1; g_boot.e820[0]=(struct ciuki_e820){.base=device.phys,.length=device.size,.type=CBI_E820_RAM};
    CHECK(!display_driver_bind(&device));
    setup(); strcpy(g_boot.options,"fooaccel=0 accel=00"); CHECK(!display_accel_disabled(NULL));
    strcpy(g_boot.options,"quiet accel=0\r\n");
    fbdev_accel_schedule(NULL); CHECK(!eligible_calls && !begins && !starts);
    /* fx-kmod K2 (KM8): with accel=0 the load-only attempt runs in the marker worker (a module
     * load reads files, never in fbdev_accel_schedule's caller); the module is bound for its
     * modes and never activated. */
    accel_marker_run();
#ifdef DISPLAY_DRIVER_FAKE_LOADER
    CHECK(module_binds==1 && !eligible_calls && !begins && !starts && !accel_queued);
#endif
    CHECK(display_driver_modes(&device)==&fake_modes); /* independent of accel=0 */
    g_boot.flags=CBI_F_SAFE_MODE; fbdev_accel_schedule(NULL); CHECK(!begins && !starts);
    (void)found;
}
static void lifecycle(void)
{
    setup(); marker_fail=true; activate(); CHECK(!starts && begins==1 && accel_blocked);
    fbdev_accel_schedule(NULL); CHECK(begins==1);
    setup(); start_fail=unsafe=true; activate();
    CHECK(acceleration==&fake_ops && !fbdev_console_begin() && accel_blocked);
    struct fb_rect r={0,0,4,4}; CHECK(fbdev_fill(&r,0x123456)==-EIO && !memcmp(before,pixels,sizeof(pixels)));
    setup(); clear_fail=stop_fail=unsafe=true; activate();
    CHECK(!stops && !quarantined && acceleration==&fake_ops && !accel_blocked);
    CHECK(fbdev_change_begin()==-EIO && !changing);
    setup(); activate(); CHECK(starts==1 && begins==1 && clears==1 && acceleration==&fake_ops);
    sliced=true;
    struct ciuki_accel_request q={.size=sizeof(q),.generation=42,.operation=CIUKI_ACCEL_FILL,.colour=0x123456,.rect={.dst_x=0,.dst_y=0,.width=8,.height=8}};
    CHECK(!fbdev_accel_request(&q) && yields==1 && !accel_inflight && !drawing);
    q.operation=CIUKI_ACCEL_OFFSCREEN; CHECK(fbdev_accel_request(&q)==(48<<16 | 32));
    quarantined=true; CHECK(!fbdev_accel_request(&q) && accel_blocked);
    q.operation=CIUKI_ACCEL_COPY; q.rect=(struct ciuki_rect){0,32,0,0,4,4}; CHECK(fbdev_accel_request(&q)<0);
}
static void shutdown_settle_tests(void)
{
    struct task stop_task={0}; struct task *saved_task=g_current;
    g_current=&stop_task;
    for (unsigned fail=0;fail<2;fail++) for (unsigned pending=0;pending<2;pending++) {
        setup(); activate();
        /* The storage hook is absent in this fixture; only a volume token is needed. */
        accel_vfs=(struct vfs *)&reservation; runtime_marker.owned=true;
        runtime_marker.failed=runtime_marker.stopped=runtime_restart=false;
        stop_fail=fail; changing=pending; settle_stop_active=true;
        unsigned previous=stops;
        fbdev_attempts_settle(true,100);
        settle_stop_active=false;
        CHECK(stops==previous+1 && changing==(pending!=0) && !locks);
        CHECK(!mode_stop_task && !fbdev_stop_task() && !fbdev_change_stopping());
        CHECK(runtime_marker.failed==(fail!=0) && runtime_marker.stopped==!fail);
        CHECK(runtime_restart==!fail && acceleration==(fail ? &fake_ops : NULL));
        CHECK(runtime_marker.owned==(fail!=0));
        accel_vfs=NULL; runtime_restart=false; changing=false;
        runtime_marker.owned=runtime_marker.failed=runtime_marker.stopped=false;
    }
    g_current=saved_task;
    puts("shutdown settle: render3d refuses before taking the held presenter; stop authority/state restored on success and refusal PASS");
}
static void registry_status(void)
{
    /* A retained attempt is the registry's status: the driver's own marker
     * hook and activation never run, and the engine record says why. */
    struct ciuki_display_engine_info info;
    setup(); attempt_retained_fixture=true; activate();
    CHECK(attempt_prepares==1 && !begins && !starts && accel_blocked && !acceleration);
    CHECK(!fbdev_engine_info(42,&info) && !info.ready && info.kind==CIUKI_ENGINE_SOFTWARE);
    CHECK(!strcmp(info.reason,DISPLAY_ATTEMPT_RETAINED) && !strcmp(info.driver_id,"fake"));
    fbdev_accel_schedule(NULL); CHECK(attempt_prepares==1 && !begins); /* this boot stays software */
    setup(); attempt_status_fixture=-EIO; activate();
    CHECK(attempt_prepares==1 && !begins && !starts && accel_blocked);
    CHECK(!fbdev_engine_info(42,&info) && !strcmp(info.reason,"marker_unavailable"));
    setup(); activate(); /* clean status: the driver's own marker still runs */
    CHECK(attempt_prepares==1 && begins==1 && starts==1 && clears==1 && acceleration==&fake_ops);
    CHECK(!fbdev_engine_info(42,&info) && strcmp(info.reason,DISPLAY_ATTEMPT_RETAINED));
}
static void punting(void)
{
    setup(); activate(); refuse=-EOPNOTSUPP;
    struct ciuki_accel_request q={.size=sizeof(q),.generation=42,.operation=CIUKI_ACCEL_FILL,.colour=0x123456,.rect={.dst_x=0,.dst_y=0,.width=8,.height=8}};
    CHECK(!fbdev_accel_request(&q) && native_count[0]==0 && software_count[0]==1 && syncs);
    q.operation=CIUKI_ACCEL_COPY; q.rect=(struct ciuki_rect){0,0,2,2,8,8};
    CHECK(!fbdev_accel_request(&q) && software_count[1]==1);
    refuse=-EIO; memcpy(before,pixels,sizeof(pixels));
    CHECK(fbdev_accel_request(&q)==-EAGAIN && software_count[1]==1 && pixels[0]!=(uint8_t)before[0]);
    refuse=-EOPNOTSUPP; q.operation=CIUKI_ACCEL_PATTERN;
    memset(q.pattern,0xaa,8); CHECK(!fbdev_accel_request(&q) && software_count[2]==1);
    uint32_t rows[4*4]={0}; struct fb_rect r={0,0,4,4};
    CHECK(fbdev_accel_write(42,&r,&r,rows,16)==1 && software_count[3]==1);
    q.operation=CIUKI_ACCEL_CURSOR_SET; CHECK(fbdev_accel_request(&q)==-EOPNOTSUPP);
    struct ciuki_display_engine_info info;
    CHECK(!fbdev_engine_info(42,&info) && !strcmp(info.driver_id,"fake") && info.capabilities==1 && info.software_operations==15);
    CHECK(!info.native_used && info.software[0]==1 && info.cpu_ready);
    CHECK(fbdev_engine_info(41,&info)==-EAGAIN);
    struct ciuki_accel_info legacy; CHECK(!fbdev_accel_info(42,&legacy) && sizeof(legacy)==40 && legacy.driver==1);
}
static bool cancel_check(void *ctx) { (void)ctx; return true; }
static void native_comparison(void)
{
    setup(); activate(); uint32_t tested=0;
    CHECK(fbdev_accel_validate(g_ticks,NULL,NULL,&tested)==-ETIMEDOUT && !submissions && !syncs);
    CHECK(fbdev_accel_validate(g_ticks+100,cancel_check,NULL,&tested)==-EINTR && !submissions && !syncs);
    CHECK(!fbdev_accel_validate(g_ticks+100,NULL,NULL,&tested) && tested==15 && !memcmp(before,pixels,sizeof(pixels)));
    CHECK(!native_count[0] && !native_count[1] && submissions>=6);
    /* fx-idle43: setup/diagnostic commands leave the engine unused. The
     * desktop's actual FILL and COPY requests establish presenter evidence. */
    struct ciuki_display_engine_info info;
    CHECK(!fbdev_engine_info(42,&info) && info.ready && !info.native_used);
    struct ciuki_accel_request q={.size=sizeof(q),.generation=42,.operation=CIUKI_ACCEL_FILL,
        .colour=0x123456,.rect={.dst_x=0,.dst_y=0,.width=8,.height=8}};
    CHECK(!fbdev_accel_request(&q));
    q.operation=CIUKI_ACCEL_COPY; q.rect=(struct ciuki_rect){0,0,8,8,8,8};
    CHECK(!fbdev_accel_request(&q));
    CHECK(!fbdev_engine_info(42,&info) && info.native_used &&
          info.native[CIUKI_ENGINE_FILL]==1 && info.native[CIUKI_ENGINE_COPY]==1);
    puts("fx-idle43 2D presenter: diagnostics unused, completed desktop FILL/COPY counted native PASS");
    setup(); g_boot.flags=CBI_F_HW_CHECK; native_cursor=true;
    CHECK(!fbdev_accel_diagnostic(NULL,g_ticks+100,NULL,NULL,&tested) && tested==31 && cursor_checks==1 && stops==1 && !acceleration);
    CHECK(!native_count[0] && !native_count[1]);
    setup(); activate();
    corrupt=true; CHECK(!fbdev_accel_validate(g_ticks+100,NULL,NULL,&tested) && !quarantined && tested);
    setup(); activate(); refuse=-EOPNOTSUPP;
    CHECK(fbdev_accel_validate(g_ticks+100,NULL,NULL,&tested)==-EOPNOTSUPP && !tested && !software_count[0]);
}
/* fx-animfluid round 4: CIUKI_ACCEL_WRITE into off-screen rows through the
 * driver's write-combined alias (EXA's CPU upload after exaWaitSync): no
 * engine submission, the engine settled first, the WC buffers drained, the
 * QUERY bit; without the alias (or rows outside it) the engine path. */
static void offscreen_cpu_writes(void)
{
    setup(); activate(); wc_alias=false; memset(offmem,0,sizeof(offmem));
    struct ciuki_accel_request q={.size=sizeof(q),.generation=42,.operation=CIUKI_ACCEL_QUERY};
    int caps=fbdev_accel_request(&q);
    CHECK(caps>0 && (caps&1) && !(caps&(int)CIUKI_ACCEL_CAP_OFFSCREEN_WC));
    wc_alias=true; wc_calls=0;
    caps=fbdev_accel_request(&q);
    CHECK(caps>0 && (caps&(int)CIUKI_ACCEL_CAP_OFFSCREEN_WC) && !locks && wc_calls==1);
    uint32_t rows[4*3];
    for (unsigned i=0;i<12;i++) rows[i]=0x00102030u+i;
    struct fb_rect dst={5,34,4,3}, clip={6,34,3,2};
    unsigned before_sub=submissions, before_drains=drains, before_syncs=syncs;
    CHECK(!fbdev_accel_write_epoch(42,&dst,&clip,rows,16,video_cache_epoch));
    CHECK(submissions==before_sub && drains>before_drains && syncs==before_syncs && !locks && !accel_inflight);
    for (unsigned y=0;y<3;y++) for (unsigned x=0;x<4;x++) {
        uint32_t got; memcpy(&got,offmem+(2+y)*128+(5+x)*4,4);
        bool inside=x>=1 && y<2;
        CHECK(got==(inside ? 0x00102030u+y*4+x : 0u));
    }
    for (unsigned i=0;i<sizeof(offmem);i++) if (i<2*128 || i>=4*128) CHECK(!offmem[i]);
    /* A marked copy outstanding: the engine is settled before the CPU writes. */
    mark_seq=mark_done+1;
    struct fb_rect one={0,40,1,1};
    CHECK(!fbdev_accel_write_epoch(42,&one,&one,rows,4,video_cache_epoch) && syncs==before_syncs+1 && mark_done==mark_seq);
    /* A stale cache epoch is refused before any write. */
    memset(offmem,0,sizeof(offmem));
    CHECK(fbdev_accel_write_epoch(42,&one,&one,rows,4,video_cache_epoch+1)==-EAGAIN && !offmem[8*128]);
    /* The engine not idle: the alias is not touched; the engine path answers. */
    unsafe=true; before_sub=submissions;
    CHECK(fbdev_accel_write_epoch(42,&one,&one,rows,4,video_cache_epoch)!=0 || submissions>before_sub);
    CHECK(!offmem[8*128]);
    unsafe=false;
    /* Rows outside the off-screen lease: refused as before. */
    struct fb_rect past={0,47,1,2};
    CHECK(fbdev_accel_write_epoch(42,&past,&past,rows,4,video_cache_epoch)==-EINVAL);
    /* Without the alias: the engine's write. */
    wc_alias=false; before_sub=submissions;
    CHECK(!fbdev_accel_write_epoch(42,&one,&one,rows,4,video_cache_epoch) && submissions==before_sub+1 && !offmem[8*128]);
    puts("fx-animfluid off-screen WRITE: write-combined CPU copy after the engine settles, drained, QUERY bit; engine path otherwise PASS");
}
static void graphics_restrictions(void)
{
    setup();graphics_policy.graphics=2;native_cursor=true;activate();
    CHECK((fbdev_native_capabilities()&1u) && !(fbdev_native_capabilities()&2u));
    struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_CURSOR_SHOW,.generation=42,.colour=1};
    CHECK(fbdev_accel_request(&q)==-EOPNOTSUPP);
    CHECK(!(policy_commands((1u<<CIUKI_CMD_CURSOR_ARGB_SET)|(1u<<CIUKI_CMD_CURSOR_MOVE)|(1u<<CIUKI_CMD_CURSOR_SHOW))));
    setup();graphics_policy.graphics=3;fbdev_accel_schedule(NULL);CHECK(!starts && !begins && !eligible_calls);
    setup();graphics_policy.graphics=0;fbdev_accel_schedule(NULL);CHECK(!starts && !begins && !eligible_calls);
    setup();native_cursor=true;activate();CHECK(fbdev_native_capabilities()&2u);
    puts("PASS four graphics positions: Most masks hardware cursor, Basic/None prevent MMIO driver admission, Full restores capabilities");
}
#ifdef DISPLAY_DRIVER_NO_MAIN
#define main display_driver_regression_main
#endif
int main(void)
{
    selection(); lifecycle(); registry_status(); punting(); native_comparison(); graphics_restrictions();
    offscreen_cpu_writes();
    shutdown_settle_tests();
#ifdef DISPLAY_DRIVER_FAKE_LOADER
    /* every activation above loaded the stub through the worker: one keyed BEGIN per load, commit per bind */
    CHECK(module_binds>0 && module_binds==module_commits && keyed_begins==module_binds && keyed_clears<=keyed_begins);
#endif
    printf("display driver integration: %u failures (registry, policy, marker, retained-attempt status, unsafe guard, sliced waits, mode race, offscreen revocation, punts, native-only comparison)\n",failures);
    return failures ? 1 : 0;
}
