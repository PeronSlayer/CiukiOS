/* fx-kmod K1, display class: the hand-back of a module binding (KM10.6), the
 * four outcomes, the reversible phase, retained-pointer copies and clears
 * (KM10.7.1 display rows), through the production fbdev.c and display.c of the
 * display_test.c harness. The loader and the video registry's module
 * entries are fakes defined here (they are weak in the production sources).
 * Build: scripts/test/host_kmod_tests.sh (ASan/UBSan). SPDX-License-Identifier: GPL-2.0-only */
#define main display_test_main
#include "display_test.c"
#undef main
#include <ciuki/kmod.h>

static unsigned failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* ---- fakes: the loader and the registry's binding ---- */
static const struct kmod_class_ops *registered_ops;
static unsigned registered_class, registrations;
void kmod_class_register(unsigned class_id, const struct kmod_class_ops *ops)
{ registered_class = class_id; registered_ops = ops; registrations++; }
static unsigned commit_points;
void kmod_unbind_commit_point(struct kmod_binding b) { (void)b; commit_points++; event(99); }
static struct kmod_manifest_header fake_header = {.module_count = 1};
static struct kmod_manifest_module fake_modules[1] = {{.name = "CIRRUS.CKM"}};
static struct kmod_manifest fake_manifest = {.header = &fake_header, .modules = fake_modules};
const struct kmod_manifest *kmod_manifest(void) { return &fake_manifest; }
int kmod_binding_module(struct kmod_binding b) { (void)b; return 0; }
static bool fake_bound;
static const struct display_binding_ref fake_ref = {3, 7};
static const struct kmod_binding fake_binding = {3, 7};
bool display_driver_binding(struct display_binding_ref *out)
{ if (!fake_bound) return false; *out = fake_ref; return true; }
static unsigned unbind_calls, exclusion_clears;
void display_driver_unbind(void) { fixture_bound_driver = NULL; unbind_calls++; }
void display_driver_exclusions_clear(void) { exclusion_clears++; }
static int verify_result;
int display_driver_verify_companion(uint32_t provider, const void *ops, const struct kmod_device *dev)
{ (void)provider; (void)ops; (void)dev; return verify_result; }
unsigned display_driver_slot_references(uint32_t lo, uint32_t hi)
{
    (void)lo; (void)hi;
    return 0;
}

static const struct display_driver real_driver = {.id = "cirrus", .reset_access = "test-reset", .display_reset = test_hardware_reset};
static const struct display_mode_provider fake_provider;

static const struct kmod_class_ops *ops(void) { return registered_ops; }
static void bound_fixture(void)
{
    fixture();
    kmod_record_count = 0; memset(kmod_records, 0, sizeof(kmod_records));
    adapter = &real_driver; accel_ports_owned = true; acceleration = &test_acceleration;
    accel_recovered_2d = &real_driver; scanout_ops = &test_acceleration; lease_flip.ops = &test_acceleration;
    module_page.ops = &test_acceleration; render3d_pin_acceleration = 0;
    unbind_blocked = false; unbind_live = false; unbind_commit_armed = false; accel_blocked = quarantine_block = false;
    fake_bound = true; unbind_calls = commit_points = 0;
}
static const char *last_record(void) { return kmod_record_count ? kmod_records[(kmod_record_count - 1) % 8] : ""; }
static bool settled_clear(void)
{
    return !adapter && !acceleration && !accel_recovered_2d && !scanout_ops && !lease_flip.ops && !module_page.ops &&
           !render3d_pin_acceleration && !render3d_cancel_prepare && !fullscreen_provider && !present_provider;
}
static int hand_back(const char **reason)
{
    const struct kmod_class_ops *o = ops();
    const char *r = 0;
    if (o->query(fake_binding, &r)) { if (reason) *reason = r; return 100; }
    int f = o->fence(fake_binding, &r);
    if (f == KMOD_FENCE_REFUSED) { if (reason) *reason = r; return 101; }
    int e = o->stop(fake_binding, &r);
    if (reason) *reason = r;
    return e;
}
static unsigned seq_index_of(unsigned event_number)
{
    for (unsigned i = 0; i < sequence_count; i++) if (sequence[i] == event_number) return i;
    return UINT32_MAX;
}

