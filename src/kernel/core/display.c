/* f1-23: copied display inventory, serialized firmware transaction and
 * independent desktop-frame watchdog. See docs/design/f1-acceptance.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/security_device.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/panel.h>
#include <ciuki/biosvm.h>
#include <ciuki/registry.h>
#include <ciuki/supervisor.h>
#include <ciuki/bootlog.h>
#include <ciuki/blackbox.h>
#include <ciuki/display_driver.h>
#include <ciuki/display_kms.h>
#include <ciuki/fbdev_native.h>   /* fx-r300 continuation 19: fbdev_native_attached */
#include <ciuki/edid.h>
#include <ciuki/vbe_timing.h>
static uint32_t current_refresh,requested_refresh,previous_refresh;
static void recovery_poll(void);
/* fx-r300 continuation 19, P2 (design f7-family-radeon-r300.md 21.30). */
static const struct display_kms_provider *kms;
static bool kms_attached;   /* the provider's front is the frame */
static bool kms_returned;   /* handed back: the next commit is the provider's restore */
static bool kms_latched;    /* DISPLAY_KMS_FAILURE_LIMIT failed hand-overs: off for the boot */
static unsigned kms_modes;  /* fx-r300 c23 (21.38): present-lease modes set through the provider */
/* Continuation 20: the firmware frame the last hand-over replaced. A DOS
 * session's return restores that firmware layout, not the KMS front's (its
 * pitch and base are the module's), so it is the one the return checks. */
static struct fb_device kms_firmware_frame;   /* fx-gpumerge r3: fbdev.c has a kms_firmware flag */
static unsigned kms_failures, kms_handovers, kms_handbacks;
static int change_begin_firmware(int (*begin)(void), bool mode_set);
static int frame_commit(const struct fb_device *next);
static void kms_poll(void);
/* The actual BIOS clock need not equal the EDID request. Only the request
 * can be looked up again when a mode transaction must be restored. */
static uint32_t current_refresh_request;
#include <ciuki/dos_video_modes.h>
#include <ciuki/selftest.h>
#include <ciuki/session_events.h>
#include "../drivers/video/display_session.h"
#pragma weak display_present_session_begin
#pragma weak display_present_session_end
#include <ciuki/display_addin.h>
#pragma weak display_addin_display_event   /* fx-integfix6 (DM12): 3D add-in boards */
static const struct display_mode_provider *fullscreen_provider;
static const struct display_mode_provider *present_provider;
static const struct display_mode_provider *render_console_provider;
static struct fb_device render_console_previous;
static uint32_t render_console_refresh,render_console_request;
static int render_console_retire(void);
static struct fb_device present_previous;
static uint32_t present_refresh_actual,present_refresh_request;
/* fx-m64true: a desktop mode the display driver sets itself
 * (display_mode_provider desktop_*). native_provider: the provider whose
 * mode is in force (a slot reference like present_provider); native_base:
 * the firmware mode its first set replaced, which the video BIOS still
 * believes in (a DOS session ends there before the native set returns). */
static const struct display_mode_provider *native_provider, *native_cached;
static uint16_t native_base;
static struct display_native_desktop native_list[DISPLAY_NATIVE_DESKTOP_MAX];
static unsigned native_count;
static uint16_t native_preferred;
static uint32_t native_capacity;   /* largest native frame seen (fbdev's change window) */
static uint32_t mode_programs;
uint32_t display_present_mode_sets(void) { return mode_programs; }
static bool power_native_desktop;
/* The last native desktop set (or tried): a mode restored after the driver
 * struck it from its inventory (or unbound) goes to its firmware fallback,
 * never to an INT 10h set of an ID the BIOS does not know. */
static struct display_native_desktop native_last;
static const struct display_native_desktop *native_find(uint16_t id);
static unsigned native_inventory(void);
static int native_leave(void);
/* As the loader would list it: linear, 5:6:5 at 16 bpp. */
static struct ciuki_boot_display_mode native_entry(const struct display_native_desktop *n)
{ return (struct ciuki_boot_display_mode){n->id,n->width,n->height,n->bpp,n->pitch,1,(uint8_t)(n->bpp==16 ? 6 : 0)}; }
static int native_set(const struct display_native_desktop *, struct fb_device *, uint16_t known_base);
static void *fullscreen_window;
static struct display_lfb fullscreen_lfb;
static bool fullscreen_banked;
static int fullscreen_tail=-1;
static gen_t fullscreen_tail_generation;
static unsigned fullscreen_palette_bits=6;

static bool switching, awaiting_frame;
static bool monitor_asleep;
static bool monitor_native; /* asleep through the driver's DPMS, not the firmware's */
static int monitor_power_run(int state);
static bool awaiting_restored_frame;
static bool fullscreen_display;
static bool fullscreen_present_session,fullscreen_present_reserved;
static bool fullscreen_native;
static bool awaiting_native_frame;
static bool awaiting_present_frame;
static bool fullscreen_return_timed;
static bool fullscreen_log_failed;
static bool fullscreen_recovering;
static bool fullscreen_rollback;
static unsigned fullscreen_return_failures;
static unsigned fullscreen_abandon_failures;
/* fx-chromerec Part 9 (review r6 finding 4): transient abandon refusals in a
 * row; at FULLSCREEN_ABANDON_ATTEMPTS the held session is stalled and shows
 * the recovery text step. Reset wherever fullscreen_abandon_failures is. */
static unsigned fullscreen_abandon_transients;
static uint64_t fullscreen_return_retry;
#define FULLSCREEN_RETURN_ATTEMPTS 3u
#define FULLSCREEN_ABANDON_ATTEMPTS 3u
/* fx-chromerec Part 8 (review r5 finding 2): the held session's recovery
 * text step. held_text_ran: it ran, so the BIOS's full-screen transaction
 * is over (biosvm_video_text refuses while it is open) and the next return
 * sets the desktop mode with the ordinary firmware switch, as the recovery
 * ladder does after its text step. held_withdrawn: the committed frame was
 * withdrawn; that return restores the same lease (record and generation)
 * the retained owner was rebound to. held_text_shown: the text is on screen
 * now (cleared when a return programs the desktop mode). */
static bool held_text_ran, held_withdrawn, held_text_shown;
/* fx-chromerec Part 10 (review r7 finding 2): the recovery notice is drawn
 * in the committed frame (held_session_text's frame-notice branch).
 * held_steps counts held_session_text runs, so an explicit retry that
 * already showed its step does not show it twice (held_session_retry). */
static bool held_notice_shown;
static unsigned held_steps;
/* fx-chromerec Part 11 (review r8 finding 4): the last result the held-text
 * guard of display_fullscreen_end logged (0: the guard did not stop the
 * return). The watchdog retries every 0.8-1.6 s while a legacy lease stays
 * held, so the record is written only when its result changes. */
static int held_legacy_logged;
static int held_session_abandon_retry(void);   /* fx-chromerec Part 9: the watchdog's abandon-only retry */
static uint64_t fullscreen_return_tick;
/* T23 a79f840c: 156307 us registers, 1180 ms complete return with durable
 * checkpoints/capture. See the f3-36 amendment; recovery must never abort. */
#define NATIVE_RETURN_MS 2000u
static unsigned fullscreen_return_budget;
extern void dosvm_fullscreen_poll(void) __attribute__((weak));
extern bool dosvm_fullscreen_owner_active(void) __attribute__((weak));
extern void power_devices_resume_failed(void) __attribute__((weak));
extern bool display_present_active(void) __attribute__((weak));
extern int display_present_revoke_kernel(void) __attribute__((weak));
extern void display_present_poll(void) __attribute__((weak));
/* fx-e500vid: host fixtures without the BIOS broker see a null symbol. */
extern int biosvm_video_fullscreen_reapply(void) __attribute__((weak));
static uint32_t changes;
/* A native mode inventory is an optional operation of the one owner. */
static bool kms_inventory(void) { return kms && kms->query; }
static bool kms_fullscreen;
#pragma weak display_driver_enter
#pragma weak display_driver_leave
static bool kms_enter(struct display_binding_ref *ref)
{
    memset(ref,0,sizeof(*ref));
    if (display_driver_enter && !display_driver_enter(ref)) return false;
    if (kms_inventory()) return true;
    if (display_driver_leave) display_driver_leave(ref);
    return false;
}
static void kms_leave(const struct display_binding_ref *ref)
{ if (display_driver_leave) display_driver_leave(ref); }
static int kms_set_guarded(uint16_t id,uint32_t rate)
{
    struct display_binding_ref ref;
    if (!kms_enter(&ref)) return -EBUSY;
    mode_programs++;
    int e=kms->set(id,rate);
    kms_leave(&ref);
    return e;
}
static int kms_firmware_guarded(bool begin,bool released)
{
    struct display_binding_ref ref;
    if (!kms_enter(&ref)) return -EBUSY;
    int e=begin ? kms->firmware_begin() : kms->firmware_end(released);
    kms_leave(&ref);
    return e;
}
int display_kms_register(const struct display_kms_provider *p)
{
    if (!p || !p->id) return -EINVAL;
    bool inventory = p->query || p->refresh || p->set || p->blank || p->firmware_begin || p->firmware_end || p->poll;
    bool handover = p->handover || p->handback || p->restore || p->release || p->mode_valid || p->mode;
    if (inventory == handover) return -EINVAL;
    if (inventory && (!p->query || !p->refresh || !p->set || !p->blank ||
        !p->firmware_begin || !p->firmware_end || !p->poll)) return -EINVAL;
    if (handover && (!p->handover || !p->handback || !p->restore || !!p->mode_valid != !!p->mode)) return -EINVAL;
    if ((kms && kms != p) || render_console_provider) return -EBUSY;
    if (kms == p) return 0;
    if (switching || fullscreen_display || present_provider) return -EBUSY;
    int e=display_worker_start();
    if (e) return e;
    kms=p;
    display_worker_wake();
    return 0;
}
int display_kms_unregister(const struct display_kms_provider *p)
{
    if (!p || kms != p) return -EINVAL;
    /* Inventory owners are stopped inside an admitted display hand-back. */
    if (kms_attached || kms_returned || kms_fullscreen || (switching && kms->handover)) return -EBUSY;
    kms=0; kms_failures=0; kms_latched=false;
    return 0;
}
void display_kms_changed(void) { if (!++changes) ++changes; }
/* fx-selftest observations: full desktop frames, last refusal, provider. */
static uint32_t desktop_frames;
static int fullscreen_refusal;
static unsigned fullscreen_last_provider;
/* fx-selftest2: every failed mode set and full-screen refusal of the boot. */
static uint32_t mode_failures, fullscreen_refusals;
static uint16_t failed_mode;
static const char *failed_stage;
static int failed_error;
void display_selftest_info(struct display_selftest_info *out)
{
    uint32_t flags=irq_save();
    *out=(struct display_selftest_info){desktop_frames,awaiting_frame,fullscreen_refusal,fullscreen_last_provider,
        mode_failures,fullscreen_refusals,failed_mode,failed_error,failed_stage};
    irq_restore(flags);
}
static uint64_t frame_deadline;
static struct fb_device previous;
static struct task *watchdog;
static bool check_display;
static struct fb_device check_previous;
static uint32_t check_previous_refresh;
static bool check_sweeping;
static uint64_t check_deadline;
static int check_result;
#define CHECK_MODE_MS 5000u

static bool checkpoint_cancel(void *arg) { (void)arg; return false; }
static void checkpoint_pause(void *arg) { (void)arg; task_sleep_ms(1); }
/* fx-22: the last step record, for step_ms and the stall report. */
/* fx-kmod KM10.7.1 rule 1: a copy, not the provider's pointer (a step name such
 * as a family's "native-claim" lives in its module). The last byte stays 0. */
static char step_name[24];
static void step_set(const char *step)
{
    unsigned i=0;
    if (step) for (; i+1<sizeof(step_name) && step[i]; i++) step_name[i]=step[i];
    if (step && step[i]) step_name[i ? i-1 : 0]='~';
    step_name[i]=0;
}
static uint64_t step_tick, step_reported;
static const struct task *step_task;
static unsigned recovery_sync_left;
#define RECOVERY_SYNC_STEP_MS 50u
#define RECOVERY_SYNC_TOTAL_MS 200u
#define STALL_REPORT_MS 1000u
#define STALL_REPEAT_MS 5000u
static bool recovery_sync_cancel(void *arg) { return deadline_passed(*(const uint64_t *)arg); }
int display_fullscreen_checkpoint(const char *step, int result)
{
    /* The emulated adapters have serial evidence and tight switch timings.
     * Hardware must commit the watermark before the next transaction step. */
    if (g_boot.flags & CBI_F_SMBIOS_QEMU) return 0;
    uint64_t now=g_ticks;
    klog("[display] fullscreen_step=%s result=%d tick=%llu step_ms=%llu",step,result,now,
         step_tick && now>=step_tick ? now-step_tick : 0);
    step_set(step); step_tick=now; step_task=g_current; step_reported=0;
    struct bootlog_stats stats;
    bootlog_snapshot(&stats);
    int e;
    if (fullscreen_recovering) {
        /* Recovery cannot depend on a slow/quarantined storage controller.
         * klog already queued both trails; the storage worker commits the
         * FAT watermark (and the raw trail). fx-22: wait for that commit at
         * most 50 ms per step and 200 ms per return, so the last durable
         * record names the step that did not finish (T23 f441c5bd ended at
         * a queued vga-capture); then it stays queued. EAGAIN means queued,
         * never a failed return checkpoint. */
        unsigned wait=recovery_sync_left<RECOVERY_SYNC_STEP_MS ? recovery_sync_left : RECOVERY_SYNC_STEP_MS;
        if (stats.active && wait) { /* thread context: every checkpoint caller */
            uint64_t began=g_ticks, until=deadline_after_ms(wait);
            e=bootlog_sync(recovery_sync_cancel,checkpoint_pause,&until);
            uint64_t spent=g_ticks-began;
            recovery_sync_left-=spent<recovery_sync_left ? (unsigned)spent : recovery_sync_left;
            if (e==-EBUSY) e=bootlog_try_sync();
        } else e=stats.active ? bootlog_try_sync() : -EIO;
        if (e==-EAGAIN) e=0;
    } else {
        e=stats.active ? bootlog_sync(checkpoint_cancel,checkpoint_pause,0) : -EIO;
        /* Entry must commit both trails before granting hardware access. */
        int raw=blackbox_checkpoint();
        if (!e) e=raw;
    }
    if (e && (!fullscreen_recovering || !fullscreen_log_failed)) {
        fullscreen_log_failed=true;
        klog("[display] fullscreen_log error=%d step=%s",e,step);
    }
    return e;
}

/* T23 c42f556e (docs/validation/t23-war2-fullscreen-2026-10-25.md): the
 * poll's first-guest-frame checkpoint waited the whole BOOT.LOG sync timeout
 * (2000 ms, -EAGAIN) in the display worker, which in a VBE full screen is the
 * only scanout transport: buffer flush and palette stood still meanwhile.
 * A running full screen's record is evidence, not a hardware step: queue it
 * and request the commit (the storage worker writes it shortly after). */
int display_fullscreen_record(const char *step, int result)
{
    if (g_boot.flags & CBI_F_SMBIOS_QEMU) return 0;
    uint64_t now=g_ticks;
    klog("[display] fullscreen_step=%s result=%d tick=%llu step_ms=%llu",step,result,now,
         step_tick && now>=step_tick ? now-step_tick : 0);
    step_set(step); step_tick=now; step_task=g_current; step_reported=0;
    (void)bootlog_try_sync();
    return 0;
}
/* T23 c42f556e: vm-park reported step_ms=4391, the idle time since the
 * previous return's desktop-restored step. An entry starts its own clock. */
void display_fullscreen_entry_request(void)
{
    step_set("entry-request"); step_tick=g_ticks; step_task=g_current; step_reported=0;
}

uint32_t display_change_counter(void) { return changes; }
static void changed(void) { if (!++changes) ++changes; }
/* sec-k07: a secure console domain switch; both owners repaint on the
 * changed counter they read from their display grant (no I/O, IRQ safe). */
void display_console_changed(void) { changed(); }
#pragma weak grants_console_trusted
void display_present_returned(void)
{
    changed();
    previous=*fbdev_get();previous_refresh=current_refresh_request;
    awaiting_frame=true; awaiting_restored_frame=true; awaiting_native_frame=false;
    awaiting_present_frame=true;
    frame_deadline=deadline_after_ms(10000);
}

/* ACPICA publishes a copied buffer once, through its serialized worker.
 * Readers copy under the UP interrupt lock; parsing never calls firmware. */
static uint8_t monitor_acpi_edid[CBI_EDID_BLOCKS*128];
static unsigned monitor_acpi_blocks;
static unsigned monitor_acpi_panel;
/* The LCD output's own _DDC copy, selected by the ACPI inventory as Linux
 * acpi_video_get_edid(ACPI_VIDEO_DISPLAY_LCD) does and kept apart from the
 * monitor description (a boot EDID may win that one). */
static uint8_t monitor_acpi_panel_copy[CBI_EDID_BLOCKS*128];
static unsigned monitor_acpi_panel_blocks;
int display_monitor_acpi(const uint8_t *e,unsigned bytes,unsigned panel_flags)
{
    if (!e || bytes<128 || bytes>sizeof(monitor_acpi_edid) || bytes%128 || !ciuki_edid_valid(e)) return -EINVAL;
    if ((panel_flags&~(CIUKI_MONITOR_PANEL|CIUKI_MONITOR_PANEL_ACTIVE)) ||
        ((panel_flags&CIUKI_MONITOR_PANEL_ACTIVE) && !(panel_flags&CIUKI_MONITOR_PANEL))) return -EINVAL;
    if ((g_boot.flags&CBI_F_EDID_VALID) && ciuki_edid_valid(g_boot.edid)) return 0;
    uint32_t flags=irq_save();
    memcpy(monitor_acpi_edid,e,bytes);monitor_acpi_blocks=bytes/128;monitor_acpi_panel=panel_flags;
    irq_restore(flags);
    changed();display_monitor_log();return 1;
}
int display_monitor_acpi_panel(const uint8_t *e,unsigned bytes)
{
    if (!e || bytes<128 || bytes>sizeof(monitor_acpi_panel_copy) || bytes%128 || !ciuki_edid_valid(e)) return -EINVAL;
    uint32_t flags=irq_save();
    memcpy(monitor_acpi_panel_copy,e,bytes);monitor_acpi_panel_blocks=bytes/128;
    irq_restore(flags);
    return 0;
}
int display_monitor_acpi_panel_edid(uint8_t *out,unsigned bytes)
{
    if (!out || bytes<128) return -EINVAL;
    uint32_t flags=irq_save();
    unsigned copied=monitor_acpi_panel_blocks*128u;
    if (copied>bytes) copied=bytes-bytes%128u;
    if (copied) memcpy(out,monitor_acpi_panel_copy,copied);
    irq_restore(flags);
    return copied ? (int)copied : -ENODEV;
}
int display_monitor_query(struct ciuki_monitor_info *out)
{
    if (out->version!=CIUKI_MONITOR_VERSION || out->size!=sizeof(*out)) return -EINVAL;
    memset(out,0,sizeof(*out));out->version=CIUKI_MONITOR_VERSION;out->size=sizeof(*out);
    unsigned copied=0;
    if ((g_boot.flags&CBI_F_EDID_VALID) && ciuki_edid_decode(g_boot.edid,out)) {
        copied=g_boot.version>=3 ? g_boot.edid_blocks : 1;
        if (!copied) copied=1;
        if (copied>CBI_EDID_BLOCKS) copied=CBI_EDID_BLOCKS;
        for (unsigned i=1;i<copied && i<=out->edid[126];i++)
            (void)ciuki_edid_extension(g_boot.edid_extensions[i-1],out);
    } else {
        uint32_t flags=irq_save();
        if (monitor_acpi_blocks && ciuki_edid_decode(monitor_acpi_edid,out)) {
            copied=monitor_acpi_blocks;
            for (unsigned i=1;i<copied && i<=out->edid[126];i++)
                (void)ciuki_edid_extension(monitor_acpi_edid+i*128,out);
            out->flags=(out->flags&~CIUKI_MONITOR_DDC)|CIUKI_MONITOR_ACPI|monitor_acpi_panel;
        }
        irq_restore(flags);
    }
    if (copied && copied<=out->edid[126]) out->flags|=CIUKI_MONITOR_INCOMPLETE;
    if (g_boot.panel_width && g_boot.panel_height) {
        out->flags|=CIUKI_MONITOR_PANEL;
        if (g_boot.panel_source==CBI_PANEL_SAVAGE || g_boot.panel_source==CBI_PANEL_NEOMAGIC)
            out->flags|=CIUKI_MONITOR_PANEL_ACTIVE;
        out->native_width=g_boot.panel_width;out->native_height=g_boot.panel_height;
    } else if (!(out->flags&CIUKI_MONITOR_EDID_VALID) && biosvm_video_panel) {
        /* fx-vesaddx: the VBE/FP PanelID the VESA driver read when no DDC
         * monitor answered (VBEReadPanelID). Information only: the firmware
         * does not say whether it scales, so it is not an active bound. */
        unsigned width=0,height=0;
        if (biosvm_video_panel(&width,&height)) {
            out->flags|=CIUKI_MONITOR_PANEL;
            out->native_width=width;out->native_height=height;
        }
    }
    return 0;
}
static bool monitor_allows(const struct ciuki_monitor_info *m,const struct ciuki_boot_display_mode *mode)
{
    return ciuki_monitor_mode_allows(m,mode->width,mode->height,
                                    mode->id==fbdev_get()->mode_id || mode->id==g_boot.vbe_mode);
}
void display_monitor_log(void)
{
    struct ciuki_monitor_info m={.version=CIUKI_MONITOR_VERSION,.size=sizeof(m)};
    if (display_monitor_query(&m)) return;
    klog("[display] monitor edid=%u panel=%ux%u source=%s port=%u blocks=%u timings=%u incomplete=%u",
        !!(m.flags&CIUKI_MONITOR_EDID_VALID),m.native_width,m.native_height,
        m.flags&CIUKI_MONITOR_ACPI ? "acpi-ddc" : display_panel_source_label(g_boot.panel_source) ?
        display_panel_source_label(g_boot.panel_source) : m.flags&CIUKI_MONITOR_DDC ? "vbe-ddc" : "unknown",
        g_boot.edid_port,m.flags&CIUKI_MONITOR_ACPI ? monitor_acpi_blocks : g_boot.edid_blocks,
        m.timing_count,!!(m.flags&CIUKI_MONITOR_INCOMPLETE));
    unsigned count=0;
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++) {
        const struct ciuki_boot_display_mode *v=&g_boot.display.modes[i];
        if (!monitor_allows(&m,v)) continue;
        count++;
        klog("[display] detected_mode id=0x%x width=%u height=%u bpp=%u pitch=%u native=%u",
             v->id,v->width,v->height,v->bpp,v->pitch,v->width==m.native_width && v->height==m.native_height);
    }
    klog("[display] detected_modes count=%u bios_count=%u",count,g_boot.display.mode_count);
}

