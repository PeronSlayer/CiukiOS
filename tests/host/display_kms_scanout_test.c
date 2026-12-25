/* fx-r300 continuation 19, P2 (docs/design/f7-family-radeon-r300.md 21.30):
 * the KMS scanout's hand-over and hand-back run inside the real display
 * service's mode-change transaction (core/display.c) on the real fbdev
 * (drivers/fbdev.c: aperture lease, native publication, P1 attach), with the
 * firmware and registry boundaries of display_test.c. The provider below is
 * a model of a display driver's KMS worker that uses only the production
 * fbdev services; the RADEON.CKM worker's own sequence is tested against the
 * radeon module model in radeon_kms_cp_test.c. ASan/UBSan; no QEMU.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_TEST_KMS
#define DISPLAY_TEST_MAIN display_test_unused_main
#include "display_test.c"

/* ---- registry model of the aperture transfer and delegated views ---- */
static unsigned views_open;
gen_t gen_alloc(void) { static gen_t next = 1000; return ++next; }
int registry_replace_mmio(int h, gen_t g, uint32_t start, uint32_t end, const char *o, gen_t *next)
{
    if (!registry_valid(h, g) || !o || start >= end) return -EINVAL;
    if (resources[h].state != RS_QUIESCING) return -EBUSY;   /* only a proven-idle record moves */
    for (unsigned i = 0; i < resource_count; i++)
        if ((int)i != h && resources[i].state != RS_RELEASED && resources[i].start < end && resources[i].end > start)
            return -EBUSY;
    resources[h].start = start; resources[h].end = end; resources[h].owner = o;
    resources[h].generation = ++generation; resources[h].state = RS_CLAIMED;
    *next = resources[h].generation;
    return 0;
}
int registry_mmio_view_open(int h, gen_t g, uint32_t start, uint32_t end, struct registry_mmio_view *out)
{
    if (!registry_valid(h, g) || resources[h].state != RS_ACTIVE || start < resources[h].start || end > resources[h].end)
        return -EINVAL;
    memset(out, 0, sizeof(*out));
    out->slot = -1; out->parent = h; out->parent_generation = g; out->start = start; out->end = end;
    views_open++;
    return 0;
}
bool registry_mmio_view_valid(const struct registry_mmio_view *view)
{
    return views_open && registry_valid(view->parent, view->parent_generation) && resources[view->parent].state == RS_ACTIVE;
}
int registry_mmio_view_close(const struct registry_mmio_view *view, registry_mmio_view_proof_fn fn, void *ctx)
{
    if (!views_open || !fn(ctx)) return -EBUSY;
    (void)view; views_open--;
    return 0;
}

/* ---- the KMS worker model ---- */
#define FRONT_OFFSET 0x00100000u
#define APERTURE_BYTES (32u << 20)
static uint8_t *front_vram;
static struct fbdev_aperture_lease lease;
static gen_t publication;
static bool have_lease, published;
static int fail_step, handback_error, restore_error;
static bool handback_cannot_reattach;
static unsigned ops_stops, ops_dpms, handovers_run, handbacks_run, restores_run, dma_proofs;
static char steps[64];
static void step(char c) { size_t n = strlen(steps); assert(n + 1 < sizeof(steps)); steps[n] = c; steps[n + 1] = 0; }
void *vmm_alias_write_combined(void *w, uint32_t cap, uint32_t phys, uint32_t bytes)
{
    assert(w == window && cap == window_size && phys == 0xE0000000u + FRONT_OFFSET && bytes <= cap);
    step('m'); return window + (phys & 4095);
}
static int ops_stop(void *ctx) { assert(ctx == &ops_stops && changing); ops_stops++; step('s'); return 0; }
static bool ops_cpu_ready(void *ctx) { (void)ctx; return true; }
static unsigned ops_caps(void *ctx) { (void)ctx; return 0; }
static int ops_sync(void *ctx) { (void)ctx; return 0; }
static int ops_dpms_fn(void *ctx, int mode) { (void)ctx; (void)mode; ops_dpms++; return 0; }
/* Continuation 20: the module's power path (ATI KMS LeaveVT/EnterVT). */
static unsigned ops_leaves, ops_enters;
static int ops_leave_error, ops_enter_error;
static int ops_power(void *ctx, bool resume)
{
    assert(ctx == &ops_stops && changing && display_kms_attached() && fbdev_native_attached());
    /* No firmware video beside the module, before or after its power call. */
    assert(!fbdev_firmware_ready());
    if (resume) { ops_enters++; step('E'); return ops_enter_error; }
    ops_leaves++; step('L'); return ops_leave_error;
}
static struct accel_ops kms_ops = {.ctx = &ops_stops, .stop = ops_stop, .cpu_ready = ops_cpu_ready,
    .capabilities = ops_caps, .sync = ops_sync, .dpms = ops_dpms_fn, .power = ops_power};
