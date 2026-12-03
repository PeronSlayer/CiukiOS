#include "boot_buffers_fixture.h"
/* Production fbdev marker worker, DM8 persistence and resource registry.
 * Only device idle/cursor/pixel boundaries are modelled. No guest execution.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_CPU_H
#include <stdint.h>
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static uint32_t read_eflags(void) { return 0x200; }
static uint16_t cpu_inw(uint16_t p) { (void)p; return 0; }
static void cpu_outw(uint16_t p, uint16_t v) { (void)p; (void)v; }   /* registry.c pci_write16 (BAR sizing) */
static void outb(uint16_t p,uint8_t v) { (void)p; (void)v; }
static void outl(uint16_t p,uint32_t v) { (void)p; (void)v; }
static uint32_t inl(uint16_t p) { (void)p; return 0; }

#define DISPLAY_DRIVER_FIXTURE_REAL
#define DISPLAY_ATTEMPT_FIXTURE_CUSTOM
#define main old_fbdev_main
#define DISPLAY_REGISTRY_FIXTURE_REAL
#define DISPLAY_MAPPING_FIXTURE_CUSTOM
#if defined(HEALTHY_FAMILY) && HEALTHY_FAMILY == 3
/* fx-u13integ2: keep the owner's aborting qualification seam; fbdev's
 * generic scheduler stub must not define the same strong symbol. */
#define FBDEV_FIXTURE_EXTERNAL_PREEMPT
#endif
#include "fbdev_test.c"
#undef FBDEV_FIXTURE_EXTERNAL_PREEMPT
#undef main

#define main old_attempt_main
#define klog old_attempt_log
#include "display_attempt_test.c"
#undef klog
#undef main
#include "../../src/kernel/core/registry.c"
#include "../../src/kernel/drivers/video/render3d_scanout.h"
#include "../../src/kernel/drivers/video/accel_recovery.h"

#define display_driver_bind unused_software_bind
#define display_driver_owner unused_software_owner
#define display_attempt_prepare unused_software_prepare
#define display_driver_software unused_software_reason
#include "display_driver_software_fixture.h"
#undef display_driver_bind
#undef display_driver_owner
#undef display_attempt_prepare
#undef display_driver_software

static struct display_driver worker_driver;
static struct pci_func worker_gpu;
static bool worker_quarantined, worker_idle, worker_cursor;
static unsigned worker_native_caps=3,worker_cursor_sets,worker_cursor_moves;
#ifdef HEALTHY_FAMILY
static unsigned worker_fills;
#endif
static unsigned worker_recoveries, worker_begins, worker_starts, worker_clears;
static const char *worker_reason;
static uint8_t worker_pixels[800*600*4];
static gen_t worker_generation;
bool kwork_queue(kwork_fn fn,void *arg) { (void)fn; (void)arg; abort(); }
void kwork_latch_raise(struct kwork_latch *latch) { (void)latch; abort(); }   /* fx-irqchain: registry.c's chain latches, unused here */
gen_t gen_alloc(void) { return ++worker_generation; }
bool gen_matches(gen_t a,gen_t b) { return a && a==b; }
void display_driver_software(const char *reason) { worker_reason=reason; }
void *vmm_reserve_mmio(uint32_t bytes) { assert(bytes<=PAGE_ALIGN_UP(sizeof(worker_pixels)+PAGE_SIZE)); return worker_pixels; }
/* fbdev.c's lease capture window (lsc_map, since gamecursor2) references it; the marker worker never leases. */
void *vmm_replace_mmio(void *window,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ (void)window; (void)capacity; (void)phys; (void)bytes; abort(); }
void *vmm_replace_framebuffer(void *p,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ assert(p==worker_pixels && phys==device.phys && bytes<=capacity); return p; }
void console_framebuffer_revoke(void) { }
void console_framebuffer_changed(const struct fb_device *fb) { assert(fb==&device); }
/* fx-nvvieux round 9: fbdev.c's display_ops_stop (the kmod hand-back) reads
 * the registry's bound provider; as video/registry.c, it is the driver the
 * last display_driver_bind returned. */