static void registration_test(void)
{
    fixture();
    fbdev_kmod_register(); fbdev_kmod_register();
    CHECK(registrations == 1 && registered_class == CKM_DISPLAY && registered_ops);
    CHECK(registered_ops->verify && registered_ops->query && registered_ops->fence && registered_ops->stop &&
          registered_ops->clear && registered_ops->slot_references && registered_ops->rebind);
    const char *field = 0;
    verify_result = -1;
    CHECK(registered_ops->verify(0, &real_driver, 0, &field) == -1 && field && !strcmp(field, "companion"));
    verify_result = 0; field = 0;
    CHECK(!registered_ops->verify(0, &real_driver, 0, &field) && !field);
    puts("PASS kmod display: class registered once with verify/query/fence/stop/clear/slot_references/rebind; companion disagreement reports field=companion");
}
static void normal_test(void)
{
    bound_fixture();
    const char *reason = 0;
    CHECK(!hand_back(&reason));
    /* The commit point (record + checkpoint) comes before the accelerator's stop. */
    CHECK(commit_points >= 1 && accel_stops == 1 && seq_index_of(99) < seq_index_of(0));
    CHECK(settled_clear() && unbind_calls == 1 && recovery.state == CIUKI_DISPLAY_RECOVERY_NORMAL);
    CHECK(!changing && !switching && fbdev_get()->present && fbdev_get()->mode_id == 0x118);
    CHECK(unbind_blocked && accel_blocked && !unbind_live);
    CHECK(strstr(last_record(), "handback name=CIRRUS.CKM result=0 mode=280 state=normal"));
    ops()->clear(fake_binding); CHECK(settled_clear() && unbind_calls == 2);   /* step 5 is idempotent */
    /* 2D stays blocked: a later change does not restart the old driver. */
    CHECK(!fbdev_change_begin()); fbdev_change_end(); CHECK(accel_blocked && !adapter);
    puts("PASS kmod display hand-back NORMAL: commit point before stop, firmware desktop mode, every retained slot clear, 2D blocked, [kmod] handback record");
}
static void reset_retry_test(void)
{
    bound_fixture();
    fail_desktop_only = true; reset_repairs = true;
    CHECK(!hand_back(0));
    CHECK(hardware_reset_calls == 1 && text_calls == 0 && recovery.state == CIUKI_DISPLAY_RECOVERY_NORMAL);
    CHECK(strstr(last_record(), "state=normal") && settled_clear());
    puts("PASS kmod display hand-back: firmware fails, display_reset runs, the retry succeeds (NORMAL)");
}
static void safe_then_text_test(void)
{
    bound_fixture();
    fail_desktop_only = true;
    CHECK(!hand_back(0));
    CHECK(recovery.state == CIUKI_DISPLAY_RECOVERY_SAFE && fbdev_get()->mode_id == 0x111 && text_calls == 0);
    CHECK(strstr(last_record(), "state=safe") && settled_clear() && !switching && !changing);
    /* The safe mode fails too: VGA text. The binding ends; nothing assumes a framebuffer. */
    bound_fixture();
    fail_desktop_only = fail_safe_only = true;
    CHECK(!hand_back(0));
    CHECK(text_calls == 1 && recovery.state == CIUKI_DISPLAY_RECOVERY_TEXT && !fbdev_get()->present && !fbdev_get()->mapped);
    CHECK(text_neutral_calls == 1 && strstr(text_neutral_last, "Press F5 to retry graphics"));   /* fx-chromerec Part 9 */
    CHECK(strstr(last_record(), "state=text") && settled_clear() && unbind_calls == 1 && accel_blocked);
    CHECK(!switching && !changing && !adapter);
    /* The desktop does not resume: a mode change still finds 2D blocked and no adapter. */
    CHECK(ops()->rebind(&(struct kmod_device){0}, &(struct kmod_error){0}) == -EAGAIN);   /* no volume bound in this fixture */
    puts("PASS kmod display hand-back: SAFE (640x480x16) then TEXT; in TEXT the binding ends, no adapter, no mapping, record state=text");
}
static void blocked_test(void)
{
    bound_fixture();
    fail_desktop_only = fail_safe_only = true; text_error = -EIO;
    const char *reason = 0;
    int e = hand_back(&reason);
    CHECK(e != 0 && e < 100 && reason && !strcmp(reason, "handback"));
    CHECK(recovery.state == CIUKI_DISPLAY_RECOVERY_BLOCKED && strstr(last_record(), "state=blocked"));
    /* The binding is kept: nothing cleared, the registry never told. */
    CHECK(adapter == &real_driver && unbind_calls == 0 && accel_blocked && !changing && !switching);
    text_error = 0;
    puts("PASS kmod display hand-back BLOCKED: refused with reason=handback, binding kept, nothing cleared, 2D blocked");
}
static void reversible_refusal_test(void)
{
    bound_fixture();
    /* A transient stop (-EBUSY) refuses at the fence with busy_change and changes nothing. */
    accel_stop_error = -EBUSY;
    uint32_t serial = recovery.serial;
    const char *reason = 0;
    struct kmod_binding b = fake_binding;
    CHECK(!ops()->query(b, &reason));
    CHECK(ops()->fence(b, &reason) == KMOD_FENCE_REFUSED && reason && !strcmp(reason, "busy_change"));
    CHECK(recovery.serial == serial && recovery.state == 0);          /* no recovery state recorded */
    CHECK(!changing); CHECK(!switching); CHECK(!unbind_blocked); CHECK(!accel_blocked); CHECK(!unbind_live);
    CHECK(adapter == &real_driver && acceleration == &test_acceleration && accel_recovered_2d == &real_driver);
    CHECK(scanout_ops == &test_acceleration && lease_flip.ops == &test_acceleration && unbind_calls == 0);
    CHECK(!kmod_record_count);                                         /* nothing logged by the class */
    /* The engine runs again after the refusal: the same request now succeeds. */
    accel_stop_error = 0;
    CHECK(!hand_back(0) && settled_clear());
    puts("PASS kmod display reversible phase: a transient stop refuses with busy_change, state unchanged, no recovery state; the retry succeeds");
}
static void unsafe_stop_reset_test(void)
{
    /* A settled non-transient stop failure on an unsafe engine: the fence is
     * past the point of no return and the ladder's qualified reset runs. */
    bound_fixture();
    accel_stop_error = -EIO; accel_safe = false;
    CHECK(!hand_back(0) && hardware_reset_calls == 1 && recovery.state == CIUKI_DISPLAY_RECOVERY_NORMAL && settled_clear());
    bound_fixture();
    accel_stop_error = -EIO; accel_safe = false; hardware_reset_error = -EIO;
    const char *reason = 0;
    CHECK(hand_back(&reason) != 0 && recovery.state == CIUKI_DISPLAY_RECOVERY_BLOCKED && adapter == &real_driver);
    CHECK(!switching && !changing && accel_blocked);
    hardware_reset_error = 0;
    puts("PASS kmod display hand-back: an unsafe stop goes to the qualified reset (NORMAL), a failed reset ends BLOCKED with the binding kept");
}
static void query_test(void)
{
    const struct { const char *label; } none = {0}; (void)none;
    struct kmod_binding b = fake_binding;
    const char *reason;
#define EXPECT_BUSY(setup, undo, label) do { bound_fixture(); setup; reason = 0; \
    CHECK(ops()->query(b, &reason) == 1 && reason && !strcmp(reason, label)); undo; \
    CHECK(adapter && !changing && !switching && !unbind_blocked); } while (0)
    EXPECT_BUSY(busy = true, busy = false, "busy_fullscreen");
    EXPECT_BUSY(fullscreen_display = true, fullscreen_display = false, "busy_fullscreen");
    EXPECT_BUSY(present_provider = &fake_provider, present_provider = 0, "busy_fullscreen");
    EXPECT_BUSY(check_display = true, check_display = false, "busy_selftest");
    EXPECT_BUSY(switching = true, switching = false, "busy_change");
    EXPECT_BUSY(render3d_preparing = true, render3d_preparing = false, "busy_3d");
    EXPECT_BUSY(render3d_pin_acceleration = &test_acceleration, render3d_pin_acceleration = 0, "busy_3d");
    EXPECT_BUSY(accel_queued = true, accel_queued = false, "busy_change");
    EXPECT_BUSY(accel_initializing = true, accel_initializing = false, "busy_change");
    bound_fixture(); reason = 0;
    CHECK(!ops()->query(b, &reason) && !reason);
    /* A handle that is not the registry's binding has nothing to protect. */
    CHECK(!ops()->query((struct kmod_binding){9, 9}, &reason));
    puts("PASS kmod display query: busy_fullscreen, busy_selftest, busy_change, busy_3d each refuse with no side effect");
}
static void retained_strings_test(void)
{
    /* Copy on retain (KM10.7 rule 1): a driver's recover why/trigger and the
     * step name are copied; poisoning the original storage changes nothing. */
    fixture();
    char trigger[] = "render3d_fault", why[] = "stop_refused";
    recover_record(trigger, why, -5);
    memset(trigger, 'X', sizeof(trigger) - 1); memset(why, 'Y', sizeof(why) - 1);
    struct fbdev_selftest v;
    CHECK(!fbdev_selftest(&v, false));
    CHECK(!strcmp(v.last_recover_trigger, "render3d_fault") && !strcmp(v.last_recover_why, "stop_refused"));
    char longer[80]; memset(longer, 'z', sizeof(longer) - 1); longer[sizeof(longer) - 1] = 0;
    recover_record("t", longer, -5);
    CHECK(!fbdev_selftest(&v, false));
    CHECK(strlen(v.last_recover_why) == sizeof(v.last_recover_why) - 1 && v.last_recover_why[sizeof(v.last_recover_why) - 2] == '~');
    char step[] = "native-claim";
    step_set(step); memset(step, 'Q', sizeof(step) - 1);
    CHECK(!strcmp(step_name, "native-claim"));
    step_set(longer);
    CHECK(strlen(step_name) == sizeof(step_name) - 1 && step_name[sizeof(step_name) - 2] == '~');
    puts("PASS kmod display retained strings: recover trigger/why and the step name are copies (poisoned originals not read), truncation shows ~");
}
static void slot_scan_test(void)
{
    /* Every slot of KM10.7.1 that can name the module is found by the slot
     * check and cleared by the hand-back. The fake module range is one buffer. */
    static uint8_t image[256];
    bound_fixture();
    uint32_t lo = (uint32_t)(uintptr_t)image, hi = lo + (uint32_t)sizeof(image);
    CHECK(ops()->slot_references(lo, hi) == 0);
    adapter = (const struct display_driver *)(image + 0);
    accel_recovered_2d = (const struct display_driver *)(image + 8);
    acceleration = (const struct accel_ops *)(image + 16);
    scanout_ops = (const struct accel_ops *)(image + 24);
    lease_flip.ops = (const struct accel_ops *)(image + 32);
    module_page.ops = (const struct accel_ops *)(image + 40);
    render3d_pin_acceleration = (const struct accel_ops *)(image + 48);
    render3d_cancel_prepare = (void (*)(void))(image + 56);
    fullscreen_provider = (const struct display_mode_provider *)(image + 64);
    present_provider = (const struct display_mode_provider *)(image + 72);
    CHECK(ops()->slot_references(lo, hi) == 10);
    display_slots_clear();
    CHECK(ops()->slot_references(lo, hi) == 0 && settled_clear() && unbind_calls == 1);
    puts("PASS kmod display slot scan: adapter, acceleration, recovered_2d, scanout_ops, lease_flip.ops, module_page.ops, render3d slots and both display.c providers are found, then cleared");
}
static void rebind_test(void)
{
    bound_fixture();
    CHECK(!hand_back(0) && unbind_blocked);
    static char volume[16];
    accel_vfs = (struct vfs *)volume;
    exclusion_clears = 0;
    CHECK(!ops()->rebind(&(struct kmod_device){0}, &(struct kmod_error){0}));
    CHECK(!unbind_blocked && !accel_blocked && exclusion_clears == 1);
    accel_vfs = 0;
    puts("PASS kmod display rebind: the block of a hand-back and the provider exclusions are lifted, selection runs again");
}
/* ---- fx-kmod K2 (lane unbind): the 3D service, the shared layers and the
 * module's worker tasks at a display module's unbind (KM10.4 steps 1, 4, 5;
 * KM10.7.1 rows "render3d service", "DRM client", "render3d probe worker
 * tasks", "linuxdrm adapter"; directive K2: the X server and the Linux DRM
 * adapter stay in the kernel once). fbdev.c reaches the production
 * render3d_transport.c/xserver.c/adapter.c functions weakly; these fakes
 * stand for them (kmod_unbind_render3d_test.c runs the real transport). The
 * fake module is one static image whose first member is the bound driver. */