/* fx-hlplay round 5: the rate of the timing programmed with the current
 * mode (vesa ddx.c: PixelClock/(HTotal*VTotal) of the VBE 3.0 CRTCInfoBlock
 * built from the EDID detailed timing), 0 for the firmware default timing.
 * fbdev's page flip waits out one such refresh (fbdev_flip_timing). */
uint32_t display_refresh_millihz(void) { return __atomic_load_n(&current_refresh,__ATOMIC_RELAXED); }
int display_refresh_query(struct ciuki_display_refresh *out)
{
    if(out->version!=CIUKI_MONITOR_VERSION || out->size!=sizeof(*out) || out->mode_id>UINT16_MAX) return -EINVAL;
    uint32_t mode=out->mode_id;
    if (kms_inventory()) {
        struct display_binding_ref ref;
        if (!kms_enter(&ref)) return -EBUSY;
        int e=kms->refresh(out); kms_leave(&ref);return e;
    }
    memset(out,0,sizeof(*out));out->version=CIUKI_MONITOR_VERSION;out->size=sizeof(*out);out->mode_id=mode;
    struct ciuki_monitor_info m={.version=CIUKI_MONITOR_VERSION,.size=sizeof(m)};
    int e=display_monitor_query(&m);if (e) return e;
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++) {
        const struct ciuki_boot_display_mode *v=&g_boot.display.modes[i];
        if (v->id==mode && monitor_allows(&m,v)) { out->width=v->width;out->height=v->height;break; }
    }
    if (!out->width) {
        /* fx-m64true: the driver's own timings; no rate to choose. */
        const struct display_native_desktop *n=native_find((uint16_t)mode);
        if (!n) return -EINVAL;
        out->width=n->width; out->height=n->height;
        return 0;
    }
    if (mode==fbdev_get()->mode_id) out->current_millihz=current_refresh;
    for(unsigned i=0;i<m.timing_count;i++) if(m.timings[i].width==out->width && m.timings[i].height==out->height) {
        uint32_t rate=m.timings[i].refresh_millihz; unsigned j=0;
        while(j<out->supported_count && out->rates_millihz[j]!=rate) j++;
        if(j==out->supported_count && out->supported_count<16) out->rates_millihz[out->supported_count++]=rate;
    }
    return 0;
}
int display_query(struct ciuki_display_info *out)
{
    if (out->version != CIUKI_DISPLAY_VERSION || out->size != sizeof(*out)) return -EINVAL;
    memset(out, 0, sizeof(*out));
    out->version = CIUKI_DISPLAY_VERSION; out->size = sizeof(*out);
    const struct fb_device *f = fbdev_get();
    out->width = f->width; out->height = f->height; out->pitch = f->pitch; out->bpp = f->bpp;
    if (kms_inventory()) {
        struct display_binding_ref ref;
        if (!kms_enter(&ref)) return -EBUSY;
        int e=kms->query(out); kms_leave(&ref);return e;
    }
    const struct ciuki_boot_display *b = &g_boot.display;
    if (g_boot.version >= 2 && b->tag == CBI_DISPLAY_TAG &&
        (b->size == sizeof(*b) || (g_boot.version==2 && b->size==596))) {
        out->vram_bytes = b->vram_bytes; out->vbe_version = b->vbe_version;
        memcpy(out->oem, b->oem, 64); memcpy(out->vendor, b->vendor, 64); memcpy(out->product, b->product, 64);
        struct ciuki_monitor_info monitor={.version=CIUKI_MONITOR_VERSION,.size=sizeof(monitor)};
        (void)display_monitor_query(&monitor);
        unsigned natives=native_inventory();   /* fx-m64true */
        for (unsigned i=0;i<b->mode_count && i<CBI_DISPLAY_MAX;i++) {
            const struct ciuki_boot_display_mode *m=&b->modes[i];
            if (!monitor_allows(&monitor,m)) continue;
            /* fx-hlplay round 5: the loader's green mask size marks the
             * 1:5:5:5 16-bit modes (CIUKI_DISPLAY_MODE_X1R5G5B5). */
            uint8_t flags=m->linear ? (uint8_t)(CIUKI_DISPLAY_MODE_LINEAR |
                (m->bpp==16 && m->green_size==5 ? CIUKI_DISPLAY_MODE_X1R5G5B5 : 0u)) : 0u;
            if (natives && m->id==native_preferred && m->linear) flags|=CIUKI_DISPLAY_MODE_PREFERRED;
            out->modes[out->mode_count++]=(struct ciuki_display_mode){m->id,m->width,m->height,m->bpp,
                m->pitch,flags,f->present && m->id==f->mode_id};
        }
        /* fx-m64true: the driver's own desktop modes, after the firmware's
         * (Display Properties offers 16, 24 and 32 bpp on a Mach64 whose
         * BIOS has no 32 bpp mode, as the Windows 98 ATI driver does). */
        for (unsigned i=0;i<natives && out->mode_count<CIUKI_DISPLAY_MAX_MODES;i++) {
            const struct display_native_desktop *n=&native_list[i];
            struct ciuki_boot_display_mode entry=native_entry(n);
            if (f->windowed || !monitor_allows(&monitor,&entry)) continue;
            out->modes[out->mode_count++]=(struct ciuki_display_mode){n->id,n->width,n->height,n->bpp,n->pitch,
                (uint8_t)(CIUKI_DISPLAY_MODE_LINEAR|CIUKI_DISPLAY_MODE_NATIVE|
                          (n->id==native_preferred ? CIUKI_DISPLAY_MODE_PREFERRED : 0u)),
                f->present && n->id==f->mode_id};
        }
    } else if (g_boot.flags & CBI_F_VBE_CTRL_VALID) {
        out->vbe_version = g_boot.vbe_ctrl[4] | (uint32_t)g_boot.vbe_ctrl[5] << 8;
        out->vram_bytes = (g_boot.vbe_ctrl[18] | (uint32_t)g_boot.vbe_ctrl[19] << 8) << 16;
        /* v1 strings contain far pointers: never dereference them here. */
    }
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->class_code == 3) {
            out->pci_vendor = p->vendor; out->pci_device = p->device;
            out->pci_class = p->class_code; out->pci_subclass = p->subclass; break;
        }
    }
    return 0;
}

static const struct ciuki_boot_display_mode *listed(uint16_t id)
{
    if (g_boot.version < 2 || g_boot.display.tag != CBI_DISPLAY_TAG) return 0;
    struct ciuki_monitor_info monitor={.version=CIUKI_MONITOR_VERSION,.size=sizeof(monitor)};
    if (display_monitor_query(&monitor)) return 0;
    for (unsigned i = 0; i < g_boot.display.mode_count && i < CBI_DISPLAY_MAX; i++)
        if (g_boot.display.modes[i].id == id && (g_boot.display.modes[i].linear != fbdev_get()->windowed) &&
            monitor_allows(&monitor,&g_boot.display.modes[i]))
            return &g_boot.display.modes[i];
    /* fx-m64true: a native desktop mode, as the firmware would list it. A
     * caller holds one result while asking for another (display_set_impl:
     * the target, then the mode in force), hence a small ring of entries. */
    static struct ciuki_boot_display_mode native[4];
    static unsigned next;
    const struct display_native_desktop *n=fbdev_get()->windowed ? 0 : native_find(id);
    if (!n) return 0;
    struct ciuki_boot_display_mode *slot=&native[next++%4u];
    *slot=native_entry(n);
    return monitor_allows(&monitor,slot) ? slot : 0;
}

/* ---- fx-m64true: desktop modes the display driver sets itself ----
 * The provider is bound on a present frame (the binding proves the frame's
 * lease, display_driver_select/owns); inside a change, where that lease is
 * quiescing, the last bound one answers. Calls run with the bound module
 * pinned (display_driver_enter), as the KMS provider's do. */
static bool native_capable(const struct display_mode_provider *p)
{ return p && p->desktop_modes && p->desktop_set && p->desktop_leave; }
static bool native_enter(struct display_binding_ref *ref)
{
    memset(ref,0,sizeof(*ref));
    return !display_driver_enter || display_driver_enter(ref);
}
static void native_exit(const struct display_binding_ref *ref) { if (display_driver_leave) display_driver_leave(ref); }
static const struct display_mode_provider *native_bind(void)
{
    if (kms_inventory() || kms_attached || kms_returned || fbdev_get()->windowed) return 0;
    if (native_provider) return native_provider;
    if (fbdev_get()->present) {
        const struct display_mode_provider *p=0;
        native_cached=!display_driver_mode_bind(fbdev_get(),&p) && native_capable(p) ? p : 0;
    }
    return native_cached;
}
static bool boot_listed_id(uint16_t id)
{
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++) if (g_boot.display.modes[i].id==id) return true;
    return false;
}
static unsigned native_inventory(void)
{
    native_count=0; native_preferred=0;
    const struct display_mode_provider *p=native_bind();
    struct display_binding_ref ref;
    if (!p || !native_enter(&ref)) return 0;
    uint16_t preferred=0;
    unsigned n=p->desktop_modes(native_list,DISPLAY_NATIVE_DESKTOP_MAX,&preferred);
    native_exit(&ref);
    if (n>DISPLAY_NATIVE_DESKTOP_MAX) n=DISPLAY_NATIVE_DESKTOP_MAX;
    unsigned kept=0;
    for (unsigned i=0;i<n;i++) {
        struct display_native_desktop m=native_list[i];
        /* A native ID never aliases a firmware one; its fallback is one. */
        if (!m.id || boot_listed_id(m.id) || !m.width || !m.height || m.width>2048 || m.height>2048 ||
            (m.bpp!=16 && m.bpp!=32) || m.pitch<m.width*(m.bpp/8u)) continue;
        if (m.fallback && !boot_listed_id(m.fallback)) m.fallback=0;
        uint32_t bytes=(uint32_t)m.pitch*m.height;
        if (bytes>native_capacity) native_capacity=bytes;
        native_list[kept++]=m;
    }
    native_count=kept;
    native_preferred=preferred;
    return kept;
}
/* fbdev's change window covers the largest frame a change may commit. */
uint32_t display_native_capacity(void) { return native_capacity; }
static const struct display_native_desktop *native_find(uint16_t id)
{
    if (!id || boot_listed_id(id)) return 0;
    native_inventory();
    for (unsigned i=0;i<native_count;i++) if (native_list[i].id==id) return &native_list[i];
    return 0;
}
static bool native_former(uint16_t id) { return id && id==native_last.id && !boot_listed_id(id) && !native_find(id); }
/* fx-m64true round 3 (review F5): a LeaveVT that failed leaves the driver
 * with nothing in force (it quarantined its engine) while the provider stays
 * here; the next leave then returns 0 without giving the BIOS its mode back.
 * That is the recovery ladder's containment, recorded as such. */
static bool native_leave_failed;
static int native_leave(void)
{
    const struct display_mode_provider *p=native_provider;
    if (!p) return 0;
    struct display_binding_ref ref;
    if (!native_enter(&ref)) return -EBUSY;
    int e=p->desktop_leave();
    native_exit(&ref);
    klog("[display] native_desktop phase=leave base=%u result=%d%s",native_base,e,
         !e && native_leave_failed ? " after=failed restored=none" : "");
    /* fx-followups8 (fx-m64true review R5): -EBUSY is a refusal with nothing done (the driver leaves its engine
     * and mode as they were, provider_desktop_leave), not a failed LeaveVT: it must neither set the flag nor
     * clear one a real failure set, so a later successful leave still reports what the earlier failure left. */
    if (e!=-EBUSY) native_leave_failed=e!=0;
    if (!e) native_provider=0;
    return e;
}
/* Programs the native mode (no commit): desktop_set inside the admitted
 * change. The firmware mode in force is the base the BIOS believes in.
 * Round 3 (review F6): a caller that knows it (the DOS session's return
 * through native_base) passes it; a native mode recorded in fbdev after a
 * LeaveVT (power resume) means the BIOS holds the base that LeaveVT gave
 * back, not the loader's boot mode. */
static int native_set(const struct display_native_desktop *n,struct fb_device *out,uint16_t known_base)
{
    const struct display_mode_provider *p=native_bind();
    if (!p) return -ENODEV;
    if (requested_refresh) return -EOPNOTSUPP; /* the driver's own timings, no EDID rate */
    uint16_t current=fbdev_get()->mode_id;
    uint16_t base=native_provider ? native_base : known_base ? known_base : boot_listed_id(current) ? current :
        native_base && current && current==native_last.id ? native_base : g_boot.vbe_mode;
    struct display_binding_ref ref;
    if (!native_enter(&ref)) return -EBUSY;
    memset(out,0,sizeof(*out));
    native_last=*n;
    mode_programs++;
    int e=p->desktop_set(n->id,out);
    native_exit(&ref);
    if (e) { native_provider=0; return e; } /* the firmware mode is back */
    native_provider=p; native_base=base;
    out->mode_id=n->id;
    if (out->width!=n->width || out->height!=n->height || out->bpp!=n->bpp || out->pitch!=n->pitch) return -EIO;
    return 0;
}
/* apply() of a native ID: set, commit, else the driver rule 1 fallback to
 * the firmware path (its 16 bpp mode at the same size). */
static int apply(uint16_t id, struct fb_device *out);
static int mode_failure(uint16_t id, const char *stage, int error);
static int apply_native(const struct display_native_desktop *wanted,struct fb_device *out)
{
    const struct display_native_desktop n=*wanted;
    int e=native_set(&n,out,0);
    if (!e) e=frame_commit(out);
    if (!e) {current_refresh=current_refresh_request=0;fbdev_change_clear();}
    klog("[display] native_desktop phase=set mode=%u %ux%ux%u base=%u result=%d",n.id,n.width,n.height,n.bpp,
         native_base,e);
    if (!e) return 0;
    int failed=mode_failure(n.id,"native-set",e);
    if (!n.fallback) return failed;
    e=biosvm_video_prepare();
    if (!e) e=apply(n.fallback,out); /* leaves a native mode in force first */
    klog("[display] native_desktop phase=fallback mode=%u fallback=%u result=%d",n.id,n.fallback,e);
    return e;
}

static void log_mode(uint16_t mode, int result)
{
    const struct fb_device *f = fbdev_get();
    klog("[display] mode=%u %ux%ux%u pitch=%u result=%d", mode, f->width, f->height, f->bpp, f->pitch, result);
}

static int refuse(uint16_t mode, int e) { log_mode(mode, e); return e; }

static int mode_failure(uint16_t id, const char *stage, int error)
{
    klog("[display] mode_failure mode=%u stage=%s error=%d",id,stage,error);
    uint32_t flags=irq_save();
    mode_failures++; failed_mode=id; failed_stage=stage; failed_error=error;
    irq_restore(flags);
    return -EIO;
}
/* The delegated presenter must distinguish preparation admission from a
 * permanent mode failure. Preserve only errors which precede scanout changes;
 * firmware/programming failures still require the existing recovery policy. */
static bool mode_prepare_retryable(int error)
{
    return error==-ETIMEDOUT || error==-EAGAIN || error==-EINTR || error==-EBUSY;
}
static int apply(uint16_t id, struct fb_device *out)
{
    uint8_t info[256];
    uint32_t rate=requested_refresh;
    int e;
    const struct display_native_desktop *native=native_find(id);
    if (native) return apply_native(native,out);
    if (native_former(id)) {
        klog("[display] native_desktop phase=withdrawn mode=%u fallback=%u",id,native_last.fallback);
        if (!native_last.fallback) return mode_failure(id,"native-withdrawn",-EOPNOTSUPP);
        id=native_last.fallback;
    }
    /* fx-m64true (fx-q3vbe rule): the BIOS's view is its own last mode;
     * LeaveVT gives that mode back before INT 10h runs. */
    if (native_provider) {
        e=native_leave();
        if (e) return mode_failure(id,"native-leave",e);
    }
    if(rate && !kms_inventory()) {
        const struct ciuki_boot_display_mode *m=listed(id);uint8_t timing[59];
        if(!m || g_boot.display.vbe_version<0x300 || !(g_boot.flags&CBI_F_EDID_VALID) ||
            !vbe_timing_edid(g_boot.edid,m->width,m->height,rate,timing))return -EOPNOTSUPP;
        mode_programs++;e=biosvm_video_switch_timing(id,timing,info,&rate);
    } else { mode_programs++;e=biosvm_video_switch(id, info); }
    if (e) return mode_failure(id,"bios-switch",e);
    e=fbdev_mode_decode(id, info, out);
    if (e) return mode_failure(id,"mode-decode",e);
    const struct ciuki_boot_display_mode *m = listed(id);
    if (!m || m->width != out->width || m->height != out->height || m->bpp != out->bpp)
        return mode_failure(id,"mode-inventory",-EINVAL);
    e=frame_commit(out);
    if (!e) {current_refresh=rate;current_refresh_request=requested_refresh;fbdev_change_clear();} /* fx-q3vbe: the BIOS kept memory (D15) */
    return e ? mode_failure(id,"framebuffer-commit",e) : 0;
}

static int restore(void)
{
    struct fb_device restored;
    uint32_t wanted=requested_refresh;requested_refresh=previous_refresh;
    int e = apply(previous.mode_id, &restored);requested_refresh=wanted;
    if (!e) changed();
    log_mode(previous.mode_id, e);
    return e;
}

/* A native console is an owner, independently of a fullscreen present
 * lease. Its publication/retirement uses the same stopped-fbdev boundary
 * as a delegated mode. In particular no presenter is held across POST or
 * a provider's global DRM reservation. */
static bool render_console_suspend_grant(void)
{
    struct process *p=proc_find(grants_display_pid());
    return p && grants_display_presentable(p);
}
static int render_console_retire(void)
{
    const struct display_mode_provider *p=render_console_provider;
    if (!p) return 0;
    if (switching || fullscreen_display || present_provider || check_display || grants_display_busy()) return -EBUSY;
    switching=true; /* reserve before a yielding grant drain */
    bool suspend=render_console_suspend_grant();
    int e=suspend ? grants_display_suspend(true) : 0;
    bool held=!e;
    if (!e) e=fbdev_change_begin();
    if (!e) {
        e=p->end();
        if (!e) {
            e=fbdev_change_commit(&render_console_previous);
            if (!e) { current_refresh=render_console_refresh;current_refresh_request=render_console_request; }
        } else if (e==-ENODEV && !biosvm_video_prepare()) {
            struct fb_device next;
            uint32_t request=requested_refresh;requested_refresh=render_console_request;
            e=apply(render_console_previous.mode_id,&next);requested_refresh=request;
        }
        p->complete(!e);
        if (!e) { render_console_provider=0;changed(); }
        fbdev_change_end();
    }
    switching=false;
    if (suspend && held && fbdev_get()->present) (void)grants_display_suspend(false);
    klog("[display] render_console phase=retire result=%d generation=%u",e,fbdev_get()->generation);
    return e;
}
int display_render3d_adopt(uint32_t generation)
{
    const struct fb_device *f=fbdev_get();
    if (!f->present || !generation || f->generation!=generation) return -ENODEV;
    if (render_console_provider) return 0;
    if (kms) return -EBUSY;        /* the registered KMS owner holds scanout */
    if (switching || fullscreen_display || present_provider || check_display || awaiting_frame ||
        monitor_asleep || grants_display_busy() || (grants_console_trusted && grants_console_trusted())) return -EBUSY;
    const struct display_mode_provider *p=0;
    int e=display_driver_mode_bind(f,&p);
    if (e) return e;
    if (!p || !p->publish || !p->supported(f,f->mode_id) || !listed(f->mode_id)) return -EOPNOTSUPP;
    e=p->prepare(f,f->mode_id);
    if (e) return e;
    e=display_worker_start();
    if (e) return e;
    if (!f->present || f->generation!=generation) return -ENODEV;
    if (switching || fullscreen_display || present_provider || check_display || awaiting_frame) return -EBUSY;
    switching=true;
    render_console_previous=*f;
    render_console_refresh=current_refresh;render_console_request=current_refresh_request;
    bool suspend=render_console_suspend_grant();
    e=suspend ? grants_display_suspend(true) : 0;
    bool held=!e;
    if (!e) e=fbdev_change_begin();
    if (!e) {
        struct fb_device next;
        /* Keep the module referenced even on uncertain rollback. */
        render_console_provider=p;
        e=p->begin(render_console_previous.mode_id);
        if (!e) e=p->publish(&next);
        if (!e && (next.width!=render_console_previous.width || next.height!=render_console_previous.height ||
            next.bpp!=render_console_previous.bpp)) e=-EIO;
        if (!e) e=fbdev_change_commit(&next);
        if (!e) {
            current_refresh=current_refresh_request=0;changed();
            if (grants_display_pid()) {
                awaiting_frame=awaiting_restored_frame=awaiting_native_frame=true;
                awaiting_present_frame=false;fullscreen_return_timed=false;
                frame_deadline=deadline_after_ms(10000);
            }
        }
        else {
            int recovered=p->end();
            if (!recovered) recovered=fbdev_change_commit(&render_console_previous);
            else if (recovered==-ENODEV && !biosvm_video_prepare()) recovered=apply(render_console_previous.mode_id,&next);
            p->complete(!recovered);
            if (!recovered) { render_console_provider=0;changed(); }
            else e=recovered;
        }
        fbdev_change_end();
    }
    switching=false;
    if (suspend && held && fbdev_get()->present) (void)grants_display_suspend(false);
    klog("[display] render_console phase=adopt result=%d old_generation=%u generation=%u",e,generation,fbdev_get()->generation);
    return e;
}
static int check_restore(void)
{
    if (kms_inventory()) {
        int e=kms_set_guarded(check_previous.mode_id,check_previous_refresh);
        if (!e) changed();
        if (e) check_result=e;
        return e;
    }
    struct fb_device restored;
    uint32_t wanted=requested_refresh;requested_refresh=check_previous_refresh;
    int e = apply(check_previous.mode_id, &restored);requested_refresh=wanted;
    if (!e && (restored.width != check_previous.width || restored.height != check_previous.height ||
        restored.pitch != check_previous.pitch || restored.bpp != check_previous.bpp ||
        restored.phys != check_previous.phys)) e = -EIO;
    if (!e) changed();
    if (e) check_result = e;
    klog("[display] check_step=restored mode=%u error=%d",check_previous.mode_id,e);
    return e;
}
int display_check_begin(uint16_t id)
{
    /* H page and the T self-test (before its desktop) only. */
    if (!(g_boot.flags & (CBI_F_HW_CHECK | CBI_F_SELF_TEST)) || grants_display_pid()) return -EPERM;
    if (grants_console_trusted && grants_console_trusted()) return -EPERM; /* sec-k07: trusted UI owns scanout */
    int retired=render_console_retire();
    if (retired) return retired;
    if (check_display || switching || fullscreen_display || present_provider || awaiting_frame) return -EBUSY;
    if (kms_inventory()) {
        check_previous=*fbdev_get(); check_previous_refresh=current_refresh_request; check_result=0;
        switching=true;
        int e=kms_set_guarded(id,requested_refresh);
        switching=false;
        if (!e) { check_display=true; check_deadline=deadline_after_ms(CHECK_MODE_MS); changed(); }
        return e;
    }
    if (!listed(id) || !listed(fbdev_get()->mode_id)) return -EOPNOTSUPP;
    if (!fbdev_get()->present) return -ENODEV;
    if (display_worker_start()) return -ENOMEM;
    check_previous = *fbdev_get();check_previous_refresh=current_refresh_request;
    check_result = 0;
    int e = biosvm_video_prepare();
    if (e) return e;
    e = change_begin_firmware(fbdev_change_begin,true);
    if (e) return e;
    switching = true;
    check_display = true; /* includes restoration of a failed mode set */
    check_deadline = deadline_after_ms(CHECK_MODE_MS);
    klog("[display] check_step=mode-set mode=%u",id);
    struct fb_device next;
    e = apply(id, &next);
    if (e) {
        /* The old mapping is already revoked: ending this transaction and
         * starting another would fail fbdev_change_begin's live() gate. */
        check_result=e;
        klog("[display] check_step=rollback mode=%u error=%d",check_previous.mode_id,e);
        (void)check_restore();
        check_display=false;
    }
    fbdev_change_end();
    switching = false;
    klog("[display] check_step=mode-set-done mode=%u error=%d",id,e);
    if (e) return e;
    if (deadline_passed(check_deadline)) {
        check_result = -ETIMEDOUT;
        display_check_end();
        return check_result;
    }
    changed(); return 0;
}
int display_check_sweep_begin(void)
{
    display_watchdog_poll();
    uint32_t flags=irq_save();
    int e=0;
    if (!check_display) e=check_result ? check_result : -EINVAL;
    else if (switching || check_sweeping) e=-EBUSY;
    else if (deadline_passed(check_deadline)) e=-ETIMEDOUT;
    else check_sweeping = true;
    irq_restore(flags);
    return e;
}
void display_check_sweep_end(bool restored)
{
    uint32_t flags=irq_save();
    check_sweeping = false;
    if (!restored) {
        /* The sweep retains quarantined VGA/engine leases. Firmware must
         * never run underneath an unproven writer, even on watchdog expiry. */
        check_result = -EIO;
        check_display = false;
    }
    irq_restore(flags);
    if (!restored) klog("[display] check_step=restore-refused reason=unsafe-writer");
    else display_watchdog_poll();
}
int display_check_end(void)
{
    uint32_t flags=irq_save();
    if (!check_display || switching || check_sweeping) {
        int e=check_display ? -EBUSY : check_result;
        irq_restore(flags); return e;
    }
    switching = true;
    irq_restore(flags);
    klog("[display] check_step=restore mode=%u",check_previous.mode_id);
    int e = kms_inventory() ? check_restore() : change_begin_firmware(fbdev_change_begin,true);
    if (!kms_inventory() && !e) { e = check_restore(); fbdev_change_end(); }
    /* One bounded restoration attempt. A failed firmware backend may be
     * quarantined; the watchdog must not retry it every 100 ms. */
    check_display = false; switching = false;
    if (e) check_result = e;
    return check_result;
}

