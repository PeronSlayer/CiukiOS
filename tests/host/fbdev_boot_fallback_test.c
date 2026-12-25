/* fx-vmvbe: the production framebuffer transaction after a text handoff.
 * BIOS transport is covered separately by v86_test and edid_loader_test.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_MAPPING_FIXTURE_CUSTOM
#define main fbdev_fixture_main
#include "fbdev_test.c"
#undef main
#include "vmvbe_fixture.h"

static unsigned switches, text_restores, console_changes, reserves;
static unsigned console_revokes, reserved_capacity;
static bool fail_reserve_after_set;
static uint16_t switched[16];
static unsigned failure;
static uint8_t window_token;
void *vmm_reserve_mmio(uint32_t capacity)
{
    CHECK(capacity>=1024*768*4 && capacity<=8u<<20);
    reserves++; reserved_capacity=capacity;
    return failure==3 || (fail_reserve_after_set && switches) ? 0 : &window_token;
}
void *vmm_replace_framebuffer(void *p,uint32_t capacity,uint32_t phys,uint32_t bytes)
{ CHECK(p==&window_token && capacity>=bytes && phys==0xe0000000u); return failure==8 ? 0 : fake_lfb; }
void console_framebuffer_changed(const struct fb_device *d)
{ CHECK(d->present && !d->windowed && d->mapped==fake_lfb); console_changes++; }
void console_framebuffer_revoke(void) { console_revokes++; }
int biosvm_video_prepare(void) { return failure==4 ? -EBUSY : 0; }
int biosvm_video_text(void) { CHECK(changing);text_restores++;return 0; }
int biosvm_video_switch(uint16_t id,uint8_t info[256])
{
    CHECK(fbdev_firmware_ready() && !locks && switches<16);
    switched[switches++]=id;
    if (failure==5 || (failure==1 && id==0x144)) return -EIO;
    vbox_mode_info(id,info);
    for (unsigned i=0;i<g_boot.display.mode_count;i++)
        if (g_boot.display.modes[i].id==id) vbox_put16(info+16,g_boot.display.modes[i].pitch);
    if (failure==2 && id==0x144) info[32]=8; /* live answer has overlapping masks */
    if ((failure==9 && id==0x144) || failure==10) info[32]=8;
    if (failure==6) info[43]=0; /* LFB aliases RAM/the kernel */
    return 0;
}
static void machine(void)
{
    memset(&g_boot,0,sizeof(g_boot));memset(&device,0,sizeof(device));
    initialized=changing=false;acceleration=0;change_window=0;change_capacity=0;
    device.handle=-1;switches=text_restores=console_changes=reserves=0;
    console_revokes=reserved_capacity=0;fail_reserve_after_set=false;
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
static void inventory_aperture(void)
{
    failure=0;machine();
    /* A larger permitted mode is not one of the default recovery choices. */
    g_boot.display.modes[g_boot.display.mode_count++]=
        (struct ciuki_boot_display_mode){0x147,1600,1200,32,6400,1,8};
    CHECK(!fbdev_init() && !fbdev_windowed_start() && device.mode_id==0x144);
    CHECK(reserves==1 && reserved_capacity==PAGE_ALIGN_UP(6400u*1200+PAGE_SIZE));
    CHECK(change_capacity==reserved_capacity && !display_native_capacity);
    /* Exercise the actual later mode transaction on this firmware-only adapter. */
    uint8_t info[256];struct fb_device next;
    CHECK(!fbdev_change_begin() && changing && !device.present && console_revokes==1);
    CHECK(!biosvm_video_switch(0x147,info) && !fbdev_mode_decode(0x147,info,&next));
    CHECK(!fbdev_change_commit(&next));
    fbdev_change_end();
    CHECK(device.present && device.mode_id==0x147 && device.size==6400u*1200);
    CHECK(reserves==1 && console_changes==2 && !changing && !locks);
}
static void padded_retry(void)
{
    for (failure=9;failure<=10;failure++) {
        machine();
        /* First set succeeds but live masks reject it. A later lower-depth
         * mode has larger padded scanlines; no allocator can be called now. */
        g_boot.display.modes[1].pitch=8192;
        fail_reserve_after_set=true;
        CHECK(!fbdev_init());
        int e=fbdev_windowed_start();
        CHECK(reserves==1 && reserved_capacity==PAGE_ALIGN_UP(8192u*768+PAGE_SIZE));
        CHECK(switched[0]==0x144 && switched[1]==0x118 && !changing && !locks);
        if (failure==9) {
            CHECK(!e && switches==2 && device.present && device.mode_id==0x118 && device.pitch==8192);
            CHECK(console_changes==1 && !text_restores && !(g_boot.flags&CBI_F_TEXT_MODE));
        } else {
            CHECK(e==-EINVAL && switches==4 && !device.present && !console_changes);
            CHECK(text_restores==1 && (g_boot.flags&CBI_F_TEXT_MODE));
        }
    }
    /* Reservation failure happens before prepare/set and leaves VGA intact. */
    failure=3;machine();g_boot.display.modes[1].pitch=8192;
    CHECK(!fbdev_init() && fbdev_windowed_start()==-ENOMEM);
    CHECK(reserves==1 && !switches && !text_restores && !console_changes && !device.present);
    CHECK((g_boot.flags&CBI_F_TEXT_MODE) && !changing && !locks);
}
static void named_mode(void)
{
    static const struct { const char *options; uint16_t expected; } cases[]={
        {"mode=0x0143",0x143}, {"serial=0\r\nmode=0x0143\naccel=0",0x143},
        {"mode=0x0145",0x145}, {"mode=0x014C",0x14c},
        {"mode=0x0143 mode=0x0144",0x144}, {"mode=0x0144 mode=0x0143",0x143},
        {"mode=0x0199",0x144}, {"mode=0x0143x",0x144}, {"xmode=0x0143",0x144},
        {"mode=0x143",0x144}, {"mode=0x014g",0x144}, {"mode=0x4143",0x144},
        {"mode=0x0143\t",0x144}, {"mode=0x0119",0x144}
    };
    failure=0;
    for (unsigned i=0;i<ARRAY_SIZE(cases);i++) {
        machine();strcpy(g_boot.options,cases[i].options);
        g_boot.display.modes[g_boot.display.mode_count++]=
            (struct ciuki_boot_display_mode){0x145,1280,1024,32,5120,1,8};
        g_boot.display.modes[g_boot.display.mode_count++]=
            (struct ciuki_boot_display_mode){0x14c,1152,864,32,4608,1,8};
        g_boot.display.modes[g_boot.display.mode_count++]=
            (struct ciuki_boot_display_mode){0x119,1280,1024,15,2560,1,5};
        CHECK(!fbdev_init() && !fbdev_windowed_start());
        CHECK(switches==1 && switched[0]==cases[i].expected && device.mode_id==cases[i].expected);
        CHECK(console_changes==1 && !text_restores && !changing && !locks);
    }
    /* A failed named candidate is tried once, followed by default ranking. */
    failure=1;machine();strcpy(g_boot.options,"mode=0x0144");
    CHECK(!fbdev_init() && !fbdev_windowed_start() && device.mode_id==0x118);
    CHECK(switches==2 && switched[0]==0x144 && switched[1]==0x118);
    failure=0;machine();memset(g_boot.options,' ',sizeof(g_boot.options));
    memcpy(g_boot.options+sizeof(g_boot.options)-11,"mode=0x0143",11);
    CHECK(!fbdev_init() && !fbdev_windowed_start() && device.mode_id==0x143);
    machine();strcpy(g_boot.options,"mode=0x0143");g_boot.flags|=CBI_F_SAFE_MODE;
    CHECK(!fbdev_init() && !fbdev_windowed_start() && !switches && !reserves && !console_changes);
}
int main(void)
{
    fake_lfb=malloc(8u<<20);CHECK(fake_lfb);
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
    inventory_aperture();
    padded_retry();
    named_mode();
    free(fake_lfb);
    printf("fx-vmvbe framebuffer text-to-linear startup: %s (%u failures)\n",failures ? "FAIL" : "PASS",failures);
    return failures ? 1 : 0;
}
