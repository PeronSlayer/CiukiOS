/* fx-selftest checks: bounded, read-mostly observations of the ordinary
 * drivers. No check writes a file (the report is written by selftest.c),
 * changes a saved setting, powers off or reboots. Absent devices SKIP.
 * Sources and exceptions: docs/design/self-test.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/task.h>
#include <ciuki/sync.h>
#include <ciuki/abi.h>
#include <ciuki/storage.h>
#include <ciuki/ata.h>
#include <ciuki/usb.h>
#include <ciuki/net.h>
#include <ciuki/audio.h>
#include <ciuki/audio_backend.h>
#include <ciuki/fbdev.h>
#include <ciuki/display.h>
#include <ciuki/display_driver.h>
#include <ciuki/biosvm.h>
#include <ciuki/thinkpad_ec.h>
#include <ciuki/power.h>
#include <ciuki/power_source.h>
#include <ciuki/mm.h>
#include <ciuki/ledger.h>
#include <ciuki/supervisor.h>
#include <ciuki/com.h>
#include <ciuki/selftest.h>
#include <ciuki/pbkdf2.h> /* sec-k08: security.kdf */
#include <ciuki/security.h>
#include <ciuki/desktop.h>
#include <ciuki/files.h>   /* fx-selftest2: the native read path */
#include <ciuki/cpustat.h>
#include <ciuki/bootlog.h>
#include "../fs/vfs_table_pages.h" /* fx-bootmap: tables outside the boot map */

/* Optional subsystems: an image or configuration without them reads as an
 * absent device, never as a link error. */
#pragma weak w32_render3d_selftest
#pragma weak apm_platform_selftest
#pragma weak biosvm_video_state_snapshot
#pragma weak display_selftest_info
#pragma weak power_s5_fallback_qualified
#pragma weak power_s5_fallback_state
#pragma weak power_s5_fallback_data
#pragma weak power_source_snapshot
#pragma weak thinkpad_ec_smbios_snapshot
#pragma weak thinkpad_ec_poll_state
#pragma weak net_state_snapshot
#pragma weak net_count
#pragma weak net_get
#pragma weak usb_count
#pragma weak usb_get
#pragma weak ata_inventory_get
#pragma weak com_snapshot
void net_settings_get(unsigned, struct ciuki_net_config *) __attribute__((weak));
/* sec-user-06: the security figures (a kernel without LOGON or the trusted
 * console reads as absent). */
#pragma weak security_roles_active
#pragma weak security_console_created
extern int input_selftest_attention(void) __attribute__((weak));   /* drivers/i8042.c, ciuki/input.h */
#pragma weak grants_console_timing
#pragma weak selftest_request_registry_backup
#pragma weak selftest_figure
int net_stack_dhcp_error(unsigned) __attribute__((weak));
/* fx-selftest2 producers (an absent one reads as not built). */
#pragma weak fbdev_selftest
#pragma weak display_present_selftest
#pragma weak selftest_request_figure
#pragma weak selftest_dos_ran
#pragma weak cpu_totals_snapshot
#pragma weak bootlog_snapshot

static struct serial_stats serial_start;
static struct kheap_ledger heap_start;
static uint32_t pmm_refused_start, pmm_free_start;
/* fx-selftest2: the accelerator and mode-set evidence at the start of the run. */
static struct fbdev_selftest accel_start;
static struct display_selftest_info display_start;

void selftest_checks_begin(void)
{
    serial_snapshot(&serial_start);
    kheap_snapshot(&heap_start);
    pmm_refused_start = pmm_refusals();
    pmm_free_start = pmm_free_count();
    memset(&accel_start, 0, sizeof(accel_start));
    if (fbdev_selftest) (void)fbdev_selftest(&accel_start, false);
    memset(&display_start, 0, sizeof(display_start));
    if (display_selftest_info) display_selftest_info(&display_start);
}

#define CHECK(name) static void name(void *ctx, const struct selftest_check *c, uint64_t until, struct selftest_result *r)
#define UNUSED (void)ctx; (void)c; (void)until
static void pass(struct selftest_result *r) { selftest_set(r, SELFTEST_PASS, 0); }
static void skip(struct selftest_result *r, const char *reason) { selftest_set(r, SELFTEST_SKIP, reason); }
static void fail(struct selftest_result *r, const char *reason) { selftest_set(r, SELFTEST_FAIL, reason); }
static uint64_t now(void) { return g_ticks; }
/* Sleep in 10 ms steps until done() or reserve ms before until. */
static bool wait_for(bool (*done)(void), uint64_t until, uint32_t reserve)
{
    while (!done()) {
        if (now() + reserve >= until) return false;
        task_sleep_ms(10);
    }
    return true;
}
/* ---- serial ---------------------------------------------------------- */
static const char *com_origin(uint32_t origin)
{ return origin == CIUKI_COM_BDA ? "bda" : origin == CIUKI_COM_PNP ? "pnp" : origin == CIUKI_COM_PCI ? "pci" : "other"; }
/* The kernel UART (loader and kernel probe results) and the ports the COM
 * driver admitted from the BIOS data area 0040:0000 (com_bda_discover at
 * boot), PnP and PCI: number:base:irq:origin:state for each. */
CHECK(check_serial)
{
    UNUSED;
    struct serial_stats st; serial_snapshot(&st);
    selftest_figures(r, "loader_state=%u base=0x%x divisor=%u kernel_present=%u probe_result=%u fifo=%u",
                     g_boot.uart_state, g_boot.uart_base, g_boot.uart_divisor, st.present,
                     (unsigned)st.probe_result, serial_fifo_size());
    char ports[100]; size_t used = 0; unsigned count = 0, bda = 0;
    ports[0] = 0;
    for (unsigned i = 0; com_snapshot && i < CIUKI_COM_MAX; i++) {
        struct ciuki_com_status com; const char *why = 0;
        if (!com_snapshot(i, &com, &why)) continue;
        count++; bda += com.origin == CIUKI_COM_BDA;
        int w = ksnprintf(ports + used, sizeof(ports) - used, "%s%u:%x:%u:%s:%s", used ? "," : "", com.number, com.base,
                          com.irq, com_origin(com.origin), com.flags & CIUKI_COM_READY ? "ready" :
                          com.flags & CIUKI_COM_QUARANTINED ? "quarantined" : "present");
        if (w > 0 && used + (size_t)w < sizeof(ports)) used += (size_t)w;
        else { ports[used] = 0; selftest_figures(r, "com_list_truncated=1"); break; }
    }
    selftest_figures(r, "com_ports=%u bda_ports=%u", count, bda);
    selftest_token(r->figures, sizeof(r->figures), "com", used ? ports : "-");
    if (!bda && !st.present) skip(r, "no_uart");
    else if (st.present && st.probe_result == SERIAL_PROBE_OK) pass(r);
    else fail(r, st.present ? "probe" : "listed_but_absent");
}
CHECK(check_serial_records)
{
    UNUSED;
    struct serial_stats st; serial_snapshot(&st);
    selftest_figures(r, "accepted=%llu sent=%llu queued=%u dropped=%u periodic_dropped=%u evidence_dropped=%u resent=%u",
                     (unsigned long long)(st.accepted - serial_start.accepted),
                     (unsigned long long)(st.sent - serial_start.sent), st.queued,
                     st.dropped - serial_start.dropped, st.periodic_dropped - serial_start.periodic_dropped,
                     st.evidence_dropped - serial_start.evidence_dropped, st.resent - serial_start.resent);
    if (!st.present) skip(r, "no_uart");
    else if (st.evidence_dropped != serial_start.evidence_dropped || st.resent != serial_start.resent)
        fail(r, "records_lost");
    else pass(r);
}

/* ---- memory ---------------------------------------------------------- */
static void memory_figures(struct selftest_result *r, bool *ok)
{
    *ok = ledger_reconcile();
    struct mm_ledger v; ledger_snapshot(&v);
    struct kheap_ledger h; kheap_snapshot(&h);
    selftest_figures(r, "free_pages=%u total_pages=%u normal_free=%u dma_free=%u heap_pages=%u heap_bytes=%u heap_peak=%u ledger_mismatches=%u",
                     pmm_free_count(), pmm_total_usable(), v.zone[ZONE_NORMAL].free, v.zone[ZONE_DMA].free,
                     h.pages, (unsigned)h.in_use, (unsigned)h.peak, v.mismatches);
}
CHECK(check_memory_start)
{
    UNUSED;
    bool ok; memory_figures(r, &ok);
    selftest_figures(r, "heap_refused=%u pmm_refused=%u", heap_start.refused, pmm_refused_start);
    if (ok) pass(r); else fail(r, "ledger");
}
CHECK(check_memory_end)
{
    UNUSED;
    bool ok; memory_figures(r, &ok);
    struct kheap_ledger h; kheap_snapshot(&h);
    uint32_t heap_refused = h.refused - heap_start.refused, pmm_refused = pmm_refusals() - pmm_refused_start;
    selftest_figures(r, "run_heap_refused=%u run_pmm_refused=%u free_delta=%d",
                     heap_refused, pmm_refused, (int)pmm_free_count() - (int)pmm_free_start);
    if (!ok) fail(r, "ledger");
    else if (heap_refused || pmm_refused) fail(r, "allocation_refused");
    else pass(r);
}

#include <ciuki/edid.h>
#pragma weak display_driver_bound_id
#pragma weak display_driver_enter
#pragma weak display_driver_leave
#pragma weak display_monitor_query
#pragma weak display_query
/* ---- display --------------------------------------------------------- */
static const char *driver_name(void)
{
    /* fx-kmod KM10.7 rule 1: the id of a module-bound driver is read under its
     * binding and returned as the registry's own copy. */
    return display_driver_bound_id ? display_driver_bound_id() : (display_driver_bound() ? display_driver_bound()->id : "none");
}
CHECK(check_display_info)
{
    UNUSED;
    const struct fb_device *fb = fbdev_get();
    const struct pci_func *pci = display_driver_owner();
    static struct ciuki_monitor_info monitor;
    monitor=(struct ciuki_monitor_info){.version=CIUKI_MONITOR_VERSION,.size=sizeof(monitor)};
    if (display_monitor_query) (void)display_monitor_query(&monitor);
    else {
        if (g_boot.flags&CBI_F_EDID_VALID) (void)ciuki_edid_decode(g_boot.edid,&monitor);
        if (g_boot.panel_width && g_boot.panel_height) {
            monitor.native_width=g_boot.panel_width;monitor.native_height=g_boot.panel_height;
            monitor.flags|=CIUKI_MONITOR_PANEL;
        }
    }
    unsigned panel_w=monitor.native_width,panel_h=monitor.native_height;
    bool edid=!!(monitor.flags&CIUKI_MONITOR_EDID_VALID);
    static struct ciuki_display_info inventory;
    inventory=(struct ciuki_display_info){.version=CIUKI_DISPLAY_VERSION,.size=sizeof(inventory)};
    if (!display_query || display_query(&inventory)) {
        inventory.mode_count=g_boot.display.mode_count;
        if (inventory.mode_count>CIUKI_DISPLAY_MAX_MODES) inventory.mode_count=CIUKI_DISPLAY_MAX_MODES;
        memcpy(inventory.modes,g_boot.display.modes,inventory.mode_count*sizeof(inventory.modes[0]));
    }
    selftest_figures(r, "mode=0x%x width=%u height=%u bpp=%u pitch=%u vbe=0x%x vram_kib=%u modes=%u edid=%u panel=%ux%u",
                     fb->mode_id, fb->width, fb->height, fb->bpp, fb->pitch, g_boot.display.vbe_version,
                     g_boot.display.vram_bytes / 1024u, inventory.mode_count, edid, panel_w, panel_h);
    selftest_token(r->figures, sizeof(r->figures), "driver", driver_name());
    if (pci) selftest_figures(r, "pci=%04x:%04x", pci->vendor, pci->device);
    char oem[3][40];
    const char *src[3] = { g_boot.display.oem, g_boot.display.vendor, g_boot.display.product };
    for (unsigned i = 0; i < 3; i++) {
        unsigned k = 0;
        for (; k < sizeof(oem[i]) - 1 && src[i][k]; k++) oem[i][k] = src[i][k];
        oem[i][k] = 0;
    }
    char tokens[SELFTEST_FIGURES] = "";
    selftest_token(tokens, sizeof(tokens), "oem", oem[0]);
    selftest_token(tokens, sizeof(tokens), "vendor", oem[1]);
    selftest_token(tokens, sizeof(tokens), "product", oem[2]);
    selftest_detail(c->id, "%s", tokens);
    /* Mode lists in groups whose detail record (prefix, "line=N modes=")
     * stays one serial record: 30 + 1 + 8 + 6 + 112 < SELFTEST_RECORD_FIELDS. */
    for (unsigned i = 0, line = 0; i < inventory.mode_count; line++) {
        char list[112]; size_t used = 0; list[0] = 0;
        for (; i < inventory.mode_count && used + 24 < sizeof(list); i++) {
            const struct ciuki_display_mode *m = &inventory.modes[i];
            int w = ksnprintf(list + used, sizeof(list) - used, "%s%x:%ux%ux%u%s", used ? "," : "",
                              m->id, m->width, m->height, m->bpp, m->linear ? "" : "b");
            if (w > 0) used += (size_t)w;
        }
        selftest_detail(c->id, "line=%u modes=%s", line, list);
    }
    if (!fb->present) skip(r, "no_framebuffer"); else pass(r);
}
static uint16_t listed_mode(unsigned width, unsigned height, unsigned bpp)
{
    for (unsigned i = 0; i < g_boot.display.mode_count && i < CBI_DISPLAY_MAX; i++) {
        const struct ciuki_boot_display_mode *m = &g_boot.display.modes[i];
        if (m->width == width && m->height == height && m->bpp == bpp && m->linear) return m->id;
    }
    return 0;
}
static bool same_layout(const struct fb_device *a, const struct fb_device *b)
{
    return a->present && b->present && a->width == b->width && a->height == b->height &&
           a->pitch == b->pitch && a->bpp == b->bpp && a->phys == b->phys && a->mode_id == b->mode_id;
}
/* The desktop's own mode-switch path (VBE 4F02 through the display
 * service, or the bound native provider), set and restored, before the
 * desktop starts. display_check_* arms its five-second watchdog. */