extern void display_driver_desktop_presented(uint32_t) __attribute__((weak));
void display_frame_complete(uint32_t generation, bool full_frame)
{
    if (full_frame && generation==fbdev_get()->generation) desktop_frames++;
    if (full_frame && generation==fbdev_get()->generation && display_driver_desktop_presented)
        display_driver_desktop_presented(generation);
    if (!switching && awaiting_frame && (full_frame || awaiting_restored_frame) &&
        generation == fbdev_get()->generation && !deadline_passed(frame_deadline)) {
        if (awaiting_native_frame && fullscreen_return_timed)
            klog("[display] native_driver desktop_frame_ms=%llu budget_ms=%u overrun=%u",
                g_ticks-fullscreen_return_tick,fullscreen_return_budget,
                (unsigned)(g_ticks-fullscreen_return_tick>fullscreen_return_budget));
        awaiting_frame = false;
        awaiting_native_frame = false;
        awaiting_present_frame = false;
        awaiting_restored_frame = false;
    }
}
void display_fullscreen_return_request(void)
{
    /* Input/stop paths can call from IRQ context: only publish the clock. */
    if (fullscreen_display && !fullscreen_return_timed) {
        fullscreen_return_tick=g_ticks; fullscreen_return_timed=true;
        fullscreen_recovering=true; fullscreen_log_failed=false;
        recovery_sync_left=RECOVERY_SYNC_TOTAL_MS;
        step_set("return-request"); step_tick=g_ticks; step_task=0; step_reported=0;
    }
}
/* fx-22: called each second by the device-level cpustat task. A return
 * step that lasts STALL_REPORT_MS is recorded with the task running the
 * switch, again every STALL_REPEAT_MS, and its commit requested. */
void display_fullscreen_stall_poll(void)
{
    if (!fullscreen_recovering || !step_name[0] || g_boot.flags & CBI_F_SMBIOS_QEMU) return;
    uint64_t now=g_ticks, held=now-step_tick;
    if (held<STALL_REPORT_MS || (step_reported && now-step_reported<STALL_REPEAT_MS)) return;
    step_reported=now;
    const struct task *t=step_task;
    klog("[display] fullscreen_stall step=%s step_ms=%llu return_ms=%llu task=%s#%u state=%u level=%u",
         step_name,held,now-fullscreen_return_tick,t ? t->name : "none",t ? t->id : 0,
         t ? (unsigned)t->state : 0,t ? (unsigned)t->effective_priority : 0);
    (void)bootlog_try_sync();
}

void display_watchdog_poll(void)
{
    if (kms_inventory() && !switching && !fullscreen_display) {
        struct display_binding_ref ref;
        if (kms_enter(&ref)) { kms->poll();kms_leave(&ref); }
    }
    if (display_present_poll) display_present_poll();
    if (dosvm_fullscreen_poll) dosvm_fullscreen_poll();
    /* A VM relinquishes its owner after its first return attempt. The
     * worker must finish that retained transaction without another VM call. */
    /* fx-chromerec Part 10 (review r7 finding 4): also a contained session
     * whose text step stays on screen because a legacy lease is still held
     * (display_fullscreen_end refuses restore() then): the retry returns the
     * desktop once the lease is free. */
    if (fullscreen_display && (fbdev_session_retained() || held_text_shown) && !switching &&
        (fullscreen_return_failures || fullscreen_rollback) &&
        fullscreen_abandon_failures<FULLSCREEN_ABANDON_ATTEMPTS &&
        (!dosvm_fullscreen_owner_active || !dosvm_fullscreen_owner_active()) &&
        deadline_passed(fullscreen_return_retry))
        /* fx-chromerec Part 9 (review r6 finding 4): while the recovery
         * text step is on screen, automatic retries only abandon; the
         * screen goes back to graphics after a successful return, never in
         * between (an explicit F5 still attempts the retained return). */
        (void)(held_text_shown ? held_session_abandon_retry() : display_fullscreen_end());
    if (display_present_active && display_present_active()) return;
    if (fullscreen_display) return;
    recovery_poll();
    kms_poll();
    if (check_display) {
        if (deadline_passed(check_deadline)) {
            check_result = -ETIMEDOUT;
            if (!switching && !check_sweeping) (void)display_check_end();
        }
        return;
    }
    if (!awaiting_frame || switching || !deadline_passed(frame_deadline) || grants_display_busy()) return;
    switching = true;
    awaiting_frame = false;
    awaiting_restored_frame = false;
    if (awaiting_native_frame || awaiting_present_frame) {
        /* Native and present-lease returns already verified scanout. A
         * missing desktop repaint cannot authorize another BIOS mode set. */
        if (awaiting_present_frame) klog("[display] present_lease desktop_frame_timeout");
        else klog("[display] native_driver desktop_frame_timeout");
        awaiting_native_frame=false;
        awaiting_present_frame=false;
    } else if (!change_begin_firmware(fbdev_change_begin,true)) { restore(); fbdev_change_end(); }
    switching = false;
}
extern void w32_render3d_poll(void) __attribute__((weak));
extern bool w32_render3d_drain(void) __attribute__((weak));
static struct kwait worker_requests;
static bool worker_requested;
static bool worker_has_request(void *arg)
{ (void)arg; return worker_requested; }
void display_worker_wake(void)
{
    uint32_t flags=irq_save();
    worker_requested=true;
    irq_restore(flags);
    kwait_wake_all(&worker_requests);
}
static void watchdog_main(void *arg)
{
    (void)arg;
    for (;;) {
        if (w32_render3d_poll) w32_render3d_poll();
        display_watchdog_poll();
        const uint64_t period=deadline_after_ms(fullscreen_display || awaiting_native_frame ||
                (display_present_active && display_present_active()) ? 10 : 100);
        /* fx-q3submit: while a DRM client's driver holds command words its
         * engine had no room for, hand over what fits once a tick
         * (render3d_transport.c w32_render3d_drain: never waits); the
         * poll's period and every request are unchanged. */
        for (;;) {
            const bool fast=w32_render3d_drain && w32_render3d_drain();
            if (kwait_wait_until(&worker_requests,worker_has_request,0,fast ? deadline_after_ms(1) : period) ||
                !fast || deadline_passed(period)) break;
        }
        uint32_t flags=irq_save();
        worker_requested=false;
        irq_restore(flags);
    }
}
/* fx-q3mesa: the task that executes Win32 3D/DRM jobs (render3d_transport.c
 * names it as the owner of its completion queue). */
struct task *display_worker_task(void) { return watchdog; }
/* f3-21: the worker also services queued DOS full-screen requests
 * (dosvm_fullscreen_poll); the input filter cannot create it from IRQ
 * context, so window VM creation starts it in thread context. Idempotent. */
int display_worker_start(void)
{
    if (watchdog) return 0;
    watchdog = task_create_kernel("display-watchdog", watchdog_main, 0, P_NORMAL);
    if (!watchdog) return -ENOMEM;
    task_start(watchdog);
    return 0;
}

/* fx-q3front: the kernel's own return of a full-screen present lease (revoke
 * on Ctrl+Alt+Delete, holder exit, timeout). Under the trusted console
 * (Winlogon desktop after the secure attention) grants_display_owner() is
 * false for the user desktop by design, so the revoke could never restore
 * the desktop mode: restore_pending stayed set, the trusted console waited
 * for it (grants.c user_draining) and Ctrl+Alt+Delete never reached the
 * security options. Only the kernel revoke task sets this; the desktop
 * process identity is still required. */
static struct task *lease_return_task;
static bool lease_return_active;
static bool display_owner_or_return(struct process *p)
{ return grants_display_owner(p) || (lease_return_active && lease_return_task==g_current); }
/* fx-modeseam round 2: why a mode is set. DESKTOP: the desktop's own mode
 * (call 74). ENTER: a present lease's first mode. SWITCH: the lease
 * holder's next mode in place (an authenticated W32 GRANT replacement).
 * RETURN: the kernel's return to the desktop's saved mode (revoke, grant
 * rollback, self-test restore). Only RETURN ends a begun provider; a SWITCH
 * into the desktop's own mode is still a SWITCH (review H1). */
enum present_intent { PRESENT_DESKTOP, PRESENT_ENTER, PRESENT_SWITCH, PRESENT_RETURN };
/* fx-modeseam round 2 (review H3): may the begun provider move its Win32
 * lease to id in place? The entry's own gates (the binding block below): a
 * packed 16/32-bpp target, an 8-bpp one only through a provider with both
 * lease_prepare and lease_palette (fx-ddraw8b; every other provider leaves
 * indexed leases to the video BIOS, fx-ddraw8), and the provider's own mode
 * qualification for id against the desktop it began from. prepare and
 * lease_prepare are entry preflights (they refuse a begun session with
 * -EBUSY and reset entry state); a provider whose supported() refuses its
 * own begun session answers through switch_supported. No hardware access. */
static bool switch_admitted(const struct display_mode_provider *p,const struct ciuki_boot_display_mode *m,uint16_t id)
{
    bool indexed=m->bpp==8 && p->lease_prepare && p->lease_palette;
    if (!p->set_mode || !p->publish || (m->bpp!=16 && m->bpp!=32 && !indexed)) return false;
    return p->switch_supported ? p->switch_supported(&present_previous,id) : p->supported(&present_previous,id);
}
/* fx-modeseam round 2 (review H2): a switch the begun provider did not take
 * (refused by switch_admitted, -EOPNOTSUPP from set_mode, or a failed
 * set/publish/commit), inside the open change. The provider's session ends
 * here, exactly once: its end restores the desktop snapshot, so the desktop
 * (present_previous, its refresh) becomes the state of record before the
 * video BIOS sets id, as for a refused head on entry; a failed BIOS set
 * restores the desktop mode. A provider that keeps its registers (end
 * failed, not -ENODEV) keeps the session, unpublished, for the kernel
 * return and its recovery ladder. present_previous is never overwritten. */
static int switch_leave(const struct display_mode_provider *provider,uint16_t id,int failed,
                        struct fb_device *next,const char **path)
{
    mode_programs++;
    int ended=provider->end();
    if (ended && ended!=-ENODEV) {
        klog("[display] mode-switch mode=%u leave=kept failed=%d end=%d",id,failed,ended);
        return ended;
    }
    provider->complete(!ended);
    present_provider=0;
    previous=present_previous; previous_refresh=present_refresh_request;
    current_refresh=present_refresh_actual; current_refresh_request=present_refresh_request;
    *path=failed==-EOPNOTSUPP ? "native-switch-firmware" : "native-switch-failed-firmware";
    int e=biosvm_video_prepare();
    if (!e) {
        e=apply(id,next);
        if (e) restore();
    } else if (!ended) {
        /* No video BIOS: publish the desktop the provider restored, black
         * (its VRAM held the application's frames and the pre-clear). */
        int committed=fbdev_change_commit(&present_previous);
        if (!committed) { fbdev_change_clear(); changed(); }
    }
    klog("[display] mode-switch mode=%u leave=ended failed=%d end=%d result=%d desktop=%u",
         id,failed,ended,e,present_previous.mode_id);
    return e;
}
static int display_set_impl(struct process *p, uint16_t id, unsigned intent)
{
    bool delegated=intent!=PRESENT_DESKTOP;
    if (!p || p->pid != supervisor_desktop_pid() || !display_owner_or_return(p)) return refuse(id, -EPERM);
    if (kms_inventory()) {
        if (switching || fullscreen_display || check_display || grants_display_busy()) return refuse(id,-EBUSY);
        switching=true;
        int e=kms_set_guarded(id,requested_refresh);
        if (!e) {
            current_refresh_request=requested_refresh;
            current_refresh=requested_refresh;
            struct ciuki_display_refresh rate={.version=CIUKI_MONITOR_VERSION,.size=sizeof(rate),
                .mode_id=fbdev_get()->mode_id};
            if (!display_refresh_query(&rate)) current_refresh=rate.current_millihz;
            changed();
            /* KMS may keep the existing framebuffer and generation. Mode
             * success alone is not a neutral handoff to the next owner. */
            e=fbdev_present_black();
            klog("[display] transition mode=%u path=kms neutral=black result=%d ms=%llu",
                 id,e,(unsigned long long)g_ticks);
        }
        switching=false;
        return refuse(id,e);
    }
    const struct ciuki_boot_display_mode *m = listed(id);
    if (!m) return refuse(id, -EINVAL);
    if (switching || fullscreen_display || check_display || awaiting_frame || grants_display_busy()) return refuse(id, -EBUSY);
    int retired=render_console_retire();
    if (retired) return refuse(id,retired);
    /* Window DOS VMs currently have private surfaces, never physical grants.
     * A competing/foreign display owner or an in-flight frame prevents entry. */
    if (switching || fullscreen_display || check_display || awaiting_frame || grants_display_busy()) return refuse(id, -EBUSY);
    if (!fbdev_get()->present) return refuse(id, -ENODEV);
    if (!listed(fbdev_get()->mode_id)) return refuse(id, -EOPNOTSUPP); /* cannot promise restore */
    const struct fb_device *f=fbdev_get();
    /* Firmware mode numbers can alias one scanout layout. In particular a
     * lease of the boot layout must work even when firmware is unavailable. */
    bool same_layout=m->width==f->width && m->height==f->height && m->bpp==f->bpp && m->pitch==f->pitch && requested_refresh==current_refresh_request;
    if (same_layout && !delegated && !present_provider)
        return refuse(id, 0);
    const struct display_mode_provider *provider=present_provider;
    bool retarget=provider && intent==PRESENT_SWITCH;
    bool returning=provider && intent==PRESENT_RETURN && id==present_previous.mode_id;
    if (provider && !returning && !retarget) return refuse(id,-EBUSY);
    if (retarget && same_layout && id==f->mode_id) return refuse(id,fbdev_present_black());
    /* Review H2/H3: a switch the provider may not take in place ends its
     * session (the desktop snapshot comes back) and the video BIOS sets id,
     * inside this one transaction, as a refused head does on entry. */
    bool leave=retarget && !switch_admitted(provider,m,id);
    /* Review L5: a return never binds a provider (its snapshot would be the
     * application's mode); a switch of a firmware lease stays firmware here
     * (display_switch_for_present first returns when a provider qualifies). */
    if (!returning && !retarget && intent==PRESENT_ENTER && !requested_refresh && !kms_attached && !kms_returned) {
        int binding=display_driver_mode_bind(f,&provider);
        if (binding && !same_layout) return refuse(id,binding);
        if (binding) provider=0; /* reuse software scanout, through the clear below */
        /* fx-ddraw8b: an 8-bpp lease goes to a provider only through its own
         * lease_prepare (separately qualified, DAC loads during the lease);
         * every other provider leaves it to the video BIOS (fx-ddraw8). */
        bool indexed=m->bpp==8 && provider && provider->lease_prepare && provider->lease_palette;
        if (provider && (!provider->publish || (m->bpp!=16 && m->bpp!=32 && !indexed) || !provider->supported(f,id)))
            provider=0;
        if (provider) {
            int ready=indexed ? provider->lease_prepare(f,id) : provider->prepare(f,id);
            if (ready==-EOPNOTSUPP) provider=0; /* clean software refusal */
            else if (ready) return refuse(id,ready);
        }
    }
    /* An unchanged tuple can still hand firmware ownership to KMS (or
     * return it). Without such a provider only the picture changes. */
    if (same_layout && !provider) {
        /* fx-fslife: ownership changes even without a mode change. The
         * desktop's pixels must not become the exclusive client's first
         * picture. Drain drawers/engines before clearing, just as on the
         * mode-changing path; retain this mapping and generation. */
        int e=fbdev_present_black();
        klog("[display] transition mode=%u reused=1 neutral=black result=%d ms=%llu",
             id,e,(unsigned long long)g_ticks);
        return refuse(id,e);
    }
    if (display_worker_start()) return refuse(id, -ENOMEM);
    /* fx-q3vise: which path set the mode, in one durable record before the
     * mode record. biosvm_video_switch (INT 10h 4F02/4F01/4F03) records
     * nothing when it succeeds, and the [biosvm] step=fullscreen records
     * belong to the DOS full screen's VBE state transaction only, so a panel
     * lease set by the video BIOS (T23 6c3b7800: mode 112h, which no native
     * provider implements) looked like a lease without a BIOS call. */
    /* fx-r300 c23 (f7-family-radeon-r300.md 21.38): a present lease's mode
     * (and its return to the desktop's) on an attached KMS provider goes
     * through the provider's running server when it can show it on its
     * screen (an X client's RandR request): no hand-back, no firmware. */
    struct fb_device kms_target={.width=m->width,.height=m->height,.bpp=m->bpp,.pitch=m->pitch,.mode_id=id,
                                 .present=true};
    bool kms_mode=delegated && !provider && !returning && kms_attached && !kms_returned && !kms_latched && kms &&
        kms->mode_valid && kms->mode && !requested_refresh && !kms->mode_valid(kms->ctx,&kms_target);
    /* fx-m64true: a desktop mode the driver sets itself (no INT 10h). */
    bool native_target=!kms_mode && !provider && native_find(id);
    const char *path = kms_mode ? "kms-randr" : native_target ? "native-desktop" : !provider ? "firmware-vbe" :
        returning ? "native-return" : leave ? "native-switch-firmware" : retarget ? "native-switch" : "native-driver";
    switching = true;
    /* fx-hlshell: the phases of this transition, for one cost record (T23
     * boot 141: a game-to-menu switch spent 272 ms in the desktop's restore
     * and 906 ms in the launcher's 640x480 mode set without a breakdown). */
    uint64_t cost_start=g_ticks,cost_begin=cost_start,cost_provider=cost_start,cost_clear=cost_start;
    bool return_window=false; /* fx-modeset round 2: provider->return_open is open */
    previous = *fbdev_get();previous_refresh=current_refresh_request;
    if(provider && !returning && !retarget) {
        present_previous=previous;
        present_refresh_actual=current_refresh;present_refresh_request=current_refresh_request;
    }
    int e = (provider && !leave) || kms_mode || native_target ? 0 : biosvm_video_prepare();
    if (e) {
        switching = false;
        int result=mode_failure(id,"bios-prepare",e);
        if (delegated && mode_prepare_retryable(e)) result=e;
        klog("[display] mode_path mode=%u path=%s result=%d",id,path,result);
        return refuse(id,result);
    }
    if (grants_display_busy()) { switching = false; return refuse(id, -EBUSY); }
    if (kms_mode) {
        /* c23: inside the change the provider sets the mode and attaches its
         * front again (the change ends there). A refusal re-attached the
         * previous mode, or left no frame: the provider is latched off as
         * after a failed hand-back. */
        e=fbdev_change_begin();
        if (!e) {
            e=kms->mode(kms->ctx,&kms_target);
            mode_programs++;
            kms_modes++;
            if (e && !fbdev_native_attached()) { kms_attached=false; kms_latched=true; }
            klog("[display] kms_mode provider=%s mode=%u %ux%ux%u result=%d attached=%u modes=%u",kms->id,id,
                 m->width,m->height,m->bpp,e,(unsigned)fbdev_native_attached(),kms_modes);
        }
    } else {
        /* fx-modeset round 2: a native return tells its provider that the
         * framebuffer stop below precedes its end (the only stop whose
         * register restore the end's own may replace); closed after end. */
        if (returning && provider->return_open) { provider->return_open(true); return_window=true; }
        e = change_begin_firmware(fbdev_change_begin,true);
    }
    cost_begin=cost_provider=cost_clear=g_ticks;
    if (!e && delegated && !kms_mode && (!kms_attached || provider) &&
        (!retarget || previous.phys==present_previous.phys)) {
        uint32_t bytes=m->pitch*m->height;
        if (retarget && previous.phys==present_previous.phys && bytes<present_previous.size)
            bytes=present_previous.size;
        /* Blank every row the next packed mode can scan before its setter
         * can unblank the CRTC, including rows outside the old small mode
         * (the video BIOS keeps display memory, D15). A switch that leaves
         * its provider also blanks the desktop span its end shows first.
         * Only an in-place switch grows fbdev's own claim back to the span
         * the provider began from (its set_mode reacquires that claim). */
        struct fb_device neutral={.width=m->width,.height=m->height,.pitch=m->pitch,.bpp=m->bpp};
        int reserved=fbdev_change_reserve(bytes,&neutral,retarget && !leave);
        /* Review M4: an extension another claim owns, or a banked frame,
         * keeps the parent's order (the clear after the commit). */
        if (reserved!=-ENOSPC) e=reserved;
    }
    /* fx-r300 c22 (f7-family-radeon-r300.md 21.35): a KMS provider keeps
     * its module across a hand-back (as Linux keeps it across a VT switch).
     * A present lease's mode may give the lease's 3D to the 2D owner the
     * firmware mode restarts, whose backend binds the same device: the
     * provider drops what it kept here, inside the change, before that
     * owner starts. A refusal leaves the lease's 3D to software. */
    if (!e && delegated && kms_returned && kms && kms->release) {
        int released=kms->release(kms->ctx);
        klog("[display] kms_release provider=%s mode=%u result=%d",kms->id,id,released);
    }
    bool retry_prepare=delegated && mode_prepare_retryable(e);
    if (e) mode_failure(id,kms_mode ? "kms-mode" : "framebuffer-begin",e);
    if (!e && kms_mode) {
        /* c23: the provider's attach ended the change and published the frame. */
        changed();
        awaiting_frame=awaiting_restored_frame=awaiting_native_frame=awaiting_present_frame=false;
        frame_deadline=deadline_after_ms(10000);
    } else if (!e) {
        struct fb_device next;
        if (!provider) {
            e=apply(id,&next);
            if (e) restore();
        } else if (returning) {
            mode_programs++;e=provider->end();
            if (return_window) { provider->return_open(false); return_window=false; }
            if (!e) e=fbdev_change_commit(&present_previous);
            if (!e) {current_refresh=present_refresh_actual;current_refresh_request=present_refresh_request;}
            if (e && !biosvm_video_prepare()) { path="native-return-firmware-vbe"; e=apply(id,&next); }
            provider->complete(!e);
            if (!e) present_provider=0;
        } else if (retarget) {
            /* fx-modeseam: set_mode retains the provider's original desktop
             * snapshot; no end/complete or desktop publication between the
             * application's modes. present_previous, present_refresh_* and
             * delegated_saved keep describing the desktop throughout. */
            int failed=leave ? -EOPNOTSUPP : 0;
            if (!failed) { mode_programs++; failed=provider->set_mode(id); }
            if (!failed) failed=provider->publish(&next);
            if (!failed && (next.width!=m->width || next.height!=m->height || next.bpp!=m->bpp || next.pitch!=m->pitch))
                failed=-EIO;
            if (!failed) failed=fbdev_change_commit(&next);
            if (!failed) current_refresh=current_refresh_request=0;
            else {
                e=switch_leave(provider,id,failed,&next,&path);
                if (!present_provider) provider=0; /* apply cleared the BIOS's mode */
            }
        } else {
            if (!e) { mode_programs++; e=provider->begin(id); }
            if (e==-EOPNOTSUPP) {
                /* The provider refused this head (a flat panel: fx-biosvm
                 * amendment 1) before touching scanout: the video BIOS sets it. */
                path="native-refused-firmware-vbe";
                int released=provider->end();
                if (!released) {
                    provider->complete(true);
                    provider=0;
                    e=biosvm_video_prepare();
                    if (!e) e=apply(id,&next);
                    if (e) restore();
                } else e=released;
            }
            if (!e && provider) e=provider->publish(&next);
            if (!e && provider && (next.width!=m->width || next.height!=m->height ||
                next.bpp!=m->bpp || next.pitch!=m->pitch)) e=-EIO;
            if (!e && provider) e=fbdev_change_commit(&next);
            if (!e && provider) {
                current_refresh=current_refresh_request=0;
                present_provider=provider;
            } else if (e && provider) {
                int recovered=provider->end();
                if (!recovered && !biosvm_video_prepare()) {
                    /* fx-q3lease item 4: the driver released the head (its
                     * desktop snapshot is restored). As for a refused head,
                     * the video BIOS sets this request now instead of
                     * failing it; the driver alone decides whether its
                     * failure was a fault that disables it. */
                    provider->complete(true);
                    provider=0;
                    path="native-failed-firmware-vbe";
                    e=apply(id,&next);
                    if (e) restore();
                } else {
                    if (!recovered) {
                        recovered=fbdev_change_commit(&previous);
                        if(!recovered)changed(); /* republish the new mapping generation after rollback */
                    }
                    if (recovered && !biosvm_video_prepare()) recovered=restore();
                    provider->complete(!recovered);
                    if (recovered) {
                        present_previous=previous;
                        present_provider=provider; /* retain recovery ownership */
                        e=recovered;
                    }
                }
            }
        }
        cost_provider=g_ticks;
        if (!e) {
            /* The native provider may preserve VRAM on entry and restore.
             * Use the same common neutral frame as apply()'s VBE path,
             * before publishing presentation authority to either owner. */
            if (provider) fbdev_change_clear();
            cost_clear=g_ticks;
            klog("[display] transition mode=%u reused=0 neutral=black result=0 ms=%llu",
                 id,(unsigned long long)g_ticks);
            changed();
            awaiting_frame = !delegated;
            awaiting_restored_frame = false;
            awaiting_native_frame = false;
            awaiting_present_frame = false;
            frame_deadline = deadline_after_ms(10000);
        }
        if (cost_clear<cost_provider) cost_clear=cost_provider;
        fbdev_change_end();
    }
    if (return_window) provider->return_open(false); /* fx-modeset round 2: no end ran */
    switching = false;
    if (e && !retry_prepare) e = -EIO;
    klog("[display] mode_path mode=%u path=%s result=%d",id,path,e);
    {
        uint64_t done=g_ticks;
        klog("[display] transition-cost mode=%u path=%s result=%d begin_ms=%llu provider_ms=%llu clear_ms=%llu end_ms=%llu total_ms=%llu",
             id,path,e,(unsigned long long)(cost_begin-cost_start),(unsigned long long)(cost_provider-cost_begin),
             (unsigned long long)(cost_clear-cost_provider),(unsigned long long)(done>cost_clear?done-cost_clear:0),
             (unsigned long long)(done-cost_start));
    }
    log_mode(id, e);
    return e;
}

