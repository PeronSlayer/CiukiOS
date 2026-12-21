/* Scoped native-front publication on production fbdev + real registry.
 * Provider storage/reservations are modeled here; real Radeon/TTM provider
 * evidence is in radeon_kms_ddx_libdrm_test.c. SPDX-License-Identifier: GPL-2.0-only */
#define FBDEV_APERTURE_MAIN unused_aperture_fixture_main
#include "fbdev_aperture_test.c"

static unsigned provider_calls, pixel_calls;
static bool provider_reserved, provider_mapped, skip_map, twice, swallow, close_failure;
static bool callback_quarantine, check_reentry;
static int before_error, after_error, pixel_error, cache_type;
static unsigned mapping_fault;
static uint64_t provider_physical;
static void *provider_pixels;
static gen_t publication;
static struct fb_device native_geometry;
static int pixels(void *, const struct fb_device *);
static int provider(void *ctx, fbdev_native_map_fn fn, void *arg)
{
    /* Continuation 19: an attached scanout (P1) is accessed outside a change. */
    CHECK(ctx == &publication && locks == 1 &&
          (fbdev_native_attached() ? device.present && !changing : changing && !device.present && !console_mapping));
    CHECK(native_front.busy && registry_mmio_view_valid(&native_front.view));
    CHECK(!provider_reserved && !provider_mapped);
    provider_calls++;
    if (before_error) return before_error;
    CHECK(registry_quiesce(token.handle, token.generation, stop_native) == -EBUSY && !proofs);
    CHECK(fbdev_native_references((uint32_t)(uintptr_t)provider, (uint32_t)(uintptr_t)provider + 1) >= 1);
    CHECK(fbdev_native_references((uint32_t)(uintptr_t)&publication, (uint32_t)(uintptr_t)&publication + 1) >= 1);
    if (check_reentry) {
        struct fb_device output = {.phys = 123};
        gen_t output_token = 42;
        CHECK(fbdev_native_publish(&token, &native_geometry, provider, ctx, &output_token) == -EBUSY && output_token == 42);
        CHECK(fbdev_native_snapshot(publication, &output) == -EBUSY && output.phys == 123);
        CHECK(fbdev_native_access(publication, pixels, ctx) == -EBUSY);
        CHECK(fbdev_native_withdraw(&token, publication) == -EBUSY);
        CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EBUSY);
        CHECK(fbdev_aperture_restore(&token, &confirmed_frame) == -EBUSY);
        struct fbdev_aperture_lease copy = empty_token;
        CHECK(fbdev_change_take_aperture(aperture_start, aperture_bytes, "native", &copy) == -EBUSY);
        CHECK(!memcmp(&copy, &empty_token, sizeof(copy)));
        CHECK(fbdev_change_begin() == -EBUSY);
        CHECK(fbdev_change_commit(&confirmed_frame) == -EBUSY);
        fbdev_change_end(); CHECK(changing && locks == 1 && !fbdev_firmware_ready());
    }
    provider_reserved = provider_mapped = true;
    unsigned drained = drains;
    unsigned called = pixel_calls;
    struct fb_device actual = native_geometry;
    actual.mapped = provider_pixels; actual.phys = (uint32_t)provider_physical;
    switch (mapping_fault) {
    case 1: actual.width--; break;
    case 2: actual.height--; break;
    case 3: actual.pitch += 4; break;
    case 4: actual.size--; break;
    case 5: actual.bpp = 16; break;
    case 6: actual.red_size--; break;
    case 7: actual.red_pos--; break;
    case 8: actual.green_size--; break;
    case 9: actual.green_pos--; break;
    case 10: actual.blue_size--; break;
    case 11: actual.blue_pos++; break;
    case 12: actual.rsvd_size--; break;
    case 13: actual.rsvd_pos--; break;
    case 14: actual.windowed = true; break;
    default: break;
    }
    int e = skip_map ? 0 : fn(arg, &actual, cache_type);
    if (twice) e = fn(arg, &actual, cache_type);
    if (pixel_calls != called) CHECK(drains > drained);
    provider_mapped = provider_reserved = false;
    if (close_failure) fbdev_registry_fixture_flags(0);
    return after_error ? after_error : swallow ? 0 : e;
}
static int pixels(void *ctx, const struct fb_device *frame)
{
    CHECK(ctx == &publication && locks == 1 && provider_reserved && provider_mapped && native_front.busy);
    CHECK(frame != &native_front.frame && frame->mapped == provider_pixels && frame->phys == provider_physical);
    CHECK(frame->present && frame->handle == token.handle && frame->generation == token.generation);
    CHECK(!device.present && !device.mapped && !console_mapping);
    pixel_calls++;
    struct fb_rect pixel = {1, 1, 1, 1};
    CHECK(!fbdev_fill_to(frame, &pixel, 0x123456));
    if (callback_quarantine) CHECK(!registry_quarantine(token.handle, token.generation));
    /* Neither mutation nor a stored pointer to this temporary descriptor
     * may edit the retained metadata. No pointer is retained by the test. */
    ((struct fb_device *)frame)->width = 0;
    ((struct fb_device *)frame)->mapped = NULL;
    return pixel_error;
}
static void native_parameters(void)
{
    memset(&native_front, 0, sizeof(native_front));
    native_geometry = confirmed_frame;
    native_geometry.width = 3; native_geometry.height = 2;
    native_geometry.pitch = 16; native_geometry.size = 32;
    /* Page-crossing unaligned interval: the retained view covers both pages. */
    native_geometry.phys = aperture_start + 4093;
    native_geometry.mapped = NULL;
    native_geometry.present = false;
    publication = 987;
    provider_calls = pixel_calls = 0;
    provider_reserved = provider_mapped = skip_map = twice = swallow = close_failure = false;
    callback_quarantine = check_reentry = false;
    before_error = after_error = pixel_error = 0; cache_type = VMM_CACHE_WC;
    mapping_fault = 0;
    provider_physical = native_geometry.phys; provider_pixels = fake_lfb + 4093;
    memset(fake_lfb, 0xa5, 8192);
}
static void native_setup(void) { setup(); take(); native_parameters(); }
static void publish(void)
{
    unsigned calls = provider_calls, callbacks = pixel_calls;
    CHECK(!fbdev_native_publish(&token, &native_geometry, provider, &publication, &publication));
    CHECK(publication && publication != 987 && provider_calls == calls + 1 && pixel_calls == callbacks);
    CHECK(native_front.state == NATIVE_LIVE && !native_front.busy);
    CHECK(native_front.view.start == aperture_start && native_front.view.end == aperture_start + 8192);
    CHECK(registry_count() == 1 && !device.present && !device.mapped && !console_mapping);
    CHECK(!provider_mapped && !provider_reserved && !locks && !fbdev_firmware_ready());
}
static void withdraw(void)
{
    CHECK(!fbdev_native_withdraw(&token, publication));
    CHECK(native_front.state == NATIVE_NONE && !native_front.provider && !native_front.ctx);
    CHECK(!fbdev_native_references(0, UINT32_MAX));
    CHECK(fbdev_native_withdraw(&token, publication) == -EINVAL && changing && !device.present);
    CHECK(!provider_mapped && !provider_reserved && !locks);
}
/* ---- fx-r300 continuation 19, P1: the attached scanout (design 21.30) ---- */
static unsigned wc_aliases, uc_maps, scan_stops, scan_fills, scan_syncs, shadow_allocs;
static bool alias_fail;
static uint8_t *shadow_ram;
void *vmm_alias_write_combined(void *w, uint32_t cap, uint32_t phys, uint32_t bytes)
{
    CHECK(locks == 1 && w == test_window && cap == change_capacity && changing && !device.present && !console_mapping);
    CHECK(phys == native_geometry.phys && bytes == native_geometry.size);
    wc_aliases++; return alias_fail ? NULL : test_window + (phys & 4095);
}
void *vmm_replace_mmio(void *w, uint32_t cap, uint32_t phys, uint32_t bytes)
{
    CHECK(locks == 1 && w == test_window && cap == change_capacity && changing && !device.present);
    CHECK(phys == native_geometry.phys && bytes == native_geometry.size);
    uc_maps++; return alias_fail ? NULL : test_window + (phys & 4095);
}
uint8_t *fbdev_window_alloc(uint32_t bytes, uint32_t *phys, uint32_t *capacity)
{
    CHECK(locks == 1 && bytes == native_geometry.size && !shadow_ram);
    shadow_allocs++; shadow_ram = calloc(1, 4096); CHECK(shadow_ram);
    *phys = 0x00200000u; *capacity = 4096; return shadow_ram;
}
static int scan_stop(void *ctx) { CHECK(ctx == &scan_stops && locks == 1 && changing && device.present); scan_stops++; return 0; }
static bool scan_cpu_ready(void *ctx) { (void)ctx; return true; }
static unsigned scan_caps_value;
static unsigned scan_caps(void *ctx) { (void)ctx; return scan_caps_value; }
static int scan_sync(void *ctx) { (void)ctx; scan_syncs++; return 0; }
static int scan_fill(void *ctx, const struct fb_rect *r, uint32_t colour)
{
    (void)ctx; CHECK(locks == 1 && r->x == 0 && r->y == 0 && colour == 0x00ff00); scan_fills++; return 0;
}
static const struct accel_ops scan_engine = {.ctx = &scan_stops, .stop = scan_stop, .cpu_ready = scan_cpu_ready,
    .capabilities = scan_caps, .sync = scan_sync, .fill_rect = scan_fill};
