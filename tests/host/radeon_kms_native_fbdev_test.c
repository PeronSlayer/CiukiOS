/* Production fbdev/registry + real Radeon front provider. The firmware
 * device/CPU boundary is isolated by the host recipe's fixture namespace;
 * the actual KMS/TTM objects and provider are shared with the DDX model.
 * No native Probe/ScreenInit worker is substituted. SPDX-License-Identifier: GPL-2.0-only */
#define FBDEV_APERTURE_MAIN unused_aperture_fixture_main
#include "fbdev_aperture_test.c"
#include "../../src/kernel/drivers/video/radeon2d/kms_front.h"
#include "radeon_kms_harness.h"

static unsigned scoped_calls;
static gen_t scoped_publication;
int rk_ddx_native_master(int fd, int acquire);
static int real_pixels(void *ctx, const struct fb_device *frame)
{
    struct radeon_kms_native_front *front = ctx;
    CHECK(locks == 1 && native_front.busy && frame->mapped && frame->phys == front->bo.physical);
    CHECK(registry_mmio_view_valid(&native_front.view) && !device.present && !device.mapped && !console_mapping);
    CHECK(rk_front_probe(front->bo.framebuffer, 3) == -EBUSY);
    CHECK(radeon_kms_ddx_front_release(front->fd, &front->bo) == -EBUSY);
    CHECK(fbdev_native_withdraw(&token, scoped_publication) == -EBUSY);
    CHECK(fbdev_native_access(scoped_publication, real_pixels, ctx) == -EBUSY);
    CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EBUSY);
    struct fb_rect pixel = {1, 0, 1, 1};
    CHECK(!fbdev_fill_to(frame, &pixel, 0xaabbcc));
    scoped_calls++;
    return 0;
}
int rk_native_fbdev_test(int fd, const struct radeon_kms_front *held, int libdrm_fd)
{
    CHECK(!fake_lfb && !test_window && native_front.state == NATIVE_NONE);
    fake_lfb = calloc(1, 2u << 20); test_window = calloc(1, 2u << 20);
    CHECK(fake_lfb && test_window);
    setup();
    /* The connected CP model's real aperture is 64 MiB at 0xd0000000.
     * The old firmware claim here is a boundary fixture, not a second
     * production module/display binding or an invented KMS framebuffer. */
    const uint32_t base = 0xd0000000u, bytes = 64u << 20;
    CHECK(held->physical >= base && held->physical + held->bytes <= (uint64_t)base + bytes);
    fbdev_registry_fixture_reset();
    int h = registry_claim(RES_MMIO, base, base + device.size, "fbdev", false);
    CHECK(h >= 0);
    device.phys = base; device.handle = h; device.generation = registry_get((unsigned)h)->generation;
    CHECK(!registry_activate(h, device.generation));
    confirmed_frame = device;
    CHECK(!fbdev_change_begin());
    CHECK(!fbdev_change_take_aperture(base, bytes, "native-connected", &token));
    CHECK(!registry_activate(token.handle, token.generation));
    struct fb_device geometry = confirmed_frame;
    geometry.width = held->width; geometry.height = held->height; geometry.pitch = held->pitch;
    geometry.size = (uint32_t)held->bytes; geometry.phys = (uint32_t)held->physical;
    geometry.mapped = NULL; geometry.present = false;
    struct radeon_kms_native_front front = {.fd = fd, .bo = *held};
    scoped_calls = 0; scoped_publication = 0;
    int pins = rk_front_probe(held->framebuffer, 0);
    CHECK(pins > 0);
    CHECK(!fbdev_native_publish(&token, &geometry, radeon_kms_native_front_access, &front, &scoped_publication));
    CHECK(scoped_publication && !scoped_calls && registry_count() == 1);
    CHECK(!fbdev_native_access(scoped_publication, real_pixels, &front) && scoped_calls == 1);
    for (int usage = 5; usage <= 6; usage++) {
        CHECK(!rk_front_probe(held->framebuffer, usage));
        CHECK(fbdev_native_access(scoped_publication, real_pixels, &front) == -EBUSY && scoped_calls == 1);
        CHECK(!rk_front_probe(held->framebuffer, 7));
    }
    rk_iomap_fault(2);
    CHECK(fbdev_native_access(scoped_publication, real_pixels, &front) == -95 && scoped_calls == 1);
    rk_iomap_fault(1); /* actual WC-to-UC strengthening */
    CHECK(!fbdev_native_access(scoped_publication, real_pixels, &front) && scoped_calls == 2);
    rk_iomap_fault(0);
    CHECK(!rk_ddx_native_master(libdrm_fd, 0));
    CHECK(fbdev_native_access(scoped_publication, real_pixels, &front) == -13 && scoped_calls == 2);
    CHECK(!rk_ddx_native_master(libdrm_fd, 1));
    CHECK(!fbdev_native_access(scoped_publication, real_pixels, &front) && scoped_calls == 3);
    CHECK(rk_front_probe(held->framebuffer, 0) == pins);
    CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EBUSY);
    gen_t stale = scoped_publication;
    CHECK(!fbdev_native_withdraw(&token, scoped_publication));
    CHECK(!fbdev_native_references(0, UINT32_MAX));
    CHECK(fbdev_native_access(stale, real_pixels, &front) == -EINVAL && scoped_calls == 3);
    /* The outer KMS/DDX fixture still owns its real CRTC/BO/CP. This
     * isolated old-firmware boundary cannot prove their stopped teardown
     * or a firmware return. Retain/quarantine its aperture rather than
     * feed a successful synthetic stop proof into the real return API. */
    CHECK(!registry_quarantine(token.handle, token.generation));
    CHECK(changing && !fbdev_firmware_ready() && !device.present && !console_mapping);
    free(fake_lfb); free(test_window); fake_lfb = test_window = NULL;
    puts("connected native publication: production fbdev/registry + actual Radeon BO/provider, pixels/fences/cache/exclusion/withdrawal; firmware boundary retained PASS");
    return 0;
}