static void mode_check(unsigned bpp, struct selftest_result *r)
{
    const struct fb_device original = *fbdev_get();
    uint16_t id = listed_mode(640, 480, bpp);
    selftest_figures(r, "mode=0x%x desktop_mode=0x%x", id, original.mode_id);
    if (!original.present) { skip(r, "no_framebuffer"); return; }
    if (!id) { skip(r, "not_listed"); return; }
    if (id == original.mode_id) { skip(r, "desktop_mode"); return; }
    uint64_t t0 = now();
    int e = display_check_begin(id);
    uint64_t set_ms = now() - t0;
    const struct fb_device *fb = fbdev_get();
    bool geometry = !e && fb->present && fb->width == 640 && fb->height == 480 && fb->bpp == bpp;
    if (!e) task_sleep_ms(300);
    t0 = now();
    int restore = e ? 0 : display_check_end();
    uint64_t restore_ms = now() - t0;
    bool restored = same_layout(fbdev_get(), &original);
    selftest_figures(r, "set_ms=%llu result=%d geometry=%u restore_ms=%llu restore=%d restored=%u",
                     (unsigned long long)set_ms, e, geometry, (unsigned long long)restore_ms, restore, restored);
    if (!e && geometry && !restore && restored) pass(r);
    else fail(r, e ? "mode_set" : !geometry ? "geometry" : restore ? "restore" : "not_restored");
}
CHECK(check_mode_8) { UNUSED; mode_check(8, r); }
CHECK(check_mode_32) { UNUSED; mode_check(32, r); }

static bool desktop_ready(void)
{
    struct display_selftest_info d = {0};
    if (display_selftest_info) display_selftest_info(&d);
    return supervisor_desktop_pid() && d.desktop_frames > 0;
}
/* The trusted logon screen draws first. It is not the user's desktop. */
static bool session_display(void) { return grants_display_pid() != 0; }
CHECK(check_desktop)
{
    UNUSED;
    const uint64_t logon_limit = 600000, startup_limit = 90000;
    uint64_t t0 = now(), created = 0;
    bool logged_on = false;
    /* Observe SESSION_CREATE, not display activation: launch time belongs
     * to the 90 s startup budget. A late session cannot restart either clock. */
    for (;;) {
        if (security_console_created && security_console_created(&created)) {
            logged_on = created <= t0 + logon_limit;
            break;
        }
        if (now() >= t0 + logon_limit) break;
        task_sleep_ms(10);
    }
    uint64_t logon_ms = logged_on ? (created > t0 ? created - t0 : 0) : logon_limit;
    uint64_t began = now();
    uint64_t deadline = created + startup_limit;
    if (deadline > until) deadline = until;
    bool ok = logged_on && now() < deadline && wait_for(desktop_ready, deadline, 200);
    uint64_t t1 = now();
    bool session = ok && now() < deadline && wait_for(session_display, deadline, 200);
    struct display_selftest_info d = {0};
    if (display_selftest_info) display_selftest_info(&d);
    selftest_figures(r, "pid=%u frames=%u logon_ms=%llu wait_ms=%llu deaths=%u restarts=%u session=%u session_ms=%llu",
                     supervisor_desktop_pid(), d.desktop_frames, (unsigned long long)logon_ms, (unsigned long long)(t1 - began),
                     supervisor_desktop_deaths(), supervisor_desktop_restarts(), session, (unsigned long long)(now() - t1));
    if (ok && session) pass(r);
    else fail(r, !logged_on ? "no_logon" : !ok ? (supervisor_desktop_pid() ? "no_frame" : "no_desktop") : "no_session");
}
static bool desktop_up(void) { return supervisor_desktop_pid() != 0; }

/* fx-kmod K2 (docs/design/kernel-modules.md KM10.7.1 "Convert"): the bound
 * driver's 3D qualification through its provider operation, read into
 * built-in character arrays (display_3d_report). No built-in code names a
 * family's symbol, and nothing here keeps a pointer into a module: the
 * binding is entered before `bound` is read (KM10.3) and left after the
 * copy. A refused entry (the binding is stopping), no bound driver and a
 * driver without the operation all read as "no 3D backend". */
static struct display_3d_report report3d;
static void report3d_read(void)
{
    report3d = (struct display_3d_report){0};
    struct display_binding_ref token = {0, 0};
    if (display_driver_enter && !display_driver_enter(&token)) return;
    const struct display_driver *d = display_driver_bound();
    if (d && d->qualification_report) {
        d->qualification_report(&report3d);
        /* The provider's copies are bounded; a module is never trusted to
         * have terminated them. */
        report3d.result[sizeof(report3d.result) - 1] = 0;
        report3d.reason[sizeof(report3d.reason) - 1] = 0;
        report3d.marker[sizeof(report3d.marker) - 1] = 0;
        if (report3d.phase_count > DISPLAY_3D_REPORT_PHASES) report3d.phase_count = DISPLAY_3D_REPORT_PHASES;
        for (unsigned i = 0; i < DISPLAY_3D_REPORT_PHASES; i++)
            report3d.phases[i].name[sizeof(report3d.phases[i].name) - 1] = 0;
    }
    if (display_driver_leave) display_driver_leave(&token);
}
static bool report3d_finished(void)
{
    report3d_read();
    return report3d.finished;
}
static bool report3d_scheduled(void)
{
    report3d_read();
    return report3d.scheduled || report3d.finished;
}
/* The 2D activation schedules the qualification (the driver's boot
 * diagnostic) and the qualification waits for the desktop's first frame; a run that is
 * not scheduled within this grace never will be on this start. */
#define SCHEDULE_GRACE_MS 15000u
/* A driver may own the 3D qualification of its device through the optional
 * display_driver.qualify_3d hook (-ENOSYS: not applicable, the generic
 * render3d report applies). Returns true when the hook handled the check. */
static bool driver_3d_probe(struct selftest_result *r)
{
    const struct display_driver *d = display_driver_bound();
    const struct pci_func *p = display_driver_owner();
    const struct fb_device *fb = fbdev_get();
    if (!d || !d->qualify_3d || !p || !fb || !fb->present) return false;
    /* KM10.3: an unlocked path into provider code enters its binding. */
    struct display_binding_ref token = {0, 0};
    if (display_driver_enter && !display_driver_enter(&token)) return false;
    int e = d->qualify_3d(p, fb);
    if (display_driver_leave) display_driver_leave(&token);
    if (e == -ENOSYS) return false;
    /* fx-i915 round 3: the hook serves nv2d (nouveau) and intel2d (i915). */
    selftest_figures(r, "driver_probe=%d driver=%s pci=%04x:%04x", e, d->id ? d->id : "-", p->vendor, p->device);
    if (!e) pass(r);
    else if (e == -ENODEV || e == -EOPNOTSUPP) skip(r, "no_3d_backend");
    else fail(r, "driver_probe");
    return true;
}
CHECK(check_3d)
{
    UNUSED;
    if (driver_3d_probe(r)) return;
    report3d_read();
    if (!report3d.present) { skip(r, "no_3d_backend"); return; }
    uint64_t t0 = now();
    uint64_t grace = t0 + SCHEDULE_GRACE_MS < until ? t0 + SCHEDULE_GRACE_MS : until;
    bool scheduled = wait_for(report3d_scheduled, grace, 0);
    bool done = scheduled && wait_for(report3d_finished, until, 300);
    struct display_3d_report *p = &report3d;
    selftest_figures(r, "wait_ms=%llu scheduled=%u active=%u", (unsigned long long)(now() - t0), p->scheduled, p->active);
    if (!p->scheduled && !p->finished) {
        struct ciuki_display_engine_info engine = { .version = 1, .size = sizeof(engine) };
        display_driver_info(&engine);
        selftest_figures(r, "engine_kind=%u engine_ready=%u engine_quarantined=%u", engine.kind, engine.ready,
                         engine.quarantined);
        fail(r, "not_scheduled");
        return;
    }
    if (!done) { fail(r, "timeout"); return; }
    selftest_token(r->figures, sizeof(r->figures), "result", p->result);
    selftest_token(r->figures, sizeof(r->figures), "why", p->reason);
    selftest_token(r->figures, sizeof(r->figures), "marker", p->marker);
    selftest_figures(r, "error=%d elapsed_us=%llu failed_phase=%u triangles=%llu packets=%llu copies=%llu",
                     p->error, (unsigned long long)p->elapsed_us, p->failed_phase,
                     (unsigned long long)p->triangles, (unsigned long long)p->packets, (unsigned long long)p->copies);
    selftest_figures(r, "fullsize=%u perspective=%u d24s8=%u rgb565=%u heap=%u required=%u free_vram=%u largest_vram=%u texture=%u",
                     p->fullsize, p->perspective, p->depth24, p->color565, p->heap_bytes, p->required,
                     p->free_vram, p->largest_vram, p->texture_bytes);
    for (unsigned i = 0; i < p->phase_count && i < DISPLAY_3D_REPORT_PHASES; i += 4) {
        char line[SELFTEST_FIGURES] = "";
        for (unsigned k = i; k < i + 4 && k < p->phase_count; k++) {
            char key[8], value[64];
            ksnprintf(key, sizeof(key), "p%u", k);
            ksnprintf(value, sizeof(value), "%s:%u:%d", p->phases[k].name[0] ? p->phases[k].name : "?",
                      p->phases[k].us, p->phases[k].error);
            selftest_token(line, sizeof(line), key, value);
        }
        selftest_detail(c->id, "%s", line);
    }
    if (p->qualified) pass(r); else fail(r, p->lost ? "device_lost" : "not_qualified");
}
CHECK(check_gl)
{
    UNUSED;
    if (!w32_render3d_selftest) { skip(r, "not_built"); return; }
    report3d_read();
    bool present = report3d.present;
    if (present && !report3d.qualified) { skip(r, "3d_not_qualified"); return; }
    struct render3d_selftest g = {0};
    uint64_t budget = until > now() + 500 ? until - now() - 500 : 0;
    int e = w32_render3d_selftest(&g, budget > 8000 ? 8000 : (uint32_t)budget);
    selftest_token(r->figures, sizeof(r->figures), "stage", e == -ETIMEDOUT && !g.stage ? "worker" : g.stage);
    selftest_figures(r, "error=%d hardware=%u expected=0x%08x actual=0x%08x size=%ux%u draw_ms=%u",
                     e, g.hardware, g.expected, g.actual, g.width, g.height, g.elapsed_ms);
    if (!e && g.hardware) pass(r);
    else if (e == -EOPNOTSUPP && !present) skip(r, "no_3d_backend");
    else fail(r, !e ? "software_context" : "draw");
}
CHECK(check_2d)
{
    UNUSED;
    uint64_t began = now();
    struct ciuki_display_engine_info info = { .version = 1, .size = sizeof(info) };
    display_driver_info(&info);
    const char *disabled = 0;
    bool off = display_accel_disabled(&disabled);
    /* fx-idle43: desktop.start may have observed the logon screen's frame;
     * the new session owns the display before its first accelerated draw.
     * Wait for real presenter evidence, not setup/diagnostic commands. */
    while (!off && info.kind == CIUKI_ENGINE_NATIVE && info.ready && !info.quarantined &&
           !info.native_used && now() + 100 < until) {
        task_sleep_ms(10);
        display_driver_info(&info);
    }
    selftest_detail(c->id, "wait_ms=%llu", (unsigned long long)(now() - began));
    uint64_t native = 0, software = 0;
    char ops[160] = "";
    for (unsigned i = 0; i < CIUKI_ENGINE_OPERATIONS; i++) {
        native += info.native[i]; software += info.software[i];
        char key[8], value[48];
        ksnprintf(key, sizeof(key), "op%u", i);
        ksnprintf(value, sizeof(value), "%llu/%llu", (unsigned long long)info.native[i], (unsigned long long)info.software[i]);
        selftest_token(ops, sizeof(ops), key, value);
    }
    char id[20]; unsigned k = 0;
    for (; k < sizeof(id) - 1 && k < sizeof(info.driver_id) && info.driver_id[k]; k++) id[k] = info.driver_id[k];
    id[k] = 0;
    char why[64]; k = 0;
    for (; k < sizeof(why) - 1 && k < sizeof(info.reason) && info.reason[k]; k++) why[k] = info.reason[k];
    why[k] = 0;
    selftest_token(r->figures, sizeof(r->figures), "driver", id);
    selftest_figures(r, "kind=%u ready=%u native_used=%u cpu_ready=%u quarantined=%u native_ops=%llu software_ops=%llu",
                     info.kind, info.ready, info.native_used, info.cpu_ready, info.quarantined,
                     (unsigned long long)native, (unsigned long long)software);
    selftest_token(r->figures, sizeof(r->figures), "state", why);
    selftest_detail(c->id, "%s", ops);
    if (off) skip(r, "disabled");
    else if (info.kind == CIUKI_ENGINE_NONE || (info.kind == CIUKI_ENGINE_SOFTWARE && !memcmp(why, "no_driver", 10)))
        skip(r, "no_driver");   /* no native 2D driver for this adapter: the software DIB engine draws */
    else if (info.quarantined) fail(r, "quarantined");
    else if (!info.ready) fail(r, "not_ready");
    else if (!info.native_used) fail(r, "unused");
    else pass(r);
}
static bool repainted(void)
{
    struct display_selftest_info d = {0};
    if (display_selftest_info) display_selftest_info(&d);
    return !d.frame_pending;
}
/* The DOS full-screen display transaction without a guest: the current
 * policy (native provider or the VESA driver) sets the mode on the panel,
 * then restores the desktop and waits for its repaint. */
