/* Faulted DDXs retain ownership until their snapshot can be restored. */
#include "savage_fullscreen_fixture.inc"
static int owner_error;
int savage3d_owner_stop(struct savage2d *s){CHECK(s->cpu_safe && !s->event_pending);return owner_error;}
static void start(void)
{
    boot_fixture_accel(false);m.async_parser=m.exact_clock=true;m.status_value=0x07e00000;
    fbdev_accel_schedule(&settings_vfs);run_accel_init();assert(acceleration);
    owner_error=0;
}
int main(void)
{
    /* No change_begin/end, mode switch or restart: the normal record
     * worker schedules production recovery after the upstream GE reset. */
    start(); m.stuck=m.clear_on_reset=true; engine.cpu_safe=false;
    engine.reason="event_timeout";
    CHECK(render3d_hang(&engine)==-EIO && engine.quarantined && engine.cpu_safe &&
        engine.reset3d_done && !engine.reset3d_error && m.reset_phase==2 &&
        !strcmp(engine.reset3d_step,"upstream_ge_cr66"));
    uint32_t generation=device.generation;
    savage2d_record();
    CHECK(accel_queued && accel_marker_request==ACCEL_MARKER_BEGIN && recoveries==1);
    activation_marker_commits=marker_commits+1;
    marker_thread_step(); marker_thread_step(); marker_thread_step();
    CHECK(acceleration && engine.active && !engine.quarantined && device.generation==generation &&
        acceleration->capabilities(acceleration->ctx) && !accel_queued &&
        log_matches("recovery result=ready self_test=passed requires_mode_change=0"));
    struct fb_rect r={1,1,2,2};
    struct ciuki_accel_request query=request(CIUKI_ACCEL_QUERY);
    CHECK(fbdev_accel_request(&query)&1u);
    unsigned packets=m.packets;
    CHECK(!fbdev_fill(&r,0x123456) && m.packets>packets);
    savage2d_record();
    CHECK(log_matches("recovery result=drawing accelerated=1"));
    CHECK(m.us<2000000u && log_matches("reset3d applied=1 error=0 step=upstream_ge_cr66 cr66="));
    finish();
    start();struct accel_cursor c={.mask={0x80000000},.image={0x80000000},.foreground=0xffffff};
    CHECK(!acceleration->cursor_set(&engine,&c) && !acceleration->cursor_show(&engine,true));
    savage2d_render3d_fault(&engine,true);
    CHECK(engine.quarantined && !(m.cr[0x45]&1) && engine.cpu_safe);
    CHECK(!runtime_stop(&engine) && !engine.ddx && !engine.mmio_saved);
    const char *why=NULL;CHECK(savage2d_recoverable("render3d_fault",&why));
    CHECK(!savage2d_recover(&why) && recoveries==1 && !engine.quarantined);
    finish();
    start();savage2d_render3d_fault(&engine,false);
    CHECK(engine.fault_owed && engine.quarantined);
    owed_fault(&engine);CHECK(!engine.fault_owed && engine.cpu_safe && !(m.cr[0x45]&1));
    CHECK(!runtime_stop(&engine));finish();
    start();m.stuck=true;engine.cpu_safe=false;
    CHECK(runtime_stop(&engine)<0 && engine.mmio_saved && engine.ddx && !engine.cpu_safe);
    CHECK(!savage2d_recoverable("render3d_fault",&why));
    CHECK(registers && reg_claim>=0 && port_claim>=0);finish();
    /* ScreenInit failure keeps the existing scanout and software renderer. */
    boot_fixture_accel(false);m.dead=true;fbdev_accel_schedule(&settings_vfs);run_accel_init();
    CHECK(device.present && device.mapped && log_matches("upstream_screen_init"));
    finish();
    puts("Savage faults: cursor ownership, deferred hide, bounded recovery, unsafe snapshot retention and boot software fallback PASS");return failures?1:0;
}