static void attached_check(uint8_t *mapping)
{
    CHECK(fbdev_native_attached() && aperture_phase == APERTURE_SCANOUT && !changing && !locks);
    CHECK(device.present && device.mapped == mapping && console_mapping == mapping && live());
    CHECK(device.width == 3 && device.height == 2 && device.pitch == 16 && device.phys == native_geometry.phys);
    CHECK(device.handle == token.handle && device.generation == token.generation);
    CHECK(native_front.state == NATIVE_LIVE && registry_get((unsigned)token.handle)->state == RS_ACTIVE);
    /* No firmware video and no hand-back step while the KMS module owns it. */
    CHECK(!fbdev_firmware_ready() && !fbdev_flip_firmware_ready());
    CHECK(fbdev_native_withdraw(&token, publication) == -EBUSY && native_front.state == NATIVE_LIVE);
    CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EBUSY && !proofs);
    CHECK(fbdev_aperture_restore(&token, &confirmed_frame) == -EBUSY);
    CHECK(fbdev_change_commit(&confirmed_frame) == -EBUSY || fbdev_change_commit(&confirmed_frame) == -EINVAL);
    CHECK(fbdev_native_attach(&token, publication, 0, NULL) == -EBUSY);
}
static void detach_by_change(void)
{
    unsigned stops = scan_stops, revokes = mapping_revokes, withdrawals = console_withdrawals;
    bool engine = acceleration == &scan_engine, alias = !scanout.shadow;
    CHECK(!fbdev_change_begin());
    CHECK(changing && !device.present && !device.mapped && !console_mapping && !acceleration);
    CHECK(scan_stops == stops + engine && mapping_revokes == revokes + alias && console_withdrawals == withdrawals + 1);
    /* The lease is not quiesced here: that is the hand-back's DMA proof. */
    CHECK(aperture_phase == APERTURE_HELD && !fbdev_native_attached() && native_front.state == NATIVE_LIVE);
    CHECK(registry_get((unsigned)token.handle)->state == RS_ACTIVE && !proofs && !fbdev_firmware_ready());
    fbdev_change_end(); CHECK(changing);   /* the aperture keeps the transaction closed */
}
static void packed_scanout_tests(void)
{
    native_setup();
    memset(test_window, 0xa5, 8192);
    native_geometry.bpp = 24;
    native_geometry.rsvd_size = native_geometry.rsvd_pos = 0;
    publish();
    CHECK(!fbdev_native_attach(&token, publication, 0, NULL));
    attached_check(test_window + 4093);
    struct fb_rect pixel = {2, 1, 1, 1};
    CHECK(!fbdev_fill(&pixel, 0x123456));
    CHECK(test_window[4093 + 16 + 6] == 0x56 && test_window[4093 + 16 + 7] == 0x34 &&
        test_window[4093 + 16 + 8] == 0x12 && test_window[4093 + 16 + 9] == 0xa5);
    detach_by_change(); withdraw();
    CHECK(!fbdev_aperture_quiesce(&token, stop_native)); console_publications = 0; confirm_return();
    native_setup(); memset(test_window, 0xa5, 8192);
    native_geometry.bpp = 8; native_geometry.rsvd_size = native_geometry.rsvd_pos = 0;
    native_geometry.red_size = native_geometry.green_size = 3; native_geometry.blue_size = 2;
    native_geometry.red_pos = 5; native_geometry.green_pos = 2;
    publish(); CHECK(!fbdev_native_attach(&token, publication, 0, NULL));
    attached_check(test_window + 4093);
    CHECK(!fbdev_fill(&pixel, 0x123456));
    CHECK(test_window[4093 + 16 + 2] == 5 && test_window[4093 + 16 + 3] == 0xa5);
    detach_by_change(); withdraw();
    CHECK(!fbdev_aperture_quiesce(&token, stop_native)); console_publications = 0; confirm_return();
}
static void scanout_tests(void)
{
    native_setup(); publish();
    unsigned calls = provider_calls;
    CHECK(fbdev_native_attach(NULL, publication, 0, NULL) == -EINVAL);
    CHECK(fbdev_native_attach(&token, 0, 0, NULL) == -EINVAL);
    CHECK(fbdev_native_attach(&token, publication, 2, NULL) == -EINVAL);
    CHECK(fbdev_native_attach(&token, publication, FBDEV_NATIVE_SHADOW, &scan_engine) == -EINVAL);
    CHECK(fbdev_native_attach(&token, publication + 1, 0, NULL) == -EINVAL);
    struct fbdev_aperture_lease edited = token; edited.generation++;
    CHECK(fbdev_native_attach(&edited, publication, 0, NULL) == -EINVAL);
    CHECK(provider_calls == calls && !device.present && changing);
    /* The provider's proof is required, and its memory type is repeated. */
    before_error = -EBUSY;
    CHECK(fbdev_native_attach(&token, publication, 0, NULL) == -EBUSY && provider_calls == calls + 1);
    before_error = 0; cache_type = VMM_CACHE_WB;
    CHECK(fbdev_native_attach(&token, publication, 0, NULL) == -EIO && !wc_aliases && !uc_maps);
    cache_type = VMM_CACHE_WC; mapping_fault = 3;
    CHECK(fbdev_native_attach(&token, publication, 0, NULL) == -EIO && !wc_aliases);
    mapping_fault = 0; alias_fail = true;
    CHECK(fbdev_native_attach(&token, publication, 0, NULL) == -EIO && wc_aliases == 1);
    alias_fail = false;
    CHECK(!device.present && !device.mapped && !console_mapping && changing && aperture_phase == APERTURE_HELD);
    drawing = CONSOLE_BUSY;
    CHECK(fbdev_native_attach(&token, publication, 0, NULL) == -EBUSY); drawing = 0;
    struct task worker = {0}; g_current = &worker; presenter.owner = &worker; locks = 1;
    CHECK(fbdev_native_attach(&token, publication, 0, NULL) == -EBUSY);
    locks = 0; presenter.owner = NULL; g_current = NULL;
    /* Direct, write-combined (radeonfb's kptr through the aperture). */
    unsigned published = console_publications;
    CHECK(!fbdev_native_attach(&token, publication, 0, &scan_engine) && wc_aliases == 2 && !uc_maps);
    CHECK(console_publications == published + 1 && acceleration == &scan_engine && scanout.applied == VMM_CACHE_WC);
    attached_check(test_window + 4093);
    /* The desktop draws into the front: the engine first, the CPU when the
     * engine declines, both at the mapped scanout. */
    scan_caps_value = 1;
    struct fb_rect all = {0, 0, 3, 2};
    CHECK(!fbdev_fill(&all, 0x00ff00) && scan_fills == 1);
    scan_caps_value = 0;
    struct fb_rect pixel = {2, 1, 1, 1};
    CHECK(!fbdev_fill(&pixel, 0x00abcdef) && scan_syncs == 1);
    CHECK(test_window[4093 + 16 + 8] == 0xef && test_window[4093 + 16 + 9] == 0xcd && test_window[4093 + 16 + 10] == 0xab);
    CHECK(fake_lfb[4093 + 16 + 8] == 0xa5);   /* nothing through the provider's own mapping */
    /* A change detaches; the same publication may be attached again (UC). */
    detach_by_change();
    cache_type = VMM_CACHE_UC;
    CHECK(!fbdev_native_attach(&token, publication, 0, NULL) && uc_maps == 1 && wc_aliases == 2 && !acceleration);
    attached_check(test_window + 4093);
    CHECK(fbdev_native_shadow_round() == -ENODEV);
    detach_by_change();
    /* The hand-back: withdraw, quiesce with the DMA proof, firmware frame. */
    withdraw();
    CHECK(!fbdev_aperture_quiesce(&token, stop_native) && proofs == 1);
    console_publications = 0; confirm_return();
    CHECK(!fbdev_native_attached() && aperture_phase == APERTURE_NONE);

    /* Shadow (drm_fbdev_use_shadow_fb): RAM shadow, damage union, 50 ms copy. */
    native_setup(); publish(); proofs = 0;
    cache_type = VMM_CACHE_WC;
    unsigned aliases = wc_aliases;
    CHECK(!fbdev_native_attach(&token, publication, FBDEV_NATIVE_SHADOW, NULL));
    CHECK(shadow_allocs == 1 && wc_aliases == aliases && scanout.shadow && !acceleration);
    attached_check(shadow_ram);
    CHECK(fbdev_native_shadow_round() == 0);             /* nothing damaged yet */
    unsigned before = provider_calls;
    CHECK(!fbdev_fill(&pixel, 0x00123456) && shadow_ram[16 + 8] == 0x56);
    CHECK(fake_lfb[4093 + 16 + 8] == 0xa5 && provider_calls == before);
    CHECK(scanout_clip == ((uint64_t)2 | (uint64_t)1 << 16 | (uint64_t)3 << 32 | (uint64_t)2 << 48));
    before_error = -EBUSY;                               /* a refused copy keeps the damage */
    CHECK(fbdev_native_shadow_round() == -EBUSY && scanout.refused == 1 && fake_lfb[4093 + 16 + 8] == 0xa5);
    before_error = 0;
    CHECK(!fbdev_native_shadow_round() && provider_calls == before + 2);
    CHECK(fake_lfb[4093 + 16 + 8] == 0x56 && fake_lfb[4093 + 16 + 9] == 0x34 && fake_lfb[4093 + 16 + 10] == 0x12);
    CHECK(fake_lfb[4093 + 16 + 4] == 0xa5 && fake_lfb[4093 + 16 + 12] == 0xa5);   /* only the damaged span */
    CHECK(scanout_clip == SCANOUT_CLIP_EMPTY && scanout.rounds == 1 && scanout.copied_rows == 1);
    CHECK(!fbdev_native_shadow_round() && provider_calls == before + 2);
    /* The console's rows are damage too (drawn without the presenter). */
    console_rows = 1;
    CHECK(fbdev_console_begin()); shadow_ram[0] = 0x77; fbdev_console_end();
    CHECK(scanout_clip == ((uint64_t)0 | (uint64_t)0 << 16 | (uint64_t)3 << 32 | (uint64_t)1 << 48));
    CHECK(!fbdev_native_shadow_round() && fake_lfb[4093] == 0x77 && fake_lfb[4093 + 16] == 0xa5);
    console_rows = 0;
    detach_by_change();
    CHECK(scanout_clip == SCANOUT_CLIP_EMPTY && fbdev_native_shadow_round() == -ENODEV);
    /* The shadow is kept for the boot and reused. */
    CHECK(!fbdev_native_attach(&token, publication, FBDEV_NATIVE_SHADOW, NULL) && shadow_allocs == 1);
    CHECK(shadow_ram[16 + 8] == 0);                      /* cleared at attach */
    detach_by_change();
    withdraw();
    CHECK(!fbdev_aperture_quiesce(&token, stop_native));
    console_publications = 0; confirm_return();
    scanout.shadow = false;
    puts("fbdev native scanout (P1): direct WC/UC alias of the pinned front, engine and CPU drawing at the scanout, change detaches with the lease kept, re-attach, hand-back to the firmware frame; shadow damage union, refused copy kept, console rows, 50 ms rounds PASS");
}
static unsigned handbacks;
static bool handback_refuse;
static int activation_handback(void *ctx)
{
    CHECK(ctx == &publication && changing && !locks && !fbdev_native_attached() && !device.present);
    handbacks++;
    if (native_front.state != NATIVE_NONE) CHECK(!fbdev_native_withdraw(&token, publication));
    if (handback_refuse) { handback_refuse = false; return -EBUSY; }
    CHECK(!fbdev_aperture_quiesce(&token, stop_native));
    CHECK(!fbdev_aperture_restore(&token, &confirmed_frame));
    CHECK(changing); /* the firmware caller still owns this change */
    return 0;
}
static int activation_transaction(void *ctx)
{
    CHECK(ctx == &publication && accel_initializing && native_activation_self());
    CHECK(fbdev_native_start(activation_transaction, ctx) == -EBUSY);
    CHECK(!fbdev_change_begin());
    CHECK(!fbdev_change_take_aperture(aperture_start, aperture_bytes, "native-test", &token));
    CHECK(!registry_activate(token.handle, token.generation));
    native_parameters();
    publish();
    CHECK(fbdev_native_handback(publication + 1, activation_handback) == -EINVAL);
    CHECK(!fbdev_native_handback(publication, activation_handback));
    CHECK(fbdev_native_references(0, UINT32_MAX) == 3);
    CHECK(!fbdev_native_attach(&token, publication, 0, &scan_engine));
    CHECK(!changing && accel_initializing && fbdev_native_attached());
    return 0;
}
static void activation_tests(void)
{
    setup();
    struct task worker = {0}, foreign = {0};
    accel_marker_task = &worker;
    accel_initializing = true;
    acceleration = NULL;
    g_current = &foreign;
    CHECK(fbdev_native_start(activation_transaction, &publication) == -EBUSY);
    g_current = &worker;
    CHECK(!fbdev_native_start(activation_transaction, &publication));
    CHECK(!native_activation_task && accel_initializing);
    accel_initializing = false;
    unsigned before = handbacks;
    handback_refuse = true;
    CHECK(fbdev_change_begin() == -EBUSY && handbacks == before + 1 && changing &&
        aperture_phase == APERTURE_HELD && native_front.state == NATIVE_NONE &&
        fbdev_native_references(0, UINT32_MAX) == 2);
    CHECK(!fbdev_change_begin() && handbacks == before + 2 && changing && device.present &&
          aperture_phase == APERTURE_NONE && native_front.state == NATIVE_NONE);
    CHECK(!fbdev_native_references(0, UINT32_MAX));
    fbdev_change_end();
    CHECK(!changing && live());
    accel_marker_task = NULL; g_current = NULL;
    puts("R7 native activation: current-worker scope, foreign/nested refusal, aperture publication and attach, "
         "outside-presenter handback retains the caller's change PASS");
}
#ifndef FBDEV_NATIVE_MAIN
#define FBDEV_NATIVE_MAIN main
#endif
int FBDEV_NATIVE_MAIN(void)
{
    fake_lfb = calloc(1, 2u << 20); test_window = calloc(1, 2u << 20);
    CHECK(fake_lfb && test_window);
    native_setup();
    struct fb_device bad = native_geometry;
    CHECK(fbdev_native_publish(NULL, &bad, provider, &publication, &publication) == -EINVAL);
    CHECK(fbdev_native_publish(&token, NULL, provider, &publication, &publication) == -EINVAL);
    CHECK(fbdev_native_publish(&token, &bad, NULL, &publication, &publication) == -EINVAL);
    CHECK(fbdev_native_publish(&token, &bad, provider, &publication, NULL) == -EINVAL);
#define BAD(field, value) do { bad = native_geometry; bad.field = value; \
    CHECK(fbdev_native_publish(&token, &bad, provider, &publication, &publication) == -EINVAL); \
    CHECK(publication == 987 && !provider_calls && native_front.state == NATIVE_NONE); } while (0)
    BAD(width, 0); BAD(pitch, 1); BAD(size, 31); BAD(size, 33);
    BAD(mapped, fake_lfb); BAD(windowed, true); BAD(bpp, 24);
    BAD(phys, aperture_start - 1); BAD(phys, aperture_start + aperture_bytes - 16);
    BAD(phys, UINT32_MAX - 16); BAD(red_pos, 31);
