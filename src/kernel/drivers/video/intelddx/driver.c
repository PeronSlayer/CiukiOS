/* i810/i815 production display owner. Mode, engine, cursor and memory
 * algorithms are xf86-video-intel 2.21.15; this file is platform glue.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "owner.h"
#include "../native.h"
#include "../render3d.h"
#include "../drm/drm.h"
#include "../i810/drm_owner.h"
#include "../i810/mesa_drm.h"
#include <ciuki/fbdev_native.h>
#include <ciuki/kpages.h>
#include <ciuki/timing.h>
#include <ciuki/mtrr.h>
#include <ciuki/task.h>

struct intel_display {
    struct video_native status;
    struct intel_ddx_owner owner;
    struct render3d_service *service;
};
static struct intel_display *display;
static const struct video_native initial = {.id = "i810", .name = "Intel i810/i815", .marker = "accel-i810.cfg",
    .reason = "pending", .cpu_safe = true};
static const struct display_match matches[] = {{0x8086, 0x7121, 3, 255}, {0x8086, 0x7123, 3, 255},
    {0x8086, 0x7125, 3, 255}, {0x8086, 0x1132, 3, 255}};

static struct intel_display *bind(void)
{
    if (!display) {
        display = kpages_alloc(sizeof(*display));
        if (display) { memset(display, 0, sizeof(*display)); display->status = initial; }
    }
    return display;
}
static bool probe(const struct pci_func *p)
{
    if (!p || p->vendor != 0x8086 || p->class_code != 3 || p->subclass || (p->header_type & 0x7f) ||
        (p->command & 7u) != 7u || (p->bar[0] & 7u) || (p->bar[1] & 7u) || !(p->bar[0] & ~15u) || !(p->bar[1] & ~15u))
        return false;
    for (unsigned i = 0; i < ARRAY_SIZE(matches); i++) if (p->device == matches[i].device) return true;
    return false;
}
static void refresh(void)
{
    if (!display || display->owner.changing) return;
    display->status.ready = display->status.touched = display->status.attempted = false;
    display->status.cpu_safe = !display->status.quarantined;
}
static bool eligible(const struct fb_device *fb)
{
    const char *why;
    struct intel_display *d = bind();
    refresh();
    if (!d || display_accel_disabled(&why) || d->status.quarantined || d->owner.changing) return false;
    return fb && fb->present && fb->mapped && !fb->windowed && fb->width >= 16 && fb->height >= 16 &&
        (fb->bpp == 8 || fb->bpp == 15 || fb->bpp == 16 || fb->bpp == 24 || fb->bpp == 32) && probe(display_driver_owner());
}

/* A native DDX operation is a presenter section. Never wait here for the
 * inverse lock order (DRM reservation -> presenter). Like nouveau/i915,
 * refuse a request at work, then close clients before touching the X master. */
static int render_stop_locked(void *arg)
{
    struct intel_display *d = arg;
    struct render3d_service *s = d->service;
    if (!s) return 0;
    if (!render3d_drm_exclude(s)) return -EBUSY;
    int e = __atomic_load_n(&s->drm_users, __ATOMIC_SEQ_CST) ? -EBUSY : drm_close_excluded(s);
    render3d_drm_unexclude(s);
    return e ? e : render3d_close(s);
}
static int render_stop(void *ctx) { return w32_render3d_try_locked(render_stop_locked, ctx); }

/* Reuse the shared saved-pixel oracle under fbdev's activation exclusion.
 * Its native hooks translate only the context pointer to the DDX owner. */
