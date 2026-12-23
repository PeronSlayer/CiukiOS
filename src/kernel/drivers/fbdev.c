#include "video/pixel_diagnostic.h"
/* F1 LFB presenter and f1-23 quiesced runtime remapping.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/kpages.h>
#include <ciuki/boot_buffers.h>
/* Batch slice timing reads the TSC directly instead of including cpu.h, whose
 * P2V/irq_save macros collide with host harness stubs that include this file
 * (test_boot_modes); same unserialized P6 RDTSC as cpu.h. Lead fix 2026-10-23. */
static inline uint64_t fb_read_tsc(void)
{
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi) :: "memory");
    return ((uint64_t)hi << 32) | lo;
}
#include <ciuki/abi.h>
#include <ciuki/system_settings.h>
#include <ciuki/mm.h>
#include <ciuki/registry.h>
#include <ciuki/fbdev.h>
#include "video/display_session.h"
#include <ciuki/fbdev_native.h>
#include <ciuki/accel.h>
#include <ciuki/display_driver.h>
#include "video/runtime_marker.h"
#include <ciuki/swdib.h>
#include <ciuki/display_batch.h>
#include <ciuki/task.h>
/* fx-kmod K1 (docs/design/kernel-modules.md KM8-KM10): the display class of
 * the module loader. Every loader and display-service entry is weak, so the
 * host fixtures that link this file without them see only built-in drivers. */
#include <ciuki/kmod.h>
#include <ciuki/hangdiag.h>
#pragma weak hangdiag_display_reporter
uint32_t display_native_capacity(void);   /* fx-m64true: ciuki/display.h (core/display.c) */
#pragma weak display_native_capacity       /* absent in fbdev-only harnesses */
#pragma weak vmm_release_mmio              /* fx-m64true: window growth (host harnesses may lack it) */
#pragma weak kmod_bind
#pragma weak kmod_binding_commit
#pragma weak kmod_binding_reject
#pragma weak kmod_binding_module
#pragma weak kmod_class_register
#pragma weak kmod_unbind_commit_point
#pragma weak kmod_manifest
#pragma weak kmod_reason_name
#pragma weak kmod_worker_queue
#pragma weak kmod_unbind
#pragma weak display_attempt_marker
#pragma weak display_attempt_runtime
#pragma weak kmutex_lock_until
#pragma weak display_attempt_adopt
#pragma weak display_handback_query
#pragma weak display_driver_is_stub
#pragma weak display_driver_enter
#pragma weak display_driver_leave
#pragma weak display_driver_binding
#pragma weak display_driver_unbind
#pragma weak display_driver_stub_provider
#pragma weak display_driver_stub_exclude
#pragma weak display_driver_exclusions_clear
#pragma weak display_driver_commit
#pragma weak display_driver_slot_references
#pragma weak display_driver_verify_companion
#pragma weak display_driver_verify_bar
/* Without the video registry's module support (fixtures) every driver is built in. */
static bool fb_stub(const struct display_driver *d) { return display_driver_is_stub && display_driver_is_stub(d); }
static bool fb_enter(struct display_binding_ref *t)
{ *t = (struct display_binding_ref){0, 0}; return !display_driver_enter || display_driver_enter(t); }
static void fb_leave(const struct display_binding_ref *t) { if (display_driver_leave) display_driver_leave(t); }
#pragma weak display_handback_admit
#pragma weak display_handback_run
#pragma weak display_handback_end
#pragma weak display_slot_references
#pragma weak display_unbind_clear
/* fx-kmod K2: the 3D service's unbind (core/render3d_transport.c), the
 * module record reader and the task scanners (the probe-worker join), the
 * shared X server's and the Linux DRM adapter's slot scanners and clears. */
#pragma weak kmod_record_copy
#pragma weak task_references
#pragma weak task_stack_references
bool w32_render3d_unbind_busy(void) __attribute__((weak));
int w32_render3d_unbind(void) __attribute__((weak));
unsigned render3d_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned xddx_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned gpuhist_dri_owner_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned ciuki_agp_i81x_references(uint32_t lo, uint32_t hi) __attribute__((weak));   /* fx-intelops round 11 */
int xddx_unbind(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned linuxdrm_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned linuxdrm_kernel_references(uint32_t lo, uint32_t hi) __attribute__((weak));
unsigned linuxdrm_kernel_irq_references(uint32_t lo, uint32_t hi) __attribute__((weak));
void linuxdrm_ciuki_unbind_clear(void) __attribute__((weak));
void linuxdrm_kernel_unbind_clear(void) __attribute__((weak));
extern void console_framebuffer_revoke(void) __attribute__((weak));
extern void console_framebuffer_changed(const struct fb_device *) __attribute__((weak));
/* f2-92: the display grant's preemption point (grants.c), absent in
 * fixtures that run without the scheduler. */
extern void grants_display_yield(void) __attribute__((weak));

#include <ciuki/mtrr.h>
#include <ciuki/timing.h>
/* G14: the accelerated display probe is the ASD agent's display class. */
#include <ciuki/bootstat.h>
#pragma weak bootstat_begin
#pragma weak bootstat_end
static void accel_class_end(void) { if (bootstat_end) bootstat_end(BOOTSTAT_DISPLAY); }

static struct fb_device device;
static struct kmutex presenter;
static const struct accel_ops *acceleration;
static const struct display_driver *adapter;
static bool initialized, changing;
static bool kms_changing, kms_locked, kms_drawing, kms_view;
static bool kms_blocked, kms_firmware;
/* An outstanding native aperture keeps the mode transaction closed, even
 * if an unrelated caller tries change_end or a firmware video request.
 * No module address or callback is retained here. */
/* fx-r300 continuation 19 (P1, design f7-family-radeon-r300.md 21.30):
 * APERTURE_SCANOUT is a native publication attached as the display's frame
 * (fbdev_native_attach), outside any change; change_begin returns it to
 * HELD with the publication still live. */
static enum { APERTURE_NONE, APERTURE_HELD, APERTURE_STOPPING, APERTURE_STOPPED,
              APERTURE_FAILED, APERTURE_SCANOUT } aperture_phase;
static struct fbdev_aperture_lease aperture_lease;
/* A delegated native front never installs an unreserved console/device
 * pointer. Its only CPU mapping lives inside a synchronous provider call. */
static struct {
    enum { NATIVE_NONE, NATIVE_VALIDATING, NATIVE_LIVE, NATIVE_DRAINING } state;
    gen_t publication;
    struct fb_device frame;
    struct registry_mmio_view view;
    fbdev_native_provider_fn provider;
    int (*handback)(void *);
    void *ctx;
    bool busy;
} native_front;
/* A refused automatic handback can outlive publication withdrawal. Keep
 * its module reference and retry entry until the whole aperture returns. */
static struct {
    int (*fn)(void *);
    void *ctx;
    bool busy;
} native_return;
/* P1 (drm_fb_helper / radeonfb): the attached scanout. Direct: device.mapped
 * is fbdev's own alias of the pinned front through the aperture, with the
 * provider's applied cache type. Shadow (a BO the CPU cannot map, Linux
 * drm_fbdev_use_shadow_fb): device.mapped is kernel RAM and the damage union
 * (drm_fb_helper_damage) is copied into the front every 50 ms inside
 * fbdev_native_access (drm_fbdev_defio .delay = HZ / 20). The packed clip is
 * x1 | y1 << 16 | x2 << 32 | y2 << 48, updated by 64-bit compare-exchange:
 * the console adds its rows without the presenter. */
#define SCANOUT_CLIP_EMPTY 0x00000000ffffffffull
static struct {
    bool shadow;
    int applied;
    uint8_t *shadow_base;
    uint32_t shadow_phys, shadow_bytes;
    uint64_t rounds, copied_rows, refused;
} scanout;
/* cmpxchg8b needs the natural 8-byte alignment on this i686 target. */
static uint64_t scanout_clip __attribute__((aligned(8))) = SCANOUT_CLIP_EMPTY;
static void scanout_damage(uint32_t x1, uint32_t y1, uint32_t x2, uint32_t y2);
static int scanout_revoke(void);
static struct vfs *accel_vfs;
static bool accel_queued, accel_initializing;
static bool accel_blocked;
/* One reusable normal-priority thread owns marker I/O and initialization.
 * Synchronous serial trace must stay outside the 1-ms device-work budget. */
static struct task *accel_marker_task;
static struct task *native_activation_task;
static bool native_activation_self(void)
{ return native_activation_task && native_activation_task == g_current; }
static struct kwait accel_marker_wait;
static enum { ACCEL_MARKER_IDLE, ACCEL_MARKER_BEGIN, ACCEL_MARKER_INIT, ACCEL_MARKER_CLEAR, ACCEL_MARKER_STATUS,
              ACCEL_MARKER_RETIRE } accel_marker_request;
static void *change_window;
static uint32_t change_capacity;
static unsigned console_rows;
static unsigned drawing;
/* f2-92: a display-service engine request is between its submission and
 * its proven completion; it may have released the presenter lock between
 * 1 ms wait slices while keeping its `drawing` claim. Mode changes wait. */
static bool accel_inflight;
static bool render3d_preparing;
static bool render3d_mode_waiting;
/* fx-q3stab: a mode change waits (bounded) for the engine job in flight;
 * no new 3D job or preparation pin is admitted meanwhile. */
static bool render3d_draining;
#define FBDEV_INFLIGHT_BOUND_MS 500u
/* fx-revokebusy: a mode change waits (bounded) for the DRM client
 * transactions in flight (drivers/video/drm/drm.c drm_transactions), see
 * change_begin. The bound covers a client close's idle proof and its two
 * attempt END writes (disk, a storage barrier each: up to 703 ms per barrier
 * on the trial machine, boot 81); a transaction still in flight then is a
 * fault, not a wait. */
#define FBDEV_CLOSE_BOUND_MS 2000u
extern uint32_t drm_transactions(uint32_t *started) __attribute__((weak));
/* change_begin callers past their 3D job wait (fbdev_change_pending), and
 * the transaction a close wait timed out on (its started number), so the
 * retries of a change do not wait for it again. */
static uint32_t change_pending;
static uint32_t close_stuck_serial;
static bool close_stuck;
/* The task whose request or 3D job holds accel_inflight: a mode change asked
 * on that task (inside its own yield) is refused at once, never waited for. */
static struct task *inflight_owner;
/* fx-modeset round 3 (N1): the accelerator stop of a mode change's own
 * admission (change_admit, presenter held). Other stops keep mode_stop
 * clear; mode_stop_task also identifies recovery, power and batch stops
 * that hold the presenter and may retire media clients. */
static bool mode_stop;
static struct task *mode_stop_task;
/* Terminal power stop must survive a recovery stop's scheduler yield. */
static bool power_stopped;
static void changing_release(void) { changing=power_stopped; }
/* fx-gtad3d round 3 (item 3): every accelerator stop runs at the transaction
 * level. A stop busy-waits its hardware delays in steps with a kernel safe
 * point after each (hw_delay.h, f0-42 R1), so a stop on a task below a busy
 * program's threads ran only on the 100 ms starvation dispatch: the Savage
 * stop of a lease revoke by the display worker (P_NORMAL, 7) beside a game
 * decoding a movie at 10-11 took engine_us=8198715 for about 80 ms of work
 * (T23 boot 187; 14 other stops of that boot 78-194 ms). Windows 9x runs
 * such time-critical work with Time_Critical_Boost (Win95 DDK,
 * Adjust_Exec_Priority), as the full-screen DOS return does since fx-22
 * (dosvm_fullscreen.c boost_begin): the stopping task runs at
 * SCHED_BOOST_CAP, above every ordinary thread, below the audio producer
 * and device service, and gets its own level back when the stop returns.
 * Nested stops (a stop's own recovery) keep the outer raise. Host harnesses
 * without the scheduler leave the level as it is. */
#pragma weak task_set_base
struct stop_raise { struct task *t; enum task_prio prio; uint8_t configured; bool raised; };
static struct stop_raise stop_raise_begin(void)
{
    struct stop_raise r={g_current,P_NORMAL,0,false};
    if (task_set_base && r.t && r.t->prio!=P_DEVICE && r.t->configured_priority<SCHED_BOOST_CAP) {
        r.prio=r.t->prio; r.configured=r.t->configured_priority; r.raised=true;
        task_set_base(r.t,r.prio,SCHED_BOOST_CAP);
    }
    return r;
}
static void stop_raise_end(const struct stop_raise *r)
{
    if (r->raised) task_set_base(r->t,r->prio,r->configured);
}
static int accel_stop(const struct accel_ops *ops)
{
    struct stop_raise r=stop_raise_begin();
    int e=ops->stop(ops->ctx);
    stop_raise_end(&r);
    return e;
}
/* fx-t34-reboot: call 73 settles the acceleration attempts before the final
 * flush: no new 3D pin, and the one in progress is asked to cancel. */
static bool render3d_shutdown;
static const struct accel_ops *render3d_pin_acceleration;
static void (*render3d_cancel_prepare)(void);
static uint32_t video_cache_epoch;
/* fx-deskaccel round 3: the page CIUKI_ACCEL_FLIP shows (0: the visible
 * frame), the driver and generation that showed it. */
static uint32_t scanout_row, scanout_generation;
static const struct accel_ops *scanout_ops;
/* A failed display-start write may already have changed hardware. Keep
 * the last committed front and prove its restoration before VRAM reuse. */
static bool scanout_uncertain;
static struct display_batch *batch_owner;
static bool batch_cursor_shape;
/* fx-hltrain round 2: the two-colour shape the hardware cursor holds (valid
 * while batch_cursor_shape says a shape is loaded, for the same driver and
 * framebuffer generation). A request for the shape already loaded changes
 * nothing on the chip: no hide, no image upload, no show. The desktop sends
 * the lease holder's shape again whenever another of the program's windows
 * becomes the cursor's source (apps/desktop compositor.c lease_pointer_source:
 * the key holds the client), so the same arrow was hidden, loaded and shown
 * again each time (trial upd13h boot 128, the Half-Life launcher: hw_shapes=42
 * in 21 s). Windows 98: USER calls the display driver's SetCursor only when
 * the cursor changes (Microsoft Learn, SetCursor: "the cursor is set only if
 * the new cursor is different from the previous cursor; otherwise, the
 * function returns immediately",
 * https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcursor). */
static struct {
    const void *ops;
    uint32_t generation, mask[32], image[32], foreground, background, native_foreground, native_background;
} hw_cursor_loaded;
static uint64_t batch_slice_start;
static bool batch_recovery_active;
static struct task *batch_recovery_task;
static uint32_t batch_video_first, batch_video_end, batch_video_generation;
static uint32_t batch_video_epoch;
static const struct accel_ops *batch_video_ops;
static uint32_t offscreen_end(uint32_t *first);
static uint64_t full_count, full_bytes, full_total_us, full_last_us, full_max_us, full_log_tick;
enum { CONSOLE_BUSY = 1, PRESENT_BUSY = 2 };
/* fx-gamecursor2: the kernel's software pointer over a present lease
 * (implementation at the end of this file, after the flip state). */
static bool lsc_lease(uint32_t generation);
static void lsc_exclude(unsigned slot, unsigned x, unsigned y, unsigned w, unsigned h);
static void lsc_written(unsigned slot);
static void lsc_capture_patch(uint8_t *rows, uint32_t row_bytes, unsigned first, unsigned count);
static int lsc_request(const struct ciuki_accel_request *q, bool hardware);
static bool lsc_track(uint32_t generation, int32_t x, int32_t y, int *err);
static uint32_t lsc_native(uint32_t rgb);
static void lsc_forget(unsigned slot);
static void lsc_page_ready(unsigned slot);
static bool lsc_promote(void);
static bool live(void);
/* fx-hlcursor: the pointer during a parked 3D claim, and its evidence. */
static bool lsc_parked_claim(void);
/* fx-gldemo2: any 3D client's claim parked between its requests (the
 * desktop's pointer passes it too, not only a lease's). */
static bool render3d_claim_parked(void);
static void lsc_busy(uint32_t generation);
static void lsc_hw_same(uint32_t generation);
static void lsc_hw_count(const struct ciuki_accel_request *q, int err);
static void lsc_hw_tracked(uint32_t generation);
/* fx-hlmenu4 round 2: the lease's pointer requests kept during the
 * accelerator's start and applied when it is ready (implementation below). */
static bool lsc_enqueue(const struct ciuki_accel_request *q);
static bool lsc_enqueue_track(uint32_t generation, int32_t x, int32_t y);
static void lsc_queue_apply(void);
static int lsc_resend_check(const struct ciuki_accel_request *q);
/* fx-glqual: a pointer owed under a parked 3D claim, paid at the claim's
 * proven park or its release (implementation below). */
static void lsc_settle(bool released);
/* fx-legacydrm round 6 (lead decision R5-6; mesa-drm-port.md L.12.1): the
 * page a DRI1 module's page flip shows (Rage 128 r128_cce_dispatch_flip,
 * Radeon radeon_cp_dispatch_flip, i810 i810_dma_dispatch_flip): one of the
 * client's private planes, OFFSET bytes from the framebuffer's start, set by
 * the family inside its 3D section (fbdev_render3d_scanout). settled: the
 * engine executed that flip, so nothing the client queued writes the page
 * until its next flip. Screen reads and the lease's software pointer
 * (slot 2) follow it while it is live (this generation, this accelerator). */
static struct module_page_state {
    uint32_t generation, offset;
    const struct accel_ops *ops;
    bool settled;
} module_page;
static bool module_page_live(void);
/* The engine page's window (lsc_map): weak for the fixtures that link
 * fbdev without the MMIO window service; the kernel always has it. */
#pragma weak vmm_reserve_mmio
#pragma weak vmm_revoke_mmio

/* fx-accellost: accel_blocked set only because the bound driver's snapshot
 * reports a quarantine (the driver decides whether that is recoverable);
 * every other block is permanent for the boot. */
static bool quarantine_block;
/* Granted only after this bound driver's idle-proven bounded recovery.
 * Survives later mode changes; a different binding receives no exemption. */
static const struct display_driver *accel_recovered_2d;
/* fx-selftest2: what happened to the accelerator this boot (fbdev_selftest). */
static struct {
    uint32_t blocks, quarantine_latches, stop_failures, stop_refused, stop_unsafe, stop_abandoned;
    uint32_t stop_retried;   /* fx-q3exit round 2: refusals a later stop attempt settled */
    uint32_t recover_scheduled, recover_refused;
    int last_stop_error, last_recover_error;
    /* KM10.7 rule 1: copies, never the driver's pointers (the reason of a
     * module's recoverable()/recover() lives in its rodata). The last byte
     * stays 0, so a torn concurrent copy still reads as a string. */
    char recover_trigger[32], recover_why[32];
} evidence;
static void evidence_text(char *out, unsigned size, const char *in)
{
    unsigned i=0;
    if (in) for (; i+1<size && in[i]; i++) out[i]=in[i];
    if (in && in[i]) out[i ? i-1 : 0]='~';
    out[i]=0;
}
static void accel_block(void) { accel_blocked=true; quarantine_block=false; evidence.blocks++; }
/* ---- fx-kmod K1: module-bound display (KM8-KM10) ---- */
/* The keyed DM8 attempt a stub's load runs in (opened by the marker worker
 * before kmod_bind, closed by every path that ends the attempt). */
static bool stub_attempt_open;
static char stub_attempt_id[16];
static uint16_t stub_attempt_vendor, stub_attempt_device;
/* A separate common marker covers every family for its whole hardware
 * session, not just initialization. Copies survive a module's unload.
 * Flags change under presenter; I/O runs only in the marker/power task,
 * outside presenter and firmware mode transactions. */
static struct {
    bool owned, failed, stopped;
    char id[16];
    struct pci_func pci;
} runtime_marker;
static bool runtime_restart;
static int runtime_retire(void)
{
    if (!runtime_marker.owned || runtime_marker.failed || !runtime_marker.stopped) return 0;
    int e=display_attempt_runtime ? display_attempt_runtime(accel_vfs,runtime_marker.id,&runtime_marker.pci,true) : 0;
    if (!e) runtime_marker.owned=false;
    return e;
}
static void runtime_retire_schedule(void)
{
    if (runtime_marker.owned && !runtime_marker.failed && runtime_marker.stopped && accel_marker_task &&
        accel_marker_request==ACCEL_MARKER_IDLE) {
        accel_marker_request=ACCEL_MARKER_RETIRE;
        kwait_wake_all(&accel_marker_wait);
    }
}
static int runtime_begin(void)
{
    const struct pci_func *p=display_driver_owner();
    if (!display_attempt_runtime) return 0; /* isolated host renderer fixtures */
    if (!adapter || !p) return -ENODEV;
    int e=display_attempt_runtime(accel_vfs,adapter->id,p,false);
    if (!e) {
        bool same=runtime_marker.owned && !strncmp(runtime_marker.id,adapter->id,sizeof(runtime_marker.id)) &&
            runtime_marker.pci.vendor==p->vendor && runtime_marker.pci.device==p->device;
        if (!same) runtime_marker.failed=false;
        runtime_marker.owned=true; runtime_marker.stopped=false;
        evidence_text(runtime_marker.id,sizeof(runtime_marker.id),adapter->id);
        runtime_marker.pci=*p;
    }
    return e;
}
/* fx-kmod K2 (KM8 "a load-only attempt"): the class activation is switched
 * off (accel=0, Basic or None graphics, the accelerator disabled in the
 * hardware profile) but the stub's provider may still set this adapter's
 * modes, which are "independent of 2D policy/activation"
 * (display_driver.h). The marker worker then loads the module, probes and
 * commits, never asks eligible() or activates, and keeps the binding when
 * the provider sets modes. accel_load_only_reason is the registry's static
 * refusal label (shown as the software reason); load_only_released is the
 * stub whose load-only attempt released its module (no modes): it is not
 * loaded again for the same refusal this boot. */
static bool accel_load_only;
static const char *accel_load_only_reason;
static const struct display_driver *load_only_released;
/* KM10.6: set when a binding's hand-back is admitted: 2D stays blocked, reason
 * module_unloaded, until a new binding (display class `rebind`). */
static bool unbind_blocked;
/* The binding whose fence is running: change_admit's commit point record. */
static struct kmod_binding unbind_binding;
static bool unbind_commit_armed, unbind_live, class_registered;
static void stub_attempt_clear(void);
/* fx-accelrace (T23 86da3c02, 2026-11-14): a full-screen client that sets a
 * mode right after a lease revoke (Quake III: 1024x768 -> 640x480 twice)
 * removes the framebuffer while the marker worker runs this attempt. The
 * driver sees "framebuffer_absent"; that is a mode transaction in flight,
 * not a device failure, and must not block acceleration for the boot.
 * Windows 98 likewise re-enables the display driver after each mode set.
 * Clear this attempt's marker, release the queue and let fbdev_change_end
 * (or this call, when the change already ended) schedule a fresh attempt. */
static void presenter_unlock(void);
static bool accel_mode_transient(gen_t generation)
{
    kmutex_lock(&presenter);
    bool transient = changing || !device.present || device.generation != generation;
    presenter_unlock();
    return transient;
}
static void accel_defer(const char *stage, bool marker_written)
{
    /* No start ran: the runtime marker did not authorize any commands. */
    runtime_marker.stopped=true;
    (void)runtime_retire();
    if (marker_written && adapter->attempt_end) (void)adapter->attempt_end(accel_vfs);
    stub_attempt_clear();   /* a mode change in flight is no hang */
    kmutex_lock(&presenter);
    accel_initializing = false;
    presenter_unlock();
    accel_queued = false;
    accel_class_end();
    kmutex_lock(&presenter);
    bool settled = !changing && device.present && !acceleration;
    presenter_unlock();
    klog("[accel] attempt deferred stage=%s reason=mode_change settled=%u", stage, settled);
    if (settled && accel_vfs) fbdev_accel_schedule(accel_vfs);
}
/* fx-kstall: a hardware wait with the presenter held is a safe scheduling
 * boundary, not a publication boundary. Keep the mutex, drawing claims and
 * generation pins: another display user must block on this very mutex.
 * Lift only its one hold; nested locks and IRQ exclusion remain effective. */
void fbdev_hw_wait_point(void)
{
    bool own = g_current && presenter.owner == g_current && g_current->preempt_holds == 1;
    if (own) kpreempt_release();
    kpreempt_point();
    if (own) kpreempt_hold();
}
static void presenter_unlock(void)
{
    if (!accel_initializing && display_driver_refresh()) {
        /* A batch failure can block before quarantining. Its successful
         * stop proves safe access, never a healthy session for retirement. */
        runtime_marker.failed=true;
        if (!accel_blocked) {
            accel_blocked=quarantine_block=true;
            evidence.quarantine_latches++;
        }
    }
    /* Publish only coordinates proved during the operation. Querying the
     * owner here can lazily claim a new heap after a failed handoff or a
     * stale request, outside that request's admission checks. */
    if (accel_initializing || accel_blocked || render3d_preparing || render3d_pin_acceleration ||
        batch_video_generation!=device.generation || batch_video_epoch!=video_cache_epoch ||
        batch_video_ops!=acceleration) batch_video_first=batch_video_end=0;
    kmutex_unlock(&presenter);
}

void fbdev_console_region(unsigned rows)
{
    __atomic_store_n(&console_rows, rows, __ATOMIC_RELEASE);
}

static bool policy_software_cursor(void)
{ return system_performance && system_performance()->graphics != 1; }
static uint32_t policy_commands(uint32_t bits)
{
    return policy_software_cursor() ? bits & ~((1u << CIUKI_CMD_CURSOR_ARGB_SET) |
        (1u << CIUKI_CMD_CURSOR_MOVE) | (1u << CIUKI_CMD_CURSOR_SHOW)) : bits;
}
unsigned fbdev_native_capabilities(void)
{
    unsigned caps = acceleration && !accel_initializing ? acceleration->capabilities(acceleration->ctx) : 0;
    return policy_software_cursor() ? caps & ~2u : caps;
}

bool fbdev_cpu_ready(void)
{ return !kms_blocked && (!acceleration || acceleration->cpu_ready(acceleration->ctx)); }

bool fbdev_console_begin(void)
{
    if (__atomic_load_n(&changing,__ATOMIC_ACQUIRE) || !fbdev_cpu_ready()) return false;
    unsigned idle = 0;
    if (!__atomic_compare_exchange_n(&drawing, &idle, CONSOLE_BUSY, false,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return false;
    if (__atomic_load_n(&changing,__ATOMIC_ACQUIRE)) {
        __atomic_store_n(&drawing,0,__ATOMIC_RELEASE);return false;
    }
    return true;
}

void fbdev_console_end(void)
{
    framebuffer_write_drain();
    if (scanout.shadow && aperture_phase == APERTURE_SCANOUT)
        scanout_damage(0, 0, device.width, __atomic_load_n(&console_rows, __ATOMIC_ACQUIRE));
    __atomic_store_n(&drawing, 0, __ATOMIC_RELEASE);
}

static bool present_begin(const struct fb_device *d, const struct fb_rect *c)
{
    if (d == &device && batch_owner) return false;
    if (d != &device || (!acceleration && (unsigned)c->y >= __atomic_load_n(&console_rows, __ATOMIC_ACQUIRE)))
        return true;
    unsigned idle = 0;
    return __atomic_compare_exchange_n(&drawing, &idle, PRESENT_BUSY, false,
                                       __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

static uint64_t present_end(const struct fb_device *d, const struct fb_rect *c, bool timed)
{
    if (d == &device) framebuffer_write_drain();
    if (d == &device && scanout.shadow && aperture_phase == APERTURE_SCANOUT && c->width > 0 && c->height > 0)
        scanout_damage((uint32_t)(c->x < 0 ? 0 : c->x), (uint32_t)(c->y < 0 ? 0 : c->y),
                       (uint32_t)c->x + (uint32_t)c->width, (uint32_t)c->y + (uint32_t)c->height);
    uint64_t end = timed ? framebuffer_cycles() : 0;
    if (d == &device && (acceleration || (unsigned)c->y < __atomic_load_n(&console_rows, __ATOMIC_ACQUIRE)))
        __atomic_store_n(&drawing, 0, __ATOMIC_RELEASE);
    return end;
}
/* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 6): a 3D client's
 * claim parked between its requests (render3d_parked: presenter released,
 * drawing and accel_inflight still its own, fbdev_render3d_park) refused
 * every CPU present of the desktop until the display worker's release, up to
 * 20 ms after another process's windowed GL copy (savage3d.c
 * SAVAGE3D_MESA_HOLD_US). An X server is not stalled by a DRI client's
 * rendering: the client's commands sit in the DMA ring while the server
 * draws, and a DRI2 swap is a copy the server makes itself (xorg-server 1.7.7
 * hw/xfree86/dri2/dri2.c DRI2CopyRegion). Here a CPU present of the visible
 * rows goes through such a parked claim when the 3D owner proved, at the
 * park, that nothing the client queued writes the scanout
 * (fbdev_render3d_park_screen: Savage drm_visible <= drm_done, its windowed
 * copies complete before they return): the CPU then writes pixels no queued
 * engine command writes, and the presenter lock this present holds keeps the
 * client from resuming (and from its own CPU transfers) until it ends. The
 * engine is not synchronised (it is the client's) and the claim stays the
 * client's (drawing is not cleared). Engine requests are refused as before. */
static bool render3d_parked, render3d_park_screen;
static bool present_begin_cpu(const struct fb_rect *r, bool *borrowed)
{
    *borrowed = false;
    if (present_begin(&device, r)) return true;
    if (!render3d_parked || !render3d_park_screen || !accel_inflight || batch_owner ||
        __atomic_load_n(&drawing, __ATOMIC_ACQUIRE) != PRESENT_BUSY) return false;
    *borrowed = true;
    return true;
}
static void present_end_cpu(const struct fb_rect *r, bool borrowed)
{
    if (!borrowed) { (void)present_end(&device, r, false); return; }
    framebuffer_write_drain();
}

/* VESA VBE Core Functions 3.0 (1998-09-16), pp. 14, 30-31, 37-39:
 * https://www.cs.utexas.edu/~dahlin/Classes/UGOS/reading/vbe3.pdf
 * 24/32 bpp occupy 3/4 bytes. Pitch is a logical scanline byte count,
 * not width*bytes. VBE 3.0 LFB pitch/masks use the Lin* fields, whereas
 * VBE 2.x uses the ordinary fields. Consume the loader's normalized pitch
 * and RGB masks; the full copy supplies the omitted reserved position.
 * Reserved bits are written zero; X in the source is never a colour. */
static bool layout_valid(const struct fb_device *d)
{
    if (!d->width || !d->height || d->width > INT32_MAX ||
        d->height > INT32_MAX || (d->bpp != 8 && d->bpp != 16 && d->bpp != 24 && d->bpp != 32))
        return false;
    if ((uint64_t)d->width * (d->bpp / 8) > d->pitch ||
        (uint64_t)d->pitch * d->height > d->size)
        return false;
    uint32_t used = 0;
    const uint8_t fields[4][2] = {
        { d->red_size, d->red_pos }, { d->green_size, d->green_pos },
        { d->blue_size, d->blue_pos }, { d->rsvd_size, d->rsvd_pos },
    };
    for (unsigned i = 0; i < ARRAY_SIZE(fields); i++) {
        uint32_t n = fields[i][0], p = fields[i][1];
        if ((!n && i < 3) || n > 8 || (n && p + n > d->bpp))
            return false;
        uint32_t mask = n ? ((1u << n) - 1u) << p : 0;
        if (used & mask)
            return false;
        used |= mask;
    }
    return true;
}

static bool geometry_valid(const struct fb_device *d)
{
    return layout_valid(d) && d->mapped && (uintptr_t)d->mapped <= UINTPTR_MAX - d->size;
}

/* The palette is installed by the loader/firmware mode transaction. These
 * masks describe its index encoding, not direct-colour hardware fields. */
static void indexed_layout(struct fb_device *d)
{
    if (d->bpp!=8) return;
    d->red_size=3;d->red_pos=5;d->green_size=3;d->green_pos=2;
    d->blue_size=2;d->blue_pos=0;d->rsvd_size=d->rsvd_pos=0;
}
int fbdev_init(void)
{
    if (initialized)
        return 0;
    if ((g_boot.flags & CBI_F_TEXT_MODE) || !g_boot.fb_phys) {
        device.handle = -1;
        initialized = true;
        kmutex_init(&presenter);
        return 0;
    }
    uint64_t size = (uint64_t)g_boot.fb_pitch * g_boot.fb_height;
    if (!size || size > UINT32_MAX || size > UINT32_MAX - g_boot.fb_phys)
        return -EINVAL;
    struct fb_device d = {
        .width = g_boot.fb_width, .height = g_boot.fb_height,
        .pitch = g_boot.fb_pitch, .size = (uint32_t)size, .phys = g_boot.fb_phys,
        .bpp = g_boot.fb_bpp, .red_size = g_boot.fb_red_size, .red_pos = g_boot.fb_red_pos,
        .green_size = g_boot.fb_green_size, .green_pos = g_boot.fb_green_pos,
        .blue_size = g_boot.fb_blue_size, .blue_pos = g_boot.fb_blue_pos,
        .rsvd_size = g_boot.fb_rsvd_size, .mode_id = g_boot.vbe_mode, .handle = -1,
    };
    const uint8_t *m = g_boot.vbe_mode_info;
    bool linear = (g_boot.flags & CBI_F_VBE_CTRL_VALID) &&
                  (g_boot.vbe_ctrl[4] | (uint32_t)g_boot.vbe_ctrl[5] << 8) >= 0x300;
    unsigned fields = linear ? 54 : 31;
    d.rsvd_pos = m[fields + 7];
    /* Reject disagreement with the copied mode description before claiming.
     * Attribute bits: supported, graphics, LFB; memory model 6 = direct. */
    unsigned pitch_off = linear ? 50 : 16;
    uint32_t copied_pitch = m[pitch_off] | (uint32_t)m[pitch_off + 1] << 8;
    uint32_t copied_width = m[18] | (uint32_t)m[19] << 8;
    uint32_t copied_height = m[20] | (uint32_t)m[21] << 8;
    uint32_t copied_phys = m[40] | (uint32_t)m[41] << 8 | (uint32_t)m[42] << 16 | (uint32_t)m[43] << 24;
    if ((m[0] & 0x91) != 0x91 || m[27] != (d.bpp==8 ? 4 : 6) || copied_pitch != d.pitch ||
        copied_width != d.width || copied_height != d.height || m[25] != d.bpp || copied_phys != d.phys ||
        (d.bpp!=8 && (m[fields] != d.red_size || m[fields + 1] != d.red_pos ||
        m[fields + 2] != d.green_size || m[fields + 3] != d.green_pos ||
        m[fields + 4] != d.blue_size || m[fields + 5] != d.blue_pos ||
        m[fields + 6] != d.rsvd_size)))
        return -EINVAL;
    indexed_layout(&d);
    if (!layout_valid(&d))
        return -EINVAL;
    for (unsigned i = 0; i < registry_count(); i++) {
        const struct resource *r = registry_get(i);
        if (r && r->type == RES_MMIO && r->start == d.phys && r->end == d.phys + d.size &&
            r->owner && !strncmp(r->owner, "boot-framebuffer", sizeof("boot-framebuffer"))) {
            d.handle = (int)i;
            int rc = registry_claim_reserved(d.handle, r->generation, "fbdev");
            if (rc)
                return rc;
            d.generation = registry_get(i)->generation;
            break;
        }
    }
    /* A missing reservation is an ownership error, not an absent display.
     * registry_init currently leaves this reservation CLAIMED: the lead
     * must publish it as FIRMWARE/DISCOVERED for the transfer API above. */
    if (d.handle < 0)
        return -ENODEV;
    d.mapped = vmm_map_framebuffer(d.phys, d.size);
    if (!d.mapped) {
        registry_quarantine(d.handle, d.generation);
        return -ENOMEM;
    }
    int rc = registry_activate(d.handle, d.generation);
    if (rc) {
        registry_quarantine(d.handle, d.generation);
        return rc;
    }
    d.present = true;
    kmutex_init(&presenter);
    device = d;
    initialized = true;
    fbdev_kmod_register();
    return 0;
}

static void accel_initialize(void)
{
    bool ready = false;
    /* Entered only after this thread committed and closed the
     * attempt marker. This phase owns register access, never file I/O. */
    kmutex_lock(&presenter);
    bool run = !changing && device.present && !acceleration;
    bool transient = !run && !acceleration && (changing || !device.present);
    if (run) accel_initializing = true;
    presenter_unlock();
    if (transient) { accel_defer("init", true); return; }
    if (run) {
        /* No engine command is submitted during setup. CPU rendering and
         * console output remain available across reset, polls and logging. */
        const struct accel_ops *ops = adapter->start(&device, 0);
        ready = ops != 0;
        if (!ready) {
            /* Match this driver's resource namespace, including older aliases.
             * start() can yield: another task's new claims are not evidence
             * that their owner finished. Also cover retained claims on retry. */
            const char *prefix=adapter->claim_prefix ? adapter->claim_prefix : adapter->id;
            const char *alias=adapter->claim_alias;
            unsigned n=strlen(prefix);
            for (unsigned i=0; i<registry_count(); i++) {
                const struct resource *r=registry_get(i);
                if (r && r->owner && ((!strncmp(r->owner,prefix,n) &&
                    (!r->owner[n] || r->owner[n]=='-')) ||
                    (alias && !strncmp(r->owner,alias,strlen(alias)+1))))
                    registry_check_leaks(r->owner);
            }
        }
        if (!ready && adapter && adapter->fallback) ops = adapter->fallback();
        kmutex_lock(&presenter);
        if (!ready) runtime_marker.failed=true;
        acceleration = ops;
        accel_initializing = ready;
        /* fx-hlmenu4 round 2: a failed start shows the kept pointer now
         * (software, or a fallback's cursor), not at the next motion. */
        if (!ready && live() && !changing) lsc_queue_apply();
        presenter_unlock();
    }
    accel_marker_request = ready ? ACCEL_MARKER_CLEAR : ACCEL_MARKER_STATUS;
    kwait_wake_all(&accel_marker_wait);
}

int fbdev_native_start(int (*activate)(void *), void *ctx)
{
    if (!activate || !g_current || g_current != accel_marker_task || !accel_initializing ||
        native_activation_task || changing || acceleration || presenter.owner == g_current) return -EBUSY;
    native_activation_task = g_current;
    int e = activate(ctx);
    native_activation_task = NULL;
    return e;
}

static struct fb_device accel_original;
static bool accel_borrowed;
/* fx-legacydrm round 5 (fbdev_power_begin below): inside the power
 * transaction; power_parked: the accelerator's power(false) succeeded (its
 * engine idle, its 3D client suspended), so firmware video may run as after
 * a stop, until its power(true). */
static bool powering, power_parked;
/* A DOS session keeps the original module/client lifetime while the common
 * framebuffer transaction returns and reacquires its scanout lease. */
static bool session_requested, session_parked, session_committed, session_partial;
/* fx-chromerec Part 8 (review r5 finding 2): the held session's committed
 * frame was withdrawn for the recovery text step (fbdev_session_withdraw).
 * Its lease keeps its record and generation; firmware owns the screen until
 * fbdev_session_resume restores that lease or the session ends. */
static bool session_withdrawn;
static const struct accel_ops *session_acceleration;
/* A failed but idle-proven owner has no presentation authority. Keep its
 * lifetime solely for retry/ordinary stop before a later firmware change. */
static const struct accel_ops *contained_acceleration;
/* fx-nvops round A6: an accelerator whose own front is the scanout (a KMS
 * DDX: nv2d's NV30/NV40 port) withdraws it in its power(false) and
 * publishes it again in its power(true); both run inside the power
 * transaction under the presenter (fbdev_power_accel), the mode and
 * generation kept. */
static bool power_publishing(void) { return powering && changing && acceleration; }
int fbdev_accel_scanout(uint32_t generation, const struct fb_device *view)
{
    if ((!drawing && !power_publishing() && (!changing || view)) || !device.present || device.generation != generation)
        return -EBUSY;
    if (!view) {
        if (!accel_borrowed) return 0;
        device = accel_original;
        accel_borrowed = false;
    } else {
        /* accel_initializing pins this generation. A mode request may set
         * changing before waiting for this presenter, but cannot commit. */
        if (accel_borrowed || (!accel_initializing && !power_publishing()) || !layout_valid(view) ||
            !view->mapped || view->windowed || view->width != device.width ||
            view->height != device.height || view->bpp != device.bpp ||
            (uintptr_t)view->mapped > UINTPTR_MAX - view->size ||
            (uint64_t)view->phys + view->size > UINT32_MAX) return -EINVAL;
        accel_original = device;
        device.mapped = view->mapped; device.phys = view->phys;
        device.pitch = view->pitch; device.size = view->size;
        accel_borrowed = true;
    }
    framebuffer_write_drain();
    console_framebuffer_changed(&device);
    return 0;
}

int fbdev_accel_probe(const struct fb_device *d, int (*probe)(void *), void *ctx)
{
    int err = -EBUSY;
    kmutex_lock(&presenter);
    if (d == &device && accel_initializing && !changing && device.present && !acceleration) {
        unsigned idle = 0;
        if (__atomic_compare_exchange_n(&drawing, &idle, PRESENT_BUSY, false,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            err = probe(ctx);
            /* Before releasing the console, publish a rejecting guard if
             * the probe left a writer whose completion cannot be proved. */
            if (err && adapter && adapter->fallback) acceleration = adapter->fallback();
            framebuffer_write_drain();
            __atomic_store_n(&drawing, 0, __ATOMIC_RELEASE);
        }
    }
    presenter_unlock();
    return err;
}

int fbdev_accel_exclusive(const struct fb_device *d, int (*step)(void *), void *ctx)
{
    int err = -EBUSY;
    kmutex_lock(&presenter);
    if (d == &device && accel_initializing && acceleration && !changing && device.present) {
        unsigned idle = 0;
        if (__atomic_compare_exchange_n(&drawing, &idle, PRESENT_BUSY, false,
                                        __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            err = step(ctx);
            framebuffer_write_drain();
            __atomic_store_n(&drawing, 0, __ATOMIC_RELEASE);
        }
    }
    presenter_unlock();
    return err;
}

/* ---- the module load of a stub (KM8 "Where and when the module loads") ---- */
static void stub_attempt_clear(void)
{
    if (!stub_attempt_open) return;
    stub_attempt_open = false;
    if (display_attempt_adopt) display_attempt_adopt(stub_attempt_id, stub_attempt_vendor, stub_attempt_device, false);
    if (!display_attempt_marker ||
        display_attempt_marker(accel_vfs, stub_attempt_id, stub_attempt_vendor, stub_attempt_device, 0, true, 0, 0))
        klog("[accel] diagnostic reason=marker_clear_failed admission=unchanged");
}
/* The load or probe of the nominated stub was refused: the attempt ends (a
 * refusal is not a hang), selection runs again without that provider, and the
 * software reason names the module's refusal. */
static void stub_refused(const struct display_driver *stub, const char *reason)
{
    stub_attempt_clear();
    display_driver_stub_exclude(stub);
    accel_queued = false;
    accel_class_end();
    kmutex_lock(&presenter);
    adapter = 0;
    presenter_unlock();
    fbdev_accel_schedule(accel_vfs);
    /* The reselected driver, if any, shows its own reason; otherwise VESA and
     * the software engine, with the module's reason. */
    if (!adapter) {
        char text[32];
        memcpy(text, "module_", 7);
        evidence_text(text + 7, sizeof(text) - 7, reason);
        display_driver_software(text);
    }
}
/* The module's binding ends because the loaded provider cannot activate for
 * this adapter and sets no modes (KM8 "When display commits"): the worker
 * queue runs kmod_unbind, which hands the display back (nothing to restore:
 * the mode is the firmware's) and releases the module. */
static void end_binding_worker(void *arg)
{
    (void)arg;
    struct display_binding_ref ref;
    struct kmod_error err = {0};
    if (display_driver_binding(&ref) && kmod_unbind)
        (void)kmod_unbind((struct kmod_binding){ref.index, ref.generation}, KMOD_TRIGGER_POLICY, &err);
}
/* Returns true when the attempt continues into activation (the keyed marker
 * stays open, as DM8's), false when the attempt ended here. */
static bool accel_stub_load(gen_t generation)
{
    const struct display_driver *stub = adapter;
    const struct pci_func *pci = display_driver_owner();
    bool retained = false;
    bool load_only = accel_load_only;
    accel_load_only = false;
    if (!pci || !kmod_bind || !stub->id) { stub_refused(stub, "loader_unavailable"); return false; }
    /* DM8 first: the stub's declared attempt files and the user's retry. A
     * retained attempt loads nothing. */
    int status = runtime_retire();
    if (!status) status = display_attempt_prepare(accel_vfs, stub, pci, accel_recovered_2d == adapter, &retained);
    if (status || retained) {
        accel_queued = false; accel_class_end(); accel_block();
        display_driver_software(!status && retained ? DISPLAY_ATTEMPT_RETAINED : "marker_unavailable");
        return false;
    }
    bool previous = false;
    int begun = display_attempt_marker ? display_attempt_marker(accel_vfs, stub->id, pci->vendor, pci->device, 0, false,
        &previous, 0) : -ENOSYS;
    if (begun || previous) {
        if (begun && accel_mode_transient(generation)) { accel_defer("begin", false); return false; }
        accel_queued = false; accel_class_end(); accel_block();
        display_driver_software(!begun && previous ? DISPLAY_ATTEMPT_RETAINED : "marker_unavailable");
        return false;
    }
    stub_attempt_open = true;
    evidence_text(stub_attempt_id, sizeof(stub_attempt_id), stub->id);
    stub_attempt_vendor = pci->vendor; stub_attempt_device = pci->device;
    /* fx-kmod K2: the loaded driver's own attempt_begin BEGINs this key
     * again; it takes this boot's marker over instead of reading it as a
     * retained attempt (attempt.c display_attempt_adopt). */
    if (display_attempt_adopt) display_attempt_adopt(stub_attempt_id, stub_attempt_vendor, stub_attempt_device, true);
    struct kmod_device dev = {.kind = KMOD_DEVICE_PCI, .bus = pci->bus, .dev = pci->dev, .fn = pci->fn,
        .vendor = pci->vendor, .device = pci->device};
    struct kmod_binding binding = KMOD_BINDING_NONE;
    const void *ops = 0;
    struct kmod_error err = {0};
    int e = kmod_bind((uint32_t)display_driver_stub_provider(stub), &dev, KMOD_CONTEXT_DISPLAY, &binding, &ops, &err);
    if (e || !ops) { stub_refused(stub, kmod_reason_name(err.reason)); return false; }
    const struct display_driver *real = ops;
    /* probe() is module code: still inside the attempt, outside the presenter. */
    if (real->probe && !real->probe(pci)) {
        if (kmod_binding_reject) kmod_binding_reject(binding, "probe");
        stub_refused(stub, "probe");
        return false;
    }
    /* Commit: the registry replaces the stub in `bound`, fbdev retains the
     * adapter from now on (before eligible() and activation). */
    (void)display_driver_commit(stub, real, (struct display_binding_ref){binding.index, binding.generation});
    if (kmod_binding_commit) kmod_binding_commit(binding);
    kmutex_lock(&presenter);
    adapter = real;
    presenter_unlock();
    if (load_only || !real->eligible || !real->eligible(&device)) {
        /* A load-only attempt ends after probe. The provider stays bound for
         * the modes it sets; a provider that sets none is released. With the
         * class activation switched off (load_only), eligible() is never
         * asked and the policy's label stays the software reason. */
        stub_attempt_clear();
        accel_queued = false; accel_class_end();
        bool modes = real->mode_adapter && real->mode_adapter(pci);
        if (!modes) {
            if (load_only) load_only_released = stub;
            display_driver_software(load_only ? accel_load_only_reason : "module_not_eligible");
            if (kmod_worker_queue) (void)kmod_worker_queue(end_binding_worker, 0);
        } else if (load_only) display_driver_software(accel_load_only_reason);
        return false;
    }
    return true;
}
static void accel_begin_normal(gen_t generation, bool prepared)
{
    bool retained = false;
    int status = runtime_retire();
    if (!status && adapter->attempt_retire) status = adapter->attempt_retire(accel_vfs);
    if (!status && !prepared) status = display_attempt_prepare(accel_vfs, adapter, display_driver_owner(),
        accel_recovered_2d==adapter, &retained);
    int begun = !status && !retained && adapter->attempt_begin ? adapter->attempt_begin(accel_vfs) : -1;
    if (begun && !status && !retained && adapter->attempt_begin && accel_mode_transient(generation)) {
        accel_defer("begin", false);
        return;
    }
    if (begun) {
        stub_attempt_clear();
        accel_queued = false;
        accel_class_end();
        accel_block();
        display_driver_software(!status && retained ? DISPLAY_ATTEMPT_RETAINED : "marker_unavailable");
        return;
    }
    /* Committed and closed before start can change ownership. */
    int runtime=runtime_begin();
    if (runtime) {
        /* No start ran. End the family initialization attempt as a refusal;
         * a partially committed common marker remains conservative evidence. */
        if (adapter->attempt_end) (void)adapter->attempt_end(accel_vfs);
        stub_attempt_clear();
        accel_queued=false; accel_class_end(); accel_block();
        display_driver_software("marker_unavailable");
        return;
    }
    accel_marker_request = ACCEL_MARKER_INIT;
}
/* The accelerator's start completed (its attempt marker cleared). */
static void accel_ready(void)
{
    kmutex_lock(&presenter);
    accel_initializing = false;
    /* fx-hltrain: the accelerator of a leased mode is ready: its hardware
     * cursor takes the pointer the desktop set at the grant.
     * fx-hlmenu4 round 2: then the requests kept during the start. */
    if (live() && !changing) { (void)lsc_promote(); lsc_queue_apply(); }
    presenter_unlock();
}
static void accel_marker_step(void)
{
    if (accel_marker_request == ACCEL_MARKER_IDLE) return;
    if (accel_marker_request == ACCEL_MARKER_INIT) {
        accel_marker_request = ACCEL_MARKER_IDLE;
        accel_initialize();
        return;
    }
    if (accel_marker_request == ACCEL_MARKER_STATUS) {
        accel_marker_request = ACCEL_MARKER_IDLE;
        if (adapter->attempt_failed) adapter->attempt_failed(accel_vfs);
        stub_attempt_clear();   /* a start that returned failure did not hang */
        accel_block();
        display_driver_software("start_failed");
        accel_queued = false;
        accel_class_end();
        return;
    }
    bool clear = accel_marker_request == ACCEL_MARKER_CLEAR;
    accel_marker_request = ACCEL_MARKER_IDLE;
    if (!clear) {
        /* VFS/ATA locks must never nest under the presenter mutex. Retire
         * an owned, healthy runtime marker before the registry's keyed
         * status (DM8, including an explicit user retry) and fresh BEGIN.
         * Same-boot 2D recovery may preserve declared 3D
         * evidence; retained 2D attempts never reach the driver. */
        kmutex_lock(&presenter);
        gen_t generation = device.generation;
        presenter_unlock();
        bool prepared = false;
        if (fb_stub(adapter)) {
            if (!accel_stub_load(generation)) return;
            prepared = true;   /* DM8's status ran before the load, on the stub's declarations */
        }
        accel_begin_normal(generation, prepared);
        return;
    }
    if (!adapter->attempt_end || adapter->attempt_end(accel_vfs))
        klog("[accel] diagnostic reason=marker_clear_failed admission=unchanged");
    stub_attempt_clear();
    accel_ready();
    accel_queued = false;
    accel_class_end();
    /* Activation, not the first draw, nominates the driver's boot work.
     * Marker I/O is complete and no presenter lock is held here. */
    display_driver_record();
}
/* KM10.3: every step runs as one entry into the bound module's binding (the
 * marker worker holds no presenter while it calls provider code). A binding
 * that is stopping refuses the step: the attempt is abandoned, never a
 * failure; the unbind that fenced it owns the display from here. */
static void accel_marker_run(void)
{
    if (accel_marker_request == ACCEL_MARKER_IDLE) return;
    /* No module pointer or entry required: a hand-back may already have
     * fenced the binding. Do not write storage in its firmware transaction. */
    if (accel_marker_request == ACCEL_MARKER_RETIRE) {
        int e=runtime_retire();
        /* Storage may yield. Keep shutdown's busy indication until it
         * finishes, and preserve a mode change's newly queued BEGIN. */
        if (accel_marker_request==ACCEL_MARKER_RETIRE) accel_marker_request=ACCEL_MARKER_IDLE;
        if (e) klog("[accel] diagnostic reason=runtime_marker_clear error=%d",e);
        return;
    }
    struct display_binding_ref token;
    if (!fb_enter(&token)) {
        accel_marker_request = ACCEL_MARKER_IDLE;
        stub_attempt_clear();
        kmutex_lock(&presenter);
        accel_initializing = false;
        presenter_unlock();
        accel_queued = false;
        accel_class_end();
        return;
    }
    accel_marker_step();
    fb_leave(&token);
}

static bool accel_marker_pending(void *arg)
{ (void)arg; return accel_marker_request != ACCEL_MARKER_IDLE; }
static void accel_marker_main(void *arg)
{
    (void)arg;
    for (;;) {
        if (kwait_wait_until(&accel_marker_wait, accel_marker_pending, 0, deadline_after_ms(1000)))
            accel_marker_run();
    }
}

void fbdev_accel_schedule(struct vfs *vfs)
{
    fbdev_kmod_register();
    if (accel_queued) return; /* keep the pending volume and binding stable */
    accel_vfs = vfs;
    if (!initialized || !device.present || acceleration || accel_blocked) return;
    adapter = display_driver_bind(&device);
    const char *reason = 0;
    bool load_only = false;
    if (display_accel_disabled(&reason)) {
        display_driver_software(reason);
        /* fx-kmod K2 (KM8 load-only attempt, KM11): a stub is still loaded
         * for its modes when only the class activation is off. Safe Mode and
         * a class skipped by step-by-step or selective startup
         * (CBI_F_SKIP_SHIFT) load no module; a device the hardware profile
         * disables or overrides (driver=-) is never nominated (no stub). */
        if (!adapter || !fb_stub(adapter) || adapter == load_only_released ||
            (g_boot.flags & (CBI_F_SAFE_MODE | (1u << CBI_F_SKIP_SHIFT)))) return;
        load_only = true;
    }
    if (!adapter) { display_driver_software("no_driver"); return; }
    if (!load_only) display_driver_software(0);
    /* A stub has no eligible(): the module loads in the marker worker, inside
     * the keyed attempt, and eligibility is asked after the load (KM8). */
    if (!fb_stub(adapter)) {
        struct display_binding_ref token;
        bool eligible = fb_enter(&token) && adapter->eligible && adapter->eligible(&device);
        fb_leave(&token);
        if (!eligible) return;
    }
    if (!accel_marker_task) {
        kwait_init(&accel_marker_wait);
        /* fx-glacc: the DM8 ASD step tells this stack from others by its name. */
        accel_marker_task = task_create_kernel(DISPLAY_ATTEMPT_WORKER, accel_marker_main, 0, P_NORMAL);
        if (!accel_marker_task) {
            accel_block();
            display_driver_software("marker_worker_unavailable");
            klog("[accel] driver quarantined reason=marker_worker_unavailable");
            return;
        }
        task_start(accel_marker_task);
    }
    if (bootstat_begin) bootstat_begin(BOOTSTAT_DISPLAY);
    accel_load_only = load_only; accel_load_only_reason = load_only ? reason : 0;
    accel_queued = true;
    accel_marker_request = ACCEL_MARKER_BEGIN;
    kwait_wake_all(&accel_marker_wait);
}

const struct fb_device *fbdev_get(void) { return &device; }

bool fbdev_rect_valid(const struct fb_rect *r)
{
    return r && r->width >= 0 && r->height >= 0 &&
           r->x <= INT32_MAX - r->width && r->y <= INT32_MAX - r->height;
}

static bool clip(const struct fb_device *d, const struct fb_rect *r, struct fb_rect *c)
{
    int32_t x1 = r->x + r->width, y1 = r->y + r->height;
    c->x = r->x > 0 ? r->x : 0;
    c->y = r->y > 0 ? r->y : 0;
    if (x1 > (int32_t)d->width)
        x1 = (int32_t)d->width;
    if (y1 > (int32_t)d->height)
        y1 = (int32_t)d->height;
    if (!r->width || !r->height || x1 <= c->x || y1 <= c->y)
        return false;
    c->width = x1 - c->x;
    c->height = y1 - c->y;
    return true;
}


int fbdev_present_to(const struct fb_device *d, const struct fb_surface *s, const struct fb_rect *r)
{
    if (!d || !d->present)
        return -ENODEV;
    if (!geometry_valid(d) || !fbdev_rect_valid(r) || !s || s->width > INT32_MAX ||
        s->height > INT32_MAX || (uint32_t)r->width > s->width || (uint32_t)r->height > s->height ||
        (uint64_t)s->width * 4 > s->pitch || (uint64_t)s->pitch * s->height > s->size ||
        (s->size && (!s->pixels || (uintptr_t)s->pixels > UINTPTR_MAX - s->size)))
        return -EINVAL;
    struct fb_rect c;
    if (!clip(d, r, &c))
        return 0;
    /* fx-gldemo2 (T23 upd12q boot 70): the desktop's CPU present (grant_present)
     * passes a 3D client's parked claim under the same proof as the row
     * presents of fx-anim3d round 4 (present_begin_cpu: nothing the client
     * queued writes the scanout). It was refused for as long as Graphics
     * Demo's windowed cube kept its claim parked: no desktop pixel reached
     * the screen while the cube spun. The engine is the client's: no sync. */
    bool borrowed = false;
    if (d == &device ? !present_begin_cpu(&c, &borrowed) : !present_begin(d, &c))
        return -EBUSY;
    if (d == &device && !borrowed && acceleration &&
        (acceleration->sync(acceleration->ctx) || !acceleration->cpu_ready(acceleration->ctx))) {
        (void)present_end(d, &c, false); return -EIO;
    }
    bool timed = d == &device && g_cpu_tsc && g_tsc_per_ms &&
                 !c.x && !c.y && c.width == (int32_t)d->width && c.height == (int32_t)d->height;
    uint64_t start = timed ? framebuffer_cycles() : 0;
    swdib_present(d, s, r, &c);
    uint64_t end;
    if (borrowed) { present_end_cpu(&c, true); end = timed ? framebuffer_cycles() : 0; }
    else end = present_end(d, &c, timed);
    if (timed) {
        uint64_t cycles = end - start;
        /* Avoid overflowing cycles*1000; calibration is fixed after boot. */
        full_last_us = (cycles / g_tsc_per_ms) * 1000 +
                       (cycles % g_tsc_per_ms) * 1000 / g_tsc_per_ms;
        full_count++;
        full_bytes += (uint64_t)(uint32_t)c.width * (uint32_t)c.height * (d->bpp / 8);
        full_total_us += full_last_us;
        if (full_last_us > full_max_us) full_max_us = full_last_us;
        uint64_t now = g_ticks;
        if ((g_boot.flags & CBI_F_VERBOSE) && (full_count == 1 || now - full_log_tick >= 1000)) {
            full_log_tick = now;
            /* bytes/us is decimal MB/s; count pixels, excluding pitch padding.
             * Accumulate bytes so mode changes cannot distort the average. */
            (full_count == 1 ? klog : klog_periodic)("[display] present full count=%llu total_us=%llu last_us=%llu max_us=%llu tsc_khz=%llu lfb_mb_s=%llu",
                 full_count, full_total_us, full_last_us, full_max_us, g_tsc_per_ms,
                 full_total_us ? full_bytes / full_total_us : 0);
        }
    }
    return 0;
}

int fbdev_fill_to(const struct fb_device *d, const struct fb_rect *r, uint32_t colour)
{
    if (!d || !d->present)
        return -ENODEV;
    if (!geometry_valid(d) || !fbdev_rect_valid(r))
        return -EINVAL;
    struct fb_rect c;
    if (!clip(d, r, &c))
        return 0;
    if (!present_begin(d, &c))
        return -EBUSY;
    colour = swdib_pack(d, colour);
    if (d == &device) framebuffer_write_drain();
    if (d == &device && acceleration && !accel_initializing && (acceleration->capabilities(acceleration->ctx)&1u)) {
        int err = acceleration->fill_rect(acceleration->ctx, &c, colour);
        if (!err) { display_driver_count(CIUKI_ENGINE_FILL, true); (void)present_end(d, &c, false); return 0; }
    }
    if (d == &device && acceleration && (acceleration->sync(acceleration->ctx) || !acceleration->cpu_ready(acceleration->ctx))) {
        (void)present_end(d,&c,false); return -EIO;
    }
    swdib_fill(d, &c, colour);
    if (d == &device) display_driver_count(CIUKI_ENGINE_FILL, false);
    (void)present_end(d, &c, false);
    return 0;
}

static bool live(void)
{
    if (!initialized || changing || kms_blocked || !device.present || !registry_valid(device.handle, device.generation))
        return false;
    const struct resource *r = registry_get((unsigned)device.handle);
    return r && r->state == RS_ACTIVE;
}

int fbdev_present(const struct fb_surface *src, const struct fb_rect *dst)
{
    if (!initialized || !device.present)
        return -ENODEV;
    if (changing) return -EBUSY;
    kmutex_lock(&presenter);
    int rc = live() ? fbdev_present_to(&device, src, dst) : -ENODEV;
    presenter_unlock();
    display_driver_record();
    return rc;
}

int fbdev_present_black(void)
{
    if (!initialized || !device.present) return -ENODEV;
    if (changing) return -EBUSY;
    kmutex_lock(&presenter);
    struct fb_rect screen={0,0,(int32_t)device.width,(int32_t)device.height};
    int e=live() ? fbdev_fill_to(&device,&screen,0) : -ENODEV;
    /* A successful accelerated fill can still be queued. Complete it
     * before returning authority to the next owner. The CPU path drains
     * its stores in present_end, as for every other software frame. */
    if (!e && acceleration) e=acceleration->sync(acceleration->ctx);
    presenter_unlock();
    return e;
}

int fbdev_fill(const struct fb_rect *rect, uint32_t colour)
{
    if (!initialized || !device.present)
        return -ENODEV;
    if (changing) return -EBUSY;
    kmutex_lock(&presenter);
    int rc = live() ? fbdev_fill_to(&device, rect, colour) : -ENODEV;
    presenter_unlock();
    display_driver_record();
    return rc;
}

/* fx-swpresent: a band of native rows under one presenter hold. Rows go
 * through swdib_write (rep movsd rows, sequential WC stores, one drain at
 * present_end) instead of one volatile byte store per byte and one presenter
 * hold per 256 pixels. The byte bound keeps one hold within the R1 budget:
 * 32 KiB is about 0.2 ms at the 150 MB/s f1-40 target for the T23 LFB. */
int fbdev_present_native_rows(uint32_t generation, unsigned x, unsigned y, unsigned width,
                              unsigned rows, const void *pixels, uint32_t stride)
{
    if (!pixels || !width || !rows) return -EINVAL;
    kmutex_lock(&presenter);
    int e = 0;
    unsigned bytes = device.bpp/8;
    struct fb_rect r = {(int32_t)x,(int32_t)y,(int32_t)width,(int32_t)rows};
    if (!live() || generation != device.generation) e = -EIO;
    else if (x >= device.width || width > device.width-x || y >= device.height || rows > device.height-y ||
             !bytes || stride < width*bytes || (uint64_t)width*bytes*rows > FBDEV_NATIVE_BAND_BYTES) e = -EINVAL;
    else {
        bool borrowed;   /* fx-anim3d round 4: through a parked 3D claim (present_begin_cpu) */
        if (!present_begin_cpu(&r,&borrowed)) e = -EBUSY;
        else {
            if (!borrowed && acceleration && (acceleration->sync(acceleration->ctx) || !acceleration->cpu_ready(acceleration->ctx))) e = -EIO;
            if (!e) lsc_exclude(0,x,y,width,rows);   /* fx-gamecursor2: the software pointer's pixels first */
            if (!e) swdib_write(&device,&r,&r,pixels,stride);
            if (!e) lsc_written(0);
            present_end_cpu(&r,borrowed);
        }
    }
    presenter_unlock();
    return e;
}

int fbdev_present_native_spans(uint32_t generation, unsigned x, unsigned y, unsigned width,
                               unsigned rows, fbdev_span_fn span, void *ctx)
{
    if (!span || !width || !rows) return -EINVAL;
    kmutex_lock(&presenter);
    int e = 0;
    unsigned bytes = device.bpp/8;
    struct fb_rect r = {(int32_t)x,(int32_t)y,(int32_t)width,(int32_t)rows};
    if (!live() || generation != device.generation) e = -EIO;
    else if (x >= device.width || width > device.width-x || y >= device.height || rows > device.height-y ||
             !bytes || (uint64_t)width*bytes*rows > FBDEV_NATIVE_BAND_BYTES) e = -EINVAL;
    else {
        bool borrowed;   /* fx-anim3d round 4 (present_begin_cpu) */
        if (!present_begin_cpu(&r,&borrowed)) { e = -EBUSY; goto spans_done; }
        if (!borrowed && acceleration && (acceleration->sync(acceleration->ctx) || !acceleration->cpu_ready(acceleration->ctx))) e = -EIO;
        if (!e) lsc_exclude(0,x,y,width,rows);   /* fx-gamecursor2 */
        uint32_t row_bytes = width*bytes;
        for (unsigned i = 0; i < rows && !e; i++)
            for (uint32_t at = 0; at < row_bytes && !e;) {
                uint32_t n = 0;
                const void *p = span(ctx, i, at, &n);
                if (n > row_bytes-at) n = row_bytes-at;
                if (!p || n < bytes || n % bytes) { e = -EFAULT; break; }
                struct fb_rect piece = {(int32_t)(x+at/bytes),(int32_t)(y+i),(int32_t)(n/bytes),1};
                swdib_write(&device,&piece,&piece,p,n);
                at += n;
            }
        if (!e) lsc_written(0);
        present_end_cpu(&r,borrowed);
    }
spans_done:
    presenter_unlock();
    return e;
}

int fbdev_present_native(uint32_t generation, unsigned x, unsigned y,
                          const void *pixels, unsigned count)
{
    if (!pixels || !count || count > 256) return -EINVAL;
    return fbdev_present_native_rows(generation,x,y,count,1,pixels,count*4u);
}

/* fx-hlplay round 5: capture_page (below, with the flip state). */
static void *capture_window;
static uint32_t capture_capacity;
static const volatile uint8_t *capture_page(unsigned first, unsigned rows, bool *windowed);
/* One-shot primary readback, never called by the upload/SwapBuffers path.
 * The lease lock excludes new frames; the presenter excludes mode/2D changes.
 * Native 3D scanout has already idled its engine before completing the frame. */
/* fx-ota ssh: rows [first, first+rows) of the native snapshot; capacity holds
 * rows*width*(bpp/8) bytes. fbdev_capture() is the whole frame into a buffer
 * sized for the XRGB8888 expansion that follows (width*height*4). */
int fbdev_capture_rows(uint32_t generation, unsigned first, unsigned rows, void *pixels, uint32_t capacity)
{
    if (!pixels) return -EINVAL;
    kmutex_lock(&presenter);
    int e=0;
    bool borrowed=false;
    struct fb_rect r={0,(int32_t)first,(int32_t)device.width,(int32_t)rows};
    if (!live() || generation!=device.generation) e=-EIO;
    else if (!device.mapped || (device.bpp!=8 && device.bpp!=16 && device.bpp!=32) ||
             device.pitch<device.width*(device.bpp/8) ||
             (uint64_t)device.pitch*device.height>device.size ||
             !rows || first>device.height || rows>device.height-first ||
             (uint64_t)device.width*rows*(device.bpp/8)>capacity) e=-EINVAL;
    /* fx-legacydrm round 6 (R5-6): through a parked 3D claim too, when its
     * owner proved at the park that nothing it queued writes the screen
     * (present_begin_cpu, as the CPU presents and the pointer borrow it):
     * a running asynchronous game (Rage 128 CCE, Radeon CP) keeps its claim
     * parked between frames, and every capture was refused -EAGAIN. Its
     * engine is the client's and is never synchronised from here. */
    else if (!present_begin_cpu(&r,&borrowed)) e=-EAGAIN;
    else {
        if (!borrowed && acceleration &&
            (acceleration->sync(acceleration->ctx) || !acceleration->cpu_ready(acceleration->ctx))) e=-EIO;
        /* fx-hlplay round 5: the page on screen. */
        bool windowed=false;
        const volatile uint8_t *shown=e ? 0 : capture_page(first,rows,&windowed);
        if (!e && !shown) e=-EIO;
        /* Only the native-byte snapshot is serialized with presentation.
         * Colour conversion and user copies run after both display locks. */
        /* fx-swpresent: aligned dword reads where the row allows them; a
         * byte read per byte costs four uncached/WC read transactions. */
        if (!e) for (unsigned y=first;y<first+rows;y++) {
            volatile const uint8_t *src=shown+(size_t)(y-first)*device.pitch;
            uint8_t *dst=(uint8_t *)pixels+(y-first)*device.width*(device.bpp/8);
            unsigned n=device.width*(device.bpp/8), b=0;
            if (!((uintptr_t)src&3u))
                for (;b+4<=n;b+=4) {
                    uint32_t v=*(volatile const uint32_t *)(src+b);
                    dst[b]=(uint8_t)v; dst[b+1]=(uint8_t)(v>>8); dst[b+2]=(uint8_t)(v>>16); dst[b+3]=(uint8_t)(v>>24);
                }
            for (;b<n;b++) dst[b]=src[b];
        }
        if (windowed) vmm_revoke_mmio(capture_window,capture_capacity);
        /* fx-gamecursor2: screen reads exclude the software pointer. */
        if (!e) lsc_capture_patch(pixels,device.width*(device.bpp/8),first,rows);
        present_end_cpu(&r,borrowed);
    }
    presenter_unlock();
    return e;
}
int fbdev_capture(uint32_t generation, uint32_t *pixels, uint32_t capacity)
{
    if (!pixels) return -EINVAL;
    kmutex_lock(&presenter);
    unsigned height=device.height;
    int e=0;
    if (!live() || generation!=device.generation) e=-EIO;
    else if ((uint64_t)device.width*height*4>capacity) e=-EINVAL;
    presenter_unlock();
    return e ? e : fbdev_capture_rows(generation,0,height,pixels,capacity);
}

/* Source and destination already clipped together by the grant service. */
int fbdev_copy_to(const struct fb_device *d, const struct fb_rect *r, int32_t x, int32_t y)
{
    if (!d || !d->present) return -ENODEV;
    struct fb_rect dst = {x,y,r ? r->width : 0,r ? r->height : 0};
    if (!geometry_valid(d) || !fbdev_rect_valid(r) || !fbdev_rect_valid(&dst) ||
        r->x < 0 || r->y < 0 || x < 0 || y < 0 ||
        (uint32_t)(r->x+r->width) > d->width || (uint32_t)(r->y+r->height) > d->height ||
        (uint32_t)(x+r->width) > d->width || (uint32_t)(y+r->height) > d->height) return -EINVAL;
    if (!r->width || !r->height) return 0;
    struct fb_rect busy = dst;
    if (r->y < busy.y) busy.y = r->y;
    if (!present_begin(d, &busy)) return -EBUSY;
    if (d == &device && acceleration && (acceleration->capabilities(acceleration->ctx) & 1u)) {
        framebuffer_write_drain();
        int e = acceleration->copy_rect(acceleration->ctx,r,x,y);
        if (!e) display_driver_count(CIUKI_ENGINE_COPY, true);
        if (e != -EOPNOTSUPP) {
        (void)present_end(d,&busy,false);
        /* A partially executed overlapping blit has lost its original source.
         * Caller must rebuild destination from its authoritative RAM surface. */
        return e ? -EAGAIN : 0;
        }
    }
    if (d == &device && acceleration && (acceleration->sync(acceleration->ctx) || !acceleration->cpu_ready(acceleration->ctx))) {
        (void)present_end(d,&busy,false); return -EIO;
    }
    if (d == &device && acceleration && !acceleration->cpu_ready(acceleration->ctx)) {
        (void)present_end(d,&busy,false); return -EIO;
    }
    swdib_copy(d, r, x, y);
    if (d == &device) display_driver_count(CIUKI_ENGINE_COPY, false);
    (void)present_end(d,&busy,false);
    return 0;
}

int fbdev_accel_info(uint32_t generation, struct ciuki_accel_info *out)
{
    if (!out) return -EINVAL;
    if (changing) return -EBUSY;
    kmutex_lock(&presenter);
    int err = !live() ? -ENODEV : generation != device.generation ? -EAGAIN : 0;
    if (!err) {
        memset(out, 0, sizeof(*out));
        out->generation = device.generation;
        out->capabilities = fbdev_native_capabilities();
        if (!accel_initializing && adapter && adapter->snapshot) adapter->snapshot(out);
    }
    presenter_unlock();
    return err;
}

int fbdev_engine_info(uint32_t generation, struct ciuki_display_engine_info *out)
{
    if (!out) return -EINVAL;
    if (changing) return -EBUSY;
    kmutex_lock(&presenter);
    int e = !live() ? -ENODEV : generation != device.generation ? -EAGAIN : 0;
    if (!e) {
        display_driver_info(out);
        out->generation = device.generation;
        out->capabilities = fbdev_native_capabilities();
        out->cpu_ready = !acceleration || acceleration->cpu_ready(acceleration->ctx);
        if (accel_initializing) out->ready = out->native_used = out->capabilities = 0;
    }
    presenter_unlock();
    return e;
}

/* f2-92: the display service's engine requests wait for completion in
 * 1 ms slices. Between slices the presenter lock is released and the task
 * may be preempted; the request keeps its `drawing` claim (no CPU writer,
 * no console pixels) and accel_inflight (no mode change), so no other
 * writer can reach the LFB or the BCI meanwhile. */
static uint64_t validate_deadline;
static bool (*validate_cancel)(void *);
static void *validate_context;
static int accel_pause(void *arg)
{
    (void)arg;
    presenter_unlock();
    if (grants_display_yield) grants_display_yield();
    kmutex_lock(&presenter);
    if (batch_owner && g_cpu_tsc && g_tsc_per_ms) batch_slice_start=fb_read_tsc();
    if (validate_deadline && g_ticks >= validate_deadline) return -ETIMEDOUT;
    if (validate_cancel && validate_cancel(validate_context)) return -EINTR;
    return 0;
}
/* fx-gq3b: service_begin/end bracket one request's own engine claim. A
 * claim taken while another request still holds it (a sliced request
 * between two slices: accel_pause released the presenter, accel_inflight
 * and the pause hook stay its own) would end that claim at service_end.
 * Every caller checks first (admission, present_begin, or engine_claimed()
 * on the flip paths); a borrow is counted and recorded once. */
static uint32_t claim_borrows;
static void service_begin(void)
{
    framebuffer_write_drain();
    if (accel_inflight && !claim_borrows++)
        klog("[display] engine claim borrowed caller=%p", __builtin_return_address(0));
    accel_inflight = true; inflight_owner = g_current;
    if (acceleration && acceleration->set_pause) acceleration->set_pause(acceleration->ctx, accel_pause, 0);
}
static void service_end(void)
{
    if (acceleration && acceleration->set_pause) acceleration->set_pause(acceleration->ctx, 0, 0);
    accel_inflight = false; inflight_owner = 0;
}
/* The first write or offscreen use proves both through verify_write; caller holds the presenter lock and a drawing claim. */
static void verify_writes(void)
{
    if (!acceleration || !acceleration->verify_write || !(acceleration->capabilities(acceleration->ctx) & 1u)) return;
    service_begin();
    (void)acceleration->verify_write(acceleration->ctx);
    service_end();
}
/* Engine-only rows: [*first, end), 0 without an active offscreen lease. */
static uint32_t offscreen_end(uint32_t *first)
{
    uint32_t begin=0,end=0;
    if (!render3d_preparing && !render3d_pin_acceleration && acceleration && acceleration->offscreen &&
        (acceleration->capabilities(acceleration->ctx)&1u)) end=acceleration->offscreen(acceleration->ctx,&begin);
    if (first) *first=begin;
    batch_video_first=begin;batch_video_end=end;
    batch_video_generation=device.generation;batch_video_epoch=video_cache_epoch;batch_video_ops=acceleration;
    return end;
}
/* Visible rows, or a rectangle wholly inside the offscreen rows. */
static int row_band(int32_t y, uint32_t height, uint32_t first, uint32_t end)
{
    if (y < 0 || !height || height > INT32_MAX) return -1;
    uint64_t bottom = (uint64_t)(uint32_t)y + height;
    if (bottom <= device.height) return 0;
    if (end && (uint32_t)y >= first && bottom <= end) return 1;
    return -1;
}

extern bool pointer_track_position(uint32_t, int32_t *, int32_t *) __attribute__((weak));
/* fx-t31-ui: the motion-time pointer move (drivers/pointer_track.c), the
 * accel CURSOR_MOVE path without a request: same presenter lock, liveness,
 * generation and engine checks; a busy presenter or batch skips the move
 * (the desktop's next frame or the next motion moves it). */
int fbdev_cursor_track(uint32_t generation, int32_t x, int32_t y)
{
    if (!initialized || !device.present) return -ENODEV;
    if (changing) return -EBUSY;
    kmutex_lock(&presenter);
    int err = -ENODEV;
    struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
    if (!live()) goto done;
    /* fx-hlcursor: a lease's pointer also moves while a 3D client's claim
     * is parked (lsc_parked_claim); fx-gldemo2: the desktop's pointer too
     * (render3d_claim_parked). */
    if (accel_initializing || (accel_inflight && !(generation == device.generation && render3d_claim_parked()))) {
        /* fx-hlmenu4 round 2: the position is kept for the accelerator's ready. */
        if (accel_initializing && lsc_enqueue_track(generation,x,y)) { err = 0; goto done; }
        lsc_busy(generation); err = -EBUSY; goto done;
    }
    if (generation != device.generation) { err = -EAGAIN; goto done; }
    lsc_queue_apply();     /* fx-hlmenu4 round 2: what the accelerator's start kept, first */
    (void)lsc_promote();   /* fx-hltrain: the hardware cursor takes a pointer it could not show at its SET */
    if (lsc_track(generation,x,y,&err)) goto done;   /* fx-gamecursor2: the lease's software pointer */
    if (!acceleration || policy_software_cursor() || !(acceleration->capabilities(acceleration->ctx)&2u)) {
        err = -EOPNOTSUPP; goto done;
    }
    /* fx-hlcursor: the hardware cursor's position is a register write,
     * no pixel and no engine command: a parked 3D claim keeps its drawing
     * claim, the presenter held here keeps the client from resuming. */
    bool claimed = present_begin(&device,&busy);
    if (!claimed && !render3d_claim_parked()) { lsc_busy(generation); err = -EBUSY; goto done; }
    err = acceleration->cursor_move(acceleration->ctx,x,y);
    if (claimed) (void)present_end(&device,&busy,false);
    if (!err) lsc_hw_tracked(generation);
done:
    presenter_unlock();
    return err;
}

/* fx-deskaccel round 3, presenter held: row 0 shown again before anything
 * that draws it (a 3D client, the console or the next desktop after the
 * grant closes). A driver that faulted, stopped or set a mode since showed
 * row 0 itself (savage owner.c fault/stop_engine, SavageModeInit's
 * AdjustFrame); only the record is cleared then. */
static void scanout_home_locked(void)
{
    if (!scanout_row && !scanout_uncertain) return;
    if (acceleration && acceleration==scanout_ops && scanout_generation==device.generation && acceleration->flip &&
        (acceleration->capabilities(acceleration->ctx)&1u)) {
        if (acceleration->flip(acceleration->ctx,0,scanout_uncertain)) return;
    }
    scanout_uncertain=false;
    scanout_row=0; scanout_ops=0;
    fbdev_render3d_scanout(0,true);
}
void fbdev_scanout_home(void)
{
    kmutex_lock(&presenter);
    scanout_home_locked();
    presenter_unlock();
}
static int refresh_query(uint32_t which);   /* fx-deskaccel round 6: CIUKI_ACCEL_REFRESH */
/* fx-deskmotion2: EXA markers (abi.h CIUKI_ACCEL_COPY_MARK, WAIT_MARKER).
 * mark_seq is the last marker returned, mark_done the last one proven
 * complete; a marker is a 31-bit sequence, never 0. Presenter held. */
static uint32_t mark_seq, mark_done;
static bool marker_passed(uint32_t m) { return (int32_t)(m-mark_done)<=0; }
/* exaWaitSync before an access the engine's queued copy could race: the
 * accelerator's own bounded sync (Savage: owner.c sync_engine), which
 * quarantines an engine that does not finish. 0 or -EIO. */
static int marker_settle(void)
{
    const struct accel_ops *a=acceleration;
    if (mark_seq==mark_done || !a) { mark_done=mark_seq; return 0; }
    int e=a->sync(a->ctx);
    if (!e && !a->cpu_ready(a->ctx)) e=-EIO;
    if (!e) mark_done=mark_seq;
    return e ? -EIO : 0;
}
/* The copy of CIUKI_ACCEL_COPY with CIUKI_ACCEL_COPY_MARK: queued through
 * accel_ops.copy_mark, the marker returned (> 0). Rectangles validated by
 * the caller, as for copy_rect. */
static int copy_marked(const struct fb_rect *r, int32_t x, int32_t y)
{
    struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
    if (!present_begin(&device,&busy)) return -EBUSY;
    /* The sequence restarts only with nothing outstanding (after 2^31 copies). */
    if (mark_seq>=(uint32_t)INT32_MAX) {
        if (marker_settle()) { (void)present_end(&device,&busy,false); return -EAGAIN; }
        mark_seq=mark_done=0;
    }
    framebuffer_write_drain();
    int e=acceleration->copy_mark(acceleration->ctx,r,x,y);
    if (!e) {
        display_driver_count(CIUKI_ENGINE_COPY,true);
        e=(int)++mark_seq;
    } else e=-EAGAIN;   /* as fbdev_copy_to: the caller rebuilds from its RAM frame */
    (void)present_end(&device,&busy,false);
    return e;
}
static bool hw_cursor_same(const struct accel_cursor *c)
{
    return batch_cursor_shape && hw_cursor_loaded.ops==acceleration && hw_cursor_loaded.generation==device.generation &&
        hw_cursor_loaded.foreground==c->foreground_rgb && hw_cursor_loaded.background==c->background_rgb &&
        hw_cursor_loaded.native_foreground==c->foreground && hw_cursor_loaded.native_background==c->background &&
        !memcmp(hw_cursor_loaded.mask,c->mask,sizeof(c->mask)) && !memcmp(hw_cursor_loaded.image,c->image,sizeof(c->image));
}
static void hw_cursor_remember(const struct accel_cursor *c)
{
    hw_cursor_loaded.ops=acceleration; hw_cursor_loaded.generation=device.generation;
    hw_cursor_loaded.foreground=c->foreground_rgb; hw_cursor_loaded.background=c->background_rgb;
    hw_cursor_loaded.native_foreground=c->foreground; hw_cursor_loaded.native_background=c->background;
    memcpy(hw_cursor_loaded.mask,c->mask,sizeof(c->mask)); memcpy(hw_cursor_loaded.image,c->image,sizeof(c->image));
}
/* The cursor operations of fbdev_accel_request (CURSOR_SET, MOVE, SHOW),
 * presenter held, liveness, engine admission and generation checked.
 * fx-hlmenu4 round 2: also the replay of the requests queued during the
 * accelerator's start (lsc_queue_apply). *lease_hw: the lease's request
 * reached the hardware cursor (lsc_hw_count). */
static int cursor_request_locked(const struct ciuki_accel_request *q, bool *lease_hw)
{
    int err = -ENODEV;
    struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
    if (lsc_lease(q->generation)) {
        /* fx-gamecursor2: during a present lease a mode without a usable
         * hardware cursor shows the pointer in software (Windows 95 DDK
         * "Cursor Support": DIB engine cursor), and a colour pointer stays
         * in software until a two-colour shape hands it back. 1: continue
         * with the hardware cursor below. */
        bool hardware = acceleration && !policy_software_cursor() && (acceleration->capabilities(acceleration->ctx)&2u);
        if (hardware && q->operation != CIUKI_ACCEL_CURSOR_SET) (void)lsc_promote();   /* fx-hltrain */
        err = lsc_request(q,hardware);
        if (err != 1) return err;
        err = -ENODEV; *lease_hw = true;
    }
    if (!acceleration || policy_software_cursor() || !(acceleration->capabilities(acceleration->ctx)&2u)) {
        /* fx-accellost: the desktop hides a pointer it abandons before it
         * draws the software one; a quarantine may still owe that hide. */
        err=-EOPNOTSUPP;
        if (q->operation==CIUKI_ACCEL_CURSOR_SHOW && !q->colour && acceleration && acceleration->cursor_off) {
            if (!present_begin(&device,&busy)) return -EBUSY;
            err=acceleration->cursor_off(acceleration->ctx); hw_cursor_loaded.ops=0;
            (void)present_end(&device,&busy,false);
        }
        return err;
    }
    /* fx-hlcursor: a lease's hardware cursor through a parked 3D claim:
     * registers and the cursor's own image area only (fbdev_cursor_track).
     * fx-gldemo2: the desktop's hardware cursor likewise. */
    bool claimed = present_begin(&device,&busy);
    if (!claimed && !render3d_claim_parked()) { if (*lease_hw) lsc_busy(q->generation); return -EBUSY; }
    if (q->operation == CIUKI_ACCEL_CURSOR_SET) {
        struct accel_cursor cursor;
        memcpy(cursor.mask,q->cursor_mask,sizeof(cursor.mask)); memcpy(cursor.image,q->cursor_image,sizeof(cursor.image));
        cursor.foreground=lsc_native(q->colour); cursor.background=lsc_native(q->background);
        /* fx-gamecursor2: the exact colours for cursor colour registers that
         * take RGB (an 8-bpp lease's packed value is a palette index). */
        cursor.foreground_rgb=q->colour&0xffffffu; cursor.background_rgb=q->background&0xffffffu; cursor.exact_rgb=true;
        bool show=(q->rect.width & CIUKI_CURSOR_SET_SHOW)!=0;
        if (hw_cursor_same(&cursor)) {
            /* fx-hltrain round 2: the shape is on the chip already. */
            if (*lease_hw) lsc_hw_same(q->generation);
            err=show ? 0 : acceleration->cursor_show(acceleration->ctx,false);
        } else {
            err=acceleration->cursor_show(acceleration->ctx,false);
            if (!err) err=acceleration->cursor_set(acceleration->ctx,&cursor);
            if (!err) { batch_cursor_shape=true; hw_cursor_remember(&cursor); } else hw_cursor_loaded.ops=0;
        }
        if (!err && show) {
            /* fx-t31-ui review: the next animation frame, shown at once at
             * the tracker's position (or the request's). */
            int32_t x=q->rect.dst_x, y=q->rect.dst_y;
            if (pointer_track_position) (void)pointer_track_position(device.generation,&x,&y);
            err=acceleration->cursor_move(acceleration->ctx,x,y);
            if (!err) err=acceleration->cursor_show(acceleration->ctx,true);
        }
    } else if (q->operation == CIUKI_ACCEL_CURSOR_MOVE) {
        /* fx-t31-ui: while the motion-time tracker is armed it owns the
         * position: the desktop's frame may lag the motion it has not read
         * yet, and must not pull the pointer back to an older place. */
        int32_t x=q->rect.dst_x, y=q->rect.dst_y;
        if (pointer_track_position) (void)pointer_track_position(device.generation,&x,&y);
        err=acceleration->cursor_move(acceleration->ctx,x,y);
    }
    else err=acceleration->cursor_show(acceleration->ctx,q->colour!=0);
    if (claimed) (void)present_end(&device,&busy,false);
    return err;
}
int fbdev_accel_request(const struct ciuki_accel_request *q)
{
    if (!q || q->size != sizeof(*q) || (q->operation > CIUKI_ACCEL_OFFSCREEN && q->operation!=CIUKI_ACCEL_CACHE_EPOCH &&
        q->operation!=CIUKI_ACCEL_VBLANK && q->operation!=CIUKI_ACCEL_FLIP && q->operation!=CIUKI_ACCEL_REFRESH &&
        q->operation!=CIUKI_ACCEL_COPY_MARK && q->operation!=CIUKI_ACCEL_WAIT_MARKER) ||
        q->operation == CIUKI_ACCEL_WRITE) return -EINVAL;
    if (changing) return -EBUSY;
    kmutex_lock(&presenter);
    int err = -ENODEV;
    bool lease_hw = false;   /* fx-hlcursor: a lease's request the hardware cursor answers */
    bool cursor_request = q->operation == CIUKI_ACCEL_CURSOR_SET || q->operation == CIUKI_ACCEL_CURSOR_MOVE ||
                          q->operation == CIUKI_ACCEL_CURSOR_SHOW;
    if (!live()) goto done;
    /* fx-gldemo2 (T23 upd12q boot 70: Graphics Demo's windowed cube on the
     * Savage's Mesa path, whose claim stayed parked while it rendered): the
     * desktop's hardware pointer is CRTC registers and the cursor's own image
     * area, as a lease's (fx-hlcursor), so its requests pass a parked claim
     * too; refused, the pointer stood still for as long as the cube spun.
     * CACHE_EPOCH reads a counter: the desktop learns that the 3D heap took
     * the off-screen rows (fbdev_render3d_cache) while the claim is held,
     * instead of copying from rows that are no longer its own. */
    if ((accel_inflight || accel_initializing) && q->operation != CIUKI_ACCEL_QUERY &&
        q->operation != CIUKI_ACCEL_CACHE_EPOCH &&
        !(cursor_request && !accel_initializing && q->generation == device.generation && render3d_claim_parked())) {
        /* fx-hlmenu4 round 2 (T23 upd13r boot 151, lease 31239: the Savage's
         * start took 1.5 s after the grant, "busy=149", the desktop's
         * "refused=6 last_error=-16"): a lease's pointer request during the
         * accelerator's start is kept, the latest shape, position and
         * visibility winning, and applied once the accelerator is ready
         * (lsc_queue_apply), as Windows 9x loads the display driver and its
         * hardware before the first SetCursor reaches it (Windows 95 DDK
         * "Cursor Support"); refused, the pointer stood still. */
        if (cursor_request && accel_initializing && lsc_enqueue(q)) { err = 0; goto done; }
        if (cursor_request) lsc_busy(q->generation);
        err = -EBUSY; goto done;
    }
    if (q->generation != device.generation) { err = -EAGAIN; goto done; }
    if (q->operation==CIUKI_ACCEL_CACHE_EPOCH) { err=(int)video_cache_epoch; goto done; }
    if (q->operation==CIUKI_ACCEL_REFRESH) { err=refresh_query(q->colour); goto done; }
    if (q->operation==CIUKI_ACCEL_WAIT_MARKER) {
        /* fx-deskmotion2: EXA WaitMarker (abi.h). A marker never returned is
         * refused; one already proven, or no engine any more, returns 0. */
        uint32_t m=q->colour;
        if (!m || m>(uint32_t)INT32_MAX || (int32_t)(m-mark_seq)>0) { err=-EINVAL; goto done; }
        if (marker_passed(m) || !acceleration) { err=0; goto done; }
        struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
        if (!present_begin(&device,&busy)) { err=-EBUSY; goto done; }
        uint64_t start=fb_read_tsc();
        service_begin();
        err=marker_settle();
        service_end();
        if (!err) {
            uint64_t cycles=fb_read_tsc()-start, us=g_tsc_per_ms ? cycles*1000u/g_tsc_per_ms : 0;
            err=us>INT32_MAX ? INT32_MAX : (int)us;
        }
        (void)present_end(&device,&busy,false);
        goto done;
    }
    if (q->operation==CIUKI_ACCEL_VBLANK) {
        /* fx-deskaccel: the DDX's own retrace wait, under the presenter lock
         * so no engine request or CPU present interleaves. */
        if (!acceleration || !acceleration->wait_vblank || !(acceleration->capabilities(acceleration->ctx)&1u)) {
            err=-EOPNOTSUPP; goto done;
        }
        struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
        if (!present_begin(&device,&busy)) { err=-EBUSY; goto done; }
        uint64_t start=fb_read_tsc();
        err=acceleration->wait_vblank(acceleration->ctx);
        if (!err) {
            uint64_t cycles=fb_read_tsc()-start, us=g_tsc_per_ms ? cycles*1000u/g_tsc_per_ms : 0;
            err=us>INT32_MAX ? INT32_MAX : (int)us;
        }
        (void)present_end(&device,&busy,false);
        goto done;
    }
    if (q->operation==CIUKI_ACCEL_FLIP) {
        /* fx-deskaccel round 3: page flip (abi.h). The page is the visible
         * frame or wholly inside the engine-only rows of the current epoch. */
        if (!acceleration || !acceleration->flip || !(acceleration->capabilities(acceleration->ctx)&1u)) {
            err=-EOPNOTSUPP; goto done;
        }
        if (q->rect.dst_y<0 || q->rect.dst_x || q->rect.width!=device.width || q->rect.height!=device.height) {
            err=-EINVAL; goto done;
        }
        uint32_t row=(uint32_t)q->rect.dst_y;
        if (row) {
            uint32_t first=0, end=offscreen_end(&first);
            if (row_band(q->rect.dst_y,device.height,first,end)<=0) { err=-EINVAL; goto done; }
            if (q->background!=video_cache_epoch) { err=-EAGAIN; goto done; }
        }
        struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
        if (!present_begin(&device,&busy)) { err=-EBUSY; goto done; }
        uint64_t start=fb_read_tsc();
        err=acceleration->flip(acceleration->ctx,row,true);
        if (!err) {
            scanout_row=row; scanout_ops=row ? acceleration : 0; scanout_generation=device.generation;
            uint64_t cycles=fb_read_tsc()-start, us=g_tsc_per_ms ? cycles*1000u/g_tsc_per_ms : 0;
            err=us>INT32_MAX ? INT32_MAX : (int)us;
        }
        (void)present_end(&device,&busy,false);
        goto done;
    }
    if (q->operation == CIUKI_ACCEL_QUERY) {
        err = (int)fbdev_native_capabilities();
        /* fx-deskmotion2: the driver queues marked copies (abi.h). */
        if ((err&1) && acceleration && acceleration->copy_mark) err|=(int)CIUKI_ACCEL_CAP_MARKERS;
        /* fx-animfluid round 4: off-screen WRITEs are write-combined CPU copies (abi.h). */
        if ((err&1) && acceleration && acceleration->offscreen_cpu) {
            uint32_t of=0, oe=0, pitch=0;
            uint32_t first=0, end=offscreen_end(&first);
            if (end && acceleration->offscreen_cpu(acceleration->ctx,&of,&oe,&pitch) && of==first && oe==end &&
                pitch==device.pitch) err|=(int)CIUKI_ACCEL_CAP_OFFSCREEN_WC;
        }
        goto done;
    }
    if (q->operation == CIUKI_ACCEL_OFFSCREEN) {
        struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
        if (!present_begin(&device,&busy)) { err = -EBUSY; goto done; }
        verify_writes();
        (void)present_end(&device,&busy,false);
        uint32_t first = 0, end = offscreen_end(&first);
        err = end > first && end < 65536u ? (int)((end << 16) | first) : 0; goto done;
    }
    if (q->operation == CIUKI_ACCEL_COPY || q->operation == CIUKI_ACCEL_COPY_MARK) {
        struct ciuki_rect c = q->rect;
        if (!c.width || !c.height) {
            /* Empty copies keep the original strict screen validation. */
            if (c.width > INT32_MAX || c.height > INT32_MAX || c.src_x < 0 || c.src_y < 0 ||
                c.dst_x < 0 || c.dst_y < 0 || (uint64_t)(uint32_t)c.src_x+c.width > device.width ||
                (uint64_t)(uint32_t)c.src_y+c.height > device.height || (uint64_t)(uint32_t)c.dst_x+c.width > device.width ||
                (uint64_t)(uint32_t)c.dst_y+c.height > device.height) { err=-EINVAL; goto done; }
            struct fb_rect r = {c.src_x,c.src_y,(int32_t)c.width,(int32_t)c.height};
            err = fbdev_copy_to(&device,&r,c.dst_x,c.dst_y); goto done;
        }
        uint32_t first = 0, end = offscreen_end(&first);
        /* Avoid a dependency on process code: strict bounded rectangles. */
        int sb = c.width > INT32_MAX || c.src_x < 0 || (uint64_t)(uint32_t)c.src_x + c.width > device.width ?
            -1 : row_band(c.src_y, c.height, first, end);
        int db = c.width > INT32_MAX || c.dst_x < 0 || (uint64_t)(uint32_t)c.dst_x + c.width > device.width ?
            -1 : row_band(c.dst_y, c.height, first, end);
        if ((sb>0 || db>0) && q->background!=video_cache_epoch) { err=-EAGAIN; goto done; }
        if (sb < 0 || db < 0) { err = -EINVAL; goto done; }
        struct fb_rect r = {c.src_x,c.src_y,(int32_t)c.width,(int32_t)c.height};
        service_begin();
        /* fx-deskmotion2: a marked copy returns before the engine finishes. */
        if (q->operation==CIUKI_ACCEL_COPY_MARK && acceleration && acceleration->copy_mark &&
            (acceleration->capabilities(acceleration->ctx)&1u)) err = copy_marked(&r,c.dst_x,c.dst_y);
        else if (!sb && !db) err = fbdev_copy_to(&device,&r,c.dst_x,c.dst_y);
        else {
            /* An engine-only endpoint has no CPU path: the caller
             * reconstructs from its RAM frame after -EAGAIN. */
            struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
            if (!present_begin(&device,&busy)) err = -EBUSY;
            else {
                err = acceleration->copy_rect(acceleration->ctx,&r,c.dst_x,c.dst_y) ? -EAGAIN : 0;
                if (!err) display_driver_count(CIUKI_ENGINE_COPY,true);
                (void)present_end(&device,&busy,false);
            }
        }
        service_end();
        goto done;
    }
    if (q->operation == CIUKI_ACCEL_FILL || q->operation == CIUKI_ACCEL_PATTERN) {
        if (q->rect.width > INT32_MAX || q->rect.height > INT32_MAX) { err=-EINVAL; goto done; }
        struct fb_rect r = {q->rect.dst_x,q->rect.dst_y,(int32_t)q->rect.width,(int32_t)q->rect.height};
        if (q->operation == CIUKI_ACCEL_FILL) {
            service_begin(); err=fbdev_fill_to(&device,&r,q->colour); service_end(); goto done;
        }
        struct fb_rect c;
        if (!fbdev_rect_valid(&r)) { err=-EINVAL; goto done; }
        if (!clip(&device,&r,&c)) { err=0; goto done; }
        if (!present_begin(&device,&c)) { err=-EBUSY; goto done; }
        service_begin();
        err=acceleration && (acceleration->capabilities(acceleration->ctx)&1u) && acceleration->pattern_rect ? acceleration->pattern_rect(acceleration->ctx,&c,q->pattern,swdib_pack(&device,q->colour),swdib_pack(&device,q->background)) : -EOPNOTSUPP;
        if (!err) display_driver_count(CIUKI_ENGINE_PATTERN, true);
        service_end();
        if (err && (!acceleration || (!acceleration->sync(acceleration->ctx) && acceleration->cpu_ready(acceleration->ctx)))) {
            swdib_pattern(&device,&c,q->pattern,swdib_pack(&device,q->colour),swdib_pack(&device,q->background));
            display_driver_count(CIUKI_ENGINE_PATTERN, false);
            err=0;
        }
        (void)present_end(&device,&c,false); goto done;
    }
    /* fx-hlmenu4 round 2: a request queued during the accelerator's start
     * goes first (the latest state wins), then this one. */
    lsc_queue_apply();
    /* fx-hlmenu4 round 4: a kept pointer that did not reach the screen is
     * reported at the desktop's next MOVE/SHOW of the lease (-ESTALE). */
    if (cursor_request && (err=lsc_resend_check(q))) goto done;
    err=cursor_request_locked(q,&lease_hw);
done:
    if (lease_hw) lsc_hw_count(q,err);
    presenter_unlock();
    display_driver_record();
    return err;
}

/* fx-animfluid round 4: an off-screen band (inside [first, end)) written by
 * the CPU through the driver's write-combined alias (accel_ops.offscreen_cpu)
 * after the engine's queued work completed: xorg-server EXA's exaCopyDirty
 * falls back to exaMemcpyBox into the linear aperture after
 * ExaDoPrepareAccess -> exaWaitSync (exa_migration_classic.c, exa.c). `rows`
 * holds native pixels (swdib_convert ran); only `c` (inside dst) is written.
 * Presenter held, inside present_begin. 0, or -EOPNOTSUPP when the driver
 * has no such alias for these rows, -EIO when the engine is not idle. */
static uint64_t offscreen_cpu_bands, offscreen_cpu_bytes;
static int offscreen_cpu_write(const struct fb_rect *dst, const struct fb_rect *c, const void *rows, uint32_t stride,
                               uint32_t first, uint32_t end)
{
    const struct accel_ops *a = acceleration;
    uint32_t of = 0, oe = 0, pitch = 0, bpp = device.bpp / 8u;
    uint8_t *base = a && a->offscreen_cpu ? a->offscreen_cpu(a->ctx, &of, &oe, &pitch) : 0;
    if (!base || of != first || oe != end || pitch != device.pitch || !bpp || c->x < 0 || c->y < (int32_t)first ||
        (uint64_t)(uint32_t)c->y + (uint32_t)c->height > end ||
        (uint64_t)(uint32_t)c->x + (uint32_t)c->width > device.width) return -EOPNOTSUPP;
    if (marker_settle()) return -EIO;
    if (!a->cpu_ready(a->ctx) && (a->sync(a->ctx) || !a->cpu_ready(a->ctx))) return -EIO;
    size_t bytes = (size_t)(uint32_t)c->width * bpp;
    for (int32_t y = 0; y < c->height; y++) {
        const uint8_t *src = (const uint8_t *)rows + (size_t)(c->y - dst->y + y) * stride + (size_t)(c->x - dst->x) * bpp;
        uint8_t *out = base + (size_t)((uint32_t)(c->y + y) - first) * pitch + (size_t)(uint32_t)c->x * bpp;
        memcpy(out, src, bytes);
    }
    framebuffer_write_drain();   /* the engine may read these rows next (a COPY) */
    offscreen_cpu_bytes += (uint64_t)bytes * (uint32_t)c->height;
    /* The first band, then at 1024, 4096, 16384... bands (logarithmic volume). */
    uint64_t n = ++offscreen_cpu_bands;
    if (n == 1 || (n >= 1024 && !(n & (n - 1)) && (n & 0x5555555555555555ull)))
        klog("[display] offscreen-write path=cpu-wc first_row=%u end_row=%u pitch=%u bands=%llu bytes=%llu",
             first, end, pitch, (unsigned long long)n, (unsigned long long)offscreen_cpu_bytes);
    return 0;
}

/* f2-92 CIUKI_ACCEL_WRITE, one band: `rows` holds dst->height rows of
 * dst->width 0xXXRRGGBB pixels, `stride` bytes apart, in kernel memory the
 * caller filled outside every lock; it is converted in place to the native
 * format. Only pixels inside `limit` (already clipped by the caller) are
 * written. Returns 0 when the engine wrote the band, 1 when the CPU did
 * (visible rows, engine absent or failed after a proven idle), -EAGAIN for
 * offscreen rows the engine could not write. */
int fbdev_accel_write_epoch(uint32_t generation, const struct fb_rect *dst, const struct fb_rect *limit,
                      void *rows, uint32_t stride, uint32_t epoch)
{
    if (!dst || !limit || !rows || !fbdev_rect_valid(dst) || !fbdev_rect_valid(limit) ||
        dst->x < 0 || dst->y < 0 || dst->width <= 0 || dst->height <= 0 ||
        (uint64_t)(uint32_t)dst->width * 4u > stride || (stride & 3u)) return -EINVAL;
    if (changing) return -EBUSY;
    kmutex_lock(&presenter);
    int err = -ENODEV;
    if (!live()) goto done;
    if (accel_inflight || accel_initializing) { err = -EBUSY; goto done; }
    if (generation != device.generation) { err = -EAGAIN; goto done; }
    struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
    if (!present_begin(&device,&busy)) { err = -EBUSY; goto done; }
    verify_writes();
    uint32_t first = 0, end = offscreen_end(&first);
    int band = (uint64_t)(uint32_t)dst->x + (uint32_t)dst->width > device.width ? -1 :
        row_band(dst->y, (uint32_t)dst->height, first, end);
    if (band>0 && epoch!=video_cache_epoch) { err=-EAGAIN; (void)present_end(&device,&busy,false); goto done; }
    if (band < 0) { err = -EINVAL; (void)present_end(&device,&busy,false); goto done; }
    struct fb_rect c = *dst;
    {
        int64_t x1 = (int64_t)c.x + c.width, y1 = (int64_t)c.y + c.height;
        if (limit->x > c.x) c.x = limit->x;
        if (limit->y > c.y) c.y = limit->y;
        if ((int64_t)limit->x + limit->width < x1) x1 = (int64_t)limit->x + limit->width;
        if ((int64_t)limit->y + limit->height < y1) y1 = (int64_t)limit->y + limit->height;
        if (x1 <= c.x || y1 <= c.y) { err = 0; (void)present_end(&device,&busy,false); goto done; }
        c.width = (int32_t)(x1 - c.x); c.height = (int32_t)(y1 - c.y);
    }
    swdib_convert(&device, dst, rows, stride);
    /* fx-animfluid round 4: off-screen rows by a write-combined CPU copy
     * where the driver maps them so (a successful engine write's answer: 0);
     * otherwise the engine's host-data path below. */
    if (band > 0 && !offscreen_cpu_write(dst, &c, rows, stride, first, end)) {
        display_driver_count(CIUKI_ENGINE_WRITE, false);
        (void)present_end(&device,&busy,false);
        err = 0;
        goto done;
    }
    if (acceleration && acceleration->write_rect && (acceleration->capabilities(acceleration->ctx) & 1u) &&
        (!acceleration->verify_write || !acceleration->verify_write(acceleration->ctx))) {
        service_begin();
        err = acceleration->write_rect(acceleration->ctx, dst, &c, rows, stride);
        service_end();
        if (!err) { display_driver_count(CIUKI_ENGINE_WRITE, true); (void)present_end(&device,&busy,false); goto done; }
    }
    if (band) { err = -EAGAIN; (void)present_end(&device,&busy,false); goto done; }
    if (acceleration && (acceleration->sync(acceleration->ctx) || !acceleration->cpu_ready(acceleration->ctx))) {
        err = -EIO; (void)present_end(&device,&busy,false); goto done;
    }
    swdib_write(&device, dst, &c, rows, stride);
    display_driver_count(CIUKI_ENGINE_WRITE, false);
    (void)present_end(&device,&busy,false);
    err = 1;
done:
    presenter_unlock();
    display_driver_record();
    return err;
}
int fbdev_accel_write(uint32_t generation,const struct fb_rect *dst,const struct fb_rect *limit,
                       void *rows,uint32_t stride)
{ return fbdev_accel_write_epoch(generation,dst,limit,rows,stride,0); }


/* No calls to the software-dispatch wrappers below: a pass proves native
 * execution. Only a small saved visible block is read, under exclusive
 * drawing ownership and after idle. Cursor evidence belongs to selftest. */
int fbdev_accel_validate(uint64_t deadline, bool (*cancel)(void *), void *ctx, uint32_t *tested)
{
    if (!tested) return -EINVAL;
    *tested=0;
    if (g_ticks>=deadline) return -ETIMEDOUT;
    if (cancel && cancel(ctx)) return -EINTR;
    const char *why;
    if (display_accel_disabled(&why)) return -EOPNOTSUPP;
    kmutex_lock(&presenter);
    int e=-EOPNOTSUPP;
    if (!live() || accel_initializing || accel_inflight || !acceleration ||
        !(acceleration->capabilities(acceleration->ctx)&1u) || device.width<16 || device.height<16) goto unlock;
    struct fb_rect block={0,0,16,16};
    if (!present_begin(&device,&block)) { e=-EBUSY; goto unlock; }
    validate_deadline=deadline; validate_cancel=cancel; validate_context=ctx;
    service_begin();
    uint8_t saved[16*16*4], reference[16*16*4];
    uint32_t upload[16*16];
    unsigned bytes=device.bpp/8;
    struct fb_device ref=device; ref.width=ref.height=16; ref.pitch=16*bytes;
    ref.size=16*ref.pitch; ref.mapped=reference;
    bool saved_ok=false;
    e=acceleration->sync(acceleration->ctx);
    if (e || !fbdev_cpu_ready()) { e=-EIO; goto finish; }
    for (unsigned y=0;y<16;y++) memcpy(saved+y*ref.pitch,device.mapped+y*device.pitch,ref.pitch);
    memcpy(reference,saved,ref.size); saved_ok=true;
    for (unsigned op=0;op<5;op++) {
        if (g_ticks>=deadline || (cancel && cancel(ctx))) { e=g_ticks>=deadline ? -ETIMEDOUT : -EINTR; break; }
        framebuffer_write_drain();
        unsigned kind;
        struct fb_rect source={0,0,12,12};
        if (!op) {
            uint32_t colour=swdib_pack(&device,0x36a5e7);
            swdib_fill(&ref,&block,colour); kind=CIUKI_ENGINE_FILL;
            e=acceleration->fill_rect(acceleration->ctx,&block,colour);
            if (!e) {
                struct fb_rect seed={0,0,4,4};
                uint32_t contrasting=swdib_pack(&device,0xcb7123);
                swdib_fill(&ref,&seed,contrasting);
                e=acceleration->fill_rect(acceleration->ctx,&seed,contrasting);
            }
        } else if (op==1 || op==2) {
            if (op==2) source.x=source.y=4;
            int dst=op==1 ? 4 : 0;
            swdib_copy(&ref,&source,dst,dst); kind=CIUKI_ENGINE_COPY;
            e=acceleration->copy_rect(acceleration->ctx,&source,dst,dst);
        } else if (op==3) {
            if (!acceleration->pattern_rect) continue;
            const uint8_t pattern[8]={0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81};
            uint32_t fg=swdib_pack(&device,0x12c456), bg=swdib_pack(&device,0xd73491);
            swdib_pattern(&ref,&block,pattern,fg,bg); kind=CIUKI_ENGINE_PATTERN;
            e=acceleration->pattern_rect(acceleration->ctx,&block,pattern,fg,bg);
        } else {
            if (!acceleration->write_rect) continue;
            if (acceleration->verify_write && acceleration->verify_write(acceleration->ctx)) { e=-EIO; break; }
            for (unsigned i=0;i<ARRAY_SIZE(upload);i++) upload[i]=i*34571u;
            swdib_convert(&ref,&block,upload,16*4);
            swdib_write(&ref,&block,&block,upload,16*4); kind=CIUKI_ENGINE_WRITE;
            e=acceleration->write_rect(acceleration->ctx,&block,&block,upload,16*4);
        }
        /* A family may upload only to its owned offscreen heap. A clean
         * refusal of this visible diagnostic leaves that operation untested;
         * it never requests a CPU replay. Submitted faults still stop. */
        if (e==-EOPNOTSUPP) { e=0; continue; }
        if (e) break;
        e=acceleration->sync(acceleration->ctx);
        if (e || !fbdev_cpu_ready()) { e=-EIO; break; }
        for (unsigned y=0;y<16;y++) if (memcmp(reference+y*ref.pitch,device.mapped+y*device.pitch,ref.pitch)) {
            video_pixel_mismatch(); break;
        }
        if (e) break;
        *tested|=1u<<kind;
    }
    /* fx-hostfail: per-operation refusals (fx-hlaccel round 2) leave single
     * operations untested, but a driver that refused every operation proved
     * nothing. The H page reports that as a skip and the family selftests as
     * a refusal, never as a pass (the f2-101 contract). */
    if (!e && !*tested) e=-EOPNOTSUPP;
    if (saved_ok && !acceleration->sync(acceleration->ctx) && fbdev_cpu_ready()) {
        for (unsigned y=0;y<16;y++) memcpy(device.mapped+y*device.pitch,saved+y*ref.pitch,ref.pitch);
        framebuffer_write_drain();
    } else e=-EIO;
finish:
    service_end(); validate_deadline=0; validate_cancel=0; validate_context=0;
    if (e && e!=-EOPNOTSUPP && adapter && adapter->quarantine) {
        accel_block();
        adapter->quarantine("native_comparison_failed");
        const struct accel_ops *guard=adapter->fallback ? adapter->fallback() : acceleration;
        if (guard) acceleration=guard;
    }
    (void)present_end(&device,&block,false);
unlock:
    presenter_unlock();
    display_driver_record();
    return e;
}
/* fx-kmod K2 (KM11 "Hardware check and Self-test ... keep today's
 * choices"): the hardware check tests the bound adapter's accelerator. When
 * that adapter is a module stub, the module is loaded first, inside the
 * stub's keyed attempt as the marker worker loads it (DM8 status, BEGIN,
 * load, probe, commit), and the attempt is cleared after probe (a load-only
 * attempt, KM8); the driver's own check markers follow. Hardware-check task,
 * no presenter held. 0: `adapter` is a loaded provider (or was no stub);
 * -EIO: a retained or unavailable attempt (nothing loaded); -EOPNOTSUPP: the
 * load or the probe was refused (the stub is excluded for this boot). */
static int diagnostic_stub_load(struct vfs *vfs)
{
    const struct display_driver *stub = adapter;
    if (!stub || !fb_stub(stub)) return 0;
    const struct pci_func *pci = display_driver_owner();
    if (!pci || !kmod_bind || !stub->id || !display_attempt_marker) return -EOPNOTSUPP;
    accel_vfs = vfs;
    bool retained = false, previous = false;
    int status = display_attempt_prepare(vfs, stub, pci, false, &retained);
    if (status || retained) return -EIO;
    if (display_attempt_marker(vfs, stub->id, pci->vendor, pci->device, 0, false, &previous, 0) || previous)
        return -EIO;
    stub_attempt_open = true;
    evidence_text(stub_attempt_id, sizeof(stub_attempt_id), stub->id);
    stub_attempt_vendor = pci->vendor; stub_attempt_device = pci->device;
    struct kmod_device dev = {.kind = KMOD_DEVICE_PCI, .bus = pci->bus, .dev = pci->dev, .fn = pci->fn,
        .vendor = pci->vendor, .device = pci->device};
    struct kmod_binding binding = KMOD_BINDING_NONE;
    const void *ops = 0;
    struct kmod_error err = {0};
    int e = kmod_bind((uint32_t)display_driver_stub_provider(stub), &dev, KMOD_CONTEXT_DISPLAY, &binding, &ops, &err);
    const struct display_driver *real = e ? 0 : ops;
    if (real && real->probe && !real->probe(pci)) {
        if (kmod_binding_reject) kmod_binding_reject(binding, "probe");
        real = 0;
    }
    if (!real) {
        stub_attempt_clear();
        if (display_driver_stub_exclude) display_driver_stub_exclude(stub);
        klog("[accel] diagnostic driver=%s reason=module_%s", stub->id,
             !e ? "probe" : kmod_reason_name ? kmod_reason_name(err.reason) : "refused");
        return -EOPNOTSUPP;
    }
    (void)display_driver_commit(stub, real, (struct display_binding_ref){binding.index, binding.generation});
    if (kmod_binding_commit) kmod_binding_commit(binding);
    kmutex_lock(&presenter);
    adapter = real;
    presenter_unlock();
    stub_attempt_clear();
    return 0;
}
int fbdev_accel_stub_load(struct vfs *vfs)
{
    if (!(g_boot.flags & CBI_F_HW_CHECK) || !initialized) return -EPERM;
    if (acceleration || accel_marker_task || accel_queued || accel_initializing || accel_blocked) return -EBUSY;
    adapter = display_driver_bind(&device);
    return diagnostic_stub_load(vfs);
}
int fbdev_accel_diagnostic(struct vfs *vfs, uint64_t deadline, bool (*cancel)(void *), void *ctx, uint32_t *tested)
{
    if (!(g_boot.flags & CBI_F_HW_CHECK)) return -EPERM;
    const char *why;
    if (display_accel_disabled(&why)) return -EOPNOTSUPP;
    if (!tested) return -EINVAL;
    *tested=0;
    if (g_ticks>=deadline) return -ETIMEDOUT;
    if (cancel && cancel(ctx)) return -EINTR;
    /* No cursor-state export exists for restoring an arbitrary live owner's
     * shape/position. Diagnostics use only their own fresh activation. */
    if (acceleration) return -EBUSY;
    if (!acceleration) {
        if (accel_marker_task || accel_queued || accel_initializing || accel_blocked) return -EBUSY;
        adapter=display_driver_bind(&device);
        int loaded=diagnostic_stub_load(vfs);   /* fx-kmod K2: a stub's module first */
        if (loaded) return loaded;
        if (!adapter || !adapter->eligible || !adapter->eligible(&device)) return -EOPNOTSUPP;
        accel_vfs=vfs;
        if (!adapter->attempt_begin || adapter->attempt_begin(vfs)) return -EIO;
        /* Diagnostics own hardware too: persist before start or comparison,
         * even though their startup marker ends as soon as start succeeds. */
        if (runtime_begin()) {
            if (adapter->attempt_end) (void)adapter->attempt_end(vfs);
            accel_block();
            display_driver_software("marker_unavailable");
            return -EIO;
        }
        kwait_init(&accel_marker_wait);
        accel_queued=true;
        accel_initialize();
        accel_marker_run(); /* clear/status I/O, outside presenter */
    }
    int e=fbdev_accel_validate(deadline,cancel,ctx,tested);
    kmutex_lock(&presenter);
    if (!e && acceleration && (acceleration->capabilities(acceleration->ctx)&2u)) {
        struct fb_rect busy={0,0,(int32_t)device.width,(int32_t)device.height};
        if (!present_begin(&device,&busy)) e=-EBUSY;
        else {
            service_begin();
            e=adapter->cursor_test ? adapter->cursor_test(acceleration,deadline,cancel,ctx) : -EOPNOTSUPP;
            service_end();
            if (!e) *tested|=DISPLAY_CHECK_CURSOR;
            (void)present_end(&device,&busy,false);
        }
    }
    if (acceleration) {
        int stop=accel_stop(acceleration);
        if (!stop) { acceleration=0; runtime_marker.stopped=true; }
        else {
            if (stop!=-EBUSY && stop!=-EAGAIN && stop!=-EINTR) runtime_marker.failed=true;
            accel_block(); e=-EIO;
        }
    }
    presenter_unlock();
    int retired=runtime_retire(); /* storage I/O outside presenter */
    return e ? e : retired;
}

void fbdev_cursor_hide(void)
{
    kmutex_lock(&presenter);
    if (acceleration && !changing && !accel_inflight) {
        /* fx-accellost: a lease or grant also takes the cursor a quarantine owes. */
        if (acceleration->capabilities(acceleration->ctx)&2u) (void)acceleration->cursor_show(acceleration->ctx,false);
        else if (acceleration->cursor_off) { (void)acceleration->cursor_off(acceleration->ctx); hw_cursor_loaded.ops=0; }
    }
    presenter_unlock();
}

int display_monitor_power_native(int mode)
{
    int e=-EOPNOTSUPP;
    kmutex_lock(&presenter);
    if (acceleration && acceleration->dpms) {
        /* fx-followups8 (fx-m64true review R4): a mode change or a 2D operation in flight is a refusal for a
         * moment (-EBUSY: the caller asks again), no answer about the driver, which has no DPMS (-EOPNOTSUPP). */
        if (changing || accel_inflight) e=-EBUSY;
        else e=acceleration->dpms(acceleration->ctx,mode);
    }
    presenter_unlock();
    return e;
}

/* fx-selftest2 (fbdev.h). The presenter excludes the desktop's cursor
 * requests, so the driver's CRTC read-back cannot interleave with them; a
 * mode change, an engine request between its slices or a batch owner keeps
 * the read-back out (cursor -EBUSY). */
int fbdev_selftest(struct fbdev_selftest *out, bool read_cursor)
{
    *out = (struct fbdev_selftest){.cursor = -ENODEV};
    if (!initialized) return -ENODEV;
    kmutex_lock(&presenter);
    out->initialized = true;
    out->initializing = accel_initializing; out->queued = accel_queued;
    out->blocked = accel_blocked; out->quarantine_block = quarantine_block;
    out->accelerated = acceleration && !accel_initializing;
    out->capabilities = out->accelerated ? acceleration->capabilities(acceleration->ctx) : 0;
    uint32_t first = 0, end = out->accelerated ? offscreen_end(&first) : 0;
    out->offscreen_rows = end > first ? end - first : 0;
    out->blocks = evidence.blocks; out->quarantine_latches = evidence.quarantine_latches;
    out->stop_failures = evidence.stop_failures; out->stop_refused = evidence.stop_refused;
    out->stop_unsafe = evidence.stop_unsafe; out->stop_abandoned = evidence.stop_abandoned;
    out->stop_retried = evidence.stop_retried;
    out->last_stop_error = evidence.last_stop_error;
    out->recover_scheduled = __atomic_load_n(&evidence.recover_scheduled, __ATOMIC_RELAXED);
    out->recover_refused = __atomic_load_n(&evidence.recover_refused, __ATOMIC_RELAXED);
    out->last_recover_error = __atomic_load_n(&evidence.last_recover_error, __ATOMIC_RELAXED);
    evidence_text(out->last_recover_trigger, sizeof(out->last_recover_trigger), evidence.recover_trigger);
    evidence_text(out->last_recover_why, sizeof(out->last_recover_why), evidence.recover_why);
    if (adapter && adapter->evidence) {
        struct display_driver_evidence e = {.cursor = -ENODEV};
        bool owned = changing || accel_inflight || render3d_preparing || batch_owner || !live();
        adapter->evidence(&e, read_cursor && !owned);
        out->driver_evidence = true;
        out->cursor = read_cursor && owned ? -EBUSY : e.cursor;
        out->stop_resets = e.stop_resets; out->stop_reset_error = e.stop_reset_error;
        out->recoveries = e.recoveries;
    }
    presenter_unlock();
    return 0;
}

/* VBE 3.0 functions 01h/02h: a mode can change its LFB address. Reject RAM
 * aliases and invalid RGB masks before claiming or mapping the result. */
/* fx-vesaddx: the firmware-video service and the page allocator are absent
 * from the host fixtures that never reach a windowed adapter. */
extern int biosvm_video_prepare(void) __attribute__((weak));
extern int biosvm_video_switch(uint16_t mode, uint8_t info[256]) __attribute__((weak));
#pragma weak biosvm_video_text
extern int biosvm_video_text(void);
/* fx-chromerec Part 9: the broker's legacy VGA range query (biosvm.c), the
 * common verification of the parked-again contract. Hosts without the
 * broker treat the ranges as free. */
#pragma weak biosvm_video_vga_free
extern bool biosvm_video_vga_free(void);
extern int biosvm_video_window_sync(const void *surface, uint32_t bytes, uint32_t *written) __attribute__((weak));
/* drivers/fbdev_window.c: zeroed kernel RAM for the shadow, with its physical address. */
extern uint8_t *fbdev_window_alloc(uint32_t bytes, uint32_t *phys, uint32_t *capacity) __attribute__((weak));
/* fx-vesaddx: RAM shadow of a windowed (banked) frame buffer. Allocated
 * once for the largest windowed mode of the inventory and kept. */
static uint32_t window_phys, window_bytes;
static uint8_t *window_base;
static struct task *window_task;
static bool windowed_inventory(uint16_t id)
{
    for (unsigned i = 0; i < g_boot.display.mode_count && i < CBI_DISPLAY_MAX; i++)
        if (g_boot.display.modes[i].id == id) return !g_boot.display.modes[i].linear;
    return false;
}
/* VBE function 01h for a packed mode without a usable linear frame buffer:
 * supported, graphics, VGA-compatible window (D6 clear), window A readable
 * and writable at A000h. Pitch and masks are the windowed fields at every
 * VBE version. The frame lives in the shadow, not at a device address. */
static int windowed_decode(uint16_t id, const uint8_t m[256], struct fb_device *d)
{
    *d = (struct fb_device){.mode_id = id, .handle = -1, .present = true, .windowed = true,
        .width = m[18] | (uint32_t)m[19] << 8, .height = m[20] | (uint32_t)m[21] << 8,
        .pitch = m[16] | (uint32_t)m[17] << 8, .bpp = m[25], .phys = window_phys,
        .red_size = m[31], .red_pos = m[32], .green_size = m[33], .green_pos = m[34],
        .blue_size = m[35], .blue_pos = m[36], .rsvd_size = m[37], .rsvd_pos = m[38]};
    d->size = d->pitch * d->height;
    indexed_layout(d);
    unsigned granularity = m[4] | (unsigned)m[5] << 8, window = m[6] | (unsigned)m[7] << 8;
    if ((m[0] & 0x51) != 0x11 || (m[2] & 7) != 7 || (m[8] | (unsigned)m[9] << 8) != 0xA000 ||
        !granularity || window < granularity || window > 64 || m[24] != 1 || m[27] != (d->bpp==8 ? 4 : 6) ||
        !layout_valid(d) || d->width < 640 || d->width > 2048 || d->height < 480 || d->height > 2048 ||
        d->size > g_boot.display.vram_bytes || !window_phys || d->size > window_bytes) return -EINVAL;
    return 0;
}
int fbdev_mode_decode(uint16_t id, const uint8_t m[256], struct fb_device *d)
{
    if (windowed_inventory(id)) return windowed_decode(id, m, d);
    unsigned p = g_boot.display.vbe_version >= 0x300 ? 50 : 16;
    unsigned f = g_boot.display.vbe_version >= 0x300 ? 54 : 31;
    *d = (struct fb_device){.mode_id = id, .handle = -1, .present = true,
        .width = m[18] | (uint32_t)m[19] << 8, .height = m[20] | (uint32_t)m[21] << 8,
        .pitch = m[p] | (uint32_t)m[p + 1] << 8, .bpp = m[25],
        .phys = m[40] | (uint32_t)m[41] << 8 | (uint32_t)m[42] << 16 | (uint32_t)m[43] << 24,
        .red_size = m[f], .red_pos = m[f + 1], .green_size = m[f + 2], .green_pos = m[f + 3],
        .blue_size = m[f + 4], .blue_pos = m[f + 5], .rsvd_size = m[f + 6], .rsvd_pos = m[f + 7]};
    d->size = d->pitch * d->height;
    indexed_layout(d);
    if ((m[0] & 0x91) != 0x91 || m[24] != 1 || m[27] != (d->bpp==8 ? 4 : 6) || !layout_valid(d) ||
        d->width < 640 || d->width > 2048 || d->height < 480 || d->height > 2048 ||
        d->phys < 0x100000 || d->size > UINT32_MAX - d->phys ||
        d->size > g_boot.display.vram_bytes) return -EINVAL;
    uint64_t end = (uint64_t)d->phys + d->size;
    if (d->phys < g_boot.kernel_end && end > g_boot.kernel_start) return -EINVAL;
    for (unsigned i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (e->type == CBI_E820_RAM && d->phys < e->base + e->length && end > e->base) return -EINVAL;
    }
    return 0;
}

static bool change_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    if (drawing) return false;
    framebuffer_write_drain();
    console_framebuffer_revoke();
    if (!device.windowed && !kms_view) vmm_revoke_mmio(device.mapped, device.size); /* the shadow is kernel RAM */
    device.mapped = 0;
    device.present = false;
    return true;
}

/* Reserve retirement while keeping the aliases needed by LeaveVT's BO
 * snapshot. A successful registry quiesce also excludes new view pins. */
static bool session_front_idle(int handle, gen_t generation)
{
    return changing && !drawing && device.handle==handle && device.generation==generation;
}

static bool change_retired(void)
{
    const struct resource *old=device.handle>=0 ? registry_get((unsigned)device.handle) : 0;
    return old && old->generation==device.generation && !device.present && !device.mapped &&
        !acceleration && (old->state==RS_QUIESCING || old->state==RS_RELEASED);
}

static bool kms_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    framebuffer_write_drain();
    return kms_changing;
}
int fbdev_kms_begin(void)
{
    if (!initialized || changing || kms_changing) return -EBUSY;
    bool owned = presenter.owner == g_current;
    if (!owned) kmutex_lock(&presenter);
    if (changing || kms_changing || (accel_inflight && inflight_owner != g_current)) {
        if (!owned) presenter_unlock();
        return -EBUSY;
    }
    unsigned idle = 0;
    bool claimed = __atomic_compare_exchange_n(&drawing, &idle, PRESENT_BUSY, false,
                                               __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
    if (!claimed && !owned) { presenter_unlock(); return -EBUSY; }
    kms_changing = changing = true;
    kms_locked = !owned;
    kms_drawing = claimed;
    console_framebuffer_revoke();
    framebuffer_write_drain();
    return 0;
}
int fbdev_kms_publish(const struct fb_device *next)
{
    if (!kms_changing || !next || !next->mapped || !layout_valid(next)) return -EINVAL;
    if (device.present && registry_valid(device.handle,device.generation) &&
        device.phys == next->phys && device.size == next->size &&
        device.width == next->width && device.height == next->height &&
        device.pitch == next->pitch && device.bpp == next->bpp && device.mapped == next->mapped) {
        device.mode_id = next->mode_id;
        return 0;
    }
    struct fb_device d = *next;
    const struct resource *old=registry_get((unsigned)device.handle);
    int e=0;
    if (!old || old->generation!=device.generation) return -EIO;
    if (old->state!=RS_RELEASED) {
        e = registry_quiesce(device.handle, device.generation, kms_idle);
        if (e) return e;
        e = registry_release(device.handle, device.generation);
        if (e) return e;
    }
    d.handle = registry_claim(RES_MMIO, d.phys, d.phys + d.size, "fbdev", false);
    if (d.handle < 0) { device.present = false; return d.handle; }
    d.generation = registry_get((unsigned)d.handle)->generation;
    e = registry_activate(d.handle, d.generation);
    if (e) { device.present = false; return e; }
    d.present = true;
    device = d;
    kms_view = true;
    return 0;
}
int fbdev_kms_withdraw(void)
{
    if (!kms_changing) return -EINVAL;
    if (!device.present) return 0;
    int e=registry_quiesce(device.handle,device.generation,kms_idle);
    if (!e) e=registry_release(device.handle,device.generation);
    if (!e) device.present=false; /* provider retains the pinned mapping */
    return e;
}
void fbdev_kms_end(bool drawable, bool firmware)
{
    if (!kms_changing) return;
    kms_blocked = !drawable;
    kms_firmware = firmware;
    if (drawable && device.present) console_framebuffer_changed(&device);
    framebuffer_write_drain();
    if (kms_drawing) __atomic_store_n(&drawing, 0, __ATOMIC_RELEASE);
    kms_changing = false;
    changing_release();
    if (kms_locked) presenter_unlock();
    kms_locked = kms_drawing = false;
}
static void flip_forget(void);
static int change_admit(bool recovery, bool reset);
/* fx-q3stab (trial d44cde08): the lease revoke that returns the screen (End
 * Task's "not responding" dialog, the holder's exit, Ctrl+Alt+Del) met the
 * rendering game's entered 3D job (accel_inflight) and was refused at once
 * with -EBUSY, then retried with backoff until it found a gap between two
 * jobs (three attempts there; a GPU-bound game can keep the gap closed).
 * Windows 98 takes exclusive mode back from the program, whose next call
 * reports DDERR_SURFACELOST. A mode change now stops new 3D jobs and waits
 * for the one in flight, which ends within its own bounds (slices, the
 * engine's hang reset), at most FBDEV_INFLIGHT_BOUND_MS; then the usual
 * admission runs. A change asked by the claim's own task (from inside its
 * yield: grants_display_yield) is refused at once, as before.
 *
 * fx-revokebusy (trial upd12t boot 81, Quake III closed by Alt+F4; the same
 * pair in boot 73): the display worker's reap closed the game's DRM client
 * (drm.c drm_reap, the lease no longer live) while the revoke ran here. The
 * wait above drained the close's idle proof (mode_inflight_wait waited_ms=15)
 * and the close went on to its AGP and shadow attempt END writes (disk) with
 * the DRM lifetime exclusion held; the accelerator stop's render3d_close was
 * refused EBUSY ("[3d] stop_failed reason=consumer-close error=-16 ... busy=0",
 * "[display] revoke_failed step=accel-stop ... continuation=refused") and the
 * desktop came back only through user32's retries, 486 ms after the close.
 * Linux v6.1 runs a DRM file's release and the device's lastclose, which
 * restores the console mode (drm_client_dev_restore), under one sleeping
 * drm_global_mutex that drm_open also takes (drm_file.c); X.Org's
 * SAVAGELeaveVT takes the DRI lock (DRILock) before it restores the console,
 * so it waits for the client holding it. Here, after the 3D job wait, a mode
 * change with an accelerator to stop waits for the DRM client transactions
 * in flight (an OPEN, a CLOSE, the reap's close, the desktop yield; drm.c
 * drm_transactions), at most FBDEV_CLOSE_BOUND_MS, in 1 ms sleeps, with no
 * display lock held: a closer's idle proof and heap return take the
 * presenter (fbdev_render3d_resume, fbdev_render3d_prepare), so a wait under
 * it would only stall both. New 3D jobs and preparation pins stay refused
 * (render3d_draining); a closer's heap return is then deferred to the stop
 * (savage3d_owner.c return_heap), exactly as when the stop closes the client.
 * change_pending is published before the transactions are read and drm_reap
 * reads it after its close is counted (both sequentially consistent): either
 * this wait sees the reap's close, or the reap leaves its client to the
 * stop's close. A transaction still in flight at the bound is a fault: the
 * admission and the stop run as before (EBUSY, revoke_failed ...
 * continuation=refused; a closer still inside the driver is never released
 * under it), and the retries of the change do not wait again for that same
 * transaction (result=stuck). Thread context, interrupts enabled. */
static uint32_t close_inflight(uint32_t *serial)
{
    *serial=0;
    return drm_transactions ? drm_transactions(serial) : 0;
}
static void close_wait(void)
{
    uint32_t serial, live=close_inflight(&serial);
    if (!live) { __atomic_store_n(&close_stuck,false,__ATOMIC_RELAXED); return; }
    if (__atomic_load_n(&close_stuck,__ATOMIC_RELAXED) &&
        serial==__atomic_load_n(&close_stuck_serial,__ATOMIC_RELAXED)) {
        klog("[display] mode_close_wait waited_ms=0 sleeps=0 bound_ms=%u transactions=%u serial=%u result=stuck",
            FBDEV_CLOSE_BOUND_MS,live,serial);
        return;
    }
    uint64_t started=g_ticks; unsigned sleeps=0;
    while (live && sleeps<FBDEV_CLOSE_BOUND_MS && g_ticks-started<FBDEV_CLOSE_BOUND_MS) {
        sleeps++; task_sleep_ms(1); live=close_inflight(&serial);
    }
    __atomic_store_n(&close_stuck_serial,serial,__ATOMIC_RELAXED);
    __atomic_store_n(&close_stuck,live!=0,__ATOMIC_RELAXED);
    klog("[display] mode_close_wait waited_ms=%llu sleeps=%u bound_ms=%u transactions=%u serial=%u result=%s",
        (unsigned long long)(g_ticks-started),sleeps,FBDEV_CLOSE_BOUND_MS,live,serial,live ? "timeout" : "finished");
}
bool fbdev_change_pending(void)
{
    return __atomic_load_n(&change_pending,__ATOMIC_SEQ_CST)!=0;
}
bool fbdev_change_stopping(void)
{
    return mode_stop && mode_stop_task==g_current;
}
static int native_return_run(void)
{
    kmutex_lock(&presenter);
    if (!changing || !native_return.fn || native_return.busy) { presenter_unlock(); return -EBUSY; }
    native_return.busy = true;
    int (*fn)(void *) = native_return.fn;
    void *ctx = native_return.ctx;
    presenter_unlock();
    int e = fn(ctx);
    kmutex_lock(&presenter);
    if (!e) { native_return.fn = NULL; native_return.ctx = NULL; }
    native_return.busy = false;
    presenter_unlock();
    if (!e) runtime_retire_schedule();
    return e;
}
bool fbdev_stop_task(void)
{
    return mode_stop_task && mode_stop_task==g_current;
}
static int change_begin(bool recovery, bool reset)
{
    if (native_front.busy) return -EBUSY;
    if (changing && native_return.fn && !reset) return native_return_run();
    bool eligible=initialized && !changing && !render3d_mode_waiting && !__atomic_load_n(&render3d_draining,__ATOMIC_ACQUIRE);
    bool drained=false;
    if (eligible && __atomic_load_n(&accel_inflight,__ATOMIC_ACQUIRE) && inflight_owner!=g_current) {
        uint64_t started=g_ticks; unsigned sleeps=0;
        __atomic_store_n(&render3d_draining,true,__ATOMIC_SEQ_CST); drained=true;
        while (__atomic_load_n(&accel_inflight,__ATOMIC_ACQUIRE) && sleeps<FBDEV_INFLIGHT_BOUND_MS &&
               g_ticks-started<FBDEV_INFLIGHT_BOUND_MS) { sleeps++; task_sleep_ms(1); }
        klog("[display] mode_inflight_wait waited_ms=%llu sleeps=%u bound_ms=%u result=%s",
            (unsigned long long)(g_ticks-started),sleeps,FBDEV_INFLIGHT_BOUND_MS,
            __atomic_load_n(&accel_inflight,__ATOMIC_ACQUIRE) ? "timeout" : "drained");
    }
    /* fx-revokebusy: from here to the return the reap leaves its client to
     * this change's stop. Not during the job wait above: a dead client's
     * parked claim (accel_inflight) is released only by its close. */
    __atomic_add_fetch(&change_pending,1,__ATOMIC_SEQ_CST);
    uint32_t serial;
    /* A job still in flight (the wait above timed out, or the caller's own
     * claim) refuses the admission at once: nothing to wait for. */
    if (eligible && acceleration && !reset && !__atomic_load_n(&accel_inflight,__ATOMIC_ACQUIRE) &&
        close_inflight(&serial)) {
        if (!drained) { __atomic_store_n(&render3d_draining,true,__ATOMIC_SEQ_CST); drained=true; }
        close_wait();
    }
    int e=change_admit(recovery,reset);
    __atomic_sub_fetch(&change_pending,1,__ATOMIC_SEQ_CST);
    /* Admitted: `changing` refuses new jobs from here to change_end. */
    if (drained) __atomic_store_n(&render3d_draining,false,__ATOMIC_SEQ_CST);
    return e;
}
/* Boot recovery and later changes must cover the same retained inventory,
 * including padded scanlines and physical bases with a page offset. */
static uint32_t change_inventory_capacity(uint32_t capacity)
{
    for (unsigned i=0; i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX; i++) {
        uint32_t size=(uint32_t)g_boot.display.modes[i].pitch*g_boot.display.modes[i].height;
        if (size>capacity) capacity=size;
    }
    /* The driver's cached modes require no provider call under the presenter. */
    uint32_t native=display_native_capacity ? display_native_capacity() : 0;
    if (native>capacity && native<=g_boot.display.vram_bytes) capacity=native;
    return PAGE_ALIGN_UP(capacity+PAGE_SIZE);
}
static int change_admit(bool recovery, bool reset)
{
    bool retired=recovery && change_retired();
    /* A probe callback cannot wait for the initialization it is running.
     * External callers wait below with neither the presenter nor its pin. */
    bool initializing = accel_initializing && !native_activation_self();
    if (initializing && ((accel_marker_task && g_current==accel_marker_task) ||
        (drawing & PRESENT_BUSY) || (presenter.owner && presenter.owner==g_current))) return -EBUSY;
    if (batch_owner) {
        batch_owner->cancel=true;
        klog("[display] mode_refused step=admission reason=batch generation=%u",device.generation);
        return -EBUSY;
    }
    if (!initialized || changing || render3d_mode_waiting || accel_inflight || (!live() && !retired)) {
        klog("[display] mode_refused step=admission initialized=%u changing=%u mode_waiting=%u accel_init=%u accel_inflight=%u live=%u generation=%u",
            initialized,changing,render3d_mode_waiting,accel_initializing,accel_inflight,live(),device.generation);
        return -EBUSY;
    }
    if (!console_framebuffer_revoke || !console_framebuffer_changed) return -ENODEV;
    flip_forget(); /* fx-hlplay round 4: the new mode starts at row 0 */
    /* A boot probe is temporary ownership, not a refusal of fullscreen.
     * Reserve the next mode change while leaving the current pin usable:
     * its owner must still enter the engine to restore/return its cache.
     * Never sleep with the presenter held or revoke an unproven writer. */
    if (render3d_preparing || initializing) {
        const unsigned bound_ms=5000;
        uint64_t started=g_ticks;
        unsigned sleeps=0;
        render3d_mode_waiting=true;
        if (render3d_cancel_prepare) render3d_cancel_prepare();
        while ((render3d_preparing || accel_initializing) && sleeps<bound_ms && g_ticks-started<bound_ms) {
            sleeps++;
            task_sleep_ms(1);
        }
        bool pending=render3d_preparing || accel_initializing;
        klog("[display] mode_prepare_wait waited_ms=%llu sleeps=%u bound_ms=%u result=%s",
            g_ticks-started,sleeps,bound_ms,pending ? "timeout" : "finished");
        if (pending) { render3d_mode_waiting=false; return -ETIMEDOUT; }
        retired=recovery && change_retired();
        if (!initialized || changing || accel_initializing || accel_inflight || (!live() && !retired)) {
            render3d_mode_waiting=false; return -EBUSY;
        }
    }
    changing = true; /* stop submissions before waiting for the last presenter */
    render3d_mode_waiting=false;
    kmutex_lock(&presenter);
    if (power_stopped || (accel_initializing && !native_activation_self()) || accel_inflight || render3d_preparing ||
        (reset && drawing)) {
        changing_release(); presenter_unlock(); return -EBUSY;
    }
    if (!acceleration && contained_acceleration) acceleration=contained_acceleration;
    if (reset) {
        int e=adapter && adapter->display_reset ? adapter->display_reset(&device) : -EOPNOTSUPP;
        if (e) {
            if (adapter && adapter->fallback) {
                const struct accel_ops *guard=adapter->fallback();
                if (guard && !guard->cpu_ready(guard->ctx)) acceleration=guard;
            }
            changing_release(); presenter_unlock(); return e;
        }
        acceleration=0;
        contained_acceleration=NULL;
        accel_blocked=quarantine_block=false;
        accel_recovered_2d=adapter;
    }
    /* A retained screen cannot be destroyed to unwind a later allocation
     * failure. Reserve the common window before asking it to park. */
    bool retain_front=session_requested && acceleration && acceleration->session && !contained_acceleration;
    int park_error=0;
    if (retain_front && !change_window && !device.windowed) {
        change_capacity=change_inventory_capacity(device.size);
        change_window=vmm_reserve_mmio(change_capacity);
        if (!change_window) { changing_release(); presenter_unlock(); return -ENOMEM; }
    }
    if (retain_front) {
        /* Prove the common front before the driver can enter LeaveVT. No
         * drawing may begin with changing set. Keep the mapping for its
         * snapshot; withdraw it only after the driver's park has started. */
        int ready=drawing ? -EBUSY : aperture_phase==APERTURE_SCANOUT ? 0 :
            registry_quiesce(device.handle,device.generation,session_front_idle);
        if (ready) { changing_release(); presenter_unlock(); return ready; }
    }
    if (acceleration) {
        /* fx-kmod KM10.4 step 3/4: the stop is module code that may settle, so
         * a hand-back's unbind record and checkpoint (disk I/O) come just
         * before it, outside the presenter. `changing` already refuses every
         * new job and every mode change meanwhile. */
        if (unbind_commit_armed && kmod_unbind_commit_point) {
            kmutex_unlock(&presenter);
            kmod_unbind_commit_point(unbind_binding);
            kmutex_lock(&presenter);
        }
        mode_stop=!recovery; mode_stop_task=g_current; /* fx-modeset round 3 (N1) */
        bool retain=session_requested && acceleration->session && !contained_acceleration;
        int e=retain ? acceleration->session(acceleration->ctx,NULL) : accel_stop(acceleration);
        if (retain && e==-EOPNOTSUPP) { retain=false; e=accel_stop(acceleration); }
        if (retain && (!e || e==-EINPROGRESS)) {
            session_acceleration=acceleration;
            session_parked=true;
            session_committed=session_withdrawn=false;
            session_partial=e==-EINPROGRESS;
            park_error=e;
        }
        mode_stop=false; mode_stop_task=0;
        if (retain && e && e!=-EINPROGRESS) {
            if (retain_front && aperture_phase!=APERTURE_SCANOUT)
                (void)registry_quiesce_cancel(device.handle,device.generation);
            changing_release(); presenter_unlock(); return e;
        }
        if (retain_front && !retain && aperture_phase!=APERTURE_SCANOUT) {
            /* The optional callback declined before changing hardware. */
            (void)registry_quiesce_cancel(device.handle,device.generation);
            retain_front=false;
        }
        /* fx-accellost (T23 74f361b1: one refused stop failed every later
         * mode set for three hours). A busy owner (EBUSY/EAGAIN/EINTR) still
         * refuses this change, and so does a writer the driver could not
         * prove idle even after its bounded reset (the rejecting guard: no
         * CPU or firmware pixels beside it). A CPU-safe accelerator whose
         * stop failed otherwise is abandoned for the boot, recorded, and the
         * mode set proceeds; the driver keeps its leases quarantined. */
        bool partial=retain && e==-EINPROGRESS;
        bool transient=!partial && (e==-EBUSY || e==-EAGAIN || e==-EINTR);
        bool unsafe=e && !partial && !transient && !acceleration->cpu_ready(acceleration->ctx);
        if (e && !partial && !transient) runtime_marker.failed=true;
        if (e) klog("[display] revoke_failed step=accel-stop driver=%s error=%d continuation=%s",
            adapter ? adapter->id : "unbound",e,partial ? "retained" : transient ? "refused" : unsafe ? "refused-unsafe" : "abandon");
        if (e && !partial) {
            evidence.stop_failures++; evidence.last_stop_error=e;
            if (transient) evidence.stop_refused++;
            else if (unsafe) evidence.stop_unsafe++;
            else evidence.stop_abandoned++;
        }
        if (transient || unsafe) {
            if (contained_acceleration==acceleration && acceleration->cpu_ready(acceleration->ctx)) acceleration=NULL;
            changing_release(); presenter_unlock(); return e;
        }
        /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 4): this
         * attempt settled the stop (clean, or abandoned and counted on its
         * own): the transient refusals before it were retried, not final
         * failures (the reap-first order of a game's close refuses the
         * revoke's first stop with EBUSY and its retry stops cleanly). */
        evidence.stop_retried = evidence.stop_refused;
        if (e && !partial) {
            /* The driver hides its cursor and gives up the leases it can
             * (the firmware path claims the VGA ports next). */
            if (adapter && adapter->quarantine) adapter->quarantine("stop_failed");
            accel_block();
        }
        if (!e && !retain) runtime_marker.stopped=true;
    }
    acceleration=0; /* successful stop may have revoked register mappings */
    contained_acceleration=NULL;
    batch_cursor_shape=false;
    if (!change_window && !device.windowed) { /* a windowed frame needs no device window */
        change_capacity = change_inventory_capacity(device.size);
        change_window = vmm_reserve_mmio(change_capacity);
        if (!change_window) { changing_release(); presenter_unlock(); return -ENOMEM; }
    }
    /* P1: an attached native scanout keeps its aperture lease (the hand-back
     * quiesces it with the provider's DMA proof). Only the CPU mapping and
     * the console go, as change_idle does for a firmware frame. */
    if (aperture_phase == APERTURE_SCANOUT) {
        int e = scanout_revoke();
        int (*handback)(void *) = native_front.handback;
        void *ctx = native_front.ctx;
        if (e) changing_release();
        else if (handback) { native_return.fn = handback; native_return.ctx = ctx; }
        presenter_unlock();
        if (!e && handback) {
            /* fx-recland: a native hand-back (i915) and a retained session
             * (VIA) are distinct owners; the session's park result stays. */
            e = native_return_run();
            return e ? e : park_error;
        }
        if (!e && !session_acceleration) runtime_retire_schedule();
        return e ? e : park_error;
    }
    /* A yielding stop/allocation may have changed a registry record. */
    retired=recovery && change_retired();
    int e = retain_front ? (change_idle(device.handle,device.generation) ? 0 : -EBUSY) :
        retired ? 0 : registry_quiesce(device.handle, device.generation, change_idle);
    if (e) klog("[display] revoke_failed step=framebuffer-quiesce error=%d handle=%d generation=%u drawing=%u",
        e,device.handle,device.generation,drawing);
    presenter_unlock();
    if (!e && !session_acceleration) runtime_retire_schedule();
    if (e) { changing_release(); device.present = false; }
    return e ? e : park_error;
}

int fbdev_change_begin(void) { return change_begin(false,false); }
bool fbdev_session_capable(void)
{
    kmutex_lock(&presenter);
    bool capable=initialized && !changing && acceleration && acceleration->session;
    presenter_unlock();return capable;
}
int fbdev_session_begin(void)
{
    if (session_requested || session_acceleration) return -EBUSY;
    session_requested=true;
    int e=change_begin(false,false);
    session_requested=false;
    return e;
}
bool fbdev_session_retained(void) { return session_acceleration!=NULL; }
bool fbdev_session_committed(void) { return session_acceleration && session_committed; }
int fbdev_session_aperture(uint32_t start,uint32_t bytes)
{
    if (!session_acceleration) return -EOPNOTSUPP;
    if (!changing || !session_parked || session_partial || session_committed || device.present ||
        !session_acceleration->session_aperture) return -EACCES;
    return session_acceleration->session_aperture(session_acceleration->ctx,start,bytes);
}
int fbdev_session_resume(void)
{
    if (!session_acceleration) return 0;
    kmutex_lock(&presenter);
    /* fx-recland: the terminal power stop (fbdev_power_stop, fx-chromefin
     * part 14 review r6 finding 3) is never followed by a re-arm; a retained
     * session stays parked until the reset, as every native scanout does. */
    if (power_stopped) { presenter_unlock(); return -EBUSY; }
    int e=-EBUSY;
    /* A failed entry never called firmware. Restore the unchanged lease
     * and let the retained owner finish park/EnterVT on that generation.
     * fx-chromerec Part 8: also a lease withdrawn for the text step, after
     * the display set and verified the desktop mode again (display.c): the
     * owner was rebound to that generation by its first return. */
    if (changing && !session_committed && !device.present && !drawing && !accel_inflight) {
        const struct resource *old=registry_get(device.handle);
        e=old && old->generation==device.generation && old->state==RS_ACTIVE ? 0 :
            registry_quiesce_cancel(device.handle,device.generation);
        if (!e) {
            device.mapped=device.windowed ? window_base :
                vmm_replace_framebuffer(change_window,change_capacity,device.phys,device.size);
            device.present=device.mapped!=NULL;
            if (!device.present) e=-ENOMEM;
            else session_committed=true;
        }
    }
    const struct resource *r=registry_get(device.handle);
    if (changing && session_committed && initialized && device.present &&
        registry_valid(device.handle,device.generation) && r && r->state==RS_ACTIVE && !drawing && !accel_inflight) {
        /* fx-chromerec Part 10 (review r7 finding 1): the common layer
         * calls session(ctx,next) only after a complete park
         * (display_session.h). A park that returned -EINPROGRESS in
         * change_admit is completed here through the driver interface
         * itself, as change_admit runs it; only a successful park clears
         * session_partial, so the flag describes the device and the
         * parked-again check below keys on a complete park. A park that is
         * still partial keeps firmware shut and is retried by the next
         * return. */
        if (session_partial) {
            mode_stop=true; mode_stop_task=g_current;
            int parked=session_acceleration->session(session_acceleration->ctx,NULL);
            mode_stop=false; mode_stop_task=0;
            if (parked) { presenter_unlock(); return parked; }
            session_partial=false;
        }
        session_parked=false;
        e=session_acceleration->session(session_acceleration->ctx,&device);
        if (e==-EALREADY) {
            /* fx-chromerec Part 10 (review r7 finding 2): the return entered
             * the device (EnterVT completed) and could not finish. The
             * device is entered, not parked: its legacy leases are held on
             * purpose and the frame stays committed, so this is no contract
             * defect; firmware stays shut and the recovery notice is drawn
             * into the committed frame (fbdev_session_notice). */
            klog("[display] session_entered step=return-failed parked=0");
        } else if (e) {
            /* fx-chromerec Part 9 (review r6 finding 3): a failed return
             * leaves the device parked again (display_session.h). The
             * common layer verifies the legacy VGA half with the broker's
             * own range query; only then is firmware admitted again. A
             * violation is a driver defect: the session stays BLOCKED. */
            bool legacy=!biosvm_video_vga_free || biosvm_video_vga_free();
            session_parked=legacy;
            if (!legacy) klog("[display] session_contract step=return-unwind legacy=held error=%d",e);
        }
        if (!e) {
            acceleration=session_acceleration;
            session_acceleration=NULL;
            session_committed=session_withdrawn=false;
            session_partial=session_parked=false;
            if (video_cache_epoch<INT32_MAX) video_cache_epoch++;
            console_framebuffer_changed(&device);
        }
    }
    presenter_unlock();
    return e;
}
int fbdev_session_abandon(void)
{
    if (!session_acceleration) return 0;
    kmutex_lock(&presenter);
    const struct accel_ops *ops=session_acceleration;
    mode_stop=true;mode_stop_task=g_current;
    int e=accel_stop(ops);
    mode_stop=false;mode_stop_task=NULL;
    bool transient=e==-EBUSY || e==-EAGAIN || e==-EINTR;
    if (e && (transient || !ops->cpu_ready(ops->ctx))) { presenter_unlock(); return e; }
    if (e && adapter && adapter->quarantine) adapter->quarantine("session_abandoned");
    acceleration=NULL;
    contained_acceleration=e ? ops : NULL;
    session_acceleration=NULL;
    session_parked=session_committed=session_partial=session_withdrawn=false;
    accel_block();
    if (device.present) console_framebuffer_changed(&device);
    presenter_unlock();
    return 0;
}
/* fx-chromerec Part 8 (review r5 finding 2, lead decision 2026-12-22): a
 * held DOS session whose return and abandon were refused (BLOCKED) leaves
 * the recovery text step a screen to show. The committed frame is
 * unpublished and its record quiesces exactly as fbdev_change_withdraw
 * leaves it; the lease keeps its record and generation for the retained
 * owner, which was rebound to it. The retained owner, its BOs, heap and
 * authority, the change and the grant suspension are untouched, and the CPU
 * never writes the frame. fx-chromerec Part 9 (review r6 finding 3):
 * firmware is admitted on the withdrawn frame only when the owner is parked
 * (again, after a failed return whose contract fbdev_session_resume
 * verified); session_withdrawn keeps its bookkeeping role only. */
int fbdev_session_withdraw(void)
{
    if (!session_acceleration) return -EOPNOTSUPP;
    if (aperture_phase != APERTURE_NONE) return -EBUSY;
    if (!changing) return -EINVAL;
    kmutex_lock(&presenter);
    int e = drawing || accel_inflight ? -EBUSY : 0;
    if (!e && device.present) e = registry_quiesce(device.handle, device.generation, change_idle);
    if (e) klog("[display] revoke_failed step=framebuffer-withdraw error=%d handle=%d generation=%u",
                e, device.handle, device.generation);
    else { session_committed=false; session_withdrawn=true; }
    presenter_unlock();
    return e;
}
/* fx-chromerec Part 10 (review r7 finding 2): the held session's owner
 * cannot be parked again (its return entered the device, -EALREADY, or it
 * kept its legacy leases) and its engine may not be proven idle, so neither
 * the firmware text step nor a CPU desktop is admitted. The recovery notice
 * is drawn by the CPU into the committed frame that is on screen, under the
 * presenter with the drawing claim: static CPU writes only, no firmware, no
 * register, no engine wait. Lead decision 2026-12-22 (owner rule: no frozen
 * screen in any failure case) relaxes fx-accellost's rejecting guard (no CPU
 * pixels beside an unproven writer, change_admit) for this one notice, as
 * the panic screen already draws beside any engine state
 * (fbdev_panic_scanout_home). The owner, its BOs, heap and authority, the
 * change and the grant suspension stay untouched. */
#pragma weak console_frame_neutral
int fbdev_session_notice(const char *notice)
{
    if (!session_acceleration) return -EOPNOTSUPP;
    kmutex_lock(&presenter);
    unsigned idle=0;
    int e=!changing || !session_committed || !device.present || !device.mapped || device.windowed ||
        accel_inflight || !geometry_valid(&device) ? -EBUSY : 0;
    if (!e && !__atomic_compare_exchange_n(&drawing,&idle,CONSOLE_BUSY,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) e=-EBUSY;
    if (!e) {
        e=console_frame_neutral ? console_frame_neutral(&device,notice) : -EOPNOTSUPP;
        framebuffer_write_drain();
        __atomic_store_n(&drawing,0,__ATOMIC_RELEASE);
    }
    presenter_unlock();
    return e;
}
/* fx-chromerec Part 10 (review r7 finding 4): a contained lifetime (an
 * abandon whose stop failed with the engine idle) whose teardown could not
 * give its legacy VGA leases back keeps the held session's text step on
 * screen (display.c refuses every video BIOS call while a lease is held).
 * Its stop is retried here, as change_admit retries a contained stop at the
 * next change: a VIA teardown that fails again gives the leases back
 * (session_teardown_release), one that completes releases everything. Only
 * inside the open change, with nothing retained, under the presenter. */
int fbdev_contained_stop(void)
{
    if (session_acceleration || !contained_acceleration || !changing) return -EINVAL;
    kmutex_lock(&presenter);
    if (drawing || accel_inflight) { presenter_unlock(); return -EBUSY; }
    const struct accel_ops *ops=contained_acceleration;
    mode_stop=true;mode_stop_task=g_current;
    int e=accel_stop(ops);
    mode_stop=false;mode_stop_task=NULL;
    if (!e) contained_acceleration=NULL;
    presenter_unlock();
    return e;
}
/* fx-chromerec Part 10 (review r7 finding 2): a held session whose owner is
 * completely parked (initially, or again after a failed return whose
 * contract fbdev_session_resume verified) admits the firmware text step. */
bool fbdev_firmware_admissible(void) { return session_parked && !session_partial; }
int fbdev_change_recover_begin(void) { return change_begin(true,false); }
const char *fbdev_display_reset_access(void)
{ return adapter && adapter->display_reset ? adapter->reset_access : 0; }
int fbdev_change_reset_begin(void)
{
    if (aperture_phase != APERTURE_NONE) return -EBUSY;
    if (!changing) return change_begin(true,true);
    /* The admitted recovery already stopped its accelerator and revoked
     * scanout. It still owns the change while the broker gates video entry. */
    kmutex_lock(&presenter);
    int e=acceleration || accel_initializing || accel_inflight || render3d_preparing || batch_owner || drawing ? -EBUSY :
        adapter && adapter->display_reset ? adapter->display_reset(&device) : -EOPNOTSUPP;
    if (!e) { accel_blocked=quarantine_block=false; accel_recovered_2d=adapter; }
    else if (adapter && adapter->fallback) {
        /* A failed reset may have destroyed an earlier idle proof. Keep
         * the driver's unsafe guard, including across change_end. */
        const struct accel_ops *guard=adapter->fallback();
        if (guard && !guard->cpu_ready(guard->ctx)) acceleration=guard;
    }
    presenter_unlock(); return e;
}

/* fx-m64true: the change window was reserved at the first change, maybe
 * before the display driver published its native desktop modes. A frame
 * the driver declared (display_native_capacity, within the VBE total) gets
 * a larger window here, where the old frame's mapping is already revoked;
 * any other oversize frame is still refused. */
static int change_window_fit(const struct fb_device *next)
{
    uint64_t need = (uint64_t)next->size + (next->phys & 0xfff);
    if (next->windowed || need <= change_capacity) return 0;
    uint32_t native = display_native_capacity ? display_native_capacity() : 0;
    if (!change_window || need > (uint64_t)native + 0xfff || native > g_boot.display.vram_bytes) return -EINVAL;
    uint32_t capacity = PAGE_ALIGN_UP(native + PAGE_SIZE);
    void *window = vmm_reserve_mmio(capacity);
    if (!window) return -ENOMEM;
    if (vmm_release_mmio) vmm_release_mmio(change_window, change_capacity);
    klog("[display] change_window grown from=%u to=%u", change_capacity, capacity);
    change_window = window; change_capacity = capacity;
    return 0;
}

static bool stopped_frame_idle(int handle,gen_t generation)
{
    return changing && device.handle==handle && device.generation==generation &&
        !device.present && !device.mapped && !acceleration && !accel_inflight && !drawing;
}
static bool stopped_extra_idle(int handle,gen_t generation)
{
    (void)handle;(void)generation;
    return changing && !device.present && !device.mapped && !acceleration && !accel_inflight && !drawing;
}
/* fx-modeseam round 2 (review M4): is [start,end) free of every live MMIO
 * claim except fbdev's own? The registry refuses any overlap (registry.c
 * overlaps); asking first keeps a neighbour (an NVIDIA heap partition, a
 * provider's offscreen, cursor or COB claim) untouched and unrefused. */
static bool reserve_span_free(uint32_t start,uint32_t end)
{
    for (unsigned i=0;i<registry_count();i++) {
        const struct resource *r=registry_get(i);
        if (!r || (int)i==device.handle || r->type!=RES_MMIO || r->state==RS_RELEASED) continue;
        if (start<r->end && r->start<end) return false;
    }
    return true;
}
int fbdev_change_reserve(uint32_t bytes,const struct fb_device *scanout,bool expand)
{
    /* A banked frame has no linear span to clear, and a KMS provider's
     * front handed back to the firmware frame leaves the aperture stopped
     * until the commit (fx-r300 c22): the parent's order, the clear after
     * the commit (display_kms_scanout_test: 16 bpp after a kms-randr lease). */
    if (changing && (device.windowed || (!expand && aperture_phase==APERTURE_STOPPED))) return -ENOSPC;
    if (!changing || device.present || device.mapped || device.windowed ||
        aperture_phase!=APERTURE_NONE || acceleration || accel_inflight || drawing) return -EBUSY;
    if (bytes<device.size) bytes=device.size;
    if (bytes>UINT32_MAX-device.phys) return -EINVAL;
    if (!scanout || !scanout->width || !scanout->height ||
        (scanout->bpp!=8 && scanout->bpp!=16 && scanout->bpp!=24 && scanout->bpp!=32)) return -EINVAL;
    uint64_t row=(uint64_t)scanout->width*(scanout->bpp/8);
    if (row>scanout->pitch || (uint64_t)(scanout->height-1)*scanout->pitch+row>bytes) return -EINVAL;
    int e=0;
    /* fx-modeseam round 2: fbdev's own claim may span more than the frame
     * it publishes (a smaller layout inside the claim it began with). That
     * memory is fbdev's; only memory past the claim needs one. */
    uint32_t own_end=device.phys+device.size;
    if (device.handle>=0) {
        const struct resource *own=registry_get((unsigned)device.handle);
        if (own && own->type==RES_MMIO && own->state!=RS_RELEASED && own->start<=device.phys && own->end>own_end)
            own_end=own->end;
    }
    /* Review M4: memory past fbdev's own claim that another claim owns is
     * never claimed or written. The next mode is then cleared after its
     * commit, as before fx-modeseam; only the owned span is cleared now. */
    bool owned=device.phys+bytes<=own_end || reserve_span_free(own_end,device.phys+bytes);
    if (!owned) {
        klog("[fbdev] change-reserve neutral=partial bytes=%u owned=%u reason=neighbour-claim",bytes,own_end-device.phys);
        bytes=own_end-device.phys;
    }
    if (bytes>device.size && expand) {
        gen_t next;
        uint32_t end=device.phys+bytes>own_end ? device.phys+bytes : own_end; /* never shrinks the claim */
        e=registry_replace_mmio(device.handle,device.generation,device.phys,end,"fbdev",&next);
        if (e) return e;
        device.generation=next;device.size=bytes;own_end=end;
        e=registry_activate(device.handle,device.generation);
        if (!e) e=registry_quiesce(device.handle,device.generation,stopped_frame_idle);
        if (e) return e;
    }
    struct fb_device span=device;span.size=bytes;
    e=change_window_fit(&span);
    if (e) return e;
    int extra=-1;gen_t extra_generation=0;
    if (device.phys+bytes>own_end) {
        /* Preflight still names the old framebuffer generation. Clear the
         * extension under a temporary claim, then let its provider acquire
         * that span through its ordinary entry protocol. */
        extra=registry_claim(RES_MMIO,own_end,device.phys+bytes,"fbdev-neutral",false);
        if (extra<0) return extra;
        extra_generation=registry_get((unsigned)extra)->generation;
        e=registry_activate(extra,extra_generation);
        if (e) { registry_quarantine(extra,extra_generation);return e; }
    }
    void *neutral=vmm_replace_framebuffer(change_window,change_capacity,device.phys,bytes);
    if (!neutral) e=-ENOMEM;
    else {
        /* Recovery can restore a larger desktop before the next setter.
         * Clear the entire valid claimed span, including pixels outside
         * both application layouts. Never touch a neighbouring claim. */
        memset(neutral,0,bytes);
        framebuffer_write_drain();
        vmm_revoke_mmio(neutral,bytes);
    }
    if (extra>=0) {
        int released=registry_quiesce(extra,extra_generation,stopped_extra_idle);
        if (!released) released=registry_release(extra,extra_generation);
        if (released) {registry_quarantine(extra,extra_generation);e=released;}
    }
    return e ? e : owned ? 0 : -ENOSPC;
}
int fbdev_change_commit(const struct fb_device *next)
{
    if (aperture_phase != APERTURE_NONE) return -EBUSY;
    if (!changing || !layout_valid(next)) return -EINVAL;
    int grown = change_window_fit(next);
    if (grown) return grown;
    if (next->windowed ? next->phys != window_phys || !window_phys || next->size > window_bytes :
        (uint64_t)next->size + (next->phys & 0xfff) > change_capacity) return -EINVAL;
    struct fb_device d = *next;
    const struct resource *old = registry_get((unsigned)device.handle);
    if (old && old->state == RS_QUIESCING) {
        int e = registry_release(device.handle, device.generation);
        if (e) return e;
    }
    d.handle = registry_claim(RES_MMIO, d.phys, d.phys + d.size, "fbdev", false);
    if (d.handle < 0) return d.handle;
    d.generation = registry_get((unsigned)d.handle)->generation;
    /* A windowed frame is the RAM shadow through the kernel's direct map:
     * no device window, no MTRR, no cache alias. */
    d.mapped = d.windowed ? window_base : vmm_replace_framebuffer(change_window, change_capacity, d.phys, d.size);
    if (!d.mapped || registry_activate(d.handle, d.generation)) {
        registry_quarantine(d.handle, d.generation);
        return -EIO;
    }
    d.present = true;
    device = d;
    kms_view=kms_blocked=kms_firmware=false;
    if (session_acceleration) session_committed=true;
    else console_framebuffer_changed(&device);
    return 0;
}

static bool aperture_matches(const struct fbdev_aperture_lease *lease)
{
    if (!lease || aperture_phase == APERTURE_NONE || (!changing && aperture_phase != APERTURE_SCANOUT) ||
        lease->handle != aperture_lease.handle || lease->generation != aperture_lease.generation ||
        lease->start != aperture_lease.start || lease->end != aperture_lease.end) return false;
    const struct resource *r = registry_get((unsigned)lease->handle);
    return r && r->generation == lease->generation && r->type == RES_MMIO && !r->shareable &&
        r->start == lease->start && r->end == lease->end;
}

int fbdev_change_take_aperture(uint32_t start, uint32_t bytes, const char *owner,
                             struct fbdev_aperture_lease *out)
{
    if (!out || !owner || !*owner || !start || !bytes ||
        ((start | bytes) & (PAGE_SIZE - 1u)) || bytes > UINT32_MAX - start) return -EINVAL;
    if (native_front.busy || (presenter.owner && presenter.owner == g_current)) return -EBUSY;
    kmutex_lock(&presenter);
    int e = -EBUSY;
    if (!initialized || !changing || aperture_phase != APERTURE_NONE || device.windowed ||
        device.present || device.mapped || acceleration || (accel_initializing && !native_activation_self()) || accel_inflight ||
        render3d_preparing || batch_owner || drawing) goto done;
    /* Only the retired framebuffer's containing aperture is transferable.
     * The registry checks the successful idle proof and all other claims. */
    if (!device.size || device.phys < start || device.phys >= start + bytes ||
        device.size > start + bytes - device.phys) { e = -EINVAL; goto done; }
    struct fbdev_aperture_lease lease = { .handle = device.handle, .start = start, .end = start + bytes };
    e = registry_replace_mmio(device.handle, device.generation, start, start + bytes, owner, &lease.generation);
    if (!e) { aperture_lease = lease; aperture_phase = APERTURE_HELD; *out = lease; }
done:
    presenter_unlock();
    return e;
}

int fbdev_aperture_quiesce(const struct fbdev_aperture_lease *lease, registry_idle_proof_fn proof)
{
    if (!lease || !proof) return -EINVAL;
    if (native_front.busy) return -EBUSY;
    if (presenter.owner && presenter.owner == g_current) return -EBUSY;
    kmutex_lock(&presenter);
    if (!aperture_matches(lease)) { presenter_unlock(); return -EINVAL; }
    if (aperture_phase != APERTURE_HELD || native_front.state != NATIVE_NONE) { presenter_unlock(); return -EBUSY; }
    /* The caller's token can be modified by its callback. Use the retained
     * immutable copy after unlocking; recursive calls see STOPPING. */
    struct fbdev_aperture_lease snapshot = aperture_lease;
    aperture_phase = APERTURE_STOPPING;
    presenter_unlock();
    int e = registry_quiesce(snapshot.handle, snapshot.generation, proof);
    kmutex_lock(&presenter);
    const struct resource *r = registry_get((unsigned)snapshot.handle);
    if (!e && aperture_matches(&snapshot) && r->state == RS_QUIESCING)
        aperture_phase = APERTURE_STOPPED;
    else {
        aperture_phase = r && r->generation == snapshot.generation &&
            (r->state == RS_ACTIVE || r->state == RS_CLAIMED) ? APERTURE_HELD : APERTURE_FAILED;
        if (!e) e = -EIO;
    }
    presenter_unlock();
    return e;
}

/* No mapping outlives provider access. With the presenter held and access
 * excluded, closing the private view needs no GPU wait or retained proof. */
static bool native_view_idle(void *ctx)
{
    (void)ctx;
    return !native_front.busy;
}
static bool native_valid(void)
{
    return aperture_matches(&aperture_lease) &&
        (aperture_phase == APERTURE_HELD || aperture_phase == APERTURE_SCANOUT) &&
        registry_mmio_view_valid(&native_front.view);
}
struct native_access {
    fbdev_native_pixels_fn fn;
    void *ctx;
    unsigned calls;
    int error;
    int applied;
};
static int native_pixels(void *argument, const struct fb_device *mapped, int applied)
{
    struct native_access *q = argument;
    if (q->calls++) return q->error = -EIO;
    struct fb_device frame = native_front.frame;
    if (!mapped || !native_valid() || !geometry_valid(mapped) || mapped->windowed ||
        mapped->phys != frame.phys || mapped->size != frame.size ||
        mapped->width != frame.width || mapped->height != frame.height || mapped->pitch != frame.pitch ||
        mapped->bpp != frame.bpp || mapped->red_size != frame.red_size || mapped->red_pos != frame.red_pos ||
        mapped->green_size != frame.green_size || mapped->green_pos != frame.green_pos ||
        mapped->blue_size != frame.blue_size || mapped->blue_pos != frame.blue_pos ||
        mapped->rsvd_size != frame.rsvd_size || mapped->rsvd_pos != frame.rsvd_pos ||
        (applied != VMM_CACHE_UC && applied != VMM_CACHE_WC)) return q->error = -EIO;
    frame.mapped = mapped->mapped;
    q->applied = applied;
    if (q->fn) q->error = q->fn(q->ctx, &frame);
    /* Drain while the provider still holds the mapping and reservation,
     * including callback failure or ownership loss within the callback. */
    framebuffer_write_drain();
    if (!native_valid()) q->error = -EIO;
    return q->error;
}
static int native_access(fbdev_native_pixels_fn fn, void *ctx)
{
    struct native_access q = {.fn = fn, .ctx = ctx};
    native_front.busy = true;
    int e = native_front.provider(native_front.ctx, native_pixels, &q);
    native_front.busy = false;
    if (!e) e = q.error;
    if (!e && (q.calls != 1 || !native_valid())) e = -EIO;
    return e > 0 ? -EIO : e;
}
int fbdev_native_publish(const struct fbdev_aperture_lease *lease, const struct fb_device *frame,
                         fbdev_native_provider_fn provider, void *ctx, gen_t *publication)
{
    if (!lease || !frame || !provider || !publication || !layout_valid(frame) || frame->mapped ||
        frame->windowed || !frame->size ||
        (uint64_t)frame->pitch * frame->height != frame->size ||
        (uint64_t)frame->phys + frame->size + PAGE_SIZE - 1u > UINT32_MAX) return -EINVAL;
    if (native_front.busy || (presenter.owner && presenter.owner == g_current)) return -EBUSY;
    kmutex_lock(&presenter);
    int e = -EINVAL;
    if (!aperture_matches(lease)) goto done;
    if (aperture_phase != APERTURE_HELD || native_front.state != NATIVE_NONE ||
        device.present || device.mapped || acceleration || (accel_initializing && !native_activation_self()) || accel_inflight ||
        render3d_preparing || batch_owner || drawing) { e = -EBUSY; goto done; }
    if (frame->phys < lease->start || frame->phys >= lease->end ||
        frame->size > lease->end - frame->phys) goto done;
    struct registry_mmio_view view;
    e = registry_mmio_view_open(lease->handle, lease->generation,
        frame->phys & ~(PAGE_SIZE - 1u), PAGE_ALIGN_UP(frame->phys + frame->size), &view);
    if (e) goto done;
    native_front.frame = *frame;
    native_front.frame.handle = lease->handle;
    native_front.frame.generation = lease->generation;
    native_front.frame.present = true;
    native_front.view = view;
    native_front.provider = provider;
    native_front.ctx = ctx;
    native_front.state = NATIVE_VALIDATING;
    e = native_access(NULL, NULL);
    gen_t next = e ? 0 : gen_alloc();
    if (!e && !next) e = -ENOSPC;
    if (e) {
        native_front.state = NATIVE_DRAINING;
        /* A broken provider that returns with IF=0 cannot cause an unsafe
         * release. Retain the record for withdraw(lease, 0) on that error. */
        int close = registry_mmio_view_close(&native_front.view, native_view_idle, NULL);
        if (!close) memset(&native_front, 0, sizeof(native_front));
    } else {
        native_front.publication = next;
        native_front.state = NATIVE_LIVE;
        *publication = next;
    }
done:
    presenter_unlock();
    return e;
}
int fbdev_native_handback(gen_t publication, int (*handback)(void *))
{
    if (!publication || !handback) return -EINVAL;
    if (native_front.busy || (presenter.owner && presenter.owner == g_current)) return -EBUSY;
    kmutex_lock(&presenter);
    int e = native_front.state != NATIVE_LIVE || native_front.publication != publication ? -EINVAL :
        !changing || aperture_phase != APERTURE_HELD || native_front.handback ? -EBUSY : 0;
    if (!e) native_front.handback = handback;
    presenter_unlock();
    return e;
}
int fbdev_native_snapshot(gen_t publication, struct fb_device *out)
{
    if (!publication || !out) return -EINVAL;
    if (native_front.busy || (presenter.owner && presenter.owner == g_current)) return -EBUSY;
    kmutex_lock(&presenter);
    int e = -EINVAL;
    if (native_front.state == NATIVE_LIVE && native_front.publication == publication) {
        e = native_valid() ? 0 : -EIO;
        if (!e) *out = native_front.frame;
    }
    presenter_unlock();
    return e;
}
int fbdev_native_access(gen_t publication, fbdev_native_pixels_fn fn, void *ctx)
{
    if (!publication || !fn) return -EINVAL;
    if (native_front.busy || (presenter.owner && presenter.owner == g_current)) return -EBUSY;
    kmutex_lock(&presenter);
    int e = -EINVAL;
    if (native_front.state == NATIVE_LIVE && native_front.publication == publication)
        e = native_valid() ? native_access(fn, ctx) : -EIO;
    presenter_unlock();
    return e;
}
int fbdev_native_withdraw(const struct fbdev_aperture_lease *lease, gen_t publication)
{
    if (!lease) return -EINVAL;
    if (native_front.busy || (presenter.owner && presenter.owner == g_current)) return -EBUSY;
    kmutex_lock(&presenter);
    int e = -EINVAL;
    if (aperture_phase == APERTURE_SCANOUT) e = -EBUSY; /* attached: a change detaches first */
    else if (aperture_matches(lease) && native_front.state != NATIVE_NONE &&
        native_front.publication == publication) {
        native_front.state = NATIVE_DRAINING;
        e = registry_mmio_view_close(&native_front.view, native_view_idle, NULL);
        if (!e) memset(&native_front, 0, sizeof(native_front));
    }
    presenter_unlock();
    return e;
}
unsigned fbdev_native_references(uint32_t lo, uint32_t hi)
{
    uint32_t pending = (uint32_t)(uintptr_t)native_return.fn, pending_ctx = (uint32_t)(uintptr_t)native_return.ctx;
    unsigned references = (native_return.fn && pending >= lo && pending < hi) +
        (native_return.ctx && pending_ctx >= lo && pending_ctx < hi);
    if (native_front.state == NATIVE_NONE) return references;
    uint32_t fn = (uint32_t)(uintptr_t)native_front.provider, ctx = (uint32_t)(uintptr_t)native_front.ctx;
    uint32_t back = (uint32_t)(uintptr_t)native_front.handback;
    return references + (native_front.provider && fn >= lo && fn < hi) + (native_front.ctx && ctx >= lo && ctx < hi) +
        (native_front.handback && back >= lo && back < hi);
}

/* ---- P1: the native scanout as the display's frame (21.30) ---- */
/* Weak: the host fixtures that include this file without a scanout. */
#pragma weak vmm_alias_write_combined
#pragma weak vmm_replace_mmio
static void scanout_damage(uint32_t x1, uint32_t y1, uint32_t x2, uint32_t y2)
{
    if (x2 > device.width) x2 = device.width;
    if (y2 > device.height) y2 = device.height;
    if (x1 >= x2 || y1 >= y2 || x2 > 0xffffu || y2 > 0xffffu) return;
    uint64_t old = __atomic_load_n(&scanout_clip, __ATOMIC_ACQUIRE), next;
    do {
        uint32_t a = (uint32_t)old & 0xffffu, b = (uint32_t)(old >> 16) & 0xffffu;
        uint32_t c = (uint32_t)(old >> 32) & 0xffffu, d = (uint32_t)(old >> 48) & 0xffffu;
        next = (uint64_t)(x1 < a ? x1 : a) | (uint64_t)(y1 < b ? y1 : b) << 16 |
               (uint64_t)(x2 > c ? x2 : c) << 32 | (uint64_t)(y2 > d ? y2 : d) << 48;
    } while (!__atomic_compare_exchange_n(&scanout_clip, &old, next, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
}
/* Presenter held, no drawing claim: the CPU alias and the console go; the
 * publication, its view and the aperture lease stay (the phase is HELD). */
static int scanout_revoke(void)
{
    if (drawing) return -EBUSY;
    framebuffer_write_drain();
    console_framebuffer_revoke();
    if (!scanout.shadow && device.mapped) vmm_revoke_mmio(device.mapped, device.size);
    device.mapped = 0;
    device.present = false;
    __atomic_store_n(&scanout_clip, SCANOUT_CLIP_EMPTY, __ATOMIC_RELEASE);
    aperture_phase = APERTURE_HELD;
    return 0;
}
struct scanout_copy { uint32_t x1, y1, x2, y2; };
static int scanout_copy_rows(void *ctx, const struct fb_device *front)
{
    const struct scanout_copy *c = ctx;
    uint32_t bytes = (front->bpp + 7u) / 8u;
    for (uint32_t y = c->y1; y < c->y2; y++)
        memcpy(front->mapped + y * front->pitch + c->x1 * bytes,
               scanout.shadow_base + y * device.pitch + c->x1 * bytes, (c->x2 - c->x1) * bytes);
    return 0;
}
/* One deferred-I/O round (drm_fb_helper_damage_work): take the clip, copy
 * the damaged rows into the front inside the provider's scoped access, and
 * merge the clip back when the access is refused. Thread context, no lock. */
int fbdev_native_shadow_round(void)
{
    if (aperture_phase != APERTURE_SCANOUT || !scanout.shadow) return -ENODEV;
    uint64_t clip = __atomic_exchange_n(&scanout_clip, SCANOUT_CLIP_EMPTY, __ATOMIC_ACQ_REL);
    struct scanout_copy c = {(uint32_t)clip & 0xffffu, (uint32_t)(clip >> 16) & 0xffffu,
                             (uint32_t)(clip >> 32) & 0xffffu, (uint32_t)(clip >> 48) & 0xffffu};
    if (c.x1 >= c.x2 || c.y1 >= c.y2) return 0;
    int e = fbdev_native_access(native_front.publication, scanout_copy_rows, &c);
    if (e) { scanout.refused++; scanout_damage(c.x1, c.y1, c.x2, c.y2); }
    else { scanout.rounds++; scanout.copied_rows += c.y2 - c.y1; }
    return e;
}
#define SCANOUT_PERIOD_MS 50u      /* drm_fbdev_defio .delay = HZ / 20 */
static struct task *scanout_task;
static void scanout_main(void *arg)
{
    (void)arg;
    for (;;) { task_sleep_ms(SCANOUT_PERIOD_MS); (void)fbdev_native_shadow_round(); }
}
int fbdev_native_attach(const struct fbdev_aperture_lease *lease, gen_t publication, unsigned flags,
                        const struct accel_ops *accel)
{
    if (!lease || !publication || (flags & ~FBDEV_NATIVE_SHADOW)) return -EINVAL;
    bool shadow = flags & FBDEV_NATIVE_SHADOW;
    if (shadow && accel) return -EINVAL;     /* an engine would draw behind the shadow */
    if (native_front.busy || (presenter.owner && presenter.owner == g_current)) return -EBUSY;
    if (shadow && !scanout_task) {
        scanout_task = task_create_kernel("display-scanout", scanout_main, 0, P_NORMAL);
        if (!scanout_task) return -ENOMEM;
        task_start(scanout_task);
    }
    struct native_access q = {.applied = -1};
    struct fb_device d;
    kmutex_lock(&presenter);
    int e = -EINVAL;
    if (!aperture_matches(lease) || native_front.state != NATIVE_LIVE || native_front.publication != publication)
        goto done;
    e = -EBUSY;
    /* fx-chromefin part 14 (review r6 finding 3): the terminal power stop
     * (fbdev_power_stop) is never followed by an attach; nothing re-arms the
     * display until the reset, for every family's native scanout. */
    if (power_stopped || aperture_phase != APERTURE_HELD || !changing || device.present || device.mapped ||
        acceleration || (accel_initializing && !native_activation_self()) || accel_inflight || render3d_preparing ||
        batch_owner || drawing)
        goto done;
    d = native_front.frame;
    e = -EINVAL;
    if (!change_window || (uint64_t)d.size + (d.phys & (PAGE_SIZE - 1u)) > change_capacity) goto done;
    if (shadow && (!scanout.shadow_base || scanout.shadow_bytes < d.size)) {
        if (!fbdev_window_alloc) { e = -ENODEV; goto done; }
        if (scanout.shadow_base) { e = -E2BIG; goto done; } /* kept for the boot, as the window shadow */
        scanout.shadow_base = fbdev_window_alloc(d.size, &scanout.shadow_phys, &scanout.shadow_bytes);
        if (!scanout.shadow_base) { e = -ENOMEM; goto done; }
    }
    /* The provider still vouches for the pinned BO: actual geometry, range,
     * fences and the applied memory type the alias below must repeat. */
    native_front.busy = true;
    e = native_front.provider(native_front.ctx, native_pixels, &q);
    native_front.busy = false;
    if (!e) e = q.error;
    if (!e && (q.calls != 1 || !native_valid())) e = -EIO;
    if (e) { e = e > 0 ? -EIO : e; goto done; }
    if (shadow) {
        memset(scanout.shadow_base, 0, d.size);
        d.mapped = scanout.shadow_base;
    } else {
        d.mapped = q.applied == VMM_CACHE_WC && vmm_alias_write_combined ?
                       vmm_alias_write_combined(change_window, change_capacity, d.phys, d.size) :
                   q.applied == VMM_CACHE_UC && vmm_replace_mmio ?
                       vmm_replace_mmio(change_window, change_capacity, d.phys, d.size) : 0;
        if (!d.mapped) { e = -EIO; goto done; }
    }
    scanout.shadow = shadow;
    scanout.applied = q.applied;
    __atomic_store_n(&scanout_clip, SCANOUT_CLIP_EMPTY, __ATOMIC_RELEASE);
    d.handle = aperture_lease.handle;
    d.generation = aperture_lease.generation;
    d.present = true;
    d.windowed = false;
    device = d;
    console_framebuffer_changed(&device);
    acceleration = accel;
    batch_cursor_shape = false;
    aperture_phase = APERTURE_SCANOUT;
    changing_release();
    e = 0;
done:
    presenter_unlock();
    klog("[display] native_attach publication=%u %ux%ux%u pitch=%u shadow=%u applied=%d accel=%u result=%d",
         publication, native_front.frame.width, native_front.frame.height, native_front.frame.bpp,
         native_front.frame.pitch, shadow, q.applied, accel != 0, e);
    return e;
}
bool fbdev_native_attached(void) { return aperture_phase == APERTURE_SCANOUT; }

int fbdev_aperture_restore(const struct fbdev_aperture_lease *lease, const struct fb_device *confirmed)
{
    if (!lease || !confirmed) return -EINVAL;
    if (native_front.busy || (presenter.owner && presenter.owner == g_current)) return -EBUSY;
    kmutex_lock(&presenter);
    int e = -EINVAL;
    if (!aperture_matches(lease)) goto done;
    if (aperture_phase != APERTURE_STOPPED) { e = -EBUSY; goto done; }
    struct fb_device d = *confirmed;
    if (!layout_valid(&d) || d.windowed || !change_window || !d.size ||
        d.phys < aperture_lease.start || d.phys >= aperture_lease.end ||
        d.size > aperture_lease.end - d.phys ||
        (uint64_t)d.size + (d.phys & (PAGE_SIZE - 1u)) > change_capacity) goto done;
    d.handle = aperture_lease.handle;
    e = registry_replace_mmio(d.handle, aperture_lease.generation, d.phys, d.phys + d.size,
                              "fbdev", &d.generation);
    if (e) goto done;
    /* The old token is consumed in the registry, but keep FAILED exclusion
     * until actual mapping and activation succeed. No CPU fallback on error. */
    aperture_phase = APERTURE_FAILED;
    d.mapped = vmm_replace_framebuffer(change_window, change_capacity, d.phys, d.size);
    if (!d.mapped || registry_activate(d.handle, d.generation)) {
        if (d.mapped) vmm_revoke_mmio(d.mapped, d.size);
        registry_quarantine(d.handle, d.generation);
        e = -EIO;
        goto done;
    }
    d.present = true;
    device = d;
    memset(&aperture_lease, 0, sizeof(aperture_lease));
    aperture_phase = APERTURE_NONE;
    console_framebuffer_changed(&device);
done:
    presenter_unlock();
    return e;
}

/* fx-accellost: Windows 98 re-initialises the display engine at every mode
 * set; the DIB engine stays only for a driver that cannot start. The bound
 * driver decides whether its quarantine allows that (a 3D fault on a proven
 * idle 2D engine, bounded); every other block is kept. Presenter held. */
static int recover_check(const char *trigger, const char **why)
{
    *why = 0;
    if (!adapter || !adapter->recoverable || !adapter->recover) return -ENODEV;
    if (!adapter->recoverable(trigger, why)) return *why ? -EPERM : -ENODEV;
    if (accel_blocked && !quarantine_block && !contained_acceleration) { *why = "blocked"; return -EPERM; }
    if (!accel_vfs) { *why = "no_volume"; return -EPERM; }
    return 0;
}
static void recover_record(const char *trigger, const char *why, int e)
{
    if (!why) return;
    klog("[accel] recover trigger=%s driver=%s result=%s reason=%s error=%d",
        trigger, adapter ? adapter->id : "unbound", e ? "refused" : "scheduled", why, e);
    /* Recorded outside the presenter: single-word stores, counters atomic. */
    __atomic_add_fetch(e ? &evidence.recover_refused : &evidence.recover_scheduled, 1, __ATOMIC_RELAXED);
    evidence_text(evidence.recover_trigger, sizeof(evidence.recover_trigger), trigger);
    evidence_text(evidence.recover_why, sizeof(evidence.recover_why), why);
    __atomic_store_n(&evidence.last_recover_error, e, __ATOMIC_RELAXED);
}
/* Outside any display lock: a quarantined, idle-proven accelerator is
 * stopped and the production marker/start/self-test runs again. EBUSY:
 * a mode change, activation, 3D pin or batch owns the display; retry. */
static int recover_live_locked(void)
{
    const struct accel_ops *ops=acceleration ? acceleration : contained_acceleration;
    if (!ops || !ops->recover_live) return -EOPNOTSUPP;
    if (!live() || accel_initializing || accel_inflight || render3d_preparing || batch_owner || accel_queued ||
        unbind_blocked || (accel_blocked && !quarantine_block && !contained_acceleration)) return -EBUSY;
    if (ops->capabilities(ops->ctx)) return -EALREADY;
    changing=true;
    int e=ops->recover_live(ops->ctx);
    changing_release();
    if (!e) {
        acceleration=ops;contained_acceleration=NULL;
        accel_blocked=quarantine_block=false;
        accel_recovered_2d=adapter;
    } else if (e!=-EBUSY && e!=-EAGAIN && e!=-EINTR && ops->cpu_ready(ops->ctx)) {
        contained_acceleration=ops;acceleration=NULL;
        accel_block();
    }
    return e;
}
int fbdev_accel_recover_live(const char *trigger)
{
    if (!initialized) return -ENODEV;
    kmutex_lock(&presenter);
    int e=recover_live_locked();
    presenter_unlock();
    if (e!=-EOPNOTSUPP && e!=-EALREADY) recover_record(trigger,"live_context",e);
    return e;
}
int fbdev_accel_recover(const char *trigger)
{
    if (!initialized) return -ENODEV;
    kmutex_lock(&presenter);
    const char *why = 0;
    /* Source-qualified owners can recover live clients without retiring
     * their screen or changing the mode. The same presenter/exclusion and
     * quarantine latch apply; no stop/start is inferred on failure. */
    if ((acceleration && acceleration->recover_live) || contained_acceleration) {
        int recovered=recover_live_locked();
        if (!recovered || recovered==-EBUSY || recovered==-EAGAIN || recovered==-EINTR) {
            presenter_unlock();recover_record(trigger,"live_context",recovered);return recovered;
        }
        /* A failed retained certificate must not bypass the ordinary
         * stop/recover/fallback path. A safe CPU front stays drawable even
         * when its retained clients make that stop transiently busy. */
        if (!acceleration) acceleration=contained_acceleration;
    }
    int e = !live() || accel_initializing || accel_inflight || render3d_preparing || batch_owner || accel_queued ? -EBUSY :
        !acceleration ? -ENODEV : acceleration->capabilities(acceleration->ctx) ? -EALREADY : recover_check(trigger, &why);
    if (!e) {
        /* The driver's stop resolves an owed cursor hide and proves idle. As
         * in fbdev_change_begin, nothing may enter render3d or submit while
         * it runs (a 3D consumer close must not wait for this presenter). */
        changing = true;
        mode_stop_task = g_current;
        e = accel_stop(acceleration);
        mode_stop_task = 0;
        changing_release();
        if (e) why = "stop_refused";
        else {
            contained_acceleration=NULL;
            acceleration = 0; batch_cursor_shape = false;
            e = adapter->recover(&why);
            if (e && adapter->fallback) acceleration = adapter->fallback();
            if (!e) {
                accel_blocked = quarantine_block = false;
                accel_recovered_2d = adapter;
            }
        }
    }
    if (e && acceleration==contained_acceleration && acceleration && acceleration->cpu_ready(acceleration->ctx))
        acceleration=NULL;
    presenter_unlock();
    recover_record(trigger, why, e);
    if (!e) fbdev_accel_schedule(accel_vfs);
    return e;
}

/* fx-sessionr3 B: inside a change, withdraw the frame this transaction
 * committed (an orphaned lease's return could not prove its picture): it is
 * unmapped and unpublished and its record quiesces, exactly as change_begin
 * leaves the previous frame, so the firmware text step may follow. */
int fbdev_change_withdraw(void)
{
    if (aperture_phase != APERTURE_NONE) return -EBUSY;
    if (!changing) return -EINVAL;
    if (!device.present) return 0;
    kmutex_lock(&presenter);
    int e = registry_quiesce(device.handle, device.generation, change_idle);
    presenter_unlock();
    if (e) klog("[display] revoke_failed step=framebuffer-withdraw error=%d handle=%d generation=%u",
                e, device.handle, device.generation);
    return e;
}

/* fx-q3vbe: biosvm_video_switch preserves display memory (VBE D15); the
 * committed mode starts black, written by the CPU inside the transaction. */
void fbdev_change_clear(void)
{
    if (!changing || !device.present || !device.mapped || !geometry_valid(&device)) return;
    uint32_t row = device.width * ((device.bpp + 7u) / 8u);
    for (uint32_t y = 0; y < device.height; y++) memset(device.mapped + y * device.pitch, 0, row);
    framebuffer_write_drain();
}

/* fx-q3vbe (T23 712f000a): the video BIOS must find the chip the way it left
 * it. fbdev_change_begin ran the bound driver's stop (engine idle, command
 * interface off, firmware registers restored) or abandoned a quarantined
 * one; nothing re-arms it before fbdev_change_end. Without a framebuffer no
 * accelerator can exist. Read by the transaction's own thread. */
bool fbdev_flip_firmware_ready(void)
{
    return initialized && aperture_phase == APERTURE_NONE && device.present && !device.windowed && !changing && !acceleration && !accel_initializing;
}
/* fx-legacydrm round 5: powering/power_parked are declared above
 * (fbdev_accel_scanout). */
bool fbdev_firmware_ready(void)
{
    /* fx-chromerec Part 9 (review r6 finding 3): a held session admits
     * firmware only parked, including again after a failed return whose
     * owner honoured the parked-again contract (fbdev_session_resume); a
     * withdrawn frame alone (Part 8) no longer does. */
    if (session_acceleration) return changing && !session_committed && !device.present &&
        session_parked && !session_partial;
    if (aperture_phase != APERTURE_NONE) {
        const struct resource *r = registry_get((unsigned)aperture_lease.handle);
        return aperture_phase == APERTURE_STOPPED && changing && r &&
            r->generation == aperture_lease.generation && r->state == RS_QUIESCING;
    }
    /* A windowed desktop has no accelerator and no device mapping: its
     * presentation through the bank window is firmware video at any time. */
    return kms_firmware || !initialized || ((changing || device.windowed) && !acceleration && !accel_initializing) ||
        (changing && powering && power_parked);
}
int fbdev_power_begin(void)
{
    if (!initialized || !live() || device.windowed) return -ENODEV;
    const struct accel_ops *a=__atomic_load_n(&acceleration,__ATOMIC_ACQUIRE);
    if (!a || !a->power) return -EOPNOTSUPP;
    /* P1: a parked 3D claim is released by its next request or the display
     * worker's poll (the families' section_leave/poll read
     * fbdev_change_pending), as for a mode change; then the job in flight
     * is waited for, bounded as change_begin waits. */
    __atomic_add_fetch(&change_pending,1,__ATOMIC_SEQ_CST);
    uint64_t started=g_ticks; unsigned sleeps=0;
    while (__atomic_load_n(&accel_inflight,__ATOMIC_ACQUIRE) && inflight_owner!=g_current &&
           sleeps<FBDEV_INFLIGHT_BOUND_MS && g_ticks-started<FBDEV_INFLIGHT_BOUND_MS) { sleeps++; task_sleep_ms(1); }
    kmutex_lock(&presenter);
    int e=changing || render3d_mode_waiting || accel_initializing || accel_inflight || render3d_preparing || batch_owner ||
        drawing || acceleration!=a || !live() ? -EBUSY : 0;
    if (!e) { changing=true; powering=true; power_parked=false; }
    presenter_unlock();
    __atomic_sub_fetch(&change_pending,1,__ATOMIC_SEQ_CST);
    klog("[display] power_begin result=%d waited_ms=%llu driver=%s",e,(unsigned long long)(g_ticks-started),
        adapter ? adapter->id : "unbound");
    return e;
}
int fbdev_power_accel(bool resume)
{
    kmutex_lock(&presenter);
    const struct accel_ops *a=acceleration;
    int e=!powering || !a || !a->power ? -ENODEV : 0;
    if (!e) {
        if (resume) power_parked=false;
        e=a->power(a->ctx,resume);
        if (!e && !resume) power_parked=true;
        if (resume) batch_cursor_shape=false;   /* the engine hid its cursor; the desktop sets it again */
        /* fx-nvops round A6: video memory is not kept across a power cycle
         * (S3 removes the adapter's power; D3hot may stop its refresh): no
         * row of the desktop's resident cache stays valid (the same rule
         * as a lease's, fbdev_resident_info). */
        if (resume && video_cache_epoch<INT32_MAX) video_cache_epoch++;
    }
    if (e && resume && a && powering) {
        /* The 2D state is unproven after the cycle: the CPU path, as a
         * failed stop's abandonment (the next mode change may recover it). */
        if (adapter && adapter->quarantine) adapter->quarantine("power_resume_failed");
        accel_block(); acceleration=0;
    }
    presenter_unlock();
    klog("[display] power_accel phase=%s result=%d",resume ? "resume" : "suspend",e);
    return e;
}
void fbdev_power_end(void)
{
    kmutex_lock(&presenter);
    if (powering) { changing_release(); powering=false; power_parked=false; }
    presenter_unlock();
}

/* ---- fx-vesaddx: windowed (banked) frame buffer ----
 * Every writer (presenter, console, DOS windows) draws into the RAM shadow
 * exactly as into a linear frame buffer. This task presents it: about 30
 * times a second the VESA driver compares the shadow with what the adapter
 * shows and writes the difference through the bank window. Nothing here
 * runs for a linear frame buffer. */
#define WINDOW_PERIOD_MS 33u
static uint64_t window_rounds, window_written, window_total_us, window_max_us, window_log_tick;
/* One round. The shadow is never freed and the driver checks the frame size
 * under the firmware lock: a mode change in between costs one refused round,
 * never a write outside the frame. */
static int window_round(void)
{
    const uint8_t *surface = device.windowed && device.present && !changing ? window_base : 0;
    uint32_t bytes = device.size;
    if (!surface || !biosvm_video_window_sync) return -ENODEV;
    uint64_t start = g_tsc_per_ms ? framebuffer_cycles() : 0;
    uint32_t written=0;
    int e=biosvm_video_window_sync(surface,bytes,&written);
    uint64_t cycles = g_tsc_per_ms ? framebuffer_cycles()-start : 0;
    uint64_t us = g_tsc_per_ms ? cycles/g_tsc_per_ms*1000 + (cycles%g_tsc_per_ms)*1000/g_tsc_per_ms : 0;
    window_rounds++;window_written+=written;window_total_us+=us;
    if (us>window_max_us) window_max_us=us;
    if (g_ticks-window_log_tick>=1000) {
        window_log_tick=g_ticks;
        klog("[display] window_sync rounds=%llu written=%llu total_us=%llu last_us=%llu max_us=%llu tsc_per_ms=%llu result=%d",
             window_rounds,window_written,window_total_us,us,window_max_us,g_tsc_per_ms,e);
    }
    return e;
}
static void window_main(void *arg)
{
    (void)arg;
    for (;;) {
        task_sleep_ms(WINDOW_PERIOD_MS);
        (void)window_round();
    }
}
/* A text handoff can retain usable LFBs (for example a transient loader
 * mode-set failure). Retry through the normal serialized firmware driver
 * before Setup opens the display. Inventory is only a candidate list:
 * decode the live BIOS answer and claim/map it before publishing pixels. */
/* Match the loader's exact mode=0xHHHH tokens, space/CR/LF boundaries and
 * last-value rule. The retained buffer is bounded even without a terminator. */
static uint16_t linear_boot_preferred(void)
{
    uint16_t preferred=0xffff;
    for (size_t i=0; i<sizeof(g_boot.options) && g_boot.options[i];) {
        if (g_boot.options[i]==' ' || g_boot.options[i]=='\r' || g_boot.options[i]=='\n') { i++; continue; }
        size_t start=i;
        while (i<sizeof(g_boot.options) && g_boot.options[i] && g_boot.options[i]!=' ' &&
               g_boot.options[i]!='\r' && g_boot.options[i]!='\n') i++;
        if (i-start!=11 || memcmp(g_boot.options+start,"mode=0x",7)) continue;
        unsigned value=0;
        for (size_t n=start+7; n<i; n++) {
            unsigned char c=(unsigned char)g_boot.options[n];
            unsigned digit=c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 :
                           c>='A' && c<='F' ? c-'A'+10 : 16;
            if (digit==16) { value=0xffff; break; }
            value=value*16+digit;
        }
        if (value<=0x3fff) preferred=(uint16_t)value;
    }
    return preferred;
}
static int linear_boot_start(void)
{
    static const struct { uint16_t width,height; uint8_t bpp; } preference[] = {
        {1024,768,32},{1024,768,24},{800,600,32},{800,600,24},{640,480,32},{640,480,24},
        {1024,768,16},{800,600,16},{640,480,16},{1024,768,8},{800,600,8},{640,480,8}
    };
    int last = 0;
    bool prepared = false, attempted = false;
    uint16_t preferred=linear_boot_preferred();
    for (unsigned p=0; p<=ARRAY_SIZE(preference); p++)
        for (unsigned i=0; i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX; i++) {
            const struct ciuki_boot_display_mode *m=&g_boot.display.modes[i];
            if (!m->linear || (m->bpp!=8 && m->bpp!=16 && m->bpp!=24 && m->bpp!=32)) continue;
            if (!p ? m->id!=preferred : m->id==preferred || m->width!=preference[p-1].width ||
                m->height!=preference[p-1].height || m->bpp!=preference[p-1].bpp) continue;
            uint32_t size=(uint32_t)m->pitch*m->height;
            if (m->pitch < (uint32_t)m->width*(m->bpp/8) || size>g_boot.display.vram_bytes) continue;
            if (!biosvm_video_prepare || !biosvm_video_switch || !console_framebuffer_changed) {
                last=-ENODEV; goto restore_text;
            }
            if (!prepared) {
                /* Reserve once, before any mode set. A later padded candidate
                 * cannot introduce an allocation failure after hardware changed. */
                uint32_t capacity=change_inventory_capacity(0);
                if (!change_window || capacity>change_capacity) {
                    void *window=vmm_reserve_mmio(capacity);
                    if (!window) { last=-ENOMEM; goto restore_text; }
                    if (change_window && vmm_release_mmio) vmm_release_mmio(change_window,change_capacity);
                    change_window=window; change_capacity=capacity;
                }
                last=biosvm_video_prepare();
                if (last) goto restore_text;
                prepared=true;
            }
            kmutex_lock(&presenter);
            changing=true;
            presenter_unlock();
            uint8_t info[256];
            struct fb_device next;
            attempted=true;
            last=biosvm_video_switch(m->id,info);
            if (!last) last=fbdev_mode_decode(m->id,info,&next);
            if (!last && (next.windowed || next.width!=m->width || next.height!=m->height ||
                next.pitch!=m->pitch || next.bpp!=m->bpp)) last=-EINVAL;
            bool commit=!last;
            if (commit) last=fbdev_change_commit(&next);
            klog("[display] linear_boot_start mode=%u %ux%ux%u pitch=%u result=%d",
                m->id,m->width,m->height,m->bpp,m->pitch,last);
            if (!last) {
                g_boot.vbe_mode=m->id; g_boot.fb_phys=next.phys;
                g_boot.fb_width=next.width; g_boot.fb_height=next.height;
                g_boot.fb_pitch=next.pitch; g_boot.fb_bpp=next.bpp;
                g_boot.fb_red_size=next.red_size; g_boot.fb_red_pos=next.red_pos;
                g_boot.fb_green_size=next.green_size; g_boot.fb_green_pos=next.green_pos;
                g_boot.fb_blue_size=next.blue_size; g_boot.fb_blue_pos=next.blue_pos;
                g_boot.fb_rsvd_size=next.rsvd_size;
                memcpy(g_boot.vbe_mode_info,info,sizeof(info));
                g_boot.flags &= ~CBI_F_TEXT_MODE;
            }
            kmutex_lock(&presenter);
            changing_release();
            presenter_unlock();
            if (!last) return 0;
            /* A quarantined mapping cannot be reclaimed by another try. */
            if (commit) goto restore_text;
        }
restore_text:
    if (attempted && &biosvm_video_text) {
        kmutex_lock(&presenter); changing=true; presenter_unlock();
        int text=biosvm_video_text();
        kmutex_lock(&presenter); changing_release(); presenter_unlock();
        if (text) klog("[display] linear_boot_text result=%d",text);
    }
    return last;
}
int fbdev_windowed_start(void)
{
    if (!initialized || device.present || changing || (g_boot.flags & CBI_F_SAFE_MODE)) return 0;
    int linear=linear_boot_start();
    if (device.present) return 0;
    /* Largest frame up to 800x600; 16 bits before 8, then deeper ones. */
    static const uint8_t depth[] = {16, 8, 32, 24};
    const struct ciuki_boot_display_mode *best = 0;
    unsigned best_rank = 0;
    uint32_t largest = 0;
    for (unsigned i = 0; i < g_boot.display.mode_count && i < CBI_DISPLAY_MAX; i++) {
        const struct ciuki_boot_display_mode *m = &g_boot.display.modes[i];
        if (m->linear || m->width < 640 || m->height < 480) continue;
        uint32_t size = (uint32_t)m->pitch * m->height;
        if (size > largest) largest = size;
        unsigned preference = 0;
        for (unsigned d = 0; d < ARRAY_SIZE(depth); d++) if (m->bpp == depth[d]) preference = ARRAY_SIZE(depth) - d;
        if (!preference) continue;
        uint32_t area = (uint32_t)m->width * m->height;
        /* Up to 800x600 the largest frame wins; beyond it the smallest. */
        unsigned rank = m->width <= 800 && m->height <= 600 ? 0x40000000u + area * 8u + preference
                                                             : 0x20000000u - area * 8u + preference;
        if (rank > best_rank) { best_rank = rank; best = m; }
    }
    if (!best) return linear;
    if (!biosvm_video_prepare || !biosvm_video_switch || !fbdev_window_alloc) return -ENODEV;
    if (!window_base) {
        window_base = fbdev_window_alloc(largest, &window_phys, &window_bytes);
        if (!window_base) return -ENOMEM;
    }
    if (!console_framebuffer_changed) return -ENODEV;
    int e = biosvm_video_prepare();
    if (e) return e;
    /* Presentation is required for a usable banked desktop. Allocate its
     * worker before changing hardware; an allocation refusal leaves text
     * mode intact. It sleeps without doing work until a frame is present,
     * and a refused mode set can reuse it on a later start attempt. */
    if (!window_task) {
        window_task = task_create_kernel("display-window", window_main, 0, P_NORMAL);
        if (!window_task) return -ENOMEM;
        task_start(window_task);
    }
    kmutex_lock(&presenter);
    changing = true; /* admits firmware video; nothing draws without a frame buffer */
    presenter_unlock();
    static uint8_t info[256];
    struct fb_device next;
    e = biosvm_video_switch(best->id, info);
    if (!e) e = fbdev_mode_decode(best->id, info, &next);
    if (!e && (next.width != best->width || next.height != best->height || next.bpp != best->bpp ||
        next.pitch != best->pitch)) e = -EINVAL;
    if (!e) e = fbdev_change_commit(&next);
    kmutex_lock(&presenter);
    changing_release();
    presenter_unlock();
    klog("[display] windowed_start mode=%u %ux%ux%u pitch=%u shadow=%u result=%d",
        best->id, best->width, best->height, best->bpp, best->pitch, window_bytes, e);
    if (e) return e;
    /* The rest of the system sees a graphical boot in this mode. */
    g_boot.vbe_mode = best->id; g_boot.fb_width = best->width; g_boot.fb_height = best->height;
    g_boot.fb_bpp = (uint8_t)best->bpp; g_boot.fb_pitch = best->pitch;
    return 0;
}

void fbdev_change_end(void)
{
    if (native_front.busy) return;
    kmutex_lock(&presenter);
    if (session_acceleration) { presenter_unlock(); return; }
    if (aperture_phase != APERTURE_NONE) { presenter_unlock(); return; }
    if (!native_return.busy) { native_return.fn = NULL; native_return.ctx = NULL; }
    changing_release();
    if (power_stopped) { presenter_unlock(); return; }
    /* KM10.6 step 9: a module's hand-back leaves 2D blocked (module_unloaded)
     * until a new binding; nothing of the old driver is asked or restarted. */
    if (unbind_blocked) {
        accel_blocked = true; quarantine_block = false;
        presenter_unlock();
        return;
    }
    const char *why = 0;
    int e = acceleration || !live() ? -ENODEV : recover_check("mode_change", &why);
    if (!e && !(e = adapter->recover(&why))) {
        accel_blocked = quarantine_block = false;
        accel_recovered_2d = adapter;
    }
    presenter_unlock();
    recover_record("mode_change", why, e);
    if (accel_vfs) fbdev_accel_schedule(accel_vfs);
}

/* F7 private worker exclusion. Persistence/preparation is outside the lock;
 * its pin prevents mode revocation across those yielding operations. */
int fbdev_render3d_prepare_cancel(uint32_t generation,void (*cancel)(void))
{
    if (!initialized || !live()) return -EBUSY;
    kmutex_lock(&presenter);
    int e=-EBUSY;
    if (!changing && !render3d_mode_waiting && !render3d_draining && !render3d_shutdown && !accel_initializing && !render3d_preparing &&
        acceleration && device.generation==generation) {
        e=0;
        if (acceleration->resident_release) {
            if (accel_inflight || batch_owner || drawing) e=-EBUSY;
            else if (video_cache_epoch==INT32_MAX) e=-EOVERFLOW;
            else if (!(e=acceleration->sync(acceleration->ctx))) {
                /* The driver owns the home-and-retrace transaction. Calling
                 * flip(0,false) first would clear its saved row before the
                 * display latched home, allowing backing reuse too soon. */
                e=acceleration->resident_release(acceleration->ctx);
                if (!e) {
                    scanout_uncertain=false;
                    scanout_row=0; scanout_ops=0;
                    fbdev_render3d_scanout(0,true);
                }
                /* A failed release may already have withdrawn its alias. */
                video_cache_epoch++;
            }
        }
        if (!e) {
            render3d_cancel_prepare=cancel;
            render3d_preparing=true;
        }
    }
    presenter_unlock(); return e;
}
int fbdev_render3d_prepare(uint32_t generation)
{
    return fbdev_render3d_prepare_cancel(generation,0);
}
/* fx-q3lease3: the 2D activation of this mode generation ended without an
 * accelerator (a retained attempt, a failed start, a quarantine latch) and
 * none is queued or initializing. fbdev_render3d_prepare answers -EBUSY for
 * such a mode until a later mode change or recovery re-arms 2D, so a 3D
 * owner's bounded mode wait can stop at once instead of spending its whole
 * bound on every query and open (trial log: mode_ready -110 every 2 s).
 * fx-hlpanic: takes the presenter kmutex, so it may sleep: thread context
 * with interrupts enabled (the owners' admission_pending, render3d.h). */
bool fbdev_render3d_mode_refused(uint32_t generation)
{
    if (!initialized) return false;
    kmutex_lock(&presenter);
    bool refused=live() && device.generation==generation && !acceleration && accel_blocked &&
        !accel_initializing && !__atomic_load_n(&accel_queued,__ATOMIC_RELAXED);
    presenter_unlock();
    return refused;
}
bool fbdev_render3d_interrupted(void)
{
    return render3d_mode_waiting || render3d_shutdown || __atomic_load_n(&render3d_draining,__ATOMIC_ACQUIRE);
}
/* fx-t34-reboot (core/power.c settle_display_attempts): on, no new 3D
 * preparation pin is granted and the pin in progress is cancelled (the
 * owner's cancellation clears its attempt marker, render3d_probe_worker.h,
 * savage3d_owner.c); off (a refused shutdown) reopens them. */
void fbdev_attempts_shutdown(bool on)
{
    /* No presenter lock: the shutdown must not wait for a stuck drawer. A
     * single-word latch, read under the presenter by the pin's grant; the
     * cancellation is read once, as fbdev_change_begin does. */
    if (!initialized) return;
    __atomic_store_n(&render3d_shutdown,on,__ATOMIC_SEQ_CST);
    void (*cancel)(void)=render3d_cancel_prepare;
    if (on && __atomic_load_n(&render3d_preparing,__ATOMIC_SEQ_CST) && cancel) cancel();
}
/* fx-q3cpu round 8: the power settle's call to the bound driver
 * (display_driver.attempt_settle), after the attempts in progress ended
 * (shutdown) or when a refused shutdown reopened them. Power task, no
 * presenter; a busy attempt store is retried within bound_ms. */
void fbdev_attempts_settle(bool shutdown, uint32_t bound_ms)
{
    const struct display_driver *d=adapter;
    if (!initialized || !d || !accel_vfs) return;
    struct display_binding_ref token;
    if (!fb_enter(&token)) return;   /* KM10.3: no presenter here */
    uint64_t started=g_ticks;
    if (d->attempt_settle)
        while (d->attempt_settle(accel_vfs,shutdown)==-EBUSY && g_ticks-started<bound_ms) task_sleep_ms(10);
    if (shutdown) {
        uint64_t spent=g_ticks-started;
        uint32_t left=spent<bound_ms ? (uint32_t)(bound_ms-spent) : 0;
        bool locked=kmutex_lock_until ? kmutex_lock_until(&presenter,deadline_after_ms(left)) :
            (kmutex_lock(&presenter),true);
        if (locked && !accel_queued && !accel_initializing && !accel_inflight && !batch_owner && !render3d_preparing &&
            runtime_marker.owned && !runtime_marker.failed) {
            /* End ownership before the last storage flush, not merely an
             * idle instant followed by new commands without a marker. A
             * refused shutdown reactivates through the normal BEGIN worker. */
            int e=0;
            if (acceleration) {
                bool was_changing=changing;
                changing=true; mode_stop_task=g_current;
                e=accel_stop(acceleration);
                mode_stop_task=0; changing=was_changing || power_stopped;
            }
            if (!e) {
                if (acceleration) runtime_restart=true;
                acceleration=0; batch_cursor_shape=false;
                runtime_marker.stopped=true;
            } else if (e!=-EBUSY && e!=-EAGAIN && e!=-EINTR) runtime_marker.failed=true;
        }
        if (locked) presenter_unlock();
        (void)runtime_retire();
    }
    fb_leave(&token);
    if (!shutdown && runtime_restart) {
        runtime_restart=false;
        fbdev_accel_schedule(accel_vfs);
    }
}
/* A 2D activation (marker BEGIN to CLEAR: accel_queued) or a 3D
 * qualification pin is in progress. Single-word reads, no lock. */
bool fbdev_attempts_busy(void)
{
    return initialized && (__atomic_load_n(&accel_queued,__ATOMIC_RELAXED) ||
        __atomic_load_n(&accel_marker_request,__ATOMIC_RELAXED)==ACCEL_MARKER_RETIRE ||
        __atomic_load_n(&accel_initializing,__ATOMIC_RELAXED) || __atomic_load_n(&render3d_preparing,__ATOMIC_RELAXED));
}
/* fx-t34-reboot: the terminal display stop of a restart (core/power_quiesce.c),
 * after the storage stop. As fbdev_change_begin, the bound driver's stop
 * leaves the engine idle, its command interface off and the firmware
 * registers restored; nothing re-arms it (changing stays set: no submission
 * and no mode change until the reset). Bounded: the 3D pin wait and the
 * presenter lock share one deadline; the driver stops are bounded
 * themselves (fx-accellost). Never refuses the restart: the result is
 * recorded by the caller and the hard reset follows. */
int fbdev_power_stop(uint32_t bound_ms)
{
    if (!initialized) return 0;
    uint64_t started=g_ticks;
    render3d_shutdown=true;
    if (render3d_preparing && render3d_cancel_prepare) render3d_cancel_prepare();
    while (render3d_preparing && g_ticks-started<bound_ms) task_sleep_ms(1);
    uint64_t spent=g_ticks-started;
    uint32_t left=spent<bound_ms ? (uint32_t)(bound_ms-spent) : 0;
    if (kmutex_lock_until) { if (!kmutex_lock_until(&presenter,deadline_after_ms(left))) return -ETIMEDOUT; }
    else kmutex_lock(&presenter);
    changing=true; power_stopped=true;
    int e=0;
    if (render3d_preparing || accel_initializing || accel_inflight || batch_owner) e=-EBUSY;
    else if (acceleration) {
        mode_stop_task=g_current;
        e=accel_stop(acceleration);
        mode_stop_task=0;
        if (!e) acceleration=0;
    }
    presenter_unlock();
    return e;
}
void fbdev_render3d_prepared(void)
{
    kmutex_lock(&presenter);
    render3d_cancel_prepare=0;
    render3d_preparing=false;
    presenter_unlock();
}
int fbdev_render3d_enter(uint32_t);
void fbdev_render3d_leave(void);
int fbdev_render3d_cache(uint32_t generation,int (*transfer)(void *,bool),void *ctx,bool take)
{
    if (!transfer) return -EINVAL;
    int e=fbdev_render3d_enter(generation);
    if (e) return e;
    if (take && video_cache_epoch==INT32_MAX) e=-ENOSPC;
    else {
        e=transfer(ctx,take);
        if (!e && take) video_cache_epoch++;
    }
    fbdev_render3d_leave();
    return e;
}
static uint32_t render3d_pin_generation;
int fbdev_render3d_enter(uint32_t generation)
{
    if (session_acceleration) return -EAGAIN;
    if (!initialized || !live()) return -EBUSY;
    kmutex_lock(&presenter);
    unsigned empty=0;
    if (changing || render3d_draining || accel_initializing || accel_inflight || batch_owner || !acceleration ||
        !device.present || generation!=device.generation ||
        !__atomic_compare_exchange_n(&drawing,&empty,PRESENT_BUSY,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
        presenter_unlock(); return -EBUSY;
    }
    accel_inflight=true; inflight_owner=g_current;
    /* This unsliced transition retains presenter until both engines drain. */
    if (acceleration->set_pause) acceleration->set_pause(acceleration->ctx,0,0);
    int sync_error=acceleration->sync(acceleration->ctx);
    if (sync_error) {
        accel_inflight=false; inflight_owner=0; __atomic_store_n(&drawing,0,__ATOMIC_RELEASE);
        presenter_unlock(); return sync_error==-EAGAIN ? -EAGAIN : -EIO;
    }
    scanout_home_locked();   /* fx-deskaccel round 3: 3D draws and presents row 0 */
    render3d_pin_generation=generation;
    render3d_pin_acceleration=acceleration;
    return 0;
}
void fbdev_render3d_leave(void)
{
    render3d_parked=false; render3d_park_screen=false;
    render3d_pin_acceleration=0;
    framebuffer_write_drain(); accel_inflight=false; inflight_owner=0;
    __atomic_store_n(&drawing,0,__ATOMIC_RELEASE);
    lsc_settle(true);   /* fx-glqual: a pointer owed during the claim, now the display is free */
    lsc_queue_apply();  /* fx-hlmenu4 round 4: a kept pointer refused busy by this claim */
    presenter_unlock();
}
void fbdev_render3d_park(void)
{
    framebuffer_write_drain(); render3d_parked=true;
    lsc_settle(false);   /* fx-glqual: a pointer owed, once the owner proved the scanout written */
    lsc_queue_apply();   /* fx-hlmenu4 round 4: a kept pointer refused busy, through the parked claim */
    presenter_unlock();
}
/* fx-anim3d round 4 (present_begin_cpu): the owner says, just before it
 * parks, whether anything its client queued writes the scanout; the next
 * park or leave asks again. Presenter held (the claim's). */
void fbdev_render3d_park_screen(bool clear)
{
    render3d_park_screen=clear;
}
/* fx-gldemo2 (ciuki/fbdev.h): a desktop present refused now is worth a
 * short wait (grants.c grant_present), not a refused frame. */
bool fbdev_render3d_claimed(void)
{
    return __atomic_load_n(&accel_inflight,__ATOMIC_ACQUIRE) && render3d_pin_acceleration && !changing && !batch_owner;
}
int fbdev_render3d_resume(uint32_t generation)
{
    kmutex_lock(&presenter);
    if (!render3d_parked || !accel_inflight || drawing!=PRESENT_BUSY ||
        generation!=render3d_pin_generation || generation!=device.generation ||
        !render3d_pin_acceleration || acceleration!=render3d_pin_acceleration) {
        presenter_unlock(); return -EIO;
    }
    render3d_parked=false; render3d_park_screen=false; return 0;
}
/* Between bounded CPU windows of an entered render3d job (f2-92 slicing):
 * release only the presenter mutex and its preemption hold. The job keeps
 * its drawing claim and accel_inflight, so no CPU writer, engine user or
 * mode change can observe its partly applied state meanwhile. */
void fbdev_render3d_yield(void)
{
    framebuffer_write_drain(); presenter_unlock();
    if (grants_display_yield) grants_display_yield();
    kmutex_lock(&presenter);
}
/* fx-q3disp: as fbdev_render3d_yield, but the job sleeps one scheduler tick
 * while the engine works through the queue it was given (the Savage FIFO/
 * COB credit, a ring event, the final idle). A busy poll here was the
 * display worker's 45-75 % of the CPU in a GPU-bound Quake III second. */
int fbdev_render3d_sleep(void)
{
    framebuffer_write_drain(); presenter_unlock();
    task_sleep_ms(1);
    kmutex_lock(&presenter);
    return 0;
}
/* fx-gq3: a runtime 3D job's notice before it touches a hung engine again
 * (owner.c render3d_hang: the CR66 reset; a late ring event). The line is
 * logged with the presenter and its preemption hold released and the job's
 * claim (drawing, accel_inflight) kept, so no other writer reaches the
 * engine meanwhile; the sleep lets netlog's thread and the boot-log writer
 * send it, one scheduler tick at a time, before the presenter is retaken.
 * T23 dc333585: a reset under the hold that never returned left no line. */
void fbdev_render3d_notice(const char *line, unsigned flush_ms)
{
    framebuffer_write_drain(); presenter_unlock();
    if (line) klog("%s", line);
    for (unsigned i = 0; i < flush_ms; i++) task_sleep_ms(1);
    kmutex_lock(&presenter);
}

/* Batch ownership is deliberately stronger than presenter ownership. begin
 * claims the entire drawing domain even on a software-only boot; that claim
 * and accel_inflight survive every CPU/native wait slice and unsafe return. */
static int video_target_snapshot(uint32_t generation, uint32_t first, uint32_t end, struct swdib_target *out)
{
    if (!live() || generation!=device.generation) return -EAGAIN;
    if (end<=first || first<device.height) return -EAGAIN;
    uint64_t offset=(uint64_t)first*device.pitch, size=(uint64_t)(end-first)*device.pitch;
    if (size>CIUKI_BATCH_MAX_EXTENT || (uint64_t)device.phys+offset+size>UINT32_MAX) return -EOVERFLOW;
    *out=(struct swdib_target){.device=device,.identity=&device,.offset=offset,.rights=PROT_READ|PROT_WRITE,.kind=CIUKI_TARGET_VIDEO};
    out->cache_epoch=video_cache_epoch;
    out->device.phys+=(uint32_t)offset; out->device.height=end-first;
    out->device.size=(uint32_t)size; out->device.mapped=NULL;
    return 0;
}
static int video_target_locked(uint32_t generation, struct swdib_target *out)
{
    uint32_t first=0, end=offscreen_end(&first);
    return video_target_snapshot(generation,first,end,out);
}
int fbdev_batch_video_target(uint32_t generation, struct swdib_target *out)
{
    /* Cached UP snapshot: preflight takes no display lock and issues no
     * driver call. Admission rechecks the live lease under presenter. */
    if (accel_inflight || accel_initializing) return -EBUSY;
    if (generation!=batch_video_generation) return -EAGAIN;
    return video_target_snapshot(generation,batch_video_first,batch_video_end,out);
}
static int batch_begin(void *arg, struct display_batch *b)
{
    (void)arg;
    if (b->authority) { int e=b->authority(b->interrupted_arg); if (e) return e; }
    if (changing || batch_owner || accel_inflight || accel_initializing) return -EBUSY;
    if (!initialized || !device.present) return -ENODEV;
    if (b->header.generation!=device.generation) return -EAGAIN;
    if (!live()) return -EAGAIN;
    /* fx-deskmotion2: a batch may replay records with the CPU: a marked copy
     * still running is waited for first (exaWaitSync before access). */
    if (marker_settle()) return -EIO;
    if (!fbdev_cpu_ready()) return -EAGAIN;
    bool shape=batch_cursor_shape;
    for (unsigned i=0;i<b->header.record_count;i++) {
        const struct ciuki_batch_record *r=(const void *)(b->blob+64+i*128);
        if (r->opcode==CIUKI_CMD_CURSOR_MONO_SET || r->opcode==CIUKI_CMD_CURSOR_ARGB_SET) shape=true;
        else if ((r->opcode==CIUKI_CMD_CURSOR_MOVE || r->opcode==CIUKI_CMD_CURSOR_SHOW) && !shape) return -EINVAL;
    }
    for (unsigned i=0;i<b->header.target_count;i++) if (b->targets[i].kind==CIUKI_TARGET_SCANOUT &&
        (b->targets[i].device.generation!=device.generation || b->targets[i].device.mapped!=device.mapped ||
         b->targets[i].device.handle!=device.handle)) return -EAGAIN;
    for (unsigned i=0;i<b->header.target_count;i++) if (b->targets[i].kind==CIUKI_TARGET_VIDEO) {
        struct swdib_target now;
        int e=video_target_locked(b->targets[i].device.generation,&now); if (e) return e;
        if (now.cache_epoch!=b->targets[i].cache_epoch || now.offset!=b->targets[i].offset || now.device.size!=b->targets[i].device.size ||
            now.device.phys!=b->targets[i].device.phys) return -EAGAIN;
    }
    unsigned idle=0;
    if (!__atomic_compare_exchange_n(&drawing,&idle,PRESENT_BUSY,false,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) return -EBUSY;
    batch_owner=b; b->cursor_shape=batch_cursor_shape;
    batch_slice_start=g_cpu_tsc && g_tsc_per_ms ? fb_read_tsc() : 0;
    service_begin();
    return 0;
}
static int batch_native(void *arg, const struct swdib_command *c)
{
    (void)arg;
    if (policy_software_cursor() && (c->record->opcode == CIUKI_CMD_CURSOR_ARGB_SET ||
        c->record->opcode == CIUKI_CMD_CURSOR_MOVE || c->record->opcode == CIUKI_CMD_CURSOR_SHOW)) return -EOPNOTSUPP;
    bool stretch=c->record->opcode==CIUKI_CMD_SCALED && c->record->filter==CIUKI_FILTER_NEAREST_EDGE;
    if (!acceleration || accel_blocked || !acceleration->command_bits ||
        !(acceleration->command_bits(acceleration->ctx)&(1u<<c->record->opcode)) ||
        (c->dst && c->dst->kind==CIUKI_TARGET_SYSTEM) || (c->src && c->src->kind==CIUKI_TARGET_SYSTEM)) return -EOPNOTSUPP;
    if (stretch ? (!acceleration->stretch_rect || !acceleration->command_features ||
        !(acceleration->command_features(acceleration->ctx)&CIUKI_CAP_STRETCH)) : !acceleration->command)
        return -EOPNOTSUPP;
    if (c->record->opcode==CIUKI_CMD_SCALED && c->record->filter==CIUKI_FILTER_BILINEAR &&
        (!acceleration->command_features || !(acceleration->command_features(acceleration->ctx)&CIUKI_CAP_BILINEAR))) return -EOPNOTSUPP;
    if (c->record->opcode==CIUKI_CMD_CURSOR_ARGB_SET) {
        uint32_t w=0,h=0;
        if (acceleration->cursor_limits) acceleration->cursor_limits(acceleration->ctx,&w,&h);
        if (!w || !h || w>64 || h>64 || c->record->dw>w || c->record->dh>h) return -EOPNOTSUPP;
    }
    framebuffer_write_drain();
    return stretch ? acceleration->stretch_rect(acceleration->ctx,c) : acceleration->command(acceleration->ctx,c);
}
static int batch_sync(void *arg)
{
    (void)arg;
    int e=acceleration ? acceleration->sync(acceleration->ctx) : 0;
    if (!e && !fbdev_cpu_ready()) e=-EIO;
    framebuffer_write_drain();
    return e;
}
static bool batch_recovery(void *arg)
{
    struct display_batch *b=arg;
    if (batch_recovery_active) return false;
    batch_recovery_active=true; batch_recovery_task=g_current;
    int e=batch_sync(arg);
    if (b->reply.flags&CIUKI_FENCE_PARTIAL_DIRTY) {
        /* A family may have completed its upstream reset while settling the
         * failed operation. Keep the failed receipt and damage unchanged;
         * recovery authorizes future batches, never replay of this one. */
        if (video_cache_epoch < INT32_MAX && acceleration && acceleration->recover_engine && acceleration->capabilities &&
            !acceleration->recover_engine(acceleration->ctx) &&
            !batch_sync(arg) && acceleration->capabilities(acceleration->ctx)) {
            video_cache_epoch++;
            batch_cursor_shape=false;
            batch_recovery_active=false; batch_recovery_task=NULL;
            return true;
        }
        accel_block();
        if (adapter && adapter->quarantine) adapter->quarantine("batch completion failure");
        /* stop is also the authoritative cursor disable. Quarantine by itself
         * never authorizes CPU pixels or the desktop software cursor. */
        if (acceleration) {
            bool was_changing=changing;
            changing=true; mode_stop_task=g_current;
            e=accel_stop(acceleration);
            mode_stop_task=0; changing=was_changing || power_stopped;
            if (!e && acceleration->cpu_ready(acceleration->ctx)) acceleration=0;
            else if (!e) e=-EIO;
        }
        batch_cursor_shape=false;
        if (!e && !fbdev_cpu_ready()) e=-EIO;
    }
    batch_recovery_active=false; batch_recovery_task=NULL;
    return !e;
}
static void batch_end(void *arg)
{
    struct display_batch *b=arg;
    framebuffer_write_drain();
    batch_cursor_shape=b->cursor_shape && !(b->reply.flags&CIUKI_FENCE_PARTIAL_DIRTY);
    service_end(); batch_owner=0;
    __atomic_store_n(&drawing,0,__ATOMIC_RELEASE);
}
static bool batch_cancelled(void *arg)
{
    struct display_batch *b=arg;
    if (b->interrupted && b->interrupted(b->interrupted_arg)) b->interrupt_error=-EINTR;
    return b->cancel || b->interrupt_error;
}
static void batch_tile(void *arg)
{
    struct display_batch *b=arg;
    /* Check frequently, but yield only when the measured slice is due.
     * Half a millisecond leaves room for the next bounded CPU tile; without
     * calibrated TSC, every eight-sample checkpoint yields conservatively. */
    if (g_cpu_tsc && g_tsc_per_ms>1 && fb_read_tsc()-batch_slice_start<g_tsc_per_ms/2) return;
    framebuffer_write_drain();
    (void)accel_pause(0);
    if (batch_cancelled(b)) b->cancel=true;
}
static void batch_count(void *arg, unsigned opcode, bool native)
{ (void)arg; display_driver_command_count(opcode,native); }
static struct display_batch_ops batch_ops(struct display_batch *b)
{
    return (struct display_batch_ops){b,batch_begin,batch_native,batch_sync,batch_recovery,batch_end,batch_tile,batch_cancelled,batch_count};
}
int fbdev_batch_execute(struct display_batch *b)
{
    kmutex_lock(&presenter);
    struct display_batch_ops ops=batch_ops(b);
    int e=display_batch_execute(b,&ops);
    presenter_unlock();
    display_driver_record();
    return e;
}
bool fbdev_batch_recover(struct display_batch *b)
{
    kmutex_lock(&presenter);
    bool safe=(b->reply.state==CIUKI_FENCE_SUCCEEDED || b->reply.state==CIUKI_FENCE_STOPPED) &&
        (b->reply.flags&CIUKI_FENCE_CPU_SAFE);
    if (b->reply.state==CIUKI_FENCE_RECOVERING && batch_owner==b && !batch_recovery_active) {
        struct display_batch_ops ops=batch_ops(b);
        safe=display_batch_recover(b,&ops);
    }
    presenter_unlock();
    display_driver_record();
    return safe;
}
void fbdev_batch_abort(struct display_batch *b)
{
    kmutex_lock(&presenter);
    if (batch_owner==b) {
        b->cancel=true;
        b->reply.error=-ECANCELED;
        b->reply.first_uncompleted=b->reply.completed;
        b->reply.flags|=CIUKI_FENCE_CANCEL_REQUESTED|CIUKI_FENCE_PARTIAL_DIRTY;
        b->reply.state=CIUKI_FENCE_RECOVERING;
        /* The exiting caller abandons its stack. Recovery is performed by
         * the retained kernel owner, never by resuming or replaying a record. */
        if (batch_recovery_task==g_current) { batch_recovery_active=false; batch_recovery_task=NULL; }
    }
    presenter_unlock();
}
void fbdev_batch_recovery_abandon(struct display_batch *b)
{
    kmutex_lock(&presenter);
    if (batch_owner==b && batch_recovery_task==g_current) { batch_recovery_active=false; batch_recovery_task=NULL; }
    presenter_unlock();
}
int fbdev_command_info(uint32_t generation, struct ciuki_command_info *out)
{
    if (!out) return -EINVAL;
    kmutex_lock(&presenter);
    int e=!live() ? -ENODEV : generation!=device.generation ? -EAGAIN : 0;
    if (!e) {
        uint32_t native=acceleration && !accel_initializing && !accel_blocked && acceleration->command_bits ? acceleration->command_bits(acceleration->ctx) : 0;
        *out=(struct ciuki_command_info){.size=sizeof(*out),.version=1,.software_commands=0x7fe,.native_commands=policy_commands(native),.capabilities=CIUKI_CAP_BATCH};
        native=out->native_commands;
        display_driver_command_counters(out);
        if (native&(1u<<CIUKI_CMD_MONO)) out->capabilities|=CIUKI_CAP_MONO;
        if (native&(1u<<CIUKI_CMD_INVERT)) out->capabilities|=CIUKI_CAP_INVERT;
        if (native&(1u<<CIUKI_CMD_KEYED)) out->capabilities|=CIUKI_CAP_KEYED;
        if (native&(1u<<CIUKI_CMD_SCALED)) {
            out->capabilities|=CIUKI_CAP_SCALED;
            if (acceleration->command_features) out->capabilities|=acceleration->command_features(acceleration->ctx)&CIUKI_CAP_BILINEAR;
            if (acceleration->stretch_rect && acceleration->command_features)
                out->capabilities|=acceleration->command_features(acceleration->ctx)&CIUKI_CAP_STRETCH;
        }
        if (native&(1u<<CIUKI_CMD_LINE)) out->capabilities|=CIUKI_CAP_LINE;
        if (native&(1u<<CIUKI_CMD_CURSOR_ARGB_SET)) {
            if (acceleration->cursor_limits) acceleration->cursor_limits(acceleration->ctx,&out->cursor_width,&out->cursor_height);
            if (out->cursor_width && out->cursor_height && out->cursor_width<=64 && out->cursor_height<=64) out->capabilities|=CIUKI_CAP_CURSOR_ARGB;
            else out->native_commands&=~(1u<<CIUKI_CMD_CURSOR_ARGB_SET);
        }
    }
    presenter_unlock();
    return e;
}

/* ---- fx-hlplay round 4: page flip of a present lease ----
 *
 * The lease copy wrote the program's frame into the visible page while the
 * beam scanned it: a 640x480x16 frame (600 KiB) takes longer than the
 * vertical blank (45 of 525 lines at 640x480@60, about 1.4 ms), so a frame
 * could show the top of one game frame over the bottom of the previous one.
 * With two pages the frame is written into the hidden one and the display
 * start moves there during the retrace, as a full-screen DirectDraw program
 * flips on Windows 98 (IDirectDrawSurface::Flip; the display driver latches
 * the new start address at the vertical blank) and as X.Org flips through
 * the DDX's AdjustFrame (xf86-video-savage 2.3.9 savage_dga.c
 * Savage_SetViewport -> SavageAdjustFrame -> SavageDoAdjustFrame, which
 * writes the primary stream's frame buffer address; xf86-video-vesa 2.3.0
 * vesa.c VESAAdjustFrame -> VBESetDisplayStart(pVbe, x, y, TRUE), VBE 3.0
 * function 4F07h BL=80h "Set Display Start during Vertical Retrace").
 *
 * Methods: "engine" when the active accelerator implements accel_ops.flip
 * (the fx-deskaccel Savage glue): the second page lies in its offscreen rows
 * at a row aligned to 32 (SavageDoAdjustFrame rounds a tiled start down to
 * the 16/32-line tile height) and is written by its write_rect; "vbe" when no
 * accelerator runs and the firmware's VESA driver set the mode: the second
 * page starts at row `height`, both pages are mapped write-combined through
 * flip_window (one MTRR range from the visible page on), the second is
 * claimed in the resource registry while used, and the display start is the
 * VESA driver's AdjustFrame through the BIOS VM. No other family, a mode
 * whose video memory cannot hold two pages, a windowed (banked) mode or a
 * lease that uses the 3D engine keeps the copy into the visible page. */
extern int biosvm_video_display_start(uint32_t x, uint32_t y) __attribute__((weak));
/* fx-scperf: whether the video BIOS set the mode that is shown (display.c);
 * weak: the presenter fixtures link no display.c and keep the VBE flip. */
extern bool display_present_firmware_flip(void) __attribute__((weak));
/* fx-hlplay round 5: the refresh of the mode that is set (display.c: the
 * rate of the VBE 3.0 CRTCInfoBlock programmed with it; 0 for the firmware's
 * default timing, whose rate the firmware does not report). */
extern uint32_t display_refresh_millihz(void) __attribute__((weak));
#define FLIP_ALIGN 32u
/* fx-hlplay round 5: the refresh period is the mode's own (fbdev_flip_timing
 * sources). A measured period outside 5-50 ms (200-20 Hz) is no retrace (a
 * BIOS whose 4F07h BL=80h does not wait, an emulated CRTC) and is ignored. */
#define FLIP_PERIOD_MIN_US 5000u
#define FLIP_PERIOD_MAX_US 50000u
#define FLIP_PERIOD_ASSUMED_US 20000u /* 50 Hz: nothing known (the round-4 bound) */
static struct flip_state {
    uint32_t generation, row, shown;
    uint64_t shown_ms;
    const char *method;
    const struct accel_ops *ops;     /* "engine": the accelerator that flips */
    uint8_t *mapped;                 /* "vbe": both pages */
    int handle; gen_t handle_generation;
    uint32_t period_us;              /* one refresh of the mode (fx-hlplay round 5) */
    const char *timing;              /* its source (fbdev_flip_timing) */
    bool firmware_measure;           /* "vbe": measure at the first display start */
} lease_flip = {.handle=-1}; /* q3gl16: not "flip": host fixtures include fbdev.c with s3savage/owner.c, whose flip() is a function */
/* The slowest vertical rate the monitor accepts (EDID 1.3/1.4 display range
 * limits descriptor, tag FDh, byte 5 with the 1.4 offset flag of byte 4):
 * the running mode refreshes at least that fast. 0 without one. */
static uint32_t edid_range_period_us(void)
{
    const uint8_t *e=g_boot.edid;
    if (!(g_boot.flags&CBI_F_EDID_VALID) || e[0] || e[1]!=0xff || e[7]) return 0;
    for (unsigned block=0;block<4;block++) {
        const uint8_t *d=e+54+block*18;
        if (d[0] || d[1] || d[2] || d[3]!=0xfd || (d[4]&0xf0)) continue;
        unsigned hz=d[5]+(e[19]>=4 && (d[4]&1) ? 255u : 0u);
        if (hz) return (1000000u+hz-1)/hz;
    }
    return 0;
}
/* fx-gq3b: the flip paths (display start, retrace waits) are engine
 * requests of their own: savage_ddx_flip first syncs the engine (SavageAccel
 * Sync / EXA WaitMarker), as X.Org's AdjustFrame runs only while the X server
 * holds the hardware (the DRI lock). They never borrow another request's
 * claim: a sliced request between two slices (accel_pause: presenter free,
 * accel_inflight and the pause hook its own), a batch, or the engine's
 * initialisation. A parked or retained 3D claim is refused earlier
 * (flip_engine_ready). Presenter held. */
#define FLIP_CLAIM_WAIT_MS 100u
static bool engine_claimed(void) { return accel_inflight || accel_initializing || batch_owner; }
/* Wait, one scheduler tick at a time with the presenter released, for the
 * holder to finish (its slices are bounded); 0, or -EBUSY after the bound.
 * The caller re-validates its state: the presenter was released. */
static int flip_claim_wait(void)
{
    for (unsigned i = 0; engine_claimed(); i++) {
        if (i >= FLIP_CLAIM_WAIT_MS) return -EBUSY;
        presenter_unlock();
        task_sleep_ms(1);
        kmutex_lock(&presenter);
    }
    return 0;
}
/* Two consecutive vertical-retrace starts of the running CRTC, timed with
 * the TSC: the engine's own wait (Savage VerticalRetraceWait: CR17 bit 7 and
 * the input status vertical retrace bit). Presenter held; at most two
 * refreshes, once per flipped lease. Not under another request's claim
 * (fx-gq3b): the period then comes from the next source. */
static uint32_t flip_retrace_period_us(const struct accel_ops *ops)
{
    if (!ops || !ops->wait_vblank || !g_tsc_per_ms || engine_claimed()) return 0;
    service_begin();
    int e=ops->wait_vblank(ops->ctx);
    uint64_t first=fb_read_tsc();
    if (!e) e=ops->wait_vblank(ops->ctx);
    uint64_t second=fb_read_tsc();
    service_end();
    if (e || second<=first) return 0;
    uint64_t us=(second-first)*1000u/g_tsc_per_ms;
    return us>=FLIP_PERIOD_MIN_US && us<=FLIP_PERIOD_MAX_US ? (uint32_t)us : 0;
}
/* fx-deskaccel round 6: CIUKI_ACCEL_REFRESH (abi.h). Presenter held. The
 * timing of the current generation is learned once, at its first query:
 * the CRTC rate set with the mode (display.c), or else two retrace starts
 * of the running CRTC timed with the engine's own wait (at most two
 * refreshes); the line counts from the driver's CRTC registers when it
 * reads them and they describe this mode (display lines = height, sync
 * start inside the blank). */
static struct {
    uint32_t generation, period_us, total, sync_start;
    bool known;
} refresh;
static int refresh_query(uint32_t which)
{
    if (which!=CIUKI_REFRESH_PERIOD && which!=CIUKI_REFRESH_LINES) return -EINVAL;
    if (!refresh.known || refresh.generation!=device.generation) {
        const struct accel_ops *ops=acceleration && (acceleration->capabilities(acceleration->ctx)&1u) ? acceleration : 0;
        uint32_t millihz=display_refresh_millihz ? display_refresh_millihz() : 0, us=0, total=0, sync=0, shown=0;
        const char *source="none";
        if (millihz>=1000000000u/FLIP_PERIOD_MAX_US && millihz<=1000000000u/FLIP_PERIOD_MIN_US) {
            us=(uint32_t)((1000000000ull+millihz-1)/millihz); source="crtc";
        } else if (ops) {
            /* As CIUKI_ACCEL_VBLANK: no engine request or CPU present interleaves. */
            struct fb_rect busy = {0,0,(int32_t)device.width,(int32_t)device.height};
            if (!present_begin(&device,&busy)) return -EBUSY;
            if ((us=flip_retrace_period_us(ops))) source="retrace";
            (void)present_end(&device,&busy,false);
        }
        if (ops && ops->crtc_lines && ops->crtc_lines(ops->ctx,&total,&sync,&shown)) total=sync=shown=0;
        bool lines=total && shown==device.height && sync>=shown && sync<total && total<65536u;
        klog("[display] refresh period_us=%u source=%s vtotal=%u vsync=%u vdisplay=%u lines=%s generation=%u",
             us,source,total,sync,shown,lines ? "used" : "ignored",device.generation);
        refresh.generation=device.generation; refresh.period_us=us; refresh.known=true;
        refresh.total=lines ? total : 0; refresh.sync_start=lines ? sync : 0;
    }
    if (!refresh.period_us) return -EOPNOTSUPP;
    if (which==CIUKI_REFRESH_PERIOD) return (int)refresh.period_us;
    return (int)(refresh.total<<16|refresh.sync_start);
}
/* Presenter held, a new flip: its refresh period and source. */
static void flip_timing_init(bool engine)
{
    uint32_t millihz=display_refresh_millihz ? display_refresh_millihz() : 0, us=0;
    const char *source=0;
    if (millihz>=1000000000u/FLIP_PERIOD_MAX_US && millihz<=1000000000u/FLIP_PERIOD_MIN_US) {
        us=(uint32_t)((1000000000ull+millihz-1)/millihz); source="crtc";
    }
    if (!source && engine && (us=flip_retrace_period_us(lease_flip.ops))) source="retrace";
    lease_flip.firmware_measure=!source && !engine;
    if (!source && (us=edid_range_period_us()) && us<=FLIP_PERIOD_MAX_US) source="edid-range";
    if (!source) { us=FLIP_PERIOD_ASSUMED_US; source="assumed"; }
    lease_flip.period_us=us; lease_flip.timing=source;
}
/* fx-hlplay round 5, presenter held, engine idle: rows [first, first+rows)
 * of the page the display shows. Row 0 is the device mapping; a "vbe"
 * flip's second page is its CPU alias; an engine page (a flipped lease or a
 * CIUKI_ACCEL_FLIP page, in the accelerator's offscreen rows, which have no
 * CPU mapping) is read through capture_window, an uncached alias of exactly
 * those rows made for this read (*windowed: revoke it afterwards). The rows
 * stay the owner's: nothing is written and the engine is idle (sync). */
extern void *vmm_replace_mmio(void *window, uint32_t capacity, uint32_t phys, uint32_t bytes) __attribute__((weak));
/* An uncached alias of BYTES of the framebuffer's memory from byte AT
 * (capture_window, revoked by the caller); 0 outside VRAM or the window. */
#pragma weak vmm_alias_write_combined
#pragma weak vmm_cache_alias_ok
static uint8_t *vram_window(uint64_t at, uint32_t bytes, uint32_t resident_first, uint32_t resident_end)
{
    uint64_t end=at+bytes;
    /* The active driver's offscreen callback authenticates its owned row
     * interval, including fresh GGTT backing not counted by the boot VBE
     * video-RAM field. Only a caller that already validated that interval
     * may bypass the firmware's VRAM limit; captures of other GPU planes
     * retain their existing firmware-bound qualification. */
    bool resident=resident_end!=0;
    if (!bytes || end<at || (resident && (resident_first>=resident_end ||
        at<(uint64_t)resident_first*device.pitch || end>(uint64_t)resident_end*device.pitch))) return 0;
    if (!vmm_replace_mmio || !vmm_reserve_mmio || !change_capacity || !device.phys ||
        (uint64_t)bytes+PAGE_SIZE>change_capacity ||
        (!resident && g_boot.display.vram_bytes && end>g_boot.display.vram_bytes) || device.phys+end>UINT32_MAX) return 0;
    if (!capture_window) {
        capture_capacity=change_capacity;
        capture_window=vmm_reserve_mmio(capture_capacity);
        if (!capture_window) return 0;
    }
    uint32_t phys=(uint32_t)(device.phys+at);
    uint32_t base=PAGE_ALIGN_DOWN(phys), span=PAGE_ALIGN_UP((phys&4095u)+bytes);
    /* A resident CPU-upload alias may still map these rows WC. Readback
     * must use compatible cache attributes on every alias of the page. */
    if (vmm_alias_write_combined && (!vmm_cache_alias_ok || vmm_cache_alias_ok(base,span,0))) {
        uint8_t *mapped=vmm_alias_write_combined(capture_window,capture_capacity,phys,bytes);
        if (mapped) return mapped;
    }
    if (vmm_cache_alias_ok && !vmm_cache_alias_ok(base,span,PTE_PCD|PTE_PWT)) return 0;
    return vmm_replace_mmio(capture_window,capture_capacity,phys,bytes);
}
static bool module_page_live(void)
{
    return module_page.offset && module_page.generation==device.generation && module_page.ops &&
        module_page.ops==acceleration && !device.windowed;
}
static const volatile uint8_t *capture_page(unsigned first, unsigned rows, bool *windowed)
{
    /* fx-legacydrm round 6 (R5-6): a DRI1 module's flipped plane is what the
     * CRTC shows; read only once its flip ran (capture holds the drawing
     * claim, or borrows a parked one whose owner proved its queue). */
    if (module_page_live()) {
        if (!module_page.settled) return 0;
        uint8_t *mapped=vram_window((uint64_t)module_page.offset+(uint64_t)first*device.pitch,rows*device.pitch,0,0);
        *windowed=mapped!=0;
        return mapped;
    }
    uint32_t row=0;
    if (lease_flip.row && lease_flip.generation==device.generation && lease_flip.shown) row=lease_flip.shown;
    else if (scanout_row && scanout_ops && scanout_ops==acceleration && scanout_generation==device.generation)
        row=scanout_row;
    if (!row) return device.mapped+(size_t)first*device.pitch;
    if (lease_flip.mapped && row==lease_flip.shown) return lease_flip.mapped+(size_t)(row+first)*device.pitch;
    uint32_t video_first=0,video_end=offscreen_end(&video_first);
    if (!video_end) return NULL;
    uint8_t *mapped=vram_window((uint64_t)(row+first)*device.pitch,rows*device.pitch,video_first,video_end);
    *windowed=mapped!=0;
    return mapped;
}
/* A resident primary is the displayed VRAM allocation, never a periodically
 * uploaded RAM frame. All families use the same validated engine boundary.
 * The desktop cache is suspended by the lease; epoch loss still invalidates
 * every allocation before a driver/3D owner can reuse its rows. */
int fbdev_resident_info(uint32_t generation, bool acquire, uint32_t *first, uint32_t *end, uint32_t *epoch)
{
    kmutex_lock(&presenter);
    int e=0;
    const struct accel_ops *a=acceleration;
    if (!live() || generation!=device.generation) e=-EAGAIN;
    else if (changing || accel_inflight || accel_initializing || render3d_preparing || render3d_pin_acceleration) e=-EBUSY;
    else if (acquire && video_cache_epoch==INT32_MAX) e=-EOVERFLOW;
    else if (!a || !(a->capabilities(a->ctx)&1u) || !a->copy_rect || !a->fill_rect || device.windowed) e=-EOPNOTSUPP;
    else {
        struct fb_rect busy={0,0,(int32_t)device.width,(int32_t)device.height};
        if (!present_begin(&device,&busy)) e=-EBUSY;
        else {
            /* The lease may overwrite the desktop's retained video cache.
             * Its old coordinates must never become valid again on resume. */
            if (acquire) video_cache_epoch++;
            verify_writes();
            *first=0; *end=offscreen_end(first); *epoch=video_cache_epoch;
            if (!(a->capabilities(a->ctx)&1u)) e=-EIO;
            (void)present_end(&device,&busy,false);
        }
    }
    presenter_unlock();
    return e;
}
/* A read-only predicate: no offscreen query (which may allocate), engine
 * submission, or scanout change. The caller still proves its epoch when it
 * submits; this only chooses whether SHOW needs to preserve a row-0 owner. */
bool fbdev_resident_can_flip(uint32_t generation, uint32_t epoch)
{
    kmutex_lock(&presenter);
    const struct accel_ops *a=acceleration;
    bool yes=live() && generation==device.generation && epoch==video_cache_epoch &&
        !changing && !accel_inflight && !accel_initializing && !render3d_preparing &&
        !render3d_pin_acceleration && !device.windowed && a && a->flip &&
        (a->capabilities(a->ctx)&1u);
    presenter_unlock();
    return yes;
}
static uint32_t resident_log_generation;
static const char *resident_log_method;
/* Presenter held. Admission must not drain work or lazily claim VRAM. */
static int resident_admission(uint32_t generation, uint32_t epoch, uint32_t flags)
{
    const struct accel_ops *a=acceleration;
    if (!live() || generation!=device.generation || epoch!=video_cache_epoch) return -EAGAIN;
    if (changing || accel_inflight || accel_initializing || render3d_preparing || render3d_pin_acceleration) return -EBUSY;
    if (!a || !(a->capabilities(a->ctx)&1u)) return -EOPNOTSUPP;
    if ((flags && scanout_uncertain) || ((flags&CIUKI_PRESENT2D_DONOTWAIT) && !a->cpu_ready(a->ctx))) return -EBUSY;
    return 0;
}
int fbdev_resident_admit(uint32_t generation, uint32_t epoch)
{
    kmutex_lock(&presenter);
    int e=resident_admission(generation,epoch,CIUKI_PRESENT2D_DONOTWAIT);
    presenter_unlock();
    return e;
}
/* fx-hlblack2: one row out of video memory in aligned 32-bit loads: bytes
 * up to the source's alignment, whole words, the tail in bytes (Linux
 * arch/x86/lib/iomem.c memcpy_fromio: align the I/O side, then rep movs).
 * The READ used to load byte by byte; on write-combined or uncached video
 * memory every load is a bus access (trial upd13f: 640x480x16 read back in
 * 396-468 ms, "syscall-slow ... Display op=513 action=9"). */
static void vram_read_row(uint8_t *to, const volatile uint8_t *from, size_t bytes)
{
    while (bytes && ((uintptr_t)from&3u)) { *to++=*from++; bytes--; }
    const volatile uint32_t *words=(const volatile uint32_t *)(const void *)from;
    for (;bytes>=4;bytes-=4,to+=4) {
        uint32_t value=*words++;
        memcpy(to,&value,4);
    }
    from=(const volatile uint8_t *)(const void *)words;
    while (bytes--) *to++=*from++;
}
extern void w32_paint_transfer(uint64_t,bool,bool) __attribute__((weak));
int fbdev_resident_command(uint32_t generation, uint32_t epoch, unsigned operation,
                           const struct fb_rect *r, int32_t x, int32_t y,
                           uint32_t colour, void *rows, uint32_t pitch)
{
    if (!r || r->x<0 || r->y<0 || r->width<=0 || r->height<=0) return -EINVAL;
    kmutex_lock(&presenter);
    int e=0;
    bool cpu_upload=false;
    bool show_attempted=false;
    bool nonblocking=operation==CIUKI_PRESENT2D_SHOW && (colour&CIUKI_PRESENT2D_DONOTWAIT);
    bool no_retrace=operation==CIUKI_PRESENT2D_SHOW && colour;
    const struct accel_ops *a=acceleration;
    uint32_t first=0, end=0, bytes=device.bpp/8;
    struct fb_rect busy={0,0,(int32_t)device.width,(int32_t)device.height};
    e=resident_admission(generation,epoch,operation==CIUKI_PRESENT2D_SHOW ? colour : 0);
    if (e) { presenter_unlock(); return e; }
    end=offscreen_end(&first);
    if ((uint64_t)(uint32_t)r->x+(uint32_t)r->width>device.width ||
             row_band(r->y,(uint32_t)r->height,first,end)<0 ||
             (operation==CIUKI_PRESENT2D_COPY && (x<0 ||
              (uint64_t)(uint32_t)x+(uint32_t)r->width>device.width ||
              row_band(y,(uint32_t)r->height,first,end)<0))) e=-EINVAL;
    else if ((operation==CIUKI_PRESENT2D_READ || operation==CIUKI_PRESENT2D_WRITE) &&
             (!rows || !bytes || pitch<(uint32_t)r->width*bytes ||
              (uint64_t)pitch*(uint32_t)r->height>FBDEV_NATIVE_BAND_BYTES)) e=-EINVAL;
    else if (!present_begin(&device,&busy)) e=-EBUSY;
    else {
        service_begin();
        e=nonblocking ? 0 : a->sync(a->ctx);
        if (!e && !a->cpu_ready(a->ctx)) e=-EIO;
        if (!e && scanout_uncertain) {
            e=scanout_ops==a && scanout_generation==generation && a->flip ?
                a->flip(a->ctx,scanout_row,true) : -EIO;
            if (!e) scanout_uncertain=false;
        }
        if (!e) {
            if (operation==CIUKI_PRESENT2D_FILL)
                e=a->fill_rect ? a->fill_rect(a->ctx,r,colour) : -EOPNOTSUPP;
            else if (operation==CIUKI_PRESENT2D_COPY)
                e=a->copy_rect ? a->copy_rect(a->ctx,r,x,y) : -EOPNOTSUPP;
            else if (operation==CIUKI_PRESENT2D_WRITE) {
                e=row_band(r->y,(uint32_t)r->height,first,end)>0 ? offscreen_cpu_write(r,r,rows,pitch,first,end) : -EOPNOTSUPP;
                if (!e) cpu_upload=true;
                if (e==-EOPNOTSUPP && a->write_rect) e=a->write_rect(a->ctx,r,r,rows,pitch);
                if (e==-EOPNOTSUPP && row_band(r->y,(uint32_t)r->height,first,end)==0) {
                    swdib_write(&device,r,r,rows,pitch); e=0; cpu_upload=true;
                }
            }
            else if (operation==CIUKI_PRESENT2D_SHOW) {
                show_attempted=true;
                e=r->x || r->width!=(int32_t)device.width || r->height!=(int32_t)device.height ? -EINVAL :
                    a->flip ? scanout_row==(uint32_t)r->y && scanout_ops==a && scanout_generation==generation ? 0 : a->flip(a->ctx,(uint32_t)r->y,!colour) :
                    !r->y ? 0 : a->copy_rect ? a->copy_rect(a->ctx,r,0,0) : -EOPNOTSUPP;
            } else if (operation==CIUKI_PRESENT2D_READ) {
                bool windowed=(uint32_t)r->y+(uint32_t)r->height>device.height;
                const volatile uint8_t *src=windowed ? vram_window((uint64_t)(uint32_t)r->y*device.pitch,
                    (uint32_t)r->height*device.pitch,first,end) : device.mapped+(size_t)r->y*device.pitch;
                if (!src) e=-EIO;
                else for (int32_t row=0;row<r->height;row++)
                    vram_read_row((uint8_t *)rows+(size_t)row*pitch,
                        src+(size_t)row*device.pitch+(size_t)r->x*bytes,(size_t)r->width*bytes);
                if (windowed && src) vmm_revoke_mmio(capture_window,capture_capacity);
            } else e=-EINVAL;
        }
        /* Account completed transfers before the trailing sync or user
         * copy can fail. A SHOW flip moves no bytes. A blit-only SHOW
         * copies offscreen rows to row zero without a CPU readback. */
        if (!e && w32_paint_transfer) {
            bool copy=operation==CIUKI_PRESENT2D_COPY ||
                (operation==CIUKI_PRESENT2D_SHOW && !a->flip && r->y);
            bool read=operation==CIUKI_PRESENT2D_READ;
            if (copy || read || operation==CIUKI_PRESENT2D_FILL || operation==CIUKI_PRESENT2D_WRITE)
                w32_paint_transfer((uint64_t)r->width*r->height*bytes,read,copy);
        }
        /* No replay after a possibly partial engine operation. */
        if (!e && !nonblocking) e=a->sync(a->ctx);
        if (show_attempted && e && a->flip) {
            /* Do not publish the target or leave a stale cached-row hit.
             * If recovery also fails, even a new allocation's clear is
             * refused until the former front has been restored. */
            if (scanout_ops!=a || scanout_generation!=generation) scanout_row=0;
            scanout_ops=a;scanout_generation=generation;
            scanout_uncertain=true;
            if (!no_retrace) scanout_uncertain=a->flip(a->ctx,scanout_row,true)!=0;
        }
        if (show_attempted && !e) {
            scanout_row=a->flip ? (uint32_t)r->y : 0;scanout_ops=a;scanout_generation=generation;
            fbdev_render3d_scanout(scanout_row*device.pitch,true);
            const char *method=r->y ? (a->flip ? "flip" : "blit") : "visible";
            if (resident_log_generation!=generation || resident_log_method!=method) {
                resident_log_generation=generation;resident_log_method=method;
                klog("[display] present2d method=%s generation=%u row=%u pitch=%u",
                     method,generation,(uint32_t)r->y,device.pitch);
            }
        }
        if (!e && operation==CIUKI_PRESENT2D_FILL) display_driver_count(CIUKI_ENGINE_FILL,true);
        if (!e && operation==CIUKI_PRESENT2D_COPY) display_driver_count(CIUKI_ENGINE_COPY,true);
        if (!e && operation==CIUKI_PRESENT2D_WRITE) display_driver_count(CIUKI_ENGINE_WRITE,!cpu_upload);
        service_end();
        (void)present_end(&device,&busy,false);
    }
    presenter_unlock();
    return e;
}
/* Whole milliseconds of g_ticks that contain one period: the tick count is
 * read once at the flip and once at the check, each up to 1 ms late. */
static uint32_t flip_period_ms(void)
{
    uint32_t us=lease_flip.period_us ? lease_flip.period_us : FLIP_PERIOD_ASSUMED_US;
    return (us+999u)/1000u+1u;
}
static void *flip_window;
static uint32_t flip_capacity;
static bool flip_idle(int handle, gen_t generation) { (void)handle; (void)generation; return true; }
/* Release the "vbe" second page: the mapping, then its claim. Presenter
 * not held (registry_quiesce runs its proof in thread context). */
static void flip_release(int handle, gen_t generation, void *mapped)
{
    if (mapped && flip_window) vmm_revoke_mmio(flip_window, flip_capacity);
    if (handle >= 0 && !registry_quiesce(handle, generation, flip_idle)) (void)registry_release(handle, generation);
}
/* Presenter held: forget the state; returns what flip_release must free. */
static void flip_take(int *handle, gen_t *generation, void **mapped)
{
    *handle=lease_flip.handle; *generation=lease_flip.handle_generation; *mapped=lease_flip.mapped;
    lease_flip=(struct flip_state){.handle=-1};
    /* fx-hlmenu4 round 4 (review F5): the second page is gone, and the
     * pointer drawn into it with it; lsc_promote never restores a page
     * lsc_map no longer reaches (it counted a spurious -EIO). */
    lsc_forget(1);
}
static bool flip_engine_ready(const struct accel_ops *ops)
{
    return ops && ops==acceleration && !accel_initializing && !accel_blocked && ops->flip && ops->write_rect &&
        (ops->capabilities(ops->ctx)&1u) && !render3d_preparing && !render3d_parked && !render3d_pin_acceleration;
}
/* fx-scperf: the BIOS display start only on a mode the BIOS set. On a mode
 * a native provider set (T23 trial upd12q: StarCraft's 640x480x8 lease,
 * path=native-driver, no accelerator at 8 bpp) the VESA driver's screen is
 * not active and biosvm_video_display_start refuses every call (-EBUSY):
 * the lease's first frame went whole into a second page that was never
 * shown ("present flip=refused method=vbe error=-16") before the copy into
 * the visible page took over. Such a lease now goes direct from the start. */
static bool flip_vbe_ready(void)
{
    return !acceleration && !accel_initializing && biosvm_video_display_start && !render3d_preparing &&
        !render3d_parked && (!display_present_firmware_flip || display_present_firmware_flip());
}
static bool flip_live(uint32_t generation)
{
    if (!live() || generation!=device.generation || device.windowed || lease_flip.generation!=generation || !lease_flip.row) return false;
    return lease_flip.mapped ? flip_vbe_ready() : flip_engine_ready(lease_flip.ops);
}
uint32_t fbdev_flip_page(uint32_t generation, const char **method, uint32_t *hidden)
{
    int old_handle=-1; gen_t old_generation=0; void *old_mapped=0;
    kmutex_lock(&presenter);
    uint32_t row=0;
    if (flip_live(generation)) row=lease_flip.row;
    else if (live() && generation==device.generation && !device.windowed && !changing &&
             (device.bpp==8 || device.bpp==16 || device.bpp==32) && device.pitch && device.height) {
        if (lease_flip.row) flip_take(&old_handle,&old_generation,&old_mapped);
        /* fx-hlmenu4 round 2: each activation proves its own rows (the
         * Savage owner's start_engine drops the last layout's proof), as
         * the OFFSCREEN query and the resident info do before they read
         * them; cached once it ran, under the drawing claim it needs. */
        if (flip_engine_ready(acceleration)) {
            struct fb_rect busy={0,0,(int32_t)device.width,(int32_t)device.height};
            if (present_begin(&device,&busy)) { verify_writes(); (void)present_end(&device,&busy,false); }
        }
        uint32_t first=0, end=offscreen_end(&first);
        uint32_t at=(device.height>first ? device.height : first)+FLIP_ALIGN-1;
        at-=at%FLIP_ALIGN;
        uint64_t bytes=(uint64_t)device.pitch*(device.height+device.height);
        if (flip_engine_ready(acceleration) && end && (uint64_t)at+device.height<=end) {
            lease_flip=(struct flip_state){.generation=generation,.row=at,.method="engine",.ops=acceleration,.handle=-1};
            lsc_forget(1);   /* fx-gamecursor2: a new second page carries no pointer */
            if (video_cache_epoch<INT32_MAX) video_cache_epoch++; /* the offscreen rows are the lease's */
            flip_timing_init(true);
            row=at;
        } else if (flip_vbe_ready() && device.phys && bytes<=g_boot.display.vram_bytes &&
                   (uint64_t)device.phys+bytes<=UINT32_MAX) {
            if (!flip_window) {
                flip_capacity=PAGE_ALIGN_UP(2u*change_capacity+PAGE_SIZE);
                flip_window=change_capacity ? vmm_reserve_mmio(flip_capacity) : 0;
            }
            uint32_t page=device.pitch*device.height;
            int h=flip_window ? registry_claim(RES_MMIO,device.phys+page,device.phys+2u*page,"fbdev-flip",false) : -1;
            gen_t hg=h>=0 ? registry_get((unsigned)h)->generation : 0;
            uint8_t *mapped=h>=0 ? vmm_replace_framebuffer(flip_window,flip_capacity,device.phys,2u*page) : 0;
            if (h>=0 && (!mapped || registry_activate(h,hg))) {
                if (mapped) vmm_revoke_mmio(flip_window,flip_capacity);
                registry_quarantine(h,hg); mapped=0; h=-1;
            }
            if (mapped) {
                lease_flip=(struct flip_state){.generation=generation,.row=device.height,.method="vbe",.mapped=mapped,
                    .handle=h,.handle_generation=hg};
                lsc_forget(1);   /* fx-gamecursor2 */
                flip_timing_init(false);
                row=device.height;
            }
        }
    }
    if (method) *method=row ? lease_flip.method : 0;
    if (hidden) *hidden=row ? (lease_flip.shown ? 0 : lease_flip.row) : 0;
    presenter_unlock();
    if (old_handle>=0 || old_mapped) flip_release(old_handle,old_generation,old_mapped);
    return row;
}
int fbdev_flip_rows(uint32_t generation, uint32_t page, unsigned x, unsigned y, unsigned width,
                    unsigned rows, const void *pixels, uint32_t stride)
{
    if (!pixels || !width || !rows) return -EINVAL;
    kmutex_lock(&presenter);
    int e=0;
    unsigned bytes=device.bpp/8;
    if (!flip_live(generation)) e=-EIO;
    else if ((page && page!=lease_flip.row) || page==lease_flip.shown) e=-EINVAL; /* never the shown page */
    else if (x>=device.width || width>device.width-x || y>=device.height || rows>device.height-y ||
             !bytes || stride<width*bytes || (uint64_t)width*bytes*rows>FBDEV_NATIVE_BAND_BYTES) e=-EINVAL;
    else if (!page || lease_flip.mapped) {
        /* Page 0 is the device's own mapping; the "vbe" second page is the
         * CPU alias of both pages. */
        struct fb_device v=device;
        if (page) { v.mapped=lease_flip.mapped; v.height=page+device.height; v.size=device.pitch*v.height; }
        struct fb_rect r={(int32_t)x,(int32_t)(page+y),(int32_t)width,(int32_t)rows};
        struct fb_rect busy={(int32_t)x,(int32_t)y,(int32_t)width,(int32_t)rows};
        if (!present_begin(&device,&busy)) e=-EBUSY;
        else {
            if (acceleration && (acceleration->sync(acceleration->ctx) || !acceleration->cpu_ready(acceleration->ctx))) e=-EIO;
            if (!e) lsc_exclude(page ? 1u : 0u,x,y,width,rows);   /* fx-gamecursor2 */
            if (!e) swdib_write(&v,&r,&r,pixels,stride);
            (void)present_end(&device,&busy,false);
        }
    } else {
        struct fb_rect busy={0,0,(int32_t)device.width,(int32_t)device.height};
        struct fb_rect dst={(int32_t)x,(int32_t)(page+y),(int32_t)width,(int32_t)rows};
        if (!present_begin(&device,&busy)) e=-EBUSY;
        else {
            verify_writes();
            lsc_exclude(page ? 1u : 0u,x,y,width,rows);   /* fx-gamecursor2: before the engine writes there */
            /* FRAME already carries native pixels. Use the same qualified
             * WC aperture as DISPLAY_ACCEL uploads before resorting to
             * engine host-data writes (one uncached store per pixel on
             * Savage). A failed idle proof must never replay on the engine.
             * The flip still uses the family's display-start operation. */
            uint32_t first=0, end=offscreen_end(&first);
            e=offscreen_cpu_write(&dst,&dst,pixels,stride,first,end);
            bool native=false;
            if (e==-EOPNOTSUPP) {
                native=true;
                service_begin();
                e=acceleration->write_rect(acceleration->ctx,&dst,&dst,pixels,stride);
                service_end();
            }
            if (!e) display_driver_count(CIUKI_ENGINE_WRITE,native);
            (void)present_end(&device,&busy,false);
        }
    }
    presenter_unlock();
    return e;
}
int fbdev_flip_settle(uint32_t generation)
{
    kmutex_lock(&presenter);
    int e=flip_live(generation) ? 0 : -EIO;
    uint64_t shown_ms=lease_flip.shown_ms, since=g_ticks-shown_ms;
    uint32_t period_ms=flip_period_ms();
    bool waited=e || since>=period_ms || !shown_ms;
    /* fx-gq3b: not under another request's claim; the timed wait below. */
    if (!waited && !lease_flip.mapped && lease_flip.ops->wait_vblank && !engine_claimed()) {
        /* The engine's own retrace wait (Savage VerticalRetraceWait): the
         * start written by the last flip is latched when it returns. */
        service_begin();
        e=lease_flip.ops->wait_vblank(lease_flip.ops->ctx);
        service_end();
        waited=true;
    }
    presenter_unlock();
    /* Otherwise one refresh period since the flip includes its retrace. */
    if (!waited) while (g_ticks-shown_ms<period_ms) task_sleep_ms(1);
    return e;
}
uint32_t fbdev_flip_timing(uint32_t generation, const char **source)
{
    kmutex_lock(&presenter);
    bool live=lease_flip.row && lease_flip.generation==generation;
    uint32_t us=live ? lease_flip.period_us : 0;
    if (source) *source=live ? lease_flip.timing : 0;
    presenter_unlock();
    return us;
}
int fbdev_flip_show(uint32_t generation, uint32_t page)
{
    kmutex_lock(&presenter);
    int e=flip_live(generation) ? 0 : -EIO;
    /* fx-gq3b: an engine flip waits for another request's claim to end
     * (bounded), then re-validates the lease; -EBUSY after the bound. */
    if (!e && !lease_flip.mapped) e=flip_claim_wait() ? -EBUSY : flip_live(generation) ? 0 : -EIO;
    if (!e && page && page!=lease_flip.row) e=-EINVAL;
    if (!e) lsc_page_ready(page ? 1u : 0u);   /* fx-gamecursor2: the pointer is on the page before it is shown */
    if (!e && !lease_flip.mapped) {
        service_begin();
        e=lease_flip.ops->flip(lease_flip.ops->ctx,page,false);
        service_end();
    }
    bool firmware=!e && lease_flip.mapped, measure=firmware && lease_flip.firmware_measure;
    if (measure) lease_flip.firmware_measure=false;
    presenter_unlock();
    /* The BIOS VM is entered without the presenter (its own request lock
     * orders firmware access; biosvm checks again that no accelerator
     * runs). VESAAdjustFrame's 4F07h waits for the retrace itself. */
    if (firmware) e=biosvm_video_display_start(0,page);
    /* fx-hlplay round 5: BL=80h sets the start during the vertical retrace
     * (VBE Core 3.0, function 07h): a second call with the same start
     * returns at the next retrace, one refresh after the first. */
    uint32_t measured=0;
    if (measure && !e && g_tsc_per_ms) {
        uint64_t first=fb_read_tsc();
        if (!biosvm_video_display_start(0,page)) {
            uint64_t us=(fb_read_tsc()-first)*1000u/g_tsc_per_ms;
            if (us>=FLIP_PERIOD_MIN_US && us<=FLIP_PERIOD_MAX_US) measured=(uint32_t)us;
        }
    }
    kmutex_lock(&presenter);
    if (!e && lease_flip.generation==generation) {
        lease_flip.shown=page; lease_flip.shown_ms=g_ticks;
        if (measured) { lease_flip.period_us=measured; lease_flip.timing="retrace"; }
        lsc_page_ready(page ? 1u : 0u);   /* fx-gamecursor2: a move while the flip was programmed */
    }
    presenter_unlock();
    return e;
}
void fbdev_flip_home(void)
{
    kmutex_lock(&presenter);
    /* fx-gq3b: an engine page waits (bounded) for another request's claim,
     * when an engine flip is otherwise possible. */
    bool claimed=lease_flip.row && lease_flip.shown && !lease_flip.mapped && flip_engine_ready(lease_flip.ops) &&
                 flip_claim_wait();
    bool shown=lease_flip.row && lease_flip.shown, engine=shown && !lease_flip.mapped && flip_engine_ready(lease_flip.ops),
         firmware=shown && lease_flip.mapped && live() && lease_flip.generation==device.generation;
    if (engine && !claimed) {
        service_begin();
        (void)lease_flip.ops->flip(lease_flip.ops->ctx,0,false);
        service_end();
    } else if (shown && !lease_flip.mapped && lease_flip.ops && lease_flip.ops==acceleration && !accel_initializing) {
        /* The engine flip cannot run: a claim outlived the bound, or a 3D
         * claim is pinned or parked (a lease that flipped, then opened a
         * Mesa client: flip_engine_ready refuses, and the page stayed on
         * screen while 3D presented to row 0). The display start alone,
         * the register program of the panic path (accel_ops.panic_home: no
         * engine access, no wait), with the presenter held, so no holder
         * is inside a register sequence; its claim and pause hook stay its
         * own. Without it, the next engine entry homes the page
         * (scanout_home_locked). */
        if (lease_flip.ops->panic_home) lease_flip.ops->panic_home(lease_flip.ops->ctx);
        else { scanout_row=lease_flip.shown; scanout_ops=lease_flip.ops; scanout_generation=device.generation; }
        klog("[display] flip home under a claim inflight=%u batch=%u render3d=%u method=%s",
             (unsigned)accel_inflight,batch_owner ? 1u : 0u,render3d_parked || render3d_pin_acceleration ? 1u : 0u,
             lease_flip.ops->panic_home ? "register" : "deferred");
    }
    int handle=-1; gen_t generation=0; void *mapped=0;
    flip_take(&handle,&generation,&mapped);
    /* fx-gamecursor2: the second page is gone; row 0 shows the pointer. */
    lsc_forget(1);
    lsc_page_ready(0);
    presenter_unlock();
    if (firmware && biosvm_video_display_start) (void)biosvm_video_display_start(0,0);
    if (handle>=0 || mapped) flip_release(handle,generation,mapped);
}
/* fx-hlplay round 5: the panic path. Interrupts are off and the panic may
 * have interrupted the presenter, a flip or the BIOS VM: no lock, no
 * firmware, no engine wait, no allocation. Every family that flips resets
 * its display start with register writes (accel_ops.panic_home; the Savage
 * owner's SavageAdjustFrame to row 0), whatever the bookkeeping says: a
 * flip interrupted between its register write and its record is homed too.
 * fx-legacydrm round 5: also a family without accel_ops.flip whose DRI1
 * module page-flips a Mesa client's planes (Rage 128, Radeon: r128_cce_flip,
 * radeon_cp_flip) defines panic_home; the others never show another page. */
void fbdev_panic_scanout_home(void)
{
    const struct accel_ops *a=__atomic_load_n(&acceleration,__ATOMIC_ACQUIRE);
    if (a && a->panic_home) a->panic_home(a->ctx);
    scanout_row=0; scanout_ops=0;
    module_page.offset=0;   /* fx-legacydrm round 6: panic_home showed row 0 */
}
/* The "vbe" method's display start is VESAAdjustFrame through the BIOS VM,
 * which a panic may have interrupted: the fatal screen, drawn into row 0,
 * is copied into the second page through the write-combined alias of both
 * pages, so the CRTC shows it on either page (also while a 4F07h was in
 * flight). Aligned dword copies; at most one page. */
void fbdev_panic_mirror(void)
{
    uint8_t *pages=lease_flip.mapped, *visible=device.mapped;   /* the console's alias of row 0 */
    uint32_t row=lease_flip.row, pitch=device.pitch, height=device.height;
    if (!pages || !visible || !row || !pitch || !height || row<height || device.windowed) return;
    const volatile uint32_t *src=(const volatile uint32_t *)(const void *)visible;
    volatile uint32_t *dst=(volatile uint32_t *)(void *)(pages+(size_t)row*pitch);
    for (size_t i=0,n=(size_t)pitch*height/4u;i<n;i++) dst[i]=src[i];
    framebuffer_write_drain();
}
/* A mode change programs a new display start; only the bookkeeping and
 * the second page's mapping and claim go (change_begin, presenter free). */
static void flip_forget(void)
{
    kmutex_lock(&presenter);
    int handle=-1; gen_t generation=0; void *mapped=0;
    if (lease_flip.row) flip_take(&handle,&generation,&mapped);
    presenter_unlock();
    if (handle>=0 || mapped) flip_release(handle,generation,mapped);
}

/* --- fx-gamecursor2 (begin): the software pointer over a present lease ---
 * f5-presenter-display.md "Lease pointer". Windows 98 shows the pointer over
 * an exclusive full-screen program through the display driver: a hardware
 * cursor where the chip has one, otherwise (and for colour cursors the chip
 * cannot show) the DIB engine's software cursor. Windows 95 DDK "Cursor
 * Support" (techshelps.github.io/MSDN/WIN95DDK/HTML/S2807.HTM): "Minidrivers
 * for display adapters that do not support a hardware cursor can use the DIB
 * engine cursor functions to set, move, and manage a software cursor";
 * "Most minidrivers should just let the DIB Engine's software cursor code
 * handle the drawing of the color cursor"; "A driver has to dynamically
 * 'turn off' its hardware cursor and 'turn on' the DIB Engine's software
 * cursor". DIB_BeginAccess CURSOREXCLUDE: "Exclude the cursor (if a software
 * cursor) from the given rectangle"; Windows 3.1 DDK MoveCursor: "screen bits
 * under the current cursor position are restored and the bits under the new
 * position are saved".
 *
 * Only a present lease uses it (display_present.c begins and ends it with
 * the lease's generation); the desktop draws its own software pointer
 * otherwise. Every write of the leased picture passes this file: the CPU
 * band writes (present_native_rows/spans, flip_rows), the engine band
 * writes (flip_rows' write_rect) and, bracketed by exclude/include, the 3D
 * paths. Each removes the pointer from the page it writes where the band
 * overlaps it (save-under back), and the page on screen gets it again after
 * the write; a page about to be flipped to gets it before the flip, so the
 * scanout never shows a frame without it and the program's pixels are never
 * left under it. Screen reads (capture) see the saved pixels instead.
 * Presenter held for every state change and pixel access. */
#include "lease_cursor_core.h"
static struct {
    uint32_t generation;          /* the lease's framebuffer generation; 0: no lease */
    bool sw, visible, shape, indexed;
    bool hw_visible;              /* fx-hlcursor: the hardware cursor shows the lease's pointer */
    bool owed;                    /* fx-glqual: the shown page owes the pointer's current state */
    unsigned excluded;            /* a 3D frame is being written to the scanout */
    int32_t x, y;
    uint32_t w, h, serial;
    uint32_t *palette, *argb;
    struct lcur_saved *page;    /* [0] row 0, [1] the flip's second page, [2] a DRI1 module's flipped plane */
    /* fx-hltrain: the two-colour shape a software pointer was made from,
     * kept so the hardware cursor can take it over (lsc_promote). */
    bool mono;
    uint32_t mono_mask[32], mono_image[32], mono_fg, mono_bg;
    struct fbdev_lease_cursor_stats stats;
} lsc;
static struct lease_cursor_backing {
    uint32_t palette[256], argb[LCUR_MAX * LCUR_MAX];
    struct lcur_saved page[3];
} *cursor_backing;
int fbdev_buffers_reserve(void)
{
    if (!cursor_backing) cursor_backing=kpages_alloc(sizeof(*cursor_backing));
    if (!cursor_backing) return -ENOMEM;
    lsc.palette=cursor_backing->palette; lsc.argb=cursor_backing->argb; lsc.page=cursor_backing->page;
    return 0;
}
static bool lsc_lease(uint32_t generation)
{
    return cursor_backing && lsc.generation && lsc.generation==device.generation && generation==device.generation && device.present;
}
static void lsc_format(struct lcur_format *f)
{
    *f=(struct lcur_format){.bytes=device.bpp/8,.red_size=device.red_size,.red_pos=device.red_pos,
        .green_size=device.green_size,.green_pos=device.green_pos,.blue_size=device.blue_size,.blue_pos=device.blue_pos,
        .palette=lsc.indexed && device.bpp==8 ? lsc.palette : 0};
}
/* The packed pixel of a colour in the leased mode: the nearest entry of
 * the program's palette on an indexed lease (the DAC holds that palette). */
static uint32_t lsc_native(uint32_t rgb)
{
    if (lsc_lease(device.generation) && lsc.indexed && device.bpp==8) return lcur_nearest(lsc.palette,rgb&0xffffffu);
    return swdib_pack(&device,rgb);
}
static unsigned lsc_shown(void)
{
    if (module_page_live()) return 2u;   /* fx-legacydrm round 6 (R5-6) */
    return lease_flip.row && lease_flip.generation==device.generation && lease_flip.shown==lease_flip.row ? 1u : 0u;
}
static bool lsc_usable(void)
{
    return device.mapped && !device.windowed && (device.bpp==8 || device.bpp==16 || device.bpp==32) &&
        device.pitch>=device.width*(device.bpp/8);
}
/* CPU view of rows [first, first+rows) of a page: row 0's mapping, the
 * "vbe" flip's alias, or the engine page through capture_page's uncached
 * window (revoked by lsc_unmap). */
static bool lsc_map(unsigned slot, uint32_t first, uint32_t rows, struct lcur_page *p, bool *windowed)
{
    *windowed=false;
    *p=(struct lcur_page){.pitch=device.pitch,.width=device.width,.height=device.height,.first=first,.rows=rows};
    if (!lsc_usable() || !rows || first>device.height || rows>device.height-first) return false;
    if (!slot) { p->base=device.mapped+(size_t)first*device.pitch; return true; }
    uint64_t at;
    if (slot==2) {
        /* fx-legacydrm round 6 (R5-6): the module's plane, once its flip ran. */
        if (!module_page_live() || !module_page.settled) return false;
        at=(uint64_t)module_page.offset+(uint64_t)first*device.pitch;
    } else {
        if (!lease_flip.row || lease_flip.generation!=device.generation) return false;
        if (lease_flip.mapped) { p->base=lease_flip.mapped+(size_t)(lease_flip.row+first)*device.pitch; return true; }
        at=(uint64_t)(lease_flip.row+first)*device.pitch;
    }
    if (!vmm_revoke_mmio) return false;
    uint32_t video_first=0,video_end=slot==1 ? offscreen_end(&video_first):0;
    if (slot==1 && !video_end) return false;
    uint8_t *m=vram_window(at,rows*device.pitch,video_first,video_end);
    if (!m) return false;
    *windowed=true; p->base=m;
    return true;
}
static void lsc_unmap(bool windowed) { if (windowed && vmm_revoke_mmio) vmm_revoke_mmio(capture_window,capture_capacity); }
static int lsc_cpu(void)
{
    /* fx-hlcursor: inside a parked 3D claim pixels are written only through
     * the borrowed claim (present_begin_cpu: the client proved at its park
     * that nothing it queued writes the scanout); that engine is the
     * client's and is never synchronised from here (it was, from the band
     * writers that borrow it). */
    if (accel_inflight && render3d_parked) return 0;
    if (acceleration && (acceleration->sync(acceleration->ctx) || !acceleration->cpu_ready(acceleration->ctx))) return -EIO;
    return 0;
}
/* fx-hlcursor: the pointer's pixels may be written now: the presenter's
 * drawing claim, or a parked 3D claim borrowed as the CPU band writers
 * borrow it. Presenter held. */
static bool lsc_begin(struct fb_rect *busy, bool *borrowed)
{
    *busy=(struct fb_rect){0,0,(int32_t)device.width,(int32_t)device.height};
    return present_begin_cpu(busy,borrowed);
}
static void lsc_end(struct fb_rect *busy, bool borrowed) { present_end_cpu(busy,borrowed); }
/* fx-hlcursor: a 3D client's claim parked between its requests during this
 * lease (fbdev_render3d_park: the presenter is free, drawing and
 * accel_inflight stay the client's). The lease's pointer still answers:
 * the display driver's MoveCursor runs at mouse-interrupt time, "outside of
 * the main thread of Windows processing" (Windows 3.1 DDK MoveCursor), so
 * no drawing in progress delays it. The Savage hardware cursor is CRTC
 * registers and its own reserved image area (xf86-video-savage 2.3.9
 * savage_cursor.c: SavageSetCursorPosition writes CR46-CR49/CR4E/CR4F,
 * SavageLoadCursorImage the CursorKByte area, SavageShowCursor CR45), no
 * engine state; the software pointer's pixels wait for lsc_begin. The presenter
 * this request holds keeps the client from resuming meanwhile
 * (fbdev_render3d_resume takes it). */
static bool render3d_claim_parked(void)
{
    return accel_inflight && render3d_parked && !accel_initializing && !batch_owner && !changing && acceleration &&
        render3d_pin_acceleration==acceleration;
}
static bool lsc_parked_claim(void) { return lsc_lease(device.generation) && render3d_claim_parked(); }
/* A lease's pointer request refused busy (T23 evidence; presenter held). */
static void lsc_busy(uint32_t generation) { if (lsc_lease(generation)) lsc.stats.busy++; }
static void lsc_hw_same(uint32_t generation) { if (lsc_lease(generation)) lsc.stats.hw_same++; }
/* fx-glqual (upd12p: lease-cursor draws=0 errors=582/2183 on every Mesa
 * lease): the pointer's state changed but the shown page could not follow
 * (a parked 3D claim without its owner's proof that nothing queued writes
 * the scanout). The page owes it until a later draw settles it: the next
 * frame, flip or request, the owner's next proven park or the claim's
 * release (lsc_settle). deferred counts each wait once, paid each one a
 * later draw settled, so the record tells whether every wait ended. */
static void lsc_owe(void)
{
    if (!lsc.owed) lsc.stats.deferred++;
    lsc.owed=true;
}
static void lsc_paid(unsigned slot)
{
    if (lsc.owed && !lsc.excluded && slot==lsc_shown()) { lsc.owed=false; lsc.stats.paid++; }
}
static void lsc_hw_count(const struct ciuki_accel_request *q, int err)
{
    if (err || !lsc_lease(q->generation)) return;
    if (accel_inflight && render3d_parked) lsc.stats.parked++;
    if (q->operation==CIUKI_ACCEL_CURSOR_SET) {
        lsc.stats.hw_shapes++;
        bool show=(q->rect.width&CIUKI_CURSOR_SET_SHOW)!=0;
        if (show && !lsc.hw_visible) lsc.stats.hw_shows++;
        lsc.hw_visible=show;
    } else if (q->operation==CIUKI_ACCEL_CURSOR_MOVE) lsc.stats.hw_moves++;
    else if (q->operation==CIUKI_ACCEL_CURSOR_SHOW) {
        if (q->colour && !lsc.hw_visible) lsc.stats.hw_shows++;
        if (!q->colour && lsc.hw_visible) lsc.stats.hw_hides++;
        lsc.hw_visible=q->colour!=0;
    }
}
static void lsc_hw_tracked(uint32_t generation)
{
    if (!lsc_lease(generation)) return;
    lsc.stats.hw_tracked++;
    if (accel_inflight && render3d_parked) lsc.stats.parked++;
}
static void lsc_error(int e) { if (e) { lsc.stats.errors++; lsc.stats.last_error=e; } }
static int lsc_restore(unsigned slot)
{
    struct lcur_saved *s=&lsc.page[slot];
    if (!s->drawn) return 0;
    if (!s->cw) { s->drawn=false; return 0; }
    struct lcur_format f; lsc_format(&f);
    struct lcur_page p; bool windowed;
    /* Without a view the saved pixels cannot go back: forget them (the
     * pointer stays until the program's next frame covers it). */
    if (!lsc_map(slot,s->cy,s->ch,&p,&windowed)) { s->drawn=false; return -EIO; }
    lcur_restore(&f,&p,s);
    lsc_unmap(windowed);
    lsc.stats.restores++;
    return 0;
}
static int lsc_draw(unsigned slot)
{
    struct lcur_saved *s=&lsc.page[slot];
    struct lcur_page whole={.pitch=device.pitch,.width=device.width,.height=device.height,.rows=device.height};
    uint32_t cx,cy,cw,ch;
    if (!lcur_clip(&whole,lsc.x,lsc.y,lsc.w,lsc.h,&cx,&cy,&cw,&ch)) {
        s->drawn=true; s->x=lsc.x; s->y=lsc.y; s->serial=lsc.serial; s->cw=s->ch=0;
        return 0;
    }
    struct lcur_format f; lsc_format(&f);
    struct lcur_page p; bool windowed;
    if (!lsc_map(slot,cy,ch,&p,&windowed)) return -EIO;
    lcur_draw(&f,&p,lsc.argb,lsc.w,lsc.h,lsc.x,lsc.y,lsc.serial,s);
    lsc_unmap(windowed);
    if (!s->drawn) return -EIO;
    lsc.stats.draws++;
    return 0;
}
/* The page shows the pointer as it is now (or none). Presenter held and
 * the caller's drawing claim taken. */
static bool lsc_current(unsigned slot)
{
    const struct lcur_saved *s=&lsc.page[slot];
    bool want=lsc.sw && lsc.visible && lsc.shape && !lsc.excluded;
    return s->drawn==want && (!want || (s->x==lsc.x && s->y==lsc.y && s->serial==lsc.serial));
}
static int lsc_sync(unsigned slot)
{
    bool want=lsc.sw && lsc.visible && lsc.shape && !lsc.excluded;
    if (lsc_current(slot)) { lsc_paid(slot); return 0; }
    /* fx-legacydrm round 6 (R5-6): a module plane whose flip is still queued
     * may still be drawn by the engine: the pointer waits for the family's
     * settle (its flip age, fbdev_render3d_scanout) and is owed meanwhile. */
    if (slot==2 && !(module_page_live() && module_page.settled)) { lsc_owe(); return 0; }
    int e=lsc_cpu();
    if (!e) e=lsc_restore(slot);
    if (!e && want) e=lsc_draw(slot);
    framebuffer_write_drain();
    lsc_error(e);
    if (!e) lsc_paid(slot);
    return e;
}
/* fx-hltrain: a two-colour pointer that went to software only because no
 * hardware cursor was usable when its shape arrived goes to the hardware
 * cursor as soon as one is. Presenter held, no drawing claim.
 *
 * A lease is granted with its mode set, and the mode's accelerator starts
 * after the grant (the driver's engine initialisation: 106 ms on the trial
 * Savage, then the 3D probe). The desktop sets the lease's pointer at the
 * grant, so that first shape was always drawn in software, and stayed so
 * until the program changed the cursor shape. A software pointer leaves the
 * page for every frame that overlaps it and returns after it: over a
 * program that repaints continuously (the Half-Life launcher's animation)
 * it blinked from the start (trial upd13h boot 128: "lease-cursor
 * token=7880 software=1 ... draws=379 restores=379 excludes=165" beside
 * "lease-cursor-hw ... hw_shapes=42 ... final=hw").
 *
 * Windows 98: the display driver decides for each SetCursor whether its
 * hardware cursor can show the shape and falls back to the DIB engine's
 * software cursor otherwise (Windows 95 DDK, Display Drivers, "Cursor
 * Support": SetCursor/MoveCursor/CheckCursor); the driver is loaded and its
 * hardware initialised before the first cursor is set, so a two-colour
 * 32x32 pointer is never in software on a chip with a hardware cursor. */
static bool lsc_hardware(void)
{
    return acceleration && !accel_initializing && !policy_software_cursor() &&
        (acceleration->capabilities(acceleration->ctx)&2u);
}
static bool lsc_promote(void)
{
    if (!lsc_lease(device.generation) || !lsc.sw || !lsc.shape || !lsc.mono || !lsc_hardware()) return false;
    struct fb_rect busy={0,0,(int32_t)device.width,(int32_t)device.height};
    bool claimed=present_begin(&device,&busy);
    if (!claimed && !render3d_claim_parked()) return false;
    struct accel_cursor cursor;
    memcpy(cursor.mask,lsc.mono_mask,sizeof(cursor.mask)); memcpy(cursor.image,lsc.mono_image,sizeof(cursor.image));
    cursor.foreground=lsc_native(lsc.mono_fg); cursor.background=lsc_native(lsc.mono_bg);
    cursor.foreground_rgb=lsc.mono_fg&0xffffffu; cursor.background_rgb=lsc.mono_bg&0xffffffu; cursor.exact_rgb=true;
    int err=acceleration->cursor_show(acceleration->ctx,false);
    if (!err) err=acceleration->cursor_set(acceleration->ctx,&cursor);
    if (!err) { batch_cursor_shape=true; hw_cursor_remember(&cursor); } else hw_cursor_loaded.ops=0;
    if (!err && lsc.visible) {
        err=acceleration->cursor_move(acceleration->ctx,lsc.x,lsc.y);
        if (!err) err=acceleration->cursor_show(acceleration->ctx,true);
    }
    /* A refused hardware cursor leaves the software pointer as it was. */
    if (err) (void)acceleration->cursor_show(acceleration->ctx,false);
    if (claimed) (void)present_end(&device,&busy,false);
    if (err) { lsc.mono=false; return false; }
    lsc.sw=false; lsc.mono=false; lsc.hw_visible=lsc.visible;
    lsc.stats.promoted++; lsc.stats.hw_shapes++;
    if (lsc.visible) lsc.stats.hw_shows++;
    /* The software pixels leave the shown page now, or at the next frame.
     * fx-hlmenu4: and every other page they were drawn into (the flip's
     * back page, a settled module plane), so no later flip, copy or seed
     * shows a second, stale pointer beside the hardware one (Windows 95 DDK
     * "Cursor Support": "A driver has to dynamically 'turn off' its
     * hardware cursor and 'turn on' the DIB Engine's software cursor", and
     * the reverse here: the software cursor's screen bits are restored, as
     * Windows 3.1 DDK MoveCursor restores "screen bits under the current
     * cursor position"). A page left drawn because the claim is busy is still
     * restored before it is shown (lsc_page_ready) or written
     * (lsc_exclude, fbdev_lease_cursor_exclude). */
    bool borrowed;
    if (lsc_begin(&busy,&borrowed)) {
        unsigned shown=lsc_shown();
        (void)lsc_sync(shown);
        int e=0;
        /* Slots 0 and 1: a live module plane is the shown page (lsc_shown
         * is 2 whenever module_page_live()), restored by lsc_sync above. A
         * second page that is gone or of another generation holds nothing
         * to restore (review F5): forgotten, no error. */
        for (unsigned slot=0;slot<2 && !e;slot++) {
            if (slot==shown || !lsc.page[slot].drawn) continue;
            if (slot==1 && (!lease_flip.row || lease_flip.generation!=device.generation)) { lsc_forget(1); continue; }
            e=lsc_cpu();
            if (!e) e=lsc_restore(slot);
        }
        framebuffer_write_drain();
        lsc_error(e);
        lsc_end(&busy,borrowed);
    }
    else if (!lsc_current(lsc_shown())) lsc_owe();
    return true;
}
static void lsc_forget(unsigned slot) { if (cursor_backing) lsc.page[slot].drawn=false; }
/* Before a band is written to SLOT at x,y,w,h (caller: presenter, drawing
 * claim): the pointer's saved pixels go back where the band overlaps it. */
static void lsc_exclude(unsigned slot, unsigned x, unsigned y, unsigned w, unsigned h)
{
    if (!lsc_lease(device.generation) || !lcur_overlaps(&lsc.page[slot],x,y,w,h)) return;
    int e=lsc_cpu();
    if (!e) e=lsc_restore(slot);
    framebuffer_write_drain();
    lsc_error(e);
    lsc.stats.excludes++;
}
/* After a band reached SLOT: the page on screen shows the pointer again. */
static void lsc_written(unsigned slot)
{
    if (lsc_lease(device.generation) && slot==lsc_shown()) (void)lsc_sync(slot);
}
/* Presenter held, no claim: the page the scanout shows (or is about to). */
static void lsc_page_ready(unsigned slot)
{
    /* fx-hlcursor: a page that already shows the pointer as it is needs no
     * claim (every 3D frame counted a busy claim as an error before, also
     * with the pointer hidden: Quake III's errors=2183..9771); a busy one
     * leaves the change for the next frame, flip or request (deferred). */
    if (!lsc_lease(device.generation)) return;
    (void)lsc_promote();   /* fx-hltrain: before the page gets a software pointer the hardware cursor can show */
    if (lsc_current(slot)) { lsc_paid(slot); return; }
    struct fb_rect busy; bool borrowed;
    if (!lsc_begin(&busy,&borrowed)) { lsc_owe(); return; }
    (void)lsc_sync(slot);
    lsc_end(&busy,borrowed);
}
/* fx-glqual: the owed pointer. Presenter held. released: the 3D claim has
 * just ended (fbdev_render3d_leave), the display is free. Otherwise the
 * claim is parking (fbdev_render3d_park, still the client's drawing claim,
 * render3d_parked already set so lsc_cpu never synchronises the client's
 * engine): only with its owner's proof that nothing queued writes the
 * scanout (fbdev_render3d_park_screen), as present_begin_cpu borrows it.
 * A Mesa game that stops presenting (a menu waiting for input) still shows
 * the pointer where the mouse left it, not at the next frame or request. */
static void lsc_settle(bool released)
{
    if (!lsc.owed || !lsc_lease(device.generation) || lsc.excluded) return;
    if (released) { lsc_page_ready(lsc_shown()); return; }
    if (!render3d_park_screen || !accel_inflight || batch_owner) return;
    (void)lsc_sync(lsc_shown());
}
static void lsc_capture_patch(uint8_t *rows, uint32_t row_bytes, unsigned first, unsigned count)
{
    if (!lsc_lease(device.generation)) return;
    struct lcur_format f; lsc_format(&f);
    lcur_patch(&f,&lsc.page[lsc_shown()],rows,row_bytes,first,count);
}
/* The position a request names, or the motion-time tracker's. */
static void lsc_position(int32_t x, int32_t y)
{
    if (pointer_track_position) (void)pointer_track_position(device.generation,&x,&y);
    lsc.x=x; lsc.y=y;
}
/* CURSOR_SET/MOVE/SHOW of the lease's desktop (fbdev_accel_request, the
 * presenter held, generation checked). hardware: the mode has a usable
 * hardware cursor. 1: continue with it. */
static int lsc_request(const struct ciuki_accel_request *q, bool hardware)
{
    if (hardware && !lsc.sw) return 1;
    if (!lsc_usable()) return -EOPNOTSUPP;
    if (q->operation==CIUKI_ACCEL_CURSOR_SHOW && q->colour && !lsc.shape) return -ENODEV;
    /* fx-hlcursor: the state changes now; the pixels follow at once under
     * the claim (or a parked 3D claim that proved the scanout idle), else at
     * the next frame, flip or request (lsc_page_ready): a parked 3D claim
     * answered every request -EBUSY before, so the pointer of a 3D lease
     * never moved (Quake III: desktop refused=214..238). */
    struct fb_rect busy; bool borrowed;
    bool claimed=lsc_begin(&busy,&borrowed);
    if (accel_inflight && render3d_parked) lsc.stats.parked++;
    int e=0;
    bool handed=false;
    if (q->operation==CIUKI_ACCEL_CURSOR_SET && hardware) {
        /* A two-colour shape goes back to the hardware cursor; the software
         * pixels leave the shown page now (a hidden page's before it is
         * shown, lsc_page_ready), or at the next frame when busy. */
        lsc.sw=false; lsc.mono=false; handed=true;
    } else if (q->operation==CIUKI_ACCEL_CURSOR_SET) {
        lcur_from_mono(q->cursor_mask,q->cursor_image,q->colour&0xffffffu,q->background&0xffffffu,lsc.argb);
        memcpy(lsc.mono_mask,q->cursor_mask,sizeof(lsc.mono_mask)); memcpy(lsc.mono_image,q->cursor_image,sizeof(lsc.mono_image));
        lsc.mono_fg=q->colour; lsc.mono_bg=q->background; lsc.mono=true;   /* fx-hltrain: lsc_promote */
        lsc.w=lsc.h=32; lsc.shape=lsc.sw=true; lsc.serial++; lsc.stats.shapes++; lsc.hw_visible=false;
        if (q->rect.width&CIUKI_CURSOR_SET_SHOW) {
            lsc_position(q->rect.dst_x,q->rect.dst_y);
            if (!lsc.visible) lsc.stats.shows++;
            lsc.visible=true;
        } else lsc.visible=false;   /* as the hardware cursor_set: loaded hidden */
    } else if (q->operation==CIUKI_ACCEL_CURSOR_MOVE) {
        lsc_position(q->rect.dst_x,q->rect.dst_y); lsc.stats.moves++;
    } else {
        if (q->colour && !lsc.visible) lsc.stats.shows++;
        if (!q->colour && lsc.visible) lsc.stats.hides++;
        lsc.visible=q->colour!=0;
    }
    if (claimed) e=lsc_sync(lsc_shown());
    else if (!lsc_current(lsc_shown())) lsc_owe();   /* fx-glqual */
    if (claimed) lsc_end(&busy,borrowed);
    if (lsc.sw) lsc.stats.software=true;
    return handed && !e ? 1 : e;
}
/* fx-hlmenu4 round 2 (lead decision 2, 2026-12-07): the lease's pointer
 * requests during the accelerator's start after a grant. fbdev refused them
 * (-EBUSY) while accel_initializing: on T23 boot 151 (lease 31239, "savage
 * ready us=1523157") the pointer could not be drawn or moved for 1.5 s
 * ("busy=149", the desktop's "refused=6 last_error=-16"). They are now kept:
 * the latest shape (CURSOR_SET), position (SET with SHOW, MOVE, the
 * motion-time tracker) and visibility (SET's SHOW bit, SHOW) win, and the
 * resulting state is applied once, through the ordinary path, when the
 * accelerator is ready (accel_marker_step), when its start failed
 * (accel_initialize) or at the next request. Windows 98 loads the display
 * minidriver and initialises its hardware before USER's first SetCursor
 * reaches it (Windows 95 DDK "Cursor Support": SetCursor/MoveCursor are
 * display-driver entry points); the Savage X driver likewise sets up its
 * hardware cursor only after the mode and the 2D engine (xf86-video-savage
 * 2.3.9 SavageScreenInit: SavageModeInit, savage_driver.c:3320, then
 * SavageInitAccel, :3416, then SavageHWCursorInit, :3427, which calls
 * xf86InitCursor, savage_cursor.c:155), so no request meets a half-started
 * engine there either. Presenter held throughout. */
static struct {
    uint32_t generation;          /* the lease the state belongs to; 0: nothing kept */
    bool shape, position, visibility, visible;
    int32_t x, y;
    struct ciuki_accel_request set;
    unsigned failures;            /* fx-hlmenu4 round 4: replays answered neither 0 nor busy */
} lsc_queue;
/* fx-hlmenu4 round 4 (review F4). The desktop was answered 0 when its
 * request was kept, so it believes the pointer loaded and shown and sends
 * nothing more until it changes. A replay refused busy (a drawing claim:
 * a 3D client's, unparked) is kept and tried again when that claim parks
 * or ends (fbdev_render3d_park/leave) and at the next request or tracker
 * move. A replay refused otherwise is counted (lease-cursor errors=,
 * lease-cursor-kept lost=), tried again at those same points up to
 * LSC_QUEUE_TRIES times, and reported: lsc_resend names the lease, and the
 * desktop's next MOVE or SHOW of it is answered -ESTALE ("the pointer you
 * set did not reach the screen"), on which the desktop sends its shape
 * again (apps/desktop/compositor.c lease_pointer_refused) and gets the
 * real answer. A SET or a colour pointer supersedes both. */
#define LSC_QUEUE_TRIES 3u
static uint32_t lsc_resend;
static bool lsc_queue_open(uint32_t generation)
{
    if (!accel_initializing || !lsc_lease(generation)) return false;
    if (lsc_queue.generation != generation) lsc_queue = (__typeof__(lsc_queue)){.generation = generation};
    lsc.stats.queued++;
    return true;
}
static bool lsc_enqueue(const struct ciuki_accel_request *q)
{
    if (!lsc_queue_open(q->generation)) return false;
    if (q->operation == CIUKI_ACCEL_CURSOR_SET) {
        lsc_queue.set = *q; lsc_queue.shape = true;
        lsc_queue.visible = (q->rect.width & CIUKI_CURSOR_SET_SHOW) != 0; lsc_queue.visibility = true;
        if (lsc_queue.visible) { lsc_queue.x = q->rect.dst_x; lsc_queue.y = q->rect.dst_y; lsc_queue.position = true; }
    } else if (q->operation == CIUKI_ACCEL_CURSOR_MOVE) {
        lsc_queue.x = q->rect.dst_x; lsc_queue.y = q->rect.dst_y; lsc_queue.position = true;
    } else {
        lsc_queue.visible = q->colour != 0; lsc_queue.visibility = true;
    }
    return true;
}
static bool lsc_enqueue_track(uint32_t generation, int32_t x, int32_t y)
{
    if (!lsc_queue_open(generation)) return false;
    lsc_queue.x = x; lsc_queue.y = y; lsc_queue.position = true;
    return true;
}
/* Presenter held, accelerator not starting. One request a kept field:
 * the shape with its visibility and position (a SET loads a shape hidden
 * unless SHOW is set, as the hardware cursor_set), else a move and a show.
 * The tracker's position, when armed, still overrides (lsc_position, the
 * hardware SET/MOVE). */
static void lsc_queue_apply(void)
{
    if (!lsc_queue.generation) return;
    if (accel_initializing || !live() || changing) return;   /* kept: a later point applies it */
    __typeof__(lsc_queue) k = lsc_queue;
    lsc_queue.generation = 0;
    if (!lsc_lease(k.generation)) return;
    struct ciuki_accel_request r[3];
    unsigned n = 0;
    if (k.shape) {
        r[n] = k.set;
        r[n].rect.width = (r[n].rect.width & ~CIUKI_CURSOR_SET_SHOW) | (k.visible ? CIUKI_CURSOR_SET_SHOW : 0u);
        if (k.position) { r[n].rect.dst_x = k.x; r[n].rect.dst_y = k.y; }
        n++;
    } else {
        if (k.position) r[n++] = (struct ciuki_accel_request){.size = sizeof(r[0]), .operation = CIUKI_ACCEL_CURSOR_MOVE,
            .rect = {.dst_x = k.x, .dst_y = k.y}};
        if (k.visibility) r[n++] = (struct ciuki_accel_request){.size = sizeof(r[0]), .operation = CIUKI_ACCEL_CURSOR_SHOW,
            .colour = k.visible ? 1u : 0u};
    }
    for (unsigned i = 0; i < n; i++) {
        r[i].generation = k.generation;
        bool hw = false;
        int e = cursor_request_locked(&r[i], &hw);
        if (hw) lsc_hw_count(&r[i], e);
        /* The requester was answered already: a busy drawing claim keeps
         * the state for the claim's park or end, the next request or
         * tracker move (all apply it first). fx-hlmenu4 round 4: another
         * refusal is counted, reported to the desktop (lsc_resend) and
         * tried again a bounded number of times. */
        if (e == -EBUSY) { lsc_queue = k; lsc.stats.kept_busy++; return; }
        if (e) {
            lsc_error(e); lsc.stats.kept_lost++;
            lsc_resend = k.generation;
            if (++k.failures < LSC_QUEUE_TRIES) lsc_queue = k;
            return;
        }
    }
    if (n) lsc.stats.replayed++;
    if (lsc_resend == k.generation) lsc_resend = 0;   /* a retry reached the screen */
}
/* The desktop's MOVE or SHOW of a lease whose kept pointer did not reach
 * the screen: -ESTALE once, so it sends the shape again (presenter held). */
static int lsc_resend_check(const struct ciuki_accel_request *q)
{
    if (!lsc_resend || lsc_resend != q->generation) return 0;
    if (q->operation == CIUKI_ACCEL_CURSOR_SET || q->operation == CIUKI_ACCEL_CURSOR_ARGB) { lsc_resend = 0; return 0; }
    if (q->operation == CIUKI_ACCEL_CURSOR_SHOW && !q->colour) return 0;   /* a hide stands; the next show is told */
    lsc_resend = 0; lsc.stats.kept_stale++;
    return -ESTALE;
}
/* The motion-time tracker's move (fbdev_cursor_track, presenter held). */
static bool lsc_track(uint32_t generation, int32_t x, int32_t y, int *err)
{
    if (!lsc_lease(generation) || !lsc.sw) return false;
    struct fb_rect busy; bool borrowed;
    lsc.x=x; lsc.y=y; lsc.stats.tracked++;   /* fx-hlcursor: the position stands; pixels when possible */
    if (accel_inflight && render3d_parked) lsc.stats.parked++;
    if (!lsc_begin(&busy,&borrowed)) { if (!lsc_current(lsc_shown())) lsc_owe(); *err=0; return true; }
    *err=lsc_sync(lsc_shown());
    lsc_end(&busy,borrowed);
    return true;
}
void fbdev_lease_cursor_begin(uint32_t generation, bool indexed)
{
    if (!cursor_backing) return;
    kmutex_lock(&presenter);
    lsc.generation=generation==device.generation ? generation : 0;
    lsc.sw=lsc.visible=lsc.shape=lsc.hw_visible=lsc.owed=lsc.mono=false; lsc.indexed=indexed; lsc.excluded=0;
    lsc.page[0].drawn=lsc.page[1].drawn=lsc.page[2].drawn=false; lsc.serial++;
    memset(lsc.palette,0,sizeof(cursor_backing->palette));   /* the lease's palette starts black (display_present.c grant) */
    lsc.stats=(struct fbdev_lease_cursor_stats){0};
    lsc_queue.generation=0;   /* fx-hlmenu4 round 2: nothing kept from another lease */
    lsc_resend=0;             /* fx-hlmenu4 round 4 */
    presenter_unlock();
}
void fbdev_lease_cursor_end(struct fbdev_lease_cursor_stats *out)
{
    if (!cursor_backing) { if (out) memset(out,0,sizeof(*out)); return; }
    kmutex_lock(&presenter);
    /* fx-hlcursor: which pointer showed it when the lease ended. */
    lsc.stats.final=lsc.sw && lsc.visible && lsc.shape ? 1u : !lsc.sw && lsc.hw_visible ? 2u : 0u;
    if (lsc_lease(device.generation) && (lsc.page[0].drawn || lsc.page[1].drawn || lsc.page[2].drawn)) {
        /* The program's last frame, without the pointer, until the desktop's
         * mode and picture return. */
        struct fb_rect busy; bool borrowed;
        if (lsc_begin(&busy,&borrowed)) {
            /* Both pages: the revoke shows row 0 again after this. */
            int e=lsc_cpu();
            if (!e) e=lsc_restore(0);
            if (!e) e=lsc_restore(1);
            /* fx-legacydrm round 6: a module plane still shown (its client
             * not closed yet); a plane no longer shown is the client's. */
            if (!e && module_page_live() && module_page.settled) e=lsc_restore(2);
            framebuffer_write_drain();
            lsc_error(e);
            lsc_end(&busy,borrowed);
        }
    }
    if (out) *out=lsc.stats;
    lsc_queue.generation=0;   /* fx-hlmenu4 round 2: a start that outlived the lease applies nothing */
    lsc_resend=0;             /* fx-hlmenu4 round 4 */
    lsc.generation=0; lsc.sw=lsc.visible=lsc.shape=lsc.hw_visible=lsc.owed=lsc.mono=false; lsc.excluded=0;
    lsc.page[0].drawn=lsc.page[1].drawn=lsc.page[2].drawn=false;
    presenter_unlock();
}
void fbdev_lease_cursor_palette(uint32_t generation, const uint32_t palette[256])
{
    kmutex_lock(&presenter);
    if (lsc_lease(generation) && lsc.indexed) {
        memcpy(lsc.palette,palette,sizeof(cursor_backing->palette));
        lsc.serial++;   /* the pointer's colours are the nearest entries of the new palette */
        if (lsc.sw) lsc_page_ready(lsc_shown());
    }
    presenter_unlock();
}
/* fx-q3scanout (render3d.h): the claim's client wrote, or queued a write of,
 * the whole visible scanout: an exclusive full-screen GL client's swap, whose
 * destination is the scanout itself (the primary surface of Windows'
 * exclusive mode, the DRI1 front buffer). A PRESENT's copy is preceded by
 * fbdev_lease_cursor_exclude, which puts the pointer's saved pixels back
 * first; this write is queued inside a control, so the saved pixels are
 * dropped unrestored (the frame covers them) and the pointer is owed: the
 * next park with the owner's proof, or the claim's release, draws it over
 * the new frame (lsc_settle). Presenter held (the claim's). */
void fbdev_render3d_scanout_written(void);
void fbdev_render3d_scanout_written(void)
{
    if (!lsc_lease(device.generation)) return;
    if (lsc.page[0].drawn || lsc.page[1].drawn || lsc.page[2].drawn) {
        lsc_forget(0); lsc_forget(1); lsc_forget(2);
        lsc.stats.excludes++;
    }
    if (lsc.sw && lsc.visible && lsc.shape) lsc_owe();
}
/* The 3D paths write the scanout with the engine, outside the band
 * writers: the pointer leaves the screen before, and returns after. */
void fbdev_lease_cursor_exclude(uint32_t generation)
{
    kmutex_lock(&presenter);
    if (lsc_lease(generation)) {
        lsc.excluded++;
        if (lsc.page[0].drawn || lsc.page[1].drawn || lsc.page[2].drawn) {
            struct fb_rect busy; bool borrowed;
            int e=0;
            /* fx-hlcursor: through a parked 3D claim that proved the scanout
             * idle too; otherwise the engine's frame covers the pointer's
             * pixels and only the save-under is dropped (no error). */
            if (lsc_begin(&busy,&borrowed)) {
                e=lsc_cpu();
                if (!e) e=lsc_restore(0);
                if (!e) e=lsc_restore(1);
                if (!e && module_page_live() && module_page.settled) e=lsc_restore(2);   /* fx-legacydrm round 6 */
                framebuffer_write_drain();
                lsc_end(&busy,borrowed);
            } else lsc_owe();   /* fx-glqual: settled at the include's draw */
            /* Never leave a save-under the engine may overwrite. */
            lsc_error(e); lsc_forget(0); lsc_forget(1); lsc_forget(2);
            lsc.stats.excludes++;
        }
    }
    presenter_unlock();
}
void fbdev_lease_cursor_include(uint32_t generation)
{
    kmutex_lock(&presenter);
    if (lsc_lease(generation) && lsc.excluded && !--lsc.excluded && lsc.sw) lsc_page_ready(lsc_shown());
    presenter_unlock();
}
/* CIUKI_ACCEL_CURSOR_ARGB (grants.c copied the pixels): a colour pointer
 * over the lease, always the software one (no driver offers a colour
 * hardware cursor: accel_ops.cursor_limits is unset everywhere). */
int fbdev_cursor_argb(uint32_t generation, int32_t x, int32_t y, uint32_t w, uint32_t h, bool show,
                      const uint32_t *pixels)
{
    if (!cursor_backing) return -ENOMEM;
    if (!pixels || !w || !h || w>LCUR_MAX || h>LCUR_MAX) return -EINVAL;
    if (!initialized || !device.present) return -ENODEV;
    if (changing) return -EBUSY;
    kmutex_lock(&presenter);
    int e=-ENODEV;
    struct fb_rect busy={0,0,(int32_t)device.width,(int32_t)device.height};
    if (!live()) goto done;
    /* fx-hlcursor: as fbdev_accel_request, through a parked 3D claim too. */
    if (accel_initializing || (accel_inflight && !(generation==device.generation && lsc_parked_claim()))) {
        lsc_busy(generation); e=-EBUSY; goto done;
    }
    if (generation!=device.generation) { e=-EAGAIN; goto done; }
    /* fx-hlmenu4 round 4 (review F3): the colour pointer supersedes the
     * shape, position and visibility kept during the accelerator's start;
     * replayed later, the old two-colour SET took the pointer back to the
     * hardware cursor with the old shape, and the desktop, which believes
     * the colour shape loaded, never sent it again. */
    if (lsc_queue.generation==generation) lsc_queue.generation=0;
    if (lsc_resend==generation) lsc_resend=0;
    if (!lsc_lease(generation) || !lsc_usable()) { e=-EOPNOTSUPP; goto done; }
    bool borrowed;
    bool claimed=lsc_begin(&busy,&borrowed);
    if (!claimed && !lsc_parked_claim()) { lsc_busy(generation); e=-EBUSY; goto done; }
    if (accel_inflight && render3d_parked) lsc.stats.parked++;
    e=0;
    if (!lsc.sw && acceleration && (acceleration->capabilities(acceleration->ctx)&2u))
        e=acceleration->cursor_show(acceleration->ctx,false);   /* the hardware cursor gives way */
    else if (!lsc.sw && acceleration && acceleration->cursor_off) { e=acceleration->cursor_off(acceleration->ctx); hw_cursor_loaded.ops=0; }
    if (!e) {
        memcpy(lsc.argb,pixels,(size_t)w*h*4u);
        lsc.w=w; lsc.h=h; lsc.shape=lsc.sw=true; lsc.mono=false; lsc.serial++; lsc.stats.colour++; lsc.stats.software=true;
        lsc.hw_visible=false;
        if (show) {
            lsc_position(x,y);
            if (!lsc.visible) lsc.stats.shows++;
            lsc.visible=true;
        } else lsc.visible=false;
        if (claimed) e=lsc_sync(lsc_shown());
        else if (!lsc_current(lsc_shown())) lsc_owe();   /* fx-glqual */
    }
    if (claimed) lsc_end(&busy,borrowed);
done:
    presenter_unlock();
    return e;
}
/* --- fx-gamecursor2 (end) --- */
/* fx-legacydrm round 6 (lead decision R5-6; docs/design/mesa-drm-port.md
 * L.12.1). Inside the family's 3D section (presenter and drawing claim the
 * family's). A flip to another page voids the save-under of the page the
 * CRTC leaves: that plane is the client's back buffer again and its next
 * frame covers it (restoring the saved pixels would race the engine's
 * drawing there); the pointer is owed on the new page until it settles. */
void fbdev_render3d_scanout(uint32_t offset, bool settled)
{
    bool live=module_page_live();
    if (live && module_page.offset==offset) {
        if (settled) module_page.settled=true;
        return;
    }
    if (!live && !offset) return;
    lsc_forget(2);
    module_page=(struct module_page_state){.generation=offset ? device.generation : 0,.offset=offset,
        .ops=offset ? acceleration : 0,.settled=settled};
    if (lsc_lease(device.generation) && lsc.sw && lsc.visible && lsc.shape && !lsc.excluded &&
        !lsc_current(lsc_shown())) lsc_owe();
}
/* Presenter held: the lease's software pointer waits for the module's
 * queued flip (the family then waits for that flip before it parks, so the
 * pointer is drawn on the page the user sees). */
bool fbdev_render3d_pointer_owed(void)
{
    return module_page_live() && !module_page.settled && lsc_lease(device.generation) && lsc.sw && lsc.visible &&
        lsc.shape && !lsc.excluded;
}

/* ---- fx-kmod K1: the display class of the module loader (KM8-KM10) ----
 * docs/design/kernel-modules.md KM10.4 (steps 1-5) and KM10.6. The kmod worker
 * calls these in order for one binding; every one runs in task context and
 * may take the presenter. The unlocked entry paths into provider code (no
 * presenter) are: the video registry's record, desktop_presented, summary and
 * info readers and the match/probe walk (video/registry.c, through
 * display_driver_enter), this file's marker worker steps and power settle, the
 * self-test's qualify_3d (selftest_checks.c): each enters the binding with
 * display_driver_enter and gives its built-in answer when the entry is
 * refused. The load step itself (accel_stub_load) and the steps after the
 * commit are serialized by accel_queued, which the query refuses on. The
 * DPMS and power calls of display.c run inside a change or the switch they
 * hold, which the fence drains. Everything else runs under the presenter or
 * `changing`. */
static int display_ops_verify(uint32_t provider, const void *ops, const struct kmod_device *dev, const char **field)
{
    if (display_driver_verify_companion(provider, ops, dev)) { if (field) *field = "companion"; return -1; }
    if (display_driver_verify_bar && display_driver_verify_bar(provider, ops, dev)) {
        if (field) *field = "framebuffer_bar";
        return -1;
    }
    return 0;
}
static bool display_binding_is_current(struct kmod_binding b)
{
    struct display_binding_ref ref;
    return display_driver_binding(&ref) && ref.index == b.index && ref.generation == b.generation;
}
/* Step 1: no side effect. Busy states refuse with their static label. */
static int display_ops_query(struct kmod_binding b, const char **reason)
{
    if (!display_binding_is_current(b)) return 0;
    const char *r = display_handback_query ? display_handback_query() : 0;
    uint32_t serial;
    bool close_busy = close_inflight(&serial) != 0;
    if (!r) {
        kmutex_lock(&presenter);
        if (render3d_preparing || render3d_claim_parked() || render3d_pin_acceleration || close_busy) r = "busy_3d";
        else if (changing || accel_initializing || accel_queued || accel_inflight || batch_owner || powering ||
                 render3d_mode_waiting) r = "busy_change";
        presenter_unlock();
    }
    /* fx-kmod K2 (KM10.4 step 1, KM10.7.1): an application's 3D on the bound
     * module (a context of the attached render3d service, a DRM client that
     * is not the desktop's own). Asked without the presenter: the service's
     * users take the presenter inside their reservation. */
    if (!r && w32_render3d_unbind_busy && w32_render3d_unbind_busy()) r = "busy_3d";
    if (r && reason) *reason = r;
    return r != 0;
}
/* Step 3, reversible up to the accelerator's settled stop: the recovery
 * admission. A transient refusal changed nothing and recorded nothing. */
static int display_ops_fence(struct kmod_binding b, const char **reason)
{
    if (!display_binding_is_current(b)) { unbind_live = false; return KMOD_FENCE_OK; }
    unbind_binding = b; unbind_commit_armed = true;
    int e = display_handback_admit ? display_handback_admit() : -ENOSYS;
    unbind_commit_armed = false;
    if (e < 0) { if (reason) *reason = "busy_change"; return KMOD_FENCE_REFUSED; }
    /* Past the point of no return: no later change_end may restart 2D. */
    unbind_live = true;
    kmutex_lock(&presenter);
    unbind_blocked = true; accel_blocked = true; quarantine_block = false;
    presenter_unlock();
    return KMOD_FENCE_OK;
}
/* Clears every slot of KM10.7.1's display table (steps 5 and 9). Idempotent. */
static void display_slots_clear(void)
{
    kmutex_lock(&presenter);
    acceleration = 0; adapter = 0; accel_recovered_2d = 0;
    scanout_ops = 0; scanout_row = 0; scanout_uncertain=false; lease_flip.ops = 0;
    module_page.ops = 0; module_page.offset = 0;
    render3d_cancel_prepare = 0; render3d_pin_acceleration = 0;
    batch_cursor_shape = false;
    display_driver_unbind();
    presenter_unlock();
    if (hangdiag_display_reporter) hangdiag_display_reporter(0);   /* KM10.7.1: the NMI reads the pointer once */
    if (display_unbind_clear) display_unbind_clear();
    /* fx-kmod K2: the Linux DRM adapter's owner record and route (built in
     * and exported once; KM10.7.1). The service was closed before this. */
    if (linuxdrm_ciuki_unbind_clear) linuxdrm_ciuki_unbind_clear();
    if (linuxdrm_kernel_unbind_clear) linuxdrm_kernel_unbind_clear();   /* an unattached route record */
}
/* fx-kmod K2 (KM10.4 step 4.3, KM10.7 "Stacks", KM10.7.1 "probe worker
 * tasks"): the join of the tasks the module created. The accelerator's stop
 * ran under the presenter and could only ask its qualification worker to
 * leave (render3d_probe_worker.h bg_exit_request); here, in the kmod worker
 * and outside the presenter, the idle-priority task gets the processor until
 * no task's entry, argument or stack frame lies in the module's runs, as
 * Linux kthread_stop waits for the thread to exit before its caller frees
 * what the thread ran in (kernel/kthread.c v6.12). Bounded: a task that does
 * not leave is found by the unload's dry-run scan (kind=task or kind=stack),
 * which keeps the module loaded. The module is the one whose read-only run
 * holds the bound descriptor. Returns the references left. */
#define UNBIND_JOIN_MS 1000u
/* The live module whose read-only run holds the bound descriptor. */
static bool unbind_module(const struct display_driver *provider, struct kmod_record *rec)
{
    uint32_t a = (uint32_t)(uintptr_t)provider;
    if (!provider || !kmod_record_copy) return false;
    for (unsigned i = 0; i < KMOD_MODULES_MAX; i++)
        if (kmod_record_copy(i, rec) && rec->state == KMOD_REC_LIVE && a >= rec->ro_base &&
            a - rec->ro_base < rec->ro_bytes)
            return true;
    return false;
}
static unsigned unbind_tasks_join(const struct display_driver *provider)
{
    struct kmod_record rec = {0};
    if (!task_references || !unbind_module(provider, &rec)) return 0;
    unsigned left = 0;
    for (unsigned waited = 0;; waited++) {
        left = task_references(rec.ro_base, rec.ro_base + rec.ro_bytes);
        if (rec.rw_bytes) left += task_references(rec.rw_base, rec.rw_base + rec.rw_bytes);
        if (task_stack_references) left += task_stack_references(rec.ro_base, rec.ro_base + rec.ro_bytes);
        if (!left || waited >= UNBIND_JOIN_MS) break;
        task_sleep_ms(1);
    }
    if (left) klog("[kmod] join name=%s tasks=%u waited_ms=%u result=timeout", rec.name, left, UNBIND_JOIN_MS);
    return left;
}
static const char *handback_state_name(unsigned state)
{
    return state == CIUKI_DISPLAY_RECOVERY_NORMAL ? "normal" : state == CIUKI_DISPLAY_RECOVERY_SAFE ? "safe" :
           state == CIUKI_DISPLAY_RECOVERY_TEXT ? "text" : "blocked";
}
/* Step 4, the hand-back (KM10.6 steps 4-10): the ladder, then, when the
 * display no longer uses the module (NORMAL, SAFE or TEXT), every retained
 * pointer is cleared and the change ends. BLOCKED keeps everything: the
 * binding is quarantined and 2D stays blocked. */
static int display_ops_stop(struct kmod_binding b, const char **reason)
{
    if (!unbind_live) return 0;
    /* Binding lifetime is independent of whether 2D acceleration remains
     * published. Keep the real provider through the hand-back and stop. */
    const struct display_driver *provider = display_driver_bound();
    if (!provider) provider = adapter;
    if (kmod_unbind_commit_point) kmod_unbind_commit_point(b);
    struct display_handback r = {.state = CIUKI_DISPLAY_RECOVERY_BLOCKED, .result = -ENOSYS};
    if (display_handback_run) display_handback_run(&r);
    const struct kmod_manifest *m = kmod_manifest ? kmod_manifest() : 0;
    int mi = kmod_binding_module ? kmod_binding_module(b) : -1;
    const char *name = m && m->header && mi >= 0 && (unsigned)mi < m->header->module_count ? m->modules[mi].name : "-";
    klog("[kmod] handback name=%s result=%d mode=%u state=%s", name, r.result, r.mode, handback_state_name(r.state));
    int e = 0;
    if (r.state == CIUKI_DISPLAY_RECOVERY_BLOCKED) {
        e = r.result ? r.result : -EIO;
        kmutex_lock(&presenter);
        accel_block();
        presenter_unlock();
        if (reason) *reason = "handback";
    } else {
        /* fx-kmod K2. The display is on its firmware mode (or text). Before
         * anything is cleared: the module's worker tasks leave, then the
         * render3d service and its DRM client close and are freed
         * (KM10.7.1). A service that cannot close (still at work, or
         * quarantined for the boot: its memory names the module's backend
         * and state and is never freed) fails the stop: the binding stays
         * QUARANTINED, the module loaded, 2D blocked, and every slot keeps
         * pointing at code that is still there (KM10.8 "Stop not proven
         * idle"). */
        (void)unbind_tasks_join(provider);
        int closed = w32_render3d_unbind ? w32_render3d_unbind() : 0;
        /* The shared X server's run of the module's DDX port (a port's stop
         * only leaves the VT): destroyed now, while the module is loaded,
         * so the unload's dry-run scan finds nothing (xddx/xserver.c). */
        struct kmod_record rec = {0};
        if (!closed && xddx_unbind && unbind_module(provider, &rec))
            closed = xddx_unbind(rec.ro_base, rec.ro_base + rec.ro_bytes);
        if (!closed && provider && provider->unbind_ready)
            closed = provider->unbind_ready();
        if (closed) {
            e = closed;
            kmutex_lock(&presenter);
            accel_block();
            presenter_unlock();
            if (reason) *reason = "stop";
        } else display_slots_clear();
    }
    if (display_handback_end) display_handback_end();
    unbind_live = false;
    return e;
}
static void display_ops_clear(struct kmod_binding b)
{
    (void)b;
    display_slots_clear();
}

static bool slot_in(const void *p, uint32_t lo, uint32_t hi)
{
    uint32_t a = (uint32_t)(uintptr_t)p;
    return p && a >= lo && a < hi;
}
static unsigned display_ops_slots(uint32_t lo, uint32_t hi)
{
    unsigned n = 0;
    n += fbdev_native_references(lo, hi);
    n += slot_in(acceleration, lo, hi) + slot_in(adapter, lo, hi) + slot_in(accel_recovered_2d, lo, hi);
    n += slot_in(scanout_ops, lo, hi) + slot_in(lease_flip.ops, lo, hi) + slot_in(module_page.ops, lo, hi);
    n += slot_in((const void *)render3d_cancel_prepare, lo, hi) + slot_in(render3d_pin_acceleration, lo, hi);
    n += display_driver_slot_references(lo, hi);
    if (display_slot_references) n += display_slot_references(lo, hi);
    /* fx-kmod K2, the KM10.7.1 rows of the 3D service and the shared layers
     * that now stay in the kernel once and are exported to the modules
     * (directive K2): the render3d service and its DRM client, the X
     * server's run (xddx/xserver.c) and the Linux DRM adapter's records
     * (linuxdrm/adapter.c, kernel.c, irq_kernel.c). */
    if (render3d_references) n += render3d_references(lo, hi);
    if (xddx_references) n += xddx_references(lo, hi);
    if (gpuhist_dri_owner_references) n += gpuhist_dri_owner_references(lo, hi);
    /* fx-intelops round 11: the i810/i815 GTT handover's retained owner
     * (agp/i81x_owner.h, a RETAINS export to INTEL.CKM). */
    if (ciuki_agp_i81x_references) n += ciuki_agp_i81x_references(lo, hi);
    if (linuxdrm_references) n += linuxdrm_references(lo, hi);
    if (linuxdrm_kernel_references) n += linuxdrm_kernel_references(lo, hi);
    if (linuxdrm_kernel_irq_references) n += linuxdrm_kernel_irq_references(lo, hi);
    return n;
}
/* Enable, a driver override or LOAD_MODULE: selection runs again. */
static int display_ops_rebind(const struct kmod_device *dev, struct kmod_error *err)
{
    (void)dev; (void)err;
    if (!initialized) return -ENODEV;
    kmutex_lock(&presenter);
    if (unbind_blocked) { unbind_blocked = false; accel_blocked = false; quarantine_block = false; }
    presenter_unlock();
    display_driver_exclusions_clear();
    if (!accel_vfs) return -EAGAIN;
    fbdev_accel_schedule(accel_vfs);
    return 0;
}
static const struct kmod_class_ops display_class_ops = {
    .verify = display_ops_verify, .query = display_ops_query, .fence = display_ops_fence,
    .stop = display_ops_stop, .clear = display_ops_clear, .slot_references = display_ops_slots,
    .rebind = display_ops_rebind,
};
/* Idempotent; called by fbdev_init and every schedule. */
void fbdev_kmod_register(void)
{
    if (class_registered || !kmod_class_register) return;
    class_registered = true;
    kmod_class_register(CKM_DISPLAY, &display_class_ops);
}
