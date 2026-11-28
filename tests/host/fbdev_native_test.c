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
    CHECK(ctx == &publication && locks == 1 && changing && !device.present && !console_mapping);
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
static void native_setup(void)
{
    setup(); take();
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
int main(void)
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
    free(fake_lfb); free(test_window);
    puts("fbdev native front: real registry/view + scoped provider, pixels/cache/identity/exclusion/reentry/withdrawal/quarantine/module slots PASS");
    return 0;
}