static unsigned front_accesses;
static int front_access(void *ctx, fbdev_native_map_fn map, void *map_ctx)
{
    const struct fb_device *frame = ctx;
    /* fail_step 3: the BO is busy at the attach's proof (publication's was the first). */
    if (fail_step == 3 && ++front_accesses == 2) return -EBUSY;
    struct fb_device actual = *frame;
    actual.mapped = front_vram;
    return map(map_ctx, &actual, VMM_CACHE_WC);
}
static struct fb_device front;
static bool dma_stopped(int h, gen_t g) { assert(h == lease.handle && g == lease.generation); dma_proofs++; step('q'); return true; }
static int undo(bool *owed)
{
    if (published) { assert(!fbdev_native_withdraw(&lease, publication)); published = false; step('w'); }
    if (have_lease) {
        int e = fbdev_aperture_quiesce(&lease, dma_stopped);
        assert(!e);
        *owed = true;
    }
    return 0;
}
static int power_attach = 1;
static const struct accel_ops *power_accel;
static int handover(void *ctx, const struct fb_device *firmware, bool *owed)
{
    assert(ctx == &lease && changing && !fbdev_get()->present && switching && owed && !*owed);
    handovers_run++; step('H');
    if (fail_step == 1) return -EIO;                         /* nothing touched */
    int e = fbdev_change_take_aperture(0xE0000000u, APERTURE_BYTES, "kms-test", &lease);
    if (e) return e;
    have_lease = true;
    assert(!registry_activate(lease.handle, lease.generation));
    front = *firmware;
    front.phys = 0xE0000000u + FRONT_OFFSET; front.mapped = NULL; front.present = false;
    front.pitch = firmware->width * 4u; front.size = front.pitch * front.height;
    if (fail_step == 2) { undo(owed); return -ENODEV; }      /* the module refused after the lease */
    e = fbdev_native_publish(&lease, &front, front_access, &front, &publication);
    if (e) { undo(owed); return e; }
    published = true;
    /* fail_step 4 (fx-chromefin part 14, review r6 finding 3): the terminal
     * power stop (shutdown/restart) runs inside this native change, between
     * publication and attach; nothing re-arms the display after it. */
    if (fail_step == 4) {
        assert(!fbdev_power_stop(0) && power_stopped && changing && !acceleration);
        power_attach = fbdev_native_attach(&lease, publication, 0, &kms_ops);
        power_accel = acceleration;
        if (!power_attach) return 0;   /* the defect: an accelerator installed after the stop */
        undo(owed); return power_attach;
    }
    e = fbdev_native_attach(&lease, publication, 0, &kms_ops);
    if (e) { undo(owed); return e; }
    step('A');
    return 0;
}
static int handback(void *ctx)
{
    assert(ctx == &lease && changing && !fbdev_get()->present && !fbdev_native_attached());
    handbacks_run++; step('B');
    if (handback_error) {
        if (handback_cannot_reattach) return handback_error;
        assert(!fbdev_native_attach(&lease, publication, 0, &kms_ops));
        return handback_error;
    }
    assert(!fbdev_native_withdraw(&lease, publication)); published = false; step('w');
    return fbdev_aperture_quiesce(&lease, dma_stopped);
}
static int restore_frame(void *ctx, const struct fb_device *confirmed)
{
    assert(ctx == &lease && fbdev_firmware_ready());
    restores_run++; step('R');
    if (restore_error) return restore_error;
    int e = fbdev_aperture_restore(&lease, confirmed);
    if (!e) have_lease = false;
    return e;
}
/* fx-r300 c23 (design 21.38): a present lease's mode through the provider's
 * running server (RandR 1.2 RRSetCrtcConfig on the same front): the frame is
 * the front's top-left window at the front's pitch. The model offers the
 * screen's 1024x768 and 640x480 at 32 bpp. */
