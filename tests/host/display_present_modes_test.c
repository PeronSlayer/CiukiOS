#include "boot_buffers_fixture.h"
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

static bool frame_black(void);
/* Preserve scanout bytes, even when KMS reuses mapping and generation. */
static unsigned lifecycle_kms_sets;
static int lifecycle_kms_set(uint16_t id,uint32_t rate)
{
    assert(!rate && suspended && switching);
    const struct ciuki_boot_display_mode *m=listed(id); assert(m);
    int e=fbdev_kms_begin(); assert(!e);
    struct fb_device next=*fbdev_get();
    next.mode_id=id; next.width=m->width; next.height=m->height;
    next.bpp=m->bpp; next.pitch=m->pitch; next.size=m->pitch*m->height;
    next.red_size=next.blue_size=m->bpp==16 ? 5 : 8;
    next.green_size=m->bpp==16 ? 6 : 8;
    next.red_pos=m->bpp==16 ? 11 : 16;
    next.green_pos=m->bpp==16 ? 5 : 8; next.blue_pos=0;
    next.rsvd_size=m->bpp==16 ? 0 : 8; next.rsvd_pos=m->bpp==16 ? 0 : 24;
    e=fbdev_kms_publish(&next); fbdev_kms_end(!e,false);
    lifecycle_kms_sets++;
    return e;
}
static int lifecycle_kms_refresh(struct ciuki_display_refresh *out)
{ out->current_millihz=60000;return 0; }
/* The merged KMS service identifies inventory providers by their query.
 * Expose the same fixture modes that the mode setter accepts. */
static int lifecycle_kms_query(struct ciuki_display_info *out)
{
    out->mode_count=0;
    for (unsigned i=0;i<g_boot.display.mode_count;i++) {
        const struct ciuki_boot_display_mode *m=&g_boot.display.modes[i];
        out->modes[out->mode_count++]=(struct ciuki_display_mode){m->id,m->width,m->height,
            m->bpp,m->pitch,CIUKI_DISPLAY_MODE_LINEAR,m->id==device.mode_id};
    }
    return 0;
}
static const struct display_kms_provider lifecycle_kms={.query=lifecycle_kms_query,
    .set=lifecycle_kms_set,.refresh=lifecycle_kms_refresh};