/* fx-ddraw8b: the DAC load of an indexed (8-bpp) present lease. A lease a
 * native provider set is loaded through that provider's registers (as the
 * X server's LoadPalette); a lease the video BIOS set keeps VBE 4F09h
 * (fx-ddraw8). Never during a mode transaction. */
#pragma weak biosvm_video_palette /* host display harnesses link no BIOS VM */
int display_present_palette(unsigned first,unsigned count,const uint8_t *bgr0,const char **path)
{
    const struct display_mode_provider *p=present_provider;
    if (p) {
        if (path) *path="native-dac";
        if (!p->lease_palette) return -EOPNOTSUPP;
        if (switching || fullscreen_display) return -EBUSY;
        return p->lease_palette(first,count,bgr0);
    }
    if (path) *path="vbe-4f09";
    return biosvm_video_palette ? biosvm_video_palette(first,count,bgr0) : -ENOSYS;
}
/* fx-wormsflick: the start of the next vertical retrace of an indexed
 * present lease's CRTC, by the native provider that set the lease (its
 * lease_vblank, the X driver's own retrace wait). A lease the video BIOS
 * set has none here (its DAC loads stay VBE 4F09h BL=00h, immediate).
 * Never during a mode transaction. */
int display_present_vblank(void)
{
    const struct display_mode_provider *p=present_provider;
    if (!p || !p->lease_vblank) return -EOPNOTSUPP;
    if (switching || fullscreen_display) return -EBUSY;
    return p->lease_vblank();
}
bool display_present_vblank_ready(void)
{
    const struct display_mode_provider *p=present_provider;
    return p && p->lease_vblank && p->lease_palette;
}
/* fx-scperf: the display start of a present lease may go to the video BIOS
 * (VBE 4F07h, fbdev's "vbe" page flip) only when the BIOS set the lease's
 * mode; a mode a native provider set leaves the VESA driver's screen
 * inactive, so biosvm_video_display_start refuses it. */
bool display_present_firmware_flip(void)
{
    return !present_provider;
}
/* fx-d3dsav round 2 (lead decision 4): the device gamma ramp of a 16/32-bpp
 * present lease in the display hardware. Only a lease a native provider set
 * has a colormap path (its lease_gamma, the X server's LoadPalette with
 * CMAP_PALETTED_TRUECOLOR); a lease the video BIOS set has none (VBE 4F09h
 * loads the palette of indexed modes only). Never during a mode transaction. */
int display_present_gamma(const uint8_t *bgr0,const char **path)
{
    const struct display_mode_provider *p=present_provider;
    if (path) *path=p ? "native-clut" : "none";
    if (!p || !p->lease_gamma) return -EOPNOTSUPP;
    if (switching || fullscreen_display) return -EBUSY;
    return p->lease_gamma(bgr0);
}
/* fx-gamesquit round 3: the precision of the DAC display_present_palette
 * loads (6 or 8): the provider's lease precision, else its verified packed
 * precision; the VESA driver's DAC width after its last 4F02h/4F08h
 * (biosvm_video_dac_bits). Both routes scale an 8-bit entry to it with
 * rounding, (c*max+127)/255 (s3savage platform.c load_indexed, vesa ddx.c
 * vesa_ddx_palette). */
unsigned display_present_dac_bits(void)
{
    const struct display_mode_provider *p=present_provider;
    if (p) {
        unsigned bits=p->lease_dac_bits ? p->lease_dac_bits() : p->indexed_dac_bits;
        return bits==6 || bits==8 ? bits : 0;
    }
    return biosvm_video_dac_bits ? biosvm_video_dac_bits() : 0;
}
static bool delegated_saved;
static uint16_t delegated_mode;
static uint32_t delegated_refresh;
static struct fb_device delegated_fb; /* fx-modeseam round 2: the desktop this lease session entered from */
int display_set_for_present(struct process *p,uint16_t id,bool delegated)
{
    if(!p || p->pid!=supervisor_desktop_pid() || !display_owner_or_return(p))return refuse(id,-EPERM);
    /* A new exclusive request supersedes a pending return repaint. Requiring
     * that desktop frame first would introduce the seam again, including
     * after a transient entry failure that cleared the old picture. */
    bool repaint=delegated && awaiting_present_frame && awaiting_frame &&
        !switching && !check_display && !grants_display_busy();
    if(repaint)awaiting_frame=false;
    bool captured=delegated && !delegated_saved;
    if(captured){
        delegated_mode=fbdev_get()->mode_id;delegated_refresh=current_refresh_request;
        delegated_fb=*fbdev_get();delegated_saved=true;
    }
    bool returning=delegated && delegated_saved && id==delegated_mode;
    /* fx-modeseam round 2 (review H1): the return follows this session's
     * entry. An entry into the desktop's own mode is an entry (with the
     * desktop's refresh, as before) and keeps the saved desktop for the
     * session's later switches and its return. */
    bool kernel_return=returning && !captured;
    uint32_t request=requested_refresh;
    if(returning)requested_refresh=delegated_refresh;
    int e=display_set_impl(p,id,!delegated ? PRESENT_DESKTOP : kernel_return ? PRESENT_RETURN : PRESENT_ENTER);
    requested_refresh=request;
    if(e && repaint && !awaiting_frame)awaiting_frame=true;
    if((!e && kernel_return) || (e && captured))delegated_saved=false;
    return e;
}
/* Review L5: would the provider bound to this adapter take id as a Win32
 * lease entered from the session's desktop? The entry's gates, read-only
 * (no prepare). Only for a switch of a lease the video BIOS set. */
static bool switch_wants_provider(uint16_t id)
{
    const struct ciuki_boot_display_mode *m=listed(id);
    const struct display_mode_provider *candidate=0;
    if (!m || requested_refresh || kms_attached || kms_returned || kms_inventory() ||
        display_driver_mode_bind(&delegated_fb,&candidate) || !candidate) return false;
    bool indexed=m->bpp==8 && candidate->lease_prepare && candidate->lease_palette;
    return candidate->publish && (m->bpp==16 || m->bpp==32 || indexed) && candidate->supported(&delegated_fb,id);
}
/* fx-modeseam: the lease holder's next mode, in place (an authenticated
 * W32 GRANT replacement). Same desktop authority as call 74; the session's
 * saved desktop mode, refresh and restore target are kept. */
static int switch_for_present(struct process *p,uint16_t id)
{
    if(!p || p->pid!=supervisor_desktop_pid() || !display_owner_or_return(p))return refuse(id,-EPERM);
    if(!delegated_saved)return refuse(id,-EINVAL); /* a switch follows this session's entry */
    if(!present_provider && switch_wants_provider(id)) {
        /* Review L5: a lease the video BIOS set (or a reused desktop
         * scanout), whose next mode a provider qualifies for. The parent's
         * order (the desktop's mode, then the provider's begin from it), as
         * one black handover: the provider never begins from an
         * application's mode and grants stay suspended, so the desktop is
         * never presented in between. */
        int e=0;
        if(fbdev_get()->mode_id!=delegated_mode){
            uint32_t request=requested_refresh;requested_refresh=delegated_refresh;
            e=display_set_impl(p,delegated_mode,PRESENT_RETURN);
            requested_refresh=request;
            klog("[display] mode-switch mode=%u through=desktop mode=%u result=%d",id,delegated_mode,e);
        }
        return e ? e : display_set_impl(p,id,PRESENT_ENTER);
    }
    return display_set_impl(p,id,PRESENT_SWITCH);
}
int display_switch_for_present(struct process *p,uint16_t id)
{
    struct fb_device application=*fbdev_get();
    uint32_t refresh=current_refresh_request;
    int e=switch_for_present(p,id);
    const struct fb_device *f=fbdev_get();
    if (e && delegated_saved && f->present &&
        (f->mode_id!=application.mode_id || f->width!=application.width ||
         f->height!=application.height || f->bpp!=application.bpp || f->pitch!=application.pitch)) {
        /* A provider's end restored its desktop snapshot before a failed
         * firmware fallback. That is intermediate recovery, not the end of
         * the application's session. Re-enter its old mode before returning
         * the failed change; retain delegated_fb for the eventual RETURN. */
        uint32_t request=requested_refresh;requested_refresh=refresh;
        int back=switch_for_present(p,application.mode_id);
        requested_refresh=request;
        klog("[display] mode-switch mode=%u rollback=application previous=%u result=%d failed=%d",
             id,application.mode_id,back,e);
    }
    return e;
}
int display_return_for_present(struct process *p,uint16_t id,bool recover)
{
    struct task *was=lease_return_task; bool was_active=lease_return_active;
    lease_return_task=g_current; lease_return_active=true;
    /* RETURN never captures or binds, including after a failed admission
     * that already discarded delegated_saved (self-test and grant rollback). */
    uint32_t request=requested_refresh;
    if (delegated_saved) requested_refresh=delegated_refresh;
    int e=recover ? display_recover_for_present(p,id) : display_set_impl(p,id,PRESENT_RETURN);
    requested_refresh=request;
    if (!e) delegated_saved=false;
    lease_return_task=was; lease_return_active=was_active;
    return e;
}
static struct ciuki_display_recovery recovery={.version=CIUKI_DISPLAY_RECOVERY_VERSION,.size=sizeof(recovery)};
static void recovery_record(unsigned state,uint16_t mode,int error)
{
    uint32_t f=irq_save();
    recovery.serial++; recovery.state=state; recovery.desktop_mode=mode;
    recovery.current_mode=state==CIUKI_DISPLAY_RECOVERY_TEXT ? 3 : fbdev_get()->mode_id;
    recovery.error=error;
    irq_restore(f);
    klog("[display] recovery state=%u desktop_mode=%u current_mode=%u result=%d serial=%u",
        state,mode,recovery.current_mode,error,recovery.serial);
}
static bool retained_session_held(void)
{
    return fullscreen_display && fbdev_session_retained() && !switching &&
        (!dosvm_fullscreen_owner_active || !dosvm_fullscreen_owner_active());
}
/* The recovery ladder's VGA text notice (recover_ladder), also the held
 * DOS session's (held_session_text), in English and Italian, and the orphan
 * notice: recovery_text.h. */
#include "recovery_text.h"
/* fx-chromerec Part 10 (owner decision 2026-12-22): the language of the
 * recovery screen follows the system's UI language. The kernel holds no UI
 * language and no desktop-to-kernel settings path carries one (the desktop
 * reads desktop.cfg ui_language itself, sdk/libciuki/intl_runtime.h), so
 * the desktop reports ciuki_intl_language() with CIUKI_DISPLAY_LANGUAGE
 * (syscall 74) at start and on change: -1 until it does. Without a report a
 * held DOS session falls back to its own boot language
 * (CIUKI_DOSVM_BOOT_ITALIAN, dosvm_fullscreen_italian); otherwise English. */
static int recovery_language=-1;
extern bool dosvm_fullscreen_italian(void) __attribute__((weak));
static const char *recovery_text(bool dos_session)
{
    int language=__atomic_load_n(&recovery_language,__ATOMIC_ACQUIRE);
    if (language<0 && dos_session && dosvm_fullscreen_italian)
        language=dosvm_fullscreen_italian() ? (int)CIUKI_DISPLAY_LANGUAGE_ITALIAN : (int)CIUKI_DISPLAY_LANGUAGE_ENGLISH;
    return language==(int)CIUKI_DISPLAY_LANGUAGE_ITALIAN ? recovery_text_italian : recovery_text_english;
}
static int display_language_set(struct process *p,uint32_t language)
{
    if (!p || p->pid!=supervisor_desktop_pid()) return -EPERM;
    if (language!=CIUKI_DISPLAY_LANGUAGE_ENGLISH && language!=CIUKI_DISPLAY_LANGUAGE_ITALIAN) return -EINVAL;
    int old=__atomic_exchange_n(&recovery_language,(int)language,__ATOMIC_ACQ_REL);
    if (old!=(int)language) klog("[display] recovery_language language=%u",language);
    return 0;
}
/* fx-sessionr3: host display harnesses link neither the console nor every
 * presenter; the orphan proof then fails closed. */
#pragma weak console_text_neutral
/* fx-chromerec Part 9 (review r6 finding 2): the console repaints nothing
 * while the desktop holds its grant (console.c repaint/console_service
 * return while display_owned, grants.c), and the text steps of the held
 * session and of the ladder run with that grant held. console_write keeps
 * the history copy; console_text_neutral writes every cell of the notice
 * into the text buffer and reads it back, independent of display_owned.
 * Mode 3 is in force either way: the read-back result is logged and the
 * record stays TEXT. */
static int recovery_text_notice(unsigned state)
{
    const char *notice=recovery_text(fullscreen_display);
    console_write(notice,strlen(notice));
    int shown=console_text_neutral ? console_text_neutral(notice) : -EIO;
    klog("[display] recovery step=neutral-proof mode=3 state=%u result=%d",state,shown);
    return shown;
}
/* fx-chromerec Part 8: a retained owner whose return failed after it took
 * its VGA ports back (unichrome reacquires its register leases before
 * EnterVT) still holds them; a video BIOS call would meet that owner and
 * quarantine the BIOS video family for the boot (biosvm.c claim_video). The
 * held session's text step and firmware return then do not run. */
#pragma weak biosvm_video_vga_free
static bool held_firmware_free(void)
{ return !biosvm_video_vga_free || biosvm_video_vga_free(); }
/* fx-chromerec Part 8 (review r5 finding 2, lead decision 2026-12-22): a
 * held DOS session whose engine cannot be proven idle no longer ends on a
 * frozen picture. Inside the switching transaction, the committed frame is
 * withdrawn (fbdev_session_withdraw), the firmware sets VGA text and the
 * ladder's notice is written; the record is TEXT with the abandon error.
 * fullscreen_display, the retained owner, its BOs, heap and authority, the
 * open change and the grant suspension stay untouched; the CPU never writes
 * the frame. The desktop stops drawing in TEXT and its F5 reaches the held
 * session's retry (display_syscall). A failed step keeps the caller's record
 * (BLOCKED at the latch), and replaces a TEXT record the screen no longer
 * shows with BLOCKED. */
static int held_session_text(int error)
{
    bool committed=fbdev_session_committed();
    held_steps++;
    /* fx-chromerec Part 10 (review r7 finding 2, lead decision 2026-12-22):
     * an owner that is not parked (its return entered the device, or it
     * kept its legacy leases) admits no firmware, and with its engine not
     * proven idle no CPU desktop either. Instead of a frozen picture the
     * recovery notice is drawn by the CPU into the committed frame on screen
     * (fbdev_session_notice: no BIOS, no register, no engine wait), the
     * record is BLOCKED so the desktop's F5 still reaches
     * held_session_retry, and the frame stays committed: no firmware switch
     * runs, so the screen never alternates. A successful return redraws the
     * desktop and records NORMAL. */
    if (committed && (!held_firmware_free() || !fbdev_firmware_admissible())) {
        int e=fbdev_session_notice(recovery_text(true));
        klog("[display] recovery step=frame-notice result=%d",e);
        bool fresh=e ? recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && !held_text_shown :
            !held_notice_shown || recovery.state!=CIUKI_DISPLAY_RECOVERY_BLOCKED;
        if (!e) held_notice_shown=true;
        /* A failed notice keeps the caller's record, and replaces a TEXT
         * record the screen no longer shows, as the text step does. */
        if (fresh) recovery_record(CIUKI_DISPLAY_RECOVERY_BLOCKED,previous.mode_id,error);
        return e;
    }
    int e=held_firmware_free() ? fbdev_session_withdraw() : -EBUSY;
    if (!e && committed) held_withdrawn=true;
    if (!e) e=biosvm_video_text();
    klog("[display] recovery step=vga-text result=%d",e);
    if (e) {
        /* An attempt since the last text step set another mode: its TEXT
         * record no longer describes the screen. */
        if (recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT && !held_text_shown)
            recovery_record(CIUKI_DISPLAY_RECOVERY_BLOCKED,previous.mode_id,error);
        return e;
    }
    held_text_ran=held_withdrawn=held_text_shown=true;
    held_notice_shown=false;   /* fx-chromerec Part 10: the text mode replaced the frame notice */
    /* The text mode replaced the desktop mode a rolled-back entry kept. */
    fullscreen_rollback=false;
    console_init_text();
    (void)recovery_text_notice(CIUKI_DISPLAY_RECOVERY_TEXT);
    recovery_record(CIUKI_DISPLAY_RECOVERY_TEXT,previous.mode_id,error);
    return 0;
}
/* The explicit retry of a held DOS session (the desktop's F5, recover_mode).
 * One refused while the record is BLOCKED or TEXT shows the text step again
 * when its attempt left another picture. */
