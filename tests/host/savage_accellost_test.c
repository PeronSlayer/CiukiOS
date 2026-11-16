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