static void fullscreen_check(uint16_t mode, uint64_t until, struct selftest_result *r)
{
    selftest_figures(r, "mode=0x%x", mode);
    if (!desktop_up()) { skip(r, "no_desktop"); return; }
    if (!session_display()) { skip(r, "no_session"); return; }
    if (mode > 0x7F && !display_fullscreen_supported(mode)) { skip(r, "unsupported"); return; }
    (void)wait_for(repainted, until, 8000);
    const struct fb_device original = *fbdev_get();
    struct biosvm_video_state before = {0}, after = {0};
    if (biosvm_video_state_snapshot) biosvm_video_state_snapshot(&before);
    uint64_t t0 = now();
    int e = display_fullscreen_begin(mode);
    uint64_t enter_ms = now() - t0, leave_ms = 0, repaint_ms = 0;
    struct display_selftest_info d = {0};
    if (display_selftest_info) display_selftest_info(&d);
    int end = 0;
    if (!e) {
        const struct fb_device *fb = fbdev_get();
        selftest_figures(r, "lfb=%u", fb->present);
        task_sleep_ms(500);
        t0 = now();
        end = display_fullscreen_end();
        leave_ms = now() - t0;
    }
    t0 = now();
    bool painted = wait_for(repainted, until, 300);
    repaint_ms = now() - t0;
    bool restored = same_layout(fbdev_get(), &original);
    if (biosvm_video_state_snapshot) biosvm_video_state_snapshot(&after);
    selftest_token(r->figures, sizeof(r->figures), "provider",
                   d.last_provider == 1 ? "native" : d.last_provider == 2 ? "firmware" : "none");
    selftest_figures(r, "result=%d refusal=%d enter_ms=%llu leave_ms=%llu end=%d restored=%u repaint_ms=%llu repainted=%u",
                     e, e == DISPLAY_FULLSCREEN_WINDOWED ? d.last_refusal : 0, (unsigned long long)enter_ms,
                     (unsigned long long)leave_ms, end, restored, (unsigned long long)repaint_ms, painted);
    if (after.queries != before.queries)
        selftest_figures(r, "state_bytes=%u state_query=%d state_save=%d state_restore=%d",
                         after.bytes, after.query_result, after.save_result, after.restore_result);
    if (!e && !end && restored && painted) pass(r);
    else fail(r, e == DISPLAY_FULLSCREEN_WINDOWED ? "refused" : e ? "recovery" : end ? "restore" :
                 !restored ? "not_restored" : "no_repaint");
}
CHECK(check_fs_101) { UNUSED; fullscreen_check(0x101, until, r); }
CHECK(check_fs_13) { UNUSED; fullscreen_check(0x13, until, r); }
CHECK(check_vbe_state)
{
    UNUSED;
    struct biosvm_video_state st = {0};
    if (biosvm_video_state_snapshot) biosvm_video_state_snapshot(&st);
    /* fx-vesaddx: the VESA driver saves the state in ScreenInit and
     * restores it when it leaves the screen (LeaveVT, CloseScreen). A BIOS
     * without 4F04h, or a state larger than the driver's pages, is restored
     * by mode number (upstream VESASaveRestore). */
    selftest_figures(r, "bytes=%u area=%u queries=%u saves=%u restores=%u query=%d save=%d restore=%d",
                     st.bytes, BIOSVM_VIDEO_STATE_MAX, st.queries, st.saves, st.restores,
                     st.query_result, st.save_result, st.restore_result);
    if (!st.queries) skip(r, "firmware_state_unused");
    else if (st.query_result) skip(r, "firmware_state_unsupported");
    else if (!st.bytes || st.bytes >= BIOSVM_VIDEO_STATE_MAX) fail(r, "state_size");
    else if (st.save_result || st.restore_result || !st.saves) fail(r, "round_trip");
    else pass(r);
}

/* ---- optical --------------------------------------------------------- */
static const char *media_text(enum atapi_media m)
{
    return m == ATAPI_READY ? "ready" : m == ATAPI_NO_MEDIUM ? "no_medium" : m == ATAPI_NOT_READY ? "not_ready" :
           m == ATAPI_CHANGED ? "changed" : "unknown";
}
static int optical_slot(struct storage *s)
{
    for (unsigned i = 0; s && i < STORAGE_DISKS; i++) if (s->optical_bindings[i].device) return (int)i;
    return -1;
}
static struct ata_device *optical_device;
static bool media_known(void)
{
    return optical_device && optical_device->media != ATAPI_UNKNOWN && optical_device->media != ATAPI_CHANGED;
}
CHECK(check_optical_drive)
{
    UNUSED;
    struct storage *s = storage_get();
    int slot = optical_slot(s);
    unsigned drives = 0;
    for (unsigned i = 0; s && i < STORAGE_DISKS; i++) drives += s->optical_bindings[i].device != 0;
    if (slot < 0) { selftest_figures(r, "drives=0"); skip(r, "no_optical_drive"); return; }
    optical_device = s->optical_bindings[slot].device;
    struct ata_device *d = optical_device;
    bool known = wait_for(media_known, until, 300);
    selftest_figures(r, "drives=%u slot=%d channel=%u unit=%u packet=%u dma=%u quarantined=%u",
                     drives, slot, d->channel ? d->channel->index : 0, d->unit, d->packet_bytes,
                     d->dma_enabled, d->block.quarantined);
    selftest_token(r->figures, sizeof(r->figures), "model", d->model);
    selftest_token(r->figures, sizeof(r->figures), "firmware", d->firmware);
    /* fx-emptydrive: the letter the drive owns with or without a disc. */
    unsigned letter = s->optical_bindings[slot].drive;
    selftest_figures(r, "letter=%c", letter >= 3 && letter < 26 ? 'A' + letter : '-');
    selftest_token(r->figures, sizeof(r->figures), "media", media_text(d->media));
    selftest_token(r->figures, sizeof(r->figures), "ready_stage", d->ready_stage ? d->ready_stage : "-");
    selftest_figures(r, "ready_error=%d sense=%x/%x/%x packets=%llu",
                     d->ready_error, d->sense_key, d->asc, d->ascq, (unsigned long long)d->packet_commands);
    if (d->block.quarantined) fail(r, "quarantined");
    else if (!known) fail(r, "media_state_unknown");
    else pass(r);
}
static struct vfs_table *optical_table;
/* fx-bootmap: the 32 KiB read buffer is a NORMAL page run for the duration of
 * the optical read check (the self-test boot only), with its VFS table. */
#define OPTICAL_BUFFER_BYTES 32768u
static uint8_t *optical_buffer;
static int optical_drive_letter(struct storage *s, int slot)
{
    for (unsigned drive = 3; drive < 26; drive++)
        if (s->vfs.ro_volumes[drive] == &s->optical[slot]) return (int)drive;
    return -1;
}
static int mounted_slot = -1;
static bool optical_mounted(void) { return optical_drive_letter(storage_get(), mounted_slot) >= 0; }
CHECK(check_optical_disc)
{
    UNUSED;
    struct storage *s = storage_get();
    int slot = optical_slot(s);
    if (slot < 0) { skip(r, "no_optical_drive"); return; }
    struct ata_device *d = s->optical_bindings[slot].device;
    selftest_token(r->figures, sizeof(r->figures), "media", media_text(d->media));
    if (d->media != ATAPI_READY) { skip(r, "no_disc"); return; }
    const struct atapi_toc *t = &d->toc;
    selftest_figures(r, "toc=%u tracks=%u first=%u last=%u leadout=%u audio_only=%u first_audio=%u session=%u",
                     t->valid, t->count, t->first, t->last, t->leadout, t->audio_only, t->first_audio, d->session_lba);
    if (t->valid && t->first_audio) { pass(r); selftest_token(r->figures, sizeof(r->figures), "disc", "audio_cd"); return; }
    mounted_slot = slot;
    bool mounted = wait_for(optical_mounted, until, 5000);
    const struct fs_ro_volume *ro = &s->optical[slot];
    selftest_token(r->figures, sizeof(r->figures), "label", ro->volume_label);
    if (!mounted) {
        selftest_token(r->figures, sizeof(r->figures), "mount", ro->diagnostic ? ro->diagnostic : "not_mounted");
        selftest_figures(r, "poll_result=%d", s->optical_bindings[slot].result);
        fail(r, "iso_mount");
        return;
    }
    int drive = optical_drive_letter(s, slot);
    char letter[2] = { (char)('A' + drive), 0 };
    selftest_token(r->figures, sizeof(r->figures), "drive", letter);
    int e = vfs_table_open(&s->vfs, &optical_table, (unsigned)drive);
    if (e) { selftest_figures(r, "table=%d", e); fail(r, "vfs"); return; }
    if (!(optical_buffer = kpages_alloc(OPTICAL_BUFFER_BYTES))) {
        vfs_table_close(&optical_table); selftest_figures(r, "buffer=%d", -ENOMEM); fail(r, "vfs"); return;
    }
    char pattern[8] = "X:\\*.*", path[FS_NAME_BYTES + 8];
    pattern[0] = letter[0];
    struct vfs_find find; struct fat_entry entry;
    e = vfs_find_first(optical_table, pattern, 0x21, &find, &entry);
    while (!e && (entry.attr & 0x10 || !entry.size)) e = vfs_find_next(optical_table, &find, &entry);
    uint64_t total = 0, t0 = now();
    uint32_t sum = 2166136261u;
    if (!e) {
        ksnprintf(path, sizeof(path), "%c:\\%s", letter[0], entry.name);
        selftest_token(r->figures, sizeof(r->figures), "file", entry.name);
        int fd = vfs_open(optical_table, path, VFS_READ, VFS_DENY_NONE, 0);
        if (fd < 0) e = fd;
        while (!e && total < 262144u && now() + 1000 < until) {
            size_t done = 0;
            e = vfs_read(optical_table, fd, optical_buffer, OPTICAL_BUFFER_BYTES, &done);
            if (!e && !done) break;
            sum = fnv1a32(optical_buffer, done, sum);
            total += done;
        }
        if (fd >= 0) (void)vfs_close(optical_table, fd);
    }
    uint64_t ms = now() - t0;
    vfs_table_close(&optical_table);
    kpages_free(optical_buffer, OPTICAL_BUFFER_BYTES); optical_buffer = 0;
    selftest_figures(r, "read_error=%d bytes=%llu read_ms=%llu kib_s=%llu fnv=%08x", e, (unsigned long long)total,
                     (unsigned long long)ms, (unsigned long long)(ms ? total * 1000u / 1024u / ms : 0), sum);
    if (!e && total) pass(r); else fail(r, "file_read");
}