static int mode_error;
static bool mode_cannot_reattach;
static unsigned modes_run;
static struct fb_device whole_front;
static int mode_valid(void *ctx, const struct fb_device *t)
{
    assert(ctx == &lease && display_kms_attached());
    return t && t->bpp == 32 && ((t->width == 640 && t->height == 480) || (t->width == 1024 && t->height == 768)) ?
        0 : -EOPNOTSUPP;
}
static int mode(void *ctx, const struct fb_device *t)
{
    assert(ctx == &lease && changing && !fbdev_get()->present && !fbdev_native_attached() && switching);
    modes_run++; step('M');
    if (mode_valid(ctx, t)) return -EOPNOTSUPP;
    if (mode_error) {
        if (!mode_cannot_reattach) assert(!fbdev_native_attach(&lease, publication, 0, &kms_ops));
        return mode_error;
    }
    assert(!fbdev_native_withdraw(&lease, publication)); published = false; step('w');
    if (!whole_front.width) whole_front = front;
    front.width = t->width; front.height = t->height; front.size = whole_front.pitch * t->height;
    front.mode_id = t->mode_id;
    int e = fbdev_native_publish(&lease, &front, front_access, &front, &publication);
    if (!e) { published = true; e = fbdev_native_attach(&lease, publication, 0, &kms_ops); }
    if (!e) step('A');
    return e;
}
static const struct display_kms_provider provider = {.id = "kms-test", .ctx = &lease,
    .handover = handover, .handback = handback, .restore = restore_frame};
static const struct display_kms_provider randr_provider = {.id = "kms-test", .ctx = &lease,
    .handover = handover, .handback = handback, .restore = restore_frame, .mode_valid = mode_valid, .mode = mode};