static int idle(struct video_native *s)
{ (void)s; return display->owner.ops.sync(display->owner.ops.ctx); }
static int sync(void *ctx) { return idle(ctx); }
static int fill(void *ctx, const struct fb_rect *r, uint32_t pixel)
{ (void)ctx; return display->owner.ops.fill_rect(display->owner.ops.ctx, r, pixel); }
static int copy(void *ctx, const struct fb_rect *r, int32_t x, int32_t y)
{ (void)ctx; return display->owner.ops.copy_rect(display->owner.ops.ctx, r, x, y); }
static uint64_t now(void *ctx)
{ (void)ctx; return display->owner.services.now_us(display->owner.services.ctx); }
static void drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static int prove(void *ctx)
{
    struct intel_display *d = ctx;
    d->status.fb = *fbdev_get();
    d->status.ready = d->status.touched = d->status.cpu_safe = true;
    d->status.idle = idle;
    d->status.io = (struct video_io){.now = now, .drain = drain};
    d->status.ops = (struct accel_ops){.ctx = &d->status, .sync = sync, .fill_rect = fill, .copy_rect = copy};
    return video_probe_pixels(&d->status);
}
static int activate(void *ctx)
{
    struct intel_display *d = ctx;
    const struct fb_device *fb = fbdev_get();
    unsigned bpp = fb->bpp, depth = bpp;
    /* I810PreInit's default is 16. The hardware/DDX has no 32-bit scanout;
     * use that upstream default for a 32-bit firmware desktop. Explicit
     * 8/15/16/24-bit modes retain their requested depth. */
    if (bpp == 32) bpp = depth = 16;
    if (bpp == 15) bpp = 16;
    struct xddx_layout layout = {bpp, depth, (fb->width + 63u) & ~63u};
    struct xddx_mode mode = {fb->width, fb->height, 60};
    int e = intel_ddx_owner_begin(&d->owner, display_driver_owner(), &layout, &mode);
    if (!e) {
        d->owner.automatic_handback = true;
        d->owner.before_stop = render_stop; d->owner.stop_ctx = d;
        e = intel_ddx_owner_publish(&d->owner);
    }
    if (!e) e = fbdev_accel_exclusive(fbdev_get(), prove, d);
    if (e && d->owner.changing) {
        int close = intel_ddx_owner_end(&d->owner);
        if (close) return close;
    }
    return e;
}
static const struct accel_ops *start(const struct fb_device *fb, struct vfs *vfs)
{
    (void)vfs;
    struct intel_display *d = bind();
    if (!d || fb != fbdev_get() || !d->status.armed || !eligible(fb)) return NULL;
    d->status.attempted = d->status.touched = true;
    d->status.cpu_safe = false;
    int e = fbdev_native_start(activate, d);
    if (e) {
        d->status.cpu_safe = !d->owner.changing;
        d->status.ready = false; d->status.reason = "ddx_start_failed"; d->status.pending_record = true;
        klog("[i810] DDX start error=%d retained=%u", e, d->owner.changing);
        return NULL;
    }
    d->status.ready = true; d->status.reason = "active"; d->status.pending_record = true;
    klog("[i810] DDX owner %ux%ux%u pitch=%u dri=%u", fbdev_get()->width, fbdev_get()->height,
         fbdev_get()->bpp, fbdev_get()->pitch, i810_drm_owner_screen(d->owner.drm, NULL));
    return &d->owner.ops;
}
static const struct accel_ops *fallback(void)
{ return display && display->owner.changing && display->owner.ddx ? &display->owner.ops : NULL; }
static int attempt_begin(struct vfs *v) { struct intel_display *d = bind(); return d ? video_marker_begin(&d->status, v) : -ENOMEM; }
static int attempt_end(struct vfs *v) { return display ? video_marker_end(&display->status, v) : -ENODEV; }
static int attempt_failed(struct vfs *v) { return display ? video_marker_failed(&display->status, v) : 0; }
/* fx-intelops round 10 (review r3 finding 3): record() runs on every
 * drawing thread (after each fbdev present, fill, cursor and batch), so it
 * only asks for the handback; one worker task runs intel_ddx_owner_end,
 * serialized, outside the presenter (the native handback then restores the
 * firmware desktop after its idle proof). A refused handback, or a worker
 * allocation failure, is asked again by a later record, at most once per
 * HANDBACK_RETRY_MS. */
enum { HANDBACK_IDLE, HANDBACK_RUNNING, HANDBACK_DONE, HANDBACK_REAPING };
#define HANDBACK_RETRY_MS 100u
static unsigned handback_state;
static bool handback_wanted;
static struct task *handback_task;
static uint64_t handback_last;
/* Round 11 (review r4 finding 4): a persistent refusal is retried every
 * HANDBACK_RETRY_MS while records arrive; it is logged only when its error
 * differs from the last one logged (-ENOMEM: the worker's allocation), and
 * the attempts refused or deferred are counted and reported with the
 * restore. The kernel is uniprocessor and non-preemptive (core/task.c), so
 * the worker and record() share these plain fields without a lost update. */
