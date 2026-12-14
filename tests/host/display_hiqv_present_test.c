/* Complete common presenter -> actual HiQV adapter/engine, XR09.0 clear.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_RESIDENT_MAIN common_resident_fixture_main
#include "display_resident_test.c"
const struct accel_ops *hlaccel_hiqv_adapter(uint8_t **);
void hlaccel_hiqv_pixels(uint16_t);
int main(void)
{
    lease_extra=0;
    lease_mode(0x111,(struct ciuki_present_surface){640,480,1280,640*480*2,CIUKI_PRESENT_RGB565},1);
    /* The independent family model qualifies a 64x48 mode. The transport
     * retains the granted token/generation and uses that native layout. */
    uint8_t *mapped=device.mapped;
    /* fx-integ13v: crop the visible layout, retaining the leased MMIO extent.
     * A fabricated smaller size disagrees with the live registry claim and
     * makes the return-mode pre-clear try to claim an overlapping extension. */
    device.width=64;device.height=48;device.pitch=144;
    layout=(struct ciuki_present_surface){64,48,128,128*48,CIUKI_PRESENT_RGB565};
    acceleration=hlaccel_hiqv_adapter(&device.mapped);
    uint32_t id=r_create(CIUKI_PRESENT2D_PRIMARY,64,48);
    assert(resident_find(id)->row>=48); /* actual adapter publishes owned offscreen rows */
    struct ciuki_present2d q={.size=sizeof(q),.operation=CIUKI_PRESENT2D_FILL,.id=id,
        .width=64,.height=48,.colour=0x5a39};
    assert(!r_call(&q));q.operation=CIUKI_PRESENT2D_SHOW;
    assert(!r_call(&q) && !scanout_row && !strcmp(record.path,"resident"));
    hlaccel_hiqv_pixels(0x5a39);
    assert(!acceleration->flip);
    unlease();acceleration=NULL;device.mapped=mapped;
    free(expected);free(aperture);free(window);free(firmware_window);
    puts("PASS HiQV XR09.0 clear: real adapter CREATE/FILL/SHOW, accelerated blit primary, all visible pixels correct");
    return 0;
}
