/* fx-kmod K1, display class: video registry stubs (KM8), the marker worker's
 * load inside the keyed attempt (KM8/KM9), policy and topology before the
 * load, kmod_enter on the unlocked readers (KM10.3), copies and clears of the
 * registry slots (KM10.7.1), reload at the same address (rule 3), and the
 * CIRRUS.CKM declarations against the driver. Production registry.c and
 * fbdev.c through the display_driver_test.c harness; the loader is faked.
 * Build: scripts/test/host_kmod_tests.sh (ASan/UBSan). SPDX-License-Identifier: GPL-2.0-only */
#define DISPLAY_DRIVER_NO_MAIN
#include "display_driver_test.c"
#undef main
#include <ciuki/kmod.h>

/* ---- the fake manifest: module FAKE.CKM with providers "cirrus" and "other" ---- */
static struct {
    struct kmod_manifest_header header;
    struct kmod_manifest_module module;
    struct kmod_manifest_provider providers[3];
    struct kmod_manifest_device devices[6];
    struct kmod_manifest_companion companions[2];
} mf;
static struct kmod_manifest view;
static bool manifest_absent;
const struct kmod_manifest *kmod_manifest(void)
{
    static const struct kmod_manifest empty;
    return manifest_absent ? &empty : &view;
}
static void provider(unsigned i, const char *id, const char *leaf, unsigned bar)
{
    struct kmod_manifest_provider *p = &mf.providers[i];
    memset(p, 0, sizeof(*p));
    snprintf(p->id, sizeof(p->id), "%s", id); snprintf(p->name, sizeof(p->name), "Fake %s", id);
    if (leaf) snprintf(p->attempt_files[0], sizeof(p->attempt_files[0]), "%s", leaf);
    p->class_id = CKM_DISPLAY; p->index = i; p->framebuffer_bar = bar;
}
static void add_device(unsigned i, unsigned prov, uint16_t vendor, uint16_t dev)
{
    mf.devices[i] = (struct kmod_manifest_device){.kind = CKM_META_PCI, .provider = prov, .vendor = vendor, .device = dev,
        .subvendor = CKM_ANY16, .subdevice = CKM_ANY16, .class_code = 3, .class_mask = 255};
}
/* profile: 1 = provider "cirrus" only; 2 = "cirrus" and "other" on the same IDs; 3 = a master/subordinate pair */
static void manifest(unsigned profile)
{
    memset(&mf, 0, sizeof(mf));
    mf.header = (struct kmod_manifest_header){.magic = KMOD_MANIFEST_MAGIC, .version = KMOD_MANIFEST_VERSION,
        .module_count = 1, .provider_count = profile == 2 ? 2 : 1, .device_count = profile == 2 ? 2 : 1};
    provider(0, "cirrus", "accel.cfg", 1);
    add_device(0, 0, 0x1234, 0x5678);
    if (profile == 2) { provider(1, "other", 0, 1); add_device(1, 1, 0x1234, 0x5678); }
    if (profile == 3) {
        mf.header.companion_count = 1;
        mf.companions[0] = (struct kmod_manifest_companion){.provider = 0, .master_vendor = 0x1234, .master_device = 0x5678,
            .sub_vendor = 0x1234, .sub_device = 0x5678, .fn_first = 1, .fn_last = 3};
    }
    view = (struct kmod_manifest){.header = &mf.header, .modules = &mf.module, .providers = mf.providers,
        .devices = mf.devices, .companions = mf.companions};
    table_built = false; manifest_absent = false;
}