static int handback_logged;
static unsigned handback_refusals;
static void handback_refused(int e)
{
    handback_refusals++;
    if (e == handback_logged) return;
    handback_logged = e;
    if (e == -ENOMEM) klog("[i810] DDX handback deferred reason=worker_memory");
    else klog("[i810] DDX handback refused error=%d", e);
}
static void handback_worker(void *arg)
{
    struct intel_display *d = arg;
    while (__atomic_exchange_n(&handback_wanted, false, __ATOMIC_ACQ_REL)) {
        if (!d->status.quarantined || !d->owner.changing) continue;
        int e = intel_ddx_owner_end(&d->owner);
        if (e) { handback_refused(e); break; }
        klog("[i810] DDX handback: firmware desktop restored refused=%u", handback_refusals);
        handback_refusals = 0; handback_logged = 0;
    }
    handback_last = ktime_ticks();
    __atomic_store_n(&handback_state, HANDBACK_DONE, __ATOMIC_RELEASE);
}
/* A finished worker is reaped by the next request (once a zombie). */
static bool handback_reap(void)
{
    unsigned state = HANDBACK_DONE;
    if (!__atomic_compare_exchange_n(&handback_state, &state, HANDBACK_REAPING, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return state == HANDBACK_IDLE;
    if (handback_task && handback_task->state != T_ZOMBIE) {
        __atomic_store_n(&handback_state, HANDBACK_DONE, __ATOMIC_RELEASE);
        return false;
    }
    if (handback_task) task_reap(handback_task);
    handback_task = NULL;
    __atomic_store_n(&handback_state, HANDBACK_IDLE, __ATOMIC_RELEASE);
    return true;
}
static void handback_request(struct intel_display *d)
{
    __atomic_store_n(&handback_wanted, true, __ATOMIC_RELEASE);
    if (!handback_reap()) return;            /* a worker runs: it sees the request */
    if (handback_last && ktime_ticks() - handback_last < HANDBACK_RETRY_MS) return;
    unsigned state = HANDBACK_IDLE;
    if (!__atomic_compare_exchange_n(&handback_state, &state, HANDBACK_RUNNING, false,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    handback_task = task_create_kernel("i810-handback", handback_worker, d, P_NORMAL);
    if (!handback_task) {
        /* Round 11 (finding 4): rate-limited as a refusal is. */
        handback_last = ktime_ticks();
        __atomic_store_n(&handback_state, HANDBACK_IDLE, __ATOMIC_RELEASE);
        handback_refused(-ENOMEM);
        return;
    }
    task_start(handback_task);
}
static bool handback_busy(void) { return !handback_reap(); }
static void record(void)
{
    struct intel_display *d = display;
    if (d && d->status.quarantined && d->owner.changing) handback_request(d);
    refresh();
    if (d) video_record(&d->status);
}
static void quarantine(const char *why)
{
    if (!display) return;
    display->status.quarantined = true; display->status.ready = display->status.cpu_safe = false;
    display->status.reason = why; display->status.pending_record = true;
    display->owner.faulted = true; display->owner.cpu_safe = false;
}
static bool summary(bool *ready, bool *used, const char **why)
{
    refresh();
    if (display) return video_summary(&display->status, ready, used, why);
    *ready = *used = false; *why = "pending"; return true;
}
static void snapshot(struct ciuki_accel_info *out)
{ refresh(); if (display) video_snapshot(&display->status, out); else memset(out, 0, sizeof(*out)); }
static int unbind_ready(void)
{
    if (!display) return 0;
    if (display->service || handback_busy()) return -EBUSY;   /* round 10: the handback worker runs module code */
    int e = display->owner.changing ? intel_ddx_owner_end(&display->owner) : 0;
    if (!e) refresh();
    return e;
}
void i810_module_release(void)
{
    if (!display || display->owner.changing || display->service || handback_busy()) return;
    kpages_free(display, sizeof(*display)); display = NULL;
}

static bool qualified(void *ctx, uint32_t generation)
{
    (void)ctx;
    return display && display->owner.attached && !display->owner.closing && !display->owner.faulted &&
        !display->status.quarantined && display->status.ready && fbdev_get()->generation == generation &&
        i810_drm_owner_screen(display->owner.drm, NULL);
}
static const struct render3d_backend *backend(void);
static int attach(struct render3d_service *s, const struct render3d_host *h, uint32_t generation)
{
    if (!qualified(NULL, generation)) return -ENODEV;
    if (display->service) return -EBUSY;
    render3d_init(s, h, generation, backend(), NULL, (struct render3d_extent){0, 0});
    display->service = s;
    return 0;
}
static void detach(struct render3d_service *s, void *ctx)
{ (void)ctx; if (display && display->service == s) display->service = NULL; }
static int no_layout(void *ctx, struct render3d_resource *r) { (void)ctx; (void)r; return -EOPNOTSUPP; }
static int no_validate(void *ctx, const struct render3d_request *q, struct render3d_resource *const refs[R3D_REFS])
{ (void)ctx; (void)q; (void)refs; return -EOPNOTSUPP; }
static int no_enter(void *ctx) { (void)ctx; return -EOPNOTSUPP; }
static void leave(void *ctx) { (void)ctx; }
static int no_execute(void *ctx, const struct render3d_request *q, struct render3d_resource *const refs[R3D_REFS])
{ (void)ctx; (void)q; (void)refs; return -EOPNOTSUPP; }
static void caps(void *ctx, struct ciuki_r3d_caps *out) { (void)ctx; memset(out, 0, sizeof(*out)); }
static const struct render3d_backend *backend(void)
{
    static const struct render3d_backend b = {.drm = &i810_mesa_drm_driver, .qualified = qualified, .attach = attach,
        .detach = detach, .layout = no_layout, .validate = no_validate, .enter = no_enter, .leave = leave,
        .execute = no_execute, .idle = no_enter, .query_caps = caps};
    return &b; /* DRM/Mesa only, like the i915 owner; no native encoder. */
}
static const struct render3d_family family = {.status = R3D_UNQUALIFIED, .potential_units = 2,
    .potential_texture_size = 1024, .backend = backend};
const struct display_driver i810_driver = {.id = "i810", .name = "Intel i810/i815", .matches = matches,
    .attempt_files = {"accel.cfg", "accel-i810.cfg"},
    .match_count = ARRAY_SIZE(matches), .framebuffer_bar = 0, .probe = probe, .eligible = eligible, .start = start,
    .fallback = fallback, .attempt_begin = attempt_begin, .attempt_end = attempt_end, .attempt_failed = attempt_failed,
    .record = record, .quarantine = quarantine, .summary = summary, .snapshot = snapshot, .render3d = &family,
    .claim_prefix = "i810", .unbind_ready = unbind_ready};
