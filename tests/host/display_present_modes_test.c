/* Actual Win32 grant/revoke + display service + fbdev transactions, with
 * firmware/driver/hardware boundaries supplied by the existing host fixture. */
#define DISPLAY_PRESENT_MODE_TEST
#define main display_existing_main
#include "display_test.c"
#undef main
#include <ciuki/win32.h>
#include <ciuki/present_abi.h>
#include <ciuki/selftest.h>

bool w32_service_desktop_client(struct process *p,uint32_t pid)
{ return p==&desktop && pid==other.pid; }
/* f7-14 native lease holders are desktop channel peers; this test drives
 * only Win32 leases (display_present_test.c covers the native holder). */
bool channel_connected(const struct process *a,const struct process *b)
{ (void)a;(void)b; return false; }
gen_t gen_alloc(void) { return ++generation; }
uint32_t pmm_alloc_contig(uint32_t pages) { (void)pages; return 0; }
int ua_write(const struct uaddr *u,uint32_t dst,const void *src,uint32_t n)
{ (void)u;(void)dst;(void)src;(void)n;return -EFAULT; }
uint32_t pmm_alloc(void) { return 0; }
void pmm_free(uint32_t page) { assert(!page); }
void kpreempt_point(void) {}
int ua_pin(struct uaddr *u,struct ua_pin *pin,uint32_t base,uint32_t n,bool write)
{ (void)u;(void)pin;(void)base;(void)n;(void)write;return -EFAULT; }
void ua_unpin(struct uaddr *u,struct ua_pin *pin) { (void)u;(void)pin; }
int ua_read(const struct uaddr *u,void *out,uint32_t base,uint32_t n)
{ (void)u;(void)out;(void)base;(void)n;return -EFAULT; }

