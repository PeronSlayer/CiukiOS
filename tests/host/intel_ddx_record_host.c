/* fx-intelops round 10 (review r3 finding 3): the production i810/i815
 * display owner's record() hook (intelddx/driver.c, included whole) on
 * intel_ddx_owner_test.c's fixture. record() runs on every drawing thread;
 * it only asks for the handback, and one worker task (the task API below,
 * whose worker the scenario runs) ends the owner, serialized. The stubs
 * are what driver.c calls outside the owner and the fixture: the
 * video_native records, render3d, fbdev's native start and the task API.
 * Weak definitions of the kernel's data yield to a linked definition.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/intelddx/driver.c"

#define RCHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); abort(); } } while (0)

__attribute__((weak)) struct task *g_current;
__attribute__((weak)) volatile uint64_t g_ticks;

static char last_log[160];
static unsigned handback_logs;
__attribute__((weak)) void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt); vsnprintf(last_log, sizeof(last_log), fmt, ap); va_end(ap);
    if (!strncmp(last_log, "[i810] DDX handback", 19)) handback_logs++;
}

/* The video_native records and the render3d/fbdev entries driver.c names;
 * none runs in these scenarios except video_record. Weak: a linked unit
 * (drm.c's drm_close_excluded) keeps its own. */
#define STUB __attribute__((weak))
static unsigned records_written;
void video_record(struct video_native *s) { (void)s; records_written++; }
STUB int video_marker_begin(struct video_native *s, struct vfs *v) { (void)s; (void)v; return 0; }
STUB int video_marker_end(struct video_native *s, struct vfs *v) { (void)s; (void)v; return 0; }
STUB int video_marker_failed(struct video_native *s, struct vfs *v) { (void)s; (void)v; return 0; }
STUB void video_snapshot(struct video_native *s, struct ciuki_accel_info *out) { (void)s; memset(out, 0, sizeof(*out)); }
STUB bool video_summary(struct video_native *s, bool *ready, bool *used, const char **why)
{ *ready = s->ready; *used = s->touched; *why = s->reason; return true; }
STUB int video_probe_pixels(void *ctx) { (void)ctx; RCHECK(false); return -1; }
STUB bool display_accel_disabled(const char **reason) { *reason = NULL; return false; }
STUB int fbdev_native_start(int (*activate)(void *), void *ctx) { (void)activate; (void)ctx; RCHECK(false); return -1; }
STUB void framebuffer_write_drain(void) { }
STUB int fbdev_accel_exclusive(const struct fb_device *fb, int (*step)(void *), void *ctx)
{ (void)fb; (void)step; (void)ctx; RCHECK(false); return -1; }
STUB int w32_render3d_try_locked(int (*fn)(void *), void *arg) { return fn(arg); }
STUB int drm_close_excluded(struct render3d_service *s) { (void)s; RCHECK(false); return -1; }
/* fx-intelops round 11 (review r4 finding 2): render3d.c's service init and
 * close, modelled on their production steps (render3d.c render3d_init,
 * render3d_close/close_excluded): the close holds the DRM lifetime exclusion,
 * closes a remaining client through drm.c, ends the admission and detaches
 * the backend (driver.c detach clears display->service). The DRM client
 * itself is the production one: drm.c's OPEN and drm_close_excluded, the
 * i810 Mesa driver (mesa_drm.c) on the live module (mesa_module.c). */
static unsigned r3d_closes;
STUB int render3d_close(struct render3d_service *s)
{
    if (!render3d_drm_exclude(s)) return -EBUSY;
    int e = s->drm ? drm_close_excluded(s) : 0;
    if (!e) {
        s->admission = false;
        if (s->backend && s->backend->detach) s->backend->detach(s, s->device);
        r3d_closes++;
    }
    render3d_drm_unexclude(s);
    return e;
}
STUB void render3d_init(struct render3d_service *s, const struct render3d_host *h, uint32_t g,
                   const struct render3d_backend *b, void *device, struct render3d_extent heap)
{
    (void)heap;
    memset(s, 0, sizeof(*s)); s->host = *h; s->generation = g;
    s->backend = b; s->device = device; s->admission = g && h->alloc && h->free && h->now_us;
}

/* The task API: one recorded worker, run by the scenario on its own task. */
static struct task worker_task;
static void (*worker_fn)(void *);
static void *worker_arg;
static bool worker_live, worker_started, worker_refused;
static unsigned workers_created, workers_reaped;
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{
    (void)prio;
    RCHECK(!worker_live && !strcmp(name, "i810-handback") && fn);
    if (worker_refused) return NULL;
    memset(&worker_task, 0, sizeof(worker_task));
    worker_task.state = T_READY;
    worker_fn = fn; worker_arg = arg; worker_live = true; workers_created++;
    return &worker_task;
}
void task_start(struct task *t) { RCHECK(t == &worker_task && worker_live && !worker_started); worker_started = true; }
void task_reap(struct task *t)
{
    RCHECK(t == &worker_task && worker_live && t->state == T_ZOMBIE);
    worker_live = worker_started = false; workers_reaped++;
}