static void kms_fixture(void)
{
    fixture();
    memset(&lease, 0, sizeof(lease)); publication = 0; have_lease = published = false;
    fail_step = handback_error = restore_error = 0; handback_cannot_reattach = false; front_accesses = 0;
    ops_stops = ops_dpms = handovers_run = handbacks_run = restores_run = dma_proofs = views_open = 0;
    ops_leaves = ops_enters = 0; ops_leave_error = ops_enter_error = 0; kms_ops.power = ops_power;
    memset(&kms_firmware_frame, 0, sizeof(kms_firmware_frame));
    steps[0] = 0;
    kms = NULL; kms_attached = kms_returned = kms_latched = false; kms_failures = kms_handovers = kms_handbacks = 0;
    aperture_phase = APERTURE_NONE; memset(&native_front, 0, sizeof(native_front));
    memset(&scanout, 0, sizeof(scanout)); scanout_clip = SCANOUT_CLIP_EMPTY;
}
static void attached(void)
{
    assert(display_kms_attached() && fbdev_native_attached() && !changing && !switching);
    assert(fbdev_get()->present && fbdev_get()->phys == 0xE0000000u + FRONT_OFFSET && fbdev_get()->mode_id == 0x118);
    assert(fbdev_get()->mapped == window && acceleration == &kms_ops && !fbdev_firmware_ready());
}
int main(void)
{
    if (fbdev_buffers_reserve()) return 1;
    front_vram = calloc(1, 4u << 20); assert(front_vram);

    /* Registration, then the hand-over on the display worker. */
    kms_fixture();
    struct display_kms_provider bad = provider; bad.restore = NULL;
    assert(display_kms_register(NULL) == -EINVAL && display_kms_register(&bad) == -EINVAL);
    assert(!display_kms_register(&provider) && kms == &provider && watchdog);
    struct display_kms_provider other_provider = provider;
    assert(display_kms_register(&other_provider) == -EBUSY);
    unsigned before = display_change_counter();
    display_watchdog_poll();
    attached();
    assert(!strcmp(steps, "HmA") && handovers_run == 1 && !switches && display_change_counter() == before + 1);
    /* The desktop draws into the front straight away (P1). */
    uint32_t rgb = 0x00FF8000;
    struct fb_surface s = {&rgb, 1, 1, 4, 4}; struct fb_rect r = {0, 0, 1, 1};
    assert(!fbdev_present(&s, &r) && window[0] == 0x00 && window[1] == 0x80 && window[2] == 0xFF);
    display_watchdog_poll(); assert(handovers_run == 1);      /* attached: no second hand-over */
    assert(display_kms_unregister(&provider) == -EBUSY);
    assert(display_slot_references((uint32_t)(uintptr_t)&provider, (uint32_t)(uintptr_t)&provider + 1) == 1);
    /* Firmware-only operations that set no mode are refused, not run under
     * the module; the accelerator's own DPMS serves the monitor. */
    assert(monitor_power(&desktop, 2) == 0 && ops_dpms == 1 && !switches);
    assert(monitor_power(&desktop, -1) == 0 && ops_dpms == 2);
    kms_ops.dpms = NULL;
    assert(monitor_power(&desktop, 2) == -EBUSY && !switches && display_kms_attached());
    kms_ops.dpms = ops_dpms_fn;

    /* A desktop mode change hands back first: ops stop, withdraw, DMA-stop
     * proof, then the video BIOS, then the provider's aperture restore. */
    steps[0] = 0;
    assert(!display_set(&desktop, 0x111) && switches == 1 && called[0] == 0x111);
    assert(!strcmp(steps, "sBwqR") && handbacks_run == 1 && restores_run == 1 && dma_proofs == 1);
    assert(!display_kms_attached() && !fbdev_native_attached() && aperture_phase == APERTURE_NONE && !kms_returned);
    assert(fbdev_get()->mode_id == 0x111 && fbdev_get()->phys == 0xE1000003 && fbdev_get()->present);
    assert(resources[fbdev_get()->handle].state == RS_ACTIVE && !strcmp(resources[fbdev_get()->handle].owner, "fbdev"));
    assert(!views_open);
    /* The worker waits for the desktop's frame, then hands over again. */
    display_watchdog_poll(); assert(handovers_run == 1);
    display_frame_complete(fbdev_get()->generation, true);
    steps[0] = 0;
    display_watchdog_poll();
    assert(handovers_run == 2 && !strcmp(steps, "HmA") && display_kms_attached() && fbdev_get()->mode_id == 0x111);
    puts("PASS P2 KMS hand-over on the display worker, desktop draws into the front, DPMS through the module, mode change hands back (stop, withdraw, DMA proof, BIOS, aperture restore) and over again");

    /* A refused hand-back re-attaches: no firmware call beside the module. */
    kms_fixture();
    assert(!display_kms_register(&provider)); display_watchdog_poll(); attached();
    handback_error = -EBUSY; steps[0] = 0;
    assert(display_set(&desktop, 0x111) == -EIO && !switches && !strcmp(steps, "sBm"));
    attached();
    assert(!kms_latched && !kms_returned);
    handback_error = 0;
    /* A hand-back that can neither finish nor re-attach latches the provider
     * off and leaves no firmware call behind it. */
    handback_error = -EIO; handback_cannot_reattach = true;
    assert(display_set(&desktop, 0x111) == -EIO && !switches);
    assert(!display_kms_attached() && kms_latched && !fbdev_firmware_ready());
    puts("PASS P2 refused hand-back re-attaches with no BIOS call; an unrecoverable one latches the provider and keeps firmware closed");

    /* Hand-over failures: nothing touched (the firmware frame re-committed)
     * and after the lease (quiesced, then the BIOS mode set and restore). */
    kms_fixture(); fail_step = 1;
    assert(!display_kms_register(&provider)); display_watchdog_poll();
    assert(handovers_run == 1 && kms_failures == 1 && !kms_latched && !switches);
    assert(fbdev_get()->present && fbdev_get()->mode_id == 0x118 && fbdev_get()->phys == 0xE0000000u && !changing && !switching);
    fail_step = 2; steps[0] = 0;
    display_watchdog_poll();
    assert(handovers_run == 2 && !strcmp(steps, "HqR") && switches == 1 && called[0] == 0x118);
    assert(kms_failures == 2 && kms_latched && !kms_returned && aperture_phase == APERTURE_NONE);
    assert(fbdev_get()->present && fbdev_get()->mode_id == 0x118 && fbdev_get()->phys == 0xE0000000u && !changing);
    fail_step = 0; display_watchdog_poll(); assert(handovers_run == 2);   /* latched: VESA keeps it */
    assert(!display_kms_unregister(&provider) && !kms && !kms_latched);
    puts("PASS P2 failed hand-overs: untouched device re-committed, quiesced lease returned through the BIOS and restore, latched after two");

    /* Attach refused after publication: withdraw, quiesce, firmware back. */
    kms_fixture(); fail_step = 3;
    assert(!display_kms_register(&provider)); display_watchdog_poll();
    assert(!strcmp(steps, "HwqR") && kms_failures == 1 && !display_kms_attached() && !views_open);
    assert(fbdev_get()->present && fbdev_get()->mode_id == 0x118 && aperture_phase == APERTURE_NONE);
    /* A failed firmware restore keeps the change for the next transaction. */
    kms_fixture();
    assert(!display_kms_register(&provider)); display_watchdog_poll(); attached();
    restore_error = -EIO; steps[0] = 0;
    assert(display_set(&desktop, 0x111) == -EIO && kms_returned && changing && !fbdev_get()->present);
    assert(!strcmp(steps, "sBwqRR"));                        /* the mode, then the rollback's restore */
    display_watchdog_poll(); assert(handovers_run == 1);     /* never hands over a returned scanout */
    assert(monitor_power(&desktop, 2) == -EBUSY);
    restore_error = 0; steps[0] = 0;
    assert(display_set(&desktop, 0x118) == -ENODEV);         /* no frame: the recovery ladder's job */
    assert(!recover_mode(0x118, false) && !strcmp(steps, "R") && !kms_returned && !changing);
    assert(fbdev_get()->present && fbdev_get()->mode_id == 0x118 && fbdev_get()->phys == 0xE0000000u);
    puts("PASS P2 attach refusal undone, failed firmware restore continued by the next transaction");

    /* fx-chromefin part 14 (review r6 finding 3): fbdev_native_attach is the
     * common attach of every native (KMS) scanout; after a terminal power
     * stop inside the change it refuses with -EBUSY, so no accelerator is
     * installed and the latch stays (changing, power_stopped). */
    kms_fixture(); fail_step = 4; power_attach = 1; power_accel = NULL;
    assert(!display_kms_register(&provider)); display_watchdog_poll();
    assert(handovers_run == 1 && power_attach == -EBUSY && !power_accel && !acceleration);
    assert(!fbdev_native_attached() && !display_kms_attached() && aperture_phase != APERTURE_SCANOUT);
    assert(power_stopped && changing && !published);
    /* The terminal latch is reset only by this new-boot fixture. */
    power_stopped = false; render3d_shutdown = false; changing = false; fail_step = 0;
    puts("PASS chromefin P14 native attach refused after the terminal power stop: -EBUSY, no accelerator, latch kept");

    /* ---- Continuation 20, item 1: the DOS full screen while attached ----
     * The entry hands the scanout back inside the full-screen transaction
     * (ops stop, withdraw, DMA proof) before the video BIOS runs the DOS
     * mode; the return restores the firmware frame the hand-over replaced
     * (not the module's front: its pitch and base differ) through the
     * provider's aperture restore; the worker hands over again only after
     * the desktop's first frame. */
    kms_fixture();
    assert(!display_kms_register(&provider)); display_watchdog_poll(); attached();
    const struct fb_device firmware_frame = kms_firmware_frame;
    assert(firmware_frame.phys == 0xE0000000u && firmware_frame.pitch != fbdev_get()->pitch);
    steps[0] = 0;
    assert(!display_fullscreen_begin(0x13));
    assert(!strcmp(steps, "sBwq") && suspended && fullscreen_display && !fullscreen_native);
    assert(!display_kms_attached() && kms_returned && !fbdev_native_attached() && !fbdev_get()->present);
    assert(!switches && !restores_run);                       /* the DOS mode is the BIOS's, not a desktop switch */
    display_watchdog_poll(); assert(handovers_run == 1);      /* never during the DOS session */
    assert(!display_fullscreen_end());
    assert(!strcmp(steps, "sBwqR") && restores_run == 1 && !switches && !suspended && !kms_returned);
    assert(fbdev_get()->present && fbdev_get()->phys == firmware_frame.phys && fbdev_get()->pitch == firmware_frame.pitch);
    assert(aperture_phase == APERTURE_NONE && awaiting_frame && !views_open);
    assert(!strcmp(resources[fbdev_get()->handle].owner, "fbdev"));
    display_watchdog_poll(); assert(handovers_run == 1);      /* waits for the desktop's frame */
    display_frame_complete(fbdev_get()->generation, true);
    steps[0] = 0; display_watchdog_poll();
    assert(handovers_run == 2 && !strcmp(steps, "HmA")); attached();
    puts("PASS C20 DOS full screen while attached: hand-back before the BIOS DOS mode, return through the provider's restore of the firmware frame, hand-over again after the desktop's frame");

    /* A refused hand-back at DOS entry: the provider re-attaches, no video
     * BIOS call runs, the grant is resumed and the VM stays windowed. */
    kms_fixture();
    assert(!display_kms_register(&provider)); display_watchdog_poll(); attached();
    handback_error = -EBUSY; steps[0] = 0;
    assert(display_fullscreen_begin(0x13) == -EBUSY);       /* transient: the parked VM retries */
    assert(!strcmp(steps, "sBm") && !suspended && !fullscreen_display && !switches);
    attached();
    handback_error = -EIO; steps[0] = 0;
    assert(display_fullscreen_begin(0x13) == DISPLAY_FULLSCREEN_WINDOWED && fullscreen_refusal == -EIO);
    assert(!strcmp(steps, "sBm") && !suspended && !fullscreen_display && !switches);
    attached();
    handback_error = 0;
    puts("PASS C20 refused hand-back at DOS entry: re-attached, no BIOS call; busy is retried, a module error continues windowed");

    /* A failed provider restore at the DOS return: the fallback mode set
     * continues the returned change through the provider's restore. */
    kms_fixture();
    assert(!display_kms_register(&provider)); display_watchdog_poll(); attached();
    assert(!display_fullscreen_begin(0x13));
    restore_error = -EIO; steps[0] = 0;
    assert(display_fullscreen_end() == -EIO && kms_returned && !fbdev_get()->present);
    assert(!strcmp(steps, "RR") && switches == 1 && called[0] == 0x118);
    restore_error = 0; steps[0] = 0;
    assert(!recover_mode(0x118, false) && !strcmp(steps, "R") && !kms_returned && fbdev_get()->present);
    assert(fbdev_get()->phys == firmware_frame.phys && aperture_phase == APERTURE_NONE);
    puts("PASS C20 failed restore at the DOS return: fallback through the provider, then the recovery ladder");

    /* ---- Continuation 20, item 1: the kept power path while attached ----
     * Decision 3 (follow Linux: radeon_suspend_kms/resume_kms with
     * drm_fb_helper_set_suspend; ATI KMS LeaveVT/EnterVT): the module's
     * power path alone, no firmware state save or restore beside it, the
     * scanout kept attached across the cycle. */
    kms_fixture();
    assert(!display_kms_register(&provider)); display_watchdog_poll(); attached();
    unsigned frame_generation = fbdev_get()->generation;
    steps[0] = 0;
    assert(!display_power_suspend());
    assert(!strcmp(steps, "L") && ops_leaves == 1 && !power_state_saves && suspended && changing && switching);
    assert(display_kms_attached() && fbdev_native_attached() && !fbdev_firmware_ready());
    assert(display_set(&desktop, 0x111) == -EBUSY && !switches);       /* no mode change in the cycle */
    display_watchdog_poll(); assert(handovers_run == 1 && handbacks_run == 0);
    assert(!display_power_resume());
    assert(!strcmp(steps, "LE") && ops_enters == 1 && !power_state_restores && !suspended && !switches);
    attached();
    assert(fbdev_get()->generation == frame_generation && !handbacks_run && !restores_run);
    puts("PASS C20 kept power path while attached: module LeaveVT/EnterVT only, no firmware state save/restore, scanout and generation kept");

    /* The module refuses the suspend: the suspend aborts (no firmware stop
     * path beside a live module), the grant resumes, nothing handed back. */
    kms_fixture();
    assert(!display_kms_register(&provider)); display_watchdog_poll(); attached();
    ops_leave_error = -EBUSY; steps[0] = 0;
    assert(display_power_suspend() == -EBUSY);
    assert(!strcmp(steps, "L") && !suspended && !power_state_saves && !switches && !handbacks_run);
    attached();
    ops_leave_error = -EIO;
    assert(display_power_suspend() == -EIO && !suspended && !power_display_saved);
    attached();
    /* The module's own error is the suspend's (Linux returns the driver's
     * pm callback error); never the firmware stop path's refusal. */
    ops_leave_error = -EOPNOTSUPP; steps[0] = 0;
    assert(display_power_suspend() == -EOPNOTSUPP && !strcmp(steps, "L") && !suspended && !switches);
    attached();
    /* An accelerator without a power path cannot keep the module: refused. */
    ops_leave_error = 0; kms_ops.power = NULL;
    assert(display_power_suspend() == -EBUSY && !suspended && !power_state_saves && !handbacks_run);
    attached();
    kms_ops.power = ops_power;
    puts("PASS C20 refused module suspend aborts the suspend: no firmware save, no hand-back, grant resumed");

    /* EnterVT fails on resume: the accelerator is dropped and the recovery
     * of the mode hands the scanout back to the firmware frame. */
    kms_fixture();
    assert(!display_kms_register(&provider)); display_watchdog_poll(); attached();
    assert(!display_power_suspend());
    ops_enter_error = -EIO; steps[0] = 0;
    assert(!display_power_resume());
    assert(!strcmp(steps, "EBwqR") && !acceleration && !display_kms_attached() && !kms_returned);
    assert(switches == 1 && called[0] == 0x118 && !power_state_restores && !suspended);
    assert(fbdev_get()->present && fbdev_get()->phys == firmware_frame.phys && aperture_phase == APERTURE_NONE);
    puts("PASS C20 failed module resume: accelerator dropped, scanout handed back through the recovery ladder");

    /* ---- fx-r300 c23 (design 21.38): a full-screen game's mode through the
     * provider's running server ----
     * A present lease at 640x480x32 on the attached 1024x768x32 KMS screen:
     * the display stops the ops and calls the provider's mode, which shows
     * the CRTC's window of the same front; no hand-back, no video BIOS. The
     * lease's return sets the desktop's mode the same way. */
    kms_fixture(); mode_error = 0; mode_cannot_reattach = false; modes_run = 0; whole_front.width = 0;
    g_boot.display.modes[g_boot.display.mode_count++] = (struct ciuki_boot_display_mode){0x112, 640, 480, 32, 2560, 1, 0};
    assert(!display_kms_register(&randr_provider)); display_watchdog_poll(); attached();
    const uint32_t desk_pitch = fbdev_get()->pitch, desk_phys = fbdev_get()->phys;
    const gen_t desk_generation = fbdev_get()->generation;
    steps[0] = 0;
    int lease_set = display_set_for_present(&desktop, 0x112, true);
    if (lease_set || strcmp(steps, "sMwmA"))
        fprintf(stderr, "c23 lease: %d steps=%s modes=%u handbacks=%u switches=%u kms_modes=%u\n", lease_set, steps,
                modes_run, handbacks_run, switches, kms_modes);
    assert(!lease_set);
    assert(!strcmp(steps, "sMwmA") && modes_run == 1 && !handbacks_run && !switches && kms_modes == 1);
    assert(display_kms_attached() && fbdev_native_attached() && !changing && !switching && !kms_returned);
    assert(fbdev_get()->width == 640 && fbdev_get()->height == 480 && fbdev_get()->pitch == desk_pitch &&
           fbdev_get()->phys == desk_phys && fbdev_get()->mode_id == 0x112 && fbdev_get()->present);
    assert(fbdev_get()->generation == desk_generation && acceleration == &kms_ops && !fbdev_firmware_ready());
    /* The game draws through the lease's frame into the front. */
    assert(!fbdev_present(&s, &r) && window[0] == 0x00 && window[1] == 0x80 && window[2] == 0xFF);
    steps[0] = 0;
    assert(!display_set_for_present(&desktop, 0x118, true));
    assert(!strcmp(steps, "sMwmA") && modes_run == 2 && !handbacks_run && !switches && kms_modes == 2);
    attached();
    assert(fbdev_get()->width == 1024 && fbdev_get()->height == 768 && fbdev_get()->pitch == desk_pitch);
    puts("PASS c23 a present lease's mode through the KMS provider's server (kms-randr): no hand-back, no BIOS, the CRTC window of the same front, the return the same way");
    /* A refusal that re-attached the previous mode fails the request only. */
    mode_error = -EIO; steps[0] = 0;
    assert(display_set_for_present(&desktop, 0x112, true) == -EIO && !strcmp(steps, "sMm") && !switches);
    attached(); assert(!kms_latched && fbdev_get()->width == 1024);
    /* What the server cannot show (16 bpp) keeps c22's path: hand-back and BIOS. */
    mode_error = 0; steps[0] = 0;
    assert(!display_set_for_present(&desktop, 0x111, true));
    assert(!strncmp(steps, "sBwq", 4) && handbacks_run == 1 && switches == 1 && called[0] == 0x111);
    assert(!display_kms_attached() && fbdev_get()->mode_id == 0x111);
    /* A refusal that left no frame latches the provider, as a failed hand-back. */
    kms_fixture(); modes_run = 0; whole_front.width = 0;
    g_boot.display.modes[g_boot.display.mode_count++] = (struct ciuki_boot_display_mode){0x112, 640, 480, 32, 2560, 1, 0};
    assert(!display_kms_register(&randr_provider)); display_watchdog_poll(); attached();
    mode_error = -EIO; mode_cannot_reattach = true;
    int latched_set = display_set_for_present(&desktop, 0x112, true);
    if (latched_set != -EIO || switches)
        fprintf(stderr, "c23 latch: %d steps=%s switches=%u modes=%u\n", latched_set, steps, switches, modes_run);
    assert(latched_set == -EIO && !switches);
    assert(!display_kms_attached() && kms_latched && !fbdev_firmware_ready());
    mode_error = 0; mode_cannot_reattach = false;
    g_boot.display.mode_count--;
    puts("PASS c23 a mode refusal that re-attached fails the request only; 16 bpp keeps the hand-back and BIOS; a refusal without a frame latches the provider");

    free(front_vram); free(aperture); free(window); free(firmware_window);
    puts("display KMS scanout host tests: PASS");
    return 0;
}