/* ---- power ----------------------------------------------------------- */
static struct apm_selftest apm_view;
static bool apm_finished(void) { apm_platform_selftest(&apm_view); return apm_view.finished || !apm_view.attempted; }
CHECK(check_apm)
{
    UNUSED;
    if (!apm_platform_selftest) { skip(r, "not_built"); return; }
    (void)wait_for(apm_finished, until, 500);
    apm_platform_selftest(&apm_view);
    struct apm_selftest *a = &apm_view;
    selftest_figures(r, "attempted=%u finished=%u state=%u connected=%u version=0x%04x flags=0x%04x caps_valid=%u caps=0x%04x units=%u error=%d bios_error=0x%02x function=0x%04x transport=%d",
                     a->attempted, a->finished, a->state, a->connected, a->version, a->flags, a->capabilities_valid,
                     a->capabilities, a->units, a->error, a->bios_error, a->last_function, a->transport_error);
    selftest_token(r->figures, sizeof(r->figures), "why", a->reason ? a->reason : "-");
    struct biosvm_failure f = {0};
    biosvm_last_failure(&f);
    if (f.error) {
        selftest_token(r->figures, sizeof(r->figures), "fault", f.reason ? f.reason : "error");
        selftest_figures(r, "fault_function=0x%x fault_at=%04x:%04x fault_port=0x%x fault_int=0x%x",
                         f.function, f.cs, f.ip, f.port, f.interrupt);
    }
    if (!a->attempted) skip(r, "not_started");
    else if (!a->finished) fail(r, "discovery_timeout");
    else if (a->connected) pass(r);
    else if (a->state == 1 /* APM_ABSENT */) skip(r, "no_apm_bios");
    else if (a->state == 2 /* APM_EXCLUDED */) skip(r, "acpi_owner");
    else fail(r, "not_connected");
}
CHECK(check_acpi_s5)
{
    UNUSED;
    if (!g_boot.acpi_rsdp_phys) { skip(r, "no_acpi"); return; }
    bool qualified = power_s5_fallback_qualified ? power_s5_fallback_qualified() : false;
    const char *state = power_s5_fallback_state ? power_s5_fallback_state() : "not_built";
    struct acpi_soft_off o = {0};
    bool have = power_s5_fallback_data && power_s5_fallback_data(&o);
    selftest_figures(r, "rsdp=0x%x qualified=%u parsed=%u", g_boot.acpi_rsdp_phys, qualified, have);
    selftest_token(r->figures, sizeof(r->figures), "state", state);
    if (have) selftest_figures(r, "pm1a=0x%x pm1b=0x%x slp_typa=%u slp_typb=%u source=%u fadt_rev=%u smi_cmd=0x%x acpi_enable=0x%x sci=%u fadt_flags=0x%x",
                               o.pm1a_cnt, o.pm1b_cnt, o.slp_typa, o.slp_typb, o.source, o.fadt_revision,
                               o.smi_cmd, o.acpi_enable, o.sci_int, o.flags);
    if (power_source_snapshot) {
        struct power_source_snapshot p; power_source_snapshot(&p);
        selftest_figures(r, "provider=%u active=%u ac=%d battery=%d", p.provider, p.active,
                         (int)p.status.ac, (int)p.status.percent);
    }
    if (have && o.pm1a_cnt) pass(r); /* read-only: never enters S5 */
    else if (!strncmp(state, "policy", 7)) skip(r, "policy");
    else fail(r, "no_s5_data");
}
CHECK(check_ec)
{
    UNUSED;
    if (!thinkpad_ec_smbios_snapshot) { skip(r, "not_built"); return; }
    static struct thinkpad_ec_smbios id;
    thinkpad_ec_smbios_snapshot(&id);
    int poll = thinkpad_ec_poll_state ? thinkpad_ec_poll_state() : -1;
    selftest_token(r->figures, sizeof(r->figures), "verdict", id.verdict ? id.verdict : "-");
    selftest_token(r->figures, sizeof(r->figures), "vendor", id.vendor);
    selftest_token(r->figures, sizeof(r->figures), "product", id.product);
    selftest_token(r->figures, sizeof(r->figures), "bios", id.bios_version);
    selftest_figures(r, "smbios=%u eligible=%u poll_ms=%d volume_in_ec=%u master=%u/%u mute=%u",
                     id.valid, id.eligible, poll, audio.master_in_hardware, audio.master.left, audio.master.right,
                     audio.master.mute);
    if (!id.eligible) skip(r, "not_a_thinkpad");
    else if (poll < 0) fail(r, "ec_absent");
    else pass(r);
}

/* ---- audio ----------------------------------------------------------- */
CHECK(check_audio_device)
{
    UNUSED;
    selftest_token(r->figures, sizeof(r->figures), "backend", audio.backend_name ? audio.backend_name : "-");
    selftest_figures(r, "ready=%u touched=%u pci=%04x:%04x error=%d init_error=%d output_rate=%u quarantined=%u",
                     audio.ready, audio.backend_touched, audio.backend_pci.vendor, audio.backend_pci.device,
                     audio.error, audio.init_error, audio_output_rate(), audio.quarantined);
    selftest_token(r->figures, sizeof(r->figures), "state", audio.reason ? audio.reason : "-");
    if (audio.ready) pass(r);
    else if (!audio.backend_touched) skip(r, "no_device");
    else fail(r, "not_ready");
}
static struct ciuki_audio_frame_zero { int16_t l, r; } silence[512];
CHECK(check_audio_stream)
{
    UNUSED;
    if (!audio.ready) { skip(r, "no_device"); return; }
    struct audio_stream *s = 0;
    int e = audio_stream_open(&s);
    unsigned total = AUDIO_RATE / 2, sent = 0; /* 0.5 s of digital silence */
    uint64_t underruns = audio.underruns, t0 = now();
    struct audio_transport before = {0}, after = {0};
    audio_backend_snapshot(&before);
    if (!e) { s->draining = true; s->drain_goal = total; }
    while (!e && sent < total) {
        if (now() + 1000 >= until) { e = -ETIMEDOUT; break; }
        unsigned count = total - sent;
        if (count > ARRAY_SIZE(silence)) count = ARRAY_SIZE(silence);
        int wrote = audio_stream_enqueue(s, silence, count * sizeof(silence[0]));
        if (wrote > 0) sent += (unsigned)wrote / sizeof(silence[0]);
        else if (wrote != -EAGAIN) e = wrote;
        if (!e && sent < total) task_sleep_ms(1);
    }
    while (!e && (!s->drain_latched || audio.played_output < s->drain_output)) {
        if (audio.error) e = audio.error;
        else if (now() + 500 >= until) e = -ETIMEDOUT;
        else task_sleep_ms(1);
    }
    if (s) audio_stream_close(s);
    audio_backend_snapshot(&after);
    selftest_figures(r, "error=%d frames=%u stream_ms=%llu underruns=%llu irqs=%llu lead=%u",
                     e, sent, (unsigned long long)(now() - t0), (unsigned long long)(audio.underruns - underruns),
                     (unsigned long long)(after.irqs - before.irqs), audio.lead_periods);
    if (!e && sent == total) pass(r); else fail(r, "stream");
}
CHECK(check_midi)
{
    UNUSED;
    if (!audio.ready) { skip(r, "no_device"); return; }
    struct audio_stream *s = 0;
    int e = audio_stream_open(&s);
    /* MIDI 1.0 Channel Mode message: Control Change 123 All Notes Off. */
    struct ciuki_midi_data m = { .version = 1, .size = sizeof(m), .bytes = 3, .data = { 0xB0, 0x7B, 0x00 } };
    uint64_t t0 = now();
    if (!e) e = audio_midi_write(s, &m);
    bool allocated = !e && s && s->midi;
    while (!e && audio_midi_active(s) && now() + 300 < until) task_sleep_ms(1);
    bool consumed = allocated && !audio_midi_active(s);
    if (s) { audio_midi_close(s); audio_stream_close(s); }
    selftest_figures(r, "error=%d allocated=%u accepted=%u consumed=%u midi_ms=%llu output_rate=%u",
                     e, allocated, m.accepted, consumed, (unsigned long long)(now() - t0), audio_output_rate());
    if (e == -EOPNOTSUPP) skip(r, "output_rate");
    else if (!e && allocated && consumed) pass(r);
    else fail(r, e == -ENOMEM ? "allocation" : "synth");
}

/* ---- network --------------------------------------------------------- */
static struct ciuki_net_state net_view;
static bool net_addressed(void)
{
    net_state_snapshot(&net_view);
    return net_view.address_configured || net_view.state != CIUKI_NET_RUNNING || net_view.link != CIUKI_NET_LINK_UP;
}
static void net_figures(struct selftest_result *r)
{
    char mac[24];
    ksnprintf(mac, sizeof(mac), "%02x:%02x:%02x:%02x:%02x:%02x", net_view.mac[0], net_view.mac[1],
              net_view.mac[2], net_view.mac[3], net_view.mac[4], net_view.mac[5]);
    char driver[20]; unsigned k = 0;
    for (; k < sizeof(driver) - 1 && k < sizeof(net_view.driver) && net_view.driver[k]; k++) driver[k] = net_view.driver[k];
    driver[k] = 0;
    char why[28]; k = 0;
    for (; k < sizeof(why) - 1 && k < sizeof(net_view.reason) && net_view.reason[k]; k++) why[k] = net_view.reason[k];
    why[k] = 0;
    selftest_token(r->figures, sizeof(r->figures), "driver", driver);
    selftest_token(r->figures, sizeof(r->figures), "mac", mac);
    selftest_token(r->figures, sizeof(r->figures), "state_reason", why);
    selftest_figures(r, "present=%u state=%u link=%u rx=%llu tx=%llu", net_view.present, net_view.state,
                     net_view.link, (unsigned long long)net_view.rx_frames, (unsigned long long)net_view.tx_frames);
}
CHECK(check_nic)
{
    UNUSED;
    if (!net_state_snapshot) { skip(r, "not_built"); return; }
    net_state_snapshot(&net_view);
    net_figures(r);
    if (!net_view.present) skip(r, "no_adapter");
    else if (net_view.state == CIUKI_NET_QUARANTINED) fail(r, "quarantined");
    else if (net_view.state != CIUKI_NET_RUNNING) skip(r, "disabled");
    else pass(r);
}
/* fx-gap61 NW-1: the PCI identity of every network controller (class 02h),
 * bound or not: vendor, device, subsystem vendor and device, revision and
 * the binding driver. An NDIS miniport profile (ND13,
 * docs/design/ndis-miniport-host-contract.md) is keyed on these IDs, which
 * the contract requires measured on the machine itself. A recording check:
 * the driver's health is network.nic's verdict. */