#undef BAD
    CHECK(fbdev_native_snapshot(0, &bad) == -EINVAL && fbdev_native_access(0, pixels, &publication) == -EINVAL);
    CHECK(fbdev_native_snapshot(987, NULL) == -EINVAL && fbdev_native_access(987, NULL, &publication) == -EINVAL);
    CHECK(fbdev_native_withdraw(NULL, 987) == -EINVAL);
    /* Failed provider validation closes the unpublished view. */
    for (unsigned fault = 0; fault < 10; fault++) {
        native_setup();
        switch (fault) {
        case 0: provider_physical++; break;
        case 1: cache_type = VMM_CACHE_WB; break;
        case 2: cache_type = -1; break;
        case 3: provider_pixels = NULL; break;
        case 4: provider_pixels = (void *)(UINTPTR_MAX - 15); break;
        case 5: skip_map = true; break;
        case 6: twice = true; swallow = true; break;
        case 7: before_error = -EBUSY; break;
        case 8: after_error = -ENOMEM; break;
        case 9: after_error = 1; break;
        }
        int e = fbdev_native_publish(&token, &native_geometry, provider, &publication, &publication);
        CHECK(e == (fault == 7 ? -EBUSY : fault == 8 ? -ENOMEM : -EIO));
        CHECK(publication == 987 && !pixel_calls && native_front.state == NATIVE_NONE);
        CHECK(!provider_mapped && !provider_reserved);
        CHECK(!fbdev_aperture_quiesce(&token, stop_native)); confirm_return();
    }
    for (unsigned fault = 1; fault <= 14; fault++) {
        native_setup(); mapping_fault = fault;
        CHECK(fbdev_native_publish(&token, &native_geometry, provider, &publication, &publication) == -EIO);
        CHECK(publication == 987 && !pixel_calls && native_front.state == NATIVE_NONE);
        CHECK(!fbdev_aperture_quiesce(&token, stop_native)); confirm_return();
    }
    native_setup(); publish();
    struct fb_device out = {.phys = 123};
    CHECK(!fbdev_native_snapshot(publication, &out));
    CHECK(out.width == 3 && out.height == 2 && out.pitch == 16 && out.size == 32 &&
        out.phys == native_geometry.phys && !out.mapped && out.present && out.generation == token.generation);
    CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EBUSY && !proofs);
    CHECK(registry_release(token.handle, token.generation) == -EINVAL);
    gen_t other = 123;
    CHECK(fbdev_native_publish(&token, &native_geometry, provider, &publication, &other) == -EBUSY && other == 123);
    gen_t stale = publication + 1;
    struct fb_device saved = out;
    CHECK(fbdev_native_snapshot(stale, &out) == -EINVAL && !memcmp(&out, &saved, sizeof(out)));
    CHECK(fbdev_native_access(stale, pixels, &publication) == -EINVAL && !pixel_calls);
    CHECK(fbdev_native_withdraw(&token, stale) == -EINVAL);
    struct fbdev_aperture_lease edited = token; edited.generation++;
    CHECK(fbdev_native_withdraw(&edited, publication) == -EINVAL);
    struct task worker = {0}; g_current = &worker; presenter.owner = &worker; locks = 1;
    CHECK(fbdev_native_access(publication, pixels, &publication) == -EBUSY);
    CHECK(fbdev_native_snapshot(publication, &out) == -EBUSY);
    CHECK(fbdev_native_withdraw(&token, publication) == -EBUSY);
    CHECK(fbdev_native_publish(&token, &native_geometry, provider, &publication, &other) == -EBUSY);
    locks = 0; presenter.owner = NULL; g_current = NULL;
    check_reentry = true;
    CHECK(!fbdev_native_access(publication, pixels, &publication) && pixel_calls == 1);
    CHECK(fake_lfb[4093 + 20] == 0x56 && fake_lfb[4093 + 21] == 0x34 &&
        fake_lfb[4093 + 22] == 0x12 && fake_lfb[4093 + 23] == 0);
    CHECK(fake_lfb[4092] == 0xa5 && fake_lfb[4093 + 19] == 0xa5 && fake_lfb[4093 + 24] == 0xa5);
    CHECK(!fbdev_native_snapshot(publication, &out) && out.width == 3 && !out.mapped);
    before_error = -EBUSY;
    CHECK(fbdev_native_access(publication, pixels, &publication) == -EBUSY && pixel_calls == 1);
    before_error = 0; pixel_error = -EIO; swallow = true;
    CHECK(fbdev_native_access(publication, pixels, &publication) == -EIO && pixel_calls == 2);
    pixel_error = 1;
    CHECK(fbdev_native_access(publication, pixels, &publication) == -EIO && pixel_calls == 3);
    pixel_error = 0; swallow = false; cache_type = VMM_CACHE_UC;
    CHECK(!fbdev_native_access(publication, pixels, &publication) && pixel_calls == 4);
    provider_physical++;
    CHECK(fbdev_native_access(publication, pixels, &publication) == -EIO && pixel_calls == 4);
    provider_physical--;
    mapping_fault = 1;
    CHECK(fbdev_native_access(publication, pixels, &publication) == -EIO && pixel_calls == 4);
    mapping_fault = 0;
    CHECK(!fbdev_native_access(publication, pixels, &publication) && pixel_calls == 5);
    stale = publication; withdraw(); publish();
    CHECK(publication > stale && fbdev_native_access(stale, pixels, &publication) == -EINVAL);
    CHECK(fbdev_native_withdraw(&token, stale) == -EINVAL);
    /* A failed close withdraws first and retains module slots until retry. */
    fbdev_registry_fixture_flags(0);
    CHECK(fbdev_native_withdraw(&token, publication) == -EINVAL && native_front.state == NATIVE_DRAINING);
    CHECK(fbdev_native_references(0, UINT32_MAX) == 2);
    CHECK(fbdev_native_access(publication, pixels, &publication) == -EINVAL);
    fbdev_registry_fixture_flags(0x200); withdraw();
    CHECK(!fbdev_aperture_quiesce(&token, stop_native)); confirm_return();
    native_setup(); publish(); callback_quarantine = true;
    CHECK(fbdev_native_access(publication, pixels, &publication) == -EIO && pixel_calls == 1);
    CHECK(fbdev_native_access(publication, pixels, &publication) == -EIO && pixel_calls == 1);
    saved = out;
    CHECK(fbdev_native_snapshot(publication, &out) == -EIO && !memcmp(&out, &saved, sizeof(out)));
    withdraw();
    CHECK(registry_get((unsigned)token.handle)->state == RS_QUARANTINED && !fbdev_firmware_ready());
    native_setup(); close_failure = true; after_error = -EIO;
    CHECK(fbdev_native_publish(&token, &native_geometry, provider, &publication, &publication) == -EIO);
    CHECK(publication == 987 && native_front.state == NATIVE_DRAINING && !native_front.publication);
    fbdev_registry_fixture_flags(0x200);
    CHECK(!fbdev_native_withdraw(&token, 0) && native_front.state == NATIVE_NONE);
    CHECK(!fbdev_aperture_quiesce(&token, stop_native)); confirm_return();
    scanout_tests();
    packed_scanout_tests();
    activation_tests();
    free(fake_lfb); free(test_window); free(shadow_ram);
    puts("fbdev native front: real registry/view + scoped provider, pixels/cache/identity/exclusion/reentry/withdrawal/quarantine/module slots PASS");
    return 0;
}