static void reused_handoffs(void)
{
    for (unsigned use_kms=0;use_kms<2;use_kms++) {
        lifecycle_kms_sets=0;
        fixture(); desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
        if (use_kms) kms=&lifecycle_kms;
        else mode_bind_error=-EBUSY;
        memset(device.mapped,0x5a,device.size);
        uint32_t gen=device.generation;
        struct proc_thread t={.process=&desktop};
        struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x118,
            .surface={1024,768,4096,1024*768*4,CIUKI_PRESENT_XRGB8888}};
        assert(!w32_display_call(&t,&a) && !a.error && a.result);
        assert(display_present_active() && suspended && device.generation==gen && frame_black());
        a.action=W32_DISPLAY_REVOKE;
        assert(!w32_display_call(&t,&a) && !a.error && a.result && !suspended);
        assert(frame_black() && !switches);
        assert(lifecycle_kms_sets==(use_kms ? 2u : 0u));
        kms=0;
    }
    puts("PASS fx-fslife reused handoffs: KMS mapping reuse and failed same-layout bind are black on grant/return");
}
static void lease(uint16_t mode)
{
    desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
    struct proc_thread thread={.process=&desktop};
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,
        .mode=mode,.scale=1,.surface={640,480,2560,640*480*4,CIUKI_PRESENT_XRGB8888}};
    uint32_t before=fbdev_get()->generation;
    assert(!w32_display_call(&thread,&a));
    if(a.error)fprintf(stderr,"lease mode=%x error=%u path=%s failure=%s\n",mode,a.error,mode_paths,mode_failure_record);
    assert(!a.error && a.result && a.token && a.generation);
    assert(display_present_active() && suspended && fbdev_get()->present);
    assert(frame_black()); /* neutral before the client can present */
    /* fx-gamecursor: the granting desktop's cursor requests on the lease's generation only. */
    assert(display_present_cursor_admit(desktop.pid,a.generation));
    assert(!display_present_cursor_admit(other.pid,a.generation) && !display_present_cursor_admit(0,a.generation));
    assert(!display_present_cursor_admit(desktop.pid,a.generation+1) && !display_present_cursor_admit(desktop.pid,0));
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
    assert(!display_present_cursor_admit(desktop.pid,a.generation));   /* fx-gamecursor: ended with the lease */
    assert(fbdev_get()->mode_id==0x118 && fbdev_get()->pitch==4112);
    assert(frame_black()); /* native restore cannot expose the game's VRAM */
    if (mode==0x111) assert(native_ends==1 && native_completes==1 && native_recovered);
    g_ticks+=10000;display_watchdog_poll();
    assert(!switches && fbdev_get()->mode_id==0x118 && !awaiting_frame);
}
/* fx-q3front: grant a native packed 640x480 lease to the Win32 client. */
static struct ciuki_w32_display_args q3front_grant(void)
{
    fixture(); is_supersavage=native_supported=prepare_failure=true;
    g_boot.display.modes[1].pitch=1280;
    acceleration=&test_acceleration; accel_ports_owned=true;
    desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
    struct proc_thread thread={.process=&desktop};
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,
        .mode=0x111,.scale=1,.surface={640,480,2560,640*480*4,CIUKI_PRESENT_XRGB8888}};
    assert(!w32_display_call(&thread,&a) && !a.error && a.result);
    assert(display_present_active() && native_begins==1 && fbdev_get()->mode_id==0x111);
    return a;
}
/* fx-sessionr3 (review finding 3): the kernel's return of an orphaned lease
 * succeeds only with a neutral picture proven on the screen, and never
 * programs the old desktop's mode under a later desktop. */