static const struct netif *nic_for(const struct pci_func *f)
{
    unsigned n = net_count && net_get ? net_count() : 0;
    for (unsigned i = 0; i < n; i++) {
        const struct netif *d = net_get(i);
        if (d && d->driver && d->pci.bus == f->bus && d->pci.dev == f->dev && d->pci.fn == f->fn) return d;
    }
    return 0;
}
CHECK(check_nic_ids)
{
    UNUSED;
    unsigned adapters = 0, bound = 0, running = 0, quarantined = 0;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *f = pci_get(i);
        if (!f || f->class_code != 0x02) continue;
        const struct netif *d = nic_for(f);
        char tokens[SELFTEST_FIGURES] = "";
        selftest_token(tokens, sizeof(tokens), "driver", d ? d->driver->name : "none");
        selftest_detail(c->id, "index=%u location=%02x:%02x.%u pci=%04x:%04x subsystem=%04x:%04x revision=%02x class=%02x%02x%02x running=%u quarantined=%u %s",
                        adapters, f->bus, f->dev, f->fn, f->vendor, f->device, f->sub_vendor, f->sub_device, f->revision,
                        f->class_code, f->subclass, f->prog_if, d ? d->running : 0u, d ? d->quarantined : 0u, tokens);
        if (!adapters)
            selftest_figures(r, "first=%04x:%04x first_subsystem=%04x:%04x first_revision=%02x",
                             f->vendor, f->device, f->sub_vendor, f->sub_device, f->revision);
        adapters++; bound += !!d; running += d && d->running; quarantined += d && d->quarantined;
    }
    selftest_figures(r, "adapters=%u bound=%u unbound=%u running=%u quarantined=%u",
                     adapters, bound, adapters - bound, running, quarantined);
    if (!adapters) skip(r, "no_adapter");
    else pass(r);
}
CHECK(check_dhcp)
{
    UNUSED;
    if (!net_state_snapshot) { skip(r, "not_built"); return; }
    struct ciuki_net_config cfg = {0};
    if (net_settings_get) net_settings_get(0, &cfg);
    uint64_t t0 = now();
    net_state_snapshot(&net_view);
    if (net_view.present && net_view.state == CIUKI_NET_RUNNING && net_view.link == CIUKI_NET_LINK_UP && cfg.dhcp)
        (void)wait_for(net_addressed, until, 300);
    net_state_snapshot(&net_view);
    int dhcp_error = net_stack_dhcp_error ? net_stack_dhcp_error(0) : 0;
    selftest_figures(r, "link=%u dhcp=%u wait_ms=%llu address=%u.%u.%u.%u dhcp_error=%d",
                     net_view.link, cfg.dhcp, (unsigned long long)(now() - t0), net_view.ipv4[0], net_view.ipv4[1],
                     net_view.ipv4[2], net_view.ipv4[3], dhcp_error);
    if (!net_view.present || net_view.state != CIUKI_NET_RUNNING) skip(r, "no_adapter");
    else if (net_view.link != CIUKI_NET_LINK_UP) skip(r, "link_down");
    else if (!cfg.dhcp) skip(r, "static_address");
    else if (net_view.address_configured) pass(r);
    else fail(r, "no_lease");
}

/* ---- USB and ATA ----------------------------------------------------- */
static bool usb_scanned(void)
{
    for (unsigned i = 0; i < usb_count(); i++) {
        const struct usb_host *h = usb_get(i);
        if (h && h->ready && !h->quarantined && !h->scanned) return false;
    }
    return true;
}
static const char *usb_kind(const struct usb_host *h)
{ return h->pci.prog_if == 0x00 ? "uhci" : h->pci.prog_if == 0x10 ? "ohci" : h->pci.prog_if == 0x20 ? "ehci" : "other"; }
CHECK(check_usb_controllers)
{
    UNUSED;
    if (!usb_count || !usb_get) { skip(r, "not_built"); return; }
    (void)wait_for(usb_scanned, until, 300);
    unsigned n = usb_count(), ready = 0, quarantined = 0, kinds[4] = {0};
    for (unsigned i = 0; i < n; i++) {
        const struct usb_host *h = usb_get(i);
        if (!h) continue;
        ready += h->ready; quarantined += h->quarantined;
        const char *k = usb_kind(h);
        kinds[k[0] == 'u' ? 0 : k[0] == 'o' ? 1 : k[0] == 'e' ? 2 : 3]++;
        selftest_detail(c->id, "index=%u kind=%s pci=%04x:%04x ready=%u quarantined=%u ports=%u devices=%u scanned=%u irq=%u",
                        i, k, h->pci.vendor, h->pci.device, h->ready, h->quarantined, h->ports, h->device_count,
                        h->scanned, h->irq_attached);
    }
    selftest_figures(r, "controllers=%u uhci=%u ohci=%u ehci=%u other=%u ready=%u quarantined=%u",
                     n, kinds[0], kinds[1], kinds[2], kinds[3], ready, quarantined);
    if (!n) skip(r, "no_controller");
    else if (quarantined) fail(r, "quarantined");
    else pass(r);
}
CHECK(check_usb_devices)
{
    UNUSED;
    if (!usb_count || !usb_get) { skip(r, "not_built"); return; }
    unsigned present = 0, quarantined = 0, configured = 0;
    for (unsigned i = 0; i < usb_count(); i++) {
        const struct usb_host *h = usb_get(i);
        if (!h) continue;
        for (unsigned j = 0; j < h->device_count; j++) {
            const struct usb_device *d = &h->devices[j];
            if (!d->present) continue;
            present++; quarantined += d->quarantined; configured += d->configured;
            selftest_detail(c->id, "host=%u address=%u id=%04x:%04x class=%u speed=%s configured=%u quarantined=%u",
                            i, d->address, d->vendor, d->product, d->class_code,
                            d->high_speed ? "high" : d->low_speed ? "low" : "full", d->configured, d->quarantined);
        }
    }
    selftest_figures(r, "devices=%u configured=%u quarantined=%u", present, configured, quarantined);
    if (!present) skip(r, "no_device");
    else if (quarantined) fail(r, "quarantined");
    else pass(r);
}
CHECK(check_ata)
{
    UNUSED;
    if (!ata_inventory_get) { skip(r, "not_built"); return; }
    unsigned disks = 0, atapi = 0, dma = 0, bad = 0;
    for (unsigned ch = 0; ch < ATA_CHANNELS; ch++)
        for (unsigned unit = 0; unit < ATA_DEVICES; unit++) {
            const struct ata_device *d = ata_inventory_get(ch, unit);
            if (!d) continue;
            disks += !d->atapi; atapi += d->atapi; dma += d->dma_enabled;
            bad += d->dma_quarantined || d->block.quarantined;
            char model[sizeof(d->model)]; unsigned k = 0;
            for (; k < sizeof(model) - 1 && d->model[k]; k++) model[k] = d->model[k];
            model[k] = 0;
            char tokens[SELFTEST_FIGURES] = "";
            selftest_token(tokens, sizeof(tokens), "model", model);
            /* fx-piixmwdma: udma= stays the Ultra DMA mode; a PIIX/ICH unit
             * in multiword DMA reports it as mwdma= (-1 otherwise). */
            int udma = d->dma_enabled && !d->mwdma ? (int)d->udma_mode : -1;
            int mwdma = d->dma_enabled && d->mwdma ? (int)d->udma_mode : -1;
            /* fx-piixmwdma round 2: nodma_quirk=1 names a Linux ATA_QUIRK_NODMA
             * unit, which runs PIO on every controller. */
            selftest_detail(c->id, "channel=%u unit=%u atapi=%u lba48=%u dma=%u udma=%d mwdma=%d nodma_quirk=%u firmware_udma=%d dma_quarantined=%u quarantined=%u multiple=%u commands=%llu dma_errors=%llu dma_retries=%u early_irqs=%u %s",
                            ch, unit, d->atapi, d->lba48, d->dma_enabled, udma, mwdma, !!(d->quirks & ATA_QUIRK_NODMA),
                            d->firmware_udma, d->dma_quarantined, d->block.quarantined, d->multiple_sectors,
                            (unsigned long long)d->commands, (unsigned long long)d->dma_errors, d->dma_retries,
                            d->early_irqs, tokens);
            if (!d->atapi && disks == 1)
                selftest_figures(r, "disk0_dma=%u disk0_udma=%d disk0_mwdma=%d disk0_errors=%llu", d->dma_enabled,
                                 udma, mwdma, (unsigned long long)d->dma_errors);
        }
    selftest_figures(r, "disks=%u atapi=%u dma_devices=%u faulted=%u", disks, atapi, dma, bad);
    if (!disks && !atapi) skip(r, "no_ata_device");
    else if (bad) fail(r, "quarantined");
    else pass(r);
}

/* ---- security (sec-user-06) --------------------------------------------- */
/* S2-6: the desktop's synchronous Registry Checker backup through the SYSTEM
 * registry broker (an administrator's BACKUP, the work of the daily backup)
 * against the 5 s deadline of the desktop's request (sdk/libreg/transport.c).
 * The one file outside SELFTEST.LOG this boot writes: a backup in
 * C:\SYSTEM\SYSBCKUP, rotated like every daily backup (docs/design/self-test.md). */
#define BACKUP_DEADLINE_MS 5000u
static char backup_tokens[SELFTEST_FIGURES];
static bool backup_answered(void)
{ return selftest_figure && selftest_figure("registry_backup", backup_tokens, sizeof(backup_tokens)); }
static long token_value(const char *tokens, const char *key, long missing)
{
    size_t n = strlen(key);
    for (const char *p = tokens; p && *p;) {
        if (!strncmp(p, key, n) && p[n] == '=') {
            const char *v = p + n + 1; long sign = 1, value = 0; int digits = 0;
            if (*v == '-') { sign = -1; v++; }
            for (; *v >= '0' && *v <= '9'; v++, digits++) value = value * 10 + (*v - '0');
            return digits ? sign * value : missing;
        }
        while (*p && *p != ' ') p++;
        if (*p) p++;
    }
    return missing;
}
CHECK(check_registry_backup)
{
    UNUSED;
    if (!desktop_up()) { skip(r, "no_desktop"); return; }
    if (!selftest_request_registry_backup || !selftest_figure) { skip(r, "not_built"); return; }
    backup_tokens[0] = 0;
    selftest_request_registry_backup();
    uint64_t t0 = now();
    bool answered = wait_for(backup_answered, until, 200);
    long ms = token_value(backup_tokens, "backup_ms", -1), result = token_value(backup_tokens, "result", 0);
    selftest_figures(r, "answered=%u wait_ms=%llu backup_ms=%ld result=%ld bytes=%ld deadline_ms=%u",
                     answered, (unsigned long long)(now() - t0), ms, result,
                     token_value(backup_tokens, "bytes", -1), BACKUP_DEADLINE_MS);
    if (!answered) skip(r, "no_answer");
    else if (result == -EPERM || result == -EACCES) skip(r, "not_administrator");
    else if (result == -ETIMEDOUT || (ms >= 0 && ms >= (long)BACKUP_DEADLINE_MS)) fail(r, "over_deadline");
    else if (result) fail(r, "backup_failed");
    else pass(r);
}
/* Contract 4.3: the trusted gate's latency on this machine. The check enters
 * the kernel's own secure attention (what a physical Ctrl+Alt+Del does);
 * LOGON shows its security menu and, during a T boot only, returns from it
 * by itself (apps/logon/coordinator.c). Figures: conceal -> neutral black
 * frame -> first trusted frame, and activation -> first session frame
 * (grants_console_timing). Stand by and resume lock through the same gate
 * (reason resume); a real suspend is not part of an unattended run. */
static struct grants_console_timing gate_before;
static bool gate_round_trip(void)
{
    struct grants_console_timing t; grants_console_timing(&t);
    return t.concealments > gate_before.concealments && t.restorations > gate_before.restorations;
}
CHECK(check_lock_latency)
{
    UNUSED;
    if (!desktop_up()) { skip(r, "no_desktop"); return; }
    if (!security_roles_active || !input_selftest_attention || !grants_console_timing || !security_roles_active()) {
        skip(r, "no_trusted_logon"); return;
    }
    grants_console_timing(&gate_before);
    uint64_t t0 = now();
    /* The input driver enters the transition of a physical Ctrl+Alt+Del: the
     * trusted input domain with its ATTENTION event (LOGON_UI tells LOGON),
     * then the kernel's attention entry. */
    int e = input_selftest_attention();
    if (e) { selftest_figures(r, "path=attention error=%d", e); skip(r, "no_trusted_logon"); return; }
    bool done = wait_for(gate_round_trip, until, 200);
    struct grants_console_timing t; grants_console_timing(&t);
    bool concealed = t.concealments > gate_before.concealments;
    selftest_figures(r, "path=attention concealed=%u restored=%u wait_ms=%llu neutral_ms=%u trusted_ms=%u restore_ms=%u "
                        "max_neutral_ms=%u max_trusted_ms=%u max_restore_ms=%u standby=not_run",
                     concealed, t.restorations > gate_before.restorations, (unsigned long long)(now() - t0),
                     concealed ? t.last_neutral_ms : 0, concealed ? t.last_trusted_ms : 0, done ? t.last_restore_ms : 0,
                     t.max_neutral_ms, t.max_trusted_ms, t.max_restore_ms);
    if (done) pass(r);
    else fail(r, concealed ? "not_restored" : "not_concealed");
}