static int held_session_retry(void)
{
    bool blocked=recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED || recovery.state==CIUKI_DISPLAY_RECOVERY_TEXT;
    fullscreen_abandon_failures=fullscreen_abandon_transients=0;
    unsigned steps=held_steps;
    int e=display_fullscreen_end();
    /* fx-chromerec Part 10: unless the attempt already showed its step. */
    if (e && blocked && !held_text_shown && held_steps==steps && retained_session_held()) {
        switching=true;
        (void)held_session_text(e);
        switching=false;
    }
    return e;
}
/* fx-chromerec Part 9 (review r6 finding 4): the watchdog's automatic retry
 * while the text step is on screen. Only the ordinary owner stop of the
 * retained lifetime (fbdev_session_abandon) runs: no firmware switch, no
 * return attempt, so the screen never alternates. A non-transient refusal
 * counts toward the existing latch; the text stays. Once the stop succeeds
 * nothing is retained, and display_fullscreen_end's single firmware switch
 * brings the desktop back (a contained session, as Part 5 chose after three
 * refused returns). Only an explicit F5 (held_session_retry) attempts the
 * retained return, one graphics flash per keypress. */
static int held_session_abandon_retry(void)
{
    if (switching) return -EBUSY;
    switching=true;
    fullscreen_return_retry=deadline_after_ms(1600);
    int abandoned=fbdev_session_abandon();
    if (abandoned) {
        bool transient=abandoned==-EBUSY || abandoned==-EAGAIN || abandoned==-EINTR;
        if (!transient && fullscreen_abandon_failures<FULLSCREEN_ABANDON_ATTEMPTS &&
            ++fullscreen_abandon_failures==FULLSCREEN_ABANDON_ATTEMPTS) {
            klog("[display] fullscreen_abandon policy=blocked-quarantine attempts=%u error=%d",
                 fullscreen_abandon_failures,abandoned);
            (void)bootlog_try_sync();
        }
        switching=false;
        return abandoned;
    }
    /* fx-chromerec Part 10 (review r7 finding 4): nothing is retained, but
     * the contained lifetime still holds a legacy VGA lease its teardown
     * could not give back: retry its stop before the firmware return, which
     * refuses while the lease is held. Logged when the result changes. */
    if (!fbdev_session_retained() && !held_firmware_free()) {
        static int contained_logged=1;
        int stopped=fbdev_contained_stop();
        if (stopped!=contained_logged) klog("[display] fullscreen_restore step=contained-stop result=%d",stopped);
        contained_logged=stopped;
    }
    switching=false;
    return display_fullscreen_end();
}
int display_recovery_query(struct ciuki_display_recovery *q)
{
    if (q->version!=CIUKI_DISPLAY_RECOVERY_VERSION || q->size!=sizeof(*q)) return -EINVAL;
    uint32_t f=irq_save(); *q=recovery; irq_restore(f); return 0;
}
static int recovery_reset(bool *admitted)
{
    const char *access=fbdev_display_reset_access();
    int e=access ? biosvm_video_reset(access,fbdev_change_reset_begin,admitted) : -EOPNOTSUPP;
    klog("[display] recovery step=hardware-reset result=%d",e);
    return e;
}
static int recover_mode(uint16_t mode,bool orphan);
int display_recover_for_present(struct process *p,uint16_t mode)
{
    if (!p || p->pid!=supervisor_desktop_pid() || !display_owner_or_return(p)) return -EPERM;
    return recover_mode(mode,false);
}
/* fx-sessionr3 (review finding 3, re-review B): the frame proof of an
 * orphaned lease's return, run inside the recovery transaction (the switch
 * and the framebuffer change are held, so no writer runs between the fill
 * and the read-back). The CPU fills the visible frame with zero and reads
 * back the first, middle and last pixel of every row. Zero is black only
 * in a direct-colour mode; a palette mode (8 bpp) and a banked mode (the
 * mapping is a RAM shadow its window task presents) prove nothing, nor
 * does a missing frame: the caller then takes the VGA text step, which
 * console_text_neutral proves cell by cell. */
static void (*neutral_proof_hook)(const struct fb_device *); /* host seam: between fill and read-back; NULL in the kernel */
static int neutral_frame_proof(void)
{
    const struct fb_device *d=fbdev_get();
    const char *why=!d->present || !d->mapped || !d->width || !d->height ? "no-frame" : d->windowed ? "banked-shadow" :
        (d->bpp!=15 && d->bpp!=16 && d->bpp!=24 && d->bpp!=32) ? "palette" : 0;
    int e=-EIO;
    if (!why) {
        unsigned bytes=(d->bpp+7u)/8u;
        size_t line=(size_t)d->width*bytes;
        for (uint32_t y=0;y<d->height;y++) {
            volatile uint8_t *row=d->mapped+(size_t)y*d->pitch;
            size_t x=0;
            if (!((uintptr_t)row&3)) for (;x+4<=line;x+=4) *(volatile uint32_t *)(row+x)=0;
            for (;x<line;x++) row[x]=0;
        }
        if (neutral_proof_hook) neutral_proof_hook(d);
        e=0;
        for (uint32_t y=0;y<d->height && !e;y++) {
            const volatile uint8_t *row=d->mapped+(size_t)y*d->pitch;
            const uint32_t xs[3]={0,d->width/2,d->width-1};
            for (unsigned k=0;k<3 && !e;k++) for (unsigned b=0;b<bytes;b++)
                if (row[(size_t)xs[k]*bytes+b]) { e=-EIO; why="read-back"; break; }
        }
    }
    klog("[display] recovery step=neutral-proof mode=%u bpp=%u result=%d%s%s",d->mode_id,d->bpp,e,
         why ? " reason=" : "",why ? why : "");
    return e;
}
/* fx-sessionr2, amended by fx-sessionr3: a present lease whose desktop has
 * exited (reaped, or no longer the supervisor's desktop) has no process to
 * return the display to. The kernel's revoke task runs the qualified
 * recovery ladder (provider stop, firmware mode, safe mode, VGA text) and
 * succeeds only once a neutral picture is proven inside the transaction: a
 * direct-colour graphics mode filled black and read back, or else VGA text
 * whose notice is written and read back cell by cell. One failed graphics
 * proof goes straight to the text step (re-review B: repeating a graphics
 * mode that cannot be proven kept the fence for ever). mode is the old
 * desktop's saved mode, or 0 when a later desktop is registered: then no
 * desktop mode is programmed (safe mode or text only). Only the lease
 * revoke calls it; any error keeps the lease and its fence. */
int display_return_orphaned(uint16_t mode) { return recover_mode(mode,true); }
/* The recovery ladder from the point of no return (provider stop, firmware
 * desktop mode, reset, safe modes, VGA text), with the switch and the
 * framebuffer change held. fx-kmod KM10.6: split from the admission so the
 * display hand-back of a module binding runs the same ladder. */
static int recover_ladder(uint16_t mode,bool orphan,bool reset_tried,unsigned *state_out)
{
    struct fb_device next;
    int e;
    if (render_console_provider) {
        e=render_console_provider->end();
        if (e && e!=-ENODEV) return e;
        render_console_provider->complete(!e);render_console_provider=0;
    }
    if (present_provider) {
        e=present_provider->end();
        klog("[display] recovery step=provider-stop result=%d",e);
        /* fx-q3front: -ENODEV, the provider abandoned the head (its restore
         * and its firmware restore failed, resources quarantined): it owns
         * no register any more, so the firmware/reset steps below run. */
        if (e==-ENODEV) { present_provider->complete(false); present_provider=0; e=0; }
        else if (e) return e; /* provider still owns registers */
        else { present_provider->complete(true); present_provider=0; }
    }
    e=biosvm_video_prepare();
    /* fx-sessionr3: mode 0 (an orphaned lease under a later desktop): no
     * desktop mode, straight to the safe ladder. */
    if (!e) e=mode ? apply(mode,&next) : -ENOENT;
    klog("[display] recovery step=firmware-desktop mode=%u result=%d",mode,e);
    if (e && !reset_tried && mode) {
        int reset=recovery_reset(NULL);
        if (!reset) {
            e=apply(mode,&next);
            klog("[display] recovery step=reset-desktop mode=%u result=%d",mode,e);
        }
    }
    unsigned state=CIUKI_DISPLAY_RECOVERY_NORMAL;
    int primary=e;
    /* fx-sessionr3: an orphaned return proves its picture before anything
     * else may draw; a graphics mode that cannot be proven goes to text. */
    bool unproven=false;
    if (!e && orphan && (e=neutral_frame_proof())) unproven=true;
    if (e && !unproven) {
        /* Bounded inventory: at most one mode per geometry/depth. Prefer
         * the deepest supported colour, then 640x480 before 800x600. */
        const unsigned depths[]={32,24,16,15,8};
        for (unsigned d=0;d<ARRAY_SIZE(depths) && e;d++) for (unsigned size=0;size<2 && e;size++) {
            for (unsigned i=0;i<g_boot.display.mode_count && i<ARRAY_SIZE(g_boot.display.modes);i++) {
                const struct ciuki_boot_display_mode *m=&g_boot.display.modes[i];
                if (m->width!=(size ? 800u : 640u) || m->height!=(size ? 600u : 480u) ||
                    m->bpp!=depths[d] || !m->linear || !listed(m->id) || m->id==mode) continue;
                e=apply(m->id,&next);
                klog("[display] recovery step=firmware-safe mode=%u depth=%u result=%d",m->id,m->bpp,e);
                break;
            }
        }
        if (!e) state=CIUKI_DISPLAY_RECOVERY_SAFE;
        if (!e && orphan && (e=neutral_frame_proof())) unproven=true;
    }
    /* An unproven frame is withdrawn before the firmware text step; if it
     * cannot be, nothing else is tried and the fence stays. */
    int withdrawn=e && unproven ? fbdev_change_withdraw() : 0;
    if (withdrawn) e=withdrawn;
    if (e && !withdrawn) {
        e=biosvm_video_text();
        klog("[display] recovery step=vga-text result=%d",e);
        if (!e) {
            state=CIUKI_DISPLAY_RECOVERY_TEXT;
            console_init_text();
            if (orphan) {
                /* fx-sessionr3: no session behind this screen; the
                 * notice is the neutral picture, proven by read-back. */
                /* fx-sessionr3 H: English and Italian together. The
                 * kernel has no session language here (the session
                 * ended, its profile is closed) and must not read the
                 * machine settings from disk inside this transaction;
                 * the two supported UI languages fit on one screen.
                 * Latin-1 bytes (\xe8 = e grave), cp437 in text mode
                 * (recovery_text.h, fx-chromerec Part 10). */
                e=console_text_neutral ? console_text_neutral(recovery_text_orphan) : -EIO;
                klog("[display] recovery step=neutral-proof mode=3 state=%u result=%d",state,e);
            } else {
                (void)recovery_text_notice(state);
            }
        }
    }
    if (!e) {
        delegated_saved=false; awaiting_frame=awaiting_restored_frame=awaiting_native_frame=awaiting_present_frame=false;
        recovery_record(state,mode,primary); changed();
    }
    if (state_out) *state_out=state;
    return e;
}
static int recover_mode(uint16_t mode,bool orphan)
{
    if (retained_session_held()) return held_session_retry();
    if (switching || fullscreen_display || check_display || grants_display_busy()) return -EBUSY;
    switching=true;
    if (!orphan && !present_provider && fbdev_get()->present && fbdev_get()->mode_id==mode) {
        int retained=fbdev_accel_recover_live("device_hang");
        if (!retained || retained==-EBUSY || retained==-EAGAIN || retained==-EINTR) {
            switching=false;
            recovery_record(retained ? CIUKI_DISPLAY_RECOVERY_BLOCKED : CIUKI_DISPLAY_RECOVERY_NORMAL,mode,retained);
            return retained;
        }
        if (retained!=-EOPNOTSUPP && retained!=-ENODEV && retained!=-EALREADY && fbdev_cpu_ready()) {
            /* The common containment layer withdrew acceleration and kept
             * an idle-proven CPU front. No firmware operation is needed. */
            switching=false;recovery_record(CIUKI_DISPLAY_RECOVERY_SAFE,mode,retained);return 0;
        }
    }
    /* Admission waits for initialization, then stops and proves the writer
     * idle. A nontransient writer failure earns a qualified reset admission;
     * busy/preparing owners never lose their resources to recovery. */
    int e=change_begin_firmware(fbdev_change_recover_begin,true);
    bool reset_tried=false;
    if (e && e!=-EBUSY && e!=-EAGAIN && e!=-EINTR && e!=-ETIMEDOUT && !present_provider) {
        bool admitted=false;
        reset_tried=true; e=recovery_reset(&admitted);
        if (e && admitted) fbdev_change_end();
        if (e && fbdev_cpu_ready()) e=change_begin_firmware(fbdev_change_recover_begin,true);
    }
    if (e) {
        switching=false;
        if (recovery.state!=CIUKI_DISPLAY_RECOVERY_BLOCKED || recovery.error!=e)
            recovery_record(CIUKI_DISPLAY_RECOVERY_BLOCKED,mode,e);
        return e;
    }
    uint32_t request=requested_refresh; requested_refresh=0;
    e=recover_ladder(mode,orphan,reset_tried,0);
    requested_refresh=request;
    fbdev_change_end(); switching=false;
    if (e && (recovery.state!=CIUKI_DISPLAY_RECOVERY_BLOCKED || recovery.error!=e))
        recovery_record(CIUKI_DISPLAY_RECOVERY_BLOCKED,mode,e);
    return e;
}

/* ---- fx-r300 continuation 19, P2: the KMS scanout's hand-over and hand-back
 * (design f7-family-radeon-r300.md 21.30). Linux runs the fbdev mode from
 * its own helper: drm_fb_helper_lastclose -> restore_fbdev_mode_unlocked
 * (radeon_kms.c:636-639) when the KMS client leaves, without stealing the
 * display from an active master. Here every transaction that needs firmware
 * video begins through change_begin_firmware, which hands the scanout back
 * (ops stopped and mapping revoked by fbdev_change_begin, then the provider's
 * withdraw/release/unload/quiesce); its firmware commit is the provider's
 * aperture restore (frame_commit). Firmware-only operations that set no
 * mode (DPMS, panel sync, power-state save) are refused while attached: the
 * KMS front's CRTCs are the module's, and the accelerator's own dpms/power
 * serve them (display_monitor_power_native, fbdev_power_begin). */
static int change_begin_firmware(int (*begin)(void), bool mode_set)
{
    /* A hand-back whose firmware restore failed kept its change admitted
     * (the aperture blocks change_end): the next transaction continues it. */
    if (kms_returned) return mode_set ? 0 : -EBUSY;
    if (kms_attached && !mode_set) return -EBUSY;
    int e=begin();
    if (e || !kms_attached) return e;
    e=kms->handback(kms->ctx);
    kms_handbacks++;
    klog("[display] kms_handback provider=%s result=%d reattached=%u",kms->id,e,(unsigned)fbdev_native_attached());
    if (!e) { kms_attached=false; kms_returned=true; return 0; }
    if (!fbdev_native_attached()) { kms_attached=false; kms_latched=true; }
    return e;
}
static int frame_commit(const struct fb_device *next)
{
    if (!kms_returned) return fbdev_change_commit(next);
    int e=kms ? kms->restore(kms->ctx,next) : -ENODEV;
    klog("[display] kms_restore provider=%s mode=%u result=%d",kms ? kms->id : "none",next->mode_id,e);
    if (!e) kms_returned=false;
    return e;
}
static bool kms_ready(void)
{
    const struct fb_device *f=fbdev_get();
    return kms && kms->handover && !kms_attached && !kms_returned && !kms_latched && !switching && !fullscreen_display &&
        !check_display && !awaiting_frame && !present_provider && !monitor_asleep && !requested_refresh &&
        !grants_display_busy() && !(display_present_active && display_present_active()) &&
        f->present && listed(f->mode_id);
}
static void kms_poll(void)
{
    if (!kms_ready()) return;
    switching=true;
    struct fb_device firmware=*fbdev_get();
    bool owed=false;
    int e=fbdev_change_begin(), recovered=0;
    if (!e) {
        e=kms->handover(kms->ctx,&firmware,&owed);
        if (!e) { kms_attached=true; kms_firmware_frame=firmware; kms_failures=0; kms_handovers++; changed(); }
        else {
            /* The provider undid its steps; give the firmware frame back. */
            if (owed) {
                kms_returned=true;
                uint32_t wanted=requested_refresh; requested_refresh=current_refresh_request;
                struct fb_device restored;
                recovered=apply(firmware.mode_id,&restored);
                requested_refresh=wanted;
            } else if (!fbdev_get()->present) recovered=fbdev_change_commit(&firmware);
            fbdev_change_end();
            if (!recovered) changed();
            if (++kms_failures>=DISPLAY_KMS_FAILURE_LIMIT) kms_latched=true;
        }
    }
    switching=false;
    klog("[display] kms_handover provider=%s mode=%u result=%d firmware_owed=%u recovered=%d failures=%u latched=%u handovers=%u handbacks=%u",
         kms->id,firmware.mode_id,e,(unsigned)owed,recovered,kms_failures,(unsigned)kms_latched,kms_handovers,kms_handbacks);
}
bool display_kms_attached(void) { return kms_attached; }
unsigned display_kms_references(uint32_t lo, uint32_t hi)
{
    if (!kms) return 0;
    const void *slots[]={kms,kms->ctx,(const void *)kms->handover,(const void *)kms->handback,
                         (const void *)kms->restore,kms->id,(const void *)kms->release,
                         (const void *)kms->mode_valid,(const void *)kms->mode,
                         (const void *)kms->query,(const void *)kms->refresh,(const void *)kms->set,
                         (const void *)kms->blank,(const void *)kms->firmware_begin,
                         (const void *)kms->firmware_end,(const void *)kms->poll};   /* c23 */
    unsigned n=0;
    for (unsigned i=0;i<sizeof(slots)/sizeof(slots[0]);i++) {
        uint32_t a=(uint32_t)(uintptr_t)slots[i];
        if (slots[i] && a>=lo && a<hi) n++;
    }
    return n;
}

/* ---- fx-kmod K1: the display hand-back of a module binding (KM10.6) ----
 * The display class (drivers/fbdev.c) calls query, admit, run and end for one
 * binding. query refuses with a static label and has no side effect. admit
 * is the recovery admission (fbdev_change_recover_begin): a transient refusal
 * leaves nothing changed and records no recovery state (recover_mode records
 * its refusals as BLOCKED; a refused hand-back must leave no trace). run is
 * the ladder from the point of no return, the one recover_mode runs; the
 * outcome is NORMAL, SAFE, TEXT or BLOCKED. end releases the transaction. */
static bool handback_admitted;
static uint16_t handback_mode;
static uint32_t handback_request;
const char *display_handback_query(void)
{
    if (fullscreen_display || present_provider || grants_display_busy()) return "busy_fullscreen";
    if (check_display) return "busy_selftest";
    if (switching || requested_refresh) return "busy_change";
    return 0;
}
int display_handback_admit(void)
{
    int retired=render_console_retire();
    if (retired) return retired;
    if (switching || fullscreen_display || check_display || present_provider || grants_display_busy()) return -EBUSY;
    switching=true;
    /* The stop may unregister the provider. Preserve its firmware ID
     * before then: the published console ID belongs to the KMS inventory. */
    handback_mode=kms_inventory() ? kms->firmware_mode : fbdev_get()->mode_id;
    /* fx-m64true: a native desktop's module is going; the ladder sets the
     * firmware mode the native set replaced (apply leaves it first). */
    if (native_provider) handback_mode=native_base;
    handback_admitted=false;
    int e=change_begin_firmware(fbdev_change_recover_begin,true);
    if (!e) { handback_admitted=true; return 0; }
    if (e==-EBUSY || e==-EAGAIN || e==-EINTR || e==-ETIMEDOUT) { switching=false; return e; }
    return 1;   /* a settled non-transient stop failure: run takes the qualified reset */
}
void display_handback_run(struct display_handback *out)
{
    int e=0;
    bool reset_tried=false;
    unsigned state=CIUKI_DISPLAY_RECOVERY_BLOCKED;
    handback_request=requested_refresh; requested_refresh=0;
    if (!handback_admitted) {
        bool admitted=false;
        reset_tried=true; e=recovery_reset(&admitted);
        if (e && admitted) fbdev_change_end();
        if (e && fbdev_cpu_ready()) e=change_begin_firmware(fbdev_change_recover_begin,true);
        if (!e) handback_admitted=true;
    }
    if (handback_admitted) e=recover_ladder(handback_mode,false,reset_tried,&state);
    if (e) {
        state=CIUKI_DISPLAY_RECOVERY_BLOCKED;
        if (recovery.state!=CIUKI_DISPLAY_RECOVERY_BLOCKED || recovery.error!=e)
            recovery_record(CIUKI_DISPLAY_RECOVERY_BLOCKED,handback_mode,e);
    }
    out->result=e; out->state=state;
    out->mode=state==CIUKI_DISPLAY_RECOVERY_TEXT ? 3u : fbdev_get()->mode_id;
}
void display_handback_end(void)
{
    requested_refresh=handback_request; handback_request=0;
    fbdev_change_end(); switching=false; handback_admitted=false;
    changed();
}
unsigned display_slot_references(uint32_t lo, uint32_t hi)
{
    unsigned n=0;
    uint32_t a=(uint32_t)(uintptr_t)fullscreen_provider, b=(uint32_t)(uintptr_t)present_provider;
    if (fullscreen_provider && a>=lo && a<hi) n++;
    if (present_provider && b>=lo && b<hi) n++;
    uint32_t c=(uint32_t)(uintptr_t)render_console_provider;
    if (render_console_provider && c>=lo && c<hi) n++;
    uint32_t d=(uint32_t)(uintptr_t)native_provider;   /* fx-m64true */
    if (native_provider && d>=lo && d<hi) n++;
    return n+display_kms_references(lo,hi);
}
void display_unbind_clear(void)
{
    fullscreen_provider=0; present_provider=0; render_console_provider=0;
    kms=0;
    native_provider=native_cached=0; native_count=0; /* fx-m64true */
}

static bool recovery_retry_pending,recovery_retry_running;
static uint64_t recovery_retry_after;
static int recovery_retry(struct process *p)
{
    if (recovery_retry_running) return -EBUSY;
    int e=0;
    if (!recovery_retry_pending) {
        e=grants_display_suspend(true);
        if (e) return e;
        recovery_retry_pending=true;
    }
    recovery_retry_running=true;
    e=display_recover_for_present(p,(uint16_t)recovery.desktop_mode);
    if (!e) e=grants_display_suspend(false);
    if (!e) {
        recovery_retry_pending=false;
        if (recovery.state!=CIUKI_DISPLAY_RECOVERY_TEXT) display_present_returned();
    }
    recovery_retry_after=deadline_after_ms(1000);
    recovery_retry_running=false;
    return e;
}
static void recovery_poll(void)
{
    if (recovery_retry_pending && !recovery_retry_running && deadline_passed(recovery_retry_after)) {
        struct process *p=proc_find(supervisor_desktop_pid());
        if (p && grants_display_owner(p)) (void)recovery_retry(p);
    }
}

