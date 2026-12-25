/* F7 Win32 staging to the existing display watchdog/worker. GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/desktop.h>
#include <ciuki/display.h>
#include <ciuki/w32_core.h>
#include <ciuki/selftest.h>
#include "../drivers/video/render3d_transport.h"
#include "../drivers/video/drm/drm.h"
struct wire_job {
    struct ciuki_w32_render3d_args args;
    uint32_t process, refs, epoch;
    void *data;
    bool queued, done, cancelled;
    int error;
    uint32_t capacity;
    /* fx-q3cpu round 2: TSC at system-call entry, publication, the worker's
     * poll entry, the job taken and its completion (submit_steps). */
    uint64_t t_entry, t_queued, t_poll, t_taken, t_done;
};
/* Kernel-only identity of requests copied before an owner's explicit reset
 * retirement. The display generation remains unchanged across that reset.
 * Saturation closes the route instead of ever reusing an old identity. */
static uint32_t request_epoch=1;
static bool request_current(uint32_t epoch)
{ return epoch!=UINT32_MAX && epoch==__atomic_load_n(&request_epoch,__ATOMIC_ACQUIRE); }
/* fx-q3cpu round 2 (lead decision 2026-11-21 item 2): where a DRM control's
 * wall time goes, per second for the lease's process, so a hardware run
 * separates the steps a Linux DRM ioctl does not have (the worker hand-off)
 * from the ones it shares (verifier, PIO): copy = entry to publication
 * (lease check, arena, payload copy); wake = publication to the worker's poll
 * entry; housekeeping = the poll's work before it takes the job; dispatch =
 * the job (lease check, verifier, PIO, fences); resume = completion to the
 * caller running again. TSC cycles, attribution only. */
/* fx-q3cpu round 3: a CONTROL_REF runs in the caller's thread (round 4:
 * every family's CONTROL too). It adds to
 * jobs and direct; copy = entry to the service request (the record read),
 * lock = waiting for the service (a worker poll or another control in it),
 * dispatch = the control in the service (user copy, verifier, PIO, fences);
 * it has no wake, housekeeping or resume. */
struct submit_steps { uint32_t pid, jobs, direct; uint64_t copy, wake, house, dispatch, resume, max_wake, max_resume, lock, max_lock; };
/* P6 RDTSC without serialization (as cpu.h read_tsc_unserialized; local so
 * the host fixtures that include this file need no CPU header of their own). */
static inline uint64_t submit_tsc(void)
{
    uint32_t lo,hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi) :: "memory");
    return ((uint64_t)hi<<32)|lo;
}
static struct submit_steps submit_steps;
extern uint64_t g_tsc_per_ms __attribute__((weak));
static void submit_steps_add(uint32_t pid,const struct wire_job *j,uint64_t resumed)
{
    uint64_t start=j->t_poll>j->t_queued ? j->t_poll : j->t_queued;
    uint64_t wake=j->t_poll>j->t_queued ? j->t_poll-j->t_queued : 0;
    if (j->t_queued<j->t_entry || j->t_taken<start || j->t_done<j->t_taken || resumed<j->t_done) return;
    uint32_t flags=irq_save();
    if (submit_steps.pid!=pid) submit_steps=(struct submit_steps){.pid=pid};
    submit_steps.jobs++;
    submit_steps.copy+=j->t_queued-j->t_entry; submit_steps.wake+=wake;
    submit_steps.house+=j->t_taken-start; submit_steps.dispatch+=j->t_done-j->t_taken;
    submit_steps.resume+=resumed-j->t_done;
    if (wake>submit_steps.max_wake) submit_steps.max_wake=wake;
    if (resumed-j->t_done>submit_steps.max_resume) submit_steps.max_resume=resumed-j->t_done;
    irq_restore(flags);
}
static void submit_steps_direct(uint32_t pid,uint64_t entry,uint64_t request,uint64_t held,uint64_t done)
{
    if (request<entry || held<request || done<held) return;
    uint32_t flags=irq_save();
    if (submit_steps.pid!=pid) submit_steps=(struct submit_steps){.pid=pid};
    submit_steps.jobs++; submit_steps.direct++;
    submit_steps.copy+=request-entry; submit_steps.lock+=held-request; submit_steps.dispatch+=done-held;
    if (held-request>submit_steps.max_lock) submit_steps.max_lock=held-request;
    irq_restore(flags);
}
/* fx-hlslow round 2: syscall kinds at entry, and wall time in the display
 * worker's dispatch, excluding queue/wake/resume and caller-thread controls.
 * Keep 16 recently active PIDs so a desktop/capability query does not erase
 * the game's window. No per-call allocation; IRQ exclusion protects counters
 * on i386, including snapshot/reset by the owner. */
struct drm_steps {
    uint32_t pid, calls[CIUKI_DRM_BUFFERS+1u];
    uint64_t upload_cycles,present_cycles,used;
};
static struct drm_steps drm_step_pids[16];
static uint64_t drm_step_serial;
/* Caller holds IRQ exclusion. Only syscall entry may create/replace a slot. */
static struct drm_steps *drm_steps_find(uint32_t pid,bool create)
{
    struct drm_steps *oldest=&drm_step_pids[0];
    for(unsigned i=0;i<16;i++) {
        struct drm_steps *s=&drm_step_pids[i];
        if(s->pid==pid) return s;
        if(s->used<oldest->used) oldest=s;
    }
    if(!create) return 0;
    *oldest=(struct drm_steps){.pid=pid};
    return oldest;
}
static void drm_steps_call(uint32_t pid,uint32_t kind)
{
    if(kind>CIUKI_DRM_BUFFERS) return;
    uint32_t flags=irq_save();
    struct drm_steps *s=drm_steps_find(pid,true);
    s->used=++drm_step_serial; s->calls[kind]++;
    irq_restore(flags);
}
static void drm_steps_worker(const struct wire_job *j,uint64_t done)
{
    if(j->args.action!=CIUKI_R3D_DRM || done<j->t_taken) return;
    uint32_t kind=j->args.kind, flags=irq_save();
    struct drm_steps *s=drm_steps_find(j->process,false);
    if(s) {
        if(kind==CIUKI_DRM_UPLOAD) s->upload_cycles+=done-j->t_taken;
        if(kind==CIUKI_DRM_PRESENT || kind==CIUKI_DRM_PRESENT_PLANE ||
           kind==CIUKI_DRM_PRESENT_WINDOW || kind==CIUKI_DRM_PRESENT_BOXES)
            s->present_cycles+=done-j->t_taken;
    }
    irq_restore(flags);
}
/* Called by Savage's per-second driver record, under the service reservation.
 * Split fixed numeric fields to stay below the logger's 254-byte line limit. */
void w32_render3d_drm_report(uint32_t pid)
{
    uint32_t flags=irq_save();
    struct drm_steps *slot=drm_steps_find(pid,false),s={0};
    if(slot) {
        s=*slot;
        *slot=(struct drm_steps){.pid=pid,.used=s.used};
    }
    irq_restore(flags);
    if(!s.pid) return;
    klog_periodic("[3d] calls pid=%u calls_query=%u calls_open=%u calls_close=%u calls_control=%u calls_upload=%u calls_read=%u calls_present=%u",
        pid,s.calls[CIUKI_DRM_QUERY],s.calls[CIUKI_DRM_OPEN],s.calls[CIUKI_DRM_CLOSE],
        s.calls[CIUKI_DRM_CONTROL],s.calls[CIUKI_DRM_UPLOAD],s.calls[CIUKI_DRM_READ],s.calls[CIUKI_DRM_PRESENT]);
    klog_periodic("[3d] calls-more pid=%u calls_present_plane=%u calls_present_window=%u calls_control_ref=%u calls_present_boxes=%u calls_wait_vblank=%u calls_ages=%u calls_buffers=%u",
        pid,s.calls[CIUKI_DRM_PRESENT_PLANE],s.calls[CIUKI_DRM_PRESENT_WINDOW],s.calls[CIUKI_DRM_CONTROL_REF],
        s.calls[CIUKI_DRM_PRESENT_BOXES],s.calls[CIUKI_DRM_WAIT_VBLANK],s.calls[CIUKI_DRM_AGES],s.calls[CIUKI_DRM_BUFFERS]);
    uint64_t per_ms=&g_tsc_per_ms && g_tsc_per_ms ? g_tsc_per_ms : 0;
    if(per_ms) klog_periodic("[3d] worker pid=%u worker_upload_us=%llu worker_present_us=%llu",
        pid,(unsigned long long)(s.upload_cycles*1000/per_ms),(unsigned long long)(s.present_cycles*1000/per_ms));
}
/* fx-q3submit: the submit worker's state (w32_render3d_drain below).
 * drain_ticks: ticks it asked the driver; drain_busy: of those, the service
 * was reserved by a request at work (which hands its own words over). */