/* Phase 1: before the desktop (display mode sets need the display without a
 * grant). Phase 2: with the desktop; ordered so that the 3D qualification
 * finishes before any mode change, and the APM fault record (biosvm keeps
 * only the last failure) is read before the firmware video calls. */
/* ---- sec-k08: the account verifier KDF on this CPU, for the lead's runtime
 * gate (user-security-kernel.md, account verifiers: target <= 1000 ms per
 * verification on the Pentium III baseline, measured, never tuned here; the
 * PBKDF2 work factor is the ACCOUNT service's). Up to five derivations of a fixed
 * non-secret input while the desktop runs, 10 ms apart. U6-6 bounds this
 * check to 8 s; K8-4 reports a slow median as WARN, never a CPU failure. ---- */
CHECK(check_kdf)
{
    UNUSED;
    static const char key[] = "selftest-not-a-password";
    static const uint8_t salt[16] = {'C','i','u','k','i','O','S','-','s','e','l','f','t','e','s','t'};
    uint32_t ms[5]; uint8_t out[32]; unsigned runs = 0;
    for (; runs < 5; runs++) {
        if (runs) {
            if (now() + 10 + 2u * ms[runs - 1] > until) break;   /* the next one would overrun the bound */
            task_sleep_ms(10);
        }
        uint64_t t0 = now();
        if (pbkdf2_hmac_sha256(key, sizeof(key) - 1, salt, sizeof(salt), CIUKI_ACCOUNT_KDF_ITERATIONS, out)) { fail(r, "kdf_error"); return; }
        ms[runs] = (uint32_t)(now() - t0);
    }
    for (unsigned i = 1; i < runs; i++)
        for (unsigned j = i; j && ms[j - 1] > ms[j]; j--) { uint32_t t = ms[j]; ms[j] = ms[j - 1]; ms[j - 1] = t; }
    selftest_figures(r, "iterations=%u runs=%u min_ms=%u median_ms=%u max_ms=%u target_ms=1000 out=%02x%02x%02x%02x",
                     CIUKI_ACCOUNT_KDF_ITERATIONS, runs, ms[0], ms[runs / 2], ms[runs - 1], out[0], out[1], out[2], out[3]);
    if (ms[runs / 2] > 1000) selftest_token(r->figures, sizeof(r->figures), "warning", "WARN");
    pass(r);
}
/* ---- end sec-k08 ---- */
/* ---- fx-selftest2: the basics a working OS must keep ---------------------
 * Thresholds and sources: docs/validation/fx-selftest2.md. The trial they
 * come from is T23 image 74f361b1 (bfb587cd): acceleration abandoned after a
 * refused stop, a frozen hardware cursor, every later mode set failing at
 * framebuffer-begin, 160-340 ms small reads walking the whole FAT chain and
 * an idle CPU at 77.7 % with 12.5 % device work and 7,300 switches a second. */
/* The kernel library has strncmp only; labels here are short. */
static bool text_is(const char *a, const char *b) { return !strncmp(a, b, 32); }
static bool token_text(const char *tokens, const char *key, char *out, size_t size)
{
    size_t n = strlen(key);
    for (const char *p = tokens; p && *p;) {
        if (!strncmp(p, key, n) && p[n] == '=') {
            const char *v = p + n + 1; size_t k = 0;
            while (v[k] && v[k] != ' ' && k + 1 < size) { out[k] = v[k]; k++; }
            out[k] = 0;
            return true;
        }
        while (*p && *p != ' ') p++;
        if (*p) p++;
    }
    if (size) out[0] = 0;
    return false;
}
static bool native_engine(void)
{
    struct ciuki_display_engine_info info = { .version = 1, .size = sizeof(info) };
    display_driver_info(&info);
    return display_driver_bound() && info.kind != CIUKI_ENGINE_NONE &&
           !(info.kind == CIUKI_ENGINE_SOFTWARE && !memcmp(info.reason, "no_driver", 10));
}
/* A desktop answer to one request (selftest_request_figure), within until. */
static char figure_tokens[SELFTEST_FIGURES];
static const char *figure_name;
static bool figure_answered(void) { return selftest_figure(figure_name, figure_tokens, sizeof(figure_tokens)); }
static bool desktop_answer(const char *request, const char *figure, uint64_t until, uint32_t reserve)
{
    figure_tokens[0] = 0;
    if (!selftest_request_figure || !selftest_figure || !desktop_up()) return false;
    figure_name = figure;
    selftest_request_figure(request, figure);
    return wait_for(figure_answered, until, reserve);
}

/* The Win32 display lease's display transaction (display_present_selftest)
 * for the mode the directive names, 1024x768x32, unless that is the desktop's
 * own layout: a lease of the desktop layout sets no mode (T23 74f361b1: the
 * desktop is 118h). Then the two leases Quake III Demo was refused in that
 * trial: 640x480x32 (112h) and 640x480x16 (111h). */
static uint16_t lease_mode(const struct fb_device *fb)
{
    static const uint16_t wanted[][3] = { {1024, 768, 32}, {640, 480, 32}, {640, 480, 16} };
    for (unsigned i = 0; i < ARRAY_SIZE(wanted); i++) {
        if (wanted[i][0] == fb->width && wanted[i][1] == fb->height && wanted[i][2] == fb->bpp) continue;
        uint16_t id = listed_mode(wanted[i][0], wanted[i][1], wanted[i][2]);
        if (id) return id;
    }
    return 0;
}
static const struct ciuki_boot_display_mode *listed_entry(uint16_t id)
{
    for (unsigned i = 0; i < g_boot.display.mode_count && i < CBI_DISPLAY_MAX; i++)
        if (g_boot.display.modes[i].id == id) return &g_boot.display.modes[i];
    return 0;
}
CHECK(check_lease)
{
    UNUSED;
    const struct fb_device original = *fbdev_get();
    if (!display_present_selftest) { skip(r, "not_built"); return; }
    if (!original.present) { skip(r, "no_framebuffer"); return; }
    if (!desktop_up()) { skip(r, "no_desktop"); return; }
    if (!session_display()) { skip(r, "no_session"); return; }
    uint16_t id = lease_mode(&original);
    selftest_figures(r, "mode=0x%x desktop_mode=0x%x", id, original.mode_id);
    if (!id) { skip(r, "not_listed"); return; }
    const struct ciuki_boot_display_mode *m = listed_entry(id);
    (void)wait_for(repainted, until, 8000);
    struct display_lease_selftest l;
    int e = display_present_selftest(id, 500, &l);
    uint64_t t0 = now();
    bool painted = wait_for(repainted, until, 300);
    bool restored = same_layout(fbdev_get(), &original);
    bool geometry = !l.set && m && l.width == m->width && l.height == m->height && l.bpp == m->bpp;
    selftest_figures(r, "result=%d suspend=%d set=%d set_ms=%u lease=%ux%ux%u prepare=%d restore=%d restore_ms=%u resume=%d restored=%u repaint_ms=%llu repainted=%u",
                     e, l.suspend, l.set, l.set_ms, l.width, l.height, l.bpp, l.prepare, l.restore, l.restore_ms,
                     l.resume, restored, (unsigned long long)(now() - t0), painted);
    struct display_selftest_info d = {0};
    if (display_selftest_info) display_selftest_info(&d);
    if (d.mode_failures != display_start.mode_failures) {
        selftest_figures(r, "failed_mode=0x%x failed_error=%d", d.failed_mode, d.failed_error);
        selftest_token(r->figures, sizeof(r->figures), "failed_stage", d.failed_stage ? d.failed_stage : "-");
    }
    if (!e && geometry && restored && painted) pass(r);
    else fail(r, l.suspend ? "suspend" : e && !l.set && !l.width ? "refused" : l.set ? "mode_set" : !geometry ? "geometry" : l.restore ? "restore" :
                 l.resume ? "resume" : e ? "lease" : !restored ? "not_restored" : "no_repaint");
}

/* Acceleration after the forced 3D qualification, the full-screen DOS and
 * VBE transactions and the lease above: the engine is active again in the
 * kernel and in the desktop (its capabilities, VRAM cache rows and hardware
 * pointer), and no accelerator stop or mode set failed during the run. Any
 * abandon or quarantine is a FAIL with what the driver recorded. */
static struct fbdev_selftest accel_view;
static bool accel_settled(void)
{
    (void)fbdev_selftest(&accel_view, false);
    return !accel_view.initializing && !accel_view.queued && (accel_view.accelerated || accel_view.blocked);
}
#define DESKTOP_ANSWER_MS 8000u
CHECK(check_accel_after)
{
    UNUSED;
    if (!fbdev_selftest) { skip(r, "not_built"); return; }
    const char *disabled = 0;
    if (display_accel_disabled(&disabled)) { skip(r, "disabled"); return; }
    if (!native_engine()) { skip(r, "no_driver"); return; }
    if (!desktop_up()) { skip(r, "no_desktop"); return; }
    uint64_t t0 = now();
    (void)wait_for(accel_settled, until, DESKTOP_ANSWER_MS + 500);
    uint64_t settle_ms = now() - t0;
    bool answered = desktop_answer("accel-state", "desktop_accel", until, 300);
    struct fbdev_selftest v; (void)fbdev_selftest(&v, false);
    struct ciuki_display_engine_info info = { .version = 1, .size = sizeof(info) };
    display_driver_info(&info);
    struct display_selftest_info d = {0};
    if (display_selftest_info) display_selftest_info(&d);
    const struct fbdev_selftest *b = &accel_start;
    /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 4): only final
     * stop failures count. A transient refusal (EBUSY/EAGAIN/EINTR: the
     * display worker still closing a game's DRM client) that a later attempt
     * of the change settled was retried, not failed; one this run made and
     * nothing settled yet (the newest refusals) is still a failure. */
    uint32_t abandoned = v.stop_abandoned - b->stop_abandoned;
    uint32_t stop_refusals = v.stop_refused - b->stop_refused, unsettled = v.stop_refused - v.stop_retried;
    if (unsettled > stop_refusals) unsettled = stop_refusals;
    uint32_t stops = (v.stop_unsafe - b->stop_unsafe) + abandoned + unsettled;
    uint32_t retried = stop_refusals - unsettled;
    uint32_t latches = v.quarantine_latches - b->quarantine_latches, blocks = v.blocks - b->blocks;
    uint32_t modes = d.mode_failures - display_start.mode_failures;
    uint32_t recovered = v.recover_scheduled - b->recover_scheduled, refused = v.recover_refused - b->recover_refused;
    char caps[8], rows[12], pointer[12];
    long desktop_caps = token_value(figure_tokens, "caps", -1), vram_rows = token_value(figure_tokens, "vram_rows", -1);
    if (!token_text(figure_tokens, "pointer", pointer, sizeof(pointer))) ksnprintf(pointer, sizeof(pointer), "-");
    ksnprintf(caps, sizeof(caps), "%ld", desktop_caps); ksnprintf(rows, sizeof(rows), "%ld", vram_rows);
    selftest_figures(r, "settle_ms=%llu caps=%u offscreen_rows=%u desktop=%u desktop_caps=%s vram_rows=%s",
                     (unsigned long long)settle_ms, v.capabilities, v.offscreen_rows, answered, caps, rows);
    selftest_token(r->figures, sizeof(r->figures), "pointer", pointer);
    selftest_figures(r, "stop_failed=%u abandoned=%u quarantines=%u blocks=%u mode_failed=%u recovered=%u recover_refused=%u stop_resets=%u quarantined=%u",
                     stops, abandoned, latches, blocks, modes, recovered, refused, v.stop_resets - b->stop_resets,
                     info.quarantined);
    char why[64]; unsigned k = 0;
    for (; k < sizeof(why) - 1 && k < sizeof(info.reason) && info.reason[k]; k++) why[k] = info.reason[k];
    why[k] = 0;
    selftest_token(r->figures, sizeof(r->figures), "state", why);
    if (stops) selftest_figures(r, "stop_error=%d", v.last_stop_error);
    if (retried) selftest_figures(r, "stop_retried=%u", retried);
    report3d_read();
    bool r3d_failed = report3d.finished && !report3d.qualified;
    if (r3d_failed) {
        /* fx-accellost: state_unreadable names the MMIO register and its value. */
        char value[64];
        ksnprintf(value, sizeof(value), "%s:%08x:%08x", report3d.reason[0] ? report3d.reason : "-", report3d.expected,
                  report3d.actual);
        selftest_token(r->figures, sizeof(r->figures), "r3d", value);
    }
    /* What the drivers recorded, beside the result line (Details). */
    if (stops) selftest_detail(c->id, "stop_error=%d stop_reset_error=%d", v.last_stop_error, v.stop_reset_error);
    if (modes) {
        char tokens[SELFTEST_FIGURES] = "";
        selftest_token(tokens, sizeof(tokens), "failed_stage", d.failed_stage ? d.failed_stage : "-");
        selftest_detail(c->id, "failed_mode=0x%x failed_error=%d %s", d.failed_mode, d.failed_error, tokens);
    }
    if (recovered || refused) {
        char tokens[SELFTEST_FIGURES] = "";
        selftest_token(tokens, sizeof(tokens), "recover_trigger", v.last_recover_trigger[0] ? v.last_recover_trigger : "-");
        selftest_token(tokens, sizeof(tokens), "recover_why", v.last_recover_why[0] ? v.last_recover_why : "-");
        selftest_detail(c->id, "recover_error=%d recoveries=%u %s", v.last_recover_error, v.recoveries, tokens);
    }
    if (r3d_failed) {
        char tokens[SELFTEST_FIGURES] = "";
        selftest_token(tokens, sizeof(tokens), "r3d_result", report3d.result[0] ? report3d.result : "-");
        selftest_token(tokens, sizeof(tokens), "r3d_reason", report3d.reason[0] ? report3d.reason : "-");
        selftest_detail(c->id, "r3d_phase=%u r3d_expected=%08x r3d_actual=%08x %s", report3d.failed_phase,
                        report3d.expected, report3d.actual, tokens);
    }
    bool hw_pointer = (v.capabilities & 2u) != 0;
    if (abandoned) fail(r, "abandoned");
    else if (info.quarantined || (v.blocked && !v.accelerated)) fail(r, "quarantined");
    else if (stops) fail(r, "stop_failed");
    else if (modes) fail(r, "mode_set_failed");
    else if (latches || blocks || recovered) fail(r, "quarantined_during_run");
    else if (!(v.capabilities & 1u)) fail(r, "not_accelerated");
    else if (!answered) fail(r, "no_desktop_answer");
    else if (desktop_caps < 0 || !(desktop_caps & 1)) fail(r, "desktop_unaccelerated");
    else if (v.offscreen_rows && vram_rows <= 0) fail(r, "no_vram_cache");
    else if (hw_pointer && !text_is(pointer, "hw")) fail(r, "software_pointer");
    else pass(r);
}