int display_set(struct process *p, uint16_t id)
{
    if (!p || p->pid != supervisor_desktop_pid() || !grants_display_owner(p)) return refuse(id,-EPERM);
    bool reclaimed=false;
    if (display_present_revoke_kernel) {
        int e=display_present_revoke_kernel();
        if (e<0) return refuse(id,e);
        reclaimed=e>0;
        if (reclaimed && id==fbdev_get()->mode_id && requested_refresh==current_refresh_request) return refuse(id,0);
        if (reclaimed && listed(id)) awaiting_frame=false; /* new set supersedes the return repaint */
    }
    int e=display_set_for_present(p,id,false);
    if (e && reclaimed && fbdev_get()->present) display_present_returned();
    return e;
}

static int display_set_refresh(struct process *p,uint16_t id,uint32_t rate)
{
    if(!p || p->pid!=supervisor_desktop_pid() || !grants_display_owner(p))return -EPERM;
    int retired=render_console_retire();
    if (retired) return retired;
    if(switching || requested_refresh || fullscreen_display || present_provider || check_display || awaiting_frame)return -EBUSY;
    if(rate && !kms_inventory()) {
        uint8_t timing[59];const struct ciuki_boot_display_mode *m=listed(id);
        if(!m || g_boot.display.vbe_version<0x300 || !(g_boot.flags&CBI_F_EDID_VALID) ||
            !vbe_timing_edid(g_boot.edid,m->width,m->height,rate,timing))return -EOPNOTSUPP;
    }
    requested_refresh=rate;
    int e=display_set(p,id);
    requested_refresh=0;
    return e;
}

/* G10: policy state is shared by native and Win32 clients. No firmware under
 * the IRQ guard; CONFIG/STATUS and real DPMS require the desktop authority. */
static struct ciuki_screen_control screen_policy = {
    .version=CIUKI_SCREEN_VERSION,.size=sizeof(struct ciuki_screen_control),
    .timeout=600,.saver=1
};
/* fx-idlework2: the saver's inhibition, also folded into /dev/session's
 * screen serial so the desktop learns when a full-screen owner ends. */
bool display_screen_inhibited(void)
{ return fullscreen_display || (display_present_active && display_present_active()); }
static void screen_inhibition_changed(void) { if (session_event_recheck) session_event_recheck(); }
static int screen_control(struct process *p, struct ciuki_screen_control *q)
{
    if (q->version!=CIUKI_SCREEN_VERSION || q->size!=sizeof(*q) ||
        (q->flags&~CIUKI_SCREEN_PERSIST)) return -EINVAL;
    bool trusted=security_device_system(p) && security_role(p)==CIUKI_SECURITY_ROLE_LOGON_UI;
    bool desktop=security_device_desktop(p) || trusted;
    if (!trusted && (!security_device_session(p) || (!desktop &&
        !security_same(p,proc_find(supervisor_desktop_pid()))))) return -EPERM;
    if ((q->action==CIUKI_SCREEN_CONFIG || q->action==CIUKI_SCREEN_STATUS) && !desktop) return -EPERM;
    uint32_t action=q->action;
    bool inhibited=display_screen_inhibited();
    if (action==0xf140 && inhibited) return -EBUSY;
    int32_t old=0;
    uint32_t irq=irq_save();
    switch (action) {
    case 0: break;
    case CIUKI_SCREEN_CONFIG:
        if (q->enabled>1 || q->saver>2 || q->timeout>INT32_MAX || q->monitor_seconds>INT32_MAX) goto invalid;
        screen_policy.enabled=q->enabled; screen_policy.timeout=q->timeout;
        screen_policy.saver=q->saver; screen_policy.monitor_seconds=q->monitor_seconds;
        break;
    case CIUKI_SCREEN_STATUS:
        if (q->value<0 || q->value>1) goto invalid;
        screen_policy.running=(uint32_t)q->value;
        /* Acknowledge persistence only for the revision the desktop read. */
        if (q->sequence==screen_policy.sequence) { screen_policy.flags=0; screen_policy.command=0; }
        break;
    case 15:
        if (q->value<0) goto invalid;
        screen_policy.timeout=(uint32_t)q->value; break;
    case 17: screen_policy.enabled=q->value!=0; break;
    case 97:
        old=(int32_t)screen_policy.running; screen_policy.running=q->value!=0; break;
    case 0xf140:
        if (q->value < -1 || q->value>2) goto invalid;
        screen_policy.command=action; screen_policy.argument=q->value; break;
    case 0xf170:
        if (q->value!=-1 && q->value!=1 && q->value!=2) goto invalid;
        screen_policy.command=action; screen_policy.argument=q->value; break;
    default: goto invalid;
    }
    bool revised=action && action!=CIUKI_SCREEN_STATUS;
    if (revised) {
        if (!++screen_policy.sequence) ++screen_policy.sequence;
        screen_policy.flags|=q->flags;
    }
    *q=screen_policy; q->value=old; q->inhibited=inhibited;
    irq_restore(irq);
    /* fx-idlework2: a program's SPI/SC_* request (or the desktop's own
     * configuration) wakes the desktop's /dev/session wait at once. */
    if (revised && session_event_signal) session_event_signal(SESSION_SCREEN);
    return 0;
invalid:
    irq_restore(irq); return -EINVAL;
}

static struct fb_device monitor_previous;
static int monitor_power_run(int state)
{
    if (state!=-1 && state!=1 && state!=2) return -EINVAL;
    if (kms_inventory()) {
        if (fullscreen_display || switching) return -EBUSY;
        struct display_binding_ref ref;
        if (!kms_enter(&ref)) return -EBUSY;
        int e=kms->blank(state!=-1);
        kms_leave(&ref);
        if (!e) monitor_asleep=state!=-1;
        return e;
    }
    if (fullscreen_display || check_display || awaiting_frame ||
        (display_present_active && display_present_active()) || (switching && !monitor_asleep)) return -EBUSY;
    if (state==-1 && !monitor_asleep) return 0;
    if (state!=-1 && monitor_asleep) return 0;
    int retired=render_console_retire();
    if (retired) return retired;
    /* fx-s3virge: a display driver ported from an X.Org DDX programs the
     * monitor power state with its own DPMS entry point, while it keeps the
     * mode (no firmware call, no mode transaction). `switching` still bars
     * other display transactions while the monitor sleeps. */
    if (monitor_native) {
        int woke=display_monitor_power_native(0);
        if (woke) return woke;
        monitor_native=false; monitor_asleep=false; switching=false;
        return 0;
    }
    if (!monitor_asleep && display_monitor_power_native) {
        int slept=display_monitor_power_native(state==1 ? 1 : 3);
        if (!slept) { monitor_native=true; monitor_asleep=true; switching=true; return 0; }
        /* fx-followups8 (fx-m64true review R4): -EBUSY is the driver's "not now" (a 2D operation or a change in
         * flight). On a natively set desktop it is the answer: no firmware DPMS may run there, and the caller
         * asks again after a back-off (the desktop's idle timer). Any other desktop still falls through to the
         * firmware DPMS on a refusal, as before the driver could say "busy". */
        if (slept==-EBUSY && native_provider) {
            klog("[display] monitor_power state=%d provider=native-desktop result=%d reason=busy",state,slept);
            return slept;
        }
        if (slept!=-EOPNOTSUPP && slept!=-EBUSY) return slept;
    }
    /* fx-m64true round 3 (review F3): a desktop mode the display driver set
     * itself is no mode the video BIOS knows (fx-q3vbe rule), so its DPMS
     * (VBE 4F10h, or a firmware-backed driver's) never runs on it: only
     * the driver's own (upstream ATIMach64SetDPMSMode: LCD_ON on a panel,
     * the CRTC sync disables), above. When that one cannot serve (no
     * engine, quarantined, a change or a 2D operation in flight) the
     * monitor stays on, as for a monitor without DPMS; the desktop's next
     * idle period asks again. */
    if (!monitor_asleep && native_provider) {
        klog("[display] monitor_power state=%d provider=native-desktop result=%d reason=no_firmware_dpms",state,-EOPNOTSUPP);
        return -EOPNOTSUPP;
    }
    int e=biosvm_video_prepare();
    if (e) return e;
    if (!monitor_asleep) {
        monitor_previous=*fbdev_get();
        e=grants_display_suspend(true);
        if (e) return e;
        e=change_begin_firmware(fbdev_change_begin,false);
        if (e) { (void)grants_display_suspend(false); return e; }
        switching=true;
    }
    const struct display_driver *driver=display_driver_bound();
    e=driver && driver->dpms ? driver->dpms(&monitor_previous,state==-1?0:state==1?1:3) :
        biosvm_video_dpms(state==-1 ? 0 : state==1 ? 1 : 4);
    if (!e && state!=-1) { monitor_asleep=true; return 0; }
    /* Never discard the suspended transaction on a failed wake: input can
     * retry it. Failed entry restores the on state before resuming drawing. */
    if (e && monitor_asleep) return e;
    if (e && e!=-EOPNOTSUPP) {
        int rollback=driver && driver->dpms ? driver->dpms(&monitor_previous,0) : biosvm_video_dpms(0);
        if(rollback){monitor_asleep=true;return rollback;}
    }
    int restored=fbdev_change_commit(&monitor_previous);
    if (restored) { monitor_asleep=true; return restored; }
    monitor_asleep=false; switching=false;
    fbdev_change_end(); (void)grants_display_suspend(false); changed();
    return e;
}
/* fx-panelbios: tell the video BIOS about a panel the boot had to light by
 * its register (display_panel_bios_stale; T23 boots 77-78), once the firmware
 * broker runs and before the 2D activation (init.c). A firmware display
 * transaction on the unchanged mode, as monitor_power_run's: the change
 * stops any accelerator and revokes the scanout, the BIOS call runs under
 * the broker's VGA leases, the same layout is committed back. Nothing runs
 * on a healthy boot; a failure leaves the boot's register light standing
 * and is recorded.
 *
 * fx-panelbios round 2: the success record is written only when the BIOS
 * transaction completed and the scanout came back. A 4F14h call that did
 * not complete (biosvm_video_panel_sync's transport error) is recorded as
 * a failure. A commit that cannot give the layout back leaves no
 * framebuffer: that is an operational display failure, answered by the
 * qualified recovery ladder every other display transaction ends in
 * (recover_mode: firmware desktop mode, hardware reset, safe modes, the VGA
 * text console with its notice), bounded and recorded there
 * ([display] recovery ...) and here. */
void display_panel_boot_sync(void)
{
    if (g_boot.panel_source!=CBI_PANEL_SAVAGE || !display_panel_bios_stale()) return;
    struct ciuki_panel_fix fix;
    memset(&fix,0,sizeof(fix));
    const struct fb_device *f=fbdev_get();
    int e=0,restored=0;
    if (!f->present || f->windowed || !listed(f->mode_id)) e=-ENODEV;
    else if (grants_display_pid() || check_display || switching || fullscreen_display || present_provider ||
        awaiting_frame || monitor_asleep) e=-EBUSY;
    if (!e) e=biosvm_video_prepare();
    if (!e) {
        struct fb_device layout=*f;
        e=change_begin_firmware(fbdev_change_begin,false);
        if (!e) {
            switching=true;
            e=biosvm_video_panel_sync(true,&fix);
            restored=fbdev_change_commit(&layout);
            switching=false;
            fbdev_change_end();
            if (!restored) changed();
            else {
                klog("[display] panel_power phase=boot-bios step=commit mode=%u error=%d",layout.mode_id,restored);
                int recovered=recover_mode(layout.mode_id,false);
                klog("[display] panel_power phase=boot-bios step=recovery mode=%u state=%u result=%d",
                    layout.mode_id,recovery.state,recovered);
            }
        }
    }
    if (!e && !restored) display_panel_record("boot-bios",&fix);
    else if (e) klog("[display] panel_power phase=boot-bios method=%s error=%d reason=%s",
        fix.method==CIUKI_PANEL_METHOD_NONE ? "register" : ciuki_panel_method_name(fix.method),e,
        fix.transport_error ? "transport" : "broker");
}
static int monitor_power(struct process *p,int state)
{
    if(!p || p->pid!=supervisor_desktop_pid() || !grants_display_owner(p))return -EPERM;
    return monitor_power_run(state);
}
static bool power_display_saved, power_video_valid;
static bool power_render_console;
static bool power_native_retained;
/* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.11, L.7.3 P1-P5):
 * the cycle runs inside fbdev's power transaction (the bound accelerator's
 * accel_ops.power), the mode, framebuffer claim and generation kept, so a
 * DRI1 client of the accelerator's family stays open across it. */
static bool power_kept,power_kms;
static struct fb_device power_display;
static uint32_t power_refresh_request;
/* The kept path: begin, the accelerator's suspend, the firmware's state
 * save. It needs the firmware's own state (the restore of the same mode
 * without a commit); without it (-EOPNOTSUPP) or on any failure the
 * accelerator is resumed and the transaction ended, and the caller takes
 * the stop path (P4). 0: suspended; 1: not taken; <0: refused. */
/* fx-r300 Continuation 20 (lead decision 3, follow Linux): while the KMS
 * scanout is attached the module owns the CRTCs, so the kept path is the
 * module's own power path alone, as radeon_suspend_kms/radeon_resume_kms
 * with drm_fb_helper_set_suspend are in Linux (ATI 6.14.6 KMS: LeaveVT and
 * EnterVT, which re-applies the desired modes on the same front). No
 * firmware state save or restore runs beside the module, and a suspend
 * that path refuses aborts the whole suspend instead of falling back to
 * the firmware stop path (which a live module forbids). */
static int power_suspend_kept(void)
{
    int e=fbdev_power_begin();
    if(kms_attached && e){
        klog("[display] power_kept phase=suspend kms=refused result=%d",e);
        return e==-EOPNOTSUPP || e==-ENODEV ? -EBUSY : e;
    }
    if(e==-EOPNOTSUPP || e==-ENODEV)return 1;
    if(e)return e;
    switching=true;
    e=fbdev_power_accel(false);
    if(!e && !kms_attached){
        const struct display_driver *driver=display_driver_bound();
        e=driver && driver->power ? driver->power(&power_display,false) : biosvm_video_power_state(false);
        if(e){int resumed=fbdev_power_accel(true);if(resumed)klog("[display] power_kept step=undo error=%d",resumed);}
    }
    if(e){switching=false;fbdev_power_end();}
    klog("[display] power_kept phase=suspend result=%d kms=%u",e,(unsigned)kms_attached);
    if(e && kms_attached)return e>0 ? -EIO : e;   /* decision 3: the module refused, the suspend aborts */
    if(e==-EOPNOTSUPP || e==-EBUSY)return 1;   /* no firmware state, or the client cannot be kept */
    if(e)return e;
    power_kept=true;power_video_valid=true;power_display_saved=true;
    return 0;
}
static int power_suspend_native(void)
{
    const struct display_mode_provider *p = render_console_provider;
    if (!p || !p->suspend || !p->resume) return 1;
    if (grants_display_busy()) return -EBUSY;
    switching = true;
    int e = grants_display_suspend(true);
    if (e) { switching = false; return e; }
    power_display = *fbdev_get(); power_refresh_request = current_refresh_request;
    e = fbdev_change_begin();
    if (e) { switching = false; (void)grants_display_suspend(false); return e; }
    e = p->suspend();
    if (!e) {
        power_native_retained = true; power_display_saved = true;
        return 0;
    }
    if (e != -EIO) {
        struct fb_device restored;
        int r = p->resume(&restored);
        if (!r) r = fbdev_change_commit(&restored);
        if (r) e = r;
    }
    switching = false; fbdev_change_end();
    if (fbdev_get()->present) (void)grants_display_suspend(false);
    else if (power_devices_resume_failed) power_devices_resume_failed();
    changed();
    if (fbdev_get()->present && grants_display_pid()) {
        awaiting_frame=awaiting_restored_frame=awaiting_native_frame=true;
        awaiting_present_frame=false;fullscreen_return_timed=false;
        frame_deadline=deadline_after_ms(10000);
    }
    return e;
}
int display_power_suspend(void)
{
    if(monitor_asleep){int e=monitor_power_run(-1);if(e)return e;}
    if(switching || fullscreen_display || present_provider || check_display || awaiting_frame || power_display_saved)return -EBUSY;
    int native = power_suspend_native();
    if (native <= 0) return native;
    bool native_console=render_console_provider!=0;
    int retired=render_console_retire();
    if (retired) return retired;
    int e=biosvm_video_prepare();if(e)return e;
    e=grants_display_suspend(true);if(e)return e;
    power_display=*fbdev_get();power_refresh_request=current_refresh_request;
    if (kms_inventory()) {
        switching=true;
        e=kms_firmware_guarded(true,false);
        if (e) { switching=false;(void)grants_display_suspend(false);return e; }
        power_kms=power_display_saved=true;
        return 0;
    }
    /* fx-m64true: a native desktop is never kept by the firmware's state
     * save: LeaveVT gives the BIOS its mode first, the resume sets it again. */
    power_native_desktop=native_provider!=0;
    e=power_native_desktop ? 1 : power_suspend_kept();
    if(e<=0){if(e)(void)grants_display_suspend(false);else power_render_console=native_console;return e;}
    e=change_begin_firmware(fbdev_change_begin,false);if(e){(void)grants_display_suspend(false);return e;}
    switching=true;
    const struct display_driver *driver=display_driver_bound();
    e=native_leave();
    if(!e)e=driver && driver->power ? driver->power(&power_display,false) : biosvm_video_power_state(false);
    power_video_valid=!e;
    /* VBE state save is optional. A normalized mode/CRTC reprogram is a
     * supported fallback; an execution fault remains a hard refusal. */
    if(e && e!=-EOPNOTSUPP){
        struct fb_device again;
        /* fx-m64true: the native desktop left (or not): set it again. */
        int restored=power_native_desktop ? apply(power_display.mode_id,&again) :
            fbdev_change_commit(&power_display);
        power_native_desktop=false;
        if(restored && power_devices_resume_failed)power_devices_resume_failed();
        switching=false;fbdev_change_end();(void)grants_display_suspend(false);changed();
        return restored ? restored : e;
    }
    power_display_saved=true;power_render_console=native_console;return 0;
}
static int power_render_console_resume(int error)
{
    bool native_console=power_render_console;power_render_console=false;
    if (error || !native_console) return error;
    /* Cold native ownership: all clients and BOs were drained before
     * platform sleep. Recreate with exclusive POST and a fresh generation;
     * no published BO or token survives as if original PCI PM had run. */
    int e=display_render3d_adopt(fbdev_get()->generation);
    klog("[display] render_console phase=resume result=%d generation=%u",e,fbdev_get()->generation);
    return e && !fbdev_get()->present ? e : 0; /* clean refusal keeps software console */
}
static uint32_t power_resumes;
uint32_t display_power_resumes(void) { return __atomic_load_n(&power_resumes,__ATOMIC_ACQUIRE); }
int display_power_resume(void)
{
    __atomic_add_fetch(&power_resumes,1,__ATOMIC_RELEASE); /* fx-hlshell round 2: before any path below */
    if (power_kms) {
        int e=kms_firmware_guarded(false,true);
        power_kms=power_display_saved=false;
        switching=false;
        (void)grants_display_suspend(false);
        if (!e) changed();
        else if (power_devices_resume_failed) power_devices_resume_failed();
        return e;
    }
    if(!power_display_saved)return 0;
    if (power_native_retained) {
        struct fb_device restored;
        int e = render_console_provider->resume(&restored);
        if (!e) e = fbdev_change_commit(&restored);
        power_native_retained = false; power_display_saved = false; switching = false;
        fbdev_change_end();
        if (!e) (void)grants_display_suspend(false);
        else if (power_devices_resume_failed) power_devices_resume_failed();
        changed();
        if (!e && grants_display_pid()) {
            awaiting_frame=awaiting_restored_frame=awaiting_native_frame=true;
            awaiting_present_frame=false;fullscreen_return_timed=false;
            frame_deadline=deadline_after_ms(10000);
        }
        klog("[display] render_console phase=retained-resume result=%d generation=%u", e, fbdev_get()->generation);
        return e;
    }
    const struct display_driver *driver=display_driver_bound();
    if(power_kept){
        /* fx-legacydrm round 5 (L.11): the firmware restores the same mode
         * (P3: no commit, the generation kept), then the accelerator's resume
         * (2D state, its DRI1 module's resume paths). A firmware failure
         * leaves the transaction to the recovery of the mode. */
        /* Continuation 20: under KMS the module's resume (EnterVT) alone;
         * its failure drops the accelerator and the recovery of the mode
         * below hands the scanout back to the firmware. */
        bool module=kms_attached;
        int e=module ? 0 : driver && driver->power ? driver->power(&power_display,true) : biosvm_video_power_state(true);
        int a=e ? 0 : fbdev_power_accel(true);
        if(module && a)e=a;
        power_kept=false;power_display_saved=false;power_video_valid=false;switching=false;
        fbdev_power_end();(void)grants_display_suspend(false);
        klog("[display] power_kept phase=resume firmware=%d accel=%d",e,a);
        if(e){int recovered=recover_mode(power_display.mode_id,false);
            klog("[display] power_kept step=recovery mode=%u result=%d",power_display.mode_id,recovered);
            if(!recovered)e=0;}
        changed();return power_render_console_resume(e);
    }
    int e=power_video_valid ? (driver && driver->power ? driver->power(&power_display,true) : biosvm_video_power_state(true)) : -EOPNOTSUPP;
    /* fx-m64true: the firmware's state is its own mode; the native desktop
     * is set again (apply: native set, else its firmware fallback). */
    if(power_native_desktop)e=-EOPNOTSUPP; /* apply: native set, or the withdrawn mode's fallback */
    power_native_desktop=false;
    if(e){struct fb_device restored;uint32_t request=requested_refresh;requested_refresh=power_refresh_request;
        e=apply(power_display.mode_id,&restored);requested_refresh=request;}
    else e=fbdev_change_commit(&power_display);
    if(!e)fbdev_change_clear();
    power_display_saved=false;power_video_valid=false;switching=false;
    fbdev_change_end();(void)grants_display_suspend(false);changed();return power_render_console_resume(e);
}