static bool frame_black(void)
{
    const struct fb_device *d=fbdev_get();
    if (!d->present || !d->mapped) return false;
    for (uint32_t y=0;y<d->height;y++)
        for (uint32_t x=0;x<d->width*((d->bpp+7u)/8u);x++) if (d->mapped[(size_t)y*d->pitch+x]) return false;
    return true;
}
static unsigned proof_stains;
static void stain_frame(const struct fb_device *d)
{
    /* Between the fill and the read-back: the switch is still held. */
    assert(switching && changing);
    proof_stains++;
    for (uint32_t y=0;y<d->height;y++) memset(d->mapped+(size_t)y*d->pitch,0x5a,(size_t)d->width*((d->bpp+7u)/8u));
}
static void orphan_proof_cases(void)
{
    /* 1. The desktop mode comes back; the game's last frame (stale VRAM,
     * 0x5a) is painted black and read back before the return succeeds. */
    fixture(); desktop.state=PROC_LIVE; suspended=true; aperture_fill=0x5a;
    assert(!display_return_orphaned(0x118));
    assert(fbdev_get()->mode_id==0x118 && recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL && frame_black());
    /* 2. A later desktop is registered: mode 0, no desktop mode at all; the
     * safe ladder's 640x480 is set, painted black and proven. */
    fixture(); desktop.state=PROC_LIVE; suspended=true; aperture_fill=0x5a;
    assert(!display_return_orphaned(0));
    assert(switches==1 && called[0]==0x111 && fbdev_get()->mode_id==0x111 &&
           recovery.state==CIUKI_DISPLAY_RECOVERY_SAFE && frame_black());
    /* 3. Only VGA text works: the kernel's notice is the neutral picture,
     * written and read back; a failed read-back fails the return (the lease
     * and its fence stay, display_present_test.c). */
    fixture(); desktop.state=PROC_LIVE; suspended=true; fail_desktop_only=fail_safe_only=true;
    assert(!display_return_orphaned(0x118) && recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT &&
           text_calls==1 && text_neutral_calls==1);
    fixture(); desktop.state=PROC_LIVE; suspended=true; fail_desktop_only=fail_safe_only=true; text_neutral_error=-EIO;
    assert(display_return_orphaned(0x118)==-EIO && recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED && text_neutral_calls==1);
    /* 4. Nothing works (no text either): an error, never a release. */
    fixture(); desktop.state=PROC_LIVE; suspended=true; fail_desktop_only=fail_safe_only=true; text_error=-EIO;
    assert(display_return_orphaned(0x118)==-EIO && !text_neutral_calls);
    /* 5. fx-sessionr3 B: the read-back stays non-black (a palette whose
     * black is not zero, a frame the hardware does not keep, a writer).
     * The proof runs while the switch and the framebuffer change are held;
     * one failed graphics proof goes straight to VGA text (no safe-mode
     * retry of the same failure), which the CPU proves. Old code: the same
     * graphics mode every 5 s and the fence for ever. */
    fixture(); desktop.state=PROC_LIVE; suspended=true; aperture_fill=0x5a;
    proof_stains=0; neutral_proof_hook=stain_frame;
    assert(!display_return_orphaned(0x118));
    assert(proof_stains==1 && switches==1 && called[0]==0x118 && text_calls==1 && text_neutral_calls==1 &&
           recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT);
    neutral_proof_hook=0;
    /* 6. A banked mode (the mapping is a RAM shadow) and a palette mode
     * prove nothing, whatever their memory reads. */
    fixture();   /* the classifier on the published frame; the writes stay in host memory */
    assert(!neutral_frame_proof());
    device.windowed=true; assert(neutral_frame_proof()==-EIO); device.windowed=false;
    uint8_t bpp=device.bpp; device.bpp=8; assert(neutral_frame_proof()==-EIO); device.bpp=bpp;
    fixture(); suspended=false; fail_desktop_only=fail_safe_only=false; aperture_fill=0;
    puts("PASS fx-sessionr3 orphan return: a read-back that stays non-black falls to the proven VGA text step at once (proof inside the held switch); banked and palette modes are no proof");
    puts("PASS fx-sessionr3 orphan return: desktop or safe mode painted black and read back, text notice read back, failures returned (never a release); no old desktop mode under a later desktop");
}
static void q3front_cases(void)
{
    /* 1. Ctrl+Alt+Delete under a full-screen lease: the trusted console
     * conceals the user desktop (grants_display_owner false), and the kernel
     * revoke must still restore the desktop mode instead of -EPERM for ever
     * (restore_pending kept the trusted console waiting). */
    (void)q3front_grant();
    owner=false;
    display_present_attention(); display_present_poll();
    assert(!display_present_active() && !suspended && native_ends==1 && native_recovered);
    assert(fbdev_get()->mode_id==0x118);
    owner=true;
    g_ticks+=10000;display_watchdog_poll();
    /* 2. A provider that abandoned the head answers -ENODEV: the recovery
     * continues to the firmware desktop instead of stopping at provider-stop
     * (q3-stuck: provider-stop -16 every second, desktop never back). */
    (void)q3front_grant();
    native_end_error=-ENODEV; prepare_failure=false;
    assert(!display_recover_for_present(&desktop,0x118));
    assert(native_ends==1 && native_completes==1 && !native_recovered);
    assert(fbdev_get()->present && fbdev_get()->mode_id==0x118);
    native_end_error=0;
    assert(display_present_revoke_kernel()==1 && !display_present_active() && !suspended);
    g_ticks+=10000;display_watchdog_poll();
    puts("PASS fx-q3front: Ctrl+Alt+Delete revokes a full-screen lease under the trusted console; abandoned native head recovers to the firmware desktop");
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
/* fx-m64true round 2 (lead decision 3): a DirectDraw game's
 * SetDisplayMode to a natively set 32 bpp mode (the Mach64 DDX's, which the
 * VBE BIOS lacks) is the same Win32 lease: the grant sets it through the
 * driver without INT 10h, the revoke leaves it (LeaveVT) before the BIOS
 * restores the desktop; from a native desktop the revoke sets the desktop's
 * own native mode again. */
static void native_lease_cases(void)
{
    desk_fixture();
    desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
    struct proc_thread thread={.process=&desktop};
    uint32_t before=fbdev_get()->generation;
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x7c01,.scale=1,
        .surface={800,600,3200,800*600*4,CIUKI_PRESENT_XRGB8888}};
    assert(!w32_display_call(&thread,&a) && !a.error && a.result && a.generation!=before);
    assert(display_present_active() && suspended && desk_sets==1 && desk_in_force==0x7c01 && !switches);
    assert(fbdev_get()->mode_id==0x7c01 && fbdev_get()->width==800 && fbdev_get()->bpp==32 && fbdev_get()->pitch==3200);
    assert(frame_black());
    a.action=W32_DISPLAY_REVOKE;
    assert(!w32_display_call(&thread,&a) && !a.error && a.result);
    assert(!display_present_active() && !suspended && desk_leaves==1 && !desk_in_force);
    assert(fbdev_get()->mode_id==0x118 && fbdev_get()->present && frame_black());
    g_ticks+=10000; display_watchdog_poll();
    assert(fbdev_get()->mode_id==0x118 && !desk_in_force);
    /* A native desktop (1280x1024x32) and the game's native 800x600x32. */
    desk_fixture();
    assert(!display_set(&desktop,0x7c00) && desk_in_force==0x7c00); desk_frame();
    unsigned sets=desk_sets,leaves=desk_leaves,calls=switches;
    a=(struct ciuki_w32_display_args){.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x7c01,.scale=1,
        .surface={800,600,3200,800*600*4,CIUKI_PRESENT_XRGB8888}};
    assert(!w32_display_call(&thread,&a) && !a.error && a.result);
    assert(desk_sets==sets+1 && desk_in_force==0x7c01 && switches==calls && fbdev_get()->mode_id==0x7c01);
    a.action=W32_DISPLAY_REVOKE;
    assert(!w32_display_call(&thread,&a) && !a.error && a.result);
    assert(desk_sets==sets+2 && desk_in_force==0x7c00 && desk_leaves==leaves && switches==calls);
    assert(fbdev_get()->mode_id==0x7c00 && fbdev_get()->width==1280 && fbdev_get()->pitch==5120 && frame_black());
    g_ticks+=10000; display_watchdog_poll();
    assert(fbdev_get()->mode_id==0x7c00 && desk_in_force==0x7c00);
    /* The game's native mode failing its check: the driver strikes it, the
     * kernel's fallback (640x480x16 here) cannot hold the game's 800x600
     * surface, so SetDisplayMode fails and the grant rolls the desktop's
     * own native mode back; the struck mode leaves the inventory. */
    desk_set_error=-EIO; desk_fail_id=0x7c01;
    a=(struct ciuki_w32_display_args){.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x7c01,.scale=1,
        .surface={800,600,3200,800*600*4,CIUKI_PRESENT_XRGB8888}};
    assert(!w32_display_call(&thread,&a) && a.error==EOPNOTSUPP && !a.result);
    desk_set_error=0; desk_fail_id=0;
    assert(!display_present_active() && !suspended && fbdev_get()->present);
    assert(fbdev_get()->mode_id==0x7c00 && desk_in_force==0x7c00 && fbdev_get()->width==1280);
    struct ciuki_display_info q={.version=CIUKI_DISPLAY_VERSION,.size=sizeof(q)};
    assert(!display_query(&q));
    for (unsigned i=0;i<q.mode_count;i++) assert(q.modes[i].id!=0x7c01);
    puts("PASS fx-m64true round 2 DirectDraw lease: native 32 bpp game mode set by the driver without INT 10h, LeaveVT before the BIOS desktop, native desktop set again on return, failed game mode struck and the desktop rolled back");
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
static bool retire_quarantine;
static void retire_during_init(void)
{
    assert(render3d_mode_waiting && !changing && !presenter.owner);
    struct resource *r=&resources[fbdev_get()->handle];
    if (retire_quarantine) r->state=RS_QUARANTINED;
    else r->generation++;
    accel_initializing=false;probe_sleep=NULL;
}
int DISPLAY_MODE_TEST_MAIN(void)
{
    reused_handoffs();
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
            /* fx-hlmode: an unfinished BIOS preparation is a transient refusal; the
             * delegated boundary preserves ETIMEDOUT so USER retries (only
             * firmware programming/decode/commit errors become EIO). */
            assert(!w32_display_call(&t,&a) && a.error==ETIMEDOUT && !a.result);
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
    memset(device.mapped,0x5a,device.size);
    g_boot.display.mode_count=3;
    g_boot.display.modes[2]=g_boot.display.modes[0];g_boot.display.modes[2].id=0x112;
    lease(0x112);
    fixture(); is_supersavage=native_supported=prepare_failure=true;
    aperture_fill=0x5a;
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
            assert(hl.error==ETIMEDOUT /* transient: the desktop retries */ && init_waits==5000 && display_present_active() && suspended);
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
    /* Recovery uses the real display/presenter/fbdev path, with only the
     * firmware response injected. All mode sets assert the writer is stopped. */
    for (unsigned failure=0;failure<4;failure++) {
        fixture(); desktop.state=other.state=PROC_LIVE; other.personality=PROC_WIN32;
        struct ciuki_w32_display_args held={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x111,
            .surface={640,480,1280,640*480*2,CIUKI_PRESENT_RGB565}};
        assert(!w32_display_call(&thread,&held) && !held.error);
        /* A deeper safe mode must be preferred even when listed later. */
        g_boot.display.mode_count=3;
        g_boot.display.modes[2]=g_boot.display.modes[1];
        g_boot.display.modes[2].id=0x112; g_boot.display.modes[2].bpp=32;
        g_boot.display.modes[2].pitch=2576;
        fail_desktop_only=true;
        if (failure>=1) fail_safe_only=true;
        if (failure==2) text_error=-EIO;
        if (failure==3) { accel_initializing=true; init_waits=0; init_stuck=true; probe_sleep=finish_lease_init; }
        held.action=W32_DISPLAY_REVOKE;
        assert(!w32_display_call(&thread,&held) && held.error);
        g_ticks+=50; assert(!w32_display_call(&thread,&held) && held.error);
        g_ticks+=100; assert(!w32_display_call(&thread,&held));
        struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
        assert(!display_recovery_query(&q));
        /* fx-hlmode: a writer still initializing refuses with a transient
         * ETIMEDOUT, which spends no hardware recovery budget: three timed
         * attempts wait 5000 polls each, no safe mode, reset or text mode. */
        if (failure==3) assert(q.state==CIUKI_DISPLAY_RECOVERY_NORMAL);
        else assert(q.desktop_mode==0x118);
        if (!failure) {
            assert(!held.error && q.state==CIUKI_DISPLAY_RECOVERY_SAFE && q.current_mode==0x112);
            assert(fbdev_get()->present && fbdev_get()->width==640 && fbdev_get()->bpp==32 && !text_calls);
        } else if (failure==1) {
            assert(!held.error && q.state==CIUKI_DISPLAY_RECOVERY_TEXT && q.current_mode==3 && text_calls==1);
            /* fx-chromerec Part 9 (review r6 finding 2): notice written and read back. */
            assert(text_neutral_calls==1 && strstr(text_neutral_last,"Press F5 to retry graphics"));
            assert(!fbdev_get()->present && !awaiting_frame);
        } else {
            if (failure==3) {
                assert(held.error==ETIMEDOUT && suspended && display_present_active());
                assert(init_waits==15000 && !text_calls && switches==1);
            } else assert(held.error && q.state==CIUKI_DISPLAY_RECOVERY_BLOCKED && suspended && display_present_active());
            fail_desktop_only=fail_safe_only=false; text_error=0; accel_initializing=false; probe_sleep=NULL;
            g_ticks+=1000; display_present_poll();
            assert(!display_present_active() && !suspended && fbdev_get()->mode_id==0x118);
        }
        assert(!display_present_active() && !suspended);
        assert(!w32_display_call(&thread,&held) && !held.error); /* exact retired tuple */
        /* Retry must require desktop authority and restore the saved mode. */
        struct trap_frame tf={.ebx=CIUKI_DISPLAY_RECOVERY_RETRY,.ecx=0};
        memcpy(user,&q,8); current=&other;
        assert(display_syscall(&tf)==-EPERM); current=&desktop;
        fail_desktop_only=fail_safe_only=false;
        assert(!display_syscall(&tf)); memcpy(&q,user,sizeof(q));
        assert(q.state==CIUKI_DISPLAY_RECOVERY_NORMAL && fbdev_get()->present && fbdev_get()->mode_id==0x118);
        assert(!suspended);
    }
    /* Failed deepest 640x480 continues to 800x600 at the same depth,
     * ahead of the lower-depth 640x480 that appeared earlier in inventory. */
    fixture(); desktop.state=PROC_LIVE; suspended=true;
    g_boot.display.mode_count=4;
    g_boot.display.modes[2]=(struct ciuki_boot_display_mode){0x112,640,480,32,2576,1,0};
    g_boot.display.modes[3]=(struct ciuki_boot_display_mode){0x115,800,600,32,3216,1,0};
    fail_desktop_only=true;fail_selected_mode=0x112;
    assert(!display_recover_for_present(&desktop,0x118));
    assert(switches==3 && called[0]==0x118 && called[1]==0x112 && called[2]==0x115);
    assert(fbdev_get()->width==800 && fbdev_get()->height==600 && fbdev_get()->bpp==32);
    /* A Retry that cannot stop a writer keeps grants suspended; the kernel
     * watchdog later completes it without a new user request or stale tuple. */
    fail_desktop_only=false;accel_initializing=true;init_waits=0;init_stuck=true;probe_sleep=finish_lease_init;
    struct ciuki_display_recovery retry={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(retry)};
    memcpy(user,&retry,8);struct trap_frame rt={.ebx=CIUKI_DISPLAY_RECOVERY_RETRY};
    assert(display_syscall(&rt)==-EBUSY); /* the direct fixture still owns its suspend */
    suspended=false;
    assert(display_syscall(&rt)==-ETIMEDOUT && suspended && recovery_retry_pending);
    accel_initializing=false;probe_sleep=NULL;g_ticks+=1000;display_watchdog_poll();
    assert(!suspended && !recovery_retry_pending && fbdev_get()->mode_id==0x118);
    /* A non-linear inventory entry is never probed as a graphical fallback. */
    fixture(); desktop.state=PROC_LIVE;suspended=true;fail_desktop_only=true;
    g_boot.display.modes[1].linear=0;
    assert(!display_recover_for_present(&desktop,0x118) && switches==1 && text_calls==1);
    fixture(); desktop.state=PROC_LIVE; suspended=true;
    assert(!display_recover_for_present(&desktop,0x118) && switches==1);
    /* The final firmware attempt is mandatory even for the current layout. */
    assert(!display_recover_for_present(&desktop,0x118) && switches==2);
    /* Quarantine is never turned into a recovery-owned framebuffer. */
    resources[fbdev_get()->handle].state=RS_QUARANTINED;
    assert(display_recover_for_present(&desktop,0x118)==-EBUSY && switches==2 && !text_calls);
    suspended=false;
    for (unsigned changed_owner=0;changed_owner<2;changed_owner++) {
        fixture();desktop.state=PROC_LIVE;suspended=true;fail_desktop_only=fail_safe_only=true;text_error=-EIO;
        assert(display_recover_for_present(&desktop,0x118)==-EIO && !fbdev_get()->present);
        unsigned before_switches=switches;
        retire_quarantine=changed_owner;accel_initializing=true;probe_sleep=retire_during_init;
        assert(display_recover_for_present(&desktop,0x118)==-EBUSY && switches==before_switches);
        assert(!probe_sleep && !accel_initializing);suspended=false;
    }
    puts("PASS fx-displayfallback: real tuple, firmware desktop, deepest safe mode, verified text, Retry authority, blocked firmware, stalled writer and quarantine");
    for(unsigned fault=0;fault<4;fault++) {
        fixture();desktop.state=PROC_LIVE;suspended=true;adapter=&reset_driver;
        if(fault==0) fail_desktop_only=true;
        if(fault==1) prepare_failure=true; /* quarantined firmware boundary */
        if(fault==2) { fail_desktop_only=fail_safe_only=true;hardware_reset_error=-EIO; }
        if(fault==3) {
            acceleration=&test_acceleration;accel_ports_owned=true;
            accel_stop_error=-EIO;accel_safe=false; /* admission needs reset first */
        }
        reset_repairs=true;
        assert(!display_recover_for_present(&desktop,0x118) && hardware_reset_calls==1);
        assert(!accel_ports_owned && !acceleration);
        if(fault==2) assert(recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && text_calls==1 && !fbdev_get()->present &&
                            text_neutral_calls==1 && strstr(text_neutral_last,"Press F5 to retry graphics"));   /* fx-chromerec Part 9 */
        else assert(recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL && !text_calls && fbdev_get()->present && fbdev_get()->mode_id==0x118);
        if(fault==0) assert(switches==2); /* reset precedes safe modes/text */
    }
    fixture();desktop.state=PROC_LIVE;suspended=true;adapter=&reset_driver;
    acceleration=&test_acceleration;accel_ports_owned=true;accel_safe=false;
    accel_stop_error=-EIO;hardware_reset_error=-EIO;
    assert(display_recover_for_present(&desktop,0x118)==-EIO && !switches && !text_calls && hardware_reset_calls==1);
    assert(acceleration==&test_acceleration && !fbdev_cpu_ready());
    fixture();desktop.state=PROC_LIVE;suspended=true;adapter=&reset_driver;
    acceleration=&test_acceleration;accel_ports_owned=true;accel_safe=false;
    accel_stop_error=-EIO;broker_reset_error=-EIO;
    assert(display_recover_for_present(&desktop,0x118)==-EIO && hardware_reset_calls==1);
    assert(!changing && !switching && !acceleration && !fbdev_get()->present);
    fixture();desktop.state=PROC_LIVE;suspended=true;adapter=&reset_driver;
    acceleration=&test_acceleration;accel_ports_owned=true;accel_stop_error=-EBUSY;
    assert(display_recover_for_present(&desktop,0x118)==-EBUSY && !hardware_reset_calls && !switches);
    puts("PASS fx-savagereset: reset before firmware retry, quarantined firmware recovery, failed safe reset to text, unsafe hang containment and busy-owner refusal");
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
    q3front_cases();
    orphan_proof_cases();
    native_lease_cases();
    free(aperture);free(window);
    free(firmware_window);
    puts("PASS fx-selftest2 lease transaction: native packed set and restore, repaint request, refusals before any step");
    puts("PASS fx-biosvm actual Win32 leases: grant/revoke of boot-layout alias makes zero mode sets; native packed lease restores desktop without BIOS");
    return 0;
}