/* With a software pointer the adapter's hardware cursor must be off (T23
 * 74f361b1: a frozen hardware copy beside the moving software pointer); a
 * hardware pointer the desktop shows must be on. The enable is read back by
 * the bound driver through its own accessor (display_driver.evidence). */
CHECK(check_pointer)
{
    UNUSED;
    if (!fbdev_selftest) { skip(r, "not_built"); return; }
    if (!native_engine()) { skip(r, "no_driver"); return; }
    if (!desktop_up()) { skip(r, "no_desktop"); return; }
    if (display_fullscreen_active()) { skip(r, "fullscreen"); return; }
    bool answered = desktop_answer("accel-state", "desktop_accel", until, 500);
    struct fbdev_selftest v; (void)fbdev_selftest(&v, true);
    char pointer[12];
    if (!token_text(figure_tokens, "pointer", pointer, sizeof(pointer)))
        ksnprintf(pointer, sizeof(pointer), "%s", v.capabilities & 2u ? "-" : "sw");
    long shown = token_value(figure_tokens, "shown", -1);
    selftest_figures(r, "desktop=%u caps=%u cursor=%d shown=%ld evidence=%u", answered, v.capabilities, v.cursor,
                     shown, v.driver_evidence);
    selftest_token(r->figures, sizeof(r->figures), "pointer", pointer);
    bool software = text_is(pointer, "sw") || text_is(pointer, "hiding");
    if (!v.driver_evidence) skip(r, "no_readback");
    else if (v.cursor < 0) skip(r, "cursor_unreadable");
    else if (text_is(pointer, "-")) skip(r, "no_desktop_answer");
    else if (software && v.cursor == 1) fail(r, "hw_cursor_visible");
    else if (text_is(pointer, "hw") && shown == 1 && v.cursor == 0) fail(r, "hw_cursor_hidden");
    else pass(r);
}

/* The desktop's scripted repaint (apps/desktop/selftest_frames.c): full-screen
 * damage frames, then a window moved across the screen one frame a step,
 * priced by the desktop's own composite/present counters (per frame).
 * A move: the engine copies the window and only the exposed strip is
 * composed and uploaded (trial, accelerated: 3.9 + 4.7 ms per frame); in
 * software both outer boxes are uploaded again (fx-26 T23 model: 34-71 ms).
 * A full frame is composed by the CPU on both paths (8.2 px/us measured in
 * the trial's accelerated window), so its bound only catches a full-frame
 * path at twice the software cost (about 200 ms at 1024x768). */
#define FRAME_MOVE_LIMIT_US 16667u     /* one 60 Hz frame: DESK_FRAME_NS */
#define FRAME_FULL_NS_PER_PIXEL 500u   /* 393 ms at 1024x768 */
/* Frame and idle figures are hardware thresholds; an emulator's timing
 * (QEMU TCG in the acceptance suite) measures the host, not the machine. */
static bool emulated(void) { return (g_boot.flags & CBI_F_SMBIOS_QEMU) != 0; }
CHECK(check_frames)
{
    UNUSED;
    if (emulated()) { skip(r, "emulator"); return; }
    if (!desktop_up()) { skip(r, "no_desktop"); return; }
    if (!session_display()) { skip(r, "no_session"); return; }
    if (!selftest_request_figure || !selftest_figure) { skip(r, "not_built"); return; }
    const struct fb_device *fb = fbdev_get();
    if (!fb->present) { skip(r, "no_framebuffer"); return; }
    uint64_t t0 = now();
    bool answered = desktop_answer("frame-test", "desktop_frames", until, 300);
    long full = token_value(figure_tokens, "full", 0), move = token_value(figure_tokens, "move", 0);
    long full_us = token_value(figure_tokens, "full_composite_us", 0) + token_value(figure_tokens, "full_present_us", 0);
    long move_us = token_value(figure_tokens, "move_composite_us", 0) + token_value(figure_tokens, "move_present_us", 0);
    long complete = token_value(figure_tokens, "complete", 0);
    uint64_t full_limit = (uint64_t)fb->width * fb->height * FRAME_FULL_NS_PER_PIXEL / 1000u;
    selftest_figures(r, "answered=%u wait_ms=%llu full_us=%ld move_us=%ld full_limit_us=%llu move_limit_us=%u",
                     answered, (unsigned long long)(now() - t0), full_us, move_us, (unsigned long long)full_limit,
                     FRAME_MOVE_LIMIT_US);
    selftest_detail(c->id, "%s", figure_tokens);
    if (!answered) fail(r, "no_answer");
    else if (!complete) fail(r, "incomplete");
    else if (full <= 0) fail(r, "no_full_frame");
    else if ((uint64_t)full_us > full_limit) fail(r, "full_frame_time");
    else if (move > 0 && move_us > (long)FRAME_MOVE_LIMIT_US) fail(r, "move_frame_time");
    else pass(r);
}

/* 48 open, seek, small read and close cycles near the end of the largest
 * file on C: (FluidR3_GM.sf2, 148 MB, in the canonical image), through the
 * native description path (px_open_locked + file_io_locked: native read,
 * Win32 ReadFile and the section endpoint) and, in a run that started a DOS
 * VM, the legacy table path the DOS VM's INT 21h 3Fh and the unified IFS
 * use (vfs_open/vfs_seek/vfs_read). Chain steps are the read's own FAT link
 * decodes (fs_read_evidence, fx-chaincache). The first cycle may learn the
 * chain; every reopen after it stays within one fx-chainwalk checkpoint
 * stride (round 2: 32 steps; round 1 leaves a contiguous file at 0). */
#define READ_CYCLES 48u
#define READ_BYTES 28u               /* the trial's Warcraft II read */
#define CHAIN_REOPEN_MAX 32u
#define READ_SLOW_MS 100u            /* the trial's broken reads took 160-340 ms */
#define READ_MIN_FILE (1u << 20)
#define WALK_ENTRIES 6000u
#define WALK_DEPTH 4u
#define WALK_MS 5000u
struct read_path { uint32_t cycles, cold_steps, reopen_max, over, slow; uint64_t total_ms, max_ms; int error; };
static struct vfs_table *read_table;
static struct { struct vfs_find find; size_t length; bool started; } walk[WALK_DEPTH + 1];
static char walk_path[CIUKI_PATH_MAX], walk_pattern[CIUKI_PATH_MAX], largest_path[CIUKI_PATH_MAX];
static struct fat_entry walk_entry;
static uint8_t read_buffer[READ_BYTES];
/* Depth-first over C:, bounded by entries, depth and time: the largest file. */
static uint32_t largest_file(struct vfs_table *t, uint64_t deadline, unsigned *entries, bool *truncated)
{
    uint32_t largest = 0; unsigned depth = 0;
    largest_path[0] = 0; *entries = 0; *truncated = false;
    ksnprintf(walk_path, sizeof(walk_path), "C:");
    walk[0].length = 2; walk[0].started = false;
    for (;;) {
        if (now() >= deadline || *entries >= WALK_ENTRIES) { *truncated = true; break; }
        int e;
        if (!walk[depth].started) {
            walk[depth].started = true;
            memcpy(walk_pattern, walk_path, walk[depth].length);
            memcpy(walk_pattern + walk[depth].length, "\\*.*", 5);
            e = vfs_find_first(t, walk_pattern, 0x37, &walk[depth].find, &walk_entry);
        } else e = vfs_find_next(t, &walk[depth].find, &walk_entry);
        if (e) { if (!depth) break; depth--; continue; }
        ++*entries;
        const char *name = walk_entry.name;
        if (!name[0] || text_is(name, ".") || text_is(name, "..") || (walk_entry.attr & 0x08)) continue;
        size_t at = walk[depth].length, n = strlen(name);
        if (at + 6 + n >= sizeof(walk_path)) continue;   /* room for "\\*.*" below it */
        if (walk_entry.attr & 0x10) {
            if (depth >= WALK_DEPTH) continue;
            walk_path[at] = '\\'; memcpy(walk_path + at + 1, name, n + 1);
            depth++; walk[depth].length = at + 1 + n; walk[depth].started = false;
        } else if (walk_entry.size > largest) {
            largest = walk_entry.size;
            memcpy(largest_path, walk_path, at); largest_path[at] = '\\';
            memcpy(largest_path + at + 1, name, n + 1);
        }
    }
    return largest;
}
static uint64_t read_now_us(void *arg) { (void)arg; return now() * 1000u; }
static void read_pause(void *arg) { (void)arg; task_sleep_ms(1); }
/* One cycle; *steps receives the read's own chain steps (open excluded). */
static int read_native(struct vfs *v, const char *path, uint64_t offset, uint32_t *steps)
{
    struct file_description *d = file_description_new(O_RDONLY);
    if (!d) return -ENOMEM;
    vfs_lock(v, 0);
    struct px_namespace *space = files_namespace_locked(v);
    int e = space ? px_open_locked(space, space->root, path, O_RDONLY, d) : -ENODEV;
    if (!e && d->node->kind != PX_FILE) e = -EISDIR;
    if (!e && d->node->volume) e = px_error(vfs_identity_get(v, d->node->volume, &d->node->entry, &d->identity));
    vfs_unlock(v);
    if (!e) {
        struct fs_read_evidence evidence = {0};
        struct vfs_request request = { .deadline = UINT64_MAX, .now = read_now_us, .pause = read_pause,
                                       .read_evidence = &evidence, .site = "native" };
        struct fs_request_scope scope;
        size_t done = 0;
        fs_request_enter(&scope, &request);
        vfs_lock(v, 0);
        e = file_io_locked(d, read_buffer, READ_BYTES, false, true, offset, &done);
        vfs_unlock(v);
        fs_request_leave(&scope);
        if (!e && done != READ_BYTES) e = -EIO;
        *steps = evidence.chain_steps;
    }
    int closed = file_description_close(d);
    return e ? e : closed;
}
static int read_dos(struct vfs_table *t, const char *path, uint64_t offset, uint32_t *steps)
{
    int fd = vfs_open(t, path, VFS_READ, VFS_DENY_NONE, 0);
    if (fd < 0) return fd;
    struct fs_read_evidence evidence = {0};
    struct vfs_request request = { .deadline = UINT64_MAX, .now = read_now_us, .pause = read_pause,
                                   .read_evidence = &evidence, .site = "dos" };
    struct fs_request_scope scope;
    uint64_t position = 0; size_t done = 0;
    fs_request_enter(&scope, &request);
    int e = vfs_seek(t, fd, (int64_t)offset, VFS_SEEK_SET, &position);
    if (!e) e = vfs_read(t, fd, read_buffer, READ_BYTES, &done);
    fs_request_leave(&scope);
    if (!e && done != READ_BYTES) e = -EIO;
    *steps = evidence.chain_steps;
    int closed = vfs_close(t, fd);
    return e ? e : closed;
}
/* Offsets 4 KiB apart backwards from the end: every cycle reads another
 * cluster near the end, as the Quake III Demo setup read its archive. */