static bool drain_wanted;
static uint32_t drain_ticks, drain_busy;
/* Called once a second by the lease profile (lease_perf.inc). */
void w32_render3d_submit_report(uint32_t pid)
{
    uint32_t flags=irq_save();
    struct submit_steps s=submit_steps;
    submit_steps=(struct submit_steps){.pid=s.pid};
    uint32_t ticks=drain_ticks,busy=drain_busy;
    drain_ticks=drain_busy=0;
    irq_restore(flags);
    if (ticks) klog_periodic("[3d] submit-worker pid=%u drain_ticks=%u busy=%u",pid,ticks,busy);
    uint64_t per_ms=&g_tsc_per_ms && g_tsc_per_ms ? g_tsc_per_ms : 0;
    if (!per_ms || s.pid!=pid || !s.jobs) return;
#define SUBMIT_US(c) ((unsigned long long)((c)*1000/per_ms))
    klog_periodic("[3d] submit pid=%u jobs=%u copy_us=%llu wake_us=%llu housekeeping_us=%llu dispatch_us=%llu resume_us=%llu max_wake_us=%llu max_resume_us=%llu direct=%u lock_us=%llu max_lock_us=%llu",
        pid,s.jobs,SUBMIT_US(s.copy),SUBMIT_US(s.wake),SUBMIT_US(s.house),SUBMIT_US(s.dispatch),SUBMIT_US(s.resume),
        SUBMIT_US(s.max_wake),SUBMIT_US(s.max_resume),s.direct,SUBMIT_US(s.lock),SUBMIT_US(s.max_lock));
#undef SUBMIT_US
}
/* fx-q3cpu round 3 (lead decision 2026-11-21 18:30 item 2): the service
 * reservation. Linux v6.1.100 runs a DRM driver's ioctl in the calling
 * process (drm_ioctl.c: drm_ioctl copies the argument and calls
 * drm_ioctl_kernel, which runs a DRIVER_LEGACY driver's ioctl without
 * DRM_UNLOCKED under drm_global_mutex; savage_drv.c sets DRIVER_LEGACY and
 * savage_bci.c gives SAVAGE_BCI_CMDBUF DRM_AUTH); savage_bci_cmdbuf copies
 * the user buffers, verifies them and feeds the BCI there. CONTROL_REF does the same: the
 * calling thread reserves the service and runs the control itself. The
 * display worker reserves it around its whole poll, so the service, its
 * DRM client and the owner still see one user at a time, as when the worker
 * ran every job. A reservation, not a kmutex: like Linux's sleeping mutex it
 * keeps the holder preemptible (every kmutex holds preemption off,
 * sync.c mutex_acquire), and a waiter lends the holder its priority. */
static struct kwait service_waiters;
static struct task *service_holder;
static bool service_free(void *arg) { (void)arg; return !service_holder; }
static void service_owner_died(struct kwait *q) { (void)q; service_holder=0; }
static void service_enter(void)
{
    for (;;) {
        uint32_t flags=irq_save();
        if (!service_holder) {
            /* Holder and donation owner change together (kwait_set_owner
             * nests its own irq_save), so a later holder's owner record is
             * never cleared by an earlier holder's release. */
            service_holder=g_current;
            service_waiters.owner_preemptible=true; service_waiters.owner_died=service_owner_died;
            kwait_set_owner(&service_waiters,g_current);
            irq_restore(flags);
            return;
        }
        irq_restore(flags);
        (void)kwait_wait_until(&service_waiters,service_free,0,UINT64_MAX);
    }
}
static void service_leave(void)
{
    uint32_t flags=irq_save();
    kwait_set_owner(&service_waiters,0);
    service_holder=0;
    irq_restore(flags);
    kwait_wake_all(&service_waiters);
}
/* fx-gpuplat round 4 (docs/design/gpu-platform-complete.md 13.1): fn(arg)
 * under the reservation every DRM client request holds, for the paths of a
 * whole Linux module's client mappings that do not come through the wire:
 * the page fault of a buffer-object mapping (uaddr.c shared_fault) and the
 * release of its last user mapping (munmap, process exit). Re-entrant for
 * the holder: a CONTROL_REF's UNMAP releases its mapping inside the request.
 * Thread context; may sleep. */
int w32_render3d_locked(int (*fn)(void *), void *arg)
{
    if (__atomic_load_n(&service_holder,__ATOMIC_ACQUIRE)==g_current) return fn(arg);
    service_enter();
    int e=fn(arg);
    service_leave();
    return e;
}
int w32_render3d_try_locked(int (*fn)(void *), void *arg)
{
    uint32_t flags=irq_save();
    if (service_holder==g_current) { irq_restore(flags); return fn(arg); }
    if (service_holder) { irq_restore(flags); return -EBUSY; }
    service_holder=g_current;
    service_waiters.owner_preemptible=true; service_waiters.owner_died=service_owner_died;
    kwait_set_owner(&service_waiters,g_current);
    irq_restore(flags);
    int e=fn(arg);
    service_leave();
    return e;
}
/* fx-r300 c23 (docs/design/f7-family-radeon-r300.md 21.37): a service
 * whose DRM client is kept across the generation change (drm.h drm_carry)
 * while its device is away: it keeps its own generation and its client
 * waits; nothing else is served until the device returns or the client's
 * state ends (another epoch: the service closes as at any change). */
#define SERVICE_PARKED 1
static struct wire_job *pending, *staging;
static struct wire_job *idle_job; /* one charged arena, a live DRM lease or render3d client */
/* Static queue outlives a killed caller's stack waiter and cleanup hook. */
static struct kwait job_completions;
static struct render3d_service *service;
static bool service_replacing;
static bool polling;
static struct ciuki_r3d_caps caps_snapshot;
/* fx-d3d89 round 4 (lead decision 2): the system OpenGL's view of the same
 * snapshot (render3d_wire_system_gl), always replaced with it. */
static struct ciuki_r3d_caps caps_system_gl;
/* A pending admission is not published merely because the owner finishes.
 * The worker must refresh the service and publish the caps for that mode
 * together. A later mode never inherits this mode's unfinished answer. */
static uint32_t admission_generation;
static uint32_t resident_bytes;
/* One production ledger, including the service itself, wire jobs, staging,
 * allocation prefixes and retained quarantine. Reserve physical pages before
 * allocation; neither a failed allocation nor a free may lose its charge. */
static void *ralloc(void *ctx,size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes>R3D_RAM_LIMIT-8) return 0;
    uint32_t extent=(uint32_t)bytes+8;
    uint32_t charge=(extent+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    uint32_t flags=irq_save();
    uint32_t backend=service && service->backend ? service->backend->resident_bytes : 0;
    bool fits=backend<=R3D_RAM_LIMIT-resident_bytes && charge<=R3D_RAM_LIMIT-resident_bytes-backend;
    if (fits) resident_bytes+=charge;
    irq_restore(flags);
    if (!fits) return 0;
    uint32_t *p=desktop_buffer_alloc(extent,MM_IO_REQUEST);
    if (!p) {
        flags=irq_save(); resident_bytes-=charge; irq_restore(flags);
        return 0;
    }
    p[0]=extent; p[1]=charge; return p+2;
}
static void rfree(void *ctx,void *data)
{
    (void)ctx;
    if (data) {
        uint32_t *p=(uint32_t *)data-2, charge=p[1];
        desktop_buffer_free(p,p[0],MM_IO_REQUEST);
        uint32_t flags=irq_save(); resident_bytes-=charge; irq_restore(flags);
    }
}
static uint64_t now(void *ctx) { (void)ctx; return g_ticks*1000; }
/* Only on a passing presenter conflict while synchronizing a GPU-resident
 * attachment (render3d.c); the worker holds no lock across it. */
static void pause_ms(void *ctx) { (void)ctx; task_sleep_ms(1); }
static bool job_done(void *arg) { return ((struct wire_job *)arg)->done; }
extern bool display_present_drm_live(uint32_t,uint32_t,uint32_t);
static bool drm_live(uint32_t,uint32_t,uint32_t);
/* fx-glperf: the native render3d client (gfxdemo, opengl32 over render3d)
 * makes 8-9 wire calls per frame (SUBMIT x3-4 of 28 KiB, WAIT x4, PRESENT).
 * Each used to allocate, zero and free a job page and a contiguous payload
 * run; its retained arena now circulates like the DRM client's. The arena
 * stays charged to the same R3D_RAM_LIMIT ledger and belongs to one pid. */
#define WIRE_ARENA_RETAIN 327680u
static bool retainable(const struct wire_job *j)
{
    if (!service || service->quarantined || j->capacity>WIRE_ARENA_RETAIN) return false;
    if (j->args.action==CIUKI_R3D_DRM) return service->admission && drm_client_owned(service,j->process);
    return render3d_client_owned(service,j->process);
}
static void drop(struct wire_job *j)
{
    uint32_t flags=irq_save();
    bool last=!--j->refs;
    if (!last) { irq_restore(flags); return; }
    if (!idle_job && j->done && !j->error && retainable(j)) {
        idle_job=j; irq_restore(flags); return;
    }
    irq_restore(flags);
    rfree(0,j->data);
    rfree(0,j);
}
static void idle_trim(void)
{
    /* Lease validation can sleep. Detach first so a preempting caller cannot
     * borrow/free this object while the worker validates it. */
    uint32_t flags=irq_save();
    struct wire_job *j=idle_job; idle_job=0;
    irq_restore(flags);
    if (!j) return;
    struct process *owner=proc_find(j->process);
    bool keep=retainable(j) && owner && owner->state==PROC_LIVE &&
        (j->args.action!=CIUKI_R3D_DRM || drm_live(j->process,j->args.token,j->args.generation));
    flags=irq_save();
    if (keep && !idle_job) { idle_job=j; j=0; }
    irq_restore(flags);
    if (j) { rfree(0,j->data); rfree(0,j); }
}
/* fx-q3cpu round 4 (lead decision 2026-11-21 20:59 item 1): the kernel
 * copy of a CONTROL record, which now runs in the calling thread for every
 * DRM family. Linux v6.1.100 drm_ioctl copies the ioctl argument into
 * kernel memory (a 128-byte stack buffer, kmalloc above it) before
 * drm_ioctl_kernel runs the driver in the caller; the families' CONTROL
 * records carry their command and vertex words inline, so this is the one
 * copy_from_user of that data. One retained buffer stands for the kmalloc:
 * a caller takes it before the copy (outside the service reservation, as
 * Linux copies before drm_global_mutex), gives it back after the control,
 * and the worker's poll frees it once no DRM client is open. A caller that
 * finds it taken allocates its own, charged to the same ledger. */
