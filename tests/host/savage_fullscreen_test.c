/* Upstream lifecycle under the production lease and consumer policy. */
#include "savage_fullscreen_fixture.inc"
static unsigned owner_calls;
static int owner_error;
int savage3d_owner_stop(struct savage2d *s)
{CHECK(s==&engine && s->cpu_safe && !s->event_pending);owner_calls++;return owner_error;}
static void start(void)
{
    boot_fixture_accel(false);m.async_parser=m.exact_clock=true;m.status_value=0x07e00000;
    fbdev_accel_schedule(&settings_vfs);run_accel_init();
    CHECK(acceleration==&engine.ops && engine.active && engine.cpu_safe && engine.mmio_saved);
    assert(acceleration);owner_calls=0;owner_error=0;
}
int main(void)
{
    for(unsigned cycle=0;cycle<3;cycle++){
        start();struct fb_rect r={16,16,1,1};CHECK(!fbdev_fill(&r,0x123456));
        engine.cpu_safe=false;m.busy=3;
        CHECK(!acceleration->stop(acceleration->ctx) && owner_calls==1 && engine.cpu_safe);
        CHECK(!engine.ddx && !engine.mmio_saved && !engine.active);
        for(unsigned i=1;i<=4;i++)CHECK(binding_resources[i].state==RS_RELEASED);
        finish();
    }
    start();owner_error=-EBUSY;unsigned writes=m.engine_writes;
    CHECK(acceleration->stop(acceleration->ctx)==-EBUSY && owner_calls==1);
    CHECK(m.engine_writes==writes && engine.active && engine.mmio_saved);
    CHECK(binding_resources[1].state==RS_ACTIVE && binding_resources[2].state==RS_ACTIVE);
    owner_error=0;CHECK(!acceleration->stop(acceleration->ctx));finish();
    start();m.stuck=true;engine.cpu_safe=false;
    CHECK(acceleration->stop(acceleration->ctx)<0 && !owner_calls && engine.quarantined && !engine.cpu_safe);
    CHECK(engine.ddx && engine.mmio_saved && registers && port_claim>=0 && reg_claim>=0);
    CHECK(m.reset_set_us>=10000 && m.reset_clear_us>=10000);finish();
    puts("Savage fullscreen stop: repeated upstream VT restore, idle-before-consumer, refused-consumer preservation, failed-reset lease retention PASS");
    return failures?1:0;
}