/* ---- the fake loader ---- */
static const char *trace_log[32];
static unsigned trace_count;
static void tr(const char *what) { if (trace_count < 32) trace_log[trace_count++] = what; }
static bool traced_before(const char *a, const char *b)
{
    int ia = -1, ib = -1;
    for (unsigned i = 0; i < trace_count; i++) {
        if (ia < 0 && !strcmp(trace_log[i], a)) ia = (int)i;
        if (ib < 0 && !strcmp(trace_log[i], b)) ib = (int)i;
    }
    return ia >= 0 && ib >= 0 && ia < ib;
}
static bool module_probe_refuse, module_eligible_refuse, module_modes;
static unsigned module_probes, module_eligibles, binds, commits, rejects, queued, enters, leaves, enter_depth;
static int bind_error; static enum kmod_reason bind_reason;
static bool refuse_enter;
static uint32_t last_provider;
static const struct display_driver *module_ptr;
static bool module_probe(const struct pci_func *p) { CHECK(p == &gpu); module_probes++; tr("probe"); return !module_probe_refuse; }
static bool module_eligible(const struct fb_device *d) { CHECK(d == &device); module_eligibles++; tr("eligible"); return !module_eligible_refuse; }
static bool module_mode_adapter(const struct pci_func *p) { return module_modes && p == &gpu; }
static bool module_companion_says;
static bool module_companion(const struct pci_func *master, const struct pci_func *f)
{ (void)master; return module_companion_says && f->fn; }
static char summary_buffer[16];
static bool module_summary(bool *ready, bool *used, const char **reason)
{ *ready = starts > 0; *used = false; *reason = summary_buffer; return true; }
static struct display_driver module_driver;
static void module_setup(void)
{
    module_driver = s3savage_driver;
    module_driver.id = "cirrus"; module_driver.name = "Fake module";
    module_driver.probe = module_probe; module_driver.eligible = module_eligible;
    module_driver.mode_adapter = module_mode_adapter; module_driver.modes = &fake_modes;
    module_driver.companion = module_companion; module_driver.summary = module_summary;
    module_driver.framebuffer_bar = 1;
    module_ptr = &module_driver;
    module_probe_refuse = module_eligible_refuse = module_modes = module_companion_says = refuse_enter = false;
    module_probes = module_eligibles = binds = commits = rejects = queued = enters = leaves = enter_depth = 0;
    bind_error = 0; trace_count = 0; last_provider = UINT32_MAX;
    snprintf(summary_buffer, sizeof(summary_buffer), "pending");
}
int kmod_bind(uint32_t prov, const struct kmod_device *dev, uint32_t context, struct kmod_binding *out,
    const void **ops, struct kmod_error *err)
{
    tr("bind"); binds++; last_provider = prov;
    CHECK(context == KMOD_CONTEXT_DISPLAY && dev->kind == KMOD_DEVICE_PCI && dev->vendor == 0x1234 && dev->device == 0x5678);
    CHECK(!locks);   /* no presenter held while module code may run */
    if (bind_error) { err->reason = bind_reason; err->error = bind_error; return bind_error; }
    *out = (struct kmod_binding){5, 9}; *ops = module_ptr;
    return 0;
}
void kmod_binding_commit(struct kmod_binding b) { CHECK(b.index == 5 && b.generation == 9); commits++; tr("commit"); }
void kmod_binding_reject(struct kmod_binding b, const char *reason) { CHECK(b.index == 5 && !strcmp(reason, "probe")); rejects++; tr("reject"); }
const char *kmod_reason_name(enum kmod_reason r) { return r == KMOD_R_FILE_OPEN ? "file_open" : "other"; }
bool kmod_worker_queue(void (*fn)(void *), void *arg) { (void)fn; (void)arg; queued++; tr("queue"); return true; }
void kmod_class_register(unsigned c, const struct kmod_class_ops *o) { (void)c; (void)o; }
bool kmod_enter(struct kmod_binding b)
{
    CHECK(b.index == 5 && b.generation == 9);
    if (refuse_enter) return false;
    enters++; enter_depth++; return true;
}
void kmod_leave(struct kmod_binding b) { CHECK(b.index == 5 && b.generation == 9 && enter_depth); leaves++; enter_depth--; }
/* the keyed DM8 marker, built-in: BEGIN and CLEAR of accel-<id>-<vvvv>-<dddd> */
static bool keyed_open; static unsigned keyed_begins, keyed_clears;
static char keyed_id[16];
int display_attempt_marker(struct vfs *vfs, const char *id, uint16_t vendor, uint16_t dev, const char *legacy,
    bool clear, bool *previous, const char *diagnostic)
{
    CHECK(!vfs && !legacy && !diagnostic && vendor == 0x1234 && dev == 0x5678 && !locks);
    if (clear) { CHECK(keyed_open && !strcmp(id, keyed_id)); keyed_open = false; keyed_clears++; tr("keyed_clear"); return 0; }
    CHECK(previous && !keyed_open);
    *previous = false; keyed_open = true; keyed_begins++; snprintf(keyed_id, sizeof(keyed_id), "%s", id); tr("keyed_begin");
    return 0;
}
/* policy: the profile of hwprofiles.cfg (driver=- / disabled=1 / driver=<id>) */
static const char *allow_driver;      /* NULL: every driver */
static bool deny_device;              /* disabled=1 or driver=- for the display device */
bool system_device_allowed(uint32_t id, const char *driver)
{
    if (id != CIUKI_DEVICE_ACCELERATOR_ID && deny_device) return false;
    return !allow_driver || !driver || !strcmp(driver, allow_driver);
}
static void kb_setup(unsigned profile)
{
    setup(); module_setup(); manifest(profile);
    gpu.bar[1] = device.phys; gpu_sub_used = false; gpu_count = 1;
    allow_driver = 0; deny_device = false; keyed_open = false; keyed_begins = keyed_clears = 0;
    display_driver_unbind(); display_driver_exclusions_clear();
    recorded_once = false;
    bound = 0; owner = 0;
    load_only_released = 0; accel_load_only = false; accel_load_only_reason = 0;
}
static void run_worker(void)
{
    unsigned guard = 0;
    while (accel_marker_request != ACCEL_MARKER_IDLE && guard++ < 16) {
        if (accel_marker_request == ACCEL_MARKER_CLEAR) {
            CHECK(accel_initializing);
        }
        accel_marker_run();
    }
}

