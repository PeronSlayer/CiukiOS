/* Actual common display/fbdev lifecycle with only device/firmware boundaries
 * modeled. The separate canonical VIA composition supplies actual VT/BOs.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "boot_buffers_fixture.h"
#define main display_regression_main
#include "display_test.c"
#undef main

static unsigned session_leaves,session_returns;
static int session_leave_error,session_return_error;
static bool dos_owner;
bool dosvm_fullscreen_owner_active(void) { return dos_owner; }
static int retained_stop(void *ctx)
{
    assert(ctx==&accel_ports_owned && changing && presenter.owner);
    accel_stops++;accel_ports_owned=false;return 0;
}
static int retained_accel(void *ctx,const struct fb_device *next)
{
    assert(ctx==&accel_ports_owned && changing && presenter.owner && !drawing);
    assert(!fbdev_console_begin() && !drawing); /* no new writer during a yielding park */
    if (!next) {
        session_leaves++;
        if (session_leave_error && session_leave_error!=-EINPROGRESS) return session_leave_error;
        assert(accel_ports_owned);accel_ports_owned=false;
        if (session_leave_error) return session_leave_error;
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
static const struct accel_ops session_ops={.ctx=&accel_ports_owned,.stop=retained_stop,
    .capabilities=test_accel_caps,.sync=test_accel_sync,.cpu_ready=test_accel_ready,.session=retained_accel};
static void session_fixture(void)
{
    assert(!fbdev_session_retained());
    fixture();dos_physical_fixture();
    contained_acceleration=NULL;accel_blocked=quarantine_block=false;dos_owner=false;
    acceleration=&session_ops;accel_ports_owned=true;
    session_leaves=session_returns=0;session_leave_error=session_return_error=0;
}
static void watchdog_return(void)
{
    session_fixture();assert(!display_fullscreen_begin(0x13));
    unsigned entering=session_returns;
    for(unsigned i=0;i<8;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(fullscreen_display && fbdev_session_retained() && session_returns==entering);
    assert(!display_fullscreen_end());
    session_fixture();assert(!display_fullscreen_begin(0x13));
    session_return_error=-ENOMEM;
    assert(display_fullscreen_end()==-ENOMEM);
    dos_owner=true;
    unsigned before=session_returns;
    for(unsigned i=0;i<5;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(fullscreen_display && session_returns==before); /* still the VM's display */
    dos_owner=false;session_return_error=0;
    g_ticks+=5000;display_watchdog_poll();
    assert(!fullscreen_display && !changing && !suspended && acceleration==&session_ops);
    assert(!fbdev_session_retained() && fbdev_get()->present);

    for(unsigned firmware=0;firmware<2;firmware++) {
        session_fixture();assert(!display_fullscreen_begin(0x13));
        session_return_error=-EIO;fs_end_failure=firmware!=0;
        assert(display_fullscreen_end()==-EIO);
        for(unsigned i=0;i<6 && fullscreen_display;i++) {g_ticks+=5000;display_watchdog_poll();}
        assert(!fullscreen_display && !changing && !suspended && !fbdev_session_retained());
        assert(fbdev_get()->present && !acceleration && accel_stops==1);
        assert(fbdev_console_begin());fbdev_console_end();
    }
    puts("r1 finding 1: production watchdog respects DOS ownership, retries retained return and abandons permanent native/firmware failures to a drawable desktop PASS");
}
static void partial_park(void)
{
    session_fixture();gen_t old=device.generation;
    session_leave_error=-EINPROGRESS;
    assert(display_fullscreen_begin(0x13)!=0);
    assert(!changing && !fullscreen_display && !suspended && !fbdev_session_retained());
    assert(acceleration==&session_ops && accel_ports_owned && session_returns==1 && device.generation==old && !switches);
    puts("r1 finding 2: partial LeaveVT is recorded, front withdrawn, EnterVT rolls back the unchanged generation without firmware PASS");
}
static void quiesce_before_park(void)
{
    session_fixture();drawing=CONSOLE_BUSY;
    assert(display_fullscreen_begin(0x13)==-EBUSY);
    assert(!session_leaves && !session_returns && !fbdev_session_retained() && acceleration==&session_ops);
    assert(device.present && device.mapped && !changing && !suspended && !fullscreen_display);
    drawing=0;
    assert(!display_fullscreen_begin(0x13) && !display_fullscreen_end());
    puts("r1 finding 4: busy console refuses before park; the front and presentation remain live and retry succeeds PASS");
}
static int refused_stop(void *ctx)
{ assert(ctx==&accel_ports_owned);accel_stops++;return -EIO; }
/* The desktop's F5 (apps/desktop/input.c) as the kernel receives it. */
static int f5_retry(struct ciuki_display_recovery *out)
{
    struct ciuki_display_recovery q={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(q)};
    memcpy(user+16,&q,8);
    current=&desktop;
    struct trap_frame t={.ebx=CIUKI_DISPLAY_RECOVERY_RETRY,.ecx=16};
    int e=display_syscall(&t);
    if (!e && out) memcpy(out,user+16,sizeof(*out));
    return e;
}
static void bounded_abandon(void)
{
    session_fixture();struct accel_ops unsafe=session_ops;unsafe.stop=refused_stop;
    acceleration=&unsafe;
    assert(!display_fullscreen_begin(0x13));session_return_error=-EIO;accel_safe=false;
    unsigned records=abandon_records,logs=log_requests;
    assert(display_fullscreen_end()==-EIO);
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(fullscreen_display && fbdev_session_retained() && changing && suspended);
    assert(accel_stops==FULLSCREEN_ABANDON_ATTEMPTS && abandon_records==records+1 && log_requests>logs);
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED && recovery.error==-EIO);
    unsigned returns=session_returns;
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(accel_stops==FULLSCREEN_ABANDON_ATTEMPTS && session_returns==returns && abandon_records==records+1);
    accel_safe=true;session_return_error=0;
    dos_owner=true;assert(recover_mode(device.mode_id,false)==-EBUSY && fullscreen_display);
    /* fx-chromerec Part 7 (review r4 finding 3): the production request,
     * the desktop's F5 (CIUKI_DISPLAY_RECOVERY_RETRY), while the DOS
     * session's present lease is active. The VM still owning the display
     * keeps the ordinary refusal; once it does not, F5 returns and the
     * record is NORMAL again. */
    delegated_test=true;
    assert(f5_retry(NULL)==-EBUSY && fullscreen_display && recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED);
    dos_owner=false;
    struct ciuki_display_recovery q;
    assert(!f5_retry(&q) && !fullscreen_display && !fbdev_session_retained());
    assert(q.state==CIUKI_DISPLAY_RECOVERY_NORMAL && !q.error && recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL);
    delegated_test=false;
    assert(fbdev_console_begin());fbdev_console_end();
    puts("r2 finding 4: abandon refusals capped, durable BLOCKED quarantine record, explicit retry succeeds PASS");
    puts("chromerec r4 finding 3: the desktop's F5 through display_syscall returns the held DOS session and records NORMAL PASS");
}
/* fx-chromerec Part 7 (review r4 finding 3): an F5 that fails again re-arms
 * the bounded automatic retries; the watchdog's later successful retained
 * return records NORMAL. */
static void explicit_retry_watchdog(void)
{
    session_fixture();struct accel_ops unsafe=session_ops;unsafe.stop=refused_stop;
    acceleration=&unsafe;
    assert(!display_fullscreen_begin(0x13));session_return_error=-EIO;accel_safe=false;
    assert(display_fullscreen_end()==-EIO);
    for(unsigned i=0;i<200;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED && fullscreen_display);
    delegated_test=true;
    unsigned stops=accel_stops;
    assert(f5_retry(NULL)==-EIO && fullscreen_display && accel_stops==stops+1);
    assert(recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED && fullscreen_abandon_failures==1);
    accel_safe=true;session_return_error=0;
    for(unsigned i=0;i<20 && fullscreen_display;i++) { g_ticks+=5000;display_watchdog_poll(); }
    assert(!fullscreen_display && !fbdev_session_retained() && recovery.state==CIUKI_DISPLAY_RECOVERY_NORMAL);
    delegated_test=false;
    assert(fbdev_console_begin());fbdev_console_end();
    puts("chromerec r4 finding 3: a failed F5 re-arms the watchdog; its successful retained return records NORMAL PASS");
}
static int transient_stop_error;
static int transient_stop(void *ctx)
{ return transient_stop_error ? (accel_stops++,transient_stop_error) : retained_stop(ctx); }
static void transient_abandon(void)
{
    const int errors[]={-EBUSY,-EAGAIN,-EINTR};
    for(unsigned k=0;k<ARRAY_SIZE(errors);k++) {
        session_fixture();struct accel_ops ops=session_ops;ops.stop=transient_stop;acceleration=&ops;
        assert(!display_fullscreen_begin(0x13));session_return_error=-EIO;transient_stop_error=errors[k];
        unsigned records=abandon_records;
        assert(display_fullscreen_end()==-EIO);
        for(unsigned i=0;i<200;i++) {g_ticks+=5000;display_watchdog_poll();}
        assert(fullscreen_display && changing && suspended && fbdev_session_retained());
        assert(accel_stops>100 && !fullscreen_abandon_failures && abandon_records==records);
        unsigned before=accel_stops;transient_stop_error=0;
        for(unsigned i=0;i<200 && fullscreen_display;i++) {g_ticks+=5000;display_watchdog_poll();}
        assert(accel_stops==before+1 && !fullscreen_display && !changing && !suspended && !fbdev_session_retained());
        assert(fbdev_console_begin());fbdev_console_end();
    }
    puts("r3 probe A: transient abandon keeps capped-backoff retries beyond 200 polls; later stop succeeds and desktop draws PASS");
}
static int failed_live(void *ctx) { assert(ctx==&accel_ports_owned);return -EIO; }
static void failed_recovery_cpu(void)
{
    session_fixture();struct accel_ops failed=session_ops;failed.recover_live=failed_live;acceleration=&failed;
    assert(!recover_mode(device.mode_id,false));
    assert(!acceleration && contained_acceleration==&failed && !changing && !switching && device.present);
    assert(fbdev_console_begin());fbdev_console_end();
    uint32_t rgb=0x00123456;struct fb_surface frame={&rgb,1,1,4,4};struct fb_rect rect={0,0,1,1};
    assert(!fbdev_present(&frame,&rect));
    assert(device.mapped[0]==0x56 && device.mapped[2]==0x12);
    assert(!display_fullscreen_begin(0x13) && !fbdev_session_retained());
    assert(!session_leaves && accel_stops==1 && !contained_acceleration);
    assert(!display_fullscreen_end() && device.present && !changing && !suspended);
    session_fixture();failed.stop=stop_accel;acceleration=&failed;
    adapter=&reset_driver;accel_safe=false;accel_stop_error=-EIO;suspended=true;
    assert(!recover_mode(device.mode_id,false));
    assert(hardware_reset_calls==1 && device.present && fbdev_cpu_ready() && !changing && !switching);
    suspended=false;
    puts("r1 finding 3: failed live certificate withdraws acceleration, keeps the contained lifetime, console and CPU desktop present succeed PASS");
}
int main(int argc,char **argv)
{
    assert(!fbdev_buffers_reserve());
    if(argc==2) {
        if(!strcmp(argv[1],"retry"))watchdog_return();
        else if(!strcmp(argv[1],"partial"))partial_park();
        else if(!strcmp(argv[1],"quiesce"))quiesce_before_park();
        else if(!strcmp(argv[1],"cpu"))failed_recovery_cpu();
        else if(!strcmp(argv[1],"bounded"))bounded_abandon();
        else if(!strcmp(argv[1],"transient"))transient_abandon();
        else if(!strcmp(argv[1],"explicit"))explicit_retry_watchdog();
        else assert(0);
        free(aperture);free(window);free(firmware_window);return 0;
    }
    bounded_abandon();transient_abandon();explicit_retry_watchdog();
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
    watchdog_return();partial_park();quiesce_before_park();failed_recovery_cpu();
    free(aperture);free(window);free(firmware_window);
    puts("Common retained DOS session: reserve/park refusal, VGA handback, firmware failure without fallback, new lease, failed remap retention, retry without new firmware/generation and repeated restore PASS");
    return 0;
}
