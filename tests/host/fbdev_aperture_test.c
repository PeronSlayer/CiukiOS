/* Production fbdev + real resource registry: withdrawal, atomic containing
 * aperture transfer, DMA-stop proof and confirmed firmware-frame return.
 * No native KMS/BO or firmware execution is substituted as evidence.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_REGISTRY_FIXTURE_REAL
#define DISPLAY_DRIVER_FIXTURE_PCI
#define DISPLAY_MAPPING_FIXTURE_CUSTOM
#define DISPLAY_REVOKE_FIXTURE_CUSTOM
#define main unused_fbdev_fixture_main
#include "fbdev_test.c"
#undef main
#undef CHECK
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
void fbdev_registry_fixture_reset(void);
void fbdev_registry_fixture_flags(uint32_t);
static uint8_t *test_window;
static unsigned console_withdrawals, console_publications, mapping_revokes, stops, proofs;
static bool mapping_fail, quarantine_on_map, proof_fail, recursive_proof, mutate_token;
static int stop_error;
static struct fbdev_aperture_lease token;
static struct fb_device confirmed_frame;
static struct fbdev_aperture_lease empty_token = { .handle = -1, .generation = 123, .start = 7, .end = 9 };
static uint8_t *console_mapping;
void console_framebuffer_revoke(void) { CHECK(locks == 1); console_mapping = NULL; console_withdrawals++; }
void console_framebuffer_changed(const struct fb_device *d)
{
    CHECK(locks == 1 && changing && d == &device && d->present && d->mapped);
    CHECK(registry_get((unsigned)d->handle)->state == RS_ACTIVE);
    console_mapping = d->mapped; console_publications++;
}
void *vmm_reserve_mmio(uint32_t bytes)
{
    CHECK(locks == 1 && bytes <= 2u * 1024u * 1024u);
    return test_window;
}
void vmm_revoke_mmio(void *p, uint32_t bytes)
{
    CHECK(p && bytes && !console_mapping && locks == 1);
    mapping_revokes++;
}
void *vmm_replace_framebuffer(void *p, uint32_t capacity, uint32_t phys, uint32_t bytes)
{
    CHECK(locks == 1 && p == test_window && (uint64_t)bytes + (phys & 4095) <= capacity);
    CHECK(!device.present && !device.mapped && !console_mapping && changing && !fbdev_firmware_ready());
    const struct resource *r = registry_get((unsigned)token.handle);
    CHECK(r && r->state == RS_CLAIMED && !strcmp(r->owner, "fbdev"));
    if (quarantine_on_map) CHECK(!registry_quarantine(token.handle, r->generation));
    return mapping_fail ? NULL : test_window + (phys & 4095);
}
static bool engine_cpu_ready(void *ctx) { (void)ctx; return stop_error == 0; }
static int engine_stop(void *ctx)
{
    (void)ctx; CHECK(locks == 1 && changing && device.present && console_mapping && !console_withdrawals);
    stops++; return stop_error;
}
static const struct accel_ops test_engine = { .stop = engine_stop, .cpu_ready = engine_cpu_ready };
static const uint32_t aperture_start = 0xe0000000u, aperture_bytes = 64u << 20;

static void setup(void)
{
    fbdev_registry_fixture_reset();
    initialized = true; changing = false; aperture_phase = APERTURE_NONE;
    memset(&aperture_lease, 0, sizeof(aperture_lease));
    acceleration = &test_engine; adapter = NULL; accel_initializing = accel_inflight = false;
    drawing = 0; stop_error = 0; render3d_preparing = false;
    mapping_fail = quarantine_on_map = proof_fail = recursive_proof = mutate_token = false;
    console_withdrawals = console_publications = mapping_revokes = stops = proofs = 0;
    change_window = NULL; change_capacity = 0;
    int h = registry_claim(RES_MMIO, aperture_start, aperture_start + 640u * 480u * 4u, "fbdev", false);
    CHECK(h >= 0);
    gen_t gen = registry_get((unsigned)h)->generation;
    CHECK(!registry_activate(h, gen));
    device = (struct fb_device){ .width = 640, .height = 480, .pitch = 2560, .size = 640u * 480u * 4u,
        .phys = aperture_start, .mapped = fake_lfb, .bpp = 32, .red_size = 8, .red_pos = 16,
        .green_size = 8, .green_pos = 8, .blue_size = 8, .rsvd_size = 8, .rsvd_pos = 24,
        .mode_id = 0x118, .present = true, .handle = h, .generation = gen };
    confirmed_frame = device; console_mapping = fake_lfb; token = empty_token;
    memset(&g_boot, 0, sizeof(g_boot));
}
static void take(void)
{
    gen_t old = device.generation;
    CHECK(!fbdev_change_begin() && changing && !device.present && !device.mapped && !console_mapping);
    CHECK(stops == 1 && console_withdrawals == 1 && mapping_revokes == 1 && !locks);
    CHECK(registry_get((unsigned)device.handle)->state == RS_QUIESCING);
    CHECK(!fbdev_change_take_aperture(aperture_start, aperture_bytes, "native-test", &token));
    CHECK(token.handle == device.handle && token.generation && token.generation != old &&
        token.start == aperture_start && token.end == aperture_start + aperture_bytes);
    CHECK(!registry_valid(device.handle, old));
    const struct resource *r = registry_get((unsigned)token.handle);
    CHECK(r->state == RS_CLAIMED && r->generation == token.generation && !strcmp(r->owner, "native-test"));
    CHECK(!fbdev_firmware_ready() && !device.present && !console_mapping && !locks);
    CHECK(!registry_activate(token.handle, token.generation));
}
static bool stop_native(int h, gen_t g)
{
    CHECK(!locks && changing && !device.present && !device.mapped && !console_mapping);
    CHECK(h == aperture_lease.handle && g == aperture_lease.generation);
    CHECK(registry_get((unsigned)h)->state == RS_QUIESCING && !fbdev_firmware_ready());
    proofs++;
    if (recursive_proof) {
        CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EBUSY);
        CHECK(fbdev_aperture_restore(&token, &confirmed_frame) == -EBUSY);
        CHECK(fbdev_change_commit(&confirmed_frame) == -EBUSY && fbdev_change_withdraw() == -EBUSY);
        CHECK(fbdev_change_reset_begin() == -EBUSY && fbdev_change_begin() == -EBUSY);
        fbdev_change_end(); CHECK(changing && !fbdev_firmware_ready());
    }
    if (mutate_token) token = empty_token;
    return !proof_fail;
}
static bool view_idle(void *ctx) { CHECK(ctx == &token && !locks); return true; }
static void confirm_return(void)
{
    gen_t old = token.generation;
    CHECK(fbdev_firmware_ready());
    CHECK(!fbdev_aperture_restore(&token, &confirmed_frame) && aperture_phase == APERTURE_NONE && changing);
    CHECK(device.present && device.mapped == test_window && console_mapping == test_window &&
        device.generation != old && !registry_valid(token.handle, old) && console_publications == 1);
    const struct resource *r = registry_get((unsigned)device.handle);
    CHECK(r->state == RS_ACTIVE && r->generation == device.generation && r->start == device.phys &&
        r->end == device.phys + device.size && !strcmp(r->owner, "fbdev"));
    CHECK(fbdev_aperture_restore(&token, &confirmed_frame) == -EINVAL);
    fbdev_change_end(); CHECK(!changing && live() && !locks);
}
#ifndef FBDEV_APERTURE_MAIN
#define FBDEV_APERTURE_MAIN main
#endif
int FBDEV_APERTURE_MAIN(void)
{
    fake_lfb = calloc(1, 2u << 20); test_window = calloc(1, 2u << 20);
    CHECK(fake_lfb && test_window);
    setup();
    CHECK(fbdev_change_take_aperture(aperture_start, aperture_bytes, "native-test", &token) == -EBUSY);
    CHECK(!memcmp(&token, &empty_token, sizeof(token)) && !stops && device.present);
    stop_error = -EBUSY;
    CHECK(fbdev_change_begin() == -EBUSY && !changing && device.present && !console_withdrawals);
    stop_error = -EIO;
    CHECK(fbdev_change_begin() == -EIO && !changing && device.present && !console_withdrawals);
    setup(); take();
    /* Worker APIs must refuse a caller holding the presenter rather than
     * entering a recursive mutex/panic path. No callback or mapping runs. */
    struct task worker = {0};
    g_current = &worker; presenter.owner = &worker; locks = 1;
    struct fbdev_aperture_lease other = empty_token;
    CHECK(fbdev_change_take_aperture(aperture_start, aperture_bytes, "native", &other) == -EBUSY);
    CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EBUSY && !proofs);
    CHECK(fbdev_aperture_restore(&token, &confirmed_frame) == -EBUSY);
    CHECK(locks == 1 && !memcmp(&other, &empty_token, sizeof(other)));
    locks = 0; presenter.owner = NULL; g_current = NULL;
    /* Same-slot replacement works with every resource slot occupied. */
    for (unsigned i = registry_count(); i < 64; i++)
        CHECK(registry_claim(RES_MMIO, 0xc0000000u + i * 4096u,
            0xc0000000u + (i + 1u) * 4096u, "unrelated-owner", false) >= 0);
    CHECK(registry_count() == 64);
    CHECK(fbdev_change_commit(&confirmed_frame) == -EBUSY && fbdev_change_withdraw() == -EBUSY);
    fbdev_change_end(); CHECK(changing && !device.present && !fbdev_firmware_ready());
    CHECK(fbdev_aperture_restore(&token, &confirmed_frame) == -EBUSY);
    struct fb_rect pixel = {0,0,1,1}; CHECK(fbdev_fill(&pixel, 0xabcdef) == -ENODEV);
    struct fbdev_aperture_lease edited = token;
    edited.handle++; CHECK(fbdev_aperture_quiesce(&edited, stop_native) == -EINVAL);
    edited = token; edited.generation++; CHECK(fbdev_aperture_quiesce(&edited, stop_native) == -EINVAL);
    edited = token; edited.start++; CHECK(fbdev_aperture_quiesce(&edited, stop_native) == -EINVAL);
    edited = token; edited.end--; CHECK(fbdev_aperture_quiesce(&edited, stop_native) == -EINVAL);
    struct registry_mmio_view view;
    CHECK(!registry_mmio_view_open(token.handle, token.generation, token.start, token.start + 4096, &view));
    CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EBUSY && !proofs && !fbdev_firmware_ready());
    CHECK(!registry_mmio_view_close(&view, view_idle, &token));
    fbdev_registry_fixture_flags(0);
    CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EINVAL && !proofs && !fbdev_firmware_ready());
    fbdev_registry_fixture_flags(0x200);
    recursive_proof = true;
    CHECK(!fbdev_aperture_quiesce(&token, stop_native) && proofs == 1);
    CHECK(registry_count() == 64);
    struct fb_device bad = confirmed_frame;
    bad.width = 0; CHECK(fbdev_aperture_restore(&token, &bad) == -EINVAL);
    bad = confirmed_frame; bad.windowed = true; CHECK(fbdev_aperture_restore(&token, &bad) == -EINVAL);
    bad = confirmed_frame; bad.phys--; CHECK(fbdev_aperture_restore(&token, &bad) == -EINVAL);
    bad = confirmed_frame; bad.phys = UINT32_MAX - 8; CHECK(fbdev_aperture_restore(&token, &bad) == -EINVAL);
    bad = confirmed_frame; bad.size = aperture_bytes; CHECK(fbdev_aperture_restore(&token, &bad) == -EINVAL);
    CHECK(registry_get((unsigned)token.handle)->generation == token.generation && fbdev_firmware_ready());
    confirm_return();
    setup();
    CHECK(!fbdev_change_begin());
    const struct resource old = *registry_get((unsigned)device.handle);
    CHECK(fbdev_change_take_aperture(aperture_start, aperture_bytes, NULL, &token) == -EINVAL);
    CHECK(fbdev_change_take_aperture(aperture_start + 1, aperture_bytes, "native", &token) == -EINVAL);
    CHECK(fbdev_change_take_aperture(aperture_start, UINT32_MAX, "native", &token) == -EINVAL);
    CHECK(fbdev_change_take_aperture(aperture_start + 4096, aperture_bytes, "native", &token) == -EINVAL);
    int conflict = registry_claim(RES_MMIO, aperture_start + aperture_bytes - 4096,
        aperture_start + aperture_bytes, "other-live-owner", false);
    CHECK(conflict >= 0);
    CHECK(fbdev_change_take_aperture(aperture_start, aperture_bytes, "native", &token) == -EBUSY);
    CHECK(!memcmp(&token, &empty_token, sizeof(token)) && !memcmp(registry_get((unsigned)device.handle), &old, sizeof(old)));
    CHECK(!registry_release(conflict, registry_get((unsigned)conflict)->generation));
    CHECK(!fbdev_change_take_aperture(aperture_start, aperture_bytes, "native", &token));
    CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EINVAL && !proofs);
    CHECK(!registry_activate(token.handle, token.generation));
    struct fbdev_aperture_lease saved = token;
    mutate_token = true;
    CHECK(!fbdev_aperture_quiesce(&token, stop_native));
    CHECK(fbdev_firmware_ready() && fbdev_aperture_restore(&token, &confirmed_frame) == -EINVAL);
    token = saved; confirm_return();
    setup(); take(); proof_fail = true;
    CHECK(fbdev_aperture_quiesce(&token, stop_native) == -EFAULT && proofs == 1);
    CHECK(registry_get((unsigned)token.handle)->state == RS_QUARANTINED && !fbdev_firmware_ready());
    fbdev_change_end(); CHECK(changing && !device.present && !console_mapping);
    CHECK(fbdev_aperture_restore(&token, &confirmed_frame) == -EBUSY);
    for (unsigned fault = 0; fault < 2; fault++) {
        setup(); take(); CHECK(!fbdev_aperture_quiesce(&token, stop_native));
        mapping_fail = fault == 0; quarantine_on_map = fault == 1;
        CHECK(fbdev_aperture_restore(&token, &confirmed_frame) == -EIO);
        CHECK(!device.present && !device.mapped && !console_mapping && !console_publications && !fbdev_firmware_ready());
        CHECK(registry_get((unsigned)token.handle)->state == RS_QUARANTINED);
        CHECK(mapping_revokes == 1u + fault);
        fbdev_change_end(); CHECK(changing);
    }
    free(fake_lfb); free(test_window);
    printf("fbdev aperture: real stop/revoke/registry transfer/aliases/proofs/reentrancy/confirmed return/quarantine PASS\n");
    return 0;
}