static void lease(uint16_t mode)
{
    desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
    struct proc_thread thread={.process=&desktop};
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,
        .mode=mode,.scale=1,.surface={640,480,2560,640*480*4,CIUKI_PRESENT_XRGB8888}};
    uint32_t before=fbdev_get()->generation;
    assert(!w32_display_call(&thread,&a) && !a.error && a.result && a.token && a.generation);
    assert(display_present_active() && suspended && fbdev_get()->present);
    if (mode==0x112) {
        assert(!switches && !native_begins && a.generation==before && fbdev_get()->mode_id==0x118);
    } else {
        assert(!switches && native_begins==1 && native_publishes==1 && a.generation!=before);
        assert(fbdev_get()->mode_id==0x111 && fbdev_get()->pitch==1280);
    }
    /* Real fbdev readback snapshots the current primary, including pitched
     * RGB565 modes; querying/copying never changes the lease or video mode. */
    static uint32_t captured[1024*768];
    const struct fb_device *fb=fbdev_get();
    uint32_t rgb[]={0x123456,0xfedcba};uint16_t rgb565[]={0xf800,0x07e0};
    assert(!fbdev_present_native(fb->generation,0,0,fb->bpp==16 ? (void *)rgb565 : (void *)rgb,2));
    assert(!fbdev_capture(fb->generation,captured,sizeof(captured)));
    assert((fb->bpp==16 ? ((uint16_t *)captured)[0] : captured[0])==(fb->bpp==16 ? 0xf800u : 0x123456u));
    assert((fb->bpp==16 ? ((uint16_t *)captured)[1] : captured[1])==(fb->bpp==16 ? 0x07e0u : 0xfedcbau));
    assert(fbdev_capture(fb->generation+1,captured,sizeof(captured))==-EIO);
    assert(fbdev_capture(fb->generation,captured,4)==-EINVAL);
    a.action=W32_DISPLAY_REVOKE;
    assert(!w32_display_call(&thread,&a) && !a.error && a.result);
    assert(!display_present_active() && !suspended && !switches && fbdev_get()->present);
    assert(fbdev_get()->mode_id==0x118 && fbdev_get()->pitch==4112);
    if (mode==0x111) assert(native_ends==1 && native_completes==1 && native_recovered);
    g_ticks+=10000;display_watchdog_poll();
    assert(!switches && fbdev_get()->mode_id==0x118 && !awaiting_frame);
}
static unsigned probe_waits, probe_release_after=3;
static bool probe_frozen_clock;
static void finish_probe(void)
{
    /* The actual preparation pin keeps the old display/engine owned until
     * the scheduled worker finishes its cleanup. No presenter lock here. */
    assert(render3d_preparing && !changing && fbdev_get()->mode_id==0x118);
    assert(!accel_stops && accel_ports_owned && suspended);
    assert(!presenter.owner && fbdev_render3d_prepare(fbdev_get()->generation)==-EBUSY);
    if (probe_frozen_clock) g_ticks--;
    if (++probe_waits==probe_release_after) { fbdev_render3d_prepared(); probe_sleep=0; }
}
#ifndef DISPLAY_MODE_TEST_MAIN
#define DISPLAY_MODE_TEST_MAIN main
#endif
static unsigned init_waits;
static bool init_stuck;
static void finish_lease_init(void)
{
    assert(render3d_mode_waiting && !changing && !presenter.owner);
    init_waits++;
    if (!init_stuck && init_waits==5) { accel_initializing=false; probe_sleep=NULL; }
}
int DISPLAY_MODE_TEST_MAIN(void)
{
    fixture(); is_supersavage=native_supported=prepare_failure=true;
    g_boot.display.modes[1].pitch=1280;
    acceleration=&test_acceleration; accel_ports_owned=true;
    assert(!fbdev_render3d_prepare(fbdev_get()->generation));
    probe_sleep=finish_probe;
    lease(0x111);
    assert(probe_waits==3 && !render3d_preparing && !probe_sleep);
    puts("boot preparation pin: bounded fullscreen lease entry, desktop ownership and restoration PASS");
    for (unsigned stalled=0;stalled<3;stalled++) {
        fixture(); is_supersavage=native_supported=prepare_failure=true;
        g_boot.display.modes[1].pitch=1280;
        acceleration=&test_acceleration; accel_ports_owned=true;
        desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
        assert(!fbdev_render3d_prepare(fbdev_get()->generation));
        probe_waits=0; probe_release_after=stalled ? 0 : 5000;
        probe_frozen_clock=stalled==2; probe_sleep=finish_probe;
        if (!stalled) lease(0x111); /* release at the exact wait boundary */
        else {
            struct proc_thread t={.process=&desktop};
            struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x111,.scale=1,
                .surface={640,480,2560,640*480*4,CIUKI_PRESENT_XRGB8888}};
            /* The display service maps failed mode transactions to EIO. */
            assert(!w32_display_call(&t,&a) && a.error==EIO && !a.result);
            assert(!display_present_active() && !suspended && !accel_stops && !switches && !native_begins);
            assert(fbdev_get()->present && fbdev_get()->mode_id==0x118 && render3d_preparing);
            fbdev_render3d_prepared(); probe_sleep=0;
            lease(0x111); /* timeout released the mode reservation */
        }
        assert(probe_waits==5000 && !render3d_preparing);
    }
    probe_frozen_clock=false;
    puts("boot pin deadline: exact-boundary completion, stalled/frozen clocks retain ownership and permit later entry PASS");
    fixture(); prepare_failure=true;
    g_boot.display.mode_count=3;
    g_boot.display.modes[2]=g_boot.display.modes[0];g_boot.display.modes[2].id=0x112;
    lease(0x112);
    fixture(); is_supersavage=native_supported=prepare_failure=true;
    g_boot.display.modes[1].pitch=1280;
    acceleration=&test_acceleration;accel_ports_owned=true;
    lease(0x111);
    fixture(); is_supersavage=native_supported=true; native_begin_error=-EOPNOTSUPP;
    desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
    struct proc_thread thread={.process=&desktop};
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x111,.scale=1,
        .surface={640,480,2560,640*480*4,CIUKI_PRESENT_XRGB8888}};
    assert(!w32_display_call(&thread,&a) && !a.error && a.result);
    assert(switches==1 && native_begins==1 && native_ends==1 && !native_publishes && !present_provider);
    a.action=W32_DISPLAY_REVOKE;
    assert(!w32_display_call(&thread,&a) && !a.error && a.result && !display_present_active() && !suspended);
    assert(switches==2 && called[1]==0x118 && fbdev_get()->mode_id==0x118 && native_begins==1);
    /* boot38: firmware 640x480x16 lease, asynchronous engine restart, then
     * the launcher dialog takes focus before that restart has completed. */
    for (unsigned stuck=0;stuck<2;stuck++) {
        fixture(); is_supersavage=native_supported=true; native_begin_error=-EOPNOTSUPP;
        desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
        struct ciuki_w32_display_args hl={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x111,
            .surface={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565}};
        assert(!w32_display_call(&thread,&hl) && !hl.error);
        accel_initializing=true; init_waits=0; init_stuck=stuck; probe_sleep=finish_lease_init;
        hl.action=W32_DISPLAY_REVOKE;
        assert(!w32_display_call(&thread,&hl));
        if (stuck) {
            assert(hl.error==EIO && init_waits==5000 && display_present_active() && suspended);
            struct ciuki_w32_display_args frame=hl; frame.action=W32_DISPLAY_FRAME;
            assert(!w32_display_call(&thread,&frame) && frame.error==EACCES);
            /* No stale-token EACCES: the same invalidated tuple still owns
             * recovery. Early calls do no hardware work. */
            assert(!w32_display_call(&thread,&hl) && hl.error==EAGAIN && init_waits==5000);
            accel_initializing=false; probe_sleep=NULL; g_ticks+=50;
            assert(!w32_display_call(&thread,&hl));
        } else assert(init_waits==5);
        assert(!hl.error && !display_present_active() && !suspended && fbdev_get()->mode_id==0x118);
        assert(!w32_display_call(&thread,&hl) && !hl.error); /* idempotent completed revoke */
    }
    puts("PASS fx-hlhang firmware lease/dialog restore waits for accelerator; timed-out recovery retains tuple, rejects frames, backs off and restores desktop");
    /* fx-selftest2: the self-test's lease transaction without a client runs
     * the same suspend, delegated mode set, restore, resume and repaint request. */
    fixture(); is_supersavage=native_supported=prepare_failure=true;
    g_boot.display.modes[1].pitch=1280;
    acceleration=&test_acceleration;accel_ports_owned=true;
    desktop.state=PROC_LIVE; present_wait=true; busy=true; busy_sleeps=3; present_sleeps=0;
    struct display_lease_selftest l;
    uint32_t before=fbdev_get()->generation;
    assert(!display_present_selftest(0x111,1,&l));
    assert(present_sleeps==4 && !busy); /* drain three ticks, then the hold */
    assert(!l.suspend && !l.set && !l.restore && !l.resume && l.mode==0x111 && l.desktop_mode==0x118);
    assert(l.width==640 && l.height==480 && l.bpp==16 && l.restored_mode==0x118 && l.before_generation==before);
    assert(l.lease_generation!=before && fbdev_get()->generation!=l.lease_generation);
    assert(native_begins==1 && native_ends==1 && native_completes==1 && native_recovered && !switches);
    assert(!suspended && !display_present_active() && fbdev_get()->mode_id==0x118 && awaiting_frame);
    g_ticks+=10000;display_watchdog_poll();
    assert(!switches && fbdev_get()->mode_id==0x118);
    /* A full screen (or a lease) in progress refuses it before any step. */
    fullscreen_display=true;
    assert(display_present_selftest(0x111,1,&l)==-EBUSY && !l.suspend && !l.set && native_begins==1);
    fullscreen_display=false;
    /* The desktop's grant suspended by someone else: the suspend refuses. */
    suspended=true; present_step=500;
    assert(display_present_selftest(0x111,1,&l)==-EBUSY && l.suspend==-EBUSY && native_begins==1);
    suspended=false; present_step=0; present_wait=false;
    free(aperture);free(window);
    free(firmware_window);
    puts("PASS fx-selftest2 lease transaction: native packed set and restore, repaint request, refusals before any step");
    puts("PASS fx-biosvm actual Win32 leases: grant/revoke of boot-layout alias makes zero mode sets; native packed lease restores desktop without BIOS");
    return 0;
}