struct direct_buffer { void *data; uint32_t capacity; };
static struct direct_buffer direct_cache;
static void direct_free(struct direct_buffer *b)
{
    rfree(0,b->data); *b=(struct direct_buffer){0};
}
static int direct_take(struct direct_buffer *b,uint32_t bytes)
{
    uint32_t flags=irq_save();
    *b=direct_cache; direct_cache=(struct direct_buffer){0};
    irq_restore(flags);
    if (b->capacity>=bytes) return 0;
    direct_free(b);
    b->data=ralloc(0,bytes);
    if (!b->data) return -ENOMEM;
    b->capacity=bytes; return 0;
}
static void direct_give(struct direct_buffer *b)
{
    if (!b->data) return;
    uint32_t flags=irq_save();
    bool kept=!direct_cache.data && b->capacity<=WIRE_ARENA_RETAIN;
    if (kept) { direct_cache=*b; *b=(struct direct_buffer){0}; }
    irq_restore(flags);
    if (!kept) direct_free(b);
}
/* A caller stopped inside the control (proc_thread_cleanup) gives the
 * buffer back; its contents are overwritten by the next copy. */
static void direct_cleanup(void *arg) { direct_give(arg); }
static void direct_trim(void)
{
    if (service && drm_clients_open(service)) return;   /* fx-drmrender: render clients too */
    uint32_t flags=irq_save();
    struct direct_buffer b=direct_cache; direct_cache=(struct direct_buffer){0};
    irq_restore(flags);
    direct_free(&b);
}
/* fx-glperf: PRESENT staging, allocated by the worker only when the
 * presenter needs the CPU copy (render3d_transport_dispatch). The job owns
 * it like any payload; drop frees it (its size is never retained). */
static void *present_scratch(void *ctx,uint32_t bytes)
{
    struct wire_job *j=ctx;
    if (bytes>j->capacity) {
        void *larger=ralloc(0,bytes);
        if (!larger) return 0;
        rfree(0,j->data); j->data=larger; j->capacity=bytes;
    }
    return j->data;
}
static void cleanup(void *arg)
{
    struct wire_job *j=arg;
    uint32_t flags=irq_save();
    j->cancelled=true;
    if (staging==j) staging=0;
    bool dequeued=j->queued && pending==j;
    if (dequeued) { pending=0; j->queued=false; }
    irq_restore(flags);
    if (dequeued) drop(j);
    drop(j);
}
extern int display_present_render3d(void *,uint32_t,const struct ciuki_w32_render3d_args *,const void *,uint32_t);
/* fx-glwindow (display_drawable.c); weak for the worker fixtures. */
extern void display_drawable_repaint(void *) __attribute__((weak));
extern bool display_drawable_live(uint32_t,uint32_t,uint32_t) __attribute__((weak));
extern int display_drawable_drm_control(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,
    int (*)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *)) __attribute__((weak));
/* fx-anim3d (display_drawable.c); weak for the worker fixtures. */
extern bool display_desktop_drm_live(uint32_t,uint32_t,uint32_t) __attribute__((weak));
extern int display_desktop_drm_control(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,
    int (*)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *)) __attribute__((weak));
/* fx-drmrender (abi.h CIUKI_DRM_RENDER_TOKEN; display_drawable.c): a render
 * client's authority is the render node's device permission, not a lease.
 * Weak for the worker fixtures without the display module. */
extern bool display_render_drm_live(uint32_t,uint32_t,uint32_t) __attribute__((weak));
/* A DRM client's authority: the present lease, or (fx-glwindow) a window
 * region the desktop gave the caller, or (fx-anim3d) the desktop's own
 * presentable display grant, or (fx-drmrender) a render client's device
 * permission. */
static bool drm_live(uint32_t pid,uint32_t token,uint32_t generation)
{
    if (token==CIUKI_DRM_DESKTOP_TOKEN)
        return display_desktop_drm_live && display_desktop_drm_live(pid,token,generation);
    if (token==CIUKI_DRM_RENDER_TOKEN)
        return display_render_drm_live && display_render_drm_live(pid,token,generation);
    return display_present_drm_live(pid,token,generation) ||
        (display_drawable_live && display_drawable_live(pid,token,generation));
}
/* ---- fx-r300 c23 (design 21.37): the kept client's routing ----
 * Linux keeps a client's DRM file across a VT switch; its ioctls reach the
 * driver, which may make them wait (radeon c22: EAGAIN while frozen, libdrm
 * repeats). Here the lease is the window region the desktop gave the
 * client: during the device's absence and until the desktop publishes the
 * region at the new generation it is not live, but the region still exists.
 * Such a request of the kept client (drm_kept_generation) is dispatched to
 * the device without the lease's screen authority: its device requests go
 * to the driver (which answers for itself), an OPEN waits (-EAGAIN), a
 * window swap reports the mode change opengl32 already handles (-ENODEV:
 * the region's new generation comes from the desktop) and a lease
 * presentation stays refused. display_drawable.c; weak for the fixtures. */
extern bool display_drawable_kept(uint32_t,uint32_t) __attribute__((weak));
extern bool display_present_drm_kept(uint32_t,uint32_t) __attribute__((weak));
static bool region_kept(uint32_t pid,uint32_t token)
{
    return token!=CIUKI_DRM_DESKTOP_TOKEN &&
        ((display_drawable_kept && display_drawable_kept(pid,token)) ||
         (display_present_drm_kept && display_present_drm_kept(pid,token)));
}
/* A kept file stays open while its window or presentation lease identity
 * survives. This check grants no screen presentation authority. */
static bool reap_live(uint32_t pid,uint32_t token,uint32_t generation)
{
    return drm_live(pid,token,generation) || (service && region_kept(pid,token) && drm_client_kept(service));
}
/* The reservation held, state = service_open/service_current's 0 or
 * SERVICE_PARKED. 1: the kept client's request without a live lease (the
 * caller uses kept_dispatch); 0: the ordinary path, with a kept client's
 * request carrying its current generation; <0: refused. */
static int kept_route(uint32_t pid,struct ciuki_w32_render3d_args *a,int state)
{
    uint32_t g=drm_kept_generation(service,pid,a);
    if (!g) return state==SERVICE_PARKED ? -EACCES : 0;
    a->generation=g;
    if (state!=SERVICE_PARKED && drm_live(pid,a->token,g)) return 0;
    /* fx-drmrender: a kept render client has no window region; its process's
     * permission is its file, so it goes to its device as a kept client. */
    if (a->token==CIUKI_DRM_RENDER_TOKEN) return drm_live(pid,a->token,g) ? 1 : -EACCES;
    return region_kept(pid,a->token) ? 1 : -EACCES;
}
static int kept_dispatch(uint32_t pid,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes)
{
    if (a->token!=CIUKI_DRM_RENDER_TOKEN &&
        (a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF) &&
        drm_window_clip_wanted(service,a))
        return -EAGAIN; /* as a kept OPEN: windowed requests go through the drawable module */
    switch (a->kind) {
    case CIUKI_DRM_OPEN: return -EAGAIN;
    case CIUKI_DRM_PRESENT_WINDOW: return -ENODEV;
    case CIUKI_DRM_PRESENT: case CIUKI_DRM_PRESENT_PLANE: case CIUKI_DRM_PRESENT_BOXES: return -EACCES;
    default: break;
    }
    struct fb_device f=*fbdev_get();
    return drm_dispatch(service,pid,a,data,bytes,&f,true);
}
/* The service at the frame's generation for a request in the calling
 * thread (the reservation held): 0, SERVICE_PARKED, or -EACCES (none, or a
 * generation change that ended it: the worker's poll closes it), -EBUSY
 * (a client transaction at work: asked again). */
static int service_current(void)
{
    if (!service) return -EACCES;
    uint32_t now=fbdev_get()->generation;
    if (service->generation==now) return 0;
    int k=drm_carry(service,now);   /* fx-drmrender: DRM_CARRY_NONE without a client */
    if (k<0) return k;
    return k==DRM_CARRY_MOVED ? 0 : k==DRM_CARRY_PARKED ? SERVICE_PARKED : -EACCES;
}
/* The entry check of a request without a live lease: the caller's kept
 * client (read under the reservation, which keeps the service). */