int32_t display_syscall(struct trap_frame *tf)
{
    if (tf->edx || tf->esi || tf->edi || tf->ebp) return -EINVAL;
    if (tf->ebx==CIUKI_DISPLAY_RECOVERY_QUERY || tf->ebx==CIUKI_DISPLAY_RECOVERY_RETRY) {
        struct ciuki_display_recovery q;
        int e=copy_from_user(&q,tf->ecx,8);
        if (e) return e;
        e=display_recovery_query(&q);
        if (!e && tf->ebx==CIUKI_DISPLAY_RECOVERY_RETRY) {
            struct process *p=proc_current();
            if (!p || p->pid!=supervisor_desktop_pid() || !grants_display_owner(p)) return -EPERM;
            /* fx-chromerec Part 7 (review r4 finding 3): the desktop's F5 in
             * the TEXT/BLOCKED state (apps/desktop/input.c) first handles a
             * held DOS session whose VM no longer owns the display: its
             * present lease and the fullscreen suspension would refuse the
             * ordinary retry below (-EBUSY), so the explicit retry the
             * abandon policy promises could never run. */
            if (retained_session_held()) {
                /* fx-chromerec Part 8: a refused retry while BLOCKED/TEXT
                 * shows the text step again (held_session_retry). */
                e=held_session_retry();
                if (e) return e;
                q=recovery;
                return copy_to_user(tf->ecx,&q,sizeof(q));
            }
            if (display_present_active && display_present_active()) return -EBUSY;
            if (q.state!=CIUKI_DISPLAY_RECOVERY_NORMAL) {
                e=recovery_retry(p);
            }
            if (!e) q=recovery;
        }
        return e ? e : copy_to_user(tf->ecx,&q,sizeof(q));
    }
    /* fx-chromerec Part 10: the desktop's UI language for the recovery
     * screen (ECX: CIUKI_DISPLAY_LANGUAGE_*); the desktop process only. */
    if (tf->ebx==CIUKI_DISPLAY_LANGUAGE) return display_language_set(proc_current(),tf->ecx);
    if(tf->ebx==CIUKI_DISPLAY_MONITOR) {
        struct ciuki_monitor_info q;
        int e=copy_from_user(&q,tf->ecx,8);
        if(!e) e=display_monitor_query(&q);
        return e ? e : copy_to_user(tf->ecx,&q,sizeof(q));
    }
    if(tf->ebx==CIUKI_DISPLAY_SET_REFRESH) {
        struct ciuki_display_refresh q;
        int e=copy_from_user(&q,tf->ecx,24);
        if(e)return e;
        if(q.version!=CIUKI_MONITOR_VERSION || q.size!=sizeof(q) || q.mode_id>UINT16_MAX)return -EINVAL;
        return display_set_refresh(proc_current(),(uint16_t)q.mode_id,q.current_millihz);
    }
    if(tf->ebx==CIUKI_DISPLAY_REFRESH || tf->ebx==CIUKI_DISPLAY_REFRESH_REQUEST) {
        struct ciuki_display_refresh q;
        int e=copy_from_user(&q,tf->ecx,12);
        if(!e) e=display_refresh_query(&q);
        if(!e && tf->ebx==CIUKI_DISPLAY_REFRESH_REQUEST)
            q.current_millihz=q.mode_id==fbdev_get()->mode_id ? current_refresh_request : 0;
        return e ? e : copy_to_user(tf->ecx,&q,sizeof(q));
    }
    if (tf->ebx == CIUKI_DISPLAY_SCREEN) {
        struct ciuki_screen_control q;
        int e=copy_from_user(&q,tf->ecx,sizeof(q));
        if (!e) e=screen_control(proc_current(),&q);
        return e ? e : copy_to_user(tf->ecx,&q,sizeof(q));
    }
    if (tf->ebx == CIUKI_DISPLAY_DPMS) return monitor_power(proc_current(),(int32_t)tf->ecx);
    if (tf->ebx == CIUKI_DISPLAY_SET) {
        if (tf->ecx > UINT16_MAX) return -EINVAL;
        return display_set(proc_current(), (uint16_t)tf->ecx);
    }
    if (tf->ebx != CIUKI_DISPLAY_QUERY && tf->ebx != CIUKI_DISPLAY_REGISTRY_QUERY) return -EINVAL;
    struct ciuki_display_info out;
    /* Only the header is input. Bad size/version never reads/writes modes. */
    int e = copy_from_user(&out, tf->ecx, 8);
    if (e) return e;
    e = display_query(&out);
    if (!e && tf->ebx==CIUKI_DISPLAY_REGISTRY_QUERY && delegated_saved) {
        out.width=delegated_fb.width; out.height=delegated_fb.height;
        out.bpp=delegated_fb.bpp; out.pitch=delegated_fb.pitch;
        for (unsigned i=0;i<out.mode_count;i++) out.modes[i].current=out.modes[i].id==delegated_mode;
    }
    return e ? e : copy_to_user(tf->ecx, &out, sizeof(out));
}

/* Stable per-boot projection. ACPI changes capability filtering, never
 * these tuple IDs. Cache once so guest status polling is a bounded lookup. */
static struct dos_video_mode dos_mode_cache[DOS_VBE_DETECTED_COUNT];
static bool dos_mode_cache_ready;
const struct dos_video_mode *dos_video_firmware_mode(uint16_t number)
{
    static struct dos_video_mode modes[CBI_DISPLAY_MAX];
    if (!(g_boot.flags&CBI_F_VBE_CTRL_VALID)) return 0;
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++) {
        const struct ciuki_boot_display_mode *b=&g_boot.display.modes[i];
        if (b->id!=number) continue;
        modes[i]=(struct dos_video_mode){b->id,b->width,b->height,b->pitch,(uint8_t)b->bpp,0,b->id};
        return &modes[i];
    }
    return 0;
}
const struct dos_video_mode *dos_video_hardware_mode(uint16_t number)
{
    if (number<DOS_VBE_DETECTED_FIRST || number>=DOS_VBE_DETECTED_FIRST+DOS_VBE_DETECTED_COUNT) return 0;
    if (!dos_mode_cache_ready) {
        for (unsigned i=0;i<DOS_VBE_DETECTED_COUNT;i++)
            (void)dos_video_detected_mode(&g_boot.display,g_boot.vbe_mode,DOS_VBE_DETECTED_FIRST+i,&dos_mode_cache[i]);
        dos_mode_cache_ready=true;
    }
    const struct dos_video_mode *m=&dos_mode_cache[number-DOS_VBE_DETECTED_FIRST];
    return m->number==number ? m : 0;
}
int dos_video_hardware_available(uint16_t number)
{
    const struct dos_video_mode *mode=dos_video_firmware_mode(number);
    if (!mode) mode=dos_video_hardware_mode(number);
    if (!mode) return 0;
    struct ciuki_monitor_info m={.version=CIUKI_MONITOR_VERSION,.size=sizeof(m)};
    if (display_monitor_query(&m)) return 0;
    return ciuki_monitor_mode_allows(&m,mode->width,mode->height,
        mode->width==g_boot.fb_width && mode->height==g_boot.fb_height);
}
static unsigned fullscreen_bytes(const struct dos_video_mode *m)
{
    return m ? PAGE_ALIGN_UP((uint32_t)m->pitch*m->height) : 0;
}
/* A synthetic ID is never a physical BIOS number. Match the complete
 * tuple, including pitch; a VM-only colour depth stays windowed. */
static uint16_t fullscreen_firmware(uint16_t mode)
{
    const struct dos_video_mode *m=dos_video_mode(mode);
    if (!m) return mode<0x80 ? mode : 0;
    if (dos_video_firmware_mode(mode)) return mode;
    for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++) {
        const struct ciuki_boot_display_mode *b=&g_boot.display.modes[i];
        if (b->width==m->width && b->height==m->height && b->bpp==m->bpp && b->pitch==m->pitch) return b->id;
    }
    return 0;
}
static bool fullscreen_admitted(uint16_t mode)
{
    const struct dos_video_mode *tuple=dos_video_mode(mode);
    if (!tuple) return true;
    struct ciuki_monitor_info m={.version=CIUKI_MONITOR_VERSION,.size=sizeof(m)};
    if (display_monitor_query(&m)) return false;
    return ciuki_monitor_mode_allows(&m,tuple->width,tuple->height,
        tuple->width==g_boot.fb_width && tuple->height==g_boot.fb_height);
}
bool display_fullscreen_active(void) { return fullscreen_display || present_provider; }
/* q3vid: a DOS VM owns the screen (the fullscreen_display transaction), as
 * opposed to a Win32/native present lease set through a native mode
 * provider, which display_fullscreen_active() also reports. */
bool display_dos_fullscreen_active(void) { return fullscreen_display; }
bool display_monitor_asleep(void) { return monitor_asleep; }
bool display_fullscreen_supported(uint16_t mode)
{
    if (!dos_video_firmware_mode(mode) && mode>=DOS_VBE_DETECTED_FIRST && mode<DOS_VBE_DETECTED_FIRST+DOS_VBE_DETECTED_COUNT &&
        !dos_video_hardware_available(mode)) return false;
    if (dos_video_mode(mode)) return fullscreen_admitted(mode) && fullscreen_firmware(mode)!=0 && (fbdev_get()->present || fullscreen_display);
    const struct display_mode_provider *p=display_driver_modes(fbdev_get());
    return p && p->supported(fbdev_get(),mode);
}
int display_fullscreen_write(uint32_t offset,const void *data,uint32_t bytes)
{
    if (!fullscreen_display || switching) return -EIO;
    if (fullscreen_native) return fullscreen_provider->write(offset,data,bytes);
    if (fullscreen_banked) {
        if (!data || offset>fullscreen_lfb.bytes || bytes>fullscreen_lfb.bytes-offset) return -EINVAL;
        switching=true;
        int e=biosvm_video_fullscreen_write(offset,data,bytes);
        switching=false;
        return e;
    }
    if (!fullscreen_lfb.mapped) return -EIO;
    if (!data || offset>fullscreen_lfb.bytes || bytes>fullscreen_lfb.bytes-offset) return -EINVAL;
    const uint8_t *src=data;
    volatile uint8_t *dst=fullscreen_lfb.mapped+offset;
    uint32_t i=0;
    /* fx-swpresent: the DOS VBE shadow pages arrive page aligned; store
     * dwords, not one WC transaction per byte (Intel SDM Vol. 3A 12.3). */
    typedef uint32_t lfb_word __attribute__((may_alias));
    if (!(((uintptr_t)dst|(uintptr_t)src)&3u))
        for (;i+4<=bytes;i+=4) *(volatile uint32_t *)(dst+i)=*(const lfb_word *)(src+i);
    for (;i<bytes;i++) dst[i]=src[i];
    return 0;
}
int display_fullscreen_lfb(struct display_lfb *out)
{
    if (!out) return -EINVAL;
    memset(out,0,sizeof(*out));
    if (!fullscreen_display || switching) return -EOPNOTSUPP;
    if (fullscreen_native && fullscreen_provider && fullscreen_provider->lfb) return fullscreen_provider->lfb(out);
    if (!fullscreen_lfb.mapped && !fullscreen_banked) return -EOPNOTSUPP;
    *out=fullscreen_lfb;
    return 0;
}
/* fx-t30-dosvga: a native provider restores the desktop from its own
 * register list; the firmware provider with a BIOS mode set. The DOS VM
 * monitor grants the VGA ports directly only behind the latter. */
bool display_fullscreen_native(void) { return fullscreen_display && fullscreen_native; }
/* fx-t30-dosvga review 2: the bound display driver's id ("s3savage", ...),
 * so that the DOS VM monitor guards a chipset's extension registers only
 * where it knows them. Null without a bound driver. */
const char *display_fullscreen_driver_id(void)
{
    const struct display_driver *d=display_driver_bound();
    return d ? d->id : 0;
}
unsigned display_fullscreen_dac_bits(void)
{
    if (!fullscreen_display || switching) return 0;
    /* VBE mode setting restores six-bit precision (VBE 2.0, 4.2/4.11).
     * Native providers describe the precision their packed setup verifies. */
    return fullscreen_native && !fullscreen_provider->vbe ? fullscreen_provider->indexed_dac_bits : fullscreen_palette_bits;
}
static bool fullscreen_rgb_layout(const struct dos_video_mode *m,const uint8_t info[256],unsigned masks)
{
    if (m->bpp==8) return true;
    unsigned r=m->bpp==15 ? 10 : m->bpp==16 ? 11 : 16;
    unsigned gb=m->bpp==16 ? 6 : m->bpp==15 ? 5 : 8;
    unsigned rb=m->bpp<=16 ? 5 : 8, gp=m->bpp<=16 ? 5 : 8;
    return info[masks]==rb && info[masks+1]==r && info[masks+2]==gb &&
        info[masks+3]==gp && info[masks+4]==rb && info[masks+5]==0 &&
        (m->bpp!=16 || !info[masks+6]);
}
static int fullscreen_map(uint16_t mode,const uint8_t info[256])
{
    const struct dos_video_mode *m=dos_video_mode(mode);
    unsigned attributes=(unsigned)info[0]|(unsigned)info[1]<<8;
    unsigned width=(unsigned)info[18]|(unsigned)info[19]<<8;
    unsigned height=(unsigned)info[20]|(unsigned)info[21]<<8;
    bool banked=!(attributes&0x80);
    unsigned pitch_at=!banked && g_boot.display.vbe_version>=0x300 ? 50 : 16;
    unsigned pitch=(unsigned)info[pitch_at]|(unsigned)info[pitch_at+1]<<8;
    uint32_t physical=(uint32_t)info[40]|(uint32_t)info[41]<<8|(uint32_t)info[42]<<16|(uint32_t)info[43]<<24;
    /* DOS uses the returned firmware tuple, independently of desktop LFB
     * admission. Banked clients retain RAM pages and copy-flush through the
     * broker; no device window or physical address is lent to the VM. */
    const struct resource *r=registry_get(previous.handle);
    if (!m || info[24]!=1 || info[25]!=m->bpp ||
        info[27]!=(m->bpp==8 ? 4 : 6) || width!=m->width || height!=m->height || pitch!=m->pitch)
        return -EOPNOTSUPP;
    if (banked) {
        unsigned gran=info[4]|(unsigned)info[5]<<8, win=info[6]|(unsigned)info[7]<<8;
        unsigned bank=(info[2]&5)==5 ? 0 : 1;
        unsigned segment=info[8+2*bank]|(unsigned)info[9+2*bank]<<8;
        unsigned start=segment<<4;
        if ((attributes&0x19)!=0x19 || (info[2+bank]&5)!=5 ||
            !gran || gran>win || win>64 || start<0xA0000 || start+win*1024>0xC0000)
            return -EOPNOTSUPP;
    } else if ((attributes&0x91)!=0x91 || (physical&(PAGE_SIZE-1)) ||
        (kms_fullscreen ? physical!=kms->firmware_base :
        physical!=previous.phys || !r || r->generation!=previous.generation || r->state!=RS_QUIESCING ||
        r->type!=RES_MMIO || r->start!=physical || r->end-r->start!=previous.size)) return -EOPNOTSUPP;
    if (!fullscreen_rgb_layout(m,info,!banked && g_boot.display.vbe_version>=0x300 ? 54 : 31)) return -EOPNOTSUPP;
    /* Extend only the stopped desktop's known framebuffer, using the
     * boot BIOS VRAM extent and a separate non-overlapping registry lease.
     * Reject RAM aliases and ownership conflicts (engine COB/cursor, etc.). */
    unsigned bytes=g_boot.display.vram_bytes;
    if (bytes>DOS_VBE_BYTES) bytes=DOS_VBE_BYTES;
    bytes&=~(PAGE_SIZE-1u);
    bool retained=fbdev_session_retained();
    if (!kms_fullscreen && retained && bytes>previous.size) {
        int admitted=fbdev_session_aperture(previous.phys+previous.size,bytes-previous.size);
        if (admitted<0) return admitted;
        if (!admitted || (unsigned)admitted>bytes-previous.size) return -EIO;
        bytes=previous.size+(unsigned)admitted;
    }
    if (banked) {
        if (bytes<fullscreen_bytes(m)) return -EOPNOTSUPP;
        int e=biosvm_video_fullscreen_write(0,NULL,fullscreen_bytes(m));
        if (e) return e;
        /* Metadata only: the VM retains RAM pages and copy-flushes VRAM.
         * No physical address or mapped bank aperture escapes the broker. */
        fullscreen_lfb=(struct display_lfb){0,bytes,pitch,m->width,m->height,m->bpp,0,NULL};
        fullscreen_banked=true;
        fullscreen_palette_bits=biosvm_video_dac_bits ? biosvm_video_dac_bits() : 6;
        return 0;
    }
    if (bytes<fullscreen_bytes(m) || (uint64_t)physical+bytes>UINT32_MAX) return -EOPNOTSUPP;
    for (unsigned i=0;i<g_boot.e820_count;i++) {
        const struct ciuki_e820 *ram=&g_boot.e820[i];
        if (ram->type==CBI_E820_RAM && ram->base<(uint64_t)physical+bytes && physical<ram->base+ram->length) return -EOPNOTSUPP;
    }
    if (kms_fullscreen && fullscreen_tail<0) {
        fullscreen_tail=registry_claim(RES_MMIO,physical,physical+bytes,"dos-vbe-kms",false);
        if (fullscreen_tail<0) return fullscreen_tail;
        fullscreen_tail_generation=registry_get(fullscreen_tail)->generation;
        if (registry_activate(fullscreen_tail,fullscreen_tail_generation)) return -EIO;
    } else if (!kms_fullscreen && !retained && bytes>previous.size && fullscreen_tail<0) {
        fullscreen_tail=registry_claim(RES_MMIO,physical+previous.size,physical+bytes,"dos-vbe-offscreen",false);
        if (fullscreen_tail>=0) {
            fullscreen_tail_generation=registry_get(fullscreen_tail)->generation;
            if (registry_activate(fullscreen_tail,fullscreen_tail_generation)) return -EIO;
        } else bytes=previous.size&~(PAGE_SIZE-1u);
    }
    if (bytes<fullscreen_bytes(m)) return -EOPNOTSUPP;
    volatile uint8_t *mapped=vmm_replace_framebuffer(fullscreen_window,DOS_VBE_BYTES,physical,bytes);
    if (!mapped) return -ENOMEM;
    uint32_t cache=0;
    if (!vmm_cache_alias_ok(physical,bytes,cache)) {
        cache=PTE_PCD|PTE_PWT;
        if (!vmm_cache_alias_ok(physical,bytes,cache)) {
            vmm_revoke_mmio((void *)mapped,DOS_VBE_BYTES);
            return -EIO;
        }
    }
    fullscreen_lfb=(struct display_lfb){physical,bytes,pitch,m->width,m->height,m->bpp,cache,mapped};
    /* fx-vesaddx: the VESA driver sets every mode with display memory
     * preserved (D15), so a guest's mode set is cleared here, as
     * fbdev_change_clear does for a desktop mode. In an indexed mode the
     * driver may have selected 8-bit DAC precision (VESASetMode, 4F08h). */
    typedef uint32_t lfb_clear __attribute__((may_alias));
    for (uint32_t i=0,frame=fullscreen_bytes(m);i+4<=frame;i+=4) *(volatile lfb_clear *)(mapped+i)=0;
    fullscreen_palette_bits=biosvm_video_dac_bits ? biosvm_video_dac_bits() : 6;
    return 0;
}
static int fullscreen_windowed(int error)
{
    if (!switching && !fullscreen_display && !fbdev_session_retained() && fullscreen_present_session) {
        if (display_present_session_end) (void)display_present_session_end(false);
        fullscreen_present_session=fullscreen_present_reserved=false;
    }
    /* Admission can race the last desktop repaint. The VM retries while
     * parked; a transient refusal is not a windowed continuation. */
    if (error==-EBUSY) return error;
    fullscreen_refusal=error;
    fullscreen_refusals++;
    klog("[display] fullscreen=0 continuation=windowed error=%d",error);
    return DISPLAY_FULLSCREEN_WINDOWED;
}
int display_fullscreen_begin(uint16_t mode)
{
    const struct dos_video_mode *tuple=dos_video_mode(mode);
    if (tuple && (!fullscreen_admitted(mode) || !fullscreen_firmware(mode)))
        return fullscreen_windowed(-EOPNOTSUPP);
    /* A VM can retain its enumeration across an ACPI _DDC update. Recheck
     * physical admission before touching the current desktop or firmware. */
    if (!dos_video_firmware_mode(mode) && mode>=DOS_VBE_DETECTED_FIRST && mode<DOS_VBE_DETECTED_FIRST+DOS_VBE_DETECTED_COUNT &&
        !dos_video_hardware_available(mode)) return fullscreen_windowed(-EOPNOTSUPP);
    bool reclaimed=false;
    if (!switching && !fullscreen_display && !present_provider && fbdev_session_capable() && display_present_session_begin) {
        int e=display_present_session_begin();
        if (e<0) return fullscreen_windowed(e);
        fullscreen_present_session=e>0;
        fullscreen_present_reserved=e==1;
        reclaimed=e>0;
    }
    if (!fullscreen_present_session && display_present_revoke_kernel) {
        int e=display_present_revoke_kernel();
        if (e<0) return fullscreen_windowed(e);
        reclaimed=e>0;
    }
    int logged=display_fullscreen_checkpoint("request",0);
    if (logged) return fullscreen_windowed(logged);
    struct process *desktop=proc_find(grants_display_pid());
    const char *why=0;
    if (!desktop) why="no-display-owner";
    else if (desktop->state>=PROC_STOPPING) why="desktop-stopping";
    else if (!grants_display_owner(desktop)) why="owner-without-writable-display";
    if (why) {
        klog("[display] fullscreen_refused reason=%s owner_pid=%u mode=%u",why,grants_display_pid(),mode);
        return fullscreen_windowed(-EPERM);
    }
    int retired=render_console_retire();
    if (retired) return fullscreen_windowed(retired);
    /* The grant suspend reserves admission and drains the last desktop
     * frame. An idle observation here would race the yielding preparation
     * and durable checkpoints below (fx-q3gl43, T23 img43). */
    if (switching || fullscreen_display || present_provider || (awaiting_frame && !reclaimed)) {
        klog("[display] fullscreen_refused reason=busy switching=%u active=%u awaiting_frame=%u presenting=%u",
            (unsigned)switching,(unsigned)fullscreen_display,(unsigned)awaiting_frame,(unsigned)grants_display_busy());
        return fullscreen_windowed(-EBUSY);
    }
    if (!fbdev_get()->present || (!kms_inventory() && !listed(fbdev_get()->mode_id))) {
        klog("[display] fullscreen_refused reason=unsupported present=%u mode_id=%u",
            (unsigned)fbdev_get()->present,(unsigned)fbdev_get()->mode_id);
        return fullscreen_windowed(-EOPNOTSUPP);
    }
    const struct display_mode_provider *provider=0;
    int binding=kms_inventory() || kms_attached || kms_returned ? 0 : display_driver_mode_bind(fbdev_get(),&provider);
    if (binding) return fullscreen_windowed(binding);
    if (tuple && (!provider || !provider->bios_modes)) provider=0; /* DOS VBE uses the real card BIOS, including S3 panels. */
    bool native = provider != 0;
    if (native) {
        int e = provider->prepare(fbdev_get(),mode);
        if (e==-EOPNOTSUPP) { provider=0; native=false; }
        else if (e) {
            klog("[display] fullscreen_refused reason=native-recovery-unavailable mode=%u error=%d",mode,e);
            display_fullscreen_checkpoint("refused",e);
            return fullscreen_windowed(e);
        }
    }
    if (dos_video_mode(mode) && !fullscreen_window) {
        fullscreen_window=vmm_reserve_mmio(DOS_VBE_BYTES);
        if (!fullscreen_window) return fullscreen_windowed(-ENOMEM);
    }
    if (display_worker_start()) return fullscreen_windowed(-ENOMEM);
    if (!native && mode>0x7F && !dos_video_mode(mode)) return fullscreen_windowed(-EOPNOTSUPP);
    switching=true;
    previous=*fbdev_get();previous_refresh=current_refresh_request;
    int e=native ? 0 : biosvm_video_prepare();
    if (e) { switching=false; return fullscreen_windowed(-EIO); }
    e=display_fullscreen_checkpoint("grant-suspend",0);
    if (e) { switching=false; return fullscreen_windowed(e); }
    e=fullscreen_present_reserved ? 0 : grants_display_suspend(true);
    if (e) { switching=false; return fullscreen_windowed(e); }
    e=display_fullscreen_checkpoint("desktop-revoke",0);
    if (e) { if (!fullscreen_present_reserved) grants_display_suspend(false); switching=false; return fullscreen_windowed(e); }
    e=kms_inventory() ? kms_firmware_guarded(true,false) : change_begin_firmware(fbdev_session_begin,true);
    if (e) {
        /* fx-war2fs: the pre-operation watermark alone looked like a
         * successful revoke. Commit the driver's precise refusal as well. */
        klog("[display] fullscreen_refused reason=desktop-revoke mode=%u error=%d",mode,e);
        (void)display_fullscreen_checkpoint("desktop-revoke",e);
        if (fbdev_session_retained()) {
            /* LeaveVT started, but firmware never entered. Keep the grant
             * excluded and roll the same generation back through EnterVT. */
            fullscreen_display=fullscreen_rollback=true;
            fullscreen_native=false;fullscreen_provider=NULL;
            fullscreen_return_failures=fullscreen_abandon_failures=fullscreen_abandon_transients=0;fullscreen_return_retry=g_ticks;
            switching=false;
            int restored=display_fullscreen_end();
            return restored ? restored : fullscreen_windowed(e);
        }
        if (!fullscreen_present_reserved) grants_display_suspend(false);
        switching=false;
        /* fx-accellost: the window resumes; a refused stop must not leave
         * the session unaccelerated (T23 74f361b1). The driver decides. */
        (void)fbdev_accel_recover("refused_stop");
        return fullscreen_windowed(e);
    }
    awaiting_frame=false; /* the DOS transfer now supersedes the returned lease's repaint */
    kms_fullscreen=kms_inventory();
    fullscreen_native=native;
    fullscreen_provider=provider;
    if(native)fullscreen_palette_bits=provider->indexed_dac_bits;
    fullscreen_return_budget=NATIVE_RETURN_MS;
    fullscreen_return_timed=false;
    if (native) {
        e=provider->begin(mode);
        if (e==-EOPNOTSUPP && !provider->end()) {
            provider->complete(true);
            fullscreen_provider=provider=0;
            fullscreen_native=native=false;
            e=0;
        }
    }
    if (!native) {
        uint8_t info[256];
        const struct dos_video_mode *packed=dos_video_mode(mode);
        uint16_t firmware=packed ? fullscreen_firmware(mode) : mode;
        /* fx-m64true: the video BIOS takes over from its own mode (LeaveVT). */
        e=native_leave();
        if (!e) e=biosvm_video_fullscreen_begin(firmware,info);
        if (!e && dos_video_mode(mode)) e=fullscreen_map(mode,info);
    }
    fullscreen_display=true; /* also brackets rollback of a partially set mode */
    fullscreen_rollback=false;
    fullscreen_return_failures=fullscreen_abandon_failures=fullscreen_abandon_transients=0;
    if (display_addin_display_event) display_addin_display_event(0,"dos"); /* fx-voodoo12: DOS full screen shows the VGA */
    screen_inhibition_changed();   /* fx-idlework2 */
    fullscreen_last_provider=native ? 1u : 2u;
    if (!e) fullscreen_refusal=0;
    switching=false;
    if (e) {
        if (native && e==-EOPNOTSUPP)
            klog("[display] fullscreen_refused reason=native-recovery-unavailable mode=%u",mode);
        int restored=display_fullscreen_end();
        return restored ? restored : fullscreen_windowed(e);
    }
    klog("[display] fullscreen=1 mode=%u desktop_mode=%u provider=%s",mode,previous.mode_id,native ? "native-driver" : "firmware-video");
    return 0;
}
static int fullscreen_mode_apply(uint16_t mode,const uint8_t crtc[59],bool force_bios)
{
    if (!fullscreen_display) return -EIO;
    if (switching) return -EBUSY;
    const struct dos_video_mode *m=dos_video_mode(mode);
    if (m && (!fullscreen_admitted(mode) || !fullscreen_firmware(mode))) return -EOPNOTSUPP;
    if (!dos_video_firmware_mode(mode) && mode>=DOS_VBE_DETECTED_FIRST && mode<DOS_VBE_DETECTED_FIRST+DOS_VBE_DETECTED_COUNT &&
        !dos_video_hardware_available(mode)) return -EOPNOTSUPP;
    if (m && !fullscreen_window) {
        fullscreen_window=vmm_reserve_mmio(DOS_VBE_BYTES);
        if (!fullscreen_window) return -ENOMEM;
    }
    switching=true;
    fullscreen_banked=false;
    if (fullscreen_lfb.mapped) {
        vmm_revoke_mmio((void *)fullscreen_lfb.mapped,fullscreen_lfb.bytes);
        memset(&fullscreen_lfb,0,sizeof(fullscreen_lfb));
    }
    int e=0;
    if (fullscreen_native && (((m || force_bios) && !fullscreen_provider->bios_modes) ||
        (fullscreen_provider->bios_modes && mode<0x100))) {
        e=fullscreen_provider->end();
        /* As in recover_ladder, -ENODEV abandons native ownership. The
         * firmware must restore/reprogram it before the guest can proceed
         * (in particular when KMS saved its graph after destructive POST). */
        if (!e || e==-ENODEV) {
            fullscreen_provider->complete(true);
            fullscreen_provider=0; fullscreen_native=false;
            uint8_t info[256];
            /* fx-m64true: the provider's end set the native desktop again. */
            e=native_leave();
            if (!e) e=biosvm_video_fullscreen_begin(m ? fullscreen_firmware(mode) : mode,info);
            if (!e && crtc) e=biosvm_video_fullscreen_timing(fullscreen_firmware(mode),crtc,info);
            if (!e && m) e=fullscreen_map(mode,info);
        }
    } else if (fullscreen_native) {
        e=crtc ? (fullscreen_provider->set_timing ? fullscreen_provider->set_timing(mode,crtc) : -EOPNOTSUPP) :
            fullscreen_provider->set_mode ? fullscreen_provider->set_mode(mode) : -EOPNOTSUPP;
    } else {
        uint8_t info[256];
        uint16_t firmware=m ? fullscreen_firmware(mode) : mode;
        e=biosvm_video_fullscreen_timing(firmware,crtc,info);
        if (!e && m) e=fullscreen_map(mode,info);
    }
    if(!e && fullscreen_native)fullscreen_palette_bits=fullscreen_provider->indexed_dac_bits;
    switching=false;
    klog("[display] fullscreen_mode mode=%u provider=%s result=%d",mode,
        fullscreen_native ? "native-driver" : "firmware-video",e);
    /* No restore here: the VM retains ownership through a retry or an
     * ordered fault return. previous and the suspended desktop are intact. */
    return e;
}
int display_fullscreen_vbe_mode(uint16_t mode,const uint8_t crtc[59])
{ return fullscreen_mode_apply(mode,crtc,false); }
int display_fullscreen_vbe_prepare(uint16_t mode)
{ return fullscreen_mode_apply(mode,NULL,true); }
int display_fullscreen_set_mode(uint16_t mode)
{ return display_fullscreen_vbe_mode(mode,NULL); }
/* All firmware pointers are private scratch. Translate only known tuple IDs
 * for queries; no physical register or arbitrary BIOS entry escapes. */