static struct { struct display_driver driver; uint8_t data[512]; } module_image;
static uint32_t mod_lo, mod_hi;
static bool r3d_busy;
static int r3d_close_result;
static unsigned r3d_slots, xddx_slots, ld_slots, r3d_unbinds, ld_clears, tasks_left, task_polls, join_done_at, unbind_at;
static unsigned xddx_unbinds, xddx_unbind_at, historical_slots;
static int xddx_unbind_result;
static int private_ready_result;
static unsigned private_ready_calls, private_ready_at;
static unsigned trace_clock;
static int private_ready(void)
{
    private_ready_calls++; private_ready_at = ++trace_clock;
    CHECK(!r3d_slots && !xddx_slots); /* clients gone before private idle proof */
    return private_ready_result;
}
static bool in_module(uint32_t lo, uint32_t hi) { return lo == mod_lo && hi == mod_hi; }
static bool has_record(const char *a, const char *b)
{
    for (unsigned i = 0; i < 8 && i < kmod_record_count; i++)
        if (strstr(kmod_records[i], a) && (!b || strstr(kmod_records[i], b))) return true;
    return false;
}
bool w32_render3d_unbind_busy(void) { return r3d_busy; }
int w32_render3d_unbind(void)
{
    r3d_unbinds++; unbind_at = ++trace_clock;
    if (!r3d_close_result) r3d_slots = 0;   /* closed and freed: the service names nothing of the module */
    return r3d_close_result;
}
unsigned render3d_references(uint32_t lo, uint32_t hi) { return in_module(lo, hi) ? r3d_slots : 0; }
unsigned xddx_references(uint32_t lo, uint32_t hi) { return in_module(lo, hi) ? xddx_slots : 0; }
unsigned gpuhist_dri_owner_references(uint32_t lo, uint32_t hi) { return in_module(lo, hi) ? historical_slots : 0; }
/* The X server's run of the module's DDX port, destroyed at the binding's end. */
int xddx_unbind(uint32_t lo, uint32_t hi)
{
    CHECK(in_module(lo, hi));
    xddx_unbinds++; xddx_unbind_at = ++trace_clock;
    if (!xddx_unbind_result) xddx_slots = 0;
    return xddx_unbind_result;
}
unsigned linuxdrm_references(uint32_t lo, uint32_t hi) { return in_module(lo, hi) ? ld_slots : 0; }
void linuxdrm_ciuki_unbind_clear(void) { ld_clears++; ld_slots = 0; }
bool kmod_record_copy(unsigned i, struct kmod_record *out)
{
    if (i) return false;
    *out = (struct kmod_record){.state = KMOD_REC_LIVE, .name = "SAVAGE.CKM", .ro_base = mod_lo,
                                .ro_bytes = mod_hi - mod_lo};
    return true;
}
/* The probe worker's task: its entry and stack frames are in the module
 * until it has taken the stop's exit request and returned. */
