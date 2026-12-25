/* fx-vesaddx: production fbdev on an adapter without a linear frame buffer.
 * The firmware-video service is a model that records what fbdev asks for;
 * the driver and BIOS side are covered by vesa_ddx_test.c and v86_test.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main fbdev_fixture_main
#include "fbdev_test.c"
#undef main

static uint8_t *shadow;
static uint32_t shadow_capacity;
static unsigned switches, syncs, revokes, console_changes, console_revokes;
static uint16_t switched_mode;
static int switch_error;
static const uint8_t *synced_surface;
static uint32_t synced_bytes;
static bool console_shadow;
void console_framebuffer_changed(const struct fb_device *d) { console_changes++; console_shadow = d->windowed; }
void console_framebuffer_revoke(void) { console_revokes++; }
int biosvm_video_prepare(void) { return 0; }
static void put(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
/* VBE 01h of a windowed packed mode, as the VESA driver returns it. */
static void window_info(const struct ciuki_boot_display_mode *m, uint8_t info[256])
{
    memset(info, 0, 256);
    info[0] = 0x1b; info[2] = 7; put(info + 4, 64); put(info + 6, 64); put(info + 8, 0xa000);
    put(info + 16, m->pitch); put(info + 18, m->width); put(info + 20, m->height);
    info[24] = 1; info[25] = (uint8_t)m->bpp; info[27] = m->bpp == 8 ? 4 : 6;
    if (m->bpp == 16) { info[31] = 5; info[32] = 11; info[33] = 6; info[34] = 5; info[35] = 5; }
}
int biosvm_video_switch(uint16_t mode, uint8_t info[256])
{
    CHECK(fbdev_firmware_ready() && !locks);
    switches++; switched_mode = mode;
    if (switch_error) return switch_error;
    for (unsigned i = 0; i < g_boot.display.mode_count; i++)
        if (g_boot.display.modes[i].id == mode) { window_info(&g_boot.display.modes[i], info); return 0; }
    return -EINVAL;
}
int biosvm_video_window_sync(const void *surface, uint32_t bytes, uint32_t *written)
{
    CHECK(fbdev_firmware_ready() && !locks);
    syncs++; synced_surface = surface; synced_bytes = bytes;
    if (written) *written = bytes;
    return 0;
}
uint8_t *fbdev_window_alloc(uint32_t bytes, uint32_t *phys, uint32_t *capacity)
{
    shadow_capacity = (bytes + 4095u) & ~4095u;
    shadow = calloc(1, shadow_capacity);
    *phys = 0x00800000u; *capacity = shadow_capacity;
    return shadow;
}
static void machine(void)
{
    memset(&g_boot, 0, sizeof(g_boot));
    memset(&device, 0, sizeof(device));
    initialized = changing = false; acceleration = 0;
    free(shadow); shadow = 0;
    window_phys = window_bytes = 0; window_base = 0; window_task = 0;
    windowed_fixture = true; switches = syncs = console_changes = 0; switch_error = 0;
    fail_window_worker = false; window_worker_starts = 0;
    g_boot.flags = CBI_F_VBE_CTRL_VALID | CBI_F_TEXT_MODE;
    g_boot.vbe_ctrl[5] = 2;
    g_boot.display.vram_bytes = 1u << 20;
    static const struct ciuki_boot_display_mode modes[] = {
        {0x101, 640, 480, 8, 640, 0, 0}, {0x103, 800, 600, 8, 800, 0, 0}, {0x105, 1024, 768, 8, 1024, 0, 0},
        {0x111, 640, 480, 16, 1280, 0, 0}, {0x114, 800, 600, 16, 1600, 0, 0}};
    memcpy(g_boot.display.modes, modes, sizeof(modes));
    g_boot.display.mode_count = 5;
    reservation = (struct resource){0};
}
int main(void)
{
    /* The loader left the text console: no frame buffer after fbdev_init. */
    machine();
    CHECK(!fbdev_init() && !fbdev_get()->present);
    CHECK(!fbdev_windowed_start());
    const struct fb_device *d = fbdev_get();
    /* 800x600 is the largest frame up to that size; 16 bits before 8. */
    CHECK(switches == 1 && switched_mode == 0x114 && d->present && d->windowed && d->mode_id == 0x114);
    CHECK(d->width == 800 && d->height == 600 && d->bpp == 16 && d->pitch == 1600 && d->size == 960000);
    CHECK(d->mapped == shadow && shadow_capacity >= 1024 * 768 && d->phys == 0x00800000u);
    CHECK(reservation.state == RS_ACTIVE && !strcmp(reservation.owner, "fbdev") && !changing && !locks);
    CHECK(console_changes == 1 && console_shadow && window_worker_starts == 1);
    CHECK(g_boot.vbe_mode == 0x114 && g_boot.fb_width == 800 && g_boot.fb_height == 600 && g_boot.fb_bpp == 16);
    CHECK(!map_calls && fbdev_firmware_ready()); /* no device mapping; presentation is firmware video at any time */
    /* The presenter draws into the shadow like into a linear frame buffer. */
    static uint32_t pixels[4 * 4];
    for (unsigned i = 0; i < 16; i++) pixels[i] = 0x00ff8040;
    struct fb_surface surface = {pixels, 4, 4, 16, sizeof(pixels)};
    struct fb_rect at = {10, 20, 4, 4};
    CHECK(!fbdev_present(&surface, &at));
    uint16_t pixel; memcpy(&pixel, shadow + 20 * 1600 + 10 * 2, 2);
    CHECK(pixel == (uint16_t)((0xff >> 3) << 11 | (0x80 >> 2) << 5 | (0x40 >> 3)));
    /* One round of the window task presents the whole shadow frame. */
    CHECK(!window_round() && syncs == 1 && synced_surface == shadow && synced_bytes == 960000);
    /* A mode change keeps the shadow, revokes no device window and commits
     * the new windowed layout. */
    uint8_t info[256];
    struct fb_device next;
    CHECK(!fbdev_change_begin() && changing && !fbdev_get()->present);
    CHECK(window_round() == -ENODEV && syncs == 1); /* nothing is presented inside a change */
    CHECK(!biosvm_video_switch(0x103, info) && !fbdev_mode_decode(0x103, info, &next));
    CHECK(next.windowed && next.phys == 0x00800000u && next.pitch == 800 && next.bpp == 8 && next.red_size == 3);
    CHECK(!fbdev_change_commit(&next));
    fbdev_change_clear();
    fbdev_change_end();
    d = fbdev_get();
    CHECK(d->present && d->windowed && d->mapped == shadow && d->mode_id == 0x103 && console_changes == 2);
    CHECK(!window_round() && synced_bytes == 480000);
    /* A layout the window cannot carry, or one larger than the shadow. */
    window_info(&g_boot.display.modes[1], info); info[9] = 0xb0;
    CHECK(fbdev_mode_decode(0x103, info, &next) == -EINVAL);
    window_info(&g_boot.display.modes[1], info); info[0] |= 0x40;
    CHECK(fbdev_mode_decode(0x103, info, &next) == -EINVAL);
    window_info(&g_boot.display.modes[1], info); info[2] = 3;
    CHECK(fbdev_mode_decode(0x103, info, &next) == -EINVAL);
    window_info(&g_boot.display.modes[1], info); put(info+6,128);
    CHECK(fbdev_mode_decode(0x103, info, &next) == -EINVAL);
    window_info(&g_boot.display.modes[1], info); put(info + 16, 2048); put(info + 20, 2048);
    CHECK(fbdev_mode_decode(0x103, info, &next) == -EINVAL);
    /* Only modes above 800x600: the smallest one. */
    machine();
    g_boot.display.modes[0] = (struct ciuki_boot_display_mode){0x105, 1024, 768, 8, 1024, 0, 0};
    g_boot.display.modes[1] = (struct ciuki_boot_display_mode){0x107, 1280, 1024, 8, 1280, 0, 0};
    g_boot.display.mode_count = 2; g_boot.display.vram_bytes = 2u << 20;
    CHECK(!fbdev_init() && !fbdev_windowed_start() && switched_mode == 0x105 && fbdev_get()->windowed);
    /* A failed mode set leaves the text console. */
    machine(); switch_error = -EBUSY;
    CHECK(!fbdev_init() && fbdev_windowed_start() == -EBUSY && !fbdev_get()->present && !changing && !window_worker.id);
    /* The already sleeping service is reused on a successful retry. */
    CHECK(window_task && window_worker_starts == 1);
    switch_error = 0;
    CHECK(!fbdev_windowed_start() && fbdev_get()->present && window_worker_starts == 1);
    /* No presenter worker means no mode set or graphical publication. */
    machine(); fail_window_worker = true;
    CHECK(!fbdev_init() && fbdev_windowed_start() == -ENOMEM);
    CHECK(!switches && !console_changes && !window_worker_starts && !window_task &&
          !fbdev_get()->present && !changing && !locks && (g_boot.flags & CBI_F_TEXT_MODE));
    fail_window_worker = false;
    CHECK(!fbdev_windowed_start() && fbdev_get()->present && window_worker_starts == 1);
    /* Safe mode, ineligible linear geometry and no inventory never start it.
     * Eligible LFB recovery is exercised by fbdev_boot_fallback_test.c. */
    machine(); g_boot.flags |= CBI_F_SAFE_MODE;
    CHECK(!fbdev_init() && !fbdev_windowed_start() && !switches);
    machine(); for (unsigned i = 0; i < 5; i++) {
        g_boot.display.modes[i].linear = 1; g_boot.display.modes[i].width = 320;
    }
    CHECK(!fbdev_init() && !fbdev_windowed_start() && !switches && !fbdev_get()->present);
    machine(); g_boot.display.mode_count = 0;
    CHECK(!fbdev_init() && !fbdev_windowed_start() && !switches);
    (void)revokes; (void)console_revokes;
    free(shadow);
    printf("fbdev windowed frame buffer: %s (%u failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
