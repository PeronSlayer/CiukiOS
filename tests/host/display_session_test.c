/* Actual common display/fbdev lifecycle with only device/firmware boundaries
 * modeled. The separate canonical VIA composition supplies actual VT/BOs.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "boot_buffers_fixture.h"
#define main display_regression_main
#include "display_test.c"
#undef main

static unsigned session_leaves,session_returns;
static int session_leave_error,session_return_error;
static int retained_accel(void *ctx,const struct fb_device *next)
{
    assert(ctx==&accel_ports_owned && changing && presenter.owner && !drawing);
    if (!next) {
        session_leaves++;
        if (session_leave_error) return session_leave_error;
        assert(accel_ports_owned);accel_ports_owned=false;
    } else {
        session_returns++;
        assert(next==fbdev_get() && next->present && next->mapped &&
               registry_valid(next->handle,next->generation) && !accel_ports_owned);
        assert(!fbdev_firmware_ready());
        if (session_return_error) return session_return_error;
        accel_ports_owned=true;
    }
    return 0;
}
static const struct accel_ops session_ops={.ctx=&accel_ports_owned,.stop=stop_accel,
    .capabilities=test_accel_caps,.sync=test_accel_sync,.cpu_ready=test_accel_ready,.session=retained_accel};
static void session_fixture(void)
{
    assert(!fbdev_session_retained());
    fixture();dos_physical_fixture();
    acceleration=&session_ops;accel_ports_owned=true;
    session_leaves=session_returns=0;session_leave_error=session_return_error=0;
}
int main(void)
{
    assert(!fbdev_buffers_reserve());
    session_fixture();session_leave_error=-ENOMEM;
    assert(display_fullscreen_begin(0x13)!=0 && !changing && !fullscreen_display && !suspended);
    assert(session_leaves==1 && !session_returns && !accel_stops && accel_ports_owned && !switches);
    assert(acceleration==&session_ops && !fbdev_session_retained() && fbdev_get()->present);
    session_fixture();fail_window=true;
    assert(display_fullscreen_begin(0x13)!=0 && !changing && !fullscreen_display && !suspended);
    assert(!session_leaves && !accel_stops && accel_ports_owned && !switches);

    for (unsigned cycle=0;cycle<3;cycle++) {
        session_fixture();
        gen_t old=fbdev_get()->generation;
        assert(!display_fullscreen_begin(0x13) && changing && suspended && fullscreen_display);
        assert(fbdev_session_retained() && !fbdev_session_committed() && fbdev_firmware_ready());
        assert(!acceleration && !fbdev_get()->present && session_leaves==1 && !accel_stops);
        assert(fbdev_render3d_enter(old)==-EAGAIN);
        fs_end_failure=true;
        assert(display_fullscreen_end()==-EIO && changing && suspended && fullscreen_display);
        assert(!switches && !session_returns && !fbdev_get()->present);
        fs_end_failure=false;
        session_return_error=-ENOMEM;
        unsigned publications=changes;
        assert(display_fullscreen_end()==-ENOMEM && changing && suspended && fullscreen_display);
        assert(fbdev_session_committed() && !acceleration && !switches && changes==publications);
        gen_t next=fbdev_get()->generation;
        assert(next!=old && session_returns==1 && !fbdev_firmware_ready());
        fbdev_change_end();assert(changing); /* cannot discard a retained failure */
        session_return_error=0;
        assert(!display_fullscreen_end() && !changing && !suspended && !fullscreen_display);
        assert(!fbdev_session_retained() && acceleration==&session_ops && accel_ports_owned);
        assert(fbdev_get()->generation==next && session_returns==2 && !accel_stops && !switches);
        display_frame_complete(next,true);
    }
    free(aperture);free(window);free(firmware_window);
    puts("Common retained DOS session: reserve/park refusal, VGA handback, firmware failure without fallback, new lease, failed remap retention, retry without new firmware/generation and repeated restore PASS");
    return 0;
}