unsigned task_references(uint32_t lo, uint32_t hi)
{
    task_polls++;
    unsigned n = lo == mod_lo && hi == mod_hi ? tasks_left : 0;
    if (lo == mod_lo && !n && !join_done_at) join_done_at = ++trace_clock;
    return n;
}
unsigned task_stack_references(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; return 0; }
static void worker_tick(void) { if (tasks_left && tasks_left != UINT32_MAX) tasks_left--; }
static void module_fixture(void)
{
    bound_fixture();
    module_image.driver = real_driver;
    module_image.driver.unbind_ready = private_ready;
    adapter = &module_image.driver; accel_recovered_2d = &module_image.driver;
    fixture_bound_driver = &module_image.driver;
    mod_lo = (uint32_t)(uintptr_t)&module_image; mod_hi = mod_lo + (uint32_t)sizeof(module_image);
    r3d_busy = false; r3d_close_result = 0; r3d_unbinds = ld_clears = task_polls = join_done_at = unbind_at = 0;
    trace_clock = 0; r3d_slots = 3; xddx_slots = 2; ld_slots = 1; tasks_left = 0;
    xddx_unbinds = xddx_unbind_at = 0; xddx_unbind_result = 0;
    private_ready_calls = private_ready_at = 0; private_ready_result = 0;
    probe_sleep = worker_tick;
}
static void render3d_unbind_test(void)
{
    struct kmod_binding b = fake_binding;
    const char *reason = 0;
    /* An application's 3D context on the module's backend: the query refuses
     * busy_3d (step 1) and nothing changes. */
    module_fixture();
    r3d_busy = true;
    CHECK(ops()->query(b, &reason) == 1 && reason && !strcmp(reason, "busy_3d"));
    CHECK(adapter == &module_image.driver && !changing && !switching && !unbind_blocked && !r3d_unbinds && !ld_clears);
    /* adapter, recovered_2d, the service's backend/device/checkpoint, the
     * X server run's descriptor and services, the adapter's owner record. */
    CHECK(ops()->slot_references(mod_lo, mod_hi) == 2 + 3 + 2 + 1);
    historical_slots=4;
    CHECK(ops()->slot_references(mod_lo, mod_hi) == 2 + 3 + 2 + 1 + 4);
    historical_slots=0;
    /* The context closes: the unbind proceeds. The worker that the settled stop
     * asked to leave is joined first (three polls), then the service closes
     * and is freed, then every slot is cleared: nothing in the fake module's
     * range is referenced any more. */
    r3d_busy = false; reason = 0; tasks_left = 3;
    CHECK(!hand_back(&reason) && !reason);
    CHECK(r3d_unbinds == 1 && ld_clears == 1 && join_done_at && join_done_at < unbind_at && task_polls >= 4);
    CHECK(xddx_unbinds == 1 && unbind_at < xddx_unbind_at);   /* the port's server run is destroyed too */
    CHECK(private_ready_calls == 1 && xddx_unbind_at < private_ready_at);
    CHECK(settled_clear() && unbind_calls == 1 && recovery.state == CIUKI_DISPLAY_RECOVERY_NORMAL);
    CHECK(ops()->slot_references(mod_lo, mod_hi) == 0);
    CHECK(!has_record("join name=", 0));
    puts("PASS kmod display 3D unbind: an open 3D context refuses busy_3d with no side effect; after its close the "
         "module's worker is joined, the render3d service closed and freed, the port's X server run destroyed, the "
         "linuxdrm owner forgotten, and no KM10.7.1 slot points into the module's range");
    /* A service that cannot close (a job still at work, or quarantined for
     * the boot): the stop fails past the point of no return, the binding is
     * kept (QUARANTINED), 2D stays blocked and every slot still names code
     * that is still there. */
    module_fixture();
    r3d_close_result = -EIO; reason = 0;
    CHECK(hand_back(&reason) == -EIO && reason && !strcmp(reason, "stop"));
    CHECK(adapter == &module_image.driver && unbind_calls == 0 && accel_blocked && !ld_clears && !changing);
    CHECK(!xddx_unbinds && ops()->slot_references(mod_lo, mod_hi) == 2 + 3 + 2 + 1);
    CHECK(!private_ready_calls);
    r3d_close_result = 0;
    /* A server run that cannot be destroyed (a screen that does not close,
     * AGP memory still bound): the same, reason=stop, everything kept. */
    module_fixture();
    xddx_unbind_result = -EIO; reason = 0;
    CHECK(hand_back(&reason) == -EIO && reason && !strcmp(reason, "stop") && xddx_unbinds == 1);
    CHECK(adapter == &module_image.driver && unbind_calls == 0 && !ld_clears && ops()->slot_references(mod_lo, mod_hi) == 2 + 2 + 1);
    CHECK(!private_ready_calls);
    xddx_unbind_result = 0;
    puts("PASS kmod display 3D unbind: a service that cannot close, or a server run that cannot be destroyed, fails "
         "the stop with reason=stop, binding and slots kept, 2D blocked (KM10.8 \"Stop not proven idle\")");
    /* NV04-NV2x retains private ROM/AGP/backing and failed session state
     * even when every render client has detached. Exit cannot erase it. */
    module_fixture(); private_ready_result = -EBUSY; reason = 0;
    CHECK(hand_back(&reason) == -EBUSY && reason && !strcmp(reason, "stop"));
    CHECK(private_ready_calls == 1 && xddx_unbind_at < private_ready_at);
    CHECK(adapter == &module_image.driver && !unbind_calls && !ld_clears && accel_blocked && !changing);
    CHECK(ops()->slot_references(mod_lo, mod_hi) == 2 + 1);
    puts("PASS kmod display private idle proof: retained sub-owner veto after client teardown keeps the binding and slots in quarantine");
    module_fixture(); private_ready_result = -EBUSY; reason = 0;
    adapter = NULL; /* 2D withdrawn; the binding and its private refusal still exist */
    CHECK(hand_back(&reason) == -EBUSY && reason && !strcmp(reason, "stop"));
    CHECK(private_ready_calls == 1 && !unbind_calls && !ld_clears && accel_blocked);
    puts("PASS kmod display private idle proof: a bound provider with 2D withdrawn still vetoes unbind");
    /* A worker that never leaves: the join is bounded (1000 polls) and
     * recorded; the unbind goes on and the unload's dry-run scan finds the
     * task (kind=task/stack), so the module stays loaded. */
    module_fixture();
    tasks_left = UINT32_MAX;
    CHECK(!hand_back(0) && has_record("[kmod] join name=SAVAGE.CKM tasks=", "result=timeout"));
    CHECK(task_polls >= 1000 && settled_clear());
    tasks_left = 0; probe_sleep = 0;
    puts("PASS kmod display 3D unbind: a worker that does not leave is reported after the bounded join ([kmod] join ... result=timeout)");
}
int main(void)
{
    registration_test(); normal_test(); reset_retry_test(); safe_then_text_test(); blocked_test();
    reversible_refusal_test(); unsafe_stop_reset_test(); query_test(); retained_strings_test(); slot_scan_test();
    rebind_test(); render3d_unbind_test();
    printf("kmod display hand-back: %u failures\n", failures);
    return failures ? 1 : 0;
}