static bool kept_caller(uint32_t pid,const struct ciuki_w32_render3d_args *a)
{
    if (a->token==CIUKI_DRM_DESKTOP_TOKEN) return false;
    service_enter();
    bool kept=service && drm_kept_generation(service,pid,a) && region_kept(pid,a->token);
    service_leave();
    return kept;
}
/* fx-chromerec Part 7 (review r4 finding 1): the bound family's holder
 * UNLOCK command (drm.h drm_driver unlock_command). Such a request skips the
 * lease entry check of w32_render3d_call: drm_holder_unlock in
 * direct_control authenticates the file itself, as Linux drm_legacy_unlock
 * needs only DRM_AUTH. Any other request keeps every check. */
static bool holder_unlock_request(const struct ciuki_w32_render3d_args *a)
{
    if (a->kind!=CIUKI_DRM_CONTROL && a->kind!=CIUKI_DRM_CONTROL_REF) return false;
    service_enter();
    const struct drm_driver *d=service && service->backend ? service->backend->drm : 0;
    bool unlock=d && d->unlock && d->unlock_command && a->resource==d->unlock_command;
    service_leave();
    return unlock;
}
/* fx-anim3d: one record per yield of the desktop's animation client, written
 * by display_drawable.c (weak: the worker fixtures that include this file
 * have no display module). */
extern void display_desktop_yield_record(uint32_t pid, const char *why, int error, uint32_t count) __attribute__((weak));
static uint32_t yields_logged;
static void yield_record(void)
{
    struct drm_desktop_yields y;
    drm_desktop_yields(&y);
    if (y.count==yields_logged) return;
    yields_logged=y.count;
    if (display_desktop_yield_record) display_desktop_yield_record(y.pid,y.why ? y.why : "?",y.error,y.count);
}
extern int render3d_native_refresh(struct render3d_service *) __attribute__((weak));
extern int render3d_native_prepare(void) __attribute__((weak));
extern bool render3d_native_pending(void) __attribute__((weak));
/* fx-glqual: the bound owner's read-only "admission in progress" answer.
 * fx-hlpanic (upd12r boot 73, Half-Life's wglCreateContext right after its
 * mode change, 2026-11-24): the answer may sleep. Both owners end in
 * fbdev_render3d_mode_refused, which takes the fbdev presenter kmutex
 * (savage3d_owner_admission_pending, uc3d_owner_admission_pending), and a
 * kmutex needs thread context with interrupts enabled (sync.c
 * thread_context). fx-cxrevdisp had moved this call into irq_save sections:
 * panic "sync: blocking operation outside thread context". As Linux never
 * sleeps in atomic context (might_sleep), the owner is asked only with
 * interrupts enabled, before the section that publishes or reads the tag
 * (admission_tagged). admission_marks counts the "pending" answers: a worker
 * that asked the owner before its section still sees an admission another
 * caller found in progress during its poll. */
static uint32_t admission_marks;
void render3d_service_revoked(struct render3d_service *s)
{
    if (!s || s!=service) return;
    uint32_t flags=irq_save();
    uint32_t epoch=__atomic_load_n(&request_epoch,__ATOMIC_RELAXED);
    if (epoch!=UINT32_MAX) __atomic_store_n(&request_epoch,epoch+1,__ATOMIC_RELEASE);
    caps_snapshot=(struct ciuki_r3d_caps){0};
    admission_generation=s->generation; admission_marks++;
    irq_restore(flags);
}
static bool admission_pending(void)
{
    bool pending=render3d_native_pending && render3d_native_pending();
    if (pending) {
        uint32_t flags=irq_save();
        admission_generation=fbdev_get()->generation; admission_marks++;
        irq_restore(flags);
    }
    return pending;
}
/* The verdict for a zero-feature answer: owner (admission_pending, asked by
 * the caller with interrupts enabled) or this generation's admission not yet
 * published. Never calls the owner: callable inside a caller's section,
 * which binds the verdict to its snapshot or reply. */
static bool admission_tagged(bool owner)
{
    uint32_t flags=irq_save();
    bool pending=owner || admission_generation==fbdev_get()->generation;
    irq_restore(flags);
    return pending;
}
/* Thread context, interrupts enabled (it asks the owner). */
static bool admission_unpublished(void)
{
    return admission_tagged(admission_pending());
}
/* The service for the current mode generation. Quarantined storage stays
 * retained until the owner explicitly proves physical retirement. That
 * publication also permits replacement within the same mode generation.
 * A kept DRM client carries or parks across a mode change until retirement. */
static int service_open(void)
{
    /* Keep identity seeds across allocation/attach failures as well as
     * across the successful replacement. No old handle may alias new work. */
    static uint32_t identity_generation,identity_next_handle;
    static uint64_t identity_sequence;
    if (service && (service->generation!=fbdev_get()->generation ||
                    __atomic_load_n(&service->hardware_retired,__ATOMIC_ACQUIRE))) {
        bool retired=__atomic_load_n(&service->hardware_retired,__ATOMIC_ACQUIRE);
        if (!retired && service->generation!=fbdev_get()->generation) {
            int k=drm_carry(service,fbdev_get()->generation);   /* fx-drmrender: NONE without a client */
            if (k<0) return k;
            if (k==DRM_CARRY_MOVED) return 0;
            if (k==DRM_CARRY_PARKED) return SERVICE_PARKED;
        }
        if (retired) service_replacing=true;
        /* A fresh service in the same generation must never reuse the
         * failed context's handles or fence sequence. */
        if (service->generation==fbdev_get()->generation) {
            identity_generation=service->generation;
            identity_next_handle=service->next_handle; identity_sequence=service->sequence;
        }
        int e=render3d_close(service);
        if (e) return e;
        /* fx-kmod K2: unpublished before it is freed, so the interrupt-off
         * reader below (render3d_references) never follows the pointer
         * into memory being returned. */
        struct render3d_service *closed=service;
        uint32_t flags=irq_save(); service=0; irq_restore(flags);
        rfree(0,closed);
    }
    if (service) return 0;
    service=ralloc(0,sizeof(*service));
    if (!service) return -ENOMEM;
    struct render3d_host h={.alloc=ralloc,.free=rfree,.now_us=now,.yield=pause_ms};
    int e=render3d_native_init(service,&h);
    if (e) { rfree(0,service); service=0; }
    else {
        if (identity_generation==service->generation) {
            service->next_handle=identity_next_handle; service->sequence=identity_sequence;
        }
        identity_generation=0; service_replacing=false;
    }
    return e;
}
/* Publish fresh capabilities on the periodic worker too: a cached zero-cap
 * QUERY must not prevent the very OPEN that would otherwise replace the
 * service. Failed allocation/attachment is retried by a later poll. */
static int service_replace_retired(void)
{
    if (!service_replacing && (!service || !__atomic_load_n(&service->hardware_retired,__ATOMIC_ACQUIRE))) return 0;
    return service_open();
}
/* ---- fx-kmod K2: the display module's unbind (docs/design/kernel-modules.md
 * KM10.4 steps 1, 4 and 5; KM10.7.1 rows "render3d service" and "DRM
 * client") ----
 * The service of the current mode generation keeps three pointers into the
 * bound display module while a family backend is attached: its `backend`
 * operations, the owner's `device` state and the owner's
 * `allocation_checkpoint` code; its DRM client keeps the module's
 * `drm_driver` and the private state the driver's open returned. The query
 * and the unbind take the service reservation, as every user of the service
 * does (the worker's poll, a CONTROL_REF in the caller's thread), and never
 * the presenter (a poll takes the presenter inside the reservation).
 *
 * Linux refuses rmmod of a DRM driver while a file is open on it: drm_open
 * runs through fops_get of the driver's file_operations, whose owner is the
 * module, so every open file holds a module reference (drivers/gpu/drm/
 * drm_file.c drm_open, include/linux/fs.h fops_get; v6.12), and
 * delete_module answers EWOULDBLOCK while the count is non-zero
 * (kernel/module/main.c try_stop_module). Windows 98 asks a device's
 * users before removing it and continues as before when one refuses
 * (CONFIG_TEST, KM10.1). The query below is that test. */
/* KM10.4 step 1, no side effect: true while an application uses the bound
 * module's 3D: a context of the service the module's backend is attached
 * to, a job queued or executing, a wire job on
 * its way to the worker, or a DRM client that is not the desktop's own
 * animation client (that one yields to anything, drm_yield_desktop, and the
 * unbind closes it). A software-only service (no backend) never names the
 * module and is neither asked nor closed. */