/* ---- the scenario's entries (intel_ddx_owner_test.c) --------------------- */
struct intel_ddx_owner *record_host_owner(void);
void record_host_quarantine(void);
void record_host_record(void);
bool record_host_run_worker(void);
void record_host_worker_refused(bool refused);
void record_host_advance_ms(unsigned ms);
void record_host_counts(unsigned *created, unsigned *reaped, unsigned *logs);
const char *record_host_last_log(void);
int record_host_unbind_ready(void);
bool record_host_release(void);
int record_host_end_on(bool worker);

int record_host_native_stop_other(void);
void record_host_arm(void);
bool record_host_service_open(void);
bool record_host_service_live(void);
void record_host_service_users(uint32_t users);
void record_host_service_counts(unsigned *closes, unsigned *live_allocations);

/* The production activation's hooks (driver.c activate/start): the render3d
 * service's stop before the owner's (render_stop), and the ready state that
 * admits a render3d attach (qualified). */
void record_host_arm(void)
{
    struct intel_display *d = bind();
    RCHECK(d);
    d->owner.before_stop = render_stop; d->owner.stop_ctx = d;
    d->status.ready = true;
}
/* A GL program's DRM client on the owner's render3d service: driver.c's
 * attach, then drm.c's OPEN (drm_dispatch) of the i810 Mesa driver, a module
 * client of the live i810 DRM module. */
static struct render3d_service service;
static unsigned service_allocations;
static void *service_alloc(void *ctx, size_t n)
{ (void)ctx; void *p = calloc(1, n); if (p) service_allocations++; return p; }
static void service_free(void *ctx, void *p)
{ (void)ctx; if (!p) return; RCHECK(service_allocations); service_allocations--; free(p); }
static uint64_t service_now(void *ctx) { (void)ctx; return ktime_ticks() * 1000u; }
bool record_host_service_open(void)
{
    struct intel_display *d = display;
    RCHECK(d && !d->service);
    const struct render3d_host host = {.alloc = service_alloc, .free = service_free, .now_us = service_now};
    if (attach(&service, &host, fbdev_get()->generation)) return false;
    RCHECK(d->service == &service && service.admission);
    struct ciuki_drm_info info;
    struct ciuki_w32_render3d_args a = {.kind = CIUKI_DRM_OPEN, .generation = service.generation, .token = 0x7ea5,
        .width = 64, .height = 64, .format = 16, .levels = 16, .bytes = sizeof(info)};
    int e = drm_dispatch(&service, 77, &a, &info, sizeof(info), fbdev_get(), true);
    return !e && service.drm && a.context;
}
bool record_host_service_live(void) { return display && display->service == &service && service.drm; }
/* A request, poll or reader of the client at work (drm.c drm_use). */
void record_host_service_users(uint32_t users) { __atomic_store_n(&service.drm_users, users, __ATOMIC_SEQ_CST); }
void record_host_service_counts(unsigned *closes, unsigned *live_allocations)
{ *closes = r3d_closes; *live_allocations = service_allocations; }
/* fbdev's accelerator stop on another task (the fallback guard after a
 * failed comparison, a batch recovery or a mode change): the owner's ops. */
static struct task other_task;
int record_host_native_stop_other(void)
{
    struct task *outer = g_current;
    g_current = &other_task;
    int e = display->owner.ops.stop(display->owner.ops.ctx);
    g_current = outer;
    return e;
}

struct intel_ddx_owner *record_host_owner(void)
{
    struct intel_display *d = bind();
    RCHECK(d);
    return &d->owner;
}
void record_host_quarantine(void) { quarantine("record_host_fault"); }
void record_host_record(void) { record(); }
/* The worker runs on its own task, then exits (a zombie for the reaper). */
bool record_host_run_worker(void)
{
    if (!worker_started || worker_task.state == T_ZOMBIE) return false;
    struct task *outer = g_current;
    g_current = &worker_task;
    worker_task.state = T_RUNNING;
    worker_fn(worker_arg);
    worker_task.state = T_ZOMBIE;
    g_current = outer;
    return true;
}
void record_host_worker_refused(bool refused) { worker_refused = refused; }
void record_host_advance_ms(unsigned ms) { g_ticks += ms; }
void record_host_counts(unsigned *created, unsigned *reaped, unsigned *logs)
{ *created = workers_created; *reaped = workers_reaped; *logs = handback_logs; }
const char *record_host_last_log(void) { return last_log; }
int record_host_unbind_ready(void) { return unbind_ready(); }
bool record_host_release(void) { i810_module_release(); return display == NULL; }
/* intel_ddx_owner_end on the worker's task (outside fbdev's change) or on
 * another task, while the worker's teardown is in progress. */
int record_host_end_on(bool worker)
{
    struct task *outer = g_current;
    g_current = worker ? &worker_task : &other_task;
    int e = intel_ddx_owner_end(&display->owner);
    g_current = outer;
    return e;
}