static const struct display_driver *worker_bound;
const struct display_driver *display_driver_bind(const struct fb_device *fb)
{ assert(fb==&device); return worker_bound=&worker_driver; }
const struct display_driver *display_driver_bound(void) { return worker_bound; }
const struct pci_func *display_driver_owner(void) { return &worker_gpu; }
bool display_driver_summary(bool *ready,bool *used,const char **why)
{ *ready=!worker_quarantined; *used=false; *why="render3d_fault"; return true; }
static unsigned worker_caps(void *ctx) { (void)ctx; return worker_quarantined ? 0 : worker_native_caps; }
static bool worker_ready(void *ctx) { (void)ctx; return worker_idle; }
static int worker_sync(void *ctx) { (void)ctx; return worker_idle ? 0 : -EIO; }
/* fx-q3exit round 2: the next stops refused transiently (EBUSY: the display
 * worker still closing a game's DRM client, the reap-first order). */
static unsigned worker_stop_refusals;
static int worker_stop(void *ctx)
{
    (void)ctx; worker_cursor=false;
    if (worker_stop_refusals) { worker_stop_refusals--; return -EBUSY; }
#ifdef HEALTHY_FAMILY
    extern int accellost_healthy_stop(bool);
    return worker_idle ? accellost_healthy_stop(true) : -EIO;
#else
    return worker_idle ? 0 : -EIO;
#endif
}
static int worker_fill(void *ctx,const struct fb_rect *r,uint32_t rgb)
{
    (void)ctx;
#ifdef HEALTHY_FAMILY
    worker_fills++;
#endif
    swdib_fill(&device,r,rgb); return 0;
}
static int worker_copy(void *ctx,const struct fb_rect *r,int32_t x,int32_t y)
{ (void)ctx; swdib_copy(&device,r,x,y); return 0; }
static int worker_cursor_set(void *ctx,const struct accel_cursor *cursor)
{ (void)ctx; assert(locks==1 && !worker_cursor && cursor->mask[0]==0x80000000u); worker_cursor_sets++; return 0; }
static int worker_cursor_move(void *ctx,int32_t x,int32_t y)
{ (void)ctx; assert(locks==1 && x==23 && y==45); worker_cursor_moves++; return 0; }
static int worker_cursor_show(void *ctx,bool show)
{ (void)ctx; assert(locks==1); if (show) assert(worker_cursor_sets && worker_cursor_moves); worker_cursor=show; return 0; }
static const struct accel_ops worker_ops={.capabilities=worker_caps,.cpu_ready=worker_ready,
    .stop=worker_stop,.sync=worker_sync,.fill_rect=worker_fill,.copy_rect=worker_copy,
    .cursor_set=worker_cursor_set,.cursor_move=worker_cursor_move,.cursor_show=worker_cursor_show};