extern uint32_t linuxdrm_ciuki_maps_live(void) __attribute__((weak));
bool w32_render3d_unbind_busy(void)
{
    service_enter();
    bool busy=false;
    if (service && service->backend) {
        busy=service->busy || service->queued || drm_client_foreign(service);
        for (unsigned i=0;!busy && i<R3D_CONTEXTS;i++) {
            const struct render3d_context *c=&service->contexts[i];
            busy=c->live && !c->dying;   /* the close would end it, hardware or not */
        }
    }
    /* A buffer object a process still maps (linuxdrm/adapter.c) outlives its
     * client's close: that process is using the module's 3D. */
    if (linuxdrm_ciuki_maps_live && linuxdrm_ciuki_maps_live()) busy=true;
    uint32_t flags=irq_save();
    if (service && service->backend && (pending || staging)) busy=true;
    irq_restore(flags);
    service_leave();
    return busy;
}
/* KM10.4 step 4, after the accelerator's settled stop (whose owner already
 * closed its consumer when it could): the service closes and is freed, so
 * nothing built in names the module's backend, device, checkpoint or DRM
 * driver any more. 0 (also with no service, or a software-only one, which
 * holds no module pointer and stays for its clients), or the close's error
 * with the service kept: -EBUSY for something still at work, -EIO for a
 * service quarantined for the boot (render3d.c close_excluded: "an unproven
 * writer is never freed"). The display class then keeps the binding
 * QUARANTINED and the module loaded (KM10.7.1). */
int w32_render3d_unbind(void)
{
    service_enter();
    int e=0;
    if (service && (service->backend || drm_clients_open(service) || service->hardware_retired)) {
        e=render3d_close(service);
        if (!e) {
            struct render3d_service *closed=service;
            uint32_t flags=irq_save();
            service=0; caps_snapshot=caps_system_gl=(struct ciuki_r3d_caps){0};
            irq_restore(flags);
            rfree(0,closed);
        }
    }
    if (!e) service_replacing=false; /* an explicit unbind cancels background replacement */
    service_leave();
    if (e) klog("[3d] unbind service result=%d retained=1",e);
    return e;
}
/* KM10.7 rule 2: the slots above that point into [lo, hi) (0-5). Kernel
 * addresses are 32 bit; the comparison is on 32 bits, as every scanner's
 * (sync.h ksync_addr_in), so a host test can run it with 64-bit pointers. */
static bool unbind_slot_in(const void *p,uint32_t lo,uint32_t hi)
{
    uint32_t a=(uint32_t)(uintptr_t)p;
    return p && a>=lo && a<hi;
}
/* Never waits (the unload scan and a refused query both call it): one
 * interrupts-off read on the uniprocessor kernel. The service is unpublished
 * before it is freed and a DRM client likewise (drm.c drm_close_excluded),
 * so every pointer followed here is live. */
unsigned render3d_references(uint32_t lo,uint32_t hi)
{
    uint32_t flags=irq_save();
    unsigned n=0;
    if (service) {
        n+=unbind_slot_in(service->backend,lo,hi)+unbind_slot_in(service->device,lo,hi);
        n+=unbind_slot_in((const void *)(uintptr_t)service->allocation_checkpoint,lo,hi);
        n+=drm_client_references(service,lo,hi);
    }
    irq_restore(flags);
    return n;
}
/* fx-selftest (docs/design/self-test.md): one 64x64 triangle through the
 * production service with a hardware-required context, on this worker like
 * every wire job. The pid is never a process: if anything outlives this
 * call, the poll's dead-process sweep below retires it. */
#define SELFTEST_PROCESS 0x7FFFFF00u
static struct render3d_selftest selftest_result;
static bool selftest_requested, selftest_done;
static void selftest_draw(void)
{
    struct render3d_selftest r={.width=64,.height=64,.expected=0xFF00FF00u,.stage="service"};
    uint64_t began=g_ticks;
    uint32_t context=0,target=0;
    struct render3d_request *q=0; uint32_t *pixels=0;
    int e=service_open();
    if (e==SERVICE_PARKED) e=-EAGAIN;   /* c23: a kept client waits for its device */
    if (!e && render3d_native_refresh) e=render3d_native_refresh(service);
    if (!e) { r.stage="context"; e=render3d_create_context(service,SELFTEST_PROCESS,R3D_HARDWARE_REQUIRED,&context); }
    if (!e) {
        for (unsigned i=0;i<R3D_CONTEXTS;i++)
            if (service->contexts[i].live && service->contexts[i].handle==context) r.hardware=service->contexts[i].hardware;
        r.stage="target"; e=render3d_create_resource(service,SELFTEST_PROCESS,context,R3D_COLOR,64,64,0,0,&target);
    }
    if (!e) {
        r.stage="request";
        q=ralloc(0,sizeof(*q)); pixels=ralloc(0,64*64*4);
        if (!q || !pixels) e=-ENOMEM;
    }
    if (!e) {
        memset(q,0,sizeof(*q));
        q->flags=R3D_CLEAR_COLOR; q->target=target; q->clear_color=0xFF000000u; q->count=3;
        static const int32_t xy[3][2]={{8,8},{56,8},{32,56}};
        for (unsigned i=0;i<3;i++)
            q->vertices[i]=(struct render3d_vertex){.x=xy[i][0]<<16,.y=xy[i][1]<<16,.rhw=65536,.color=r.expected};
        struct render3d_fence fence;
        r.stage="submit"; e=render3d_submit(service,SELFTEST_PROCESS,context,q,sizeof(*q),&fence);
        r.stage="complete";
        while (!e) {
            int step=render3d_step(service);
            int wait=render3d_wait(service,SELFTEST_PROCESS,context,fence,0);
            if (!wait) break;
            if (wait!=-ETIMEDOUT) e=wait;
            else if (step<0) e=step;
            else if (g_ticks-began>=2000) e=-ETIMEDOUT;
            else pause_ms(0);
        }
    }
    if (!e) { r.stage="readback"; e=render3d_readback(service,SELFTEST_PROCESS,context,target,pixels,64*64*4); }
    if (!e) {
        r.actual=pixels[32*64+28];
        r.stage="compare";
        if (r.actual!=r.expected || pixels[0]!=0xFF000000u) e=-EIO;
        else r.stage="done";
    }
    if (target) (void)render3d_destroy_resource(service,SELFTEST_PROCESS,context,target);
    if (context) (void)render3d_destroy_context(service,SELFTEST_PROCESS,context);
    rfree(0,q); rfree(0,pixels);
    r.error=e; r.elapsed_ms=(uint32_t)(g_ticks-began);
    uint32_t flags=irq_save(); selftest_result=r; selftest_done=true; irq_restore(flags);
}
int w32_render3d_selftest(struct render3d_selftest *out,uint32_t timeout_ms)
{
    if (display_worker_start()) return -ENOMEM;
    uint32_t flags=irq_save();
    bool busy=selftest_requested;
    if (!busy) { selftest_requested=true; selftest_done=false; }
    irq_restore(flags);
    if (busy) return -EBUSY;
    display_worker_wake();
    uint64_t start=g_ticks;  /* the same clock as w32_render3d_call's bound */
    while (!__atomic_load_n(&selftest_done,__ATOMIC_ACQUIRE)) {
        if (g_ticks-start>=timeout_ms) return -ETIMEDOUT;
        task_sleep_ms(5);
    }
    flags=irq_save(); *out=selftest_result; selftest_requested=false; irq_restore(flags);
    return out->error;
}
static int drm_worker_dispatch(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes,const struct fb_device *fb)
{ return drm_dispatch(s,pid,a,data,bytes,fb,true); }
/* fx-legacydrm round 5: display_present_drm_control checked the present
 * lease itself; its OPEN may be laid out for a page flip (drm.h). */
static int drm_lease_dispatch(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes,const struct fb_device *fb)
{ return drm_dispatch_lease(s,pid,a,data,bytes,fb); }
extern bool display_present_drm_live(uint32_t,uint32_t,uint32_t);
extern int display_present_drm_control(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,
    int (*)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *));
