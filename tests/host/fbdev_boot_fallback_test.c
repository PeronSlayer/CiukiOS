/* fx-vmvbe: the production framebuffer transaction after a text handoff.
 * BIOS transport is covered separately by v86_test and edid_loader_test.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_MAPPING_FIXTURE_CUSTOM
#define main fbdev_fixture_main
#include "fbdev_test.c"
#undef main
#include "vmvbe_fixture.h"

static unsigned switches, text_restores, console_changes, reserves;
static uint16_t switched[16];
static unsigned failure;
static uint8_t window_token;
void *vmm_reserve_mmio(uint32_t capacity)
{ CHECK(capacity>=1024*768*4 && capacity<=4u<<20); reserves++; return failure==3 ? 0 : &window_token; }
void *vmm_replace_framebuffer(void *p,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ CHECK(p==&window_token && capacity>=bytes && phys==0xe0000000u); return failure==8 ? 0 : fake_lfb; }
void console_framebuffer_changed(const struct fb_device *d)
{ CHECK(d->present && !d->windowed && d->mapped==fake_lfb); console_changes++; }
int biosvm_video_prepare(void) { return failure==4 ? -EBUSY : 0; }
int biosvm_video_text(void) { CHECK(changing);text_restores++;return 0; }
int biosvm_video_switch(uint16_t id,uint8_t info[256])
{
    CHECK(fbdev_firmware_ready() && !locks && switches<16);
    switched[switches++]=id;
    if (failure==5 || (failure==1 && id==0x144)) return -EIO;
    vbox_mode_info(id,info);
    if (failure==2 && id==0x144) info[32]=8; /* live answer has overlapping masks */
    if (failure==6) info[43]=0; /* LFB aliases RAM/the kernel */
    return 0;
}
static void machine(void)
{
    memset(&g_boot,0,sizeof(g_boot));memset(&device,0,sizeof(device));
    initialized=changing=false;acceleration=0;change_window=0;change_capacity=0;
    device.handle=-1;switches=text_restores=console_changes=reserves=0;
    reservation=(struct resource){0};fail_activate=failure==7;
    windowed_fixture=true; /* enable this fixture's runtime registry model */
    g_boot.flags=CBI_F_TEXT_MODE|CBI_F_VBE_CTRL_VALID;
    g_boot.vbe_ctrl[5]=2;g_boot.vbe_ctrl[19]=2;
    g_boot.display.vbe_version=0x200;g_boot.display.vram_bytes=32u<<20;
    /* Deliberately shuffled, and more than a single viable mode. */
    static const struct ciuki_boot_display_mode modes[]={
        {0x143,800,600,32,3200,1,8}, {0x118,1024,768,24,3072,1,8},
        {0x144,1024,768,32,4096,1,8}, {0x142,640,480,32,2560,1,8}};
    memcpy(g_boot.display.modes,modes,sizeof(modes));g_boot.display.mode_count=ARRAY_SIZE(modes);
}
int main(void)
{
    fake_lfb=malloc(4u<<20);CHECK(fake_lfb);
    for (failure=0;failure<=8;failure++) {
        machine();CHECK(!fbdev_init() && !fbdev_get()->present);
        int e=fbdev_windowed_start();
        if (failure>=3) {
            CHECK(e<0 && !device.present && !console_changes && !changing && !locks);
            CHECK(g_boot.flags&CBI_F_TEXT_MODE);
            CHECK(switches==(failure==3 || failure==4 ? 0u : failure>=7 ? 1u : 4u));
            CHECK(text_restores==(failure>=5 ? 1u : 0u));
            if (failure>=7) CHECK(reservation.state==RS_QUARANTINED);
        } else {
            uint16_t expected=failure ? 0x118 : 0x144;
            CHECK(!e && device.present && !device.windowed && device.mode_id==expected);
            CHECK(switched[0]==0x144 && switches==(failure ? 2u : 1u));
            CHECK(!failure || switched[1]==0x118); /* 1024x768x24 before 800x600x32 */
            CHECK(console_changes==1 && !changing && !locks && !(g_boot.flags&CBI_F_TEXT_MODE));
            CHECK(g_boot.vbe_mode==expected && g_boot.fb_phys==0xe0000000u && g_boot.fb_width==1024);
            CHECK(reservation.state==RS_ACTIVE && device.mapped==fake_lfb && !text_restores);
            CHECK(!fbdev_windowed_start() && switches==(failure ? 2u : 1u));
        }
    }
    failure=0;machine();g_boot.flags|=CBI_F_SAFE_MODE;
    CHECK(!fbdev_init() && !fbdev_windowed_start() && !switches && !reserves);
    machine();g_boot.display.mode_count=0;
    CHECK(!fbdev_init() && !fbdev_windowed_start() && !switches && !reserves);
    free(fake_lfb);
    printf("fx-vmvbe framebuffer text-to-linear startup: %s (%u failures)\n",failures ? "FAIL" : "PASS",failures);
    return failures ? 1 : 0;
}