static bool worker_begin_race; /* fx-accelrace: a client sets a mode during BEGIN */
static int worker_begin(struct vfs *v)
{
    bool previous=false; worker_begins++;
    if (worker_begin_race) {
        /* T23 86da3c02: Quake III's second ChangeDisplaySettings removed the
         * framebuffer while the marker worker ran; the driver declined with
         * framebuffer_absent. The transaction is still open on return. */
        worker_begin_race=false;
        struct fb_device next=device;
        assert(!fbdev_change_begin() && !fbdev_change_commit(&next) && changing);
        return -EIO;
    }
    int e=display_attempt_marker(v,worker_driver.id,worker_gpu.vendor,worker_gpu.device,0,false,&previous,0);
    return e ? e : previous ? -EIO : 0;
}
static int worker_clear(struct vfs *v)
{
    worker_clears++;
    return display_attempt_marker(v,worker_driver.id,worker_gpu.vendor,worker_gpu.device,0,true,0,0);
}
static int worker_probe(void *arg) { (void)arg; assert(locks==1); return 0; }
static const struct accel_ops *worker_start(const struct fb_device *fb,struct vfs *v)
{
    (void)v; assert(fb==&device && !locks); worker_starts++;
    assert(!fbdev_accel_probe(fb,worker_probe,0)); return &worker_ops;
}
static bool worker_recoverable(const char *trigger,const char **why)
{
    (void)trigger;
    return accel_recovery_allowed(worker_quarantined,"render3d_fault","render3d_fault",false,worker_recoveries,why);
}
static int worker_recover(const char **why)
{
    assert(locks==1);
    if (!worker_recoverable("mode_change",why) || !worker_idle) return -EPERM;
    worker_quarantined=false; worker_recoveries++; *why="render3d_fault"; return 0;
}
static void worker_run(void)
{
    for (unsigned i=0;accel_marker_request!=ACCEL_MARKER_IDLE && i<4;i++) accel_marker_run();
    assert(!accel_queued && !locks);
}
static void worker_observe(void) { assert(!locks); }
static const struct {
    const char *id,*three;
    uint16_t vendor,device;
    const char *paths[DISPLAY_ATTEMPT_FILES];
    uint32_t mask;
    bool retires;
} families[]={
#include "accellost_worker_families.inc"
};
#ifdef HEALTHY_FAMILY
extern void accellost_healthy_start(const struct fb_device *,struct vfs *,const struct pci_func *);
extern void accellost_healthy_verify(void);
#if HEALTHY_FAMILY == 3
extern int tdfx3d_owner_retire_marker(struct vfs *);
#endif
static int healthy_worker_main(void)
{
    const unsigned f=HEALTHY_FAMILY;
    /* Both a larger mode and a fullscreen return to the same mode. 3dfx
     * additionally injects each of the five durable CLEAR failure points. */
    for (unsigned scenario=0;scenario<(f==3 ? 7u : 2u);scenario++) {
        reset(); storage_observer=worker_observe;
        memset(&g_boot,0,sizeof(g_boot)); nres=0; memset(&counters,0,sizeof(counters));
        device=(struct fb_device){.phys=0xe0000000,.width=640,.height=480,.pitch=2560,.size=640*480*4,
            .mapped=worker_pixels,.bpp=32,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,.present=true};
        g_boot.display.mode_count=1;
        g_boot.display.modes[0]=(struct ciuki_boot_display_mode){.width=800,.height=600,.bpp=32,.pitch=3200,.linear=1};
        worker_gpu=(struct pci_func){.vendor=families[f].vendor,.device=families[f].device};
        char three[80],key[80];
        snprintf(three,sizeof(three),"C:/system/settings/accel-%s-%04x-%04x.cfg",families[f].three,worker_gpu.vendor,worker_gpu.device);
        snprintf(key,sizeof(key),"C:/system/settings/accel-%s-%04x-%04x.cfg",families[f].id,worker_gpu.vendor,worker_gpu.device);
        worker_driver=(struct display_driver){.id=families[f].id,.attempt_3d_mask=families[f].mask,
            .eligible=geometry_valid,.attempt_begin=worker_begin,.attempt_end=worker_clear,.start=worker_start,
            .recoverable=worker_recoverable,.recover=worker_recover};
        memcpy(worker_driver.attempt_files,families[f].paths,sizeof(worker_driver.attempt_files));
#if HEALTHY_FAMILY == 3
        assert(families[f].retires);
        worker_driver.attempt_retire=tdfx3d_owner_retire_marker;
#else
        assert(!families[f].retires);
#endif
        device.handle=registry_claim(RES_MMIO,device.phys,device.phys+device.size,"fbdev",false);
        device.generation=registry_get(device.handle)->generation; assert(!registry_activate(device.handle,device.generation));
        worker_quarantined=false; worker_idle=worker_cursor=true;
        worker_native_caps=f==4 ? 1 : 3; worker_cursor_sets=worker_cursor_moves=0;
        worker_fills=0;
        worker_recoveries=worker_begins=worker_starts=worker_clears=0; worker_reason=0;
        adapter=&worker_driver; acceleration=&worker_ops; initialized=true;
        changing=accel_queued=accel_initializing=accel_inflight=accel_blocked=quarantine_block=false;
        accel_recovered_2d=0; accel_marker_request=ACCEL_MARKER_IDLE; accel_marker_task=0;
        accel_vfs=&storage; drawing=console_rows=0; batch_owner=0; change_window=0;
#if HEALTHY_FAMILY == 3
        /* The real retirement hook must not clear an unowned cold marker. */
        put(three,"accel=attempt\nstatus=cold\n");
        assert(!tdfx3d_owner_retire_marker(&storage) && size_of(three)==26);
        put(three,"");
#endif
        accellost_healthy_start(&device,&storage,&worker_gpu);
        assert(size_of(three)==(f==3 ? 14u : 0u));
        assert(!fbdev_change_begin() && !worker_cursor);
        assert(fbdev_firmware_ready());
        /* No I/O occurred while stopping under presenter; 3dfx's marker is
         * still durable until the worker retires it, without recovery. */
        assert(size_of(three)==(f==3 ? 14u : 0u));
        struct fb_device next=device;
        if (!scenario) { next.width=800; next.height=600; next.pitch=3200; next.size=800*600*4; }
        assert(!fbdev_change_commit(&next));
        if (scenario>=2) fail_step=step+scenario-1;
        fbdev_change_end(); worker_run();
        assert(!worker_recoveries && !accel_recovered_2d && !worker_cursor);
        bool retire_diagnostic=scenario>=2 && !accel_blocked;
        if (retire_diagnostic) assert(f==3 && worker_begins==1 && worker_starts==1);
        if (scenario>=2 && !retire_diagnostic) {
            assert(accel_blocked && !worker_begins && !worker_starts && !worker_clears &&
                worker_reason && !strcmp(worker_reason,"marker_unavailable"));
            /* Retry only the already authorized cleanup, no recovery grant
             * and no reattachment or cold/lost-marker exemption. */
            fail_step=0; accel_blocked=false; fbdev_accel_schedule(&storage); worker_run();
        }
        assert(worker_begins==1 && worker_starts==1 && worker_clears==1 &&
            acceleration==&worker_ops && worker_caps(0)==worker_native_caps && !accel_blocked && !size_of(key) && (retire_diagnostic ? size_of(three)==0 || size_of(three)==14 : !size_of(three)));
        assert(!worker_recoveries && !accel_recovered_2d);
        struct ciuki_accel_request fill={.size=sizeof(fill),.generation=device.generation,
            .operation=CIUKI_ACCEL_FILL,.rect={.dst_x=2,.dst_y=3,.width=2,.height=2},.colour=0x123456};
        assert(!fbdev_accel_request(&fill) && worker_fills==1);
        uint32_t pixel; memcpy(&pixel,device.mapped+3*device.pitch+2*4,sizeof(pixel));
        assert(pixel==0x123456);
        struct ciuki_accel_request cursor={.size=sizeof(cursor),.generation=device.generation,
            .operation=CIUKI_ACCEL_CURSOR_SET,.cursor_mask={0x80000000u},.colour=0xffffff};
        if (f==4) assert(fbdev_accel_request(&cursor)==-EOPNOTSUPP && !worker_cursor);
        else {
            assert(!fbdev_accel_request(&cursor));
            cursor.operation=CIUKI_ACCEL_CURSOR_MOVE; cursor.rect.dst_x=23; cursor.rect.dst_y=45;
            assert(!fbdev_accel_request(&cursor));
            cursor.operation=CIUKI_ACCEL_CURSOR_SHOW; cursor.colour=1;
            assert(!fbdev_accel_request(&cursor) && worker_cursor && worker_cursor_sets==1 && worker_cursor_moves==1);
        }
        accellost_healthy_verify();
    }
    printf("PASS healthy attached owner/marker worker: %s, no recovery grant, desktop drawing/native pointer policy restored\n",families[f].id);
    return failures ? 1 : 0;
}
#endif
int main(void)
{
#ifdef HEALTHY_FAMILY
    return healthy_worker_main();
#endif
    struct fb_device scanout_test={.size=640*480*4};
    memset(&g_boot,0,sizeof(g_boot));
    assert(render3d_scanout_bytes(0)==UINT32_MAX);
    assert(render3d_scanout_bytes(&scanout_test)==640*480*4);
    g_boot.display.mode_count=CBI_DISPLAY_MAX+1;
    assert(render3d_scanout_bytes(&scanout_test)==UINT32_MAX);
    g_boot.display.mode_count=1;
    g_boot.display.modes[0]=(struct ciuki_boot_display_mode){.width=800,.height=600,.bpp=32,.pitch=3264,.linear=1};
    assert(render3d_scanout_bytes(&scanout_test)==((3264*600+4095u)&~4095u));
    g_boot.display.modes[0].pitch=1;
    assert(render3d_scanout_bytes(&scanout_test)==UINT32_MAX);
    g_boot.display.modes[0].linear=0;
    assert(render3d_scanout_bytes(&scanout_test)==scanout_test.size);
    scanout_test.size=UINT32_MAX;
    assert(render3d_scanout_bytes(&scanout_test)==UINT32_MAX);
    for (unsigned f=0;f<ARRAY_SIZE(families);f++) for (unsigned scenario=0;scenario<7;scenario++) {
        reset(); storage_observer=worker_observe;
        memset(&g_boot,0,sizeof(g_boot)); nres=0; memset(&counters,0,sizeof(counters));
        device=(struct fb_device){.phys=0xe0000000,.width=640,.height=480,.pitch=2560,.size=640*480*4,
            .mapped=worker_pixels,.bpp=32,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,.present=true};
        g_boot.display.mode_count=1;
        g_boot.display.modes[0]=(struct ciuki_boot_display_mode){.width=800,.height=600,.bpp=32,.pitch=3200,.linear=1};
        worker_gpu=(struct pci_func){.vendor=families[f].vendor,.device=families[f].device};
        char three[80],key[80];
        snprintf(three,sizeof(three),"C:/system/settings/accel-%s-%04x-%04x.cfg",families[f].three,worker_gpu.vendor,worker_gpu.device);
        snprintf(key,sizeof(key),"C:/system/settings/accel-%s-%04x-%04x.cfg",families[f].id,worker_gpu.vendor,worker_gpu.device);
        worker_driver=(struct display_driver){.id=families[f].id,.attempt_3d_mask=families[f].mask,
            .eligible=0,.attempt_begin=worker_begin,.attempt_end=worker_clear,.start=worker_start,
            .recoverable=worker_recoverable,.recover=worker_recover};
        memcpy(worker_driver.attempt_files,families[f].paths,sizeof(worker_driver.attempt_files));
        worker_driver.eligible=geometry_valid;
        device.handle=registry_claim(RES_MMIO,device.phys,device.phys+device.size,"fbdev",false);
        device.generation=registry_get(device.handle)->generation; assert(!registry_activate(device.handle,device.generation));
        uint32_t scanout=render3d_scanout_bytes(&device);
        assert(scanout>=800*600*4 && scanout>device.size);
        int heap=registry_claim(RES_MMIO,device.phys+scanout,device.phys+8*1024*1024,"lost-3d",false);
        assert(heap>=0); gen_t heap_gen=registry_get(heap)->generation;
        assert(!registry_activate(heap,heap_gen) && !registry_quarantine(heap,heap_gen));
        struct resource retained_heap=*registry_get(heap);
        put(three,"accel=attempt\nstatus=lost\n");
        worker_quarantined=true; worker_idle=true; worker_cursor=true;
        worker_recoveries=worker_begins=worker_starts=worker_clears=0;
        worker_reason=0;
        adapter=&worker_driver; acceleration=&worker_ops; initialized=true;
        changing=accel_queued=accel_initializing=accel_inflight=accel_blocked=quarantine_block=false;
        accel_recovered_2d=0; accel_marker_request=ACCEL_MARKER_IDLE; accel_marker_task=0;
        accel_vfs=&storage; drawing=console_rows=0; batch_owner=0; change_window=0;
        worker_begin_race=false;
        if (scenario==1) { /* Cold boot: no recovery grant. */
            worker_quarantined=false; acceleration=0; fbdev_accel_schedule(&storage); worker_run();
            assert(!accel_blocked && worker_begins==1 && worker_starts==1 && worker_clears==1);
        } else if (scenario==2) {
            worker_idle=false;
            assert(fbdev_accel_recover("mode_change")==-EIO && !worker_cursor && !accel_queued && !accel_recovered_2d);
            assert(acceleration==&worker_ops && !fbdev_cpu_ready());
        } else if (scenario==5) {
            assert(!fbdev_accel_recover("render3d_fault")); worker_run();
            assert(worker_begins==1 && worker_starts==1 && worker_clears==1 &&
                acceleration==&worker_ops && acceleration->capabilities(0)==3 && !accel_blocked && !size_of(key));
        } else {
            /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 4): two
             * transient refusals of this change's stop, then its retry stops
             * cleanly: both are counted as retried (stop_retried), so the
             * self-test's stability check counts only final failures; a
             * refusal no later attempt settled stays open (below). */
            struct fbdev_selftest before,after;
            bool retry=!f && !scenario;
            if (retry) {
                assert(!fbdev_selftest(&before,false));
                worker_stop_refusals=2;
                assert(fbdev_change_begin()==-EBUSY && !changing && acceleration==&worker_ops);
                assert(!fbdev_selftest(&after,false) && after.stop_refused==before.stop_refused+1 &&
                    after.stop_retried==before.stop_retried && after.stop_failures==before.stop_failures+1);
                assert(fbdev_change_begin()==-EBUSY && !changing && !worker_stop_refusals);
            }
            assert(!fbdev_change_begin() && !worker_cursor);
            if (retry) {
                assert(!fbdev_selftest(&after,false) && after.stop_refused==before.stop_refused+2 &&
                    after.stop_retried==after.stop_refused && after.stop_unsafe==before.stop_unsafe &&
                    after.stop_abandoned==before.stop_abandoned && after.last_stop_error==-EBUSY);
            }
            struct fb_device larger=device;
            larger.width=800; larger.height=600; larger.pitch=3200; larger.size=800*600*4;
            assert(!fbdev_change_commit(&larger) && device.size==800*600*4);
            if (scenario==3) put(key,"accel=attempt\n"); /* A 2D marker still blocks. */
            if (scenario==4) { /* Even the exempt 3D file's stat error refuses. */
                fail_step=step+4; /* table, retry request, keyed 2D, first declaration */
                for (unsigned i=0;!(families[f].mask&(1u<<i));i++)
                    if (families[f].paths[i]) fail_step++;
            }
            if (scenario==6) {
                /* A mode set during BEGIN defers the attempt instead of
                 * blocking acceleration for the boot; the transaction's
                 * own end schedules the next attempt, which attaches. */
                worker_begin_race=true;
                fbdev_change_end(); worker_run();
                assert(!accel_blocked && !accel_queued && changing && worker_begins==1 && !worker_starts && !worker_clears);
                fbdev_change_end(); worker_run();
                assert(worker_begins==2 && worker_starts==1 && worker_clears==1 &&
                    acceleration==&worker_ops && acceleration->capabilities(0)==3 && !accel_blocked && !size_of(key));
                assert(size_of(three)==26 && !memcmp(files[file(three)].disk,"accel=attempt\nstatus=lost\n",26));
                assert(!memcmp(&retained_heap,registry_get(heap),sizeof(retained_heap)));
                continue;
            }
            fbdev_change_end(); worker_run();
            if (!scenario) assert(worker_begins==1 && worker_starts==1 && worker_clears==1 &&
                acceleration==&worker_ops && acceleration->capabilities(0)==3 && !accel_blocked && !size_of(key));
            else assert(accel_blocked && !worker_begins && !worker_starts && worker_reason &&
                !strcmp(worker_reason,scenario==3 ? DISPLAY_ATTEMPT_RETAINED : "marker_unavailable"));
            if (!scenario) {
                /* A later healthy stop/start still preserves lost 3D evidence
                 * without consuming another quarantine recovery. */
                struct fb_device next=device;
                if (retry) {   /* a refusal left unsettled is still open */
                    worker_stop_refusals=1;
                    assert(fbdev_change_begin()==-EBUSY && !changing);
                    assert(!fbdev_selftest(&after,false) && after.stop_refused==before.stop_refused+3 &&
                        after.stop_refused-after.stop_retried==1);
                }
                assert(!fbdev_change_begin() && !fbdev_change_commit(&next));
                if (retry) assert(!fbdev_selftest(&after,false) && after.stop_retried==after.stop_refused);
                fbdev_change_end(); worker_run();
                assert(worker_recoveries==1 && worker_begins==2 && worker_starts==2 && worker_clears==2 &&
                    acceleration==&worker_ops && !accel_blocked && !size_of(key));
            }
        }
        assert(size_of(three)==26 && !memcmp(files[file(three)].disk,"accel=attempt\nstatus=lost\n",26));
        assert(!memcmp(&retained_heap,registry_get(heap),sizeof(retained_heap)));
    }
    printf("PASS marker worker: six families, mode set during BEGIN deferred (fx-accelrace), restore/larger registry claim, cold and 2D guards, unsafe stop, storage errors, transient stop refusals settled by the retry (fx-q3exit round 2); failures=%u\n",failures);
    return failures ? 1 : 0;
}
