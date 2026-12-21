/* Real Win32 presentation lease + display/fbdev DOS transaction. Only the
 * accelerator and firmware boundaries are modeled here; the canonical VIA
 * fixture separately composes the actual DDX/module/WGL/BIOS broker.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_MODE_TEST_MAIN session_modes_regression_main
#define DISPLAY_TEST_MAIN session_display_regression_main
#include "display_present_modes_test.c"
extern bool display_present_drm_live(uint32_t,uint32_t,uint32_t);

static unsigned leaves,returns;
static int leave_error,return_error;
static int retained_lease_accel(void *ctx,const struct fb_device *next)
{
    assert(ctx==&accel_ports_owned && changing && presenter.owner);
    if (!next) {
        leaves++;
        if (leave_error) return leave_error;
        assert(accel_ports_owned);accel_ports_owned=false;
    } else {
        returns++;
        assert(!accel_ports_owned && next->present && registry_valid(next->handle,next->generation));
        if (return_error) return return_error;
        accel_ports_owned=true;
    }
    return 0;
}
static const struct accel_ops leased_ops={.ctx=&accel_ports_owned,.stop=stop_accel,
    .sync=test_accel_sync,.capabilities=test_accel_caps,.cpu_ready=test_accel_ready,.session=retained_lease_accel};
static struct ciuki_w32_display_args grant_session(void)
{
    fixture();dos_physical_fixture();
    desktop.state=other.state=PROC_LIVE;other.personality=PROC_WIN32;
    struct proc_thread t={.process=&desktop};
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=other.pid,.mode=0x118,.scale=1,
        .surface={1024,768,4096,1024*768*4,CIUKI_PRESENT_XRGB8888}};
    assert(!w32_display_call(&t,&a) && a.result && !a.error && a.token);
    assert(display_present_active() && suspended);
    acceleration=&leased_ops;accel_ports_owned=true;
    leave_error=return_error=0;leaves=returns=0;
    return a;
}
static void revoke_session(struct ciuki_w32_display_args *a)
{
    struct proc_thread t={.process=&desktop};
    a->action=W32_DISPLAY_REVOKE;
    assert(!w32_display_call(&t,a) && a->result && !a->error);
    assert(!display_present_active() && !suspended);
    display_frame_complete(fbdev_get()->generation,true);
}
int main(void)
{
    assert(!fbdev_buffers_reserve());
    struct ciuki_w32_display_args a=grant_session();
    leave_error=-ENOMEM;
    assert(display_fullscreen_begin(0x13)!=0 && !fullscreen_display && !changing);
    assert(leaves==1 && !returns);
    assert(display_present_active() && suspended && accel_ports_owned && !accel_stops);
    assert(display_present_drm_live(other.pid,a.token,a.generation));
    leave_error=0;revoke_session(&a);

    a=grant_session();
    uint32_t origin=a.generation;
    for (unsigned cycle=0;cycle<3;cycle++) {
        uint32_t old=fbdev_get()->generation;
        assert(!display_fullscreen_begin(0x13));
        assert(fullscreen_display && changing && display_present_active() && suspended);
        assert(display_present_drm_kept(other.pid,a.token));
        assert(!display_present_drm_kept(desktop.pid,a.token) && !display_present_drm_kept(other.pid,a.token+1));
        assert(!display_present_drm_live(other.pid,a.token,old));
        g_ticks+=30000;display_present_poll(); /* no first-frame watchdog retirement while away */
        assert(display_present_active() && suspended && !accel_stops);
        return_error=-ENOMEM;
        assert(display_fullscreen_end()==-ENOMEM && changing && fullscreen_display && suspended);
        assert(display_present_drm_kept(other.pid,a.token));
        return_error=0;
        assert(!display_fullscreen_end());
        assert(!changing && !fullscreen_display && suspended && display_present_active());
        assert(leaves==cycle+1 && returns==2*(cycle+1));
        assert(fbdev_get()->generation!=old && acceleration==&leased_ops && accel_ports_owned);
        assert(display_present_drm_live(other.pid,a.token,fbdev_get()->generation));
        assert(!display_present_drm_live(other.pid,a.token,origin));
        display_present_poll();assert(display_present_active());
        assert(!awaiting_frame && !accel_stops);
    }
    /* A foreign old tuple cannot acquire the moved screen. The desktop's
     * original tuple still revokes that same lease, after authentication. */
    struct proc_thread foreign={.process=&other};
    struct ciuki_w32_display_args bad=a;bad.action=W32_DISPLAY_REVOKE;
    assert(!w32_display_call(&foreign,&bad) && bad.error==EPERM);
    uint32_t latest=fbdev_get()->generation;
    revoke_session(&a);assert(a.generation==latest && a.generation!=origin);

    a=grant_session();
    assert(!display_fullscreen_begin(0x13));
    other.state=PROC_STOPPING;
    assert(!display_present_drm_kept(other.pid,a.token));
    assert(!display_fullscreen_end() && !fullscreen_display && !display_present_active() && !suspended);
    other.state=PROC_LIVE;
    free(aperture);free(window);free(firmware_window);
    puts("Common Win32 fullscreen lease/DOS: live token retained, existing grant suspension preserved, watchdog parked, failed return retained, repeated generations, authenticated origin tuple, foreign refusal and holder-exit revoke PASS");
    return 0;
}
