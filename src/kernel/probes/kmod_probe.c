/* fx-kmod K1: the unload/reload cycle of a loaded display module on a booted
 * machine (docs/design/kernel-modules.md KM10, KM13; the lead's QEMU check on
 * qemu-desktop-1998, whose GD5446 binds CIRRUS.CKM). Selector f6:kmod-cycle.
 * It waits for a display module that is LIVE with a binding, unloads it
 * through the core of system call 106 (the owner's explicit unload, KM10.2),
 * checks the release and the hand-back to the firmware driver, then asks the
 * loader to load it again (LOAD_MODULE: the class selection runs again) and
 * waits for the new binding. Records only; it changes no setting.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/probe.h>
#include <ciuki/kmod.h>
#include <ciuki/kmod_request.h>
#include <ciuki/display_driver.h>

static const char *state_name(enum kmod_module_state s)
{
    static const char *const names[] = { "free", "loading", "live", "going", "released", "defunct" };
    return (unsigned)s < sizeof(names) / sizeof(names[0]) ? names[s] : "unknown";
}
/* A display module that is LIVE with a binding, within `ms`. */
static int bound_display_module(uint32_t ms, struct kmod_module_status *st)
{
    const struct kmod_manifest *m = kmod_manifest();
    uint64_t deadline = deadline_after_ms(ms);
    for (;;) {
        for (uint32_t i = 0; m && i < m->header->module_count; i++)
            if (m->modules[i].class_id == CKM_DISPLAY && kmod_module_status(i, st) && st->state == KMOD_LIVE &&
                st->bindings) return (int)i;
        if (deadline_passed(deadline)) return -1;
        task_sleep_ms(100);
    }
}
static int request(uint32_t action, const char *name, struct ciuki_driver_control *io)
{
    *io = (struct ciuki_driver_control){ .version = CIUKI_DRIVER_CONTROL_VERSION, .size = sizeof(*io),
                                         .action = action, .wait_ms = CIUKI_DRIVER_WAIT_MAX_MS };
    for (unsigned i = 0; name[i] && i + 1 < sizeof(io->name); i++) io->name[i] = name[i];
    return kmod_request_submit(io, true);
}
static int probe_kmod_cycle(void)
{
    const char *probe = "kmod-cycle";
    rec_emit(probe, "BEGIN", 0);
    const struct kmod_manifest *m = kmod_manifest();
    if (!m || !m->header->module_count) { rec_emit(probe, "END", "status=FAIL reason=no_manifest"); return -2; }
    struct kmod_module_status st;
    int index = bound_display_module(60000, &st);
    if (index < 0) {
        for (uint32_t i = 0; i < m->header->module_count; i++)
            if (kmod_module_status(i, &st))
                rec_emit(probe, "DATA", "case=state name=%s state=%s bindings=%u reason=%s", st.name,
                         state_name(st.state), st.bindings, st.reason[0] ? st.reason : "none");
        rec_emit(probe, "END", "status=FAIL reason=no_bound_display_module");
        return -19;
    }
    char name[CKM_NAME_BYTES];
    for (unsigned i = 0; i < sizeof(name); i++) name[i] = st.name[i];
    const struct display_driver *before = display_driver_bound();
    rec_emit(probe, "READY", "name=%s state=%s bindings=%u loads=%u ro_bytes=%u rw_bytes=%u driver=%s",
             name, state_name(st.state), st.bindings, st.loads, st.ro_bytes, st.rw_bytes, before ? before->id : "none");
    /* The owner's explicit unload (KM10.2): every binding ends, then the module. */
    struct ciuki_driver_control io;
    int r = request(CIUKI_DRIVER_UNLOAD_MODULE, name, &io);
    (void)kmod_module_status((unsigned)index, &st);
    const struct display_driver *after = display_driver_bound();
    struct display_binding_ref ref;
    bool still_bound = display_driver_binding(&ref);
    bool unloaded = !r && io.status == CIUKI_DRIVER_REQ_DONE && !io.result && st.state == KMOD_RELEASED &&
                    !st.bindings && !still_bound;
    rec_emit(probe, "DATA", "case=unload call=%d status=%u result=%d step=%u reason=%s state=%s unloads=%u retired_pages=%u driver=%s",
             r, io.status, io.result, io.step, io.reason[0] ? io.reason : "none", state_name(st.state), st.unloads,
             kmod_retired_pages(), after ? after->id : "none");
    /* Reload: the class selection runs again for the unbound device. */
    r = request(CIUKI_DRIVER_LOAD_MODULE, name, &io);
    struct kmod_module_status again;
    int rebound = bound_display_module(60000, &again);
    bool reloaded = !r && io.status == CIUKI_DRIVER_REQ_DONE && !io.result && rebound == index &&
                    again.loads == st.loads + 1;
    const struct display_driver *now = display_driver_bound();
    rec_emit(probe, "DATA", "case=reload call=%d status=%u result=%d reason=%s state=%s loads=%u bindings=%u driver=%s",
             r, io.status, io.result, io.reason[0] ? io.reason : "none",
             rebound >= 0 ? state_name(again.state) : "unbound", rebound >= 0 ? again.loads : 0u,
             rebound >= 0 ? again.bindings : 0u, now ? now->id : "none");
    bool ok = unloaded && reloaded;
    rec_emit(probe, "END", "status=%s", ok ? "PASS" : "FAIL");
    return ok ? 0 : -5;
}
CIUKI_F6_PROBE("kmod-cycle", probe_kmod_cycle);