static void stub_table_test(void)
{
    kb_setup(1);
    CHECK(display_attempt_file("accel.cfg") && display_attempt_file("ACCEL.CFG") && !display_attempt_file("accel-x.cfg"));
    const struct display_driver *d = display_driver_bind(&device);
    CHECK(display_driver_is_stub(d) && display_driver_stub_provider(d) == 0 && !strcmp(d->id, "cirrus"));
    CHECK(d->match_count == 1 && d->matches[0].vendor == 0x1234 && d->matches[0].device == 0x5678);
    CHECK(d->framebuffer_bar == 1 && !strcmp(d->attempt_files[0], "accel.cfg") && !d->attempt_files[1] && !d->probe && !d->start);
    /* Nominated from built-in data alone: no module code, no loader call. */
    CHECK(!module_probes && !binds && owner == &gpu && bound == d);
    /* A stub has no mode provider: modes go to the generic VESA path. */
    CHECK(!display_driver_modes(&device));   /* the stub sets no modes; the fixture's built-in would, so the mode owner fails closed */
    /* Without a manifest the table is empty (K2: every family is a module,
     * the registry has no built-in entry): VESA and the software engine. */
    kb_setup(1); manifest_absent = true; table_built = false;
    CHECK(!display_attempt_file("accel.cfg") && !display_driver_bind(&device));
    puts("PASS kmod display: a manifest provider is a stub (declarative match, BAR, attempt files); nominated with no module code; no manifest, no stub; attempt files include stubs");
}
static void policy_test(void)
{
    /* driver=- or disabled=1 for the device: the stub is refused as a built-in would be. */
    kb_setup(1); deny_device = true;
    CHECK(!display_driver_bind(&device)); fbdev_accel_schedule(NULL);
    CHECK(!binds && accel_marker_request == ACCEL_MARKER_IDLE);
    /* driver=<other id>: the stub is not admitted, and nothing else matches. */
    kb_setup(1); allow_driver = "fake";
    CHECK(!display_driver_bind(&device));
    /* A module with two providers under a profile that chooses one provider: that provider only. */
    kb_setup(2); allow_driver = "other";
    const struct display_driver *d = display_driver_bind(&device);
    CHECK(display_driver_is_stub(d) && !strcmp(d->id, "other") && display_driver_stub_provider(d) == 1);
    kb_setup(2); allow_driver = "cirrus";
    d = display_driver_bind(&device);
    CHECK(display_driver_is_stub(d) && !strcmp(d->id, "cirrus") && display_driver_stub_provider(d) == 0);
    /* Safe Mode and a class skipped by step-by-step or selective startup
     * load no module (KM11), even for modes. */
    kb_setup(1); g_boot.flags = CBI_F_SAFE_MODE; fbdev_accel_schedule(NULL); run_worker(); CHECK(!binds && !trace_count);
    kb_setup(1); g_boot.flags = 1u << CBI_F_SKIP_SHIFT; fbdev_accel_schedule(NULL); run_worker(); CHECK(!binds && !trace_count);
    /* fx-kmod K2: accel=0 switches only the class activation off. The stub
     * still loads for its modes, as a load-only attempt (KM8): inside the
     * keyed attempt, probe and commit, never eligible() or start, the
     * attempt cleared after probe, the provider kept for the modes it sets. */
    kb_setup(1); strcpy(g_boot.options, "accel=0"); module_modes = true;
    fbdev_accel_schedule(NULL); CHECK(!binds && accel_marker_request == ACCEL_MARKER_BEGIN);
    run_worker();
    CHECK(binds == 1 && commits == 1 && module_probes == 1 && !module_eligibles && !acceleration && !accel_queued);
    CHECK(keyed_begins == 1 && keyed_clears == 1 && !keyed_open && !queued && adapter == module_ptr);
    CHECK(display_driver_modes(&device) == &fake_modes && traced_before("keyed_begin", "bind"));
    fbdev_accel_schedule(NULL); run_worker(); CHECK(binds == 1);   /* the loaded provider: nothing more */
    /* A provider that sets no modes is released, and the same refusal does
     * not load it again this boot. */
    kb_setup(1); strcpy(g_boot.options, "accel=0");
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(binds == 1 && !module_eligibles && queued == 1 && keyed_clears == 1 && load_only_released);
    display_driver_unbind(); adapter = 0;   /* the queued unbind ran: the stub is nominated again */
    fbdev_accel_schedule(NULL); CHECK(accel_marker_request == ACCEL_MARKER_IDLE); run_worker(); CHECK(binds == 1);
    memset(&g_boot, 0, sizeof(g_boot)); g_boot.display.vram_bytes = 8 * 1024 * 1024;
    puts("PASS kmod display policy: driver=-/disabled=1, driver=<other>, a profile choosing one of two providers; Safe "
         "Mode and a skipped class load nothing; accel=0 loads the module load-only (no eligible/start, modes kept, "
         "a provider without modes released and not reloaded)");
}
static void topology_test(void)
{
    /* A Voodoo5-like pair: master and a subordinate die count as one display from the manifest's companions. */
    kb_setup(3);
    gpu_sub = gpu; gpu_sub.fn = 1; gpu_sub_used = true; gpu_count = 2;
    const struct display_driver *d = display_driver_bind(&device);
    CHECK(display_driver_is_stub(d) && owner == &gpu && !module_probes && !binds);
    /* Without the companion record the pair is two displays: ambiguity chooses software. */
    kb_setup(1);
    gpu_sub = gpu; gpu_sub.fn = 1; gpu_sub_used = true; gpu_count = 2;
    CHECK(!display_driver_bind(&device));
    /* verify (KM9 step 15.1): the module's companion() against the manifest's records. */
    kb_setup(3);
    gpu_sub = gpu; gpu_sub.fn = 1; gpu_sub_used = true; gpu_count = 2;
    struct kmod_device kd = {.kind = KMOD_DEVICE_PCI, .bus = gpu.bus, .dev = gpu.dev, .fn = 0, .vendor = 0x1234, .device = 0x5678};
    module_companion_says = true;
    CHECK(!display_driver_verify_companion(0, &module_driver, &kd));
    module_companion_says = false;
    CHECK(display_driver_verify_companion(0, &module_driver, &kd) == -1);   /* manifest says subordinate, module disagrees */
    kb_setup(1);
    gpu_sub = gpu; gpu_sub.fn = 1; gpu_sub_used = true; gpu_count = 2;
    module_companion_says = true;
    CHECK(display_driver_verify_companion(0, &module_driver, &kd) == -1);   /* module says subordinate, manifest has no record */
    module_companion_says = false;
    CHECK(!display_driver_verify_companion(0, &module_driver, &kd));
    gpu_sub_used = false; gpu_count = 1;
    puts("PASS kmod display topology: a master plus subordinate die counts as one display from manifest companions before the load; companion() agreement is checked after it");
}
/* fx-xddxinteg round 4: a display PCI record's own framebuffer BAR (the X.Org
 * Cirrus DDX's Laguna chips decode the frame in BAR 1, the rest in BAR 0). */