void w32_render3d_poll(void)
{
    if (polling) return;
    polling=true;
    service_enter();
    uint64_t poll_entry=submit_tsc();
    /* Sample before refresh: completion during refresh needs the next
     * refresh, rather than a backend-less snapshot being called final.
     * fx-hlpanic: and the marks after it, for the clear below. */
    uint32_t admission_ready=admission_pending() ? 0 : fbdev_get()->generation;
    uint32_t marks_ready=admission_marks;
    int refresh_error=0;
    if (selftest_requested && !selftest_done) selftest_draw();
    /* Carry before reaping: an unpublished kept window still owns its client.
     * Reap before replacement so a closed retired client can release the owner. */
    if (service && drm_clients_open(service)) {   /* fx-drmrender: render clients too */
        if (service->generation!=fbdev_get()->generation) (void)service_current();
        drm_reap(service,reap_live);
    }
    refresh_error=service_replace_retired();
    if (service) {
        idle_trim();
        for (unsigned i=0;i<R3D_CONTEXTS;i++) {
            struct render3d_context *c=&service->contexts[i];
            struct process *p=c->live ? proc_find(c->process) : 0;
            if (c->live && (!p || p->state!=PROC_LIVE)) render3d_process_exit(service,c->process);
        }
        if (render3d_native_refresh) {
            int e=render3d_native_refresh(service);
            if (!refresh_error) refresh_error=e;
        }
        (void)render3d_step(service);
        if (display_drawable_repaint) display_drawable_repaint(service);
    }
    uint32_t flags=irq_save();
    struct wire_job *j=pending; pending=0;
    if (j) j->queued=false;
    irq_restore(flags);
    if (j) {
        j->t_poll=poll_entry; j->t_taken=submit_tsc();
        struct process *p=proc_find(j->process);
        int e=j->cancelled || !p || p->state!=PROC_LIVE ? -ECANCELED : 0;
        if (!e && !request_current(j->epoch)) e=-EIO;
        int kept=0;
        if (!e) {
            /* c23: a parked service serves only its kept client. */
            int st=service_open();
            bool client=j->args.action==CIUKI_R3D_DRM && j->args.kind!=CIUKI_DRM_QUERY &&
                j->args.token!=CIUKI_DRM_DESKTOP_TOKEN;
            kept=st<0 ? st : client ? kept_route(j->process,&j->args,st) : st==SERVICE_PARKED ? -EAGAIN : 0;
            if (kept<0) e=kept;
        }
        if (!e && kept) e=kept_dispatch(j->process,&j->args,j->data,j->args.bytes);
        else if (!e) {
            if(j->args.action==CIUKI_R3D_DRM && j->args.kind==CIUKI_DRM_QUERY)
                e=drm_dispatch(service,j->process,&j->args,j->data,j->args.bytes,fbdev_get(),false);
            /* fx-drmrender: a render client's OPEN or CLOSE; its authority
             * (the device permission) was checked at entry and again here. */
            else if(j->args.action==CIUKI_R3D_DRM && j->args.token==CIUKI_DRM_RENDER_TOKEN)
                e=drm_live(j->process,j->args.token,j->args.generation) ?
                    drm_dispatch(service,j->process,&j->args,j->data,j->args.bytes,fbdev_get(),true) : -EACCES;
            else if(j->args.action==CIUKI_R3D_DRM && j->args.token==CIUKI_DRM_DESKTOP_TOKEN)
                e=display_desktop_drm_control ?
                    display_desktop_drm_control(service,j->process,&j->args,j->data,j->args.bytes,drm_worker_dispatch) : -EACCES;
            else if(j->args.action==CIUKI_R3D_DRM && !display_present_drm_live(j->process,j->args.token,j->args.generation) &&
                    display_drawable_drm_control && display_drawable_live && display_drawable_live(j->process,j->args.token,j->args.generation))
                e=display_drawable_drm_control(service,j->process,&j->args,j->data,j->args.bytes,drm_worker_dispatch);
            else if(j->args.action==CIUKI_R3D_DRM)
                e=display_present_drm_control(service,j->process,&j->args,j->data,j->args.bytes,drm_lease_dispatch);
            else {
                struct render3d_transport t={service,service,display_present_render3d};
                e=render3d_transport_dispatch_staged(&t,j->process,&j->args,
                    j->args.action==CIUKI_R3D_PRESENT ? 0 : j->data,j->args.bytes,present_scratch,j);
            }
        }
        drm_steps_worker(j,submit_tsc());
        yield_record();   /* fx-anim3d */
        p=proc_find(j->process);
        if (service && (j->cancelled || !p || p->state!=PROC_LIVE)) render3d_process_exit(service,j->process);
        /* fx-hlpanic: the owner is asked here, interrupts enabled (it may
         * sleep); only this worker clears the tag, at the end of its poll. */
        bool zero_caps=!e && j->args.action==CIUKI_R3D_QUERY && j->args.bytes==sizeof(struct ciuki_r3d_caps) &&
            !((const struct ciuki_r3d_caps *)j->data)->features;
        bool owner=zero_caps && admission_pending();
        flags=irq_save();
        /* Bind the verdict to this reply before publishing completion. A
         * later poll may attach and clear admission_generation before the
         * caller resumes; that cannot make this older zero-feature reply
         * a definitive negative. */
        if (zero_caps && admission_tagged(owner)) e=-EBUSY;
        j->error=e; j->done=true; j->t_done=submit_tsc(); irq_restore(flags);
        kwait_wake_all(&job_completions);
        drop(j);
    }
    direct_trim(); /* after the job: a CLOSE or revoke ends the client */
    bool refresh_pending=refresh_error==-EBUSY || refresh_error==-EAGAIN || refresh_error==-ETIMEDOUT;
    /* fx-hlpanic: the owner is asked before the section (it may sleep). A
     * "pending" answer anyone got since this poll's first sample
     * (admission_marks) keeps the tag: that admission may have finished
     * after this poll's refresh, so these caps are not its answer. */
    bool settled=admission_ready && !refresh_pending && service && service->generation==admission_ready &&
        !admission_pending();
    uint32_t saved=irq_save();
    if (service) { render3d_wire_caps(service,&caps_snapshot); render3d_wire_system_gl(service,&caps_snapshot,&caps_system_gl); }
    else caps_snapshot=caps_system_gl=(struct ciuki_r3d_caps){0};
    if (settled && admission_marks==marks_ready && fbdev_get()->generation==admission_ready &&
        admission_generation==admission_ready) admission_generation=0;
    irq_restore(saved);
    service_leave();
    saved=irq_save();
    polling=false;
    irq_restore(saved);
}
/* fx-q3submit (docs/validation/fx-q3submit.md): the submit worker.
 *
 * A family whose engine takes its words through a register window may keep
 * the words the engine has no room for and return to its client (drm.h
 * drm_driver drain; submitq.h). The client's own next request hands them
 * over first, so a client that keeps submitting needs nothing else. This is
 * for the time it does not (the game computes, reads a file, sleeps): the
 * display worker, between its polls, asks the open client's driver once a
 * tick to hand over what fits now, for as long as the driver says words
 * still wait. It never waits for the engine, takes the service reservation
 * only when it is free (a request at work hands its own words over) and
 * does none of the poll's other work. Linux has no such thread because its
 * engines fetch their DMA buffers themselves; it is the kernel worker a
 * PIO-fed engine needs to be fed without its client (compare the kernel
 * threads that feed a UART or a sound card's FIFO behind a write() that
 * has returned).
 *
 * drain_wanted: a control ran for a client whose family has the hook; the
 * worker clears it when the driver answers that nothing waits. true from
 * w32_render3d_drain: ask again next tick. */
static int drain_locked(void *arg)
{
    bool *more=arg;
    *more=service && service->drm && service->generation==fbdev_get()->generation && drm_drain(service)>0;
    if (!*more) __atomic_store_n(&drain_wanted,false,__ATOMIC_RELEASE);
    return 0;
}
bool w32_render3d_drain(void)
{
    if (!__atomic_load_n(&drain_wanted,__ATOMIC_ACQUIRE)) return false;
    bool more=true;
    int e=w32_render3d_try_locked(drain_locked,&more);
    uint32_t flags=irq_save();
    drain_ticks++; if (e==-EBUSY) drain_busy++;
    irq_restore(flags);
    return more;
}
/* fx-q3cpu round 3: copy_from_user for the control (drm.h drm_user_copy). */
static int user_read(void *ctx,void *dst,uint32_t address,uint32_t bytes)
{
    if (!bytes) return 0;
    if (!address || (uint64_t)address+bytes>UINT32_MAX) return -EFAULT;
    return ua_read(ctx,dst,address,bytes) ? -EFAULT : 0;
}
/* fx-q3cpu round 5: copy_to_user for the replies a port writes into the
 * user memory an argument names (nouveau presumed offsets, BO_READ). */
static int user_write(void *ctx,uint32_t address,const void *src,uint32_t bytes)
{
    if (!bytes) return 0;
    if (!address || (uint64_t)address+bytes>UINT32_MAX) return -EFAULT;
    return ua_write(ctx,address,src,bytes) ? -EFAULT : 0;
}
/* CONTROL_REF and (fx-q3cpu round 4) CONTROL in the calling thread (see
 * service_enter): the lease or drawable authority and the same dispatch as
 * the worker's DRM jobs, no job, no hand-off. For Savage's CONTROL_REF the
 * caller's 28-byte record is the only thing read here and the driver
 * copies the ranges it names once; a CONTROL record, and (fx-q3cpu round
 * 5) the argument a ciuki_drm_ioctl_ref names, is copied once into the
 * direct buffer (see direct_take), Linux drm_ioctl's kdata. Round 5: after
 * the control the family's reply bytes of that copy (drm_control_out) go
 * back to the caller, as Linux v6.1.100 drm_ioctl copies out_size bytes of
 * kdata back after drm_ioctl_kernel whatever it returned (-EFAULT if that
 * copy fails); before round 5 nothing was copied back and the replies a
 * family writes into its record (unichrome ALLOCMEM, nouveau, i810 and
 * mga) never reached the caller. */
