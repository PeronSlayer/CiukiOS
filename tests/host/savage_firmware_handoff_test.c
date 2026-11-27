/* The DDX restores the state it saved; no second handwritten firmware recipe. */
#include "savage_fullscreen_fixture.inc"
int savage3d_owner_stop(struct savage2d *s){CHECK(s->cpu_safe);return 0;}
int main(void)
{
    for(unsigned bpp=16;bpp<=32;bpp+=16){
        boot_fixture_mode(false,bpp);m.seq[0x54]=0x3a;m.seq[0x5b]=0x72;
        fbdev_accel_schedule(&settings_vfs);run_accel_init();assert(acceleration);
        CHECK(engine.ddx && engine.mmio_saved);
        struct fb_rect r={16,16,4,4};CHECK(!fbdev_fill(&r,0x123456));
        CHECK(!acceleration->stop(acceleration->ctx));acceleration=NULL;changing=true;
        CHECK(fbdev_firmware_ready() && !engine.ddx && !engine.mmio_saved);
        CHECK(m.seq[0x54]==0x3a && m.seq[0x5b]==0x72);
        CHECK(!registers && port_claim<0 && reg_claim<0);
        fbdev_change_clear();changing=false;finish();
    }
    puts("Savage firmware handoff: upstream saved mobile state, CPU proof and complete resource release, 16/32-bpp PASS");return failures?1:0;
}