static void read_cycles(struct read_path *p, uint32_t size, uint64_t until, struct vfs *v, struct vfs_table *t,
                        const char *path)
{
    *p = (struct read_path){0};
    for (unsigned i = 0; i < READ_CYCLES; i++) {
        if (now() + 2000 >= until) break;
        uint64_t back = 64u + (uint64_t)i * 4096u;
        uint64_t offset = back + READ_BYTES <= size ? size - back - READ_BYTES : 0;
        uint32_t steps = 0;
        uint64_t t0 = now();
        int e = t ? read_dos(t, path, offset, &steps) : read_native(v, path, offset, &steps);
        uint64_t ms = now() - t0;
        if (e) { p->error = e; break; }
        p->cycles++;
        if (!i) { p->cold_steps = steps; continue; }   /* the first open may learn the chain */
        p->total_ms += ms;
        if (ms > p->max_ms) p->max_ms = ms;
        if (steps > p->reopen_max) p->reopen_max = steps;
        p->slow += ms > READ_SLOW_MS;
        /* Two reopens over the bound are the evidence; stop walking a chain
         * of 36,000 clusters 46 more times (the trial: 160-340 ms each). */
        if (steps > CHAIN_REOPEN_MAX && ++p->over >= 2) break;
    }
}
static void read_figures(struct selftest_result *r, const char *name, const struct read_path *p)
{
    unsigned reopens = p->cycles > 1 ? p->cycles - 1 : 0;
    selftest_figures(r, "%s_cycles=%u %s_cold_steps=%u %s_reopen_max=%u %s_max_ms=%llu %s_mean_us=%llu %s_error=%d",
                     name, p->cycles, name, p->cold_steps, name, p->reopen_max, name, (unsigned long long)p->max_ms,
                     name, (unsigned long long)(reopens ? p->total_ms * 1000u / reopens : 0), name, p->error);
}
static const char *read_verdict(const struct read_path *p)
{
    return p->error ? "read_error" : p->reopen_max > CHAIN_REOPEN_MAX ? "reopen_walk" :
           p->slow ? "slow_read" : p->cycles < READ_CYCLES ? "cycles_short" : 0;
}
static struct read_path native_reads, dos_reads;
CHECK(check_large_read)
{
    UNUSED;
    struct storage *s = storage_get();
    if (!s || !s->ready || !s->vfs.volumes[2]) { skip(r, "no_system_volume"); return; }
    int e = vfs_table_open(&s->vfs, &read_table, 2);
    if (e) { selftest_figures(r, "table=%d", e); fail(r, "vfs"); return; }
    uint64_t t0 = now();
    unsigned entries = 0; bool truncated = false;
    uint64_t walk_until = t0 + WALK_MS < until ? t0 + WALK_MS : until;
    uint32_t size = largest_file(read_table, walk_until, &entries, &truncated);
    selftest_figures(r, "size=%u entries=%u walk_ms=%llu walk_truncated=%u bound=%u", size, entries,
                     (unsigned long long)(now() - t0), truncated, CHAIN_REOPEN_MAX);
    /* The native spelling: "/" is the C: root of the native namespace. */
    char native[CIUKI_PATH_MAX];
    size_t n = 0;
    for (const char *p = largest_path + 2; *p && n + 1 < sizeof(native); p++) native[n++] = *p == '\\' ? '/' : *p;
    native[n] = 0;
    selftest_token(r->figures, sizeof(r->figures), "file", n ? native : "-");
    if (size < READ_MIN_FILE) { vfs_table_close(&read_table); skip(r, "no_large_file"); return; }
    read_cycles(&native_reads, size, until, &s->vfs, 0, native);
    read_figures(r, "native", &native_reads);
    bool dos = selftest_dos_ran && selftest_dos_ran();
    if (dos) {
        read_cycles(&dos_reads, size, until, &s->vfs, read_table, largest_path);
        read_figures(r, "dos", &dos_reads);
    } else selftest_token(r->figures, sizeof(r->figures), "dos", "not_run");
    vfs_table_close(&read_table);
    const char *why = read_verdict(&native_reads);
    const char *dos_why = dos ? read_verdict(&dos_reads) : 0;
    if (why) {
        char reason[32];
        ksnprintf(reason, sizeof(reason), "native_%s", why);
        fail(r, reason);
    } else if (dos_why) {
        char reason[32];
        ksnprintf(reason, sizeof(reason), "dos_%s", dos_why);
        fail(r, reason);
    } else pass(r);
}

/* Ten seconds of the idle desktop, from the scheduler's window counters
 * (cpu_totals_snapshot) and the boot-log writer's byte count. */
#define IDLE_WINDOW_MS 10000u
#define IDLE_MIN_PM 850u                /* trial: 776-782 */
#define IDLE_DEVICE_MAX_PM 50u          /* trial: 124-129 */
#define IDLE_SWITCHES_MAX 3000u         /* per second; trial: 7,230-7,450 */
#define IDLE_LOG_MAX_BYTES 65536u       /* per window; trial: about 32 KiB/s */
#define IDLE_SETTLE_MS 2000u
static unsigned per_mille(uint64_t part, uint64_t total) { return total ? (unsigned)((part * 1000u + total / 2) / total) : 0; }
static bool log_drained(void)
{
    struct bootlog_stats log; bootlog_snapshot(&log);
    return !log.queued;
}
CHECK(check_idle)
{
    UNUSED;
    if (emulated()) { skip(r, "emulator"); return; }
    if (!cpu_totals_snapshot) { skip(r, "not_built"); return; }
    if (!desktop_up()) { skip(r, "no_desktop"); return; }
    /* The run's own records reach the disk first, then the desktop settles. */
    uint64_t t0 = now();
    uint64_t drain_until = t0 + 5000 < until ? t0 + 5000 : until;
    bool drained = !bootlog_snapshot || wait_for(log_drained, drain_until, 0);
    task_sleep_ms(IDLE_SETTLE_MS);
    struct cpu_totals a, b;
    struct bootlog_stats la = {0}, lb = {0};
    if (bootlog_snapshot) bootlog_snapshot(&la);
    cpu_totals_snapshot(&a);
    task_sleep_ms(IDLE_WINDOW_MS);
    cpu_totals_snapshot(&b);
    if (bootlog_snapshot) bootlog_snapshot(&lb);
    uint64_t total = b.cycles - a.cycles;
    unsigned idle = per_mille(b.idle - a.idle, total), irq = per_mille(b.irq - a.irq, total);
    unsigned device = per_mille(b.device - a.device, total), interactive = per_mille(b.interactive - a.interactive, total);
    unsigned busy = idle + irq + device + interactive, normal = busy < 1000 ? 1000 - busy : 0;
    uint64_t window_ms = b.per_ms ? total / b.per_ms : 0;
    uint64_t switches = window_ms ? (b.switches - a.switches) * 1000u / window_ms : 0;
    uint64_t bytes = lb.bytes_written - la.bytes_written, writes = lb.writes - la.writes;
    selftest_figures(r, "window_ms=%llu idle_pm=%u device_pm=%u irq_pm=%u interactive_pm=%u normal_pm=%u switches_s=%llu log_bytes=%llu log_writes=%llu drained=%u",
                     (unsigned long long)window_ms, idle, device, irq, interactive, normal,
                     (unsigned long long)switches, (unsigned long long)bytes, (unsigned long long)writes, drained);
    selftest_figures(r, "min_idle_pm=%u max_device_pm=%u max_switches_s=%u max_log_bytes=%u",
                     IDLE_MIN_PM, IDLE_DEVICE_MAX_PM, IDLE_SWITCHES_MAX, IDLE_LOG_MAX_BYTES);
    /* Every exceeded bound is named. */
    char reason[64] = "";
    size_t used = 0;
    static const char *const names[] = { "device_work", "switch_rate", "log_volume", "idle_low" };
    bool over[] = { device > IDLE_DEVICE_MAX_PM, switches > IDLE_SWITCHES_MAX, bytes > IDLE_LOG_MAX_BYTES, idle < IDLE_MIN_PM };
    for (unsigned i = 0; i < ARRAY_SIZE(names); i++) {
        if (!over[i]) continue;
        int w = ksnprintf(reason + used, sizeof(reason) - used, "%s%s", used ? "," : "", names[i]);
        if (w > 0 && used + (size_t)w < sizeof(reason)) used += (size_t)w;
    }
    if (!window_ms) fail(r, "no_window");
    else if (used) fail(r, reason);
    else pass(r);
}
/* ---- end fx-selftest2 ---- */
const struct selftest_check selftest_phase1[] = {
    { "serial.uart", 2000, check_serial },
    { "memory.start", 2000, check_memory_start },
    { "display.info", 2000, check_display_info },
    { "display.mode_640x480x8", 12000, check_mode_8 },
    { "display.mode_640x480x32", 12000, check_mode_32 },
};
const unsigned selftest_phase1_count = ARRAY_SIZE(selftest_phase1);
const struct selftest_check selftest_phase2[] = {
    { "desktop.start", 690000, check_desktop },
    { "power.apm", 25000, check_apm },
    { "power.acpi_s5", 10000, check_acpi_s5 },
    { "power.thinkpad_ec", 3000, check_ec },
    { "display.3d_qualification", 60000, check_3d },
    { "display.gl_draw", 10000, check_gl },
    { "display.2d_engine", 3000, check_2d },
    { "display.fs_640x480x8", 20000, check_fs_101 },
    { "display.fs_320x200x8", 20000, check_fs_13 },
    { "display.vbe_state", 1000, check_vbe_state },
    { "dos.window", 90000, selftest_dos_window },
    { "dos.fullscreen_13h", 25000, selftest_dos_mode13 },
    { "dos.fullscreen_101h", 25000, selftest_dos_vbe101 },
    { "display.win32_mode", 20000, check_lease },          /* fx-selftest2 */
    { "display.accel_after", 25000, check_accel_after },
    { "display.pointer", 6000, check_pointer },
    { "desktop.frame_time", 15000, check_frames },          /* the DOS box is the window it moves */
    { "dos.return", 30000, selftest_dos_return },
    { "dos.mode", 5000, selftest_dos_mode },               /* fx-gap61 DOS-9 */
    { "security.registry_backup", 12000, check_registry_backup },
    { "security.lock_latency", 10000, check_lock_latency },
    { "optical.drive", 25000, check_optical_drive },
    { "optical.disc", 40000, check_optical_disc },
    { "audio.device", 2000, check_audio_device },
    { "audio.silent_stream", 6000, check_audio_stream },
    { "audio.midi", 4000, check_midi },
    { "network.nic", 2000, check_nic },
    { "network.adapters", 1000, check_nic_ids },           /* fx-gap61 NW-1 */
    { "network.dhcp", 30000, check_dhcp },
    { "usb.controllers", 10000, check_usb_controllers },
    { "usb.devices", 2000, check_usb_devices },
    { "storage.ata", 2000, check_ata },
    { "storage.large_read", 30000, check_large_read },     /* fx-selftest2 */
    { "security.kdf", 8000, check_kdf },   /* sec-k08, U6-6 */
    { "system.idle", 18000, check_idle },                  /* fx-selftest2: last before the end figures */
    { "serial.records", 1000, check_serial_records },
    { "memory.end", 3000, check_memory_end },
};
const unsigned selftest_phase2_count = ARRAY_SIZE(selftest_phase2);