static uint32_t direct_control(struct proc_thread *t,struct ciuki_w32_render3d_args *a,uint64_t t_entry,uint32_t epoch)
{
    uint32_t pid=t->process->pid;
    struct drm_user_copy user={t->process->memory,user_read,user_write};
    struct drm_control_ref r={.user=&user,.record_bytes=a->kind==CIUKI_DRM_CONTROL_REF ? a->bytes : 0};
    struct direct_buffer copy={0};
    void *data=&r,*kdata=0;
    uint32_t kbytes=0,reply_at=a->address,out=0;
    int e=0;
    if (a->kind==CIUKI_DRM_CONTROL_REF && a->bytes==sizeof(r.ref))
        e=ua_read(t->process->memory,&r.ref,a->address,sizeof(r.ref)) ? -EFAULT : 0;
    else if (a->kind==CIUKI_DRM_CONTROL_REF && a->bytes==sizeof(r.ioctl)) {
        e=ua_read(t->process->memory,&r.ioctl,a->address,sizeof(r.ioctl)) ? -EFAULT : 0;
        /* A size above the bound is the caller's error; an argument that is
         * not the caller's memory is a fault, as copy_from_user reports. */
        if (!e && r.ioctl.argument_bytes>CIUKI_DRM_IOCTL_ARGUMENT_MAX) e=-EINVAL;
        else if (!e && r.ioctl.argument_bytes && (!r.ioctl.argument_address ||
                 (uint64_t)r.ioctl.argument_address+r.ioctl.argument_bytes>UINT32_MAX)) e=-EFAULT;
        kbytes=r.argument_bytes=r.ioctl.argument_bytes; reply_at=r.ioctl.argument_address;
    } else if (a->kind==CIUKI_DRM_CONTROL) { kbytes=a->bytes; data=0; }
    if (!e && kbytes) {
        t->cleanup=direct_cleanup; t->operation=&copy;
        e=direct_take(&copy,kbytes);
        if (!e && ua_read(t->process->memory,copy.data,reply_at,kbytes)) e=-EFAULT;
        kdata=copy.data;
        if (a->kind==CIUKI_DRM_CONTROL) data=kdata; else r.argument=kdata;
    }
    if (!e) {
        uint64_t t_request=submit_tsc();
        service_enter();
        uint64_t t_held=submit_tsc();
        /* fx-chromerec Part 7 (review r4 finding 1): the holder's own DRI1
         * UNLOCK is admitted by file identity first, ahead of the frame's
         * generation (service_current), the kept route, the present lease
         * (transfer/composing/blacked/frame_running), the drawable and the
         * desktop grant: Linux v6.1.100 drm_legacy_unlock is DRM_AUTH only.
         * fx-recland: also ahead of the request epoch (fx-tdfxops' stale-
         * request revocation, request_current): the release needs only the
         * file's identity (drm_holder_unlock, drm.h) and grants nothing. */
        int unlocked=service ? drm_holder_unlock(service,pid,a,data,a->bytes) : DRM_HOLDER_UNLOCK_NONE;
        int kept=0;
        if (unlocked==DRM_HOLDER_UNLOCK_NONE) {
            /* c23: a kept client's request moves with the frame (service_current)
             * and, without a live lease, goes to its device (kept_dispatch). */
            int st=request_current(epoch) ? service_current() : -EIO;
            kept=st<0 ? st : kept_route(pid,a,st);
        }
        if (unlocked!=DRM_HOLDER_UNLOCK_NONE) {
            e=unlocked;
            out=drm_control_out(service,a->resource,kdata,kbytes);
        } else if (kept<0) e=kept;
        else if (kept) {
            e=kept_dispatch(pid,a,data,a->bytes);
            out=drm_control_out(service,a->resource,kdata,kbytes);
        } else {
            /* fx-anim3d: the desktop's animation client sends its command
             * buffers here too (Mesa savage's CONTROL_REF); its authority is
             * the display module's desktop grant, as on the worker. */
            if (a->token==CIUKI_DRM_DESKTOP_TOKEN)
                e=display_desktop_drm_control ?
                    display_desktop_drm_control(service,pid,a,data,a->bytes,drm_worker_dispatch) : -EACCES;
            /* fx-drmrender: a render client's ioctl; drm.c and the family's
             * upstream permission decide (drm_ioctl_permit). */
            else if (a->token==CIUKI_DRM_RENDER_TOKEN)
                e=drm_live(pid,a->token,a->generation) ?
                    drm_dispatch(service,pid,a,data,a->bytes,fbdev_get(),true) : -EACCES;
            else if (display_present_drm_live(pid,a->token,a->generation))
                e=display_present_drm_control(service,pid,a,data,a->bytes,drm_lease_dispatch);
            else if (display_drawable_drm_control && display_drawable_live && display_drawable_live(pid,a->token,a->generation))
                e=display_drawable_drm_control(service,pid,a,data,a->bytes,drm_worker_dispatch);
            else e=-EACCES;
            out=drm_control_out(service,a->resource,kdata,kbytes);
        }
        struct process *p=proc_find(pid);
        if (service && (!p || p->state!=PROC_LIVE)) render3d_process_exit(service,pid);
        /* fx-q3submit: words this control left deferred are the worker's
         * between requests (w32_render3d_drain). */
        if (service && drm_drains(service)) __atomic_store_n(&drain_wanted,true,__ATOMIC_RELEASE);
        uint64_t t_done=submit_tsc();
        service_leave();
        if (out && ua_write(t->process->memory,reply_at,kdata,out)) e=-EFAULT;
        if (!e) submit_steps_direct(pid,t_entry,t_request,t_held,t_done);
    }
    if (t->operation==&copy) { t->cleanup=0; t->operation=0; }
    direct_give(&copy);
    a->result=!e; a->error=e<0 ? (uint32_t)-e : 0;
    return 0;
}
/* fx-legacydrm: CIUKI_DRM_WAIT_VBLANK (abi.h) in the calling thread. Linux
 * v6.1.100 drm_ioctl copies the _IOWR argument in, runs the DRM_UNLOCKED
 * drm_wait_vblank_ioctl without drm_global_mutex, holding only the file
 * reference, and copies out_size bytes back whatever it returned. Here the
 * service reservation is held only while drm_wait_vblank reads the service
 * and pins the client (its user reference stands for the file reference;
 * wait_unlocked releases the reservation), so a vblank wait never holds up
 * the display worker or another thread's CONTROL. */
static void wait_unlocked(void *ctx) { (void)ctx; service_leave(); }
static uint32_t direct_wait_vblank(struct proc_thread *t,struct ciuki_w32_render3d_args *a,uint32_t epoch)
{
    uint32_t pid=t->process->pid;
    struct ciuki_drm_wait_vblank w;
    int e=a->bytes!=sizeof(w) ? -EINVAL : ua_read(t->process->memory,&w,a->address,sizeof(w)) ? -EFAULT : 0;
    if (!e) {
        service_enter();
        /* c23: a kept client's wait names its current generation; while its
         * device is away or its window unpublished there is no vblank. */
        int st=request_current(epoch) ? service_current() : -EIO;
        int kept=st<0 ? st : kept_route(pid,a,st);
        if (kept) { service_leave(); e=kept<0 ? kept : -EAGAIN; }
        else e=drm_wait_vblank(service,pid,a,&w,wait_unlocked,0);
        if (ua_write(t->process->memory,a->address,&w,sizeof(w))) e=-EFAULT;
    }
    a->result=!e; a->error=e<0 ? (uint32_t)-e : 0;
    return 0;
}
/* fx-legacydrm round 5: CIUKI_DRM_AGES (drm.h drm_ages), pointer-free: the
 * kernel's record is copied out after every answer (_IOR); nothing of the
 * caller's is read. Short: the whole call holds the service reservation. */
static int ages_dispatch(void *s,uint32_t pid,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes,const struct fb_device *fb)
{ (void)bytes; (void)fb; return drm_ages(s,pid,a,data); }
static uint32_t direct_ages(struct proc_thread *t,struct ciuki_w32_render3d_args *a,uint32_t epoch)
{
    struct ciuki_drm_ages g={0};
    int e=a->bytes!=sizeof(g) ? -EINVAL : 0;
    if (!e) {
        service_enter();
        int st=request_current(epoch) ? service_current() : -EIO; /* c23, as direct_wait_vblank */
        int kept=st<0 ? st : kept_route(t->process->pid,a,st);
        e=kept<0 ? kept : kept ? -EAGAIN :
          display_present_drm_live(t->process->pid,a->token,a->generation) ?
          display_present_drm_control(service,t->process->pid,a,&g,sizeof(g),ages_dispatch) :
          drm_ages(service,t->process->pid,a,&g);
        service_leave();
        if (ua_write(t->process->memory,a->address,&g,sizeof(g))) e=-EFAULT;
    }
    a->result=!e; a->error=e<0 ? (uint32_t)-e : 0;
    return 0;
}
extern void hangdiag_note_3d(void) __attribute__((weak)); /* fx-hangdiag phase stamp */
/* fx-voodoo12 round 2, fx-integfix6 (DM12): a 3D add-in board's client
 * (its token, ciuki/display_addin.h) is not the display service: it runs in
 * the calling thread under the board's own lock, never on the display
 * worker. Weak for the harnesses without drivers/video/addin.c. */