static unsigned module_bar_for_answer;
static unsigned module_bar_for(const struct pci_func *p) { (void)p; return module_bar_for_answer; }
static void bar_test(void)
{
    /* The provider says BAR 1 (kb_setup), the device record BAR 2, the frame decodes in BAR 2. */
    kb_setup(1); mf.devices[0].framebuffer_bar = CKM_FB_BAR(2); table_built = false;
    gpu.bar[1] = 0x10000000u; gpu.bar[2] = device.phys;
    const struct display_driver *d = display_driver_bind(&device);
    CHECK(display_driver_is_stub(d) && owner == &gpu && !module_probes && !binds);
    /* The record decides, not the provider: without it the stub reads BAR 1 and owns nothing. */
    kb_setup(1); table_built = false; gpu.bar[1] = 0x10000000u; gpu.bar[2] = device.phys;
    CHECK(!display_driver_bind(&device));
    /* verify (KM9 step 15.1): the loaded driver's framebuffer_bar_for must agree with the record. */
    kb_setup(1); mf.devices[0].framebuffer_bar = CKM_FB_BAR(2); table_built = false;
    struct kmod_device kd = {.kind = KMOD_DEVICE_PCI, .bus = gpu.bus, .dev = gpu.dev, .fn = gpu.fn, .vendor = 0x1234, .device = 0x5678};
    CHECK(display_driver_verify_bar(0, &module_driver, &kd) == -1);          /* framebuffer_bar 1, record BAR 2 */
    module_driver.framebuffer_bar_for = module_bar_for; module_bar_for_answer = 2;
    CHECK(!display_driver_verify_bar(0, &module_driver, &kd));
    module_bar_for_answer = 1;
    CHECK(display_driver_verify_bar(0, &module_driver, &kd) == -1);
    const char *field = 0;
    CHECK(display_class_ops.verify(0, &module_driver, &kd, &field) == -1 && field && !strcmp(field, "framebuffer_bar"));
    /* No record of its own: the provider's BAR 1 against the driver's. */
    kb_setup(1); table_built = false;
    CHECK(!display_driver_verify_bar(0, &module_driver, &kd));
    module_driver.framebuffer_bar_for = module_bar_for; module_bar_for_answer = 0;
    CHECK(display_driver_verify_bar(0, &module_driver, &kd) == -1);
    kb_setup(1); gpu.bar[2] = 0;
    puts("PASS kmod display per-device BAR: a PCI record's own framebuffer BAR nominates the stub; the loaded driver's framebuffer_bar_for must agree (verify field=framebuffer_bar)");
}
static void load_test(void)
{
    kb_setup(1); module_modes = true;
    fbdev_accel_schedule(NULL);
    CHECK(accel_marker_request == ACCEL_MARKER_BEGIN && !binds && adapter && display_driver_is_stub(adapter));
    run_worker();
    CHECK(binds == 1 && last_provider == 0 && module_probes == 1 && commits == 1 && !rejects && keyed_begins == 1);
    /* DM8 first, the keyed BEGIN before the load, then probe inside the attempt, commit, eligibility, activation. */
    CHECK(traced_before("keyed_begin", "bind") && traced_before("bind", "probe") && traced_before("probe", "commit") &&
          traced_before("commit", "eligible"));
    CHECK(attempt_prepares == 1 && module_eligibles >= 1);
    CHECK(bound == &module_driver && adapter == &module_driver && acceleration == &fake_ops);
    CHECK(starts == 1 && begins == 1 && clears == 1 && !keyed_open && keyed_clears == 1 && !accel_queued);
    struct display_binding_ref ref;
    CHECK(display_driver_binding(&ref) && ref.index == 5 && ref.generation == 9);
    CHECK(display_driver_modes(&device) == &fake_modes && !strcmp(display_driver_mode_owner(&device), "cirrus"));
    /* The table now names the loaded provider; a second selection runs its probe under the binding. */
    unsigned entered = enters; module_probes = 0;
    CHECK(display_driver_bind(&device) == &module_driver && module_probes == 1 && enters > entered && !enter_depth);
    puts("PASS kmod display load: DM8 status, keyed BEGIN, kmod_bind, probe, commit, eligible, activation and both CLEARs in one attempt; the registry replaces the stub");
}
static void retained_test(void)
{
    kb_setup(1); attempt_retained_fixture = true;
    fbdev_accel_schedule(NULL); run_worker();
    struct ciuki_display_engine_info info;
    CHECK(attempt_prepares == 1 && !binds && !keyed_begins && !begins && accel_blocked && !acceleration);
    CHECK(!fbdev_engine_info(42, &info) && !strcmp(info.reason, DISPLAY_ATTEMPT_RETAINED) && !strcmp(info.driver_id, "cirrus"));
    attempt_retained_fixture = false;
    kb_setup(1); attempt_status_fixture = -EIO;
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(!binds && accel_blocked && !fbdev_engine_info(42, &info) && !strcmp(info.reason, "marker_unavailable"));
    attempt_status_fixture = 0;
    puts("PASS kmod display retained attempt: a retained or unreadable status loads nothing (attempt_retained / marker_unavailable)");
}
static void refusals_test(void)
{
    struct ciuki_display_engine_info info;
    /* probe() refuses: the binding is rejected, the attempt ends, selection runs again without the provider. */
    kb_setup(1); module_probe_refuse = true;
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(binds == 1 && rejects == 1 && !commits && keyed_begins == 1 && keyed_clears == 1 && !keyed_open);
    CHECK(!adapter && !acceleration && !bound);   /* K2: no built-in entry follows; VESA and the software engine */
    /* kmod_bind refuses with a reason and no other driver matches: VESA and software, the reason shown. */
    kb_setup(1); bind_error = -ENOENT; bind_reason = KMOD_R_FILE_OPEN; allow_driver = "cirrus";
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(binds == 1); CHECK(keyed_begins == 1); CHECK(keyed_clears == 1); CHECK(!keyed_open); CHECK(!acceleration); CHECK(!adapter);
    CHECK(!fbdev_engine_info(42, &info)); CHECK(!strcmp(info.reason, "module_file_open")); CHECK(!strcmp(info.driver_id, "swdib"));
    if (strcmp(info.reason, "module_file_open")) printf("reason=[%s] id=[%s] sw=[%s]\n", info.reason, info.driver_id, software_reason);
    CHECK(!display_driver_modes(&device));
    /* A later Enable (rebind) lifts the exclusion. */
    display_driver_exclusions_clear();
    CHECK(display_driver_is_stub(display_driver_bind(&device)));
    puts("PASS kmod display refusal: probe refuses -> reject + next entry; load refuses -> VESA + software with the [kmod] reason, the keyed attempt cleared (a refusal is not a hang)");
}
static void load_only_test(void)
{
    /* eligible() refuses, the provider sets no modes: a load-only attempt, cleared after probe; the binding ends. */
    kb_setup(1); module_eligible_refuse = true;
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(commits == 1 && !begins && !starts && keyed_begins == 1 && keyed_clears == 1 && !keyed_open && queued == 1);
    CHECK(!accel_queued && !acceleration);
    struct ciuki_display_engine_info info;
    CHECK(!fbdev_engine_info(42, &info) && !strcmp(info.reason, "module_not_eligible"));
    /* The same refusal with a mode provider: the provider stays bound for its modes, no unbind is queued. */
    kb_setup(1); module_eligible_refuse = true; module_modes = true;
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(commits == 1 && !begins && keyed_clears == 1 && !queued && bound == &module_driver);
    CHECK(display_driver_modes(&device) == &fake_modes);
    puts("PASS kmod display load-only attempt: eligible() refusing clears the keyed attempt after probe; without modes the binding is ended through the worker, with modes it stays");
}
static void enter_test(void)
{
    /* KM10.3: the unlocked readers of a bound module enter its binding; a stopping binding refuses. */
    kb_setup(1);
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(bound == &module_driver);
    unsigned e0 = enters, l0 = leaves, r0 = records;
    struct ciuki_display_engine_info info;
    display_driver_info(&info);
    CHECK(enters > e0 && enters - e0 == leaves - l0 && !enter_depth && !strcmp(info.driver_id, "cirrus"));
    display_driver_record(); CHECK(records == r0 + 1 && !enter_depth);
    display_driver_desktop_presented(1); CHECK(!enter_depth);
    refuse_enter = true;
    r0 = records;
    display_driver_record(); CHECK(records == r0);
    display_driver_info(&info);
    CHECK(!strcmp(info.driver_id, "swdib") && !strcmp(info.reason, "module_unloading") && !info.ready);
    bool ready, used; const char *reason;
    CHECK(display_driver_summary(&ready, &used, &reason) && !ready && !strcmp(reason, "module_unloading"));
    struct display_binding_ref t;
    CHECK(!display_driver_enter(&t));
    refuse_enter = false;
    /* A built-in driver, or none, is always admitted and counts nothing. */
    display_driver_unbind();
    e0 = enters; CHECK(display_driver_enter(&t) && !t.generation); display_driver_leave(&t); CHECK(enters == e0);
    puts("PASS kmod display entries: summary, info, record and desktop_presented enter the binding and leave it; a stopping binding gives the built-in answer; built-in is never counted");
}
static void copies_and_clears_test(void)
{
    kb_setup(1);
    fbdev_accel_schedule(NULL); run_worker();
    CHECK(bound == &module_driver);
    /* Copy on retain: the module's summary reason and a software reason are copies. */
    bool ready, used; const char *reason;
    snprintf(summary_buffer, sizeof(summary_buffer), "driver_reason");
    CHECK(display_driver_summary(&ready, &used, &reason) && !strcmp(reason, "driver_reason"));
    memset(summary_buffer, 'X', sizeof(summary_buffer) - 1);                  /* the module's rodata, gone */
    CHECK(!strcmp(reason, "driver_reason"));
    char literal[] = "start_failed";
    display_driver_software(literal); memset(literal, 'Y', sizeof(literal) - 1);
    CHECK(!strcmp(software_reason, "start_failed"));
    char longer[80]; memset(longer, 'z', sizeof(longer) - 1); longer[sizeof(longer) - 1] = 0;
    display_driver_software(longer);
    CHECK(strlen(software_reason) == sizeof(software_reason) - 1 && software_reason[sizeof(software_reason) - 2] == '~');
    /* The registry's slots point into the module until unbind: the slot check finds them. */
    uint32_t lo = (uint32_t)(uintptr_t)&module_driver, hi = lo + (uint32_t)sizeof(module_driver);
    CHECK(display_driver_slot_references(lo, hi) >= 3);   /* bound, the table entry, the stub's real */
    /* Unbind: bound, owner, the table slot, the record cache (rule 3), the snapshot and the reason. */
    display_driver_unbind();
    CHECK(!bound && !owner && !recorded && !recorded_engine && !recorded_once && !strcmp(software_reason, "module_unloaded"));
    CHECK(display_driver_slot_references(lo, hi) == 0 && !display_driver_binding(0));
    /* Reload at the same address (rule 3): the cache does not take it for the old driver. */
    const struct display_driver *stub = display_driver_bind(&device);
    CHECK(display_driver_is_stub(stub) && recorded_once);
    CHECK(!display_driver_commit(stub, module_ptr, (struct display_binding_ref){5, 10}));
    CHECK(bound == &module_driver && display_driver_binding(0));
    display_driver_unbind();
    CHECK(!recorded_once && !recorded_engine);
    CHECK(display_driver_commit(&module_driver, &module_driver, (struct display_binding_ref){1, 1}) == -EINVAL);
    puts("PASS kmod display registry slots: summary and software reasons are copies; the slot check finds bound/table/stub slots; unbind clears them and the record cache; reload at the same address is a new driver");
}
static const char *quoted_after(const char *text, const char *key, char *out, size_t size)
{
    const char *p = strstr(text, key);
    if (!p || !(p = strchr(p + strlen(key), '"'))) return 0;
    size_t n = 0;
    for (p++; *p && *p != '"' && n + 1 < size; p++) out[n++] = *p;
    out[n] = 0;
    return out;
}
static void module_declaration_test(void)
{
    /* CIRRUS.CKM's declarations are the driver's (fx-xddxinteg round 4: the X.Org Cirrus DDX):
     * the thirteen ids of matches[] in the same order, the Laguna GD5462/5464/5464BD records
     * naming framebuffer BAR 1 (upstream lg_driver.c 492-499; verified at load against
     * framebuffer_bar_for), the name, the attempt leaf, provider BAR 0, no 3D mask. */
    FILE *f = fopen("src/kernel/drivers/video/cirrus/module.c", "r");
    FILE *g = fopen("src/kernel/drivers/video/cirrus/driver.c", "r");
    CHECK(f && g);
    if (!f || !g) { if (f) fclose(f); if (g) fclose(g); return; }
    static char module_text[16384], driver_text[32768];
    size_t m = fread(module_text, 1, sizeof(module_text) - 1, f), n = fread(driver_text, 1, sizeof(driver_text) - 1, g);
    module_text[m] = driver_text[n] = 0; fclose(f); fclose(g);
    unsigned ids[16], bars[16], found = 0, driver_ids[16], driver_found = 0;
    const char *list = strstr(module_text, "CKM_PCI_IDS(cirrus,");
    for (const char *p = list; p && (p = strstr(p, "CKM_PCI_ID")) && found < 16; ) {
        bool with_bar = !strncmp(p, "CKM_PCI_ID_BAR(", 15);
        if (strncmp(p, "CKM_PCI_ID(", 11) && !with_bar) { p++; continue; }
        p = strstr(p, "0x1013, 0x"); if (!p) break;
        p += strlen("0x1013, 0x"); ids[found] = (unsigned)strtoul(p, 0, 16);
        bars[found] = 0;
        if (with_bar) { const char *q = strstr(p, "255, "); if (q) bars[found] = (unsigned)strtoul(q + 5, 0, 10); }
        found++;
    }
    const char *table = strstr(driver_text, "matches[]={"), *table_end = table ? strstr(table, "};") : 0;
    for (const char *p = table; p && (p = strstr(p, "{0x1013,0x")) && p < table_end && driver_found < 16; ) {
        p += strlen("{0x1013,0x"); driver_ids[driver_found++] = (unsigned)strtoul(p, 0, 16);
    }
    CHECK(found == 13 && found == driver_found && !memcmp(ids, driver_ids, found * sizeof(ids[0])));
    for (unsigned i = 0; i < found; i++)
        CHECK(bars[i] == ((ids[i] == 0xd0 || ids[i] == 0xd4 || ids[i] == 0xd5) ? 1u : 0u));
    char module_name[64], driver_name[64];
    CHECK(quoted_after(module_text, ".name =", module_name, sizeof(module_name)) &&
          quoted_after(driver_text, "cirrus_driver={.id=\"cirrus\",.name=", driver_name, sizeof(driver_name)) &&
          !strcmp(module_name, driver_name) && !strcmp(module_name, "Cirrus Logic GD54xx (X.Org DDX)"));
    CHECK(strstr(module_text, "\"CIRRUS.CKM\"") && strstr(module_text, ".id = \"cirrus\"") && strstr(module_text, ".attempt_files = {\"accel.cfg\"}") &&
          strstr(module_text, ".framebuffer_bar = 0") && strstr(module_text, ".attempt_3d_mask = 0") && strstr(driver_text, "#define ATTEMPT_LEAF \"accel.cfg\""));
    CHECK(strstr(module_text, ".exit = cirrus_module_exit") && strstr(driver_text, "void cirrus_module_exit(void)"));
    CHECK(strstr(driver_text, ".id=\"cirrus\"") && strstr(driver_text, ".framebuffer_bar=0,.framebuffer_bar_for=frame_bar"));
    puts("PASS CIRRUS.CKM declarations: provider id, name, attempt leaf, BAR 0 and the thirteen PCI ids equal the DDX driver's matches[] in order; the three Laguna records name BAR 1; exit gives the windows back");
}
int main(void)
{
    stub_table_test(); policy_test(); topology_test(); bar_test(); load_test(); retained_test(); refusals_test();
    load_only_test(); enter_test(); copies_and_clears_test(); module_declaration_test();
    printf("kmod display registry and marker worker: %u failures\n", failures);
    return failures ? 1 : 0;
}