int display_fullscreen_vbe(struct biosvm_regs *r,void *data,unsigned bytes)
{
    if (!r || !fullscreen_display || (fullscreen_native && !fullscreen_provider->vbe) || switching) return -EOPNOTSUPP;
    struct biosvm_regs call=*r;
    unsigned ax=(uint16_t)call.eax;
    if (ax==0x4F01 || ax==0x4F0B) {
        uint16_t firmware=fullscreen_firmware((uint16_t)(ax==0x4F01 ? call.ecx : call.edx));
        if (!firmware) return -EOPNOTSUPP;
        if (ax==0x4F01) call.ecx=firmware; else call.edx=firmware;
    }
    switching=true;
    int e=fullscreen_native ? fullscreen_provider->vbe(&call,data,bytes) : biosvm_video_fullscreen_vbe(&call,data,bytes);
    switching=false;
    if (!e) {
        *r=call;
        if (ax==0x4F08 && (uint16_t)call.eax==0x004F) fullscreen_palette_bits=(call.ebx>>8)&255;
    }
    return e;
}
static bool fullscreen_tail_idle(int handle,gen_t generation)
{ (void)handle;(void)generation;return switching && !fullscreen_lfb.mapped; }
int display_fullscreen_end(void)
{
    if (!fullscreen_display) return 0;
    if (switching) return -EBUSY;
    switching=true;
    bool retained_return=fbdev_session_retained();   /* fx-chromerec Part 8 (review r5 finding 3) */
    /* fx-chromerec Part 9 (review r6 finding 4): a return that follows the
     * held session's text step (retained, or after a contained abandon)
     * ends its TEXT record. */
    bool held=held_text_ran || held_withdrawn;
    fullscreen_return_retry=deadline_after_ms(100u << (fullscreen_return_failures<4 ? fullscreen_return_failures : 4));
    fullscreen_banked=false;
    display_fullscreen_return_request();
    /* Logging failure must never prevent an already needed recovery. */
    display_fullscreen_checkpoint("desktop-restore",0);
    if (fullscreen_lfb.mapped) {
        vmm_revoke_mmio((void *)fullscreen_lfb.mapped,fullscreen_lfb.bytes);
        memset(&fullscreen_lfb,0,sizeof(fullscreen_lfb));
    }
    if (fullscreen_tail>=0) {
        if (registry_quiesce(fullscreen_tail,fullscreen_tail_generation,fullscreen_tail_idle) ||
            registry_release(fullscreen_tail,fullscreen_tail_generation)) {
            klog("[display] fullscreen_restore step=tail-release error=%d",-EIO);
            switching=false; return -EIO;
        }
        fullscreen_tail=-1;
    }
    uint8_t info[256]; struct fb_device next;
    if (kms_fullscreen) {
        int broker=biosvm_video_handoff_finish(kms->firmware_mode);
        int result=kms_firmware_guarded(false,!broker);
        kms_fullscreen=false;
        fullscreen_display=false;
        held_text_ran=held_withdrawn=held_text_shown=held_notice_shown=false;
        fullscreen_native=false;
        fullscreen_provider=0;
        grants_display_suspend(false);
        screen_inhibition_changed();
        if (!result) { changed(); awaiting_frame=true; awaiting_restored_frame=true; awaiting_native_frame=true;
            frame_deadline=deadline_after_ms(10000); }
        switching=false;
        fullscreen_recovering=false;
        return result;
    }
    int e, native_result=0, fallback_result=0;
    bool fallback=false;
    /* fx-q3lease item 6 (trial machine, DOS VBE 800x600 return frozen with
     * desktop-restore as the last durable record): one durable record
     * between the local releases above and the owner that restores the
     * desktop, so the next log names the step that did not finish. */
    display_fullscreen_checkpoint(fullscreen_native ? "native-restore" : "firmware-restore",0);
    /* fx-m64true: a native desktop returns through the BIOS's own mode
     * (the one its LeaveVT restored before the session) and its native set. */
    const struct display_native_desktop *native_desktop=fullscreen_native ? 0 : native_find(previous.mode_id);
    if (fullscreen_rollback || fbdev_session_committed()) {
        /* Firmware already returned and the new lease was committed. A
         * refused native remap retries that retained transaction only. */
        next=previous; e=0;
    } else if (held_text_ran || held_withdrawn) {
        /* fx-chromerec Part 8 (review r5 finding 2): the held session's text
         * step replaced the desktop mode, and the BIOS's full-screen
         * transaction ended with the first return (biosvm.c clears it; a
         * second biosvm_video_fullscreen_end is refused). The desktop mode is
         * set again with the ordinary firmware switch, as the ladder's apply()
         * does after its text step, and verified below. A withdrawn lease is
         * then restored unchanged by fbdev_session_resume (no new commit). */
        uint16_t firmware_id=native_former(previous.mode_id) ? native_base : previous.mode_id;
        if (!held_firmware_free()) e=-EBUSY;
        else {
            held_text_shown=false;
            e=biosvm_video_switch(firmware_id,info);
            if (!e) e=fbdev_mode_decode(firmware_id,info,&next);
        }
    } else if (fullscreen_native) {
        e=native_result=fullscreen_provider->end();
        next=previous; /* only remap the saved layout after native proof */
    } else if (native_desktop) {
        struct display_native_desktop wanted=*native_desktop;
        e=biosvm_video_fullscreen_end(native_base,info);
        if (!e) e=native_set(&wanted,&next,native_base);   /* round 3 (F6): the BIOS's mode is native_base */
        klog("[display] fullscreen_restore provider=native-desktop mode=%u base=%u result=%d",previous.mode_id,native_base,e);
    } else {
        /* A withdrawn native desktop: the BIOS's mode, then restore()'s
         * apply() to the fallback (the geometry check below fails). */
        bool former=native_former(previous.mode_id);
        uint16_t firmware_id=former ? native_base : previous.mode_id;
        e=biosvm_video_fullscreen_end(firmware_id,info);
        if (!e) e=fbdev_mode_decode(firmware_id,info,&next);
        /* Combined round (review VID-1): a broker timeout on the return
         * skips the reapply (it needs the same broker) and goes straight to
         * the restore() fallback, as fx-q3lease intended. */
        else if (!former && !kms_returned && !fbdev_session_retained() && e!=-V86_ETIMEDOUT && biosvm_video_fullscreen_reapply &&
                 !biosvm_video_fullscreen_reapply()) {
            /* fx-e500vid (Armada E500 boot 138): the entry's BIOS faulted
             * before any mode set or port write (INT 10h 4F00h refused
             * port 20E0h), the family was quarantined and the firmware
             * return failed with it; the old fallback asked the same BIOS
             * again and left the desktop with no frame (present failed,
             * errno 19, last DOS image frozen). The adapter still scans
             * out the desktop mode: commit it as the mode in force.
             * Round 2: also after writes the kernel could put back itself
             * (biosvm's register journal, replayed and read back). */
            klog("[display] fullscreen_restore provider=mode-in-force mode=%u firmware_result=%d",previous.mode_id,e);
            next=previous; e=0;
        }
    }
    /* Continuation 20: after a KMS hand-back the firmware restores the
     * frame the hand-over replaced (kms_firmware_frame), not the module's front. */
    const struct fb_device *expected=kms_returned ? &kms_firmware_frame : &previous;
    if (!e && (next.width!=expected->width || next.height!=expected->height ||
               next.pitch!=expected->pitch || next.bpp!=expected->bpp || next.phys!=expected->phys)) e=-EIO;
    /* fx-chromerec Part 9 (review r6 finding 4): a frame withdrawn for the
     * text step is restored unchanged for its retained owner; after a
     * contained abandon nothing is retained and a new frame is committed
     * (fbdev_change_commit releases the quiescing lease). */
    if (!e && !fullscreen_rollback && !fbdev_session_committed() && !(held_withdrawn && fbdev_session_retained()))
        e=frame_commit(&next);
    if (!e) e=fbdev_session_resume();
    if (e && fbdev_session_retained()) {
        if (fullscreen_return_failures<4) fullscreen_return_failures++;
        if (fullscreen_return_failures<FULLSCREEN_RETURN_ATTEMPTS) { switching=false; return e; }
        int abandoned=fbdev_session_abandon();
        if (abandoned) {
            bool transient=abandoned==-EBUSY || abandoned==-EAGAIN || abandoned==-EINTR;
            bool latched=!transient && fullscreen_abandon_failures<FULLSCREEN_ABANDON_ATTEMPTS &&
                ++fullscreen_abandon_failures==FULLSCREEN_ABANDON_ATTEMPTS;
            /* fx-chromerec Part 9 (review r6 finding 4): transient refusals
             * that persist (FULLSCREEN_ABANDON_ATTEMPTS in a row) stall the
             * session; it shows the text step too and keeps retrying. */
            if (transient && fullscreen_abandon_transients<FULLSCREEN_ABANDON_ATTEMPTS) fullscreen_abandon_transients++;
            bool stalled=transient && fullscreen_abandon_transients==FULLSCREEN_ABANDON_ATTEMPTS;
            /* fx-chromerec Part 8 (review r5 finding 2): the terminal policy
             * and every later failed attempt of a session already in its
             * text step show the recovery text console instead of a frozen
             * picture; BLOCKED is recorded only when that step fails. */
            int text=latched || stalled || held_text_ran ? held_session_text(abandoned) : 0;
            if (latched) {
                /* Unknown writers retain their authority and backing. Stop
                 * automatic retries, record the terminal policy durably, and
                 * permit an explicit return/recovery request to try again. */
                if (text) recovery_record(CIUKI_DISPLAY_RECOVERY_BLOCKED,previous.mode_id,abandoned);
                klog("[display] fullscreen_abandon policy=blocked-quarantine attempts=%u error=%d",
                     fullscreen_abandon_failures,abandoned);
                (void)bootlog_try_sync();
            }
            switching=false; return abandoned;
        }
        /* A committed, verified frame can now be drawn by the CPU. Earlier
         * firmware/layout failures instead take the ordinary restore ladder. */
        if (fbdev_get()->present) e=0;
    }
    /* fx-chromerec Part 10 (review r7 finding 4): after the held session's
     * text step, a legacy VGA lease still held (a contained abandon whose
     * teardown kept the leases it re-acquired) refuses every video BIOS
     * call: restore()'s mode switch would meet it in claim_video and
     * quarantine the BIOS video family for the boot (biosvm.c). The text
     * step stays on screen and the watchdog retries (display_watchdog_poll);
     * the desktop returns once the leases are free. */
    if (e && held && !held_firmware_free()) {
        if (e!=held_legacy_logged) klog("[display] fullscreen_restore step=held-text legacy=held result=%d",e);
        held_legacy_logged=e;
        switching=false; return e;
    }
    held_legacy_logged=0;
    /* Native end revokes its aliases/releases CPU access leases even after
     * readback failure. Never bypass a quarantined firmware/registry owner:
     * the mediated switch must acquire its own leases and validate the mode. */
    if (e) {
        fallback=true;
        fallback_result=restore();
        klog("[display] fullscreen_restore provider=%s primary_result=%d fallback_result=%d",
            fullscreen_native ? "native-driver" : "firmware-vga",e,fallback_result);
        e=fallback_result;
    }
    /* fx-e500vid round 2 (lead: no frozen screen in any failure case): with
     * every restore refused, the desktop keeps no frame and the adapter
     * keeps showing the DOS program's last picture while the desktop's
     * presents fail (errno 19). The desktop's own frame is committed again
     * instead, unverified: the frame buffer is the card's memory whatever
     * its mode, the accelerator's start checks the scanout before using
     * the engine (a mismatch leaves software rendering), and the desktop
     * runs and draws. The record names it so the log cannot pass it for a
     * verified restore. */
    bool unverified=false;
    if (e && !kms_returned) {
        int committed=frame_commit(&previous);
        klog("[display] fullscreen_restore provider=mode-in-force verified=0 mode=%u error=%d result=%d",
            previous.mode_id,e,committed);
        if (!committed) { unverified=true; e=0; }
    }
    if (fullscreen_native) fullscreen_provider->complete(!e && !unverified);
    fbdev_change_end();
    bool leased=fullscreen_present_session;
    int retire=0;
    if (!e && leased && display_present_session_end) {
        retire=display_present_session_end(true);
        if (retire<0) {
            (void)display_present_session_end(false);
            retire=1; /* the ordinary lease revoke completes outside switching */
        }
    }
    bool native=fullscreen_native;
    fullscreen_display=false;
    held_text_ran=held_withdrawn=held_text_shown=held_notice_shown=false;
    /* fx-chromerec Part 8 (review r5 finding 3): a completed retained
     * return ends the BLOCKED/TEXT record from its own result, before the
     * trailing lease revoke below can return an error (the desktop mirrors
     * the record and refuses mode changes while it is BLOCKED). */
    if (!e && !unverified && recovery.state!=CIUKI_DISPLAY_RECOVERY_NORMAL &&
        (retained_return || held || recovery.state==CIUKI_DISPLAY_RECOVERY_BLOCKED))
        recovery_record(CIUKI_DISPLAY_RECOVERY_NORMAL,previous.mode_id,0);
    fullscreen_rollback=false;fullscreen_return_failures=fullscreen_abandon_failures=fullscreen_abandon_transients=0;
    fullscreen_return_retry=0;
    screen_inhibition_changed();   /* fx-idlework2 */
    fullscreen_native=false;
    fullscreen_provider=0;
    if (!fullscreen_present_reserved) grants_display_suspend(false);
    fullscreen_present_session=fullscreen_present_reserved=false;
    if (native) {
        klog("[display] native_driver native_result=%d fallback_attempted=%u fallback_result=%d result=%d",
            native_result,(unsigned)fallback,fallback_result,e);
        klog("[display] native_driver lease_return_ms=%llu budget_ms=%u overrun=%u result=%d",
            g_ticks-fullscreen_return_tick,fullscreen_return_budget,
            (unsigned)(g_ticks-fullscreen_return_tick>fullscreen_return_budget),e);
    }
    if (!e && !leased) {
        /* This path is reached only after fbdev_change_begin revoked the
         * desktop. Preflight refusals never arm a repaint wait. Scanout is
         * verified; the first successful new-generation upload proves that
         * the desktop has resumed, even when its compositor uses strips. */
        changed(); awaiting_frame=true; awaiting_native_frame=native;
        awaiting_restored_frame=true;
        frame_deadline=deadline_after_ms(10000);
    }
    switching=false;
    if (!e && retire>0 && display_present_revoke_kernel) {
        int revoked=display_present_revoke_kernel();
        if (revoked<0) e=revoked;
    }
    log_mode(previous.mode_id,e);
    display_fullscreen_checkpoint("desktop-restored",e);
    fullscreen_recovering=false;
    return e;
}