#include <ciuki/display_addin.h>
#pragma weak display_addin_route
uint32_t w32_render3d_call(struct proc_thread *t,struct ciuki_w32_render3d_args *a)
{
    if (hangdiag_note_3d) hangdiag_note_3d(); /* fx-hangdiag: phase stamp only, before the timed section */
    uint32_t routed;
    if (display_addin_route && display_addin_route(t,a,&routed)) return routed;
    uint32_t epoch=__atomic_load_n(&request_epoch,__ATOMIC_ACQUIRE);
    uint64_t t_entry=submit_tsc();
    if (!render3d_wire_valid(a) || (a->action!=CIUKI_R3D_PRESENT && a->bytes &&
        (!a->address || (uint64_t)a->address+a->bytes>UINT32_MAX))) { a->error=EINVAL; return 0; }
    if(a->action==CIUKI_R3D_DRM) drm_steps_call(t->process->pid,a->kind);
    if(a->action==CIUKI_R3D_DRM && a->kind!=CIUKI_DRM_QUERY && !drm_live(t->process->pid,a->token,a->generation) &&
       !kept_caller(t->process->pid,a) &&   /* c23: the kept client's lease returns with its device */
       !holder_unlock_request(a)) {        /* fx-chromerec Part 7: identity checked in direct_control */
        a->error=EACCES;return 0;
    }
    if (a->action==CIUKI_R3D_DRM && (a->kind==CIUKI_DRM_CONTROL_REF || a->kind==CIUKI_DRM_CONTROL))
        return direct_control(t,a,t_entry,epoch);
    if (a->action==CIUKI_R3D_DRM && a->kind==CIUKI_DRM_WAIT_VBLANK)
        return direct_wait_vblank(t,a,epoch);
    if (a->action==CIUKI_R3D_DRM && a->kind==CIUKI_DRM_AGES)
        return direct_ages(t,a,epoch);
    bool prepared=false;
    if ((a->action==CIUKI_R3D_OPEN || (a->action==CIUKI_R3D_DRM && a->kind==CIUKI_DRM_OPEN)) && render3d_native_prepare) {
        int e=render3d_native_prepare();
        if (e==-ETIMEDOUT || e==-EBUSY) { a->error=(uint32_t)-e; a->result=0; return 0; }
        prepared=!e;
    }
    if (a->action==CIUKI_R3D_QUERY) {
        struct ciuki_r3d_caps out;
        bool cached, busy, unpublished;
        /* fx-hlpanic: a zero-feature snapshot first asks the owner, with
         * interrupts enabled (admission_pending may sleep), then takes the
         * snapshot again: the answer and its verdict still come from one
         * section. Two passes at most. */
        bool owner=false, asked=false;
        for (;;) {
            bool ask=false;
            uint32_t flags=irq_save();
            cached=(!prepared || (service && service->backend)) && caps_snapshot.version &&
                caps_snapshot.generation==fbdev_get()->generation;
            busy=false; unpublished=false;
            if (cached) {
                /* Read only, bounded qualification predicates. A worker in flight
                 * publishes no hardware authority until its mutation completes. */
                busy=polling || service_holder;
                if (service && !busy) {
                    render3d_wire_caps(service,&caps_snapshot);
                    render3d_wire_system_gl(service,&caps_snapshot,&caps_system_gl);
                }
                render3d_filter_query(&caps_snapshot,&caps_system_gl,a,&out);
                /* Snapshot and verdict precede the same IRQ restore. A worker
                 * cannot replace this negative snapshot and clear its tag in
                 * between them. */
                if (!busy && !out.features) {
                    if (asked) unpublished=admission_tagged(owner);
                    else ask=true;
                }
            }
            irq_restore(flags);
            if (!ask) break;
            owner=admission_pending(); asked=true;
        }
        if (cached) {
            /* fx-glqual (upd12p): "no hardware yet" is not "unqualified". A
             * worker in flight, or an admission of this mode still in
             * progress, answers EBUSY (transient: opengl32 asks again at its
             * selection points and keeps an open session), never a record
             * without features that the provider would take as the target's
             * verdict. Read-only: no preparation, no qualification start. */
            if (!request_current(epoch)) { a->error=EIO; a->result=0; return 0; }
            if (busy || unpublished) { a->error=EBUSY; a->result=0; return 0; }
            int e=ua_write(t->process->memory,a->address,&out,sizeof(out));
            a->error=e<0 ? (uint32_t)-e : 0; a->result=!e;
            return 0;
        }
    }
    if (display_worker_start()) { a->error=ENOMEM; return 0; }
    /* fx-q3mesa: a caller blocked on its job lends its priority to the
     * worker that executes it (sync.c kwait owner donation), as a Windows or
     * Linux DRM ioctl runs in the calling thread at its priority. Without it
     * the priority-9 game waited for the priority-7 worker behind desktop
     * threads on each of its ~22 DRM controls per frame (T23 7cbb63e5:
     * Render3D blocked 200-400 ms/s while the worker used 106 ms/s). */
    struct task *worker=display_worker_task();
    if (worker && job_completions.owner!=worker) {
        job_completions.owner_preemptible=true; /* a producer: no lock/preemption hold */
        kwait_set_owner(&job_completions,worker);
    }
    struct wire_job *j=0;
    uint32_t take_flags=irq_save();
    if (idle_job && idle_job->process==t->process->pid && idle_job->args.generation==a->generation &&
        (a->action==CIUKI_R3D_DRM)==(idle_job->args.action==CIUKI_R3D_DRM) &&
        (a->action!=CIUKI_R3D_DRM || idle_job->args.token==a->token)) {
        j=idle_job; idle_job=0;
    }
    irq_restore(take_flags);
    if (!j) {
        j=ralloc(0,sizeof(*j));
        if (j) memset(j,0,sizeof(*j));
    }
    if (!j) { a->error=ENOMEM; return 0; }
    /* A retained arena has no outstanding caller/worker references. Every
     * byte read by this job is overwritten below; output is zeroed again. */
    void *arena=j->data; uint32_t capacity=j->capacity;
    if (!capacity) arena=0;
    memset(j,0,sizeof(*j)); j->data=arena; j->capacity=capacity;
    j->args=*a; j->process=t->process->pid; j->refs=1; j->t_entry=t_entry; j->epoch=epoch;
    t->cleanup=cleanup; t->operation=j;
    bool output=a->action==CIUKI_R3D_QUERY || a->action==CIUKI_R3D_READ ||
        (a->action==CIUKI_R3D_DRM && (a->kind==CIUKI_DRM_QUERY || a->kind==CIUKI_DRM_OPEN || a->kind==CIUKI_DRM_READ ||
                                      a->kind==CIUKI_DRM_BUFFERS));   /* fx-r300 c24 */
    uint32_t flags=irq_save();
    int e=staging ? -EAGAIN : 0;
    if (!e) staging=j;
    irq_restore(flags);
    /* fx-glperf: PRESENT carries no payload; the worker stages a frame
     * only for the CPU presentation path (present_scratch). */
    if (!e && a->bytes && a->action!=CIUKI_R3D_PRESENT) {
        if (a->bytes>j->capacity) {
            void *larger=ralloc(0,a->bytes);
            if (!larger) e=-ENOMEM;
            else { rfree(0,j->data); j->data=larger; j->capacity=a->bytes; }
        }
        if (!e && output) memset(j->data,0,a->bytes);
        else if (!e) e=ua_read(t->process->memory,j->data,a->address,a->bytes);
    }
    flags=irq_save();
    if (!e && pending) e=-EAGAIN;
    if (!e) { j->refs++; j->queued=true; j->t_queued=submit_tsc(); pending=j; }
    irq_restore(flags);
    if (!e) display_worker_wake();
    /* The predicate is tested with IRQs excluded by kwait: a completion
     * between publication and sleep cannot be lost. The caller's reference
     * keeps the copied payload alive until wait unlink. */
    if (!e && !kwait_wait_until(&job_completions,job_done,j,deadline_after_ms(2000))) e=-ETIMEDOUT;
    if (!e) e=j->error;
    /* fx-q3cpu round 4: every DRM kind still handed to the worker (PRESENT,
     * UPLOAD/READ, OPEN/CLOSE); CONTROL no longer is. */
    if (!e && a->action==CIUKI_R3D_DRM && a->kind!=CIUKI_DRM_QUERY)
        submit_steps_add(t->process->pid,j,submit_tsc());
    /* fx-glqual: the worker's answer for a mode whose admission is still in
     * progress (a backend-less service while the lease's 2D activation runs)
     * is transient too; the periodic refresh attaches once it completes. */
    if (!e && a->action==CIUKI_R3D_QUERY && a->bytes==sizeof(struct ciuki_r3d_caps) &&
        !((const struct ciuki_r3d_caps *)j->data)->features && admission_unpublished()) e=-EBUSY;
    if (!e && output) e=ua_write(t->process->memory,a->address,j->data,a->bytes);
    if (!e) { *a=j->args; a->result=1; }
    a->error=e<0 ? (uint32_t)-e : 0;
    t->cleanup=0; t->operation=0; cleanup(j);
    return 0;
}

/* Native /dev/dri/card0 DEVCTL is a second binding to the exact copied
 * record channel. It grants no authority in addition to the display lease. */
int drm_devctl(struct process *p,uint32_t address,uint32_t bytes)
{
    struct proc_thread *t=proc_thread_for(g_current);
    if(!t || t->process!=p || bytes!=sizeof(struct ciuki_w32_render3d_args)) return -EINVAL;
    struct ciuki_w32_render3d_args a;
    int e=ua_read(p->memory,&a,address,sizeof(a));
    if(e) return e;
    if(a.header.reserved || a.header.version!=1 || a.header.size!=sizeof(a) || a.header.operation!=W32_RENDER3D ||
       a.action!=CIUKI_R3D_DRM || !render3d_wire_valid(&a)) return -EINVAL;
    (void)w32_render3d_call(t,&a);
    return ua_write(p->memory,address,&a,sizeof(a));
}
